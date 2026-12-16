#include "globe.h"
#include <Arduino.h>
#include <math.h>
#include <time.h>
#include "display.h"
#include "markets.h"
#include "landmask.h"
#include "flight.h"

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

// The stops, west to east. For the markets, `exchange` holds exchange numbers in
// marketStatus's order (markets.h): 0 JPX, 1 HKEX, 2 SSE, 3 XETRA, 4 LSE, 5 NYSE. For world
// time, places in GlobeLook::zones order.
static const int MAX_STOPS = WORLD_TIME_MAX;
struct Stop {
  float lon;   // the longitude the globe faces
  float tilt;  // and the latitude it looks down from
  uint8_t count;
  uint8_t exchange[3];
};
static const Stop STOPS[3] = {
    {-74.0f, TILT_DEG, 1, {5}},
    {4.0f, TILT_DEG, 2, {4, 3}},
    {125.0f, TILT_DEG, 3, {0, 1, 2}},
};
static const float EXCHANGE_LON[MARKET_COUNT] = {139.77f, 114.16f, 121.47f, 8.68f, -0.09f, -74.01f};
static const float EXCHANGE_LAT[MARKET_COUNT] = {35.68f, 22.28f, 31.23f, 50.11f, 51.51f, 40.71f};

// World time: the places west to east (by where their dots go: the zone's city, or one of the
// owner's), grouped into stops of up to two within ZONE_SPAN
// degrees of each other. A stop faces the middle of its places and looks down from their
// average latitude (kept to TILT_MIN-TILT_MAX, so the globe still shows the land around).
static const float ZONE_SPAN = 45, TILT_MIN = -38, TILT_MAX = 48;
static int zoneStops(const GlobeLook& look, Stop out[MAX_STOPS]) {
  int order[WORLD_TIME_MAX], n = 0;
  for (int k = 0; k < look.zoneCount && k < WORLD_TIME_MAX; k++) {
    if (look.zones[k] < 0 || look.zones[k] >= WORLD_ZONE_COUNT) continue;
    int at = n++;
    while (at > 0 && look.lons[order[at - 1]] > look.lons[k]) {
      order[at] = order[at - 1];
      at--;
    }
    order[at] = k;
  }
  int stops = 0;
  for (int i = 0; i < n; i++) {
    float lon = look.lons[order[i]];
    Stop* last = stops ? &out[stops - 1] : nullptr;
    if (!last || last->count >= 2 || lon - look.lons[last->exchange[0]] > ZONE_SPAN) {
      out[stops++] = {0, 0, 0, {0, 0, 0}};
      last = &out[stops - 1];
    }
    last->exchange[last->count++] = order[i];
  }
  for (int i = 0; i < stops; i++) {
    Stop& st = out[i];
    int a = st.exchange[0], b = st.exchange[st.count - 1];
    st.lon = (look.lons[a] + look.lons[b]) / 2;
    st.tilt = constrain((look.lats[a] + look.lats[b]) / 2, TILT_MIN, TILT_MAX);
  }
  if (!stops) out[stops++] = {-74.0f, TILT_DEG, 0, {0, 0, 0}};  // (nothing chosen: just the globe)
  return stops;
}

// The stops with at least one chosen exchange, keeping only those exchanges. No exchange
// chosen counts as all of them. (World time: zoneStops.)
static int activeStops(const GlobeLook& look, Stop out[MAX_STOPS]) {
  if (look.worldTime) return zoneStops(look, out);
  uint8_t markets = look.markets;
  if (!(markets & 0x3F)) markets = 0x3F;
  int n = 0;
  for (const Stop& st : STOPS) {
    Stop a = {st.lon, st.tilt, 0, {0, 0, 0}};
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

static float smooth(float t) { return t * t * (3 - 2 * t); }

// ---------- motion ----------
// The globe never stops. At a stop it drifts east at DRIFT, passing the stop's longitude
// halfway through. Between stops it speeds up and slows down again, zooming out on the way.
//
// While it zooms out, its centre also slides right (NEAR_X to FAR_X), which carries the land
// right while the spin carries it left; zooming back in, both carry it left. Timing the spin
// alone would make the land crawl while zooming out and then lurch at the top. So the turn
// is planned from how fast the land at the centre of the globe moves across the panel: a
// smooth rise and fall (sin²), from the drift speed to a peak and back. The spin is whatever
// gives that speed after the slide.
static const float DRIFT = 2.0f;          // degrees per second at a stop
static const float ZOOM_LAG = 0.08f;      // the zoom starts this share of the turn after the spin,
                                          // and ends as far before it, so the spin always leads
static const float FULL_ZOOM_DEG = 100;   // a shorter turn zooms out only part of the way
static const float LAND_K = 0.8829f * DEG_TO_RAD;  // cos(TILT_DEG): degrees of spin to radians
                                                   // of travel at the centre of the globe

struct Turn {
  float seconds;  // how long it lasts
  float degrees;  // how far it turns (the drift at the stops either side is not included)
  float depth;    // how far it zooms out, 0-1
  float peak;     // added to the land's speed at the top of the sin² curve, px/s
};

static float turnZoom(const Turn& tr, float u) {  // u = share of the turn, 0-1
  float s = constrain((min(u, 1 - u) - ZOOM_LAG) / (0.5f - ZOOM_LAG), 0.0f, 1.0f);
  return tr.depth * s * s * s * (s * (6 * s - 15) + 10);  // smootherstep
}
static float turnZoomRate(const Turn& tr, float u) {  // d(zoom)/du
  float s = (min(u, 1 - u) - ZOOM_LAG) / (0.5f - ZOOM_LAG);
  if (s <= 0 || s >= 1) return 0;
  float d = tr.depth * 30 * s * s * (s - 1) * (s - 1) / (0.5f - ZOOM_LAG);
  return u < 0.5f ? d : -d;
}
// Degrees per second at u, for a given peak.
static float turnSpin(const Turn& tr, float u, float peak) {
  float R = NEAR_R + (FAR_R - NEAR_R) * turnZoom(tr, u);
  float slide = (FAR_X - NEAR_X) * turnZoomRate(tr, u) / tr.seconds;  // px/s, + = right
  float b = sinf(3.1415927f * u);
  float land = NEAR_R * DRIFT * LAND_K + peak * b * b;              // px/s, leftward
  return (land + slide) / (R * LAND_K);
}
// The integral of the spin over [0, u], in degrees (Simpson's rule).
static float turnTurned(const Turn& tr, float u, float peak) {
  const int N = 32;
  float h = u / N, sum = turnSpin(tr, 0, peak) + turnSpin(tr, u, peak);
  for (int i = 1; i < N; i++) sum += (i & 1 ? 4 : 2) * turnSpin(tr, i * h, peak);
  return sum * h / 3 * tr.seconds;
}
static Turn planTurn(float fullDegrees) {
  Turn tr;
  tr.seconds = turnSeconds(fullDegrees);
  tr.degrees = fullDegrees - DRIFT * HOLD;
  tr.depth = min(1.0f, tr.degrees / FULL_ZOOM_DEG);
  // The spin is linear in the peak: solve for the one that covers the angle.
  float base = turnTurned(tr, 1, 0), per = turnTurned(tr, 1, 1) - base;
  tr.peak = (tr.degrees - base) / per;
  return tr;
}

// Where the timeline is `t` seconds in.
struct GlobeState {
  float lon = 0;     // the longitude facing us
  float tilt = TILT_DEG;  // the latitude we look down from
  float zoom = 0;    // 0 = zoomed in, 1 = the whole globe
  int stop = -1;     // the stop we're at (in the active stops), -1 while turning
  float fade = 0;    // dots and list, 0-1
  float since = 0;   // seconds since arriving at the stop
};

static GlobeState globeAt(float t, const Stop* st, int n) {
  GlobeState g;
  float cycle = cycleSeconds(st, n);
  t = fmodf(t, cycle);
  if (t < 0) t += cycle;  // before 0: the turn back to the first stop (sliding in)
  for (int i = 0; i < n; i++) {
    float from = st[i].lon - DRIFT * HOLD / 2;  // where this stop's drift starts
    if (t < HOLD) {
      g.lon = from + DRIFT * t;
      g.tilt = st[i].tilt;
      g.stop = i;
      g.since = t;
      float f = min(1.0f, min(t / FADE, (HOLD - t) / FADE));
      g.fade = smooth(constrain(f, 0.0f, 1.0f));
      return g;
    }
    t -= HOLD;
    float deg = turnDegrees(st, n, i);
    Turn tr = planTurn(deg);
    if (t < tr.seconds) {
      float u = t / tr.seconds;
      // Scaled by the whole turn's own sum, so it lands exactly on the next drift.
      float done = turnTurned(tr, u, tr.peak) / turnTurned(tr, 1, tr.peak);
      g.lon = from + DRIFT * HOLD + tr.degrees * done;
      g.tilt = st[i].tilt + (st[(i + 1) % n].tilt - st[i].tilt) * smooth(constrain(done, 0.0f, 1.0f));
      g.zoom = turnZoom(tr, u);
      return g;
    }
    t -= tr.seconds;
  }
  g.lon = st[0].lon - DRIFT * HOLD / 2;
  g.tilt = st[0].tilt;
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

// Fast arcsine and arctangent for the per-pixel maths, in degrees. The land map is 1° per
// cell, so these only need to be good to a small fraction of a degree (both are within
// about 0.01°); the library versions made a frame take about 27 ms.
// (In float: Arduino's PI, HALF_PI and RAD_TO_DEG are doubles, which the ESP32-S3 can only do
// in software, so a stray one in here would cost far more than the trig itself.)
static const float R2D = 57.2957795f, HALF_PI_F = 1.5707963f, PI_F = 3.1415927f;
static float fastAsinDeg(float x) {  // Abramowitz & Stegun 4.4.45
  float a = fabsf(x);
  float r = 90.0f - sqrtf(1 - a) * (1.5707288f + a * (-0.2121144f + a * (0.0742610f - 0.0187293f * a))) * R2D;
  return x < 0 ? -r : r;
}
static float fastAtan2Deg(float y, float x) {
  float ax = fabsf(x), ay = fabsf(y);
  float mx = max(ax, ay), mn = min(ax, ay);
  if (mx == 0) return 0;
  float a = mn / mx, s = a * a;
  // atan on [0, 1], max error about 1e-5 rad
  float r = ((((-0.0117212f * s + 0.05265332f) * s - 0.11643287f) * s + 0.19354346f) * s - 0.33262347f) * s * a + 0.99997726f * a;
  if (ay > ax) r = HALF_PI_F - r;
  if (x < 0) r = PI_F - r;
  if (y < 0) r = -r;
  return r * R2D;
}

// Only these columns of the globe are drawn (see globeColumns).
static int colFrom = 0, colTo = GLOBE_COLS, colShift = 0;
void globeColumns(int from, int to, int shift) {
  colFrom = max(-GLOBE_LEAD, from);
  colTo = min(GLOBE_COLS, to);
  colShift = shift;
}

// The globe at radius R (pixels) with its centre at (cx, cy), facing lonDeg, tilted to tiltDeg.
static void drawGlobeDisc(float lonDeg, float tiltDeg, float R, float cx, float cy, const float* sun, const GlobeLook& look) {
  float land[3], sea[3];
  level(look.land, look.landLevel, land);
  level(look.sea, look.seaLevel, sea);
  float cT = cosf(tiltDeg * DEG_TO_RAD), sT = sinf(tiltDeg * DEG_TO_RAD);
  float cL = cosf(lonDeg * DEG_TO_RAD), sL = sinf(lonDeg * DEG_TO_RAD);
  float invR = 1 / R;
  static const float OFF[2] = {0.25f, 0.75f};  // 2 x 2 samples per pixel: smooth coastlines and edge

  for (int py = 0; py < PANEL_H; py++) {
    for (int px = colFrom; px < colTo; px++) {
      // Skip pixels entirely outside the disc.
      float dx = fabsf(px + 0.5f - cx) - 0.71f, dy = fabsf(py + 0.5f - cy) - 0.71f;
      if (dx > 0 && dy > 0 && dx * dx + dy * dy > R * R) continue;
      float sum[3] = {0, 0, 0};
      for (float oy : OFF) {
        for (float ox : OFF) {
          float nx = (px + ox - cx) * invR, ny = (cy - (py + oy)) * invR;
          float r2 = nx * nx + ny * ny;
          if (r2 > 1) continue;
          float z = sqrtf(1 - r2);
          // From the viewer's frame to the Earth's: undo the tilt, then the turn.
          float Y = ny * cT + z * sT;
          float Z = -ny * sT + z * cT;
          float Xw = nx * cL + Z * sL, Zw = Z * cL - nx * sL;
          float lat = fastAsinDeg(constrain(Y, -1.0f, 1.0f));
          float lon = fastAtan2Deg(Xw, Zw);
          const float* c = isLand(lon, lat) ? land : sea;
          float shade = 1;
          if (sun) {
            float s = Xw * sun[0] + Y * sun[1] + Zw * sun[2];
            float day = constrain((s + TWILIGHT) * (0.5f / TWILIGHT), 0.0f, 1.0f);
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
      if (r || gg || b) pixel(px + colShift, py, rgb(r, gg, b));
    }
  }
}

// centreZoom: where the centre sits, as for that zoom (normally the same as `zoom`).
static void drawGlobeBody(float lonDeg, float tiltDeg, float zoom, float centreZoom, const float* sun, const GlobeLook& look) {
  float R = NEAR_R + (FAR_R - NEAR_R) * zoom;
  float cx = NEAR_X + (FAR_X - NEAR_X) * centreZoom, cy = NEAR_Y + (FAR_Y - NEAR_Y) * centreZoom;
  drawGlobeDisc(lonDeg, tiltDeg, R, cx, cy, sun, look);
}

// Brightness of an open exchange's dot while it pulses: full, down to 10%, and back.
static float pulse(float t) { return 0.10f + 0.90f * (0.5f + 0.5f * cosf(TWO_PI * t / PULSE)); }

// Open exchanges are green; closed ones blue or red (gray before the clock is set).
static uint16_t statusColor(bool known, bool open, bool closedRed) {
  return !known ? Colors::DimGray : open ? Colors::Green : closedRed ? Colors::Red : Colors::Blue;
}

// The stop's places as dots on the globe, each a single pixel with a dark ring so it shows on
// land and sea alike. Only drawn at a stop, so the globe is zoomed in.
struct Pin { float lat, lon; uint16_t color; };
static void drawPins(const GlobeState& g, const Pin* pins, int count) {
  float cT = cosf(g.tilt * DEG_TO_RAD), sT = sinf(g.tilt * DEG_TO_RAD);
  int xs[3], ys[3];
  uint16_t cs[3];
  int n = 0;
  for (int k = 0; k < count && k < 3; k++) {
    float la = pins[k].lat * DEG_TO_RAD, d = (pins[k].lon - g.lon) * DEG_TO_RAD;
    float X = cosf(la) * sinf(d), Y = sinf(la), Z = cosf(la) * cosf(d);
    float ny = Y * cT - Z * sT, z = Y * sT + Z * cT;
    int x = (int)floorf(NEAR_X + X * NEAR_R), y = (int)floorf(NEAR_Y - ny * NEAR_R);
    if (z <= 0.05f || x < 0 || x >= GLOBE_COLS || y < 0 || y >= PANEL_H) continue;
    xs[n] = x; ys[n] = y; cs[n] = pins[k].color; n++;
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

// World time's right half: each place on two lines, centred vertically: a dot (amber by day,
// blue by night) and the label, then the time with A or P after it ("12:09 PM" is too wide for
// the space beside the globe), both in the 4x6 font (where M and N differ, unlike the tiny
// one). A label too wide for it there (four letters fit) puts every label shown in the tiny
// font, so they match.
static void drawZoneList(const GlobeState& g, const Stop& s, const GlobeLook& look, time_t now, bool known) {
  const int pitch = 16;
  uint16_t ink = scaleColor(Colors::White, g.fade);
  Font labelF = Font::Mid;
  for (int k = 0; k < s.count; k++) {
    String l = look.labels[s.exchange[k]];
    l.toUpperCase();
    if (41 + textWidth(l, Font::Mid) > PANEL_W) labelF = Font::Tiny;
  }
  int top = (PANEL_H - (s.count * pitch - 2)) / 2;  // (each place 14 rows tall)
  for (int k = 0; k < s.count; k++) {
    int i = s.exchange[k], y = top + k * pitch;
    ZoneTime zt = zoneLocal(look.zones[i], now);
    uint16_t c = !known ? Colors::DimGray : zt.day ? Colors::Amber : Colors::Blue;
    smallDot(36, y + 1, scaleColor(c, g.fade));
    String label = look.labels[i];
    if (labelF == Font::Mid) label.toUpperCase();
    text(41, labelF == Font::Mid ? y : y + 1, label, ink, labelF);
    if (!known) continue;
    String clock = zoneClock(zt);
    text(36, y + 8, clock, ink, Font::Mid);
    text(36 + textWidth(clock, Font::Mid) + 2, y + 8, zt.hour < 12 ? "A" : "P", ink, Font::Mid);
  }
}

// The last turn, from the last stop back to the first.
static float lastTurnSeconds(const Stop* st, int n) { return turnSeconds(turnDegrees(st, n, n - 1)); }

float globeEntrySeconds(const GlobeLook& look) {
  Stop st[MAX_STOPS];
  int n = activeStops(look, st);
  return lastTurnSeconds(st, n) / 2;
}

float globeLeaveSeconds(float minSeconds, const GlobeLook& look) {
  // The first time to leave is right as the last stop ends (the turn back to the first stop
  // starts as the screen slides out); later ones are a whole cycle apart.
  Stop st[MAX_STOPS];
  int n = activeStops(look, st);
  float end = n * HOLD;
  for (int i = 0; i < n - 1; i++) end += turnSeconds(turnDegrees(st, n, i));
  float cycle = cycleSeconds(st, n);
  while (end < minSeconds) end += cycle;
  return end;
}

volatile float globeDrawMs = 0;

static void drawState(const GlobeState& g, float centreZoom, const Stop* st, const GlobeLook& look) {
  uint32_t t0 = micros();
  clear();
  time_t now = time(nullptr);
  bool known = now >= 1700000000;  // before the clock is set: no night side, gray dots
  float sun[3];
  if (known) sunVector(now, sun);
  drawGlobeBody(g.lon, g.tilt, g.zoom, centreZoom, known ? sun : nullptr, look);
  if (g.stop >= 0 && g.fade > 0 && colShift == 0) {  // (not in the slide-in's lead layer)
    const Stop& s = st[g.stop];
    Pin pins[3];
    if (look.worldTime) {
      for (int k = 0; k < s.count; k++) {
        int p = s.exchange[k];
        bool day = zoneLocal(look.zones[p], now).day;
        pins[k] = {look.lats[p], look.lons[p], !known ? Colors::DimGray : day ? Colors::Amber : Colors::Blue};
      }
      drawPins(g, pins, s.count);
      drawZoneList(g, s, look, now, known);
    } else {
      Market m[MARKET_COUNT];
      marketStatus(now, m);
      for (int k = 0; k < s.count; k++) {
        int i = s.exchange[k];
        uint16_t c = statusColor(known, m[i].open, look.closedRed);
        if (known && m[i].open) c = scaleColor(c, pulse(g.since));
        pins[k] = {EXCHANGE_LAT[i], EXCHANGE_LON[i], c};
      }
      drawPins(g, pins, s.count);
      drawList(g, s, m, known, look.closedRed);
    }
  }
  globeDrawMs = (micros() - t0) / 1000.0f;
}

void drawGlobe(float t, const GlobeLook& look) {
  Stop st[MAX_STOPS];
  int n = activeStops(look, st);
  GlobeState g = globeAt(t, st, n);
  drawState(g, g.zoom, st, look);
}

void drawGlobeLeaving(float t, float s, const GlobeLook& look) {
  // The turn carries on (spinning, zooming out), but the centre stays where it was when the
  // slide began: zooming out also moves it right, which would run against the scroll.
  Stop st[MAX_STOPS];
  int n = activeStops(look, st);
  GlobeState g = globeAt(t + s, st, n);
  float centreZoom = globeAt(t, st, n).zoom;
  g.stop = -1;
  drawState(g, centreZoom, st, look);
}

// ---------- the flight tracker (see globe.h) ----------

// The charts' ease, cubic-bezier(0.25, 0.1, 0.25, 1), and its inverse (when it reaches y).
static float bz(float s, float p1, float p2) { float r = 1 - s; return 3 * r * r * s * p1 + 3 * r * s * s * p2 + s * s * s; }
static float chartEase(float t) {
  if (t <= 0) return 0;
  if (t >= 1) return 1;
  float lo = 0, hi = 1;
  for (int i = 0; i < 18; i++) { float m = (lo + hi) / 2; if (bz(m, .25f, .25f) < t) lo = m; else hi = m; }
  return bz(lo, .1f, 1);
}
static float chartWhen(float y) {
  if (y <= 0) return 0;
  if (y >= 1) return 1;
  float lo = 0, hi = 1;
  for (int i = 0; i < 18; i++) { float m = (lo + hi) / 2; if (bz(m, .1f, 1) < y) lo = m; else hi = m; }
  return bz(lo, .25f, .25f);
}
static const float D2R_F = 0.017453293f;
static float smoother(float x) { x = constrain(x, 0.0f, 1.0f); return x * x * x * (x * (x * 6 - 15) + 10); }

static const float F_DRAW_AT = 0.375f, F_DRAW_S = 1.75f;  // the route draws itself in, like the charts
static const float F_BAR_S = F_DRAW_S * 1.5f;  // the progress bar fills more slowly
static const float F_LAND_DIM = 0.55f;  // the land at this share of its usual brightness
static const float F_TRAIL = 0.8f, F_EVERY = 3.5f, F_FIRST_GAP = 1.2f;  // the shimmer on the flown part
static const float F_BOW = 0.108f;     // every route bows at least this share of its length, northward
static const float F_MID_X = 16, F_MID_Y = 15.5f;  // the route is centred here, in the globe's columns
static const float F_SPIN_PX = 0.68f;  // the land drifts left this fast (World time's speed at a stop)
static const float F_SPIN_MID = 4.0f;  // seconds in, the globe faces the route's middle
static const int F_X = 35;             // the text column
static const float F_SWAP_AT = 3.2f, F_SWAP_BACK = 6.0f, F_SWAP_S = 0.6f, F_SWAP_EVERY = 7.0f;

static void unitVec(float lat, float lon, float v[3]) {
  float la = lat * D2R_F, lo = lon * D2R_F;
  v[0] = cosf(la) * sinf(lo); v[1] = sinf(la); v[2] = cosf(la) * cosf(lo);
}
static void slerpVec(const float a[3], const float b[3], float d, float t, float out[3]) {
  if (d < 1e-5f) { for (int k = 0; k < 3; k++) out[k] = a[k]; return; }
  float s1 = sinf((1 - t) * d) / sinf(d), s2 = sinf(t * d) / sinf(d);
  for (int k = 0; k < 3; k++) out[k] = s1 * a[k] + s2 * b[k];
}

// How the route sits on the screen, worked out once per flight.
struct Route {
  float fromLat = NAN, fromLon = NAN, toLat = NAN, toLon = NAN;  // (what it was worked out for)
  float a[3], b[3], d;     // the two airports as unit vectors, and the angle between them
  float lon, tilt;         // what the globe faces: the route's middle
  float R, cx, cy;         // its radius and centre (pixels)
  float nx, ny, extra;     // the added bow: its direction and its size at the middle (pixels)
  float rate;              // the spin, degrees per second
};

// A point `f` of the way along (0 = origin, 1 = destination), with the globe turned `spin`
// degrees: where it is on the panel, and whether it's on the side facing us.
static bool routePoint(const Route& r, float f, float spin, float& x, float& y) {
  float v[3];
  slerpVec(r.a, r.b, r.d, f, v);
  float L = (r.lon + spin) * D2R_F, cL = cosf(L), sL = sinf(L);
  float cT = cosf(r.tilt * D2R_F), sT = sinf(r.tilt * D2R_F);
  float X = v[0] * cL - v[2] * sL, Z = v[2] * cL + v[0] * sL;
  float ny = v[1] * cT - Z * sT, z = v[1] * sT + Z * cT;
  float k = r.extra * 4 * f * (1 - f);
  x = r.cx + X * r.R + r.nx * k;
  y = r.cy - ny * r.R + r.ny * k;
  return z > 0.02f;
}

static void planRoute(Route& r, const FlightInfo& f) {
  r.fromLat = f.fromLat; r.fromLon = f.fromLon; r.toLat = f.toLat; r.toLon = f.toLon;
  unitVec(f.fromLat, f.fromLon, r.a);
  unitVec(f.toLat, f.toLon, r.b);
  r.d = acosf(constrain(r.a[0] * r.b[0] + r.a[1] * r.b[1] + r.a[2] * r.b[2], -1.0f, 1.0f));
  float m[3];
  slerpVec(r.a, r.b, r.d, 0.5f, m);
  r.lon = atan2f(m[0], m[2]) * R2D;
  r.tilt = constrain(asinf(constrain(m[1], -1.0f, 1.0f)) * R2D, TILT_MIN, TILT_MAX);
  // Zoomed so the route's chord is about 24 pixels, whatever its length.
  r.R = constrain(12 / max(0.01f, sinf(r.d / 2)), 13.0f, 160.0f);
  r.cx = F_MID_X; r.cy = F_MID_Y;
  r.nx = 0; r.ny = -1; r.extra = 0;
  float x0, y0, x1, y1, xm, ym;
  routePoint(r, 0, 0, x0, y0);
  routePoint(r, 1, 0, x1, y1);
  routePoint(r, 0.5f, 0, xm, ym);
  float ch = max(0.01f, hypotf(x1 - x0, y1 - y0));
  float nx = -(y1 - y0) / ch, ny = (x1 - x0) / ch;  // the chord's normal...
  if (ny > 0) { nx = -nx; ny = -ny; }                // ...pointing up (north, roughly)
  float natural = (xm - (x0 + x1) / 2) * nx + (ym - (y0 + y1) / 2) * ny;
  r.nx = nx; r.ny = ny; r.extra = max(0.0f, F_BOW * ch - natural);
  // Centre what's drawn in the globe's columns.
  float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
  for (int i = 0; i <= 40; i++) {
    float x, y;
    routePoint(r, i / 40.0f, 0, x, y);
    minX = min(minX, x); maxX = max(maxX, x); minY = min(minY, y); maxY = max(maxY, y);
  }
  r.cx += F_MID_X - (minX + maxX) / 2;
  r.cy += F_MID_Y - (minY + maxY) / 2;
  r.rate = F_SPIN_PX / (r.R * cosf(r.tilt * D2R_F)) * R2D;
}

// How bright the shimmer is at `f` along the flown part (0 = plain amber, 1 = the hot color):
// a band that runs with the draw-in, then sweeps from the origin to the plane every F_EVERY
// seconds on the same ease, each pixel fading back over F_TRAIL.
static float heatAt(float f, float prog, float t) {
  float h = 0;
  float tf = F_DRAW_AT + chartWhen(f) * F_DRAW_S;
  if (t >= tf) h = max(h, 1 - smoother((t - tf) / F_TRAIL));
  float start = F_DRAW_AT + F_DRAW_S + F_FIRST_GAP;
  if (t >= start && prog > 0) {
    int k = (int)floorf((t - start) / F_EVERY);
    for (int c = k; c >= k - 1 && c >= 0; c--) {
      tf = start + c * F_EVERY + chartWhen(min(1.0f, f / prog)) * F_DRAW_S;
      if (t >= tf) h = max(h, 1 - smoother((t - tf) / F_TRAIL));
    }
  }
  return h;
}

// The plane's color (and the progress bar's tip): deep orange (k = 0) to white-hot (k = 1).
static uint16_t hotPulse(float k) { return rgb(255, 80 + 150 * k, 200 * k); }
// Its pulse, `since` seconds after it starts: white-hot, then every 2 seconds down to orange and back.
static float hotPulseK(float since) { return since < 0 ? 1 : 0.5f + 0.5f * cosf(TWO_PI * since / 2.0f); }

static void darkRing(int x, int y) {
  static const int RING[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (auto& o : RING) {
    int px = x + o[0], py = y + o[1];
    if (px >= 0 && px < GLOBE_COLS && py >= 0 && py < PANEL_H) pixel(px, py, mix(getPixel(px, py), 0, 0.85f));
  }
}

static String clockText(time_t t) {  // "4:52 PM", in the ticker's time zone
  struct tm tm;
  localtime_r(&t, &tm);
  int h = tm.tm_hour % 12;
  char buf[12];
  snprintf(buf, sizeof(buf), "%d:%02d %s", h ? h : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
  return buf;
}
static String leftText(long s) {  // "1H 48M", "48M"
  long m = max(0L, (s + 59) / 60);
  char buf[12];
  if (m >= 60) snprintf(buf, sizeof(buf), "%ldH %02ldM", m / 60, m % 60);
  else snprintf(buf, sizeof(buf), "%ldM", m);
  return buf;
}

void drawFlight(float t, const FlightInfo& f, const GlobeLook& look) {
  uint32_t t0 = micros();
  clear();
  time_t now = time(nullptr);
  bool known = now >= 1700000000;
  static Route r;
  if (r.fromLat != f.fromLat || r.fromLon != f.fromLon || r.toLat != f.toLat || r.toLon != f.toLon) planRoute(r, f);

  float spin = (t - F_SPIN_MID) * r.rate;
  float sun[3];
  if (known) sunVector(now, sun);
  // The land a little dimmer than on the other globes (F_LAND_DIM), so the route and the plane
  // stand out against it.
  GlobeLook dim = look;
  dim.landLevel = (uint8_t)lroundf(look.landLevel * F_LAND_DIM);
  drawGlobeDisc(r.lon + spin, r.tilt, r.R, r.cx, r.cy, known ? sun : nullptr, dim);

  bool landed = f.phase == FlightPhase::Landed, cancelled = f.phase == FlightPhase::Cancelled;
  float prog = flightProgress(f, now);
  float drawn = chartEase((t - F_DRAW_AT) / F_DRAW_S);

  // The route: the flown part amber (with its shimmer), the rest a dim amber, hidden behind
  // the globe. Each pixel takes the brightest point that falls in it.
  if (colShift == 0) {
    static const int N = 200;
    static uint8_t heat[GLOBE_COLS * PANEL_H];  // 0 none, 1 dim, 2+ flown (2 + shimmer * 100)
    memset(heat, 0, sizeof(heat));
    for (int i = 0; i <= N; i++) {
      float fr = i / (float)N;
      if (drawn <= 0 || fr > drawn) break;
      float x, y;
      if (!routePoint(r, fr, spin, x, y)) continue;
      int px = (int)floorf(x), py = (int)floorf(y);
      if (px < 0 || px >= GLOBE_COLS || py < 0 || py >= PANEL_H) continue;
      uint8_t v = fr <= prog && !cancelled ? 2 + (uint8_t)lroundf(heatAt(fr, prog, t) * 100) : 1;
      uint8_t& cell = heat[py * GLOBE_COLS + px];
      if (v > cell) cell = v;
    }
    for (int py = 0; py < PANEL_H; py++)
      for (int px = 0; px < GLOBE_COLS; px++) {
        uint8_t v = heat[py * GLOBE_COLS + px];
        if (!v) continue;
        if (v == 1) { pixel(px, py, rgb(110, 62, 0)); continue; }
        float h = (v - 2) / 100.0f;
        pixel(px, py, rgb(255, 170 + (int)(45 * h), (int)(130 * h)));
      }

    // The airports: the origin a gray dot, the destination green (once the line reaches it),
    // each with a dark ring so it shows on land and sea.
    float x, y;
    if (t > F_DRAW_AT && routePoint(r, 0, spin, x, y)) {
      int px = (int)floorf(x), py = (int)floorf(y);
      darkRing(px, py);
      pixel(px, py, rgb(150, 150, 150));
    }
    if (drawn >= 1 && routePoint(r, 1, spin, x, y)) {
      int px = (int)floorf(x), py = (int)floorf(y);
      darkRing(px, py);
      pixel(px, py, rgb(0, 220, 0));
    }
    // The plane, once the line reaches it: a single pixel, white-hot while the line draws, then
    // pulsing every 2 seconds between a deep orange (redder than the route's amber) and
    // white-hot. It never dims, so it never gets lost on the dim route ahead of it.
    if (!landed && !cancelled && drawn >= prog && t > F_DRAW_AT && routePoint(r, prog, spin, x, y)) {
      int px = (int)floorf(x), py = (int)floorf(y);
      float since = t - (F_DRAW_AT + F_DRAW_S);
      float k = hotPulseK(since);
      if (px >= 0 && px < GLOBE_COLS && py >= 0 && py < PANEL_H) pixel(px, py, hotPulse(k));
    }
  }

  // The text column (there as it slides in): flight, route, arrival (sliding to the time left
  // and back), progress bar.
  auto ink = [](uint8_t r8, uint8_t g8, uint8_t b8) { return rgb(r8, g8, b8); };
  text(F_X, 3, f.label, ink(150, 150, 150), Font::Tiny);
  text(F_X, 11, f.from, ink(255, 255, 255), Font::Tiny);
  int ax = F_X + textWidth(f.from, Font::Tiny) + 2;
  uint16_t chev = ink(210, 210, 210);
  pixel(ax, 12, chev); pixel(ax + 1, 13, chev); pixel(ax, 14, chev);
  text(ax + 4, 11, f.to, ink(255, 255, 255), Font::Tiny);

  String first, second;
  uint16_t c;
  bool late = f.delayMin >= 15;
  if (cancelled) { first = "CANCELED"; c = ink(255, 0, 0); }
  else if (f.phase == FlightPhase::Diverted) { first = "DIVERTED"; c = ink(255, 170, 0); }
  else if (landed) { first = "LANDED"; second = known ? clockText(f.arrUtc) : ""; c = ink(255, 255, 255); }
  else {
    first = known ? clockText(f.arrUtc) : "--:--";
    if (known) second = leftText((long)(f.arrUtc - now));
    c = late ? ink(255, 170, 0) : ink(0, 255, 0);
  }
  if (second.isEmpty()) text(F_X, 19, first, c, Font::Tiny);
  else {
    const int gap = 8;
    float p = t - F_SWAP_AT;
    float local = p < 0 ? p : fmodf(p, F_SWAP_EVERY);
    float u = chartEase(local / F_SWAP_S) - chartEase((local - (F_SWAP_BACK - F_SWAP_AT)) / F_SWAP_S);
    int w = textWidth(first, Font::Tiny) + gap;
    int off = (int)lroundf(u * w);
    textClipped(F_X - off, 19, first, c, Font::Tiny, F_X, PANEL_W);
    textClipped(F_X - off + w, 19, second, c, Font::Tiny, F_X, PANEL_W);
  }

  // The progress bar: 28 x 1, filling to how far it has flown on the route's ease, taking half
  // as long again (F_BAR_S), stretched to end where the flight is (so it glides to a stop there
  // rather than stopping short partway through the sweep).
  float barDrawn = chartEase((t - F_DRAW_AT) / F_BAR_S);
  float fill = 28 * (landed ? 1 : prog) * barDrawn;
  uint8_t br = landed ? 0 : 255, bg = landed ? 255 : 170;
  for (int i = 0; i < 28; i++) {
    float k = constrain(fill - i, 0.0f, 1.0f);
    pixel(F_X + i, 28, ink(40 + (br - 40) * k, 40 + (bg - 40) * k, 40 * (1 - k)));
  }
  // Its tip, like the plane: white-hot while the bar fills, then pulsing (not once it has landed).
  if (!landed && !cancelled && t > F_DRAW_AT) {
    int tip = constrain((int)ceilf(fill) - 1, 0, 27);
    pixel(F_X + tip, 28, hotPulse(hotPulseK(t - (F_DRAW_AT + F_BAR_S))));
  }
  globeDrawMs = (micros() - t0) / 1000.0f;
}
