// Background task that keeps dataStore fresh. Runs on core 0 so slow network
// calls never stall the display or the settings web page (core 1).
//
// Refresh cadence:
//   stocks  — every 60s while the market is open (or the clock is not set yet), every 30 min otherwise
//             and right at each open (openpolicy.h). Symbols that failed are retried within 2 min
//   sports  — today's board every 20s during a live game, 60s if a game starts within 30 min,
//             else 5 min; the boards for the days either side once an hour (as many as the
//             window needs). A game shows from settings.gamesBefore hours before it starts until
//             settings.gamesAfter hours after it ends (48 each by default, 12-72).
//   markets — Yahoo trading sessions every 15 min (2 min after a failure)
//   movers  — Yahoo gainers / losers / most active lists, every 5 min while the NYSE is open (30 when closed, and right at the open)
//   weather — Open-Meteo every 15 min (2 min after a failure)
//   flight  — Aviationstack, only as often as the tracked flight needs (see flight.h)
#include "data.h"
#include "weather.h"
#include "ota.h"
#include "settings.h"
#include "markets.h"
#include "movers.h"
#include "flight.h"
#include "netwatch.h"
#include "openpolicy.h"
#include <WiFi.h>
#include <map>
#include <algorithm>
#include <time.h>

DataStore dataStore;
static SemaphoreHandle_t mutex;
static volatile bool refreshRequested = true;

void dataInit() { mutex = xSemaphoreCreateRecursiveMutex(); }
void lockData() { xSemaphoreTakeRecursive(mutex, portMAX_DELAY); }
void unlockData() { xSemaphoreGiveRecursive(mutex); }
void requestRefresh() { refreshRequested = true; }

// ESPN doesn't say when a game ended, so it's estimated from the start: a typical length.
static time_t typicalLength(Sport s) {
  switch (s) {
    case Sport::Football: return 3 * 3600 + 30 * 60;
    case Sport::Basketball:
    case Sport::Hockey: return 2 * 3600 + 30 * 60;
    default: return 3 * 3600;  // baseball
  }
}
// The boards for the days either side of today (recent finals and upcoming games), per
// league, refetched once an hour: finals don't change, and upcoming games only need their
// start time and TV network.
struct DayBoards { std::vector<Game> games; uint32_t fetchedMs = 0; bool ok = false; };
static std::map<String, DayBoards> dayBoards;

// How long until the next check of every symbol, in milliseconds: a minute while anything is
// trading, else up to 30 minutes, but never past an open.
static uint32_t stocksWait(const std::vector<StockQuote>& quotes, bool anyOpen) {
  if (anyOpen) return 60 * 1000;
  time_t now = time(nullptr);
  std::vector<int64_t> opens;
  for (auto& q : quotes) { opens.push_back(q.openAt); opens.push_back(q.preAt); }
  // New York's too, for symbols whose times aren't known (never fetched, or from Finnhub).
  opens.push_back(nyseTimeToday(now, 9 * 60 + 30));
  if (settings.extendedHours) opens.push_back(nyseTimeToday(now, 4 * 60));
  return openpolicy::closedWait(now, opens.data(), opens.size(), 15 * 60) * 1000;
}

// Fetches every symbol when that's due (or `force`), otherwise only the ones that failed.
static uint32_t refreshStocks(bool force) {
  static uint32_t nextAll = 0;
  bool all = force || (int32_t)(millis() - nextAll) >= 0;
  lockData();
  std::vector<StockItem> items = settings.stocks;
  String key = settings.finnhubKey;
  std::vector<StockQuote> previous = dataStore.stocks;
  unlockData();

  // Until NTP has set the clock, time(nullptr) is near 1970, so we can't tell whether the
  // market is open: don't show CLOSED, and check again soon instead of in 30 minutes.
  bool clockSet = time(nullptr) >= 1700000000;

  auto lastOf = [&](const String& symbol) -> const StockQuote* {
    for (auto& p : previous) if (p.symbol == symbol) return &p;
    return nullptr;
  };
  // The ones to fetch: all, or only those that failed last time.
  std::vector<StockQuote> fetched;
  for (auto& item : items) {
    const StockQuote* last = lastOf(item.symbol);
    if (!all && last && !last->failed) continue;
    StockQuote q;
    q.symbol = item.symbol;
    fetched.push_back(q);
  }
  std::vector<bool> got = fetchQuotes(fetched, key);

  std::vector<StockQuote> fresh;
  fresh.reserve(items.size());
  bool anyOpen = false, anyFetched = items.empty(), anyFailed = false;
  size_t next = 0;  // (`fetched` is in the same order)
  for (auto& item : items) {
    StockQuote q;
    q.symbol = item.symbol;
    const StockQuote* last = lastOf(item.symbol);
    if (next < fetched.size() && fetched[next].symbol == item.symbol) {
      if (got[next]) {
        q = fetched[next];
        q.fetchedMs = millis();
        anyFetched = true;
      } else {
        if (last) q = *last;  // keep showing the last good value rather than blanking the screen
        q.failed = true;
        anyFailed = true;
      }
      next++;
    } else if (last) {
      q = *last;  // only retrying the failed ones, and this one is fine
    }
    q.label = item.label;
    if (last && !q.openAt) { q.openAt = last->openAt; q.preAt = last->preAt; }  // the backup source has no
    if (last && q.name.isEmpty()) q.name = last->name;                          // times or names: keep ours
    if (!clockSet) q.marketOpen = true;
    anyOpen |= q.marketOpen || q.extendedOpen;
    fresh.push_back(q);
  }

  lockData();
  dataStore.stocks = fresh;
  if (anyFetched) dataStore.stocksUpdatedMs = millis();
  dataStore.version++;
  unlockData();

  uint32_t wait = stocksWait(fresh, anyOpen), now = millis();
  // (After a retry, the check of all of them stays when it was, unless it's now due sooner.)
  if (all || (int32_t)(now + wait - nextAll) < 0) nextAll = now + wait;
  int32_t left = (int32_t)(nextAll - now);
  wait = left > 0 ? left : 0;
  return anyFailed ? min(wait, (uint32_t)(2 * 60 * 1000)) : wait;
}

// Compares the last two fetches of each game that was live and decides what to celebrate:
//   football:   every score; 6+ points at once (a touchdown) is a Big one. The extra point
//               or two-point try right after a touchdown is not celebrated again.
//   baseball:   every run.
//   hockey:     every goal.
//   basketball: only lead changes and the final buzzer (baskets are too frequent).
static std::map<String, uint32_t> lastTouchdownMs;

static bool isWatched(const Game& g, const String& teamId, const std::vector<TeamItem>& watched) {
  for (auto& t : watched) {
    if (t.league == g.league && t.id == teamId) return true;
  }
  return false;
}

bool scorerIsOurs(const Game& g, bool homeScored, const std::vector<TeamItem>& watched) {
  bool homeIsOurs = isWatched(g, g.home.id, watched);
  bool awayIsOurs = isWatched(g, g.away.id, watched);
  if (homeIsOurs && awayIsOurs) return homeScored;  // two of your teams: home green, away red
  return homeScored ? homeIsOurs : awayIsOurs;
}

static void detectScoring(const std::vector<Game>& before, const std::vector<Game>& after,
                          const std::vector<TeamItem>& watched, std::vector<ScoreEvent>& out) {
  auto emit = [&](const Game& g, bool home, Celebration level) {
    ScoreEvent e{g.eventId, home, level};
    e.ours = scorerIsOurs(g, home, watched);
    out.push_back(e);
  };
  for (auto& g : after) {
    if (g.state == "pre") continue;
    for (auto& p : before) {
      if (p.eventId != g.eventId) continue;
      if (p.state != "in") break;  // only games we already saw in progress
      int pa = p.away.score.toInt(), ph = p.home.score.toInt();
      int na = g.away.score.toInt(), nh = g.home.score.toInt();
      int da = na - pa, dh = nh - ph;

      if (g.sport == Sport::Basketball) {
        int prevLead = (ph > pa) - (ph < pa), newLead = (nh > na) - (nh < na);
        bool leadChange = prevLead != 0 && newLead != 0 && prevLead != newLead;
        bool final = g.state == "post";
        if (newLead != 0 && (leadChange || final)) emit(g, newLead > 0, Celebration::Subtle);
      } else if (da > 0 || dh > 0) {
        bool home = dh >= da;
        int points = home ? dh : da;
        Celebration level = Celebration::Normal;
        if (g.sport == Sport::Football) {
          if (points >= 6) {
            level = Celebration::Big;
            lastTouchdownMs[g.eventId] = millis();
          } else if (points <= 2 && lastTouchdownMs.count(g.eventId) &&
                     millis() - lastTouchdownMs[g.eventId] < 3 * 60 * 1000) {
            break;  // extra point / 2-pt conversion after a touchdown we just celebrated
          }
        }
        emit(g, home, level);
      }
      break;
    }
  }
}

static uint32_t refreshSports() {
  lockData();
  std::vector<TeamItem> teams = settings.teams;
  std::vector<Game> previous = dataStore.games;
  time_t before = settings.gamesBefore * 3600L, after = settings.gamesAfter * 3600L;
  unlockData();

  // One request per league for today's board (live scores), shared by every team in it.
  std::map<String, std::vector<Game>> boards;
  std::map<String, bool> boardOk;
  for (auto& t : teams) {
    if (boardOk.count(t.league)) continue;
    std::vector<Game> games;
    boardOk[t.league] = fetchScoreboard(t.league, games);
    boards[t.league] = games;
  }

  time_t nowUtc = time(nullptr);
  bool clockSet = nowUtc >= 1700000000;

  // Once an hour, the boards for the days before and after today that the window reaches
  // into: back far enough for a game that started its length plus `after` ago (4 hours covers
  // the longest), forward far enough for one starting in `before`. ESPN's days are US Eastern;
  // a fixed UTC-5 is close enough here (the window below does the exact cut).
  int daysBack = (int)((after + 4 * 3600 + 86399) / 86400), daysAhead = (int)((before + 86399) / 86400);
  if (clockSet) {
    for (auto& kv : boardOk) {
      DayBoards& db = dayBoards[kv.first];
      if (db.ok && millis() - db.fetchedMs < 60 * 60 * 1000) continue;
      std::vector<Game> games;
      bool ok = true;
      for (int d = -daysBack; d <= daysAhead; d++) {
        if (d == 0) continue;  // (today's board is fetched above)
        time_t t = nowUtc - 5 * 3600 + d * 86400;
        struct tm tmv;
        gmtime_r(&t, &tmv);
        char date[9];
        strftime(date, sizeof(date), "%Y%m%d", &tmv);
        ok &= fetchScoreboard(kv.first, games, date);
      }
      if (ok || !db.ok) { db.games = games; db.ok = ok; }
      db.fetchedMs = millis();  // a failure retries in an hour too, keeping what it had
    }
  }

  // A game shows from `before` hours before it starts until `after` hours after it (probably) ended.
  // Until the clock is set we can't tell, so nothing is left out.
  auto inWindow = [&](const Game& g) {
    if (!clockSet || g.state == "in") return true;
    if (g.state == "pre") return g.start - nowUtc <= before;
    return nowUtc - (g.start + typicalLength(g.sport)) <= after;
  };

  // Every game a watched team plays in the window, once each. Today's board wins over the
  // hourly day boards (it's fresher); a game that was showing but has dropped off both (ESPN
  // moved on before the next hourly fetch) is kept while it's still in the window.
  std::vector<Game> result;
  auto watched = [&](const Game& g) {
    for (auto& t : teams) if (g.league == t.league && (g.home.id == t.id || g.away.id == t.id)) return true;
    return false;
  };
  auto add = [&](const Game& g) {
    if (!watched(g) || !inWindow(g)) return;
    for (auto& r : result) if (r.eventId == g.eventId) return;
    result.push_back(g);
  };
  for (auto& kv : boardOk) {
    for (auto& g : (kv.second ? boards[kv.first] : previous)) if (g.league == kv.first) add(g);
    for (auto& g : dayBoards[kv.first].games) add(g);
  }
  for (auto& g : previous) if (g.state == "post") add(g);  // never a stale live game
  // Oldest first: recent finals, then live games, then upcoming ones.
  std::sort(result.begin(), result.end(), [](const Game& a, const Game& b) { return a.start < b.start; });

  time_t now = time(nullptr);
  uint32_t next = 5 * 60 * 1000;
  for (auto& g : result) {
    if (g.state == "in") next = min(next, (uint32_t)20 * 1000);
    else if (g.state == "pre" && g.start - now < 30 * 60) next = min(next, (uint32_t)60 * 1000);
  }

  std::vector<ScoreEvent> events;
  detectScoring(previous, result, teams, events);
  for (auto& e : events) {
    Serial.printf("[score] %s %s scored (level %d, %s)\n", e.eventId.c_str(), e.home ? "home" : "away",
                  (int)e.level, e.ours ? "our team" : "opponent");
  }

  lockData();
  dataStore.games = result;
  for (auto& e : events) dataStore.scoreEvents.push_back(e);
  if (dataStore.scoreEvents.size() > 6) dataStore.scoreEvents.erase(dataStore.scoreEvents.begin());
  dataStore.sportsUpdatedMs = millis();
  dataStore.version++;
  unlockData();
  return next;
}

static void dataTask(void*) {
  uint32_t nextStocks = 0, nextSports = 0, nextMarkets = 0, nextWeather = 0, nextMovers = 0, nextFlight = 0;
  String lastWeatherKey;
  for (;;) {
    netBeat();
    if (WiFi.status() == WL_CONNECTED) {
      bool force = refreshRequested;
      refreshRequested = false;
      if (force) dayBoards.clear();

      lockData();
      bool stocksOn = settings.stocksEnabled && !settings.stocks.empty();
      bool sportsOn = settings.sportsEnabled && !settings.teams.empty();
      bool marketsOn = settings.marketsEnabled;
      bool moversOn = settings.moversEnabled;
      bool weatherOn = settings.weatherEnabled && !isnan(settings.weatherLat);
      // A new location, new units, or none: don't keep showing the old weather.
      String wxKey = weatherOn ? String(settings.weatherLat, 4) + "," + String(settings.weatherLon, 4) +
                                     (settings.weatherCelsius ? "C" : "F") : "";
      if (wxKey != lastWeatherKey) { weather.ok = false; lastWeatherKey = wxKey; nextWeather = 0; }
      unlockData();

      uint32_t now = millis();
      if (stocksOn && (force || (int32_t)(now - nextStocks) >= 0)) nextStocks = millis() + refreshStocks(force);
      if (sportsOn && (force || (int32_t)(now - nextSports) >= 0)) nextSports = millis() + refreshSports();
      if (marketsOn && (force || (int32_t)(now - nextMarkets) >= 0)) nextMarkets = millis() + refreshMarketSessions();
      if (moversOn && (force || (int32_t)(now - nextMovers) >= 0)) nextMovers = millis() + refreshMovers();
      if (weatherOn && (force || !nextWeather || (int32_t)(now - nextWeather) >= 0)) nextWeather = millis() + refreshWeather();
      if ((int32_t)(now - nextFlight) >= 0) nextFlight = millis() + refreshFlight();  // (it keeps its own times)
      otaTick();  // firmware updates from GitHub, every 6 hours
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void startDataTask() {
  xTaskCreatePinnedToCore(dataTask, "data", 16384, nullptr, 1, nullptr, 0);
}
