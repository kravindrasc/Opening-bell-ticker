// Screen layouts for the 64x32 panel.
//
// Normal font: 6px per character, glyphs 7px tall.
// Tiny font:   4px per character, glyphs 5px tall.
//
// Every screen keeps a 2px margin on the left and right (content spans x = 2..61).
// Stock and message screens also keep 2px at the top and bottom. Game screens need
// four rows, so they keep 1px at the top and bottom (content spans y = 1..30).
#include "screens.h"
#include "display.h"
#include "settings.h"
#include "markets.h"
#include "weather.h"
#include <time.h>
#include <utility>

static const int LEFT = 2;                  // first usable column
static const int RIGHT = PANEL_W - 3;       // last usable column (61)
static const int WIDTH = RIGHT - LEFT + 1;  // 60

// ---------- helpers ----------

static String withCommas(long v) {
  String s = String(labs(v));
  for (int i = s.length() - 3; i > 0; i -= 3) s = s.substring(0, i) + "," + s.substring(i);
  return v < 0 ? "-" + s : s;
}

static String formatPrice(float p) {
  if (p >= 100000) return withCommas(lroundf(p));
  if (p >= 1000) {
    long whole = (long)p;
    int cents = lroundf((p - whole) * 100);
    if (cents == 100) { whole++; cents = 0; }
    char buf[4];
    snprintf(buf, sizeof(buf), "%02d", cents);
    return withCommas(whole) + "." + buf;
  }
  return String(p, 2);
}


// Bold text setting: "Scores & prices" makes the big numbers bold; "All text" also makes
// labels, team names, the clock and the percentage change bold. Tiny text never changes.
static Font numberFont() { return settings.boldText >= 1 ? Font::Bold : Font::Normal; }
static Font labelFont() { return settings.boldText >= 2 ? Font::Bold : Font::Normal; }

// Bold is a pixel wider per character; when bold text wouldn't fit, use the regular weight
// for that piece of text rather than cutting letters off ("S&P500", not "S&P50").
static Font fitting(const String& s, int maxWidth, Font f) {
  return (f == Font::Bold && textWidth(s, f) > maxWidth) ? Font::Normal : f;
}

static String fit(const String& s, int maxWidth, Font f) {
  String out = s;
  while (out.length() > 0 && textWidth(out, f) > maxWidth) out.remove(out.length() - 1);
  return out;
}

// ---------- stocks ----------
// Rows: label y=2, price y=12, change y=22  (glyphs end at y=28)
// Sparkline (when on): top-right corner, x=42..61, y=1..9.

static const int SPARK_X = RIGHT - StockQuote::SPARK_COLS + 1, SPARK_Y = 1, SPARK_H = 9;

// The session's prices, scaled to its own high and low so the shape always shows.
// Open market: a line in the day's color with a soft fill down to the bottom.
// Closed market: a blue line (blue = closed, like the moon it replaces), no fill.
// A dotted gray line marks the previous close when the price crossed it.
static void drawSparkline(const StockQuote& q) {
  float lo = INFINITY, hi = -INFINITY;
  for (float v : q.spark) if (!isnan(v)) { lo = min(lo, v); hi = max(hi, v); }
  if (lo > hi) return;
  if (hi - lo < 1e-6f) { lo -= 1; hi += 1; }  // flat: draw it across the middle
  auto yOf = [&](float v) { return SPARK_Y + SPARK_H - 1 - (int)lroundf((v - lo) / (hi - lo) * (SPARK_H - 1)); };

  float prevClose = q.price - q.change;
  if (prevClose >= lo && prevClose <= hi) {
    int y = yOf(prevClose);
    for (int x = SPARK_X; x <= RIGHT; x += 2) pixel(x, y, Colors::DimGray);
  }

  uint16_t line = !q.marketOpen ? Colors::Blue : (q.change < 0 ? Colors::Red : Colors::Green);
  uint16_t fill = scaleColor(line, 0.3f);
  int prevY = -1;
  for (int i = 0; i < StockQuote::SPARK_COLS; i++) {
    if (isnan(q.spark[i])) continue;
    int x = SPARK_X + i, y = yOf(q.spark[i]);
    if (q.marketOpen) {
      for (int yy = y + 1; yy < SPARK_Y + SPARK_H; yy++) pixel(x, yy, fill);
    }
    // Join to the previous column with a vertical run, so steep moves stay connected.
    int a = prevY < 0 ? y : min(y, prevY), b = prevY < 0 ? y : max(y, prevY);
    for (int yy = a; yy <= b; yy++) pixel(x, yy, line);
    prevY = y;
  }
}

void drawStock(const StockQuote& q) {
  clear();
  String label = q.label.length() ? q.label : q.symbol;
  label.toUpperCase();

  // Top-right corner: the sparkline when it's on (blue while the market is closed);
  // otherwise a blue crescent moon while the market is closed.
  bool spark = settings.sparkline && q.ok && q.hasSpark;
  bool showMoon = !spark && q.ok && !q.marketOpen;
  int labelMax = spark ? SPARK_X - 3 - LEFT : (showMoon ? WIDTH - 5 - 2 : WIDTH);
  Font lf = fitting(label, labelMax, labelFont());
  text(LEFT, 2, fit(label, labelMax, lf), Colors::White, lf);
  if (spark) drawSparkline(q);
  if (showMoon) moon(RIGHT - 4, 2, Colors::Blue);

  if (!q.ok) {
    text(LEFT, 13, "loading...", Colors::DimGray, Font::Tiny);
    return;
  }

  // Bold characters are a pixel wider: if the price no longer fits ("50,823.73"), drop
  // the cents rather than cutting digits off ("50,824").
  String price = formatPrice(q.price);
  if (textWidth(price, numberFont()) > WIDTH && q.price >= 1000) price = withCommas(lroundf(q.price));
  text(LEFT, 12, fit(price, WIDTH, numberFont()), Colors::White, numberFont());

  uint16_t c = q.change > 0 ? Colors::Green : (q.change < 0 ? Colors::Red : Colors::Gray);
  // The caret and color show the direction, so the percentage carries no + or - sign.
  if (q.change >= 0) triangleUp(LEFT, 24, c);
  else triangleDown(LEFT, 23, c);
  String pct = String(fabsf(q.changePct), 2) + "%";
  int pctX = LEFT + 9;
  Font pf = fitting(pct, RIGHT + 1 - pctX, labelFont());
  // The percentage is shown without its sign, so tell the roll what it really is: a loss
  // getting bigger rolls down, like the price.
  rollSign(q.change < 0 ? -1 : 1);
  text(pctX, 22, fit(pct, RIGHT + 1 - pctX, pf), c, pf);
  rollSign(1);
}

// ---------- clock ----------
// Big 12-hour time at y=3 (glyphs end at y=16) with a small AM/PM to its right,
// centered together; the date ("FRI DEC 4") at y=22.

void drawClock() {
  clear();
  rollDirection(1);  // time only goes forward: 12:59 -> 1:00 rolls up too
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);

  int hour = t.tm_hour % 12;
  if (hour == 0) hour = 12;
  char hm[6];
  snprintf(hm, sizeof(hm), "%d:%02d", hour, t.tm_min);
  String ampm = t.tm_hour < 12 ? "AM" : "PM";

  // Widest case "12:59 PM" is exactly 60px: 50 for the time, a 3px gap, 7 for AM/PM.
  int total = bigTextWidth(hm) + 3 + textWidth(ampm, Font::Tiny);
  int end = bigText(LEFT + (WIDTH - total) / 2, 3, hm, Colors::White) - 2;  // bigText adds a 2px gap
  text(end + 3, 3, ampm, Colors::Gray, Font::Tiny);

  char date[16];
  strftime(date, sizeof(date), "%a %b %d", &t);  // "Fri Dec 04"
  String d = date;
  d.replace(" 0", " ");  // drop the leading zero on the day
  d.toUpperCase();
  Font df = fitting(d, WIDTH, labelFont());
  textCenter(22, d, Colors::Gray, df);
  rollDirection(0);
}

// ---------- markets ----------
// Title y=1, then two columns of three exchanges at y=11, 18, 25 (tiny glyphs end at y=29).
// Each row: a dot (green = open, red = closed), then the exchange name.

void drawMarkets() {
  clear();
  text(LEFT, 1, "MARKETS", Colors::White, labelFont());

  time_t now = time(nullptr);
  bool clockSet = now >= 1700000000;  // before NTP sync we can't tell: show gray dots
  Market m[MARKET_COUNT];
  marketStatus(now, m);

  const int rows[3] = {11, 18, 25};
  for (int i = 0; i < MARKET_COUNT; i++) {
    int x = LEFT + (i / 3) * 31;
    int y = rows[i % 3];
    uint16_t c = !clockSet ? Colors::DimGray : (m[i].open ? Colors::Green : Colors::Red);
    dot(x, y, c);
    text(x + 7, y, m[i].name, Colors::White, Font::Tiny);
  }
}

// ---------- sports ----------
// Rows: away y=1, home y=9, status y=18, detail (tiny) y=26  (glyphs end at y=30)

static String periodLabel(const Game& g) {
  int p = g.period;
  if (g.sport == Sport::Baseball) {
    String d = g.shortDetail;
    d.toUpperCase();
    String half = d.startsWith("TOP") ? "TOP" : d.startsWith("BOT") ? "BOT" : d.startsWith("MID") ? "MID" : d.startsWith("END") ? "END" : "INN";
    return half + " " + String(p);
  }
  if (p <= 4) return "Q" + String(p);
  if (p == 5) return "OT";
  return String(p - 4) + "OT";
}

static String startLabel(const Game& g) {
  String sd = g.shortDetail;
  sd.toUpperCase();
  time_t now = time(nullptr);
  struct tm start, today;
  localtime_r(&g.start, &start);
  localtime_r(&now, &today);

  char buf[16];
  if (sd.indexOf("TBD") >= 0) {
    strftime(buf, sizeof(buf), "%a %m/%d", &start);  // time not set yet
  } else if (start.tm_yday == today.tm_yday && start.tm_year == today.tm_year) {
    strftime(buf, sizeof(buf), "%I:%M %p", &start);  // today: "07:05 PM"
  } else if (g.start - now < 6 * 86400) {
    strftime(buf, sizeof(buf), "%a %I:%M%p", &start);  // this week: "Sun 04:25PM"
    buf[strlen(buf) - 1] = 0;                           // -> "Sun 04:25P"
  } else {
    strftime(buf, sizeof(buf), "%b %d", &start);  // later: "Dec 25"
  }
  String s = buf;
  s.replace(" 0", " ");  // drop leading zero on the hour
  if (s.startsWith("0")) s.remove(0, 1);
  s.toUpperCase();
  return s;
}

static String statusLabel(const Game& g) {
  if (g.state == "pre") {
    if (g.statusName == "STATUS_SCHEDULED") return startLabel(g);
    String d = g.shortDetail;  // postponed, delayed, ...
    d.toUpperCase();
    return d;
  }
  if (g.state == "in") {
    if (g.sport == Sport::Baseball) return periodLabel(g);
    if (g.statusName == "STATUS_HALFTIME") return "HALFTIME";
    if (g.statusName == "STATUS_END_PERIOD") return "END " + periodLabel(g);
    return periodLabel(g) + " " + g.clock;
  }
  String d = g.shortDetail;  // "Final", "Final/OT", "Postponed"
  d.toUpperCase();
  return d;
}

// ---------- sport icons ----------
// Hand-drawn 7x7 pixel art (the same height as the text), so a "BOS" game can be told
// apart at a glance. Each string is one row: '.' = off, letters pick a color below.

struct Icon { int w, h; const char* rows[7]; };
// A football on the diagonal, with white laces along its length.
static const Icon FOOTBALL = {7, 7, {"....BBB",
                                     "...BBBB",
                                     "..BBWBB",
                                     ".BBWBB.",
                                     "BBWBB..",
                                     "BBBB...",
                                     "BBB...."}};
// A white ball with two red stitch curves facing each other.
static const Icon BASEBALL = {7, 7, {"..WWW..",
                                     ".RWWWR.",
                                     "WWRWRWW",
                                     "WWRWRWW",
                                     "WWRWRWW",
                                     ".RWWWR.",
                                     "..WWW.."}};
// An orange ball with a dark cross seam.
static const Icon BASKETBALL = {7, 7, {"..ODO..",
                                       ".OODOO.",
                                       "OOODOOO",
                                       "DDDDDDD",
                                       "OOODOOO",
                                       ".OODOO.",
                                       "..ODO.."}};

static const Icon& iconFor(Sport s) {
  return s == Sport::Baseball ? BASEBALL : s == Sport::Basketball ? BASKETBALL : FOOTBALL;
}

static uint16_t iconColor(char c) {
  switch (c) {
    case 'B': return rgb(140, 50, 10);   // football leather (darker than the basketball)
    case 'W': return rgb(235, 235, 235);
    case 'R': return rgb(230, 30, 30);   // baseball stitches
    case 'O': return rgb(255, 110, 0);   // basketball
    case 'D': return rgb(60, 15, 0);     // basketball seams
    default: return 0;
  }
}

static void drawIcon(int x, int y, const Icon& icon) {
  for (int r = 0; r < icon.h; r++) {
    for (int c = 0; c < icon.w; c++) {
      char ch = icon.rows[r][c];
      if (ch != '.') pixel(x + c, y + r, iconColor(ch));
    }
  }
}

// ---------- game rows ----------

static void drawTeamRow(int y, const TeamLine& t, const TeamLine& other, const Game& g, GameHighlight::Style style) {
  uint16_t ink = Colors::White;
  uint16_t team = teamColor(t.color, t.altColor);
  if (style == GameHighlight::Solid) {
    fillRect(0, y - 1, PANEL_W, 9, team);  // the whole row lights up in the team's color
    ink = 0;                               // with the text knocked out in black
  } else {
    fillRect(LEFT, y, 2, 7, team);
  }
  int abbrX = LEFT + 4;
  text(abbrX, y, t.abbr, ink, labelFont());

  if (g.sport == Sport::Football && g.state == "in" && t.hasBall) {
    int x = abbrX + textWidth(t.abbr, labelFont()) + 2;
    fillRect(x, y + 3, 3, 2, style == GameHighlight::Solid ? 0 : Colors::Amber);  // has possession
  }

  if (g.state == "pre") {
    textRight(RIGHT, y + 1, t.record, style == GameHighlight::Solid ? 0 : Colors::Gray, Font::Tiny);
  } else {
    bool lost = g.state == "post" && t.score.toInt() < other.score.toInt();
    uint16_t scoreInk = style == GameHighlight::Solid ? 0
                        : style == GameHighlight::ScoreYellow ? Colors::Yellow
                        : lost ? Colors::Gray : Colors::White;
    textRight(RIGHT, y, t.score, scoreInk, numberFont());
  }
}

static const int BASES_X = RIGHT - 10;  // diamond spans x = 51..61

static void drawBases(const Game& g) {
  // A tiny diamond beside the inning: second on top, third left, first right.
  struct { int x, y; bool on; } bases[] = {
      {BASES_X + 4, 18, g.onSecond}, {BASES_X, 22, g.onThird}, {BASES_X + 8, 22, g.onFirst}};
  for (auto& b : bases) {
    if (b.on) fillRect(b.x, b.y, 3, 3, Colors::Yellow);
    else drawRect(b.x, b.y, 3, 3, Colors::DimGray);
  }
}

void drawGame(const Game& g, const GameHighlight& hl) {
  clear();
  bool live = g.state == "in";
  bool footballDetail = live && g.sport == Sport::Football && g.downDistance.length();
  bool baseballDetail = live && g.sport == Sport::Baseball;
  bool tvDetail = g.state == "pre" && g.broadcast.length();
  // Without a bottom detail line, drop the three rows down so the screen is vertically centered.
  int dy = (footballDetail || baseballDetail || tvDetail) ? 0 : 3;

  drawTeamRow(1 + dy, g.away, g.home, g, hl.side == GameHighlight::Away ? hl.style : GameHighlight::Plain);
  drawTeamRow(9 + dy, g.home, g.away, g, hl.side == GameHighlight::Home ? hl.style : GameHighlight::Plain);

  // Status row: clock / start time / FINAL, with the sport icon at the right end.
  // Live baseball has the bases diamond there instead (which says "baseball" on its own).
  uint16_t statusColor = live ? Colors::Yellow : (g.state == "pre" ? Colors::Cyan : Colors::Gray);
  String status = statusLabel(g);
  int statusY = 18 + dy;
  if (baseballDetail) {
    Font bf = fitting(status, BASES_X - LEFT - 3, labelFont());
    text(LEFT, statusY, fit(status, BASES_X - LEFT - 3, bf), statusColor, bf);
  } else {
    const Icon& icon = iconFor(g.sport);
    int iconX = RIGHT - icon.w + 1;
    int room = iconX - 1 - LEFT;  // widest text that still leaves a 1px gap before the icon
    // "SUN 4:25P" is one pixel too wide to sit beside the icon, so drop the A/P there
    // ("SUN 4:25"); nearly every game is an afternoon or evening start anyway.
    Font sf = fitting(status, room, labelFont());
    if (textWidth(status, sf) > room && g.state == "pre" && (status.endsWith("P") || status.endsWith("A"))) {
      status.remove(status.length() - 1);
    }
    if (textWidth(status, sf) <= room) {
      text(LEFT, statusY, status, statusColor, sf);
      drawIcon(iconX, statusY, icon);
    } else {
      text(LEFT, statusY, fit(status, WIDTH, sf), statusColor, sf);  // e.g. POSTPONED: no room
    }
  }

  // Bottom line (tiny font): situation while live, TV network before.
  if (footballDetail) {
    String sit = g.downDistance + " " + g.ballOn;
    text(LEFT, 26, fit(sit, WIDTH, Font::Tiny), g.redZone ? Colors::Red : Colors::Gray, Font::Tiny);
  } else if (baseballDetail) {
    text(LEFT, 26, String(g.balls) + "-" + String(g.strikes), Colors::Gray, Font::Tiny);
    for (int i = 0; i < 3; i++) {
      int x = LEFT + 16 + i * 4;
      if (i < g.outs) fillRect(x, 27, 3, 3, Colors::Red);
      else drawRect(x, 27, 3, 3, Colors::DimGray);
    }
    drawBases(g);
  } else if (tvDetail) {
    text(LEFT, 26, fit(g.broadcast, WIDTH, Font::Tiny), Colors::Gray, Font::Tiny);
  }
}

// ---------- messages ----------
// Up to three centered lines at y=2, 12, 22. Lines too wide for the normal font
// switch to the tiny font, and anything still too wide is clipped.

// Loading bar: 30 dots on every other column (x = 2..60) along row 28.
void drawBootScreen(const String& l1, const String& l2, float progress, uint16_t color) {
  drawMessage(l1, l2, "", color);
  const int DOTS = 30, DIM = 60;  // DIM: the not-yet-loaded dots, faint white (same level as DimGray)
  float lit = progress * DOTS;    // how many dots are fully bright (the next one is partly)
  for (int i = 0; i < DOTS; i++) {
    float f = lit - i;
    f = f < 0 ? 0 : (f > 1 ? 1 : f);
    uint8_t v = DIM + (uint8_t)((255 - DIM) * f);
    pixel(LEFT + 2 * i, 28, rgb(v, v, v));
  }
}

void drawMessage(const String& l1, const String& l2, const String& l3, uint16_t color) {
  clear();
  const String* lines[] = {&l1, &l2, &l3};
  int count = l3.length() ? 3 : (l2.length() ? 2 : 1);
  int y = count == 3 ? 2 : (count == 2 ? 7 : 12);
  for (int i = 0; i < count; i++) {
    bool tiny = textWidth(*lines[i], Font::Normal) > WIDTH;
    Font f = tiny ? Font::Tiny : Font::Normal;
    textCenter(tiny ? y + 1 : y, fit(*lines[i], WIDTH, f), i == 0 ? color : Colors::Gray, f);
    y += 10;
  }
}

// ---------- weather ----------
// Now:        icon (13x12) at x=2, big temperature at x=18, high/low column on the right,
//             condition centered at y=22.
// Next hours: icon over the big temperature on the left; three rows on the right
//             (time, small icon, temperature) at y=2, 12, 22.
// Next days:  three columns: day, icon, high (white) and low (blue).

static uint16_t wxColor(char c) {
  switch (c) {
    case 'S': return rgb(255, 190, 0);    // sun
    case 'M': return rgb(240, 225, 150);  // moon (pale yellow, unlike the blue market moon)
    case 'C': return rgb(200, 205, 215);  // cloud
    case 'D': return rgb(120, 125, 140);  // dark (rain / snow / storm) cloud
    case 'R': return rgb(40, 120, 255);   // rain
    case 'W': return rgb(235, 240, 255);  // snow
    case 'B': return rgb(255, 220, 0);    // lightning
    case 'F': return rgb(150, 150, 160);  // fog
    default: return 0;
  }
}

// Draws rows of pixels: '.' is empty, any other letter is a color from wxColor().
static void sprite(int x, int y, const char* const* rows, int n) {
  for (int r = 0; r < n; r++)
    for (int i = 0; rows[r][i]; i++)
      if (rows[r][i] != '.') pixel(x + i, y + r, wxColor(rows[r][i]));
}
#define SPRITE(x, y, ...) do { static const char* const rows_[] = {__VA_ARGS__}; \
  sprite(x, y, rows_, sizeof(rows_) / sizeof(rows_[0])); } while (0)

static void bigCloud(int x, int y, char c) {
  static const char* const rows[] = {
    "....###......", "..#######....", ".#########.#.", ".############",
    "#############", "#############", ".###########."};
  for (int r = 0; r < 7; r++)
    for (int i = 0; rows[r][i]; i++)
      if (rows[r][i] == '#') pixel(x + i, y + r, wxColor(c));
}

// 13 wide x 12 tall, (x,y) top-left.
static void weatherIconBig(int x, int y, WxIcon icon) {
  switch (icon) {
    case WxIcon::Sun:
      SPRITE(x + 1, y, ".....S.....", ".S...S...S.", "..S.....S..", "....SSS....", "...SSSSS...",
             "SS.SSSSS.SS", "...SSSSS...", "....SSS....", "..S.....S..", ".S...S...S.", ".....S.....");
      break;
    case WxIcon::Moon:
      SPRITE(x + 3, y + 1, "..MMMM..", ".MMM....", "MMM.....", "MMM.....", "MMM.....", "MMM.....",
             ".MMM....", "..MMMM..");
      break;
    case WxIcon::Partly:
      SPRITE(x + 4, y, "....S....", ".S.....S.", "...SSS...", "..SSSSS..", "S.SSSSS.S", "..SSSSS..");
      bigCloud(x, y + 5, 'C');
      break;
    case WxIcon::PartlyNight:
      SPRITE(x + 6, y, "..MMM.", ".MM...", "MM....", "MM....", "MM....");
      bigCloud(x, y + 5, 'C');
      break;
    case WxIcon::Cloud:
      bigCloud(x, y + 3, 'C');
      break;
    case WxIcon::Rain:
      bigCloud(x, y + 1, 'D');
      for (int dx : {2, 6, 10}) { pixel(x + dx, y + 9, wxColor('R')); pixel(x + dx - 1, y + 11, wxColor('R')); }
      break;
    case WxIcon::Snow:
      bigCloud(x, y + 1, 'D');
      for (auto p : {std::pair<int, int>{2, 9}, {6, 10}, {10, 9}, {4, 11}, {8, 11}}) pixel(x + p.first, y + p.second, wxColor('W'));
      break;
    case WxIcon::Storm:
      bigCloud(x, y + 1, 'D');
      SPRITE(x + 5, y + 6, "..BB", ".BB.", "BBBB", ".BB.", "BB..");
      break;
    case WxIcon::Fog:
      for (int i = 0; i < 4; i++) {
        static const int a[4] = {1, 0, 2, 0}, b[4] = {11, 12, 12, 10};
        for (int xx = a[i]; xx < b[i]; xx++) pixel(x + xx, y + 2 + 3 * i, wxColor('F'));
      }
      break;
  }
}

// 7 wide x 6 tall, (x,y) top-left.
static void weatherIconSmall(int x, int y, WxIcon icon) {
  switch (icon) {
    case WxIcon::Sun: SPRITE(x, y, "...S...", ".S.S.S.", "..SSS..", "SSSSSSS", "..SSS..", ".S.S.S."); break;
    case WxIcon::Moon: SPRITE(x + 1, y, ".MMM.", "MM...", "M....", "M....", "MM...", ".MMM."); break;
    case WxIcon::Partly: SPRITE(x + 3, y, ".S.S", "SSSS", "SSS."); SPRITE(x, y + 2, ".CCC...", "CCCCC..", "CCCCCC.", "CCCCCCC"); break;
    case WxIcon::PartlyNight: SPRITE(x + 4, y, ".MM", "MM.", "M.."); SPRITE(x, y + 2, ".CCC...", "CCCCC..", "CCCCCC.", "CCCCCCC"); break;
    case WxIcon::Cloud: SPRITE(x, y + 1, ".CCC...", "CCCCC..", "CCCCCC.", "CCCCCCC"); break;
    case WxIcon::Rain: SPRITE(x, y, ".DDD...", "DDDDD..", "DDDDDD.", "DDDDDDD", ".......", ".R.R.R."); break;
    case WxIcon::Snow: SPRITE(x, y, ".DDD...", "DDDDD..", "DDDDDD.", "DDDDDDD", ".......", ".W.W.W."); break;
    case WxIcon::Storm: SPRITE(x, y, ".DDD...", "DDDDD..", "DDDDDD.", "DDBBDDD", "..BB...", "..B...."); break;
    case WxIcon::Fog: SPRITE(x, y, ".......", "FFFFFF.", ".......", ".FFFFFF", ".......", "FFFFF.."); break;
  }
}

// Big temperature with a degree ring; returns the x just after it.
static int bigTemp(int x, int y, int t) {
  int end = bigText(x, y, String(t), Colors::White) - 2;
  for (int r = 0; r < 4; r++)
    for (int i = 0; i < 4; i++)
      if ((r == 0 || r == 3) ? (i == 1 || i == 2) : (i == 0 || i == 3)) pixel(end + 2 + i, y + r, Colors::White);
  return end + 6;
}

// Small up/down arrows (5 wide x 3 tall) for the high/low column.
static void arrow(int x, int y, bool up, uint16_t c) {
  for (int r = 0; r < 3; r++) {
    int half = up ? r : 2 - r;
    for (int i = -half; i <= half; i++) pixel(x + 2 + i, y + r, c);
  }
}

static uint16_t warmColor() { return rgb(255, 120, 40); }
static uint16_t coolColor() { return rgb(60, 150, 255); }

void drawWeatherNow(const WeatherData& w) {
  clear();
  String t = String(w.temp);
  bool wide = t.length() >= 3;  // -10 or colder, or 100 and up: no room for the high/low column
  weatherIconBig(LEFT, 3, weatherIcon(w.code, w.isDay));
  bigTemp(wide ? 17 : 18, 2, w.temp);

  // High/low: during the day, today's high then low. After sunset, tonight's low then
  // tomorrow's high (the next two temperatures that matter).
  int first = w.evening ? w.tonightLow : w.hi, second = w.evening ? w.tomorrowHi : w.lo;
  bool firstUp = !w.evening;
  String cond = weatherText(w.code, w.isDay);
  if (!wide) {
    arrow(48, 4, firstUp, firstUp ? warmColor() : coolColor());
    textRight(RIGHT, 3, String(first), firstUp ? warmColor() : coolColor(), Font::Tiny);
    arrow(48, 12, !firstUp, firstUp ? coolColor() : warmColor());
    textRight(RIGHT, 11, String(second), firstUp ? coolColor() : warmColor(), Font::Tiny);
    Font f = fitting(cond, WIDTH, labelFont());
    if (textWidth(cond, f) <= WIDTH) textCenter(22, cond, Colors::Gray, f);
    else textCenter(23, cond, Colors::Gray, Font::Tiny);
  } else {
    // The temperature fills the top row: high/low move to the bottom line, under the
    // condition in the small font.
    textCenter(19, cond, Colors::Gray, Font::Tiny);
    String a = String(first), b = String(second);
    int wa = textWidth(a, Font::Tiny), wb = textWidth(b, Font::Tiny);
    int x = (PANEL_W - (6 + wa + 6 + 6 + wb)) / 2;
    arrow(x, 26, firstUp, firstUp ? warmColor() : coolColor());
    text(x + 6, 25, a, firstUp ? warmColor() : coolColor(), Font::Tiny);
    x += 6 + wa + 6;
    arrow(x, 26, !firstUp, firstUp ? coolColor() : warmColor());
    text(x + 6, 25, b, firstUp ? coolColor() : warmColor(), Font::Tiny);
  }
}

static String hourLabel(int h) {
  int h12 = h % 12 == 0 ? 12 : h % 12;
  return String(h12) + (h < 12 ? "A" : "P");
}

void drawWeatherHours(const WeatherData& w) {
  clear();
  weatherIconBig(8, 1, weatherIcon(w.code, w.isDay));
  String t = String(w.temp);
  if (t.length() <= 2) bigTemp(LEFT, 15, w.temp);
  else text(LEFT + (31 - textWidth(t, numberFont())) / 2, 20, t, Colors::White, numberFont());  // -10 or colder, 100 and up
  for (int y = 1; y <= 30; y++) pixel(33, y, rgb(35, 35, 35));
  for (int i = 0; i < 3; i++) {
    int y = 2 + i * 10;
    rollDirection(1);  // 9P -> 12A is later, not less
    text(35, y + 1, hourLabel(w.hours[i].hour), Colors::Gray, Font::Tiny);
    rollDirection(0);
    weatherIconSmall(46, y, w.hours[i].icon);
    textRight(RIGHT, y + 1, String(w.hours[i].temp), Colors::White, Font::Tiny);
  }
}

void drawWeatherDays(const WeatherData& w) {
  clear();
  static const char* const DAYS[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  for (int x : {22, 43})
    for (int y = 2; y < 30; y++) pixel(x, y, rgb(30, 30, 30));
  for (int i = 0; i < 3; i++) {
    const WeatherDay& d = w.days[i];
    int cx = LEFT + i * 21 + 10;
    String lab = DAYS[d.wday % 7];
    text(cx - textWidth(lab, Font::Tiny) / 2, 1, lab, Colors::Gray, Font::Tiny);
    weatherIconBig(cx - 6, 7, d.icon);
    textRight(cx - 2, 25, String(d.hi), Colors::White, Font::Tiny);
    text(cx + 2, 25, String(d.lo), coolColor(), Font::Tiny);
  }
}
