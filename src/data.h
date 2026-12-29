// Shared data model: what the fetchers produce and the screens draw.
// The fetch task (core 0) writes it, the display loop (core 1) reads it,
// so all access goes through lockData()/unlockData().
#pragma once
#include <Arduino.h>
#include <vector>

struct StockQuote {
  String symbol;
  String label;        // display name
  String name;         // the company or index name, e.g. "NVIDIA" (Yahoo; blank if unknown)
  float price = 0;
  float change = 0;    // vs previous close
  float changePct = 0;
  bool marketOpen = false;   // the regular session (9:30-4:00 in New York) is under way
  bool extendedOpen = false; // pre-market or after-hours trading is under way ("Pre-market and
                             // after-hours" on; the price is then the latest extended-hours price)
  bool ok = false;     // false until the first successful fetch
  uint32_t fetchedMs = 0;  // when it was last fetched (millis): an old one is marked (quoteOld, screens.cpp)
  bool failed = false;     // the last fetch failed (the rest is then from the last good one)
  // When the regular session and pre-market open (UTC, 0 = unknown; preAt = openAt when
  // "Pre-market and after-hours" is off): prices are checked right then (openpolicy.h).
  int64_t openAt = 0, preAt = 0;
  // Sparkline: the latest session (or the last one, while closed) in SPARK_COLS columns
  // of equal time, each holding the last price in it. NAN = no price yet (later in the day).
  static const int SPARK_COLS = 20;
  float spark[SPARK_COLS];
  // For each column: 1 = its price is from pre-market or after-hours trading, 0 = the regular
  // session (only ever 1 with "Pre-market and after-hours" on).
  uint8_t sparkExt[SPARK_COLS];
  // The same session in finer steps, one per column of the "Indices trend" screen.
  static const int TREND_COLS = 60;
  float trend[TREND_COLS];
  uint8_t trendExt[TREND_COLS];
  bool hasSpark = false;  // false when the quote came from Finnhub (no intraday prices)
  StockQuote() {
    for (auto& v : spark) v = NAN;
    for (auto& v : trend) v = NAN;
    for (auto& v : sparkExt) v = 0;
    for (auto& v : trendExt) v = 0;
  }
};

struct TeamLine {
  String id;
  String abbr;
  String name;         // e.g. "San Francisco 49ers"
  String score;        // blank before the game
  String record;       // e.g. "8-3"
  String color;        // hex "0b2265" from ESPN (may be blank)
  String altColor;
  bool hasBall = false;  // football possession
};

enum class Sport : uint8_t { Football, Baseball, Basketball, Hockey };

struct Game {
  String eventId;
  String league;       // "nfl", "college-football", "mlb", "nba", "nhl"
  Sport sport = Sport::Football;
  String state;        // "pre", "in", "post"
  String statusName;   // ESPN status.type.name, e.g. STATUS_HALFTIME
  String shortDetail;  // ESPN's own one-liner, e.g. "0:34 - 4th"
  int period = 0;
  String clock;        // "4:32"
  time_t start = 0;    // kickoff, UTC epoch
  String broadcast;    // "CBS"
  TeamLine away, home;

  // football
  String downDistance; // "2nd & 9"
  String ballOn;       // "NE 25"
  bool redZone = false;
  // baseball
  int balls = 0, strikes = 0, outs = 0;
  bool onFirst = false, onSecond = false, onThird = false;
};

// A watched game's score changed in a way worth celebrating on the panel.
enum class Celebration : uint8_t { Subtle, Normal, Big };
struct ScoreEvent {
  String eventId;
  bool home;          // which team scored (or took the lead)
  Celebration level;  // Big = touchdown, Normal = other football scores / runs / goals, Subtle = basketball
  bool ours = true;   // true if the scoring team is one the owner watches (green), else red
};

struct TeamItem;
// Border color rule: green (true) when the team that scored is one of yours, red when it's
// the opponent. If both teams are yours, the home team counts as yours (green).
bool scorerIsOurs(const Game& g, bool homeScored, const std::vector<TeamItem>& watched);

struct DataStore {
  std::vector<StockQuote> stocks;
  std::vector<Game> games;
  uint32_t stocksUpdatedMs = 0;
  uint32_t sportsUpdatedMs = 0;
  String lastError;
  uint32_t version = 0;  // bumped on every update, so the display knows when to redraw
  std::vector<ScoreEvent> scoreEvents;  // waiting to be celebrated by the display
};

extern DataStore dataStore;
void dataInit();
void lockData();
void unlockData();

// Background fetch task. requestRefresh() makes it re-fetch right away (e.g. after settings change).
void startDataTask();
void requestRefresh();

// Fetchers (stocks.cpp / sports.cpp). They do network I/O and must not hold the lock.
// Fills in each quote (its symbol is set), many per request. Returns which ones came through.
std::vector<bool> fetchQuotes(std::vector<StockQuote>& quotes, const String& finnhubKey);
// date: "" = ESPN's current board (today, or this week for football); "YYYYMMDD" = that US Eastern day.
bool fetchScoreboard(const String& league, std::vector<Game>& out, const String& date = "");
