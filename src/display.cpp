#include "display.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Fonts/TomThumb.h>
#include "font_mid.h"
#include <map>
#include <vector>

static MatrixPanel_I2S_DMA* panel = nullptr;
static Canvas* scratch = nullptr;  // default drawing target (boot/status messages)
static Canvas* canvas = nullptr;   // current drawing target
// A copy of exactly what's on the LEDs, so the web page can fetch it (GET /api/frame).
static uint16_t mirror[PANEL_W * PANEL_H];
static volatile uint32_t frameCount = 0;

namespace Colors {
uint16_t White, Gray, DimGray, Green, Red, Yellow, Amber, Cyan, Blue;
}

// ---------- rolling numbers: what was drawn where ----------
enum RunFont : uint8_t { RF_Normal, RF_Tiny, RF_Bold, RF_Big, RF_Mid };
struct NumberRun {
  int16_t x, y;
  uint8_t font;
  int8_t dir;     // forced direction, or 0 = from the values
  int8_t sign;    // -1: the text is a negative number shown without its minus sign
  String s;
};
static std::map<Canvas*, std::vector<NumberRun>> numberRuns;
static int8_t forcedDir = 0, valueSign = 1;

void rollDirection(int dir) { forcedDir = dir > 0 ? 1 : dir < 0 ? -1 : 0; }
void rollSign(int sign) { valueSign = sign < 0 ? -1 : 1; }

static void recordRun(int x, int y, const String& s, uint8_t font) {
  bool digit = false;
  for (char ch : s) digit |= isdigit((unsigned char)ch);
  if (digit) numberRuns[canvas].push_back({(int16_t)x, (int16_t)y, font, forcedDir, valueSign, s});
}

// The speed rises along half a cosine over the ramp (so it starts from 0 with no jolt), holds,
// and falls the same way. A run too short for two full ramps uses shorter ones.
static float rampFor(float dist, float speed, float rampMs) { return min(rampMs, dist / speed * 1000.0f); }
float easedRunMs(float dist, float speed, float rampMs) {
  if (dist <= 0 || speed <= 0) return 0;
  return dist / speed * 1000.0f + rampFor(dist, speed, rampMs);
}
float easedRun(float ms, float dist, float speed, float rampMs) {
  if (dist <= 0 || speed <= 0 || ms <= 0) return 0;
  float r = rampFor(dist, speed, rampMs), total = easedRunMs(dist, speed, rampMs), v = speed / 1000.0f;
  if (ms >= total) return dist;
  auto rampPart = [&](float t) { return v / 2 * (t - r / PI * sinf(PI * t / r)); };  // distance t into a ramp
  if (ms < r) return rampPart(ms);
  if (ms > total - r) return dist - rampPart(total - ms);
  return v * r / 2 + v * (ms - r);
}

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

bool displayBegin() {
  HUB75_I2S_CFG cfg(PANEL_W, PANEL_H, 1);
#ifdef PIN_R1
  // Board-specific pins come from platformio.ini; otherwise the library defaults are used.
  cfg.gpio = {PIN_R1, PIN_G1, PIN_B1, PIN_R2, PIN_G2, PIN_B2, PIN_A,
              PIN_B,  PIN_C,  PIN_D,  PIN_E,  PIN_LAT, PIN_OE, PIN_CLK};
#endif
  // Single buffer: frames are written straight into the buffer the panel is showing.
  // The library's double-buffer swap blocks for 1-2 full panel refreshes per frame,
  // which made scrolling stutter. Because only pixels that actually change are written
  // (see pushMirror), each pixel goes straight from its old color to its new one, so
  // there's no blank in-between state to flicker.
  cfg.double_buff = false;
  cfg.clkphase = false;
  cfg.min_refresh_rate = 120;  // default is 60Hz, which can look flickery (esp. on camera)
#ifdef PANEL_DRIVER_FM6126A
  cfg.driver = HUB75_I2S_CFG::FM6126A;  // some panels need this if they stay black
#endif

  scratch = createCanvas();
  canvas = scratch;

  Colors::White = rgb(255, 255, 255);
  Colors::Gray = rgb(150, 150, 150);
  Colors::DimGray = rgb(60, 60, 60);
  Colors::Green = rgb(0, 230, 60);
  Colors::Red = rgb(255, 40, 30);
  Colors::Yellow = rgb(255, 220, 0);
  Colors::Amber = rgb(255, 140, 0);
  Colors::Cyan = rgb(0, 200, 255);
  Colors::Blue = rgb(40, 100, 255);

  panel = new MatrixPanel_I2S_DMA(cfg);
  if (!panel->begin()) return false;
  panel->clearScreen();  // black, matching `held`
  clear();
  show();
  return true;
}

void displaySetBrightness(uint8_t b) {
  if (panel) panel->setBrightness8(b);
}

Canvas* createCanvas() {
  Canvas* c = new Canvas(PANEL_W, PANEL_H);
  c->setTextWrap(false);
  return c;
}

void setTarget(Canvas* c) { canvas = c ? c : scratch; }

void clear() {
  canvas->fillScreen(0);
  numberRuns[canvas].clear();
}

// Sends the mirror to the LEDs: draw into the hidden buffer, then swap it in.
static volatile uint32_t pushUs = 0;

// Only pixels that differ from what the panel already shows are written. Most of the panel
// is black, so a scroll frame touches a few hundred of the 2048 pixels (well under 1ms).
static uint16_t held[PANEL_W * PANEL_H];  // what the panel is showing right now

static void pushMirror() {
  if (!panel) return;
  uint32_t t0 = micros();
  uint16_t* h = held;
  for (int i = 0; i < PANEL_W * PANEL_H; i++) {
    if (mirror[i] != h[i]) {
      panel->drawPixel(i % PANEL_W, i / PANEL_W, mirror[i]);
      h[i] = mirror[i];
    }
  }
  pushUs = micros() - t0;

  frameCount = frameCount + 1;
}

uint32_t lastPushMicros() { return pushUs; }

void present(Canvas* c) {
  memcpy(mirror, c->getBuffer(), sizeof(mirror));
  pushMirror();
}

void show() { present(scratch); }

void presentScroll(Canvas* from, Canvas* to, int offset, int gap, Canvas* lead, int leadCols) {
  const uint16_t* a = from->getBuffer();
  const uint16_t* b = to->getBuffer();
  const uint16_t* l = lead ? lead->getBuffer() : nullptr;
  for (int x = 0; x < PANEL_W; x++) {
    int sx = x + offset;  // column in the long strip [from][gap][to]
    int lx = sx - (PANEL_W + gap - leadCols);  // column in `lead`
    bool inLead = l && lx >= 0 && lx < leadCols;
    for (int y = 0; y < PANEL_H; y++) {
      uint16_t c = 0;
      if (sx < PANEL_W) c = a[y * PANEL_W + sx];
      else if (sx >= PANEL_W + gap && sx < 2 * PANEL_W + gap) c = b[y * PANEL_W + sx - PANEL_W - gap];
      if (inLead && l[y * PANEL_W + lx]) c = l[y * PANEL_W + lx];
      mirror[y * PANEL_W + x] = c;
    }
  }
  pushMirror();
}

const uint16_t* frameBuffer() { return mirror; }

// The panel library maps color values to LED output with the CIE 1931 lightness curve,
// while the panel's own brightness setting scales LED output linearly. To dim a color by
// `b`, find the color value whose output is b times the original's.
static float cieOutput(float v) {
  float L = v / 255.0f * 100.0f;
  return L <= 8 ? L / 902.3f : powf((L + 16) / 116.0f, 3);
}
static float cieValue(float out) {
  float L = out <= 0.008856f ? out * 902.3f : 116.0f * cbrtf(out) - 16;
  return L / 100.0f * 255.0f;
}

void dimCanvas(Canvas* c, uint8_t brightness) {
  static uint8_t lut[256];
  static int lutFor = -1;
  if (lutFor != brightness) {
    float b = brightness / 255.0f;
    for (int v = 0; v < 256; v++) lut[v] = (uint8_t)constrain(lroundf(cieValue(b * cieOutput(v))), 0, 255);
    lutFor = brightness;
  }
  uint16_t* px = c->getBuffer();
  for (int i = 0; i < PANEL_W * PANEL_H; i++) {
    uint16_t p = px[i];
    if (!p) continue;
    uint8_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, bl = p & 0x1F;
    px[i] = rgb(lut[(r << 3) | (r >> 2)], lut[(g << 2) | (g >> 4)], lut[(bl << 3) | (bl >> 2)]);
  }
}

void drawBorder(Canvas* c, int phase, uint16_t color) {
  int parity = phase == 1 ? 0 : 1;
  for (int x = 0; x < PANEL_W; x++) {
    for (int y : {0, PANEL_H - 1}) {
      if ((x + y) % 2 == parity) c->drawPixel(x, y, color);
    }
  }
  for (int y = 1; y < PANEL_H - 1; y++) {
    for (int x : {0, PANEL_W - 1}) {
      if ((x + y) % 2 == parity) c->drawPixel(x, y, color);
    }
  }
}
uint32_t framesPresented() { return frameCount; }

uint16_t scaleColor(uint16_t c, float f) {
  uint8_t r = ((c >> 11) & 0x1F) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
  return rgb(r * f, g * f, b * f);
}

static uint8_t hexByte(const String& s, int i) { return strtol(s.substring(i, i + 2).c_str(), nullptr, 16); }

static int luminance(uint8_t r, uint8_t g, uint8_t b) { return (r * 3 + g * 6 + b) / 10; }

uint16_t teamColor(const String& hex, const String& altHex) {
  // Prefer whichever of the two team colors is brighter, then lift it if it's still dark.
  uint8_t r = 200, g = 200, b = 200;
  bool have = false;
  for (const String* h : {&hex, &altHex}) {
    if (h->length() != 6) continue;
    uint8_t rr = hexByte(*h, 0), gg = hexByte(*h, 2), bb = hexByte(*h, 4);
    if (luminance(rr, gg, bb) < 25) continue;  // skip near-black
    if (!have || luminance(rr, gg, bb) > luminance(r, g, b)) { r = rr; g = gg; b = bb; have = true; }
  }
  int lum = luminance(r, g, b);
  if (lum < 110 && lum > 0) {
    float k = 110.0f / lum;
    r = min(255, int(r * k)); g = min(255, int(g * k)); b = min(255, int(b * k));
  }
  return rgb(r, g, b);
}

// ---------- text color setting ----------
static uint32_t tint = 0xFFFFFF;
void setTextTint(uint32_t rgb888) { tint = rgb888 & 0xFFFFFF; }
uint32_t textTint() { return tint; }
// White and gray (R = G = B, as close as RGB565 gets) become the tint at that gray's level.
static uint16_t tinted(uint16_t c) {
  if (tint == 0xFFFFFF || !c) return c;
  int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
  if (r != b || abs(g - 2 * r) > 1) return c;
  float f = g / 63.0f;
  return rgb(((tint >> 16) & 0xFF) * f, ((tint >> 8) & 0xFF) * f, (tint & 0xFF) * f);
}

static void setFont(Font f) { canvas->setFont(f == Font::Tiny ? &TomThumb : f == Font::Mid ? &MidFont : nullptr); }

// TomThumb isn't fixed-width: most characters advance 4px, but '1' takes 3 and '.', ':',
// 'i' and space take 2. Widths come from the font itself so tiny text centers properly.
// The same goes for the 4x6 number font (Mid): '1', '+' and '-' take 4, '.' and ',' 2.
static const GFXglyph& tinyGlyph(char ch, bool mid = false) {
  const GFXfont& f = mid ? MidFont : TomThumb;
  uint8_t c = (uint8_t)ch;
  if (c < f.first || c > f.last) c = mid ? ' ' : '?';
  return f.glyph[c - f.first];
}
static int tinyAdvance(char ch, bool mid = false) { return tinyGlyph(ch, mid).xAdvance; }
static int tinyInk(char ch, bool mid = false) {  // the columns its pixels reach, from where it's drawn
  const GFXglyph& g = tinyGlyph(ch, mid);
  return max(1, g.xOffset + g.width);
}

int textWidth(const String& s, Font f) {
  if (f == Font::Bold) return s.length() * 7 - (s.length() ? 1 : 0);
  if (f == Font::Normal) return s.length() * 6 - (s.length() ? 1 : 0);
  bool mid = f == Font::Mid;
  int w = 0;
  for (size_t i = 0; i < s.length(); i++) w += tinyAdvance(s[i], mid);
  return s.length() ? w - (tinyAdvance(s[s.length() - 1], mid) - tinyInk(s[s.length() - 1], mid)) : 0;
}

// Draws into the current target, as is: no tint, nothing remembered.
static void rawText(int x, int y, const String& s, uint16_t color, Font f) {
  if (f == Font::Bold) {
    canvas->setFont(nullptr);
    for (size_t i = 0; i < s.length(); i++) {
      // bg == color means "no background", so the second pass only adds pixels
      canvas->drawChar(x, y, s[i], color, color, 1);
      canvas->drawChar(x + 1, y, s[i], color, color, 1);
      x += 7;
    }
    return;
  }
  setFont(f);
  canvas->setTextColor(color);
  // The built-in font positions from the top-left; TomThumb and Mid from the baseline.
  canvas->setCursor(x, f == Font::Tiny ? y + 5 : f == Font::Mid ? y + 6 : y);
  canvas->print(s);
}

void text(int x, int y, const String& s, uint16_t color, Font f) {
  recordRun(x, y, s, f == Font::Bold ? RF_Bold : f == Font::Tiny ? RF_Tiny : f == Font::Mid ? RF_Mid : RF_Normal);
  rawText(x, y, s, tinted(color), f);
}

void textClipped(int x, int y, const String& s, uint16_t color, Font f, int clipX0, int clipX1) {
  // Drawn white on black in a strip of its own first, then copied wherever it's white.
  static Canvas* strip = [] { Canvas* c = new Canvas(PANEL_W, 10); c->setTextWrap(false); return c; }();
  Canvas* target = canvas;
  canvas = strip;
  strip->fillScreen(0);
  rawText(x, 0, s, 0xFFFF, f);
  canvas = target;
  color = tinted(color);
  for (int yy = 0; yy < 10; yy++)
    for (int xx = max(0, clipX0); xx < min(PANEL_W, clipX1); xx++)
      if (strip->getPixel(xx, yy) == 0xFFFF) canvas->drawPixel(xx, y + yy, color);
}

void textRight(int xRight, int y, const String& s, uint16_t color, Font f) {
  text(xRight - textWidth(s, f) + 1, y, s, color, f);
}

void textCenter(int y, const String& s, uint16_t color, Font f) {
  text((PANEL_W - textWidth(s, f)) / 2, y, s, color, f);
}

void fillRect(int x, int y, int w, int h, uint16_t c) { canvas->fillRect(x, y, w, h, c); }
void drawRect(int x, int y, int w, int h, uint16_t c) { canvas->drawRect(x, y, w, h, c); }
void pixel(int x, int y, uint16_t c) { canvas->drawPixel(x, y, c); }
uint16_t getPixel(int x, int y) { return canvas->getPixel(x, y); }

void triangleUp(int x, int y, uint16_t c) {
  for (int r = 0; r < 4; r++) canvas->drawFastHLine(x + 3 - r, y + r, 2 * r + 1, c);
}

void triangleDown(int x, int y, uint16_t c) {
  for (int r = 0; r < 4; r++) canvas->drawFastHLine(x + r, y + r, 7 - 2 * r, c);
}

int bigTextWidth(const String& s) {
  int w = 0;
  for (char ch : s) w += ch == ':' ? 4 : 12;
  return w ? w - 2 : 0;
}

static int bigTextColors(int x, int y, const String& s, uint16_t c, const uint16_t* perChar) {
  recordRun(x, y, s, RF_Big);
  canvas->setFont(nullptr);
  for (size_t i = 0; i < s.length(); i++) {
    char ch = s[i];
    uint16_t col = tinted(perChar ? perChar[i] : c);
    if (ch == ':') {
      canvas->fillRect(x, y + 4, 2, 2, col);
      canvas->fillRect(x, y + 10, 2, 2, col);
      x += 4;
    } else {
      canvas->drawChar(x, y, ch, col, col, 2);
      x += 12;
    }
  }
  return x;
}

int bigText(int x, int y, const String& s, uint16_t c) { return bigTextColors(x, y, s, c, nullptr); }
int bigText(int x, int y, const String& s, const uint16_t* perChar) { return bigTextColors(x, y, s, 0, perChar); }

void dot(int x, int y, uint16_t c) {
  canvas->drawFastHLine(x + 1, y, 3, c);
  canvas->fillRect(x, y + 1, 5, 3, c);
  canvas->drawFastHLine(x + 1, y + 4, 3, c);
}

void moon(int x, int y, uint16_t c) {
  static const char* rows[7] = {
    "..###",
    ".##..",
    "##...",
    "##...",
    "##...",
    ".##..",
    "..###",
  };
  for (int r = 0; r < 7; r++)
    for (int col = 0; col < 5; col++)
      if (rows[r][col] == '#') canvas->drawPixel(x + col, y + r, c);
}

// ---------- rolling numbers: the animation ----------

// Each font's character cell: advance, glyph width and height (from the text's top row).
static int runAdvance(uint8_t font, char ch) {
  switch (font) {
    case RF_Tiny: return tinyAdvance(ch);
    case RF_Mid: return tinyAdvance(ch, true);
    case RF_Bold: return 7;
    case RF_Big: return ch == ':' ? 4 : 12;
    default: return 6;
  }
}
static int runCellWidth(uint8_t font, char ch) {
  switch (font) {
    case RF_Tiny: return tinyInk(ch);
    case RF_Mid: return tinyInk(ch, true);
    case RF_Bold: return 6;
    case RF_Big: return ch == ':' ? 2 : 10;
    default: return 5;
  }
}
static int runHeight(uint8_t font) { return font == RF_Big ? 16 : font == RF_Tiny ? 6 : font == RF_Mid ? 7 : 8; }
static int runWidth(const NumberRun& r) {
  int w = 0;
  for (size_t i = 0; i < r.s.length(); i++) w += runAdvance(r.font, r.s[i]);
  return w ? w - (runAdvance(r.font, r.s[r.s.length() - 1]) - runCellWidth(r.font, r.s[r.s.length() - 1])) : 0;
}

// The number a piece of text shows: its digits (and a decimal point) in order, so
// "$1,234.50" -> 1234.5, "10:01" -> 1001, "-3" -> -3. False if it has no digits.
static bool runValue(const String& s, double& v) {
  String d;
  bool neg = false, any = false;
  for (size_t i = 0; i < s.length(); i++) {
    char ch = s[i];
    if (isdigit((unsigned char)ch)) { d += ch; any = true; }
    else if (ch == '.' && any && d.indexOf('.') < 0) d += ch;
    else if (ch == '-' && !any) neg = true;
  }
  if (!any) return false;
  v = atof(d.c_str()) * (neg ? -1 : 1);
  return true;
}

struct RollCell { int16_t x, y, w, h; int8_t dir; };

static void findRollCells(const std::vector<NumberRun>& before, const std::vector<NumberRun>& after,
                          std::vector<RollCell>& cells) {
  for (auto& n : after) {
    int nw = runWidth(n);
    for (auto& o : before) {
      if (o.font != n.font || o.y != n.y) continue;
      int ow = runWidth(o);
      if (o.x + ow <= n.x || n.x + nw <= o.x) continue;  // not the same spot
      if (o.s == n.s && o.x == n.x) break;              // unchanged
      int8_t dir = n.dir;
      if (!dir) {
        double a, b;
        if (!runValue(o.s, a) || !runValue(n.s, b)) break;
        a *= o.sign;
        b *= n.sign;
        dir = b > a ? 1 : b < a ? -1 : 0;
        if (!dir) dir = 1;  // same value, different text: roll up
      }
      int h = runHeight(n.font);
      if (o.x == n.x && o.s.length() == n.s.length()) {
        // Same layout: roll just the characters that changed.
        int x = n.x;
        for (size_t i = 0; i < n.s.length(); i++) {
          if (n.s[i] != o.s[i]) cells.push_back({(int16_t)x, n.y, (int16_t)runCellWidth(n.font, n.s[i]), (int16_t)h, dir});
          x += runAdvance(n.font, n.s[i]);
        }
      } else {
        // The text got longer, shorter or moved: roll the whole thing.
        int x0 = min(o.x, n.x), x1 = max(o.x + ow, n.x + nw);
        cells.push_back({(int16_t)x0, n.y, (int16_t)(x1 - x0), (int16_t)h, dir});
      }
      break;
    }
  }
}

void presentRoll(Canvas* from, Canvas* to, uint32_t durationMs) {
  std::vector<RollCell> cells;
  findRollCells(numberRuns[from], numberRuns[to], cells);
  if (cells.empty() || durationMs == 0) { present(to); return; }

  const uint16_t* a = from->getBuffer();
  const uint16_t* b = to->getBuffer();
  uint32_t start = millis();
  int shown = -1;
  for (;;) {
    float t = (millis() - start) / (float)durationMs;
    if (t >= 1.0f) break;
    float eased = smootherstep(t);  // gentle start and finish
    int step = (int)(eased * 1000);
    if (step != shown) {
      shown = step;
      memcpy(mirror, b, sizeof(mirror));
      for (auto& c : cells) {
        int p = (int)lroundf(eased * c.h);  // rows moved so far
        for (int r = 0; r < c.h; r++) {
          int y = c.y + r;
          if (y < 0 || y >= PANEL_H) continue;
          // Up: everything moves up, the new digit comes in from below. Down: the reverse.
          int src = c.dir > 0 ? r + p : r - p;
          const uint16_t* buf = a;
          if (src >= c.h) { src -= c.h; buf = b; }
          else if (src < 0) { src += c.h; buf = b; }
          int sy = c.y + src;
          for (int i = 0; i < c.w; i++) {
            int x = c.x + i;
            if (x < 0 || x >= PANEL_W) continue;
            mirror[y * PANEL_W + x] = (sy >= 0 && sy < PANEL_H) ? buf[sy * PANEL_W + x] : 0;
          }
        }
      }
      pushMirror();
    }
    delay(1);
  }
  present(to);
}
