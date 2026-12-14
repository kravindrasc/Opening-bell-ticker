// The world markets screen as a turning globe (World markets → Style: Globe).
//
// A globe (dim white land, dark sea by default; see GlobeLook) fills the left half of the
// panel, close enough that it runs off the top, bottom and left edges. It stops facing up to
// three regions in turn (skipping any with none of its exchanges chosen):
//   New York (NYSE) → London and Frankfurt (LSE, XETRA) → Tokyo, Hong Kong and Shanghai
//   (JPX, HKEX, SSE)
// At each stop the exchanges there fade in, as dots on the globe and as a list on the right:
// green and pulsing slowly while open, steady blue (or red) while closed. The dots fade out
// again before the globe turns, so nothing jumps from pixel to pixel while it moves. Each
// turn eases in and out, zooming out to the whole globe on the way and back in as it lands.
//
// The night side is shaded from the sun's real position (date and time of day), so the dark
// part of the globe is where it's night right now.
#pragma once
#include <stdint.h>

// How it looks, from the settings page (World markets → Style: Globe).
struct GlobeLook {
  uint32_t land = 0xFFFFFF;  // 0xRRGGBB
  uint8_t landLevel = 55;    // brightness, 0-100%
  uint32_t sea = 0x1E5AFF;
  uint8_t seaLevel = 0;      // 0 = sea left dark
  bool closedRed = false;    // closed exchanges red instead of blue
  uint8_t markets = 0x3F;    // which exchanges to visit, one bit each in marketStatus order.
                             // A stop with none of its exchanges chosen is skipped.
  bool outline = false;      // a dim ring around the globe's edge
};

// Draws the globe screen `t` seconds after it appeared (0 = the first stop, before the dots
// have faded in, which is also how it looks while scrolling in).
void drawMarketsGlobe(float t, const GlobeLook& look);

// How long the screen should stay up: until the end of the last stop of a turn, the first
// such moment at least `minMs` after it appeared. With all three stops a turn takes about
// 28 seconds.
uint32_t globeHoldMs(uint32_t minMs, uint8_t markets);
