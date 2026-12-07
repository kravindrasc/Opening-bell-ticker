// Background task that keeps dataStore fresh. Runs on core 0 so slow network
// calls never stall the display or the settings web page (core 1).
//
// Refresh cadence:
//   stocks  — every 60s while the market is open (or the clock is not set yet), every 30 min otherwise
//   sports  — every 20s during a live game, 60s if a game starts within 30 min, else 5 min
//             (upcoming games are only shown when they start within 7 days)
//   markets — Yahoo trading sessions every 15 min (2 min after a failure)
//   movers  — Yahoo gainers / losers / most active lists, every 5 min while the NYSE is open (30 when closed)
//   weather — Open-Meteo every 15 min (2 min after a failure)
#include "data.h"
#include "weather.h"
#include "ota.h"
#include "settings.h"
#include "markets.h"
#include "movers.h"
#include <WiFi.h>
#include <map>
#include <time.h>

DataStore dataStore;
static SemaphoreHandle_t mutex;
static volatile bool refreshRequested = true;

void dataInit() { mutex = xSemaphoreCreateRecursiveMutex(); }
void lockData() { xSemaphoreTakeRecursive(mutex, portMAX_DELAY); }
void unlockData() { xSemaphoreGiveRecursive(mutex); }
void requestRefresh() { refreshRequested = true; }

// Teams that aren't on today's scoreboard: remember their next game for an hour.
struct NextGameCache { Game game; bool found; uint32_t fetchedMs; };
static std::map<String, NextGameCache> nextGameCache;

static uint32_t refreshStocks() {
  lockData();
  std::vector<StockItem> items = settings.stocks;
  String key = settings.finnhubKey;
  std::vector<StockQuote> previous = dataStore.stocks;
  unlockData();

  // Until NTP has set the clock, time(nullptr) is near 1970, so we can't tell whether the
  // market is open: don't show CLOSED, and check again soon instead of in 30 minutes.
  bool clockSet = time(nullptr) >= 1700000000;

  std::vector<StockQuote> fresh;
  bool anyOpen = false;
  for (auto& item : items) {
    StockQuote q;
    q.symbol = item.symbol;
    q.label = item.label;
    if (!fetchQuote(item.symbol, key, q)) {
      // keep showing the last good value rather than blanking the screen
      for (auto& p : previous) {
        if (p.symbol == item.symbol) { q = p; q.label = item.label; break; }
      }
    }
    if (!clockSet) q.marketOpen = true;
    anyOpen |= q.marketOpen;
    fresh.push_back(q);
  }

  lockData();
  dataStore.stocks = fresh;
  dataStore.stocksUpdatedMs = millis();
  dataStore.version++;
  unlockData();
  return anyOpen ? 60 * 1000 : 30 * 60 * 1000;
}

// Compares the last two fetches of each game that was live and decides what to celebrate:
//   football:   every score; 6+ points at once (a touchdown) is a Big one. The extra point
//               or two-point try right after a touchdown is not celebrated again.
//   baseball:   every run.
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
  unlockData();

  // One scoreboard request per league, shared by every team in it.
  std::map<String, std::vector<Game>> boards;
  std::map<String, bool> boardOk;
  for (auto& t : teams) {
    if (boardOk.count(t.league)) continue;
    std::vector<Game> games;
    boardOk[t.league] = fetchScoreboard(t.league, games);
    boards[t.league] = games;
  }

  // Upcoming games more than 7 days away aren't shown, so an off-season team (whose
  // "next game" may be months off, e.g. spring training) drops out of the rotation.
  // Until the clock is set we can't tell, so nothing is left out.
  time_t nowUtc = time(nullptr);
  bool clockSet = nowUtc >= 1700000000;
  auto tooFarOff = [&](const Game& g) {
    return clockSet && g.state == "pre" && g.start - nowUtc > 7 * 86400;
  };

  std::vector<Game> result;
  auto addOnce = [&](const Game& g) {
    if (tooFarOff(g)) return;
    for (auto& r : result) if (r.eventId == g.eventId) return;
    result.push_back(g);
  };

  for (auto& t : teams) {
    bool found = false;
    const std::vector<Game>& source = boardOk[t.league] ? boards[t.league] : previous;
    for (auto& g : source) {
      if (g.league == t.league && (g.home.id == t.id || g.away.id == t.id)) {
        addOnce(g);
        found = true;
        break;
      }
    }
    if (found) continue;

    String cacheKey = t.league + "/" + t.id;
    auto it = nextGameCache.find(cacheKey);
    if (it == nextGameCache.end() || millis() - it->second.fetchedMs > 60 * 60 * 1000) {
      NextGameCache entry;
      entry.found = fetchNextGame(t.league, t.id, entry.game);
      entry.fetchedMs = millis();
      nextGameCache[cacheKey] = entry;
      it = nextGameCache.find(cacheKey);
    }
    if (it->second.found) addOnce(it->second.game);
  }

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
  uint32_t nextStocks = 0, nextSports = 0, nextMarkets = 0, nextWeather = 0, nextMovers = 0;
  String lastWeatherKey;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      bool force = refreshRequested;
      refreshRequested = false;
      if (force) nextGameCache.clear();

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
      if (stocksOn && (force || (int32_t)(now - nextStocks) >= 0)) nextStocks = millis() + refreshStocks();
      if (sportsOn && (force || (int32_t)(now - nextSports) >= 0)) nextSports = millis() + refreshSports();
      if (marketsOn && (force || (int32_t)(now - nextMarkets) >= 0)) nextMarkets = millis() + refreshMarketSessions();
      if (moversOn && (force || (int32_t)(now - nextMovers) >= 0)) nextMovers = millis() + refreshMovers();
      if (weatherOn && (force || !nextWeather || (int32_t)(now - nextWeather) >= 0)) nextWeather = millis() + refreshWeather();
      otaTick();  // firmware updates from GitHub, every 6 hours
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void startDataTask() {
  xTaskCreatePinnedToCore(dataTask, "data", 16384, nullptr, 1, nullptr, 0);
}
