// The world markets screen as a turning globe (World markets → Style: Globe).
//
// A globe (dim white land, dark sea by default; see GlobeLook) fills the left half of the
// panel, close enough that it runs off the top, bottom and left edges. It stops facing up to
// three regions in turn (skipping any with none of its exchanges chosen):
//   New York (NYSE) → London and Frankfurt (LSE, XETRA) → Tokyo, Hong Kong and Shanghai
//   (JPX, HKEX, SSE)
// It never stops: at each stop it drifts slowly east while the exchanges there fade in, as
// dots on the globe and as a list on the right: green and pulsing slowly while open, steady
// blue (or red) while closed. The dots fade out again before the globe speeds up, so nothing
// jumps from pixel to pixel while it moves fast. Between stops it speeds up and slows down
// smoothly, zooming out to the whole globe on the way and back in as it lands (see globe.cpp).
//
// The night side is shaded from the sun's real position (date and time of day), so the dark
// part of the globe is where it's night right now.
//
// World time uses the same globe (GlobeLook::worldTime): its stops are the chosen places,
// grouped by longitude (at most two to a stop), and each stop's list shows the time there.
// The globe tilts to face each stop's latitude, so places in the south show too.
#pragma once
#include <stdint.h>
#include "worldtime.h"

// How long the last globe frame took to draw (shown in /api/status).
extern volatile float globeDrawMs;

// Draw only columns [from, to) of the globe from now on (0, 99 = all of it), each `shift`
// columns to the right. While the screen slides, only part of it is on the panel, and
// leaving the rest out keeps each frame quick. Columns down to -GLOBE_LEAD can be drawn:
// zoomed in, the globe extends that far left of the panel, which shows while it slides in
// (see presentScroll's `lead`).
static const int GLOBE_LEAD = 12;
void globeColumns(int from, int to, int shift = 0);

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
  // World time instead of the exchanges: the places (WORLD_ZONES indexes) and their labels.
  bool worldTime = false;
  uint8_t zoneCount = 0;
  int8_t zones[WORLD_TIME_MAX] = {};
  String labels[WORLD_TIME_MAX];
  float lats[WORLD_TIME_MAX] = {}, lons[WORLD_TIME_MAX] = {};  // where each place's dot goes
};

// Draws the globe screen at `t` seconds on its clock: 0 is when the first stop begins (before
// the dots have faded in). Before 0 is the end of the turn back to the first stop.
void drawGlobe(float t, const GlobeLook& look);

// Sliding in, the globe arrives from the middle of the turn back to the first stop, zoomed
// out and turning fast: its clock starts at minus this many seconds as the slide begins, so
// it slows and zooms in on the first stop after it has landed.
float globeEntrySeconds(const GlobeLook& look);

// When to move on, on the globe's clock: the first end of the last stop at least
// `minSeconds` in, so the turn back to the first stop starts together with the slide out.
// With all three stops that's after about 28 seconds.
float globeLeaveSeconds(float minSeconds, const GlobeLook& look);

// The globe sliding out, `s` seconds after it left at `t` on its clock (globeLeaveSeconds):
// it turns and zooms out as usual, but around a fixed centre, since zooming out also moves
// it right, which would run against the scroll.
void drawGlobeLeaving(float t, float s, const GlobeLook& look);

// The flight tracker's screen (flight.h), on the same globe: zoomed and turned to the flight's
// route, which draws itself in (flown part amber, with a shimmer running along it, the rest
// dim), the airports and the plane as dots, and on the right the flight, its route, the
// arrival time (sliding over to the time left, and back) and a progress bar. `t` is seconds
// since the screen arrived; the globe turns slowly all the while.
struct FlightInfo;
void drawFlight(float t, const FlightInfo& f, const GlobeLook& look);
