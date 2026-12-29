// Everything the owner can change from the settings web page.
// Stored as /config.json on the device's flash, so it survives power cycles.
#pragma once
#include <Arduino.h>
#include "ota.h"  // (OTA_DEFAULT_REPO)
#include <ArduinoJson.h>
#include <vector>
#include "stockpick.h"

// The most stocks the list takes. Each needs about 1.5 KB while prices refresh, which a board
// without the extra memory (PSRAM) doesn't have to spare for 100.
#ifdef BOARD_HAS_PSRAM
static const int MAX_STOCKS = 100;
#else
static const int MAX_STOCKS = 30;
#endif

struct StockItem {
  String symbol;  // e.g. "AAPL", "^GSPC"
  String label;   // what to show on the panel, e.g. "S&P500" (blank = symbol)
  bool always = false;  // starred: shown even when stockRule leaves it out
};

struct TeamItem {
  String league;  // "nfl", "college-football", "mlb", "nba", "nhl"
  String id;      // ESPN team id
  String abbr;    // e.g. "NE"
  String name;    // e.g. "New England Patriots" (for the web page only)
};

// A place on the World time screen.
struct WorldTimeItem {
  String zone;   // a WORLD_ZONES id (worldtime.h), e.g. "TYO": the time comes from its rule
  String label;  // what to show on the panel (blank = the id)
  // A city of the owner's choosing in that zone (found by the settings page's search), whose
  // position puts the dot on the globe. Blank / NAN = the zone's own city.
  String city;
  float lat = NAN, lon = NAN;
};

// The kinds of screen, in the order the owner chose on the settings page.
static const char* const SCREEN_KINDS[8] = {"clock", "flight", "weather", "stocks", "movers", "markets", "worldtime", "games"};  // default order

struct Settings {
  std::vector<String> screenOrder = {"clock", "flight", "weather", "stocks", "movers", "markets", "worldtime", "games"};
  bool stocksEnabled = true;
  bool sparkline = true;         // stock screens: a chart of the session in the top-right corner
  bool changeSwap = false;       // stock screens: the change slides from the percentage to the dollar amount
  bool extendedHours = false;    // stocks: include pre-market (from 4:00) and after-hours (to 8:00 PM,
                                 // New York) prices: the latest price, and blue on the sparkline
  uint8_t stockLayout = 0;       // stocks, with the sparkline on: 0 = small sparkline (name, price, change
                                 // stacked, the sparkline in the corner), 1 = full-width sparkline (price and
                                 // change on one row, a full-width self-drawing sparkline along the bottom)
  uint8_t indexStyle = 0;        // indices (^ symbols): 0 = like a stock, 1 = "Indices trend" (a big self-drawing chart)
  bool stockNames = false;       // stock screens: the symbol runs across to the full name and back
  bool teamNames = false;        // game screens: each team's abbreviation runs across to its full name and back
  bool sportsEnabled = true;
  bool clockEnabled = true;      // clock screen, once per rotation
  bool clockColorOn = false;       // "Custom color": off = the usual white clock
  uint32_t clockColor = 0xFFFFFF;  // the clock's time (0xRRGGBB); the date and AM/PM are a dimmer shade
  // Text color for every screen: white and gray text is drawn in this color instead (gray as a
  // dimmer shade of it). Colored text (green / red changes, team colors) keeps its color.
  bool textColorOn = false;
  uint32_t textColor = 0xFFFFFF;
  bool marketsEnabled = true;    // world markets open/closed screen, once per rotation
  bool marketsWhenUsClosed = true;  // ...but only while the NYSE is closed (overnight / weekends)
  uint8_t marketsStyle = 1;      // 0 = list of the six exchanges, 1 = turning globe (see globe.h, the default)
  bool globeOutline = false;     // globe style: a dim ring around the globe's edge
  uint32_t globeLand = 0xFFFFFF; // globe style: land color (0xRRGGBB) and brightness (0-100%)
  uint8_t globeLandLevel = 55;
  uint32_t globeSea = 0x1E5AFF;  // ...sea color and brightness (0 = LEDs off)
  uint8_t globeSeaLevel = 0;
  uint8_t globeClosed = 0;       // ...closed exchanges: 0 = blue, 1 = red
  bool worldTimeEnabled = false; // world time screen: the time in up to WORLD_TIME_MAX places
  uint8_t worldTimeStyle = 1;    // 0 = list, 1 = turning globe (the same globe as World markets, and its look)
  std::vector<WorldTimeItem> worldZones = {{"NYC", ""}, {"LON", ""}, {"TYO", ""}};
  uint8_t globeMarkets = 0x3F;   // ...which exchanges it visits, one bit each in marketStatus order
  // Biggest movers: the US session's largest moves among big companies, as a moving tape.
  bool moversEnabled = true;
  uint8_t moversStyle = 0;       // 0 = columns (symbol / price / change), 1 = gainers over losers
  uint8_t moversCount = 10;      // how many movers (style 1: half gainers, half losers)
  // Weather: the "now" screen shows whenever weather is on and a location is set; the
  // next-hours and 3-day screens are extras that follow it.
  bool weatherEnabled = true;
  String weatherPlace;           // shown on the settings page only, e.g. "Boston, Massachusetts"
  float weatherLat = NAN, weatherLon = NAN;  // NAN = no location yet
  bool weatherCelsius = false;
  bool weatherHours = false;     // extra screen: the next three 3-hour steps
  bool weatherDays = false;      // extra screen: the next three days
  std::vector<StockItem> stocks;
  StockRule stockRule;           // which of them take a turn on the panel (stockpick.h)
  std::vector<TeamItem> teams;

  uint8_t brightness = 80;       // 0-255
  uint16_t rotateSeconds = 5;    // how long each item pauses before moving on
  bool scrollEnabled = true;     // slide to the next item (false = switch instantly)
  uint8_t scrollSpeed = 60;      // pixels per second; 60 = about 1 second per transition
  bool focusLive = true;         // while a watched game is live, only rotate live games
  // A game shows from gamesBefore hours before it starts until gamesAfter hours after it ends
  // (12-72 each).
  uint8_t gamesBefore = 48, gamesAfter = 48;
  bool celebrate = true;
  uint8_t boldText = 0;          // 0 = off, 1 = scores & prices bold, 2 = all large text bold         // jump to a game and flash the score when a watched team scores

  bool nightEnabled = false;
  uint8_t nightStart = 22;       // hour, 0-23
  uint8_t nightEnd = 7;
  uint8_t nightBrightness = 0;   // 0 = panel off overnight

  String tz = "EST5EDT,M3.2.0,M11.1.0";  // POSIX timezone string
  String hostname = "ticker";            // reachable at http://ticker.local
  String bootMessage = "TICKER";         // the first line on the panel while it starts up (up to 15 characters)
  String finnhubKey;                     // optional fallback stock source
  bool autoUpdate = true;                // install new GitHub releases automatically (see ota.h)
  String updateRepo = OTA_DEFAULT_REPO;  // where updates come from: "owner/name" on GitHub (a fork, say)
  String updateFrom = OTA_DEFAULT_REPO;  // where the running firmware came from (set when it installs
                                         // an update), so changing updateRepo installs that fork's build
};

extern Settings settings;

void settingsDefaults(Settings& s);
bool loadSettings();
bool saveSettings();
void settingsToJson(const Settings& s, JsonDocument& doc);
// Applies whatever fields are present in `in`. Returns false if the JSON is unusable.
bool settingsFromJson(Settings& s, JsonVariantConst in);

// ESPN URL path for a league key, e.g. "nfl" -> "football/nfl"
const char* leaguePath(const String& league);
