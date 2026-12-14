#include "globe.h"
#include <Arduino.h>
#include <math.h>
#include <time.h>
#include "display.h"
#include "markets.h"
#include "landmask.h"

// ---------- look ----------
static const int GLOBE_COLS = 33;      // the globe is drawn in columns 0-32; the list starts at 36
static const float TILT_DEG = 28;      // looking down from 28N: all six exchanges are 22-52N
static const uint8_t OUTLINE = 60;     // the globe's edge, when "Outline" is on (land and sea colors: GlobeLook)
static const float NIGHT = 0.42f;      // the night side, as a share of the day side's brightness
static const float TWILIGHT = 0.08f;   // half-width of the soft edge between day and night
// Zoomed in (at a stop) and zoomed out (halfway through a turn): radius and centre, in pixels.
static const float NEAR_R = 22, NEAR_X = 10.5f, NEAR_Y = 15.5f;
static const float FAR_R = 15.6f, FAR_X = 15.5f, FAR_Y = 15.5f;

// ---------- timing (seconds) ----------
static const float HOLD = 5.0f;    // at each stop, fades included
static const float FADE = 0.4f;    // dots and list fading in, and out again
static const float PULSE = 2.4f;   // one slow flash of an open exchange
static float turnSeconds(float degrees) { return (1.4f + degrees / 38.0f) * 1.6f; }

// The stops, west to east. Exchange numbers are marketStatus's order (markets.h):
// 0 JPX, 1 HKEX, 2 SSE, 3 XETRA, 4 LSE, 5 NYSE.
struct Stop {
  float lon;  // the longitude the globe faces
  uint8_t count;
  uint8_t exchange[3];
};
static const Stop STOPS[3] = {
    {-74.0f, 1, {5}},
    {4.0f, 2, {4, 3}},
    {125.0f, 3, {0, 1, 2}},
};
static const float EXCHANGE_LON[MARKET_COUNT] = {139.77f, 114.16f, 121.47f, 8.68f, -0.09f, -74.01f};
static const float EXCHANGE_LAT[MARKET_COUNT] = {35.68f, 22.28f, 31.23f, 50.11f, 51.51f, 40.71f};

// The stops with at least one chosen exchange, keeping only those exchanges. No exchange
// chosen counts as all of them.
static int activeStops(uint8_t markets, Stop out[3]) {
  if (!(markets & 0x3F)) markets = 0x3F;
  int n = 0;
  for (const Stop& st : STOPS) {
    Stop a = {st.lon, 0, {0, 0, 0}};
    for (int k = 0; k < st.count; k++) {
      if (markets & (1 << st.exchange[k])) a.exchange[a.count++] = st.exchange[k];
    }
    if (a.count) out[n++] = a;
  }
  return n;
}

// Eastward, from stop `from` to the next (a full turn when there's only one stop).
static float turnDegrees(const Stop* st, int n, int from) {
  float d = st[(from + 1) % n].lon - st[from].lon;
  return d <= 0 ? d + 360 : d;
}

static float cycleSeconds(const Stop* st, int n) {
  float s = n * HOLD;
  for (int i = 0; i < n; i++) s += turnSeconds(turnDegrees(st, n, i));
  return s;
}

uint32_t globeHoldMs(uint32_t minMs, uint8_t markets) {
  // The first stretch ends after the last stop (the turn back to the first isn't needed);
  // later ones a whole cycle apart.
  Stop st[3];
  int n = activeStops(markets, st);
  float first = n * HOLD;
  for (int i = 0; i < n - 1; i++) first += turnSeconds(turnDegrees(st, n, i));
  float end = first, cycle = cycleSeconds(st, n);
  while (end * 1000 < minMs) end += cycle;
  return (uint32_t)(end * 1000);
}

static float smooth(float t) { return t * t * (3 - 2 * t); }
static float easeTurn(float t) {  // ease in and out (cubic)
  return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2;
}
// 0 = zoomed in, 1 = the whole globe, from how far the turn has got (p = share of the angle),
// so the zoom starts, peaks and lands together with the rotation.
static float zoomAmount(float p) {
  if (p < 0.45f) return smooth(p / 0.45f);
  if (p > 0.55f) return smooth((1 - p) / 0.45f);
  return 1;
}

// Where the timeline is `t` seconds in.
struct GlobeState {
  float lon = 0;     // the longitude facing us
  float zoom = 0;    // see zoomAmount
  int stop = -1;     // the stop we're at (in the active stops), -1 while turning
  float fade = 0;    // dots and list, 0-1
  float since = 0;   // seconds since arriving at the stop
};

static GlobeState globeAt(float t, const Stop* st, int n) {
  GlobeState g;
  t = fmodf(max(0.0f, t), cycleSeconds(st, n));
  for (int i = 0; i < n; i++) {
    if (t < HOLD) {
      g.lon = st[i].lon;
      g.stop = i;
      g.since = t;
      float f = min(1.0f, min(t / FADE, (HOLD - t) / FADE));
      g.fade = smooth(constrain(f, 0.0f, 1.0f));
      return g;
    }
    t -= HOLD;
    float deg = turnDegrees(st, n, i), len = turnSeconds(deg);
    if (t < len) {
      float p = easeTurn(t / len);
      g.lon = st[i].lon + deg * p;
      g.zoom = zoomAmount(p);
      return g;
    }
    t -= len;
  }
  g.lon = st[0].lon;
  return g;
}

// ---------- the sun ----------
// The point on Earth with the sun straight overhead, as a unit vector (x toward 90E at the
// equator, y toward the North Pole, z toward 0,0). Accurate to a fraction of a degree.
static void sunVector(time_t now, float v[3]) {
  double d = (now - 946728000.0) / 86400.0;  // days since 2000-01-01 12:00 UTC
  double g = fmod(357.529 + 0.98560028 * d, 360.0) * DEG_TO_RAD;
  double q = fmod(280.459 + 0.98564736 * d, 360.0);
  double L = fmod(q + 1.915 * sin(g) + 0.020 * sin(2 * g), 360.0) * DEG_TO_RAD;
  double e = (23.439 - 0.00000036 * d) * DEG_TO_RAD;
  double dec = asin(sin(e) * sin(L));
  double ra = atan2(cos(e) * sin(L), cos(L)) * RAD_TO_DEG;
  double gmst = fmod(280.46061837 + 360.98564736629 * d, 360.0);
  double lon = (ra - gmst) * DEG_TO_RAD;
  v[0] = cos(dec) * sin(lon);
  v[1] = sin(dec);
  v[2] = cos(dec) * cos(lon);
}

static bool isLand(float lonDeg, float latDeg) {
  int i = (int)floorf(lonDeg + 180.0f) % 360;
  if (i < 0) i += 360;
  int j = constrain((int)(90.0f - latDeg), 0, LANDMASK_H - 1);
  return LANDMASK[j * (LANDMASK_W / 8) + i / 8] & (0x80 >> (i % 8));
}

// Mixes two RGB565 colors: a = 0 gives `from`, 1 gives `to`.
static uint16_t mix(uint16_t from, uint16_t to, float a) {
  int r0 = (from >> 11) & 0x1F, g0 = (from >> 5) & 0x3F, b0 = from & 0x1F;
  int r1 = (to >> 11) & 0x1F, g1 = (to >> 5) & 0x3F, b1 = to & 0x1F;
  int r = lroundf(r0 + (r1 - r0) * a), g = lroundf(g0 + (g1 - g0) * a), b = lroundf(b0 + (b1 - b0) * a);
  return (r << 11) | (g << 5) | b;
}

// ---------- drawing ----------

// A color (0xRRGGBB) at a brightness (0-100%), as three channels 0-255.
static void level(uint32_t color, uint8_t pct, float out[3]) {
  out[0] = ((color >> 16) & 0xFF) * pct / 100.0f;
  out[1] = ((color >> 8) & 0xFF) * pct / 100.0f;
  out[2] = (color & 0xFF) * pct / 100.0f;
}

static void drawGlobeBody(float lonDeg, float zoom, const float* sun, const GlobeLook& look) {
  float land[3], sea[3];
  level(look.land, look.landLevel, land);
  level(look.sea, look.seaLevel, sea);
  float R = NEAR_R + (FAR_R - NEAR_R) * zoom;
  float cx = NEAR_X + (FAR_X - NEAR_X) * zoom, cy = NEAR_Y + (FAR_Y - NEAR_Y) * zoom;
  float cT = cosf(TILT_DEG * DEG_TO_RAD), sT = sinf(TILT_DEG * DEG_TO_RAD);
  float cL = cosf(lonDeg * DEG_TO_RAD), sL = sinf(lonDeg * DEG_TO_RAD);
  static const float OFF[2] = {0.25f, 0.75f};  // 2 x 2 samples per pixel: smooth coastlines and edge

  for (int py = 0; py < PANEL_H; py++) {
    for (int px = 0; px < GLOBE_COLS; px++) {
      // Skip pixels entirely outside the disc.
      float dx = fabsf(px + 0.5f - cx) - 0.71f, dy = fabsf(py + 0.5f - cy) - 0.71f;
      if (dx > 0 && dy > 0 && dx * dx + dy * dy > R * R) continue;
      float sum[3] = {0, 0, 0};
      for (float oy : OFF) {
        for (float ox : OFF) {
          float nx = (px + ox - cx) / R, ny = (cy - (py + oy)) / R;
          float r2 = nx * nx + ny * ny;
          if (r2 > 1) continue;
          float z = sqrtf(1 - r2);
          // From the viewer's frame to the Earth's: undo the tilt, then the turn.
          float Y = ny * cT + z * sT;
          float Z = -ny * sT + z * cT;
          float Xw = nx * cL + Z * sL, Zw = Z * cL - nx * sL;
          float lat = asinf(constrain(Y, -1.0f, 1.0f)) * RAD_TO_DEG;
          float lon = atan2f(Xw, Zw) * RAD_TO_DEG;
          const float* c = isLand(lon, lat) ? land : sea;
          float shade = 1;
          if (sun) {
            float s = Xw * sun[0] + Y * sun[1] + Zw * sun[2];
            float day = constrain((s + TWILIGHT) / (2 * TWILIGHT), 0.0f, 1.0f);
            shade = NIGHT + (1 - NIGHT) * day;
          }
          for (int k = 0; k < 3; k++) sum[k] += c[k] * shade;
        }
      }
      float v[3] = {sum[0] / 4, sum[1] / 4, sum[2] / 4};
      if (look.outline) {  // a 1-pixel ring just inside the edge, softened over neighbouring pixels
        float d = hypotf(px + 0.5f - cx, py + 0.5f - cy);
        float o = OUTLINE * constrain(1 - fabsf(d - (R - 0.6f)), 0.0f, 1.0f);
        for (float& ch : v) ch = max(ch, o);
      }
      int r = constrain((int)lroundf(v[0]), 0, 255), gg = constrain((int)lroundf(v[1]), 0, 255),
          b = constrain((int)lroundf(v[2]), 0, 255);
      if (r || gg || b) pixel(px, py, rgb(r, gg, b));
    }
  }
}

// Brightness of an open exchange's dot while it pulses: full, down to 10%, and back.
static float pulse(float t) { return 0.10f + 0.90f * (0.5f + 0.5f * cosf(TWO_PI * t / PULSE)); }

// Open exchanges are green; closed ones blue or red (gray before the clock is set).
static uint16_t statusColor(bool known, bool open, bool closedRed) {
  return !known ? Colors::DimGray : open ? Colors::Green : closedRed ? Colors::Red : Colors::Blue;
}

// The stop's exchanges as dots on the globe, each a single pixel with a dark ring so it
// shows on land and sea alike. Only drawn at a stop, so the globe is zoomed in.
static void drawPins(const GlobeState& g, const Stop& s, const Market* m, bool known, bool closedRed) {
  float cT = cosf(TILT_DEG * DEG_TO_RAD), sT = sinf(TILT_DEG * DEG_TO_RAD);
  int xs[3], ys[3];
  uint16_t cs[3];
  int n = 0;
  for (int k = 0; k < s.count; k++) {
    int i = s.exchange[k];
    float la = EXCHANGE_LAT[i] * DEG_TO_RAD, d = (EXCHANGE_LON[i] - g.lon) * DEG_TO_RAD;
    float X = cosf(la) * sinf(d), Y = sinf(la), Z = cosf(la) * cosf(d);
    float ny = Y * cT - Z * sT, z = Y * sT + Z * cT;
    int x = (int)floorf(NEAR_X + X * NEAR_R), y = (int)floorf(NEAR_Y - ny * NEAR_R);
    if (z <= 0.05f || x < 0 || x >= GLOBE_COLS || y < 0 || y >= PANEL_H) continue;
    uint16_t c = statusColor(known, m[i].open, closedRed);
    if (known && m[i].open) c = scaleColor(c, pulse(g.since));
    xs[n] = x; ys[n] = y; cs[n] = c; n++;
  }
  static const int RING[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (int k = 0; k < n; k++) {
    for (auto& r : RING) {
      int x = xs[k] + r[0], y = ys[k] + r[1];
      if (x >= 0 && x < GLOBE_COLS && y >= 0 && y < PANEL_H) pixel(x, y, mix(getPixel(x, y), 0, 0.85f * g.fade));
    }
  }
  for (int k = 0; k < n; k++) pixel(xs[k], ys[k], mix(getPixel(xs[k], ys[k]), cs[k], g.fade));
}

// A small round dot, 3 x 3 with its corners at a third of the brightness.
static void smallDot(int x, int y, uint16_t c) {
  uint16_t corner = scaleColor(c, 1.0f / 3);
  for (int dy = 0; dy < 3; dy++)
    for (int dx = 0; dx < 3; dx++) pixel(x + dx, y + dy, (dx != 1 && dy != 1) ? corner : c);
}

// The right half: the stop's exchanges, one per line (dot + name), centred vertically.
static void drawList(const GlobeState& g, const Stop& s, const Market* m, bool known, bool closedRed) {
  const int pitch = 7;
  int top = (PANEL_H - (s.count * pitch - 2)) / 2;
  for (int k = 0; k < s.count; k++) {
    int i = s.exchange[k], y = top + k * pitch;
    uint16_t c = statusColor(known, m[i].open, closedRed);
    smallDot(36, y + 1, scaleColor(c, g.fade));
    text(41, y, m[i].name, scaleColor(Colors::White, g.fade), Font::Tiny);
  }
}

void drawMarketsGlobe(float t, const GlobeLook& look) {
  clear();
  time_t now = time(nullptr);
  bool known = now >= 1700000000;  // before the clock is set: no night side, gray dots
  Stop st[3];
  int n = activeStops(look.markets, st);
  GlobeState g = globeAt(t, st, n);
  float sun[3];
  if (known) sunVector(now, sun);
  drawGlobeBody(g.lon, g.zoom, known ? sun : nullptr, look);
  if (g.stop >= 0 && g.fade > 0) {
    Market m[MARKET_COUNT];
    marketStatus(now, m);
    drawPins(g, st[g.stop], m, known, look.closedRed);
    drawList(g, st[g.stop], m, known, look.closedRed);
  }
}
