// Thin drawing layer over the HUB75 panel.
//
// Screens draw into an off-screen Canvas (a 64x32 image in memory). Nothing reaches the
// LEDs until a canvas is presented, either on its own (present) or as two slides side by
// side at some scroll offset (presentScroll). That is what makes the marquee possible:
// the current and next slides are drawn once, then slid across the panel.
#pragma once
#include <Arduino.h>
#include <Adafruit_GFX.h>

#define PANEL_W 64
#define PANEL_H 32

typedef GFXcanvas16 Canvas;

enum class Font : uint8_t {
  Normal,  // 6x8 cell, ~10 characters per line
  Tiny,    // 4x6 cell (TomThumb), ~16 characters per line
  Bold,    // Normal drawn twice, 1px apart: 2px-thick vertical strokes, 7px per character
  Mid      // 4x6 (font_mid.h: digits, $ % + - , . : space and capital letters), between Tiny and Normal
};

bool displayBegin();
void displaySetBrightness(uint8_t b);

Canvas* createCanvas();
// Where drawing calls go. nullptr = the built-in scratch canvas (used for boot messages).
void setTarget(Canvas* c);
void clear();  // clears the current target
void show();   // presents the scratch canvas

void present(Canvas* c);

// Rolling numbers. Every piece of text that contains a digit is remembered with the canvas
// it was drawn on. presentRoll() shows `to`, but first animates each digit that differs from
// `from` like an odometer: the old digit slides out and the new one slides in, upward when
// the number went up and downward when it went down. Blocks for about `durationMs` (only
// when something changed; otherwise it's a plain present).
void presentRoll(Canvas* from, Canvas* to, uint32_t durationMs);
// Forces the direction of numbers drawn from now on: +1 = always up (a clock only ever
// goes forward), -1 = always down, 0 = decide from the values (the default).
void rollDirection(int dir);
// For numbers drawn without their sign (a stock's change): -1 = treat them as negative
// when deciding the direction. Reset to 1 afterwards.
void rollSign(int sign);
// Shows `from` moved `offset` pixels to the left, followed by `gap` blank columns, then `to`.
// offset 0 = only `from`; offset PANEL_W + gap = only `to`.
// `lead`, if given: what `to` shows just left of its own first column (its columns 0 to
// leadCols - 1 are `to`'s columns -leadCols to -1), drawn over the gap and `from` wherever
// it isn't black. The globe uses it to slide in round instead of cut off at its slide's edge.
void presentScroll(Canvas* from, Canvas* to, int offset, int gap, Canvas* lead = nullptr, int leadCols = 0);

// What's on the panel right now, PANEL_W x PANEL_H RGB565 pixels (row by row).
const uint16_t* frameBuffer();
uint32_t framesPresented();
uint32_t lastPushMicros();  // how long the last frame took to send to the panel

// Dims a canvas in software to look like the panel at `brightness` (0-255), so the panel
// itself can run at full brightness for an effect (the score border) without everything
// else getting brighter too. Follows the same brightness curve as the panel library.
void dimCanvas(Canvas* c, uint8_t brightness);
// The dotted score border: every other pixel around the edge. phase 1 and 2 light the two
// alternating halves.
void drawBorder(Canvas* c, int phase, uint16_t color);

// ---------- easing: how things start and stop moving ----------
// 0-1 -> 0-1 with no jolt at either end (speed and acceleration both start and end at 0).
// Every slide uses it: screens changing, the dollar change, rolling numbers.
inline float smootherstep(float t) {
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  return t * t * t * (t * (6 * t - 15) + 10);
}
// A long run at a steady speed that eases in and out: it speeds up smoothly over `rampMs`,
// runs at `speed` (pixels a second), and slows down smoothly over the last `rampMs`, so a
// marquee or the movers tape stays readable at an even pace in the middle. How far it's
// gone `ms` in (0 to `dist`), and how long the whole run takes.
float easedRun(float ms, float dist, float speed, float rampMs);
float easedRunMs(float dist, float speed, float rampMs);

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b);
uint16_t scaleColor(uint16_t c, float f);  // the same color at f (0-1) of its brightness
// ESPN team colors are often very dark (navy, black) and vanish on LEDs; this brightens them.
uint16_t teamColor(const String& hex, const String& altHex);

// The text color setting (0xRRGGBB; 0xFFFFFF = off): text drawn white or gray from now on is
// drawn in this color instead, gray as a dimmer shade of it. Colored text is left alone.
void setTextTint(uint32_t rgb888);
uint32_t textTint();

// y is the TOP of the text for both fonts.
int textWidth(const String& s, Font f);
void text(int x, int y, const String& s, uint16_t color, Font f = Font::Normal);
void textRight(int xRight, int y, const String& s, uint16_t color, Font f = Font::Normal);
void textCenter(int y, const String& s, uint16_t color, Font f = Font::Normal);
// The same as text(), but only columns clipX0 to clipX1 - 1 are drawn (a marquee's window).
// Any color works, black included (knocked-out text). Not remembered for rolling numbers.
void textClipped(int x, int y, const String& s, uint16_t color, Font f, int clipX0, int clipX1);
void fillRect(int x, int y, int w, int h, uint16_t color);
void drawRect(int x, int y, int w, int h, uint16_t color);
void pixel(int x, int y, uint16_t color);
uint16_t getPixel(int x, int y);  // what's drawn there so far (0 outside the panel)
void triangleUp(int x, int y, uint16_t color);    // 7 wide x 4 tall, (x,y) top-left
void triangleDown(int x, int y, uint16_t color);
// Double-size text for the clock: digits are 10x14 with a 2px gap (12px per character);
// ':' is drawn as two 2x2 dots and takes 4px. Returns the x just after the text.
int bigTextWidth(const String& s);
int bigText(int x, int y, const String& s, uint16_t color);
// The same with a color per character (perChar[i] for s[i], ':' included).
int bigText(int x, int y, const String& s, const uint16_t* perChar);
void dot(int x, int y, uint16_t color);           // filled circle, 5x5, (x,y) top-left
void moon(int x, int y, uint16_t color);          // crescent, 5 wide x 7 tall, (x,y) top-left

namespace Colors {
extern uint16_t White, Gray, DimGray, Green, Red, Yellow, Amber, Cyan, Blue;
}
