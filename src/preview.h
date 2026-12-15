// Screen previews for the settings page (POST /api/preview).
//
// The page asks for a few frames of one screen (a stock, the globe, the movers tape...) as it
// would look with the settings being edited, saved or not. The frames are drawn by the same
// code that draws the panel, on the display task between its own frames (one or a few per
// pass, so the panel never stalls), into a canvas of their own: the panel isn't touched.
#pragma once
#include <Arduino.h>
#include "settings.h"

struct PreviewRequest {
  String key;          // a card's key: a stock symbol, an ESPN event id, or "#clock", "#weather",
                       // "#wx-hours", "#wx-days", "#movers", "#markets"
  bool game = false;   // key is a game
  float t = 0;         // seconds since the screen appeared, for the first frame
  float dt = 0.05f;    // seconds between frames
  int n = 1;           // how many frames (at most PREVIEW_MAX_FRAMES)
  float leaving = -1;  // the globe: seconds since it started sliding out at `t` (-1 = it isn't)
  float slide = 0;     // seconds the screen took to slide in: an index trend's chart starts
                       // drawing as the slide begins, so at `t` it has been drawing t + slide
                       // (t below 0: still sliding in)
  Settings look;       // the settings to draw with (only how things look is taken from it)
};
static const int PREVIEW_MAX_FRAMES = 90;

// Called by the web task: draws the frames and waits for them (up to `timeoutMs`). The
// result is `count` frames, each a uint16 repeat count (how many of the requested frames it
// stands for: a frame that doesn't change is sent once) followed by 64x32 RGB565 pixels,
// row by row, little-endian. `lap` = the movers tape's lap in pixels (0 for other screens).
// Returns nullptr if the display task didn't get to it in time.
const uint8_t* previewRender(const PreviewRequest& req, size_t& bytes, int& count, int& lap, uint32_t timeoutMs);

// Called by the display task on every pass: works on a waiting request, if there is one.
void previewService();
