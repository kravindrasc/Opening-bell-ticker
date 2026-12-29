// LED Ticker — stocks + live scores on a 64x32 HUB75 panel.
//
// Boot:   panel on -> join WiFi (or open the "Ticker-Setup" hotspot) -> sync clock
//         -> start settings page at http://<hostname>.local -> start fetching data.
// Loop:   rotate through screens (one per stock / per watched team's game),
//         serve the settings page, apply brightness / night mode.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ESPmDNS.h>
#include <time.h>
#include <algorithm>
#include "settings.h"
#include "data.h"
#include "display.h"
#include "screens.h"
#include "holidays.h"
#include "web.h"
#include "diag.h"
#include "markets.h"
#include "weather.h"
#include "movers.h"
#include "ota.h"
#include "globe.h"
#include "worldtime.h"
#include "preview.h"
#include "flight.h"
#include "netwatch.h"

static const char* SETUP_AP = "Ticker-Setup";
static const char* MOVERS_KEY = "#movers";    // the biggest movers tape
static const char* MARKETS_KEY = "#markets";  // the world markets screen ('#' is never in a symbol)
static const char* WORLDTIME_KEY = "#worldtime";  // the world time screen
static const char* CLOCK_KEY = "#clock";      // the clock screen
static const char* FLIGHT_KEY = "#flight";    // the flight tracker (while a flight is tracked: flight.h)
static const char* WEATHER_KEY = "#weather";        // weather now (always, when weather is on)
static const char* WEATHER_HOURS_KEY = "#wx-hours";  // optional: the next hours
static const char* WEATHER_DAYS_KEY = "#wx-days";    // optional: the next three days

struct Card {
  bool isGame = false;
  String key;  // stock symbol, ESPN event id, or one of the # keys above; blank = the "No data" message
  bool same(const Card& o) const { return isGame == o.isGame && key == o.key; }
};

// The marquee: each item is a slide. A slide holds for `rotateSeconds`, then the panel
// scrolls left at a steady `scrollSpeed` until the next slide is in place.
// The current and next slides are drawn into their own canvases first, then slid across.
enum class Phase { Boot, Hold, Scroll };
static const int SLIDE_GAP = 4;  // blank columns between slides while scrolling
// Every slide between screens is eased with smootherstep (display.h): it starts and stops
// with no jolt. That takes this much longer than the scroll speed alone would, so the top
// speed in the middle stays about where a plain eased slide had it. Slides to and from the
// globe take longer still, so the turning globe doesn't look rushed.
static const float SLIDE_STRETCH = 1.15f;
static const float GLOBE_SLIDE_STRETCH = 1.3f;
// How long an ordinary slide (not to or from the globe) takes at the scroll speed.
static float slideSeconds() {
  return (PANEL_W + SLIDE_GAP) / (float)max(10, (int)settings.scrollSpeed) * SLIDE_STRETCH;
}
// Long runs (the movers tape, a full name) speed up and slow down over this long at each end.
static const float TAPE_RAMP_MS = 1000, NAME_RAMP_MS = 700;
static const uint32_t ROLL_MS = 400;  // how long a changed number takes to roll into place
// The holiday clock's opening animation: seconds since the clock appeared, -1 once it's done
// (drawn still). 0 while another card shows, so a clock scrolling in shows the first frame.
static float clockAnimT = 0;
// Indices trend: seconds since the index on screen (trendKey) started sliding in (or appeared,
// when it didn't slide): its chart draws itself, then its end point flashes. Any other index
// is drawn with an empty chart. trendStartMs is when that clock started; trendFromSlide says
// it started with the slide, so the hold that follows carries it on rather than restarting.
static float trendT = 0;
static String trendKey;
static uint32_t trendStartMs = 0;
static bool trendFromSlide = false;
// The movers tape: how far it has moved (pixels) and the length of one lap (from the last draw).
static float moversOffset = 0;
// Stocks with "show the dollar change too": how far the change row has slid from the
// percentage (0) to the dollar change (1), and which stock that belongs to. Every other
// card, including a stock about to scroll in, is drawn showing its percentage.
// Full names: how far the symbol (or both teams' abbreviations) has run toward the name, in
// pixels, for the same card (changeSwapKey).
static float changeSwap = 0;
static int nameOffset = 0;
// The movers tape's laps in a turn: at least one, and at least the hold time's worth.
static int moversLap = 0;
static uint32_t tapeFor = 0;   // the turn (phaseStart) tapeAlone was worked out for
static bool tapeAlone = false;  // the tape is the only screen: it runs on without easing
static int tapeLaps(uint32_t holdMs, int speed) {
  uint32_t lapMs = max<uint32_t>(1, (uint32_t)moversLap * 1000 / speed);
  return max<uint32_t>(1, (holdMs + lapMs - 1) / lapMs);
}
static String changeSwapKey;
// The globe (World markets, style Globe): seconds since it appeared. 0 while another card
// shows, so a globe scrolling in shows its first frame.
static float globeT = 0;
// The flight tracker: seconds since its screen arrived (0 while it slides in: the route then
// draws itself in, as the charts do). Set from the turn's start, so it draws in again each turn.
static float flightT = 0;
static bool previewing = false;  // drawing for the settings page (previewFrame)
// When the globe's clock started (its first stop), and whether that's been set for the
// globe now showing. Kept apart from phaseStart so that, as the only screen, it keeps
// turning smoothly when its turn restarts, and so it carries on while scrolling out.
static uint32_t globeStart = 0;
static bool globeShowing = false;
// Sliding out: when it left, on its clock, and seconds since (-1 = not sliding out).
static float globeLeaveAt = 0;
static float globeLeaving = -1;
// A card drawn as the turning globe: World markets or World time, each with style Globe.
static bool isGlobeCard(const Card& c) {
  if (c.isGame || (c.key != MARKETS_KEY && c.key != WORLDTIME_KEY)) return false;
  lockData();
  bool on = c.key == MARKETS_KEY ? settings.marketsStyle == 1 : settings.worldTimeStyle == 1;
  unlockData();
  return on;
}
// The globe's look for a card (World time: the places it visits).
static GlobeLook globeLook(const Card& c) {
  GlobeLook l;
  lockData();
  if (c.key == WORLDTIME_KEY) {
    l.worldTime = true;
    for (auto& z : settings.worldZones) {
      int i = worldZoneIndex(z.zone);
      if (i < 0 || l.zoneCount >= WORLD_TIME_MAX) continue;
      l.labels[l.zoneCount] = z.label.isEmpty() ? String(WORLD_ZONES[i].id) : z.label;
      bool own = !z.city.isEmpty() && !isnan(z.lat) && !isnan(z.lon);  // (a city of their own)
      l.lats[l.zoneCount] = own ? z.lat : WORLD_ZONES[i].lat;
      l.lons[l.zoneCount] = own ? z.lon : WORLD_ZONES[i].lon;
      l.zones[l.zoneCount++] = i;
    }
  }
  l.land = settings.globeLand;
  l.landLevel = settings.globeLandLevel;
  l.sea = settings.globeSea;
  l.seaLevel = settings.globeSeaLevel;
  l.closedRed = settings.globeClosed == 1;
  l.markets = settings.globeMarkets;
  l.outline = settings.globeOutline;
  unlockData();
  return l;
}

static Phase phase = Phase::Boot;
static uint32_t phaseStart = 0;
static Card current, upcoming;
static Canvas* curSlide = nullptr;
static Canvas* nextSlide = nullptr;
static uint32_t bootInfoUntil = 0;
volatile float lastScrollFps = 0;  // shown on /api/status, to check the animation is smooth
volatile float lastScrollMaxGapMs = 0;  // longest pause between two frames of the last scroll

// ---------- score celebrations ----------
// When a watched game's score changes, the ticker jumps to that game and plays an effect:
//   - A dotted border runs around the edge of the panel, alternating between the two halves
//     of its pixels. GREEN if one of the owner's teams scored, RED if the opponent did.
//     It's drawn at full brightness whatever the brightness setting (see renderCard).
//   - Football scores and baseball runs: the scoring team's row also flashes in its team
//     color. Touchdowns (Big) get a faster border. Both last 5s.
//   - Basketball (lead changes / final): the score blinks yellow, with the border, for 3s.
// Afterwards the new score stays yellow, and the game holds for at least 10s.
struct ActiveCelebration {
  bool on = false;
  ScoreEvent event;
  uint32_t start = 0;
};
static ActiveCelebration cel;
static bool celAfterScroll = false;  // start the celebration once we've scrolled to the game
static ScoreEvent pendingEvent;
static const uint32_t CELEBRATION_HOLD_MS = 10000;
// In "Only show live games" mode, each live game holds this long before the next one.
static const uint32_t LIVE_HOLD_MS = 20000;

struct BorderLook {
  int phase = 0;  // 0 = no border, 1 / 2 = which half of the dotted border is lit
  bool ours = true;
};

static uint32_t flashLength(const ScoreEvent& e) { return e.level == Celebration::Subtle ? 3000 : 5000; }

// Is the score border showing right now? (The panel runs at full brightness while it is.)
static bool borderActive(uint32_t now, const Card& current) {
  return cel.on && current.isGame && current.key == cel.event.eventId && now - cel.start < flashLength(cel.event);
}

// Works out what the celebrating game should look like right now. Returns a number that
// changes whenever the picture changes, so the loop knows when to redraw.
static int celebrationLook(uint32_t now, GameHighlight& hl, BorderLook& border) {
  hl = GameHighlight();
  border = BorderLook();
  if (!cel.on) return -1;
  uint32_t e = now - cel.start;
  hl.side = cel.event.home ? GameHighlight::Home : GameHighlight::Away;
  border.ours = cel.event.ours;
  bool subtle = cel.event.level == Celebration::Subtle;
  if (e < flashLength(cel.event)) {
    uint32_t borderStep = cel.event.level == Celebration::Big ? 150 : 250;
    uint32_t rowStep = subtle ? 300 : 400;
    border.phase = 1 + (e / borderStep) % 2;
    if (subtle) hl.style = (e / rowStep) % 2 == 0 ? GameHighlight::ScoreYellow : GameHighlight::Plain;
    else hl.style = (e / rowStep) % 2 == 0 ? GameHighlight::Solid : GameHighlight::Plain;
    return (int)((e / borderStep) * 100 + e / rowStep);
  }
  hl.style = GameHighlight::ScoreYellow;
  return 999999;
}

static void startCelebration(const ScoreEvent& e, uint32_t now) {
  cel.on = true;
  cel.event = e;
  cel.start = now;
}

static uint8_t targetBrightness();

// Stocks with "show the dollar change too": how far the change row has slid (0-1) `ms` into
// the stock's turn on screen. Its timeline:
//   15% buffer | percentage | slide | dollar change | 15% buffer
// The slide moves at the scroll speed and sits in the middle, with the percentage and the
// dollar change sharing the rest equally, so it never moves while screens change.
static float swapAt(float ms, uint32_t holdMs, int speed, int swapDist) {
  float span = holdMs * 0.70f;                                    // between the two buffers
  float slideMs = min(swapDist * 1000.0f / speed * SLIDE_STRETCH, span * 0.5f);
  float start = holdMs * 0.5f - slideMs / 2;                      // centred in the hold
  return smootherstep((ms - start) / slideMs);                    // eased like a screen slide
}

// A stock's or game's turn on screen, with full names and/or the dollar change on:
//   1 s still | the name runs across and back, at the scroll speed (easing in and out:
//   easedRun) | the swap (swapAt) in the rest
// The turn grows to fit: the name gets 1.5 s after it settles, and the swap at least 3 s plus
// its slide. `nameLap` / `swapDist` = 0 when that part is off.
struct TurnLook { int nameOffset = 0; float swap = 0; uint32_t holdMs = 0; };
static const uint32_t NAME_DELAY_MS = 1000, NAME_AFTER_MS = 1500, SWAP_MIN_MS = 3000;
static TurnLook turnAt(float ms, uint32_t holdMs, int speed, int nameLap, int swapDist) {
  TurnLook r;
  r.holdMs = holdMs;
  float nameEnd = 0;
  if (nameLap > 0) {
    r.nameOffset = (int)lroundf(easedRun(ms - NAME_DELAY_MS, nameLap, speed, NAME_RAMP_MS));
    nameEnd = NAME_DELAY_MS + easedRunMs(nameLap, speed, NAME_RAMP_MS);
    r.holdMs = max<uint32_t>(holdMs, (uint32_t)(nameEnd + NAME_AFTER_MS));
  }
  if (swapDist > 0) {
    uint32_t rest = r.holdMs - (uint32_t)nameEnd;
    if (nameLap > 0) rest = max<uint32_t>(rest, SWAP_MIN_MS + (uint32_t)(swapDist * 1000.0f / speed));
    r.swap = swapAt(ms - nameEnd, rest, speed, swapDist);
    r.holdMs = (uint32_t)nameEnd + rest;
  }
  return r;
}

// ---------- rotation ----------

// The world markets screen, unless it's set to show only while US markets are closed
// and the NYSE is open right now.
static bool showMarketsScreen() {
  if (!settings.marketsEnabled) return false;
  if (!settings.marketsWhenUsClosed) return true;
  Market m[MARKET_COUNT];
  marketStatus(time(nullptr), m);
  return !m[NYSE_INDEX].open;
}

// True while "Only show live games while one is on" is in effect (a watched game is live).
// Call with the data lock held.
static bool liveOnlyModeLocked() {
  if (!settings.sportsEnabled || !settings.focusLive) return false;
  for (auto& g : dataStore.games) {
    if (g.state == "in") return true;
  }
  return false;
}

// The stocks taking their turn this time around (stockpick.h). They're picked as the rotation
// comes around to the stocks and then kept until the last has shown: prices keep changing, and
// picking again at each stock could skip some, or never get past them to the other screens.
static std::vector<String> stockTurn;
static String stockTurnLast;     // the last one that took a turn, when they take turns...
static String stockResumeAfter;  // ...and once it has shown: where the next time around starts
static uint32_t stockTurnRules = 0;

// Changes when the list or the rule does (a saved setting then applies right away).
static uint32_t stockRulesLocked() {
  uint32_t h = 2166136261u;
  auto add = [&](const void* p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t*)p)[i]) * 16777619u; };
  const StockRule& r = settings.stockRule;
  int v[] = {r.show, (int)lroundf(r.minMove * 100), r.direction, r.top, r.batch, settings.stocksEnabled};
  add(v, sizeof(v));
  for (auto& q : dataStore.stocks) add(q.symbol.c_str(), q.symbol.length() + 1);
  for (auto& s : settings.stocks) if (s.always) add(s.symbol.c_str(), s.symbol.length() + 1);
  return h;
}

static void pickStockTurnLocked() {
  stockTurnRules = stockRulesLocked();
  stockTurn.clear();
  std::vector<StockState> all;
  int from = 0;
  for (auto& q : dataStore.stocks) {
    StockState s;
    s.ok = q.ok;
    s.pct = q.changePct;
    for (auto& item : settings.stocks) if (item.symbol == q.symbol) { s.always = item.always; break; }
    all.push_back(s);
    if (q.symbol == stockResumeAfter) from = all.size();
  }
  int last;
  for (int i : pickStocks(all, settings.stockRule, from, last)) stockTurn.push_back(dataStore.stocks[i].symbol);
  stockTurnLast = last >= 0 ? dataStore.stocks[last].symbol : String();
}

static bool isStockCard(const Card& c) { return !c.isGame && !c.key.isEmpty() && !c.key.startsWith("#"); }

static std::vector<Card> buildCards() {
  std::vector<Card> list;
  lockData();
  bool onlyLive = liveOnlyModeLocked();

  bool clockSet = time(nullptr) >= 1700000000;  // no clock screen until NTP has set the time

  // The kinds of screen go in the order chosen on the settings page.
  for (auto& kind : settings.screenOrder) {
    if (kind == "clock") {
      if (settings.clockEnabled && !onlyLive && clockSet) list.push_back({false, CLOCK_KEY});
    } else if (kind == "weather") {
      if (settings.weatherEnabled && !onlyLive && weather.ok) {
        list.push_back({false, WEATHER_KEY});
        if (settings.weatherHours) list.push_back({false, WEATHER_HOURS_KEY});
        if (settings.weatherDays) list.push_back({false, WEATHER_DAYS_KEY});
      }
    } else if (kind == "movers") {
      if (settings.moversEnabled && !onlyLive && movers.ok) list.push_back({false, MOVERS_KEY});
    } else if (kind == "markets") {
      if (!onlyLive && showMarketsScreen()) list.push_back({false, MARKETS_KEY});
    } else if (kind == "flight") {
      if (!onlyLive && clockSet && flightShown(flight)) list.push_back({false, FLIGHT_KEY});
    } else if (kind == "worldtime") {
      if (settings.worldTimeEnabled && !onlyLive && clockSet && !settings.worldZones.empty()) list.push_back({false, WORLDTIME_KEY});
    } else if (kind == "stocks") {
      if (settings.stocksEnabled && !onlyLive) {
        for (auto& sym : stockTurn) {
          for (auto& q : dataStore.stocks) if (q.symbol == sym) { list.push_back({false, sym}); break; }
        }
      }
    } else if (kind == "games") {
      if (settings.sportsEnabled) {
        for (auto& g : dataStore.games) {
          if (!onlyLive || g.state == "in") list.push_back({true, g.eventId});
        }
      }
    }
  }
  // No stock fits the rule and no other screen is on: the biggest move beats a "No data" screen.
  if (list.empty() && settings.stocksEnabled && !onlyLive && !dataStore.stocks.empty()) {
    const StockQuote* best = &dataStore.stocks[0];
    for (auto& q : dataStore.stocks) if (q.ok && (!best->ok || fabsf(q.changePct) > fabsf(best->changePct))) best = &q;
    list.push_back({false, best->symbol});
  }
  unlockData();
  return list;
}

// The item after `after` in the rotation (the first one if `after` is gone).
static Card cardAfter(const Card& after) {
  lockData();
  auto inTurn = [&] { return isStockCard(after) && std::find(stockTurn.begin(), stockTurn.end(), after.key) != stockTurn.end(); };
  if (!inTurn() || stockRulesLocked() != stockTurnRules) pickStockTurnLocked();
  bool turnDone = inTurn() && stockTurn.back() == after.key;
  std::vector<Card> list = buildCards();
  Card next = list.empty() ? Card() : list[0];
  bool found = false;
  for (size_t i = 0; i < list.size() && !found; i++) {
    if (list[i].same(after)) { next = list[(i + 1) % list.size()]; found = true; }
  }
  if (!found && isStockCard(after)) {  // a changed setting just took it out: on to the ones that are in
    for (auto& c : list) if (isStockCard(c)) { next = c; break; }
  }
  if (turnDone) {
    if (!stockTurnLast.isEmpty()) stockResumeAfter = stockTurnLast;
    if (isStockCard(next)) {  // nothing but stocks in the rotation: straight into the next turn
      pickStockTurnLocked();
      list = buildCards();
      if (!list.empty()) next = list[0];
    }
  }
  unlockData();
  return next;
}

// Draws a card from the latest data into a slide canvas.
static void renderCard(const Card& c, Canvas* slide) {
  lockData();
  setTextTint(settings.textColorOn ? settings.textColor : 0xFFFFFF);
  unlockData();
  setTarget(slide);
  bool drawn = false;
  BorderLook border;
  if (c.key == CLOCK_KEY) {
    drawClock(clockAnimT);
    drawn = true;
  } else if (c.key == MOVERS_KEY) {
    lockData();
    MoversData m = movers;
    int style = settings.moversStyle, count = settings.moversCount;
    unlockData();
    if (m.ok) {
      moversLap = drawMovers(m, style, count, moversOffset);
      drawn = true;
    }
  } else if (c.key == MARKETS_KEY || c.key == WORLDTIME_KEY) {
    if (isGlobeCard(c) && globeLeaving >= 0) drawGlobeLeaving(globeT, globeLeaving, globeLook(c));
    else if (isGlobeCard(c)) drawGlobe(globeT, globeLook(c));
    else if (c.key == MARKETS_KEY) drawMarkets();
    else {
      lockData();
      std::vector<WorldTimeItem> zones = settings.worldZones;
      unlockData();
      drawWorldTime(zones);
    }
    drawn = true;
  } else if (c.key == FLIGHT_KEY) {
    lockData();
    FlightInfo f = flight;
    GlobeLook l;
    l.land = settings.globeLand;
    l.landLevel = settings.globeLandLevel;
    l.sea = settings.globeSea;
    l.seaLevel = settings.globeSeaLevel;
    l.outline = settings.globeOutline;
    unlockData();
    if (!flightShown(f) && previewing) {  // the settings page's preview, with no flight tracked: an example
      time_t now = time(nullptr);
      f.phase = FlightPhase::EnRoute;
      f.label = "B6 515"; f.from = "JFK"; f.to = "SJC";
      f.fromLat = 40.64f; f.fromLon = -73.78f; f.toLat = 37.36f; f.toLon = -121.93f;
      f.depUtc = now - 3 * 3600; f.arrUtc = now + 108 * 60; f.departed = true;
    }
    if (flightShown(f)) {
      drawFlight(flightT, f, l);
      drawn = true;
    }
  } else if (c.key == WEATHER_KEY || c.key == WEATHER_HOURS_KEY || c.key == WEATHER_DAYS_KEY) {
    lockData();
    WeatherData w = weather;
    unlockData();
    if (w.ok) {
      if (c.key == WEATHER_KEY) drawWeatherNow(w);
      else if (c.key == WEATHER_HOURS_KEY) drawWeatherHours(w);
      else drawWeatherDays(w);
      drawn = true;
    }
  } else if (!c.key.isEmpty()) {
    lockData();
    if (c.isGame) {
      GameHighlight hl;
      if (cel.on && cel.event.eventId == c.key) celebrationLook(millis(), hl, border);
      for (auto& g : dataStore.games) {
        if (g.eventId == c.key) { Game copy = g; unlockData(); drawGame(copy, hl, c.key == changeSwapKey ? nameOffset : 0); drawn = true; break; }
      }
    } else {
      for (auto& q : dataStore.stocks) {
        if (q.symbol == c.key) { StockQuote copy = q; unlockData(); drawStock(copy, c.key == changeSwapKey ? changeSwap : 0, c.key == changeSwapKey ? nameOffset : 0, c.key == trendKey ? trendT : 0); drawn = true; break; }
      }
    }
    if (!drawn) unlockData();
  }
  if (!drawn) drawMessage("No data", settings.hostname + ".local", WiFi.localIP().toString());
  if (drawn && border.phase) {
    // The panel switches to full brightness while the border shows, so dim everything
    // else in software to the normal brightness, then draw the border at full strength.
    dimCanvas(slide, targetBrightness());
    drawBorder(slide, border.phase, border.ours ? rgb(0, 255, 0) : rgb(255, 0, 0));
  }
  setTarget(nullptr);
}

// ---------- screen previews for the settings page (preview.h) ----------
// The web task fills in `job` and sets previewState to Requested; the display task draws the
// frames and sets it to Done. Each side only touches the job while the state says it's theirs.
enum : int { PreviewIdle, PreviewRequested, PreviewDone };
static volatile int previewState = PreviewIdle;
static PreviewRequest job;
static uint8_t* previewBuf = nullptr;  // PSRAM: frames as they're drawn (see preview.h)
static size_t previewBytes = 0;
static int previewCount = 0, previewDrawn = 0, previewLap = 0;
static uint32_t previewHold = 0;  // a stock's or game's turn, when names or the swap make it longer
static const size_t PREVIEW_FRAME_BYTES = 2 + PANEL_W * PANEL_H * 2;

// What a preview may change: how screens look, not what they show or where data comes from.
static void copyLook(Settings& to, const Settings& from) {
  to.textColorOn = from.textColorOn; to.textColor = from.textColor;
  to.clockColorOn = from.clockColorOn; to.clockColor = from.clockColor;
  to.sparkline = from.sparkline; to.changeSwap = from.changeSwap;
  to.stockNames = from.stockNames; to.teamNames = from.teamNames; to.indexStyle = from.indexStyle;
  to.stockLayout = from.stockLayout;
  to.marketsStyle = from.marketsStyle; to.globeOutline = from.globeOutline;
  to.globeLand = from.globeLand; to.globeLandLevel = from.globeLandLevel;
  to.globeSea = from.globeSea; to.globeSeaLevel = from.globeSeaLevel;
  to.globeClosed = from.globeClosed; to.globeMarkets = from.globeMarkets;
  to.worldTimeStyle = from.worldTimeStyle; to.worldZones = from.worldZones;
  to.moversStyle = from.moversStyle; to.moversCount = from.moversCount;
  to.boldText = from.boldText; to.rotateSeconds = from.rotateSeconds; to.scrollSpeed = from.scrollSpeed;
}

// One frame of the job, `i` frames in, drawn with the job's look. The rotation's own state
// (how far the globe has turned, the tape has moved...) is put back afterwards.
static void previewFrame(int i, Canvas* into) {
  float t = job.t + i * job.dt;
  float keepClock = clockAnimT, keepMovers = moversOffset, keepGlobe = globeT, keepLeaving = globeLeaving;
  float keepSwap = changeSwap;
  int keepName = nameOffset;
  float keepTrend = trendT, keepDraw = trendDrawS;
  String keepTrendKey = trendKey;
  String keepSwapKey = changeSwapKey;
  int keepLap = moversLap;
  bool keepCel = cel.on;

  lockData();  // (held across the drawing, so nothing sees the preview's settings meanwhile)
  Settings saved;
  copyLook(saved, settings);
  copyLook(settings, job.look);
  int speed = max(10, (int)settings.scrollSpeed);
  clockAnimT = t < HOLIDAY_ANIM_MS / 1000.0f ? max(0.0f, t) : -1;
  moversOffset = max(0.0f, t) * speed;
  globeT = t;
  float keepFlight = flightT;
  flightT = max(0.0f, t);
  previewing = true;
  globeLeaving = job.leaving >= 0 ? job.leaving + i * job.dt : -1;
  changeSwap = 0;
  nameOffset = 0;
  changeSwapKey = "";
  trendKey = job.key;
  trendT = max(0.0f, t + job.slide);
  trendDrawS = trendDrawFor(slideSeconds());
  int lap = 0, dist = 0;
  if (job.game) {
    for (auto& g : dataStore.games) if (g.eventId == job.key) lap = gameNameLap(g);
  } else {
    for (auto& q : dataStore.stocks) {
      if (q.symbol != job.key) continue;
      lap = stockNameLap(q);
      if (settings.changeSwap) dist = stockSwapDistance(q);
    }
  }
  if (lap > 0 || dist > 0) {
    TurnLook tl = turnAt(max(0.0f, t) * 1000, settings.rotateSeconds * 1000UL, speed, lap, dist);
    changeSwap = tl.swap;
    nameOffset = tl.nameOffset;
    changeSwapKey = job.key;
    previewHold = tl.holdMs;
  }
  cel.on = false;
  renderCard(Card{job.game, job.key}, into);
  if (job.key == MOVERS_KEY) previewLap = moversLap;
  copyLook(settings, saved);
  unlockData();
  flightT = keepFlight;
  previewing = false;

  clockAnimT = keepClock; moversOffset = keepMovers; globeT = keepGlobe; globeLeaving = keepLeaving;
  changeSwap = keepSwap; nameOffset = keepName; changeSwapKey = keepSwapKey; trendT = keepTrend; trendDrawS = keepDraw; trendKey = keepTrendKey; moversLap = keepLap; cel.on = keepCel;
}

void previewService() {
  if (previewState != PreviewRequested) return;
  if (phase == Phase::Scroll) return;  // not while the panel slides: every frame counts there
  static Canvas* canvas = createCanvas();
  if (previewDrawn == 0) { previewCount = 0; previewLap = 0; previewHold = 0; }
  // A few frames per pass, about 10 ms' worth (a globe is one), so the panel keeps its pace.
  uint32_t start = millis();
  do {
    previewFrame(previewDrawn, canvas);
    const uint16_t* px = canvas->getBuffer();
    uint8_t* last = previewBuf + 8 + (previewCount - 1) * PREVIEW_FRAME_BYTES;
    if (previewCount > 0 && memcmp(last + 2, px, PANEL_W * PANEL_H * 2) == 0) {
      uint16_t rep;
      memcpy(&rep, last, 2);
      rep++;
      memcpy(last, &rep, 2);
    } else {
      uint8_t* f = previewBuf + 8 + previewCount * PREVIEW_FRAME_BYTES;
      uint16_t rep = 1;
      memcpy(f, &rep, 2);
      memcpy(f + 2, px, PANEL_W * PANEL_H * 2);
      previewCount++;
    }
    previewDrawn++;
  } while (previewDrawn < job.n && millis() - start < 10);
  if (previewDrawn < job.n) return;
  // Header: frame count, tape lap, the card's turn in 10 ms steps (0 = the usual), 2 spare bytes.
  uint16_t h[4] = {(uint16_t)previewCount, (uint16_t)previewLap, (uint16_t)min<uint32_t>(65535, previewHold / 10), 0};
  memcpy(previewBuf, h, 8);
  previewBytes = 8 + previewCount * PREVIEW_FRAME_BYTES;
  previewState = PreviewDone;
}

const uint8_t* previewRender(const PreviewRequest& req, size_t& bytes, int& count, int& lap, uint32_t timeoutMs) {
  if (previewState == PreviewDone) previewState = PreviewIdle;  // a late answer nobody waited for
  if (previewState != PreviewIdle) return nullptr;               // still drawing that one
  if (!previewBuf) previewBuf = (uint8_t*)ps_malloc(8 + PREVIEW_MAX_FRAMES * PREVIEW_FRAME_BYTES);
  if (!previewBuf) return nullptr;
  job = req;
  job.n = constrain(job.n, 1, PREVIEW_MAX_FRAMES);
  job.dt = constrain(job.dt, 0.0f, 10.0f);
  previewDrawn = 0;
  previewState = PreviewRequested;
  for (uint32_t t0 = millis(); previewState != PreviewDone; vTaskDelay(pdMS_TO_TICKS(3))) {
    if (millis() - t0 > timeoutMs) return nullptr;
  }
  bytes = previewBytes;
  count = previewCount;
  lap = previewLap;
  previewState = PreviewIdle;
  return previewBuf;
}

static void showMessage(const String& l1, const String& l2 = "", const String& l3 = "", uint16_t color = 0xFFFF) {
  setTarget(nullptr);
  drawMessage(l1, l2, l3, color);
  show();
}

// ---------- brightness / night mode ----------

bool isNightNow() {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;  // clock not set yet
  struct tm t;
  localtime_r(&now, &t);
  lockData();
  bool enabled = settings.nightEnabled;
  int h = t.tm_hour, s = settings.nightStart, e = settings.nightEnd;
  unlockData();
  if (!enabled || s == e) return false;
  return s < e ? (h >= s && h < e) : (h >= s || h < e);  // handles 22 -> 7 wrap
}

static uint8_t targetBrightness() {
  if (previewBrightness >= 0) return previewBrightness;
  bool night = isNightNow();
  lockData();
  uint8_t b = night ? settings.nightBrightness : settings.brightness;
  unlockData();
  return b;
}

// ---------- boot loading bar ----------
// While setup() waits on WiFi, the clock and the first data, a separate task keeps the
// loading bar moving. Each boot step sets where the bar should be (`bootDone`) and how far
// it may creep while that step is still waiting (`bootCap`), so it never looks frozen but
// only gets near the end once the work is actually done.

static volatile float bootDone = 0, bootCap = 0;
static volatile bool bootAnimating = false, bootAnimStopped = true;
static char bootLine1[24], bootLine2[24];  // fixed buffers: no allocation inside the critical section
static uint16_t bootColor = 0xFFFF;
static portMUX_TYPE bootMux = portMUX_INITIALIZER_UNLOCKED;

static void bootTask(void*) {
  float shown = 0;
  uint32_t last = millis();
  while (bootAnimating) {
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    float done = bootDone, cap = bootCap;
    if (shown < done) shown = min(done, shown + dt * 1.5f);          // catch up quickly
    else if (shown < cap) shown += (cap - shown) * min(1.0f, dt * 0.15f);  // creep, slowing down
    portENTER_CRITICAL(&bootMux);
    char l1[24], l2[24];
    strlcpy(l1, bootLine1, sizeof(l1));
    strlcpy(l2, bootLine2, sizeof(l2));
    uint16_t color = bootColor;
    portEXIT_CRITICAL(&bootMux);
    setTarget(nullptr);
    drawBootScreen(l1, l2, shown, color);
    show();
    vTaskDelay(pdMS_TO_TICKS(30));
  }
  bootAnimStopped = true;
  vTaskDelete(nullptr);
}

// Moves the bar to `done` (0-1) and lets it creep toward `cap` until the next step.
static void bootStep(const String& l1, const String& l2, float done, float cap, uint16_t color = 0xFFFF) {
  portENTER_CRITICAL(&bootMux);
  strlcpy(bootLine1, l1.c_str(), sizeof(bootLine1));
  strlcpy(bootLine2, l2.c_str(), sizeof(bootLine2));
  bootColor = color;
  portEXIT_CRITICAL(&bootMux);
  bootDone = done;
  bootCap = cap;
  if (!bootAnimating) {
    bootAnimating = true;
    bootAnimStopped = false;
    xTaskCreatePinnedToCore(bootTask, "boot", 4096, nullptr, 1, nullptr, 1);
  }
}

// Stops the animation (waiting for its last frame) so something else can use the panel.
static void bootStop() {
  bootAnimating = false;
  while (!bootAnimStopped) delay(5);
}

// ---------- setup ----------

// WiFiManager handles first-time setup (the "Ticker-Setup" hotspot). It's created once and
// never deleted: it registers a WiFi event handler, and deleting it while WiFi events are
// being delivered on another task can leave that handler pointing at freed memory.
static WiFiManager* wifiManager = nullptr;

static void connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(settings.hostname.c_str());
  // No WiFi power saving (on by default): the radio naps between the router's signals and can
  // miss requests, so the settings page and ticker.local stop answering. It's plugged in anyway.
  WiFi.setSleep(false);
  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    // (While it's down it retries every few seconds: log each reason once, or it fills the log.)
    static int lastReason = -1;
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
      int reason = info.wifi_sta_disconnected.reason;
      if (reason != lastReason) diagMark("wifi: disconnected (reason %d)", reason);
      lastReason = reason;
    } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
      diagMark("wifi: got IP, signal %d", (int)WiFi.RSSI());
      lastReason = -1;
    }
    else if (event == ARDUINO_EVENT_WIFI_STA_LOST_IP) diagMark("wifi: lost IP");
  });

  wifiManager = new WiFiManager();
  WiFiManager& wm = *wifiManager;
  wm.setTitle("LED Ticker setup");
  wm.setConnectTimeout(20);  // seconds per attempt
  wm.setConnectRetries(3);   // a slow router (e.g. after a power cut) gets several chances
  bool saved = wm.getWiFiIsSaved();
  // With a home network already saved, don't sit in setup mode forever if it can't be
  // reached (the router may still be starting up): give up after 3 minutes and restart.
  if (saved) wm.setConfigPortalTimeout(180);
  wm.setAPCallback([](WiFiManager*) {
    diagMark("wifi: opened setup hotspot");
    bootStop();
    showMessage("WiFi setup", "Join WiFi:", SETUP_AP, Colors::Cyan);
  });
  diagMark("wifi: connecting (saved network: %s)", saved ? "yes" : "no");
  if (!wm.autoConnect(SETUP_AP)) {
    diagMark("wifi: could not connect, restarting");
    bootStop();
    showMessage("WiFi failed", "restarting...");
    delay(3000);
    ESP.restart();
  }
  diagMark("wifi: connected as %s", WiFi.localIP().toString().c_str());
}

static void syncClock() {
  configTzTime(settings.tz.c_str(), "pool.ntp.org", "time.google.com");
  for (int i = 0; i < 40 && time(nullptr) < 1700000000; i++) delay(250);
}

void setup() {
  Serial.begin(115200);
  delay(200);
  diagBegin();
  diagMark("boot: firmware %s", FIRMWARE_VERSION);
  Serial.printf("\nLED Ticker %s\n", FIRMWARE_VERSION);
  Serial.printf("[board] %s, flash %u MB, PSRAM %u MB\n", ESP.getChipModel(),
                ESP.getFlashChipSize() / (1024 * 1024), ESP.getPsramSize() / (1024 * 1024));

  dataInit();
  loadSettings();
  flightLoad();  // the tracked flight, if any (its own file: flight.h)

  if (!displayBegin()) Serial.println("[display] init failed — check panel wiring / pins");
  displaySetBrightness(settings.brightness);
  curSlide = createCanvas();
  nextSlide = createCanvas();
  bootStep(settings.bootMessage, "connecting...", 0.10f, 0.50f, Colors::Cyan);

  connectWifi();
  String ip = WiFi.localIP().toString();
  Serial.printf("[wifi] connected, http://%s/  (http://%s.local/)\n", ip.c_str(), settings.hostname.c_str());

  bootStep("Connected", "syncing time", 0.55f, 0.75f, Colors::Green);
  syncClock();
  diagMark("clock: %s", time(nullptr) > 1700000000 ? "set" : "not set");

  if (MDNS.begin(settings.hostname.c_str())) MDNS.addService("http", "tcp", 80);
  webBegin();  // the settings page runs on its own task, so it never stalls the animation
  startDataTask();
  netWatchBegin();  // reconnects or restarts if the connection goes bad

  // Wait for the first prices or scores (at most 15 s), so the rotation starts with data.
  bootStep("Connected", "loading data", 0.80f, 0.97f, Colors::Green);
  for (uint32_t t0 = millis(); millis() - t0 < 15000;) {
    lockData();
    bool stocksOn = settings.stocksEnabled && !settings.stocks.empty();
    bool sportsOn = settings.sportsEnabled && !settings.teams.empty();
    bool any = dataStore.stocksUpdatedMs || dataStore.sportsUpdatedMs || (!stocksOn && !sportsOn);
    unlockData();
    if (any) break;
    delay(100);
  }
  bootDone = 1.0f;
  delay(700);  // let the bar fill
  bootStop();

  // Show where the settings page lives for a few seconds.
  showMessage("Settings:", settings.hostname + ".local", ip, Colors::Cyan);
  bootInfoUntil = millis() + 8000;
  diagMark("boot: running");
}

void loop() {
  previewService();  // a screen preview for the settings page, if one is waiting
  uint32_t now = millis();

  // Brightness and night mode (checked a few times a second).
  // The panel normally runs at the user's brightness, but at full brightness while a score
  // border shows (the rest of the picture is then dimmed in software, see renderCard).
  static uint32_t lastBrightnessCheck = 0;
  static int brightness = -1;  // the user's brightness (settings / night mode / slider preview)
  static int applied = -1;     // what the panel is actually set to
  static bool blanked = false;
  if (brightness < 0 || now - lastBrightnessCheck >= 200) {
    lastBrightnessCheck = now;
    brightness = targetBrightness();
  }
  if (brightness == 0) {  // night mode: panel off
    if (applied != 0) { displaySetBrightness(0); applied = 0; }
    if (!blanked) { showMessage(""); blanked = true; }
    delay(50);
    return;
  }
  // Leaving full brightness: drop the panel back BEFORE redrawing undimmed, so there's
  // never a frame of normal content at full brightness.
  if (!borderActive(now, current) && applied != brightness) {
    displaySetBrightness(brightness);
    applied = brightness;
  }
  if (now < bootInfoUntil) { delay(20); return; }

  // Installing a firmware update (ota.cpp, on the data task): show its progress.
  lockData();
  bool installing = otaStatus.installing;
  float otaProgress = otaStatus.progress;
  String otaLatest = otaStatus.latest;
  unlockData();
  if (installing) {
    static uint32_t lastOtaDraw = 0;
    if (now - lastOtaDraw > 150) {
      lastOtaDraw = now;
      setTarget(nullptr);
      drawBootScreen("Updating", "v" + otaLatest, otaProgress, Colors::Cyan);
      show();
    }
    blanked = true;  // if the install fails, redraw the current screen afterwards
    delay(20);
    return;
  }

  lockData();
  uint32_t holdMs = settings.rotateSeconds * 1000UL;
  bool scrollOn = settings.scrollEnabled;
  bool celebrateOn = settings.celebrate && settings.sportsEnabled;
  int speed = max(10, (int)settings.scrollSpeed);
  bool swapOn = settings.changeSwap && settings.stocksEnabled;
  uint32_t version = dataStore.version;
  bool liveOnly = liveOnlyModeLocked();
  unlockData();
  long minute = time(nullptr) / 60;

  // What the slide on screen was drawn from, so a hold only redraws when something changed:
  // new data (live scores), a new minute (pre-game times), or coming back from night mode.
  static uint32_t drawnVersion = 0;
  static long drawnMinute = -1;
  static int drawnLook = -1;
  GameHighlight hlNow;
  BorderLook borderNow;
  int look = (cel.on && current.isGame && current.key == cel.event.eventId) ? celebrationLook(now, hlNow, borderNow) : -1;
  // Redrawing the card that's already on screen: numbers that changed roll into place
  // (see presentRoll). The spare slide is free while holding, so the new picture is drawn
  // there and the two swap afterwards.
  static Card drawnCard;
  static bool drawnAny = false;
  auto drawCurrent = [&]() {
    // The movers tape and the globe are redrawn every frame anyway (they move), so they never roll.
    if (drawnAny && !blanked && current.same(drawnCard) && current.key != MOVERS_KEY && current.key != MARKETS_KEY && current.key != FLIGHT_KEY && !isGlobeCard(current)) {
      renderCard(current, nextSlide);
      presentRoll(curSlide, nextSlide, ROLL_MS);
      std::swap(curSlide, nextSlide);
    } else {
      renderCard(current, curSlide);
      present(curSlide);
    }
    drawnCard = current;
    drawnAny = true;
    drawnVersion = version;
    drawnMinute = minute;
    drawnLook = look;
  };

  switch (phase) {
    case Phase::Boot:
      current = cardAfter(Card());
      drawCurrent();
      phase = Phase::Hold;
      phaseStart = now;
      break;

    case Phase::Hold: {
      // A watched team scored? Jump to that game (or celebrate here if it's already showing).
      // A celebration that's still flashing gets to finish first.
      if (!celAfterScroll && (!cel.on || now - cel.start > 6000)) {
        ScoreEvent ev;
        bool got = false, gameExists = false;
        lockData();
        if (!dataStore.scoreEvents.empty()) {
          ev = dataStore.scoreEvents.front();
          dataStore.scoreEvents.erase(dataStore.scoreEvents.begin());
          got = true;
          for (auto& g : dataStore.games) gameExists |= g.eventId == ev.eventId;
        }
        unlockData();
        if (got && celebrateOn && gameExists) {
          Card target{true, ev.eventId};
          if (current.same(target)) {
            startCelebration(ev, now);
            phaseStart = now;
            look = celebrationLook(now, hlNow, borderNow);
          } else {
            cel.on = false;
            upcoming = target;
            renderCard(upcoming, nextSlide);
            phaseStart = now;
            if (scrollOn) {
              pendingEvent = ev;
              celAfterScroll = true;
              phase = Phase::Scroll;
            } else {
              std::swap(curSlide, nextSlide);
              current = upcoming;
              drawnCard = current;  // the slide now on screen shows this card: later redraws roll
              startCelebration(ev, now);
              look = celebrationLook(now, hlNow, borderNow);
              drawCurrent();
            }
            break;
          }
        }
      }

      // Previewing a holiday or picking the clock's color on the settings page: show the
      // clock now, and redraw it as the color changes.
      Holiday holiday = clockHoliday();
      Card clockCard{false, CLOCK_KEY};
      bool colorPicking = clockColorPreviewing();
      static int32_t drawnClockColor = -1;
      if (colorPicking && current.same(clockCard) && clockColorPreview != drawnClockColor && phase == Phase::Hold) {
        drawnClockColor = clockColorPreview;
        renderCard(current, curSlide);
        present(curSlide);
      }
      if (!colorPicking) drawnClockColor = -1;
      if ((holidayPreview != Holiday::None || colorPicking) && !current.same(clockCard) && !cel.on) {
        current = clockCard;
        clockAnimT = 0;
        renderCard(current, curSlide);
        present(curSlide);
        drawnCard = current;
        phaseStart = now;
      }
      // The holiday clock's opening animation: it plays for HOLIDAY_ANIM_MS each time the
      // clock appears (or the holiday changes, e.g. a preview), then holds still.
      static Card animSeen;
      static Holiday animHoliday = Holiday::None;
      static uint32_t animStart = 0, lastAnimFrame = 0;
      if (!current.same(clockCard)) {
        clockAnimT = 0;
        animSeen = current;
      } else if (holiday == Holiday::None) {
        clockAnimT = -1;
        animSeen = current;
      } else {
        if (!animSeen.same(current) || animHoliday != holiday) {
          animSeen = current;
          animHoliday = holiday;
          animStart = now;
          clockAnimT = 0;
        }
        if (clockAnimT >= 0 && now - lastAnimFrame >= 30) {
          lastAnimFrame = now;
          uint32_t elapsed = now - animStart;
          clockAnimT = elapsed >= HOLIDAY_ANIM_MS ? -1 : elapsed / 1000.0f;
          renderCard(current, curSlide);
          present(curSlide);
        }
      }

      // The movers tape moves continuously while it's on screen (new data shows in the next frame).
      Card moversCard{false, MOVERS_KEY};
      bool tapeMoving = current.same(moversCard) && !blanked;
      if (!current.same(moversCard)) {
        moversOffset = 0;  // a tape scrolling in starts from its beginning
      } else if (tapeMoving) {
        // Whole laps, so the tape leaves where it started (see below). With other screens to
        // slide to, it eases in as it lands and out before it leaves; on its own it just runs.
        if (tapeFor != phaseStart) { tapeFor = phaseStart; tapeAlone = cardAfter(current).same(current); }
        float elapsed = now - phaseStart, off;
        if (tapeAlone || moversLap <= 0) off = elapsed * speed / 1000.0f;
        else off = easedRun(elapsed, tapeLaps(holdMs, speed) * (float)moversLap, speed, TAPE_RAMP_MS);
        if ((int)off != (int)moversOffset) {
          moversOffset = off;
          renderCard(current, curSlide);
          present(curSlide);
        }
        drawnVersion = version;
        drawnMinute = minute;
      }

      // The globe turns while it's on screen, about 30 frames a second.
      bool globeOn = isGlobeCard(current);
      bool globeMoving = globeOn && !blanked;
      if (!globeOn) {
        globeT = 0;  // (a globe scrolling in is redrawn with its own clock: see Phase::Scroll)
        globeShowing = false;
      } else if (!globeShowing) {  // (one that slid in has its clock set already: Phase::Scroll)
        globeShowing = true;
        globeStart = phaseStart;
      }
      if (globeMoving) {
        static uint32_t lastGlobeFrame = 0;
        if (now - lastGlobeFrame >= 33) {
          lastGlobeFrame = now;
          globeT = (int32_t)(now - globeStart) / 1000.0f;
          renderCard(current, curSlide);
          present(curSlide);
        }
        drawnVersion = version;
        drawnMinute = minute;
      }

      // The flight tracker: its route draws in, shimmers and the globe turns, about 30 frames a second.
      bool flightMoving = current.key == FLIGHT_KEY && !blanked;
      if (current.key != FLIGHT_KEY) flightT = 0;
      if (flightMoving) {
        static uint32_t lastFlightFrame = 0;
        if (now - lastFlightFrame >= 33) {
          lastFlightFrame = now;
          flightT = (now - phaseStart) / 1000.0f;
          renderCard(current, curSlide);
          present(curSlide);
        }
        drawnVersion = version;
        drawnMinute = minute;
      }

      // Stocks and games with full names on: the symbol runs across to the name and back;
      // stocks with the dollar change on: the change row swaps from the percentage to the
      // dollar change. Both once per turn (see turnAt), which may make the turn longer.
      bool isStock = !current.isGame && !current.key.isEmpty() && !current.key.startsWith("#");
      int swapDist = 0, lap = 0;
      bool trendCard = false, sparkCard = false;
      if ((isStock || current.isGame) && !blanked) {
        lockData();
        if (isStock) {
          for (auto& q : dataStore.stocks) if (q.symbol == current.key) {
            if (swapOn) swapDist = stockSwapDistance(q);
            lap = stockNameLap(q);
            trendCard = stockChartDraws(q);
            sparkCard = stockSparkShown(q);
            break;
          }
        } else {
          for (auto& g : dataStore.games) if (g.eventId == current.key) { lap = gameNameLap(g); break; }
        }
        unlockData();
      }
      if (cel.on && current.isGame && current.key == cel.event.eventId) lap = 0;  // the score matters more
      uint32_t turnHold = holdMs;
      if (swapDist > 0 || lap > 0) {
        TurnLook tl = turnAt(now - phaseStart, holdMs, speed, lap, swapDist);
        turnHold = tl.holdMs;
        bool sameCard = changeSwapKey == current.key;
        changeSwapKey = current.key;
        bool moved = (int)lroundf(tl.swap * swapDist) != (int)lroundf(changeSwap * swapDist) || tl.nameOffset != nameOffset;
        if (!sameCard || moved) {
          changeSwap = tl.swap;
          nameOffset = tl.nameOffset;
          if (sameCard && drawnAny && current.same(drawnCard)) {  // already on screen: just move it
            renderCard(current, curSlide);
            present(curSlide);
          }
        }
      } else {
        changeSwapKey = "";
        changeSwap = 0;
        nameOffset = 0;
      }

      // Indices trend: the chart draws itself from the moment the index starts sliding in (see
      // Phase::Scroll), each turn, then its end point keeps flashing (about 30 frames a second). A stock's sparkline flashes its
      // end point from the start.
      static uint32_t trendFor = 0, lastTrendFrame = 0;
      if (!trendCard && !sparkCard) {
        trendKey = "";
        trendT = 0;
      } else {
        if (trendKey != current.key || (trendFor != phaseStart && !trendFromSlide)) {
          trendKey = current.key;
          trendStartMs = phaseStart;
          trendT = 0;
          trendDrawS = trendDrawFor(slideSeconds());
        }
        trendFor = phaseStart;
        trendFromSlide = false;
        float e = (int32_t)(now - trendStartMs) / 1000.0f;
        if (now - lastTrendFrame >= (trendCard && e < TREND_DELAY_S + trendDrawS + TREND_TRAIL_S ? 16u : 33u)) {
          lastTrendFrame = now;
          trendT = e;
          renderCard(current, curSlide);
          present(curSlide);
        }
      }

      if (blanked || version != drawnVersion || minute != drawnMinute || look != drawnLook) drawCurrent();
      blanked = false;
      bool celebrating = cel.on && current.isGame && current.key == cel.event.eventId;
      uint32_t holdFor = turnHold;
      if (current.isGame && liveOnly) holdFor = max(holdFor, LIVE_HOLD_MS);  // live games: no need to rush
      if (celebrating) holdFor = max(holdFor, CELEBRATION_HOLD_MS);
      if ((holidayPreview != Holiday::None || colorPicking) && current.same(clockCard)) holdFor = UINT32_MAX;  // previewing: stay put
      // A color pick that just lapsed: give the clock a normal turn from now.
      static bool wasPicking = false;
      if (wasPicking && !colorPicking) phaseStart = now;
      wasPicking = colorPicking;
      if (current.same(moversCard) && moversLap > 0) {
        // Whole laps, so the tape leaves where it started (plus the time it takes to ease in and out).
        float laps = tapeLaps(holdMs, speed) * (float)moversLap;
        holdFor = tapeAlone ? (uint32_t)(laps * 1000 / speed) : (uint32_t)easedRunMs(laps, speed, TAPE_RAMP_MS);
      }
      // The globe stays until the end of its last stop (Asia), at least the usual hold, then
      // slides out as it starts turning back to the first.
      // The flight stays at least 10 seconds: long enough for its arrival time to slide over to the time left and back.
      if (current.key == FLIGHT_KEY) holdFor = max<uint32_t>(holdFor, 10000);
      if (globeOn) {
        float before = (int32_t)(phaseStart - globeStart) / 1000.0f;  // its clock when this turn began
        float leave = globeLeaveSeconds(before + holdFor / 1000.0f, globeLook(current));
        globeLeaveAt = leave;
        holdFor = (uint32_t)max(0.0f, (leave - before) * 1000);
      }
      if (now - phaseStart >= holdFor) {
        upcoming = cardAfter(current);
        if (upcoming.same(current)) {  // only one item: nothing to scroll to
          phaseStart = now;  // (the globe keeps turning: it's timed from globeStart)
          changeSwap = 0;  // its turn starts again on the percentage and the symbol
          nameOffset = 0;
          drawCurrent();
          break;
        }
        cel.on = false;  // the celebration ends when its game moves off screen
        renderCard(upcoming, nextSlide);
        phaseStart = now;
        if (scrollOn) {
          phase = Phase::Scroll;
        } else {
          std::swap(curSlide, nextSlide);
          current = upcoming;
          drawnCard = current;  // the slide now on screen shows this card: later redraws roll
          present(curSlide);
        }
      }
      bool nameMoving = (lap > 0 && nameOffset > 0 && nameOffset < lap) || (trendCard && trendT < TREND_DELAY_S + trendDrawS + TREND_TRAIL_S);
      delay(tapeMoving || globeMoving || flightMoving || nameMoving ? 2 : 20);  // moving things need smooth frames
      break;
    }

    case Phase::Scroll: {
      static int shownOffset = -1;
      static uint32_t framesAtStart = 0, lastFrameUs = 0, maxGapUs = 0;
      if (shownOffset < 0) { framesAtStart = framesPresented(); lastFrameUs = micros(); maxGapUs = 0; }
      int distance = PANEL_W + SLIDE_GAP;
      // Ease in and out (smootherstep): the move starts gently, speeds up through the middle,
      // and settles gently into place, over distance / speed seconds stretched a little (see
      // SLIDE_STRETCH). Progress is tied to the clock, so a late frame never slows it down.
      uint32_t durationMs = (uint32_t)distance * 1000 / speed;
      bool globeSlide = isGlobeCard(current) || isGlobeCard(upcoming);
      durationMs = (uint32_t)(durationMs * (globeSlide ? GLOBE_SLIDE_STRETCH : SLIDE_STRETCH));
      float t = (now - phaseStart) / (float)durationMs;
      float eased = smootherstep(t);
      int offset = (int)lroundf(eased * distance);
      if (t >= 1.0f) {
        uint32_t ms = max<uint32_t>(1, now - phaseStart);
        lastScrollFps = (framesPresented() - framesAtStart) * 1000.0f / ms;
        lastScrollMaxGapMs = maxGapUs / 1000.0f;
        if (isGlobeCard(upcoming)) {
          // The globe that slid in carries on: its clock started at -entry when the slide began.
          globeStart = phaseStart + (uint32_t)(globeEntrySeconds(globeLook(upcoming)) * 1000);
          globeShowing = true;
          globeT = (int32_t)(now - globeStart) / 1000.0f;
        }
        std::swap(curSlide, nextSlide);
        current = upcoming;
        drawnCard = current;  // the slide now on screen shows this card: later redraws roll
        if (celAfterScroll) {
          startCelebration(pendingEvent, now);
          celAfterScroll = false;
          look = celebrationLook(now, hlNow, borderNow);
        }
        drawCurrent();  // redraw with the freshest data now that it's still
        phase = Phase::Hold;
        phaseStart = now;
        shownOffset = -1;
      } else {
        // A globe scrolling in or out keeps turning: it's redrawn for every frame, but only the
        // columns still on the panel, so the frames keep an even pace (a whole globe takes
        // about 12 ms; skipping one every other frame made the scroll stutter). One scrolling
        // in arrives mid-turn, zoomed out (its clock starts below zero: see
        // globeEntrySeconds); one scrolling out keeps turning and zooming out around a fixed
        // centre (see drawGlobeLeaving). (Markets and World time can slide one into the other:
        // both are drawn, the one leaving first.)
        bool globeIn = isGlobeCard(upcoming);
        bool globeOut = isGlobeCard(current);
        bool redrawn = false;
        static Canvas* globeLead = nullptr;  // the incoming globe's part left of its slide
        if (!globeIn) globeLead = nullptr;
        static uint32_t lastGlobeSlideFrame = 0;
        if ((globeIn || globeOut) && (offset != shownOffset || now - lastGlobeSlideFrame >= 16)) {
          lastGlobeSlideFrame = now;
          if (globeOut) {
            globeColumns(offset, 99);  // its slide sits at -offset
            globeLeaving = (now - phaseStart) / 1000.0f;
            globeT = globeLeaveAt;
            renderCard(current, curSlide);
            globeLeaving = -1;
          }
          if (globeIn) {
            globeColumns(0, offset - SLIDE_GAP);  // its slide sits at PANEL_W + gap - offset
            GlobeLook look = globeLook(upcoming);
            globeT = (now - phaseStart) / 1000.0f - globeEntrySeconds(look);
            renderCard(upcoming, nextSlide);
            // The part left of its slide, so it arrives round rather than cut off straight.
            static Canvas* lead = createCanvas();
            globeColumns(-GLOBE_LEAD, 0, GLOBE_LEAD);
            setTarget(lead);
            drawGlobe(globeT, look);
            setTarget(nullptr);
            globeLead = lead;
          }
          globeColumns(0, 99);
          redrawn = true;
        }
        // An index shown as "Indices trend" draws its chart as it slides in: the draw starts
        // with the slide and carries on into the hold.
        static uint32_t lastTrendSlideFrame = 0;
        if (!globeIn && !upcoming.isGame && now - lastTrendSlideFrame >= 16) {
          bool trendIn = false;
          lockData();
          for (auto& q : dataStore.stocks) if (q.symbol == upcoming.key) { trendIn = stockChartDraws(q); break; }
          unlockData();
          if (trendIn) {
            lastTrendSlideFrame = now;
            if (trendKey != upcoming.key || !trendFromSlide) {
              trendKey = upcoming.key; trendStartMs = phaseStart; trendFromSlide = true;
              trendDrawS = trendDrawFor(durationMs / 1000.0f);  // (ends as this slide lands)
            }
            trendT = (now - trendStartMs) / 1000.0f;
            renderCard(upcoming, nextSlide);
            redrawn = true;
          }
        }
        if (offset != shownOffset || redrawn) {
          presentScroll(curSlide, nextSlide, offset, SLIDE_GAP, globeLead, globeLead ? GLOBE_LEAD : 0);
        shownOffset = offset;
        uint32_t us = micros();
        maxGapUs = max(maxGapUs, us - lastFrameUs);
        lastFrameUs = us;
        }
      }
      delay(1);
      break;
    }
  }

  // Entering full brightness: only AFTER the dimmed picture + border has been drawn.
  if (borderActive(millis(), current) && applied != 255) {
    displaySetBrightness(255);
    applied = 255;
  }
}
