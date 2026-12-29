// Screen layouts for the 64x32 panel.
//
// Normal font: 6px per character, glyphs 7px tall.
// Tiny font:   4px per character, glyphs 5px tall.
//
// Every screen keeps a 2px margin on the left and right (content spans x = 2..61).
// Stock and message screens also keep 2px at the top and bottom. Game screens need
// four rows, so they keep 1px at the top and bottom (content spans y = 1..30).
#include "screens.h"
#include "worldtime.h"
#include "display.h"
#include "settings.h"
#include "markets.h"
#include "weather.h"
#include "holidays.h"
#include "movers.h"
#include "openpolicy.h"
#include <time.h>
#include <utility>
#include <algorithm>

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

// ---------- full names ----------
// The marquee: "NVDA" -> "NVIDIA" -> "NVDA", running left at `offset` pixels, within columns
// x0 to x1 - 1 (anything outside the window is left alone).
static const int NAME_GAP = 12;
static String squash(const String& s) {  // "S&P 500" and "S&P500" are the same name
  String o;
  for (char c : s) if (isalnum((unsigned char)c)) o += (char)toupper((unsigned char)c);
  return o;
}
static int nameLap(const String& label, const String& name, Font f) {
  if (name.isEmpty() || squash(name) == squash(label)) return 0;
  return textWidth(label, f) + NAME_GAP + textWidth(name, f) + NAME_GAP;
}
static void drawNameRun(int x0, int x1, int y, const String& label, const String& name, int offset, uint16_t ink, Font f) {
  int x = x0 - offset, wl = textWidth(label, f) + NAME_GAP;
  textClipped(x, y, label, ink, f, x0, x1);
  textClipped(x + wl, y, name, ink, f, x0, x1);
  textClipped(x + wl + textWidth(name, f) + NAME_GAP, y, label, ink, f, x0, x1);
}

// ---------- stocks ----------
// Rows: label y=2, price y=12, change y=22  (glyphs end at y=28)
// Sparkline (when on): top-right corner, x=42..61, y=1..9.

static const int SPARK_X = RIGHT - StockQuote::SPARK_COLS + 1, SPARK_Y = 1, SPARK_H = 9;

// The prices so far (`src`, `srcN` of them, NAN where there's none yet), stretched across `n`
// columns whatever the time of day: early in the session a few points fill the width just as
// a whole day does. Between points the line runs straight, or with `smooth` along a monotone
// cubic (Fritsch-Carlson): a curve through every price with no sharp corner at each, that
// never overshoots between two of them (so it never goes past the day's high or low, or
// wiggles where the price didn't), and that leaves sharp moves straight (SHARP_MOVE). The latest price always lands in the last column. With `srcExt` / `outExt`, which of them are extended-hours prices (1) is
// stretched alongside, then softened over EXT_BLEND of the width (centred on the change), so
// the day's color fades into the blue of pre-market and after-hours rather than switching.
// False if there are no prices.
static const float EXT_BLEND = 0.25f;
static const float SHARP_MOVE = 3.0f;  // a move this many times the day's typical one is drawn straight  // the fade from the day's color to blue: a quarter of the chart's width
static bool stretchPrices(const float* src, int srcN, int n, float* out, const uint8_t* srcExt = nullptr,
                          float* outExt = nullptr, bool smooth = false) {
  float pts[StockQuote::TREND_COLS], ext[StockQuote::TREND_COLS];
  int m = 0;
  for (int i = 0; i < srcN && i < StockQuote::TREND_COLS; i++) {
    if (isnan(src[i])) continue;
    ext[m] = srcExt ? srcExt[i] : 0;
    pts[m++] = src[i];
  }
  if (m == 0) return false;
  // With `smooth`: each point's slope (per point), for the cubic between it and the next. A
  // sharp move (more than SHARP_MOVE times the day's typical move between two prices: the
  // median) stays a straight line with a corner at each end, so a sudden drop or spike shows
  // exactly where it began and ended: the curve runs only through the stretches between them
  // (each a monotone cubic of its own, its ends one-sided).
  float slope[StockQuote::TREND_COLS] = {};
  bool sharp[StockQuote::TREND_COLS] = {};
  if (smooth && m > 1) {
    float d[StockQuote::TREND_COLS], mag[StockQuote::TREND_COLS];  // the straight slope from each point to the next
    for (int k = 0; k < m - 1; k++) { d[k] = pts[k + 1] - pts[k]; mag[k] = fabsf(d[k]); }
    std::sort(mag, mag + m - 1);
    int h = (m - 1) / 2;
    float median = (m - 1) % 2 ? mag[h] : (mag[h - 1] + mag[h]) / 2;
    for (int k = 0; k < m - 1; k++) sharp[k] = m > 3 && fabsf(d[k]) > SHARP_MOVE * max(median, 1e-9f);
    auto endSlope = [](float d0, float d1) {  // (one-sided, kept from overshooting)
      float s = (3 * d0 - d1) / 2;
      if (s * d0 <= 0) return 0.0f;
      if (d0 * d1 < 0 && fabsf(s) > fabsf(3 * d0)) return 3 * d0;
      return s;
    };
    // Each run of points between sharp moves, first..last.
    for (int first = 0, k = 0; k < m; k++) {
      if (k < m - 1 && !sharp[k]) continue;
      int last = k, len = last - first + 1;
      if (len == 2) {
        slope[first] = slope[last] = d[first];  // (two points: the straight line)
      } else if (len > 2) {
        for (int i = first + 1; i < last; i++)  // at a peak or trough (or a flat), level; else the harmonic mean
          slope[i] = d[i - 1] * d[i] <= 0 ? 0 : 2 / (1 / d[i - 1] + 1 / d[i]);
        slope[first] = endSlope(d[first], d[first + 1]);
        slope[last] = endSlope(d[last - 1], d[last - 2]);
      }
      first = k + 1;
    }
  }
  float e[PANEL_W];
  for (int j = 0; j < n; j++) {
    float pos = m == 1 ? 0 : j * (m - 1) / (float)(n - 1);
    int a = (int)pos, b = min(m - 1, a + 1);
    float u = pos - a;
    if (smooth && b > a && !sharp[a]) {  // cubic Hermite between a and b
      float u2 = u * u, u3 = u2 * u;
      out[j] = (2 * u3 - 3 * u2 + 1) * pts[a] + (u3 - 2 * u2 + u) * slope[a] + (-2 * u3 + 3 * u2) * pts[b] +
               (u3 - u2) * slope[b];
    } else {
      out[j] = pts[a] + (pts[b] - pts[a]) * u;
    }
    e[j] = ext[a] + (ext[b] - ext[a]) * u;
  }
  if (!outExt) return true;
  // A moving average across the fade's width (a straight ramp), eased so it leaves the day's
  // color and arrives at blue gently.
  int blend = max(1, (int)lroundf(n * EXT_BLEND / 2));
  for (int j = 0; j < n; j++) {
    float sum = 0;
    for (int k = -blend; k <= blend; k++) sum += e[constrain(j + k, 0, n - 1)];
    outExt[j] = smootherstep(sum / (2 * blend + 1));
  }
  return true;
}

// Prices are live: the regular session, or pre-market / after-hours trading with "Pre-market
// and after-hours" on. A live chart is filled and its latest price flashes.
float trendDrawS = 3.6f;

static bool quoteLive(const StockQuote& q) { return q.marketOpen || q.extendedOpen; }

// How much dimmer a chart's fill settles once drawn (the big charts: day and night alike; the
// small sparkline, which doesn't draw itself, only where it's blue).
static const float FILL_DIM = 0.3f;
static const float LINE_DIM = 0.25f;  // the big charts' line dims in the same wave, a little less
static const float NIGHT_DIM_S = 1.8f;      // the dimming wave, left edge to right
static const float NIGHT_DIM_COL_S = 0.4f;  // each column's own fade within it
static const float NIGHT_DIM_LEAD_S = 1.0f; // it starts this long before the draw ends, overlapping the glow fading

// A color `k` (0..1) of the way from `a` to `b`, for pixel (x, y). The panel has only a few
// levels at dark colors (RGB565), so a fade between two of them would step all at once:
// instead each pixel takes the next level at its own moment, in a 4x4 ordered (Bayer)
// pattern, so the fade moves through 16 times as many stages. At k = 0 and 1 it's exactly
// `a` and `b`, with no pattern.
static uint16_t ditherMix(uint16_t a, uint16_t b, float k, int x, int y) {
  if (k <= 0 || a == b) return a;
  if (k >= 1) return b;
  static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  float t = (BAYER[y & 3][x & 3] + 0.5f) / 16;
  auto ch = [&](int shift, int mask) {
    int va = (a >> shift) & mask, vb = (b >> shift) & mask;
    float v = va + (vb - va) * k;
    int lo = (int)floorf(v);
    return (uint16_t)((v - lo > t ? lo + 1 : lo) & mask);
  };
  return (ch(11, 31) << 11) | (ch(5, 63) << 5) | ch(0, 31);
}

// A color given in floats (0..255), for pixel (x, y): each channel takes the panel's next
// level up at its own threshold in a 4x4 ordered (Bayer) pattern, rather than every pixel
// rounding down together, so a color easing through the panel's few levels moves smoothly.
static uint16_t ditherRGB(float r, float g, float b, int x, int y) {
  static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  float t = (BAYER[y & 3][x & 3] + 0.5f) / 16;
  auto ch = [&](float v, int levels) {
    float l = constrain(v, 0.0f, 255.0f) / 255.0f * levels;
    int lo = (int)floorf(l);
    return min(levels, l - lo > t ? lo + 1 : lo);
  };
  return (ch(r, 31) << 11) | (ch(g, 63) << 5) | ch(b, 31);
}

static void unpack565(uint16_t v, float* o) {
  o[0] = ((v >> 11) & 31) * 255 / 31.0f; o[1] = ((v >> 5) & 63) * 255 / 63.0f; o[2] = (v & 31) * 255 / 31.0f;
}

// A chart column's line color: the day's (green, red, gray) during the regular session,
// fading into blue over the extended-hours part (`ext` 0..1); all blue when nothing's live.
static void chartColor(const StockQuote& q, float ext, float* o) {
  float day[3], blue[3];
  unpack565(q.change > 0 ? Colors::Green : (q.change < 0 ? Colors::Red : Colors::Gray), day);
  unpack565(Colors::Blue, blue);
  float k = quoteLive(q) ? constrain(ext, 0.0f, 1.0f) : 1;
  for (int c = 0; c < 3; c++) o[c] = day[c] + (blue[c] - day[c]) * k;
}

// The latest price on a chart: a single pixel flashing slowly (one flash every TREND_PULSE_S,
// `s` seconds in, smoothly: the brightness is continuous and dithered between the panel's
// levels, ditherRGB). At its brightest it's full green (lifted a little toward white: DOT_WHITE) when the stock is up, red when it's down
// (light gray if unchanged), blue during pre-market and after-hours trading; nearly out at its
// dimmest. The big charts' dot shows it at its brightest, steady, while the line draws.
// `size` 2: a 2x2 dot, (x0-1..x0, y0..y0+1), on the big charts' 2-pixel line.
// `blue` (0-1): how far into blue it is, to match the line under it where after-hours fades in
// (the big charts, as the line draws through the day into after-hours); -1 = blue whenever
// pre-market or after-hours is trading.
static const float DOT_WHITE = 0.2f;  // how far the dot is lifted toward white at its brightest
static void pulseDot(int x0, int y0, const StockQuote& q, float s, int size = 1, float blue = -1) {
  float phase = fmodf(max(0.0f, s) / TREND_PULSE_S, 1.0f);  // (continuous: redrawn about 30 times a second)
  float k = 0.5f + 0.5f * cosf(2 * PI * phase);  // 1 = brightest
  bool up = q.change > 0, down = q.change < 0;
  float pure[3] = {up ? 0.0f : down ? 255.0f : 230.0f, up ? 255.0f : down ? 0.0f : 230.0f, up ? 0.0f : down ? 0.0f : 230.0f};
  float b = blue >= 0 ? constrain(blue, 0.0f, 1.0f) : q.extendedOpen ? 1 : 0;
  static const float BLUE[3] = {0, 70, 255};
  for (int i = 0; i < 3; i++) pure[i] += (BLUE[i] - pure[i]) * b;
  float level = 0.12f + 0.88f * k, white = DOT_WHITE * k;  // (lifted a little toward white at its brightest)
  float o[3];
  for (int i = 0; i < 3; i++) o[i] = (pure[i] + (255 - pure[i]) * white) * level;
  for (int dy = 0; dy < size; dy++)
    for (int dx = 0; dx < size; dx++) pixel(x0 - dx, y0 + dy, ditherRGB(o[0], o[1], o[2], x0 - dx, y0 + dy));
}

// A chart's line from column x-1 (at row y0, already drawn in c0) to column x (row y1, in c1),
// one pixel wide everywhere: the rows in between (a steep move) are split between the two
// columns, the half nearer y0 in column x-1 and the rest in x, so the line only ever meets
// itself corner to corner and never doubles up. y0 < 0: x is the first column.
// CHART_LINE_PX thick: each pixel of that line has the rest under it (down to `bottom`), so the
// line is the same thickness all along; charts leave room for it at the bottom.
static const int CHART_LINE_PX = 2;
static void lineStep(int x, int y0, int y1, uint16_t c0, uint16_t c1, int bottom) {
  auto put = [&](int px, int py, uint16_t c) {
    for (int k = 0; k < CHART_LINE_PX && py + k <= bottom; k++) pixel(px, py + k, c);
  };
  put(x, y1, c1);
  if (y0 < 0) return;
  int dir = y1 > y0 ? 1 : -1, between = abs(y1 - y0) - 1;
  for (int k = 1; k <= between; k++) put(k <= between / 2 ? x - 1 : x, y0 + dir * k, k <= between / 2 ? c0 : c1);
}

// The session's prices, stretched across its 20 columns (stretchPrices) and scaled to its own
// high and low so the shape always shows.
// Open market: a line in the day's color with a soft fill down to the bottom.
// Closed market: a blue line (blue = closed, like the moon it replaces), no fill.
// A dotted gray line marks the previous close when the price crossed it. While the market is
// open, the latest price flashes slowly in green or red (pulseDot), `t` seconds since the
// stock appeared; while it's closed, the line is steady.
static void drawSparkline(const StockQuote& q, float t) {
  const int N = StockQuote::SPARK_COLS;
  float pts[N], ext[N];
  if (!stretchPrices(q.spark, N, N, pts, q.sparkExt, ext)) return;
  float lo = INFINITY, hi = -INFINITY;
  for (float v : pts) { lo = min(lo, v); hi = max(hi, v); }
  if (hi - lo < 1e-6f) { lo -= 1; hi += 1; }  // flat: draw it across the middle
  auto yOf = [&](float v) { return SPARK_Y + SPARK_H - 1 - (int)lroundf((v - lo) / (hi - lo) * (SPARK_H - 1)); };

  float prevClose = q.price - q.change;
  if (prevClose >= lo && prevClose <= hi) {
    int y = yOf(prevClose);
    for (int x = SPARK_X; x <= RIGHT; x += 2) pixel(x, y, Colors::DimGray);
  }

  // (Extended hours, with the setting on: those columns fade into blue.)
  int prevY = -1;
  for (int i = 0; i < N; i++) {
    float rgbL[3];
    chartColor(q, ext[i], rgbL);
    uint16_t line = rgb(rgbL[0], rgbL[1], rgbL[2]);
    uint16_t fill = scaleColor(line, 0.3f * (1 - FILL_DIM * constrain(ext[i], 0.0f, 1.0f)));
    int x = SPARK_X + i, y = yOf(pts[i]);
    if (quoteLive(q)) {
      for (int yy = y + 1; yy < SPARK_Y + SPARK_H; yy++) pixel(x, yy, fill);
    }
    // Join to the previous column with a vertical run, so steep moves stay connected (this
    // small chart keeps the classic 1-2 pixel line; the big charts use lineStep).
    int a = prevY < 0 ? y : min(y, prevY), b = prevY < 0 ? y : max(y, prevY);
    for (int yy = a; yy <= b; yy++) pixel(x, yy, line);
    prevY = y;
  }
  if (quoteLive(q)) pulseDot(RIGHT, prevY, q, t);
}

// The change row: the percentage, and the dollar change it can slide over to (points for an
// index), both unsigned (the caret shows the direction), and the field they share: as wide
// as the wider of the two.
static const int CHANGE_X = LEFT + 9, SWAP_GAP = 4;
struct ChangeRow { String pct, dollars; Font pf, df; int field; };
static ChangeRow changeRow(const StockQuote& q) {
  ChangeRow r;
  int room = RIGHT + 1 - CHANGE_X;
  r.pct = String(fabsf(q.changePct), 2) + "%";
  r.pf = fitting(r.pct, room, labelFont());
  r.pct = fit(r.pct, room, r.pf);
  r.dollars = formatPrice(fabsf(q.change));
  if (!q.symbol.startsWith("^") && textWidth("$" + r.dollars, labelFont()) <= room) r.dollars = "$" + r.dollars;
  r.df = fitting(r.dollars, room, labelFont());
  r.dollars = fit(r.dollars, room, r.df);
  r.field = max(textWidth(r.pct, r.pf), textWidth(r.dollars, r.df));
  return r;
}

static String stockLabel(const StockQuote& q) {
  String label = q.label.length() ? q.label : q.symbol;
  label.toUpperCase();
  return label;
}

static Font sideLabelFont(const StockQuote& q);  // (the full-width sparkline's name font, below)
int stockNameLap(const StockQuote& q) {
  return settings.stockNames ? nameLap(stockLabel(q), q.name, sideLabelFont(q)) : 0;
}

// ---------- indices trend ----------
// Top row: the name (left, y=1) and the change, signed (right). The chart fills the rest:
// edge to edge (columns 0-63, down to the bottom row), the session so far stretched across it,
// rows 11-31, scaled to the session's
// high and low and the previous close (dotted gray), so it shows at a glance whether the
// index is above or below where it closed yesterday. Green when it's up, red when it's down,
// with a soft fill underneath; blue with a dim blue fill while the market is closed. While
// it's open, a dot leads the line at its tip, steady while it draws itself, then flashes
// slowly on the latest price.
static const int TREND_TOP = 11, TREND_BOTTOM = PANEL_H - 1;

bool stockTrendStyle(const StockQuote& q) {
  return settings.indexStyle == 1 && q.symbol.startsWith("^") && q.ok && q.hasSpark;
}

bool stockSparkShown(const StockQuote& q) {
  return !stockTrendStyle(q) && settings.stockLayout == 0 && settings.sparkline && q.ok && q.hasSpark && quoteLive(q);  // (closed: nothing flashes)
}

// The trend screen's change, top-right: the percentage and the points it can slide over to
// (like a stock's change row, with "% and $" on), both signed, in one font: the label's when
// the label and the wider of the two fit across on every index shown this way, else the tiny
// font, so all of them match. `field` is as wide as the
// wider of the two; each sits at its right edge.
struct TrendChange { String pct, points; Font f; int field; };
static TrendChange trendChange(const StockQuote& q) {
  TrendChange r;
  const char* sign = q.change < 0 ? "-" : "+";
  r.pct = String(sign) + String(fabsf(q.changePct), 2) + "%";
  r.points = String(sign) + formatPrice(fabsf(q.change));
  bool swaps = settings.changeSwap;
  auto widest = [&](const String& pct, const String& points, Font f) {
    return max(textWidth(pct, f), swaps ? textWidth(points, f) : 0);
  };
  // The same font on every index shown this way: the label's only if every one of them fits.
  r.f = labelFont();
  lockData();
  for (auto& o : dataStore.stocks) {
    if (!stockTrendStyle(o)) continue;
    const char* sg = o.change < 0 ? "-" : "+";
    String p = String(sg) + String(fabsf(o.changePct), 2) + "%", pts = String(sg) + formatPrice(fabsf(o.change));
    if (textWidth(stockLabel(o), r.f) + 4 + widest(p, pts, r.f) > WIDTH) { r.f = Font::Tiny; break; }
  }
  unlockData();
  if (textWidth(stockLabel(q), r.f) + 4 + widest(r.pct, r.points, r.f) > WIDTH) r.f = Font::Tiny;  // (this one, too)
  r.field = widest(r.pct, r.points, r.f);
  return r;
}

static void drawTrendChart(const StockQuote& q, float trendT, int top, int bottom);

static void drawIndexTrend(const StockQuote& q, float swap, int nameOffset, float trendT) {
  clear();
  String label = stockLabel(q);
  uint16_t c = q.change > 0 ? Colors::Green : (q.change < 0 ? Colors::Red : Colors::Gray);

  // The change: the percentage, sliding over to the points and back during the turn when
  // "% and $" is on. Both slide left together inside their field: the percentage out of its
  // left edge, the points in at its right.
  TrendChange tc = trendChange(q);
  int cx = RIGHT + 1 - tc.field, cy = tc.f == Font::Tiny ? 2 : 1;
  rollSign(q.change < 0 ? -1 : 1);
  if (swap <= 0) {
    text(RIGHT + 1 - textWidth(tc.pct, tc.f), cy, tc.pct, c, tc.f);
  } else {
    int dist = tc.field + SWAP_GAP;
    int shift = swap >= 1 ? dist : (int)lroundf(swap * dist);
    if (shift < dist) text(RIGHT + 1 - textWidth(tc.pct, tc.f) - shift, cy, tc.pct, c, tc.f);
    text(RIGHT + 1 - textWidth(tc.points, tc.f) - shift + dist, cy, tc.points, c, tc.f);
    fillRect(0, 0, cx, 10, 0);  // outside the field (the label is drawn after this)
    fillRect(RIGHT + 1, 0, PANEL_W - RIGHT - 1, 10, 0);
  }
  rollSign(1);
  int labelMax = cx - 3 - LEFT;
  int lap = stockNameLap(q);
  if (lap > 0 && nameOffset > 0 && nameOffset < lap) {
    drawNameRun(LEFT, LEFT + labelMax, 1, label, q.name, nameOffset, Colors::White, labelFont());
  } else {
    Font f = fitting(label, labelMax, labelFont());
    text(LEFT, 1, fit(label, labelMax, f), Colors::White, f);
  }

  drawTrendChart(q, trendT, TREND_TOP, TREND_BOTTOM);
}

// A chart of the session from `top` to `bottom`, edge to edge, that draws itself `trendT`
// seconds after its screen started sliding in (-1 = drawn and still): see the "Indices trend"
// notes above. Used by Indices trend and by stocks laid out side by side.
static void drawTrendChart(const StockQuote& q, float trendT, int TREND_TOP, int TREND_BOTTOM) {
  const int N = PANEL_W;  // the chart runs to the panel's edges
  float prevClose = q.price - q.change;
  float lo = prevClose, hi = prevClose;
  for (float v : q.trend) if (!isnan(v)) { lo = min(lo, v); hi = max(hi, v); }
  if (hi - lo < 1e-6f) { lo -= 1; hi += 1; }
  const int lowY = TREND_BOTTOM - (CHART_LINE_PX - 1);  // (room for the line's thickness)
  auto yOf = [&](float v) { return lowY - (int)lroundf((v - lo) / (hi - lo) * (lowY - TREND_TOP)); };

  // Yesterday's close: a dim, solid gray line across. It shows through the fill (added onto
  // it, below), under the line. It draws itself across along with the chart (closeTo, set
  // from `drawn` below), its leading pixel fading in as the line's column does.
  int baseY = yOf(prevClose);
  const int CLOSE_GRAY = 40;
  float closeTo = N;
  auto baseGray = [&](int x) { return (int)lroundf(CLOSE_GRAY * constrain(closeTo - x, 0.0f, 1.0f)); };
  auto drawClose = [&]() {
    for (int x = 0; x < PANEL_W; x++) { int g = baseGray(x); if (g) pixel(x, baseY, rgb(g, g, g)); }
  };
  auto overFill = [&](uint16_t c, int x) {  // the close's gray added onto a fill pixel
    float o[3];
    unpack565(c, o);
    int g = baseGray(x);
    return rgb(min(255.0f, o[0] + g), min(255.0f, o[1] + g), min(255.0f, o[2] + g));
  };

  // The prices so far, stretched across the full width (stretchPrices).
  float line[N], ext[N];
  if (!stretchPrices(q.trend, StockQuote::TREND_COLS, N, line, q.trendExt, ext, true)) return;  // (smoothed)

  // How much of it is drawn: the full width over trendDrawS along cubic-bezier(0.25, 0.1,
  // 0.25, 1) ("In Out Base", the same as CSS's `ease`): a brief gentle start, a quick sweep,
  // then a long, steadily slowing glide onto the latest price. The bezier is solved by
  // bisection on its parameter: `along` gives how far it's drawn at a time (0..1 each), `when`
  // the time a given amount was drawn (for the trail below).
  auto bz = [](float s, float p1, float p2) { float r = 1 - s; return 3 * r * r * s * p1 + 3 * r * s * s * p2 + s * s * s; };
  const float X1 = 0.25f, Y1 = 0.1f, X2 = 0.25f, Y2 = 1;
  auto solve = [&](float target, bool byTime) {  // the bezier's parameter where x (or y) = target
    float lo = 0, hi = 1;
    for (int k = 0; k < 18; k++) {
      float m = (lo + hi) / 2;
      if ((byTime ? bz(m, X1, X2) : bz(m, Y1, Y2)) < target) lo = m; else hi = m;
    }
    return (lo + hi) / 2;
  };
  auto along = [&](float t) { return bz(solve(t, true), Y1, Y2); };
  auto when = [&](float y) { return bz(solve(y, false), X1, X2); };
  // The draw starts TREND_DELAY_S after the index starts sliding in; dt is the time since.
  float dt = trendT < 0 ? -1 : trendT - TREND_DELAY_S;
  float u = trendT < 0 ? 1 : constrain(dt / trendDrawS, 0.0f, 1.0f);
  float drawn = u >= 1 ? N : along(u) * N;
  closeTo = drawn;
  drawClose();
  // While nothing's live the chart turns blue (blue = closed, like the small sparkline), with
  // a dim blue fill, and nothing flashes. Pre-market and after-hours columns (with the setting
  // on) fade from the day's color into blue (chartColor).
  float fillK = quoteLive(q) ? 0.28f : 0.3f;
  // Once the chart is drawn, the fill (green, red or blue) dims by FILL_DIM (and the line by
  // LINE_DIM) in an
  // eased wave (the draw's ease) from the left edge to the right: each column eases down over NIGHT_DIM_COL_S, the
  // first NIGHT_DIM_LEAD_S before the draw finishes (overlapping the glow trail's fade) and
  // the last ending NIGHT_DIM_S later (dithered: ditherMix).
  // It's drawn at full strength until then.
  auto settleAt = [&](int i) {
    if (trendT < 0) return 1.0f;
    // The wave itself moves along the draw's ease (along): a gentle start off the left edge,
    // a quick sweep, then a long glide into the right. Column i starts when the wave reaches
    // it (when), and eases down along it too.
    float p = N > 1 ? i / (float)(N - 1) : 0;
    float start = when(p) * (NIGHT_DIM_S - NIGHT_DIM_COL_S);
    float k = (dt - (trendDrawS - NIGHT_DIM_LEAD_S) - start) / NIGHT_DIM_COL_S;
    return k <= 0 ? 0.0f : k >= 1 ? 1.0f : along(k);
  };
  // A bright trail: each column is drawn very bright (the line lifted a little toward white, the fill
  // much stronger) and fades to its usual brightness over TREND_TRAIL_S after it's drawn, so
  // the leading part of the line glows and the glow follows the tip across.
  float lineRGB[3], fillRGB[3], dimRGB[3], hotLine[3], hotFill[3];
  auto colorsAt = [&](int i) {
    chartColor(q, ext[i], lineRGB);
    float dimK = fillK * (1 - FILL_DIM);
    for (int k = 0; k < 3; k++) {
      fillRGB[k] = lineRGB[k] * fillK;
      dimRGB[k] = lineRGB[k] * dimK;
      hotLine[k] = lineRGB[k] + (255 - lineRGB[k]) * 0.3f;  // (more would turn red pink)
      hotFill[k] = lineRGB[k] * 0.75f;
    }
  };
  auto mix = [](const float* a, const float* b, float k, float level) {
    return rgb((a[0] + (b[0] - a[0]) * k) * level, (a[1] + (b[1] - a[1]) * k) * level, (a[2] + (b[2] - a[2]) * k) * level);
  };
  // The column being revealed fades in as it goes (it's that far drawn), so the slow start
  // and finish still move smoothly rather than waiting a whole column at a time.
  int prevY = -1, lastX = -1, lastY = -1;
  uint16_t prevLc = 0;
  for (int i = 0; i < N && i < drawn; i++) {
    float f = min(1.0f, drawn - i);
    float heat = 0;  // 1 = just drawn (brightest), 0 = settled
    if (trendT >= 0 && dt < trendDrawS + TREND_TRAIL_S) {
      float doneAt = (i + 1 >= N) ? 1 : when((i + 1) / (float)N);  // when it was fully drawn
      float age = f < 1 ? 0 : max(0.0f, dt - doneAt * trendDrawS);
      heat = 1 - smootherstep(age / TREND_TRAIL_S);
    }
    colorsAt(i);
    float settle = settleAt(i);
    float lineNow[3];  // the line dims in the same wave as the fill, by LINE_DIM
    for (int k = 0; k < 3; k++) lineNow[k] = lineRGB[k] * (1 - LINE_DIM * settle);
    uint16_t lc = mix(lineNow, hotLine, heat, f);
    uint16_t fc = mix(fillRGB, hotFill, heat, f), fcDim = mix(dimRGB, hotFill, heat, f);
    int x = i, y = yOf(line[i]);
    for (int yy = y + 1; yy <= TREND_BOTTOM; yy++) {
      uint16_t c = ditherMix(fc, fcDim, settle, x, yy);
      pixel(x, yy, yy == baseY && baseGray(x) ? overFill(c, x) : c);
    }
    lineStep(x, prevY, y, prevLc, lc, TREND_BOTTOM);
    prevY = y;
    prevLc = lc;
    if (f >= 1) { lastX = x; lastY = y; }
  }
  // The tip leads the line as a steady dot at the flash's brightest (pure, full color) while
  // it draws, then flashes slowly on the latest price, starting from that brightest. Only
  // while the stock is trading (the regular session, or pre-market and after-hours with that
  // setting on).
  if (lastX < 0 || !quoteLive(q)) return;
  // Its color follows the line's at that column: the day's green or red until the line reaches
  // after-hours, then fading into blue just as the line and fill do.
  pulseDot(lastX, lastY, q, trendT < 0 ? 0 : max(0.0f, dt - trendDrawS), CHART_LINE_PX, ext[lastX]);
}

// ---------- stocks with a full-width sparkline ----------
// Top-left: the name (y=1). Top-right, stacked and right-aligned in the 4x6 number font: the
// price (y=1) and the change, signed (y=8). The rest (rows 16-31, two rows below the change) is a sparkline of the
// session, edge to edge, that draws itself like Indices trend's. The change slides over to
// the dollar change (points for an index) and back when "% and $" is on.
static const int SIDE_PRICE_Y = 1, SIDE_CHANGE_Y = 8, SIDE_CHART_TOP = 16;

bool stockSideStyle(const StockQuote& q) { return !stockTrendStyle(q) && settings.sparkline && settings.stockLayout == 1; }

// The pieces: the price and the change (and its field, as wide as the wider of the
// percentage and the dollar change), and the name in the label's font with whatever room the
// wider of the price and the change leaves (2px apart). When the name doesn't fit: a price
// over 1,000 drops its cents (6,939), then the name goes tiny, then a price over 100 drops
// its cents.
struct SideRow { String price, pct, dollars; Font lf; int labelRoom, field; };
static SideRow sideRow(const StockQuote& q) {
  SideRow r;
  const char* sign = q.change < 0 ? "-" : "+";
  r.pct = String(sign) + String(fabsf(q.changePct), 2) + "%";
  r.dollars = String(sign) + (q.symbol.startsWith("^") ? "" : "$") + formatPrice(fabsf(q.change));
  r.field = max(textWidth(r.pct, Font::Mid), settings.changeSwap ? textWidth(r.dollars, Font::Mid) : 0);

  String label = stockLabel(q);
  r.price = formatPrice(q.price);
  auto room = [&] { return WIDTH - max(textWidth(r.price, Font::Mid), r.field) - 2; };
  auto fits = [&] { return textWidth(label, r.lf) <= room(); };
  r.lf = fitting(label, room(), labelFont());
  if (!fits() && q.price >= 1000) r.price = withCommas(lroundf(q.price));
  if (!fits()) r.lf = Font::Tiny;
  if (!fits() && q.price >= 100) r.price = withCommas(lroundf(q.price));
  r.labelRoom = max(0, room());
  return r;
}

static void drawStockSide(const StockQuote& q, float swap, int nameOffset, float trendT) {
  clear();
  String label = stockLabel(q);
  SideRow r = sideRow(q);
  int ly = r.lf == Font::Tiny ? 2 : 1;
  int lap = stockNameLap(q);
  if (lap > 0 && nameOffset > 0 && nameOffset < lap) {
    drawNameRun(LEFT, LEFT + r.labelRoom - 1, ly, label, q.name, nameOffset, Colors::White, r.lf);
  } else {
    text(LEFT, ly, fit(label, r.labelRoom, r.lf), Colors::White, r.lf);
  }
  if (!q.ok) {
    text(LEFT, 13, "loading...", Colors::DimGray, Font::Tiny);
    return;
  }
  text(RIGHT + 1 - textWidth(r.price, Font::Mid), SIDE_PRICE_Y, r.price, Colors::White, Font::Mid);

  uint16_t c = q.change > 0 ? Colors::Green : (q.change < 0 ? Colors::Red : Colors::Gray);
  int cx = RIGHT + 1 - r.field, cy = SIDE_CHANGE_Y;
  rollSign(q.change < 0 ? -1 : 1);
  if (swap <= 0) {
    text(RIGHT + 1 - textWidth(r.pct, Font::Mid), cy, r.pct, c, Font::Mid);
  } else {
    int dist = r.field + SWAP_GAP;
    int shift = swap >= 1 ? dist : (int)lroundf(swap * dist);
    if (shift < dist) text(RIGHT + 1 - textWidth(r.pct, Font::Mid) - shift, cy, r.pct, c, Font::Mid);
    text(RIGHT + 1 - textWidth(r.dollars, Font::Mid) - shift + dist, cy, r.dollars, c, Font::Mid);
    fillRect(0, cy, cx, 7, 0);  // outside the field
    fillRect(RIGHT + 1, cy, PANEL_W - RIGHT - 1, 7, 0);
  }
  rollSign(1);

  if (q.hasSpark) drawTrendChart(q, trendT, SIDE_CHART_TOP, PANEL_H - 1);
}

static Font sideLabelFont(const StockQuote& q) { return stockSideStyle(q) ? sideRow(q).lf : labelFont(); }

// A price too old to pass as current, because fetches are failing: 10 minutes while it's
// trading (fetched every minute), 75 while the market is closed (every 30), or from before an
// open that was 10 minutes ago.
static bool quoteOld(const StockQuote& q) {
  time_t now = time(nullptr);
  int64_t age = (millis() - q.fetchedMs) / 1000;
  if (q.ok && now >= 1700000000 && (openpolicy::missedOpen(q.openAt, now, age) || openpolicy::missedOpen(q.preAt, now, age))) return true;
  return q.ok && millis() - q.fetchedMs > (quoteLive(q) ? 10UL : 75UL) * 60 * 1000;
}

static void drawStockCard(const StockQuote& q, float swap, int nameOffset, float trendT);
void drawStock(const StockQuote& q, float swap, int nameOffset, float trendT) {
  drawStockCard(q, swap, nameOffset, trendT);
  if (!quoteOld(q)) return;
  // "OFFLINE" under the name where there's room (the full-width sparkline), else an amber dot
  // in the top-left corner.
  if (stockSideStyle(q) && sideRow(q).labelRoom >= textWidth("OFFLINE", Font::Tiny)) text(LEFT, 9, "OFFLINE", Colors::Amber, Font::Tiny);
  else fillRect(0, 0, 2, 2, Colors::Amber);
}

static void drawStockCard(const StockQuote& q, float swap, int nameOffset, float trendT) {
  if (stockTrendStyle(q)) { drawIndexTrend(q, swap, nameOffset, trendT); return; }
  if (stockSideStyle(q)) { drawStockSide(q, swap, nameOffset, trendT); return; }
  clear();
  String label = stockLabel(q);

  // Top-right corner: the sparkline when it's on (blue while the market is closed);
  // otherwise a blue crescent moon while the market is closed.
  bool spark = settings.sparkline && q.ok && q.hasSpark;
  bool showMoon = !spark && q.ok && !q.marketOpen;
  int labelMax = spark ? SPARK_X - 3 - LEFT : (showMoon ? WIDTH - 5 - 2 : WIDTH);
  Font lf = fitting(label, labelMax, labelFont());
  int lap = stockNameLap(q);
  if (lap > 0 && nameOffset > 0 && nameOffset < lap) {
    drawNameRun(LEFT, LEFT + labelMax, 2, label, q.name, nameOffset, Colors::White, labelFont());
  } else {
    text(LEFT, 2, fit(label, labelMax, lf), Colors::White, lf);
  }
  if (spark) drawSparkline(q, trendT < 0 ? 0 : trendT);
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
  ChangeRow r = changeRow(q);
  // The percentage is shown without its sign, so tell the roll what it really is: a loss
  // getting bigger rolls down, like the price.
  rollSign(q.change < 0 ? -1 : 1);
  if (swap <= 0) {
    text(CHANGE_X, 22, r.pct, c, r.pf);
  } else {
    // Both numbers slide left together inside the numbers' own field (as wide as the wider
    // of the two): the percentage out of its left edge, the dollar change in at its right.
    int dist = r.field + SWAP_GAP;
    int shift = swap >= 1 ? dist : (int)lroundf(swap * dist);
    if (shift < dist) text(CHANGE_X - shift, 22, r.pct, c, r.pf);
    text(CHANGE_X - shift + dist, 22, r.dollars, c, r.df);
    fillRect(0, 21, CHANGE_X, 9, 0);  // the caret is drawn after this
    fillRect(CHANGE_X + r.field, 21, PANEL_W - CHANGE_X - r.field, 9, 0);
  }
  rollSign(1);
  if (q.change >= 0) triangleUp(LEFT, 24, c);
  else triangleDown(LEFT, 23, c);
}

int stockSwapDistance(const StockQuote& q) {
  int field = stockTrendStyle(q) ? trendChange(q).field : stockSideStyle(q) ? sideRow(q).field : changeRow(q).field;
  return field + SWAP_GAP;
}

bool stockChartDraws(const StockQuote& q) { return stockTrendStyle(q) || (stockSideStyle(q) && q.ok && q.hasSpark); }

// ---------- clock ----------
// ---------- holiday decorations ----------
// On a holiday the clock gets a border, icons and colored digits (designs in
// mockups/holiday-clock-final.png). For HOLIDAY_ANIM_MS after the clock appears it
// animates (fireworks, waving flags, falling leaves...), then holds still.

struct RGB { uint8_t r, g, b; };
static const RGB C_WHITE{255, 255, 255}, C_RED{255, 30, 30}, C_BLUE{40, 90, 255}, C_GREEN{0, 200, 60},
    C_GOLD{255, 190, 40}, C_ORANGE{255, 120, 20}, C_BROWN{140, 70, 20}, C_YEL{255, 220, 0},
    C_PINK{255, 90, 170}, C_LILAC{170, 120, 255}, C_MINT{80, 230, 160},
    C_SKY{80, 180, 255}, C_BUTTER{255, 230, 90}, C_DAD{40, 110, 255};

static uint16_t col(RGB c) { return rgb(c.r, c.g, c.b); }
static RGB dimRGB(RGB c, float f) {
  f = constrain(f, 0.0f, 1.0f);
  return {(uint8_t)(c.r * f), (uint8_t)(c.g * f), (uint8_t)(c.b * f)};
}
static RGB mixRGB(RGB a, RGB b, float k) {
  return {(uint8_t)(a.r + (b.r - a.r) * k), (uint8_t)(a.g + (b.g - a.g) * k), (uint8_t)(a.b + (b.b - a.b) * k)};
}
static void px(int x, int y, RGB c) {
  if (x >= 0 && x < PANEL_W && y >= 0 && y < PANEL_H) pixel(x, y, col(c));
}
static int iround(float v) { return (int)lroundf(v); }
static float easeIO(float p) { return 0.5f - 0.5f * cosf(PI * constrain(p, 0.0f, 1.0f)); }

// Draws a picture made of characters; `color(ch, out)` says which characters are lit.
template <class F>
static void blit(int x, int y, const char* const* rows, int n, F color) {
  for (int r = 0; r < n; r++)
    for (int i = 0; rows[r][i]; i++) {
      RGB c;
      if (color(rows[r][i], c)) px(x + i, y + r, c);
    }
}

static const char* const FLAG[] = {"BBBRRRR", "BBBWWWW", "BBBRRRR", "WWWWWWW", "RRRRRRR"};
static const char* const TREE[] = {"...Y...", "...G...", "..GGG..", "..GRG..", ".GGGGG.",
                                   ".GBGGG.", "GGGGGYG", "...T...", "..TTT.."};
static const char* const TURKEY[] = {"..RRRRR..", ".ROOOOOR.", "ROYYYYYOR", "ROYBBBYOR",
                                     "ROYBBBBHH", "...BBBB.H", "....T.T.."};
static const char* const SHAMROCK[] = {"...##.##...", "..#######..", "..#######..", "...#####...",
                                       ".##..#..##.", "####.#.####", "#####d#####", ".####d####.",
                                       "..##.s.##..", ".....s.....", "....s......"};
static const char* const EGG[] = {"..XXX..", ".XXXXX.", ".XXXXX.", "XXXXXXX", "XXXXXXX",
                                  "XXXXXXX", "XXXXXXX", ".XXXXX.", "..XXX.."};
static const char* const HEART[] = {".#.#.", "#####", ".###.", "..#.."};

static void easterEgg(int x, int y, const RGB bands[9]) {
  for (int r = 0; r < 9; r++)
    for (int i = 0; EGG[r][i]; i++) {
      if (EGG[r][i] != 'X') continue;
      RGB c = bands[r];
      if (r == 4 && i % 2 == 0) c = C_WHITE;         // a dotted band
      if (r == 2 && (i + r) % 2 == 0) c = bands[3];  // a zigzag band
      px(x + i, y + r, c);
    }
}

static void flag(int x, int y, bool anim, float t) {
  for (int i = 0; i < 7; i++) {
    int dy = anim ? iround(sinf(t * 9 - i * 0.9f) * 0.8f) : 0;  // waving: columns bob
    for (int r = 0; r < 5; r++) {
      char ch = FLAG[r][i];
      px(x + i, y + r + dy, ch == 'B' ? C_BLUE : ch == 'R' ? C_RED : C_WHITE);
    }
  }
}

static bool turkeyColor(char ch, RGB& c) {
  switch (ch) {
    case 'R': case 'H': c = C_RED; return true;
    case 'O': case 'T': c = C_ORANGE; return true;
    case 'Y': c = C_YEL; return true;
    case 'B': c = C_BROWN; return true;
  }
  return false;
}

// Decorations behind the time.
// Fireworks behind the time: three bursts that open out and fade, one after another.
static void fireworks(float t, const RGB colors[3]) {
  struct { int x, y; float t0; } bursts[] = {{12, 8, 0}, {50, 9, 0.35f}, {31, 6, 0.8f}};
  for (int i = 0; i < 3; i++) {
    float p = (t - bursts[i].t0) / 0.9f;
    if (p < 0 || p > 1) continue;
    float r = 1 + p * 8;
    RGB c = dimRGB(colors[i], 0.9f * (1 - p));
    for (int a = 0; a < 12; a++) {
      float ang = a * PI / 6;
      for (float k : {r - 1.5f, r}) px(iround(bursts[i].x + cosf(ang) * k), iround(bursts[i].y + sinf(ang) * k), c);
    }
  }
}

// Behind the time. No borders or edge decorations: only New Year's has anything around
// the edge (its confetti, in holidayFront).
static void holidayBack(Holiday h, bool anim, float t) {
  switch (h) {
    case Holiday::NewYear:
      if (anim) { const RGB c[3] = {C_RED, C_BLUE, C_GREEN}; fireworks(t, c); }
      break;
    case Holiday::July4:
      if (anim) { const RGB c[3] = {C_RED, C_BLUE, C_WHITE}; fireworks(t, c); }
      break;
    case Holiday::Thanksgiving:
      if (anim) {  // leaves drift down
        const RGB leaves[4] = {C_RED, C_ORANGE, C_YEL, C_BROWN};
        const struct { int x; float t0; } fall[] = {{5, 0}, {18, .3f}, {31, .1f}, {44, .45f}, {57, .2f}, {12, .7f}, {38, .8f}, {51, .6f}};
        for (int i = 0; i < 8; i++) {
          float p = (t - fall[i].t0) / 1.3f;
          if (p < 0 || p > 1) continue;
          int y = iround(p * 31), x = fall[i].x + iround(sinf(p * 7 + i) * 2.5f);
          RGB c = leaves[i % 4];
          px(x, y, c);
          px(x + 1, y, dimRGB(c, 0.6f));
        }
      }
      break;
    case Holiday::Mothers:
      if (anim) {  // little hearts float up and fade
        const struct { int x; float t0; } hearts[] = {{8, 0}, {20, .4f}, {44, .2f}, {56, .6f}, {32, .9f}};
        for (auto& hh : hearts) {
          float p = (t - hh.t0) / 1.1f;
          if (p < 0 || p > 1) continue;
          RGB c = dimRGB(C_PINK, 1 - p * 0.7f);
          blit(hh.x, iround(29 - p * 26), HEART, 4, [&](char ch, RGB& o) { o = c; return ch == '#'; });
        }
      }
      break;
    default: break;
  }
}

// Icons and confetti over the picture.
static void holidayFront(Holiday h, bool anim, float t) {
  switch (h) {
    case Holiday::NewYear: {
      static const struct { int8_t x, y; } pts[] = {{3, 29}, {10, 30}, {20, 29}, {30, 30}, {40, 29}, {50, 30}, {60, 29},
                                                     {1, 1}, {62, 1}, {1, 20}, {62, 20}, {14, 31}, {46, 31}};
      const RGB cols[4] = {C_RED, C_BLUE, C_GREEN, C_GOLD};
      for (int i = 0; i < 13; i++) {
        if (anim) {  // confetti falls into place
          float p = easeIO((t - 0.2f - i * 0.06f) / 1.2f);
          px(pts[i].x + iround(sinf(t * 6 + i) * 1.2f * (1 - p)), iround(-2 + (pts[i].y + 2) * p), cols[i % 4]);
        } else {
          px(pts[i].x, pts[i].y, cols[i % 4]);
        }
      }
      break;
    }
    case Holiday::July4:
      flag(5, 23, anim, t);
      flag(52, 23, anim, t);
      break;
    case Holiday::StPatrick:
      for (int sx : {2, 51}) {
        int bob = anim ? iround(sinf(t * 7 + sx)) : 0;
        blit(sx, 20 + bob, SHAMROCK, 11, [](char ch, RGB& c) {
          c = ch == '#' ? C_GREEN : ch == 'd' ? RGB{0, 110, 35} : RGB{0, 150, 45};
          return ch != '.';
        });
      }
      break;
    case Holiday::Thanksgiving:
      for (int tx : {3, 51}) {
        if (anim && (int)(t * 4) % 2) {  // the tail fans flutter
          blit(tx, 22, TURKEY, 3, [](char ch, RGB& c) {
            c = ch == 'R' ? C_ORANGE : ch == 'O' ? C_YEL : C_RED;
            return ch != '.';
          });
          blit(tx, 25, TURKEY + 3, 4, turkeyColor);
        } else {
          blit(tx, 22, TURKEY, 7, turkeyColor);
        }
      }
      break;
    case Holiday::Christmas:
      for (int tx : {5, 52}) {
        blit(tx, 21, TREE, 9, [](char ch, RGB& c) {
          switch (ch) {
            case 'G': c = C_GREEN; return true;
            case 'Y': c = C_YEL; return true;
            case 'R': c = C_RED; return true;
            case 'B': c = C_BLUE; return true;
            case 'T': c = C_BROWN; return true;
          }
          return false;
        });
        if (anim && (int)(t * 5) % 2) px(tx + 3, 21, C_WHITE);  // the star twinkles
      }
      break;
    case Holiday::Easter: {
      static const RGB egg1[9] = {C_PINK, C_PINK, C_BUTTER, C_BUTTER, C_SKY, C_SKY, C_MINT, C_MINT, C_MINT};
      static const RGB egg2[9] = {C_LILAC, C_LILAC, C_MINT, C_MINT, C_PINK, C_PINK, C_BUTTER, C_BUTTER, C_BUTTER};
      auto hop = [&](float ph) { return anim ? -abs(iround(sinf(t * 8 + ph) * 2)) : 0; };
      easterEgg(4, 20 + hop(0), egg1);
      easterEgg(53, 20 + hop(1.5f), egg2);
      break;
    }
    default: break;
  }
}

volatile int32_t clockColorPreview = -1;
volatile uint32_t clockColorPreviewMs = 0;
bool clockColorPreviewing() {
  return clockColorPreview >= 0 && millis() - clockColorPreviewMs < CLOCK_COLOR_PREVIEW_MS;
}

// The clock's own color (white unless "Custom color" is on; or the one being picked), and the dimmer shade for the
// date and AM/PM: 59% of it, so the default white gives the usual gray (150, 150, 150).
// Without a clock color of its own, it follows the text color setting (clockTint).
static uint32_t clockTint = 0xFFFFFF;
static uint16_t clockInk(float shade = 1) {
  uint32_t c = clockColorPreviewing() ? (uint32_t)clockColorPreview : settings.clockColorOn ? settings.clockColor : clockTint;
  return rgb(((c >> 16) & 0xFF) * shade, ((c >> 8) & 0xFF) * shade, (c & 0xFF) * shade);
}

// The time's color, per character (':' counts).
static uint16_t timeColor(Holiday h, int k) {
  switch (h) {
    case Holiday::July4: { const RGB c[4] = {C_RED, C_WHITE, C_WHITE, C_BLUE}; return col(c[k % 4]); }
    case Holiday::StPatrick: return col(C_GREEN);
    case Holiday::Thanksgiving: return col(C_ORANGE);
    case Holiday::Christmas: return col(k == 1 || k % 2 ? C_GREEN : C_RED);
    case Holiday::Easter: { const RGB c[4] = {C_PINK, C_LILAC, C_SKY, C_MINT}; return col(c[k % 4]); }
    case Holiday::None: return clockInk();
    default: return Colors::White;
  }
}

Holiday clockHoliday() {
  Holiday p = holidayPreview;
  if (p != Holiday::None) return p;
  time_t now = time(nullptr);
  if (now < 1700000000) return Holiday::None;  // clock not set yet
  struct tm t;
  localtime_r(&now, &t);
  return holidayOn(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

// ---------- clock ----------
// Big 12-hour time at y=3 (glyphs end at y=16) with a small AM/PM to its right,
// centered together; the date ("FRI DEC 4") at y=22. On a holiday, decorations
// around it (above).

void drawClock(float animT) {
  clear();
  rollDirection(1);  // time only goes forward: 12:59 -> 1:00 rolls up too
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  Holiday h = clockHoliday();
  // The clock has its own color setting (clockInk), and holidays keep their own colors, so
  // the text color setting doesn't tint it again.
  clockTint = textTint();
  setTextTint(0xFFFFFF);
  bool anim = h != Holiday::None && animT >= 0 && animT < HOLIDAY_ANIM_MS / 1000.0f;
  float at = anim ? animT : 0;
  holidayBack(h, anim, at);

  int hour = t.tm_hour % 12;
  if (hour == 0) hour = 12;
  char hm[6];
  snprintf(hm, sizeof(hm), "%d:%02d", hour, t.tm_min);
  String ampm = t.tm_hour < 12 ? "AM" : "PM";
  uint16_t colors[6];
  for (int k = 0; k < 6; k++) colors[k] = timeColor(h, k);

  // Widest case "12:59 PM" is exactly 60px: 50 for the time, a 3px gap, 7 for AM/PM.
  int total = bigTextWidth(hm) + 3 + textWidth(ampm, Font::Tiny);
  int end = bigText(LEFT + (WIDTH - total) / 2, 3, hm, colors) - 2;  // bigText adds a 2px gap
  text(end + 3, 3, ampm, h == Holiday::None ? clockInk(0.59f) : Colors::Gray, Font::Tiny);

  if (h == Holiday::None) {
    char date[16];
    strftime(date, sizeof(date), "%a %b %d", &t);  // "Fri Dec 04"
    String d = date;
    d.replace(" 0", " ");  // drop the leading zero on the day
    d.toUpperCase();
    Font df = fitting(d, WIDTH, labelFont());
    textCenter(22, d, clockInk(0.59f), df);
  } else if (h == Holiday::NewYear || h == Holiday::Mothers || h == Holiday::Fathers) {
    // A message in place of the date.
    String msg = h == Holiday::NewYear ? "HAPPY NEW YEAR" : h == Holiday::Mothers ? "MOTHER'S DAY" : "FATHER'S DAY";
    int x = (PANEL_W - textWidth(msg, Font::Tiny)) / 2;
    for (size_t i = 0; i < msg.length(); x += textWidth(String(msg[i]), Font::Tiny) + 1, i++) {
      RGB c = h == Holiday::Mothers ? C_PINK : h == Holiday::Fathers ? C_DAD : C_GOLD;
      if (h == Holiday::NewYear && anim) {
        // A gold shimmer: a pale band sweeps across twice over a gold/orange base.
        RGB base = mixRGB({255, 140, 20}, C_GOLD, 0.5f + 0.5f * sinf(at * 5 + i * 0.7f));
        float n = msg.length() + 6;
        float pos = fmodf(at / (HOLIDAY_ANIM_MS / 1000.0f) * 2 * n, n) - 3;
        float glow = max(0.0f, 1 - fabsf(i - pos) / 2.5f);
        c = mixRGB(base, {255, 240, 170}, glow);
      }
      text(x, 22, String(msg[i]), col(c), Font::Tiny);
    }
  } else {
    // The date without the weekday ("DEC 25"), between the icons.
    static const char* const MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    int m = t.tm_mon + 1, d = t.tm_mday;
    if (holidayPreview != Holiday::None) holidayDate(h, t.tm_year + 1900, m, d);
    textCenter(22, String(MONTHS[m - 1]) + " " + d, Colors::White, Font::Normal);
  }
  holidayFront(h, anim, at);
  rollDirection(0);
  setTextTint(clockTint);
}

// ---------- markets ----------
// Title y=1, then two columns of three exchanges at y=11, 18, 25 (tiny glyphs end at y=29).
// Each row: a dot (green = open, red = closed), then the exchange name.

// World time, list style: "WORLD TIME" on top, then the places. Up to three: one per row, a
// dot (amber by day, blue by night), the label, and the time on the right in the number font
// with AM / PM. Four to six: two columns of three, each place its label and the time (no AM /
// PM: the time itself is amber by day and blue by night).
void drawWorldTime(const std::vector<WorldTimeItem>& zones) {
  clear();
  text(LEFT, 1, fit("WORLD TIME", WIDTH, labelFont()), Colors::White, fitting("WORLD TIME", WIDTH, labelFont()));
  time_t now = time(nullptr);
  bool known = now >= 1700000000;  // before NTP sync: gray dots, no times
  const int rows[3] = {11, 18, 25};
  int n = min((int)zones.size(), WORLD_TIME_MAX);
  for (int k = 0; k < n; k++) {
    int zi = worldZoneIndex(zones[k].zone);
    if (zi < 0) continue;
    String label = zones[k].label.isEmpty() ? String(WORLD_ZONES[zi].id) : zones[k].label;
    ZoneTime zt = zoneLocal(zi, now);
    uint16_t c = !known ? Colors::DimGray : zt.day ? Colors::Amber : Colors::Blue;
    String clock = zoneClock(zt);
    if (n <= 3) {
      int y = rows[k];
      dot(LEFT, y, c);
      int tw = textWidth(clock, Font::Mid) + 2 + textWidth(zoneAmPm(zt), Font::Tiny);
      text(LEFT + 7, y, fit(label, WIDTH - 7 - tw - 2, Font::Tiny), Colors::White, Font::Tiny);
      if (!known) continue;
      int x = RIGHT + 1 - tw;
      text(x, y - 1, clock, Colors::White, Font::Mid);
      text(x + textWidth(clock, Font::Mid) + 2, y, zoneAmPm(zt), Colors::White, Font::Tiny);
    } else {
      int x = LEFT + (k / 3) * 31, y = rows[k % 3], cell = 29;
      int tw = known ? textWidth(clock, Font::Tiny) : 0;
      text(x, y, fit(label, cell - tw - 2, Font::Tiny), Colors::White, Font::Tiny);
      if (known) text(x + cell - tw, y, clock, c, Font::Tiny);
    }
  }
}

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

// ---------- biggest movers ----------
// A tape that moves continuously: drawMovers is called for every frame with the distance
// the tape has moved so far, and the tape repeats once it runs out. Normal font only.

static String moveText(float pct) { return String(fabsf(pct), 1) + "%"; }

// Lays `n` items out left to right (width(i) includes the gap after item i) and draws the
// ones that are on the panel at offset `off`, repeating the row so it loops. Returns its length.
template <class W, class D>
static int tape(int n, float off, W width, D draw) {
  int len = 0;
  for (int i = 0; i < n; i++) len += width(i);
  if (len <= 0) return 0;
  int o = ((int)floorf(off)) % len;
  for (int base = -o; base < PANEL_W; base += len) {
    int x = base;
    for (int i = 0; i < n; i++) {
      int w = width(i);
      if (x < PANEL_W && x + w > 0) draw(i, x);
      x += w;
    }
  }
  return len;
}

static void smallTriangle(int x, int y, bool up, uint16_t c) {  // 5 wide x 3 tall
  for (int r = 0; r < 3; r++) {
    int w = up ? 2 * r + 1 : 5 - 2 * r;
    fillRect(x + (5 - w) / 2, y + r, w, 1, c);
  }
}

// "TODAY" while the newest quotes are from today, else the session's date ("DEC 5").
static String sessionLabel(time_t session) {
  time_t now = time(nullptr);
  if (!session) return "TODAY";
  struct tm a, b;
  localtime_r(&session, &a);
  localtime_r(&now, &b);
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) return "TODAY";
  char buf[12];
  strftime(buf, sizeof(buf), "%b %d", &a);
  String d = buf;
  d.replace(" 0", " ");
  d.toUpperCase();
  return d;
}

int drawMovers(const MoversData& m, int style, int count, float offset) {
  clear();
  uint16_t dim = rgb(70, 70, 70), yellow = rgb(255, 200, 0);
  if (style == 0) {
    // Columns: a "TOP MOVERS" card, then each mover as symbol / price / change, with
    // dotted lines between them.
    std::vector<Mover> list = topMovers(m, count);
    String when = sessionLabel(m.session);
    auto width = [&](int i) {
      if (i == 0) return textWidth("MOVERS", Font::Normal) + 8;
      const Mover& v = list[i - 1];
      int w = max(textWidth(v.symbol, Font::Normal), textWidth(formatPrice(v.price), Font::Normal));
      w = max(w, 9 + textWidth(moveText(v.pct), Font::Normal));
      return 6 + w + 6;
    };
    return tape((int)list.size() + 1, offset, width, [&](int i, int x) {
      if (i == 0) {
        text(x, 4, "TOP", yellow);
        text(x, 14, "MOVERS", yellow);
        text(x, 24, when, Colors::Gray);
        return;
      }
      const Mover& v = list[i - 1];
      for (int y = 3; y < 30; y += 2) pixel(x, y, dim);
      x += 6;
      bool up = v.pct >= 0;
      uint16_t c = up ? Colors::Green : Colors::Red;
      text(x, 2, v.symbol, Colors::White);
      text(x, 12, formatPrice(v.price), Colors::White);
      if (up) triangleUp(x, 24, c); else triangleDown(x, 23, c);
      text(x + 9, 22, moveText(v.pct), c);
    });
  }

  // Gainers over losers: two tapes, the losers moving a little slower.
  int half = (count + 1) / 2;
  std::vector<Mover> rows[2] = {topGainers(m, half), topLosers(m, half)};
  const int ys[2] = {5, 21};
  int lap = 0;
  for (int r = 0; r < 2; r++) {
    const std::vector<Mover>& list = rows[r];
    int y = ys[r];
    String none = r == 0 ? "NO GAINERS" : "NO LOSERS";
    auto width = [&](int i) {
      if (list.empty()) return max(PANEL_W, textWidth(none, Font::Normal) + 12);
      const Mover& v = list[i];
      return textWidth(v.symbol, Font::Normal) + 4 + 7 + textWidth(moveText(v.pct), Font::Normal) + 12;
    };
    int len = tape(list.empty() ? 1 : (int)list.size(), r == 0 ? offset : offset * 0.8f, width, [&](int i, int x) {
      if (list.empty()) { text(x + 2, y, none, Colors::Gray); return; }
      const Mover& v = list[i];
      bool up = v.pct >= 0;
      uint16_t c = up ? Colors::Green : Colors::Red;
      text(x, y, v.symbol, Colors::White);
      x += textWidth(v.symbol, Font::Normal) + 4;
      smallTriangle(x, y + 2, up, c);
      text(x + 7, y, moveText(v.pct), c);
    });
    if (r == 0) lap = len;
  }
  for (int x = 0; x < PANEL_W; x += 2) pixel(x, 16, dim);
  return lap;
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
  if (g.sport == Sport::Hockey) {
    // P1-P3, then OT (playoffs: 2OT, 3OT...), or SO for a regular-season shootout.
    String d = g.shortDetail;
    d.toUpperCase();
    if (d.indexOf("SO") >= 0 || d.indexOf("SHOOTOUT") >= 0) return "SO";
    if (p <= 3) return "P" + String(p);
    return p == 4 ? "OT" : String(p - 3) + "OT";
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
// A stick on the diagonal with its blade along the bottom, and a puck beside it.
static const Icon HOCKEY = {7, 7, {"......S",
                                   ".....S.",
                                   "....S..",
                                   "...S...",
                                   "..S....",
                                   "SSS..PP",
                                   ".....PP"}};

static const Icon& iconFor(Sport s) {
  return s == Sport::Baseball ? BASEBALL : s == Sport::Basketball ? BASKETBALL : s == Sport::Hockey ? HOCKEY : FOOTBALL;
}

static uint16_t iconColor(char c) {
  switch (c) {
    case 'B': return rgb(140, 50, 10);   // football leather (darker than the basketball)
    case 'W': return rgb(235, 235, 235);
    case 'R': return rgb(230, 30, 30);   // baseball stitches
    case 'O': return rgb(255, 110, 0);   // basketball
    case 'D': return rgb(60, 15, 0);     // basketball seams
    case 'S': return rgb(200, 150, 80);  // hockey stick
    case 'P': return rgb(110, 110, 120); // puck (black would vanish on the panel)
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

int gameNameLap(const Game& g) {
  if (!settings.teamNames) return 0;
  return max(nameLap(g.away.abbr, g.away.name, labelFont()), nameLap(g.home.abbr, g.home.name, labelFont()));
}

static void drawTeamRow(int y, const TeamLine& t, const TeamLine& other, const Game& g, GameHighlight::Style style, int nameOffset) {
  uint16_t ink = Colors::White;
  uint16_t team = teamColor(t.color, t.altColor);
  if (style == GameHighlight::Solid) {
    fillRect(0, y - 1, PANEL_W, 9, team);  // the whole row lights up in the team's color
    ink = 0;                               // with the text knocked out in black
  } else {
    fillRect(LEFT, y, 2, 7, team);
  }
  int abbrX = LEFT + 4;
  // Full names: the abbreviation runs across the space left of the score (or record).
  int lap = settings.teamNames ? nameLap(t.abbr, t.name, labelFont()) : 0;
  bool running = lap > 0 && nameOffset > 0 && nameOffset < lap;
  if (running) {
    int right = g.state == "pre" ? RIGHT + 1 - textWidth(t.record, Font::Tiny) : RIGHT + 1 - textWidth(t.score, numberFont());
    drawNameRun(abbrX, right - 2, y, t.abbr, t.name, nameOffset, ink, labelFont());
  } else {
    text(abbrX, y, t.abbr, ink, labelFont());
  }

  if (!running && g.sport == Sport::Football && g.state == "in" && t.hasBall) {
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

void drawGame(const Game& g, const GameHighlight& hl, int nameOffset) {
  clear();
  bool live = g.state == "in";
  bool footballDetail = live && g.sport == Sport::Football && g.downDistance.length();
  bool baseballDetail = live && g.sport == Sport::Baseball;
  bool tvDetail = g.state == "pre" && g.broadcast.length();
  // Without a bottom detail line, drop the three rows down so the screen is vertically centered.
  int dy = (footballDetail || baseballDetail || tvDetail) ? 0 : 3;

  drawTeamRow(1 + dy, g.away, g.home, g, hl.side == GameHighlight::Away ? hl.style : GameHighlight::Plain, nameOffset);
  drawTeamRow(9 + dy, g.home, g.away, g, hl.side == GameHighlight::Home ? hl.style : GameHighlight::Plain, nameOffset);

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
