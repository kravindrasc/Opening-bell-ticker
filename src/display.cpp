#include "display.h"
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <Fonts/TomThumb.h>

static MatrixPanel_I2S_DMA* panel = nullptr;
static Canvas* scratch = nullptr;  // default drawing target (boot/status messages)
static Canvas* canvas = nullptr;   // current drawing target
// A copy of exactly what's on the LEDs, so the web page can fetch it (GET /api/frame).
static uint16_t mirror[PANEL_W * PANEL_H];
static volatile uint32_t frameCount = 0;

namespace Colors {
uint16_t White, Gray, DimGray, Green, Red, Yellow, Amber, Cyan, Blue;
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

void clear() { canvas->fillScreen(0); }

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

void presentScroll(Canvas* from, Canvas* to, int offset, int gap) {
  const uint16_t* a = from->getBuffer();
  const uint16_t* b = to->getBuffer();
  for (int x = 0; x < PANEL_W; x++) {
    int sx = x + offset;  // column in the long strip [from][gap][to]
    for (int y = 0; y < PANEL_H; y++) {
      uint16_t c = 0;
      if (sx < PANEL_W) c = a[y * PANEL_W + sx];
      else if (sx >= PANEL_W + gap && sx < 2 * PANEL_W + gap) c = b[y * PANEL_W + sx - PANEL_W - gap];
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

static void setFont(Font f) { canvas->setFont(f == Font::Tiny ? &TomThumb : nullptr); }

int textWidth(const String& s, Font f) {
  if (f == Font::Bold) return s.length() * 7 - (s.length() ? 1 : 0);
  if (f == Font::Normal) return s.length() * 6 - (s.length() ? 1 : 0);
  return s.length() * 4 - (s.length() ? 1 : 0);
}

void text(int x, int y, const String& s, uint16_t color, Font f) {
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
  // The built-in font positions from the top-left; TomThumb from the baseline.
  canvas->setCursor(x, f == Font::Tiny ? y + 5 : y);
  canvas->print(s);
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

int bigText(int x, int y, const String& s, uint16_t c) {
  canvas->setFont(nullptr);
  for (char ch : s) {
    if (ch == ':') {
      canvas->fillRect(x, y + 4, 2, 2, c);
      canvas->fillRect(x, y + 10, 2, 2, c);
      x += 4;
    } else {
      canvas->drawChar(x, y, ch, c, c, 2);
      x += 12;
    }
  }
  return x;
}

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
