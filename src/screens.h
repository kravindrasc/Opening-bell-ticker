// One function per kind of screen. Each draws a full 64x32 frame into the current
// drawing target (see setTarget in display.h); the caller decides when it appears.
#pragma once
#include "data.h"
#include "weather.h"
#include "holidays.h"
#include "movers.h"
#include "settings.h"

// swap: the change row's slide from the percentage (0) to the dollar change (1), see
// stockSwapDistance. Anything in between is part-way through the slide.
// nameOffset: how far (pixels) the symbol has run toward its full name (see stockNameLap).
// trendT: seconds since the stock landed. An index shown as "Indices trend" (stockTrendStyle)
// draws its chart over the first trendDrawS, then the latest price flashes slowly; on a
// stock's sparkline the latest price flashes from the start (0 = not landed yet, -1 = still).
void drawStock(const StockQuote& q, float swap = 0, int nameOffset = 0, float trendT = -1);
// "Indices trend": an index (a ^ symbol) drawn as a big chart of the session that draws
// itself from left to right, with its name top-left and the change top-right. True when the
// setting is on and there are intraday prices to draw (otherwise it looks like a stock).
bool stockTrendStyle(const StockQuote& q);
// A stock whose sparkline shows (the setting is on and there are intraday prices): its latest
// price flashes, so it's redrawn while it's on screen.
bool stockSparkShown(const StockQuote& q);
// A stock shown side by side (settings.stockLayout 1; an index in Indices trend is drawn that
// way instead).
bool stockSideStyle(const StockQuote& q);
// A stock whose screen has a chart that draws itself as it slides in (Indices trend, or side
// by side with intraday prices), so it's redrawn while it slides in and while it's on screen.
bool stockChartDraws(const StockQuote& q);
// How long a chart takes to draw itself: set from the slide that brings it in (trendDrawFor),
// so that 80% of the line's width is drawn just as the slide lands; the rest glides in
// after.
extern float trendDrawS;
static const float TREND_DRAW_MIN_S = 0.8f, TREND_DRAW_MAX_S = 8.0f;
// The draw's ease (cubic-bezier(0.45, 0, 0.2, 1), see drawTrendChart) reaches 80% of the
// width this far through its time.
static const float TREND_LANDED_AT = 0.52915f;
// The draw for a slide in of `slideSeconds`: it starts TREND_DELAY_S in and is 80% drawn as
// the slide lands.
inline float trendDrawFor(float slideSeconds) {
  float d = (slideSeconds - 0.375f) / TREND_LANDED_AT;  // (0.375 = TREND_DELAY_S)
  return d < TREND_DRAW_MIN_S ? TREND_DRAW_MIN_S : d > TREND_DRAW_MAX_S ? TREND_DRAW_MAX_S : d;
}
static const float TREND_PULSE_S = 2.0f;    // one slow flash of the end point
static const float TREND_TRAIL_S = 1.4f;    // a newly drawn column's glow fades over this
static const float TREND_DELAY_S = 0.375f;  // from the start of the slide in to the start of the draw
// How far (in pixels) a stock's change row slides when it swaps from the percentage to the
// dollar change, so the caller can time the slide at the scroll speed.
int stockSwapDistance(const StockQuote& q);
// Full names ("Show full names"): the symbol runs left across its own spot, followed by the
// name and then the symbol again, which comes to rest where it started. This is how far it
// runs in all (pixels); 0 when the setting is off or there's no name worth showing.
int stockNameLap(const StockQuote& q);
// The same for a game: both teams' abbreviations run to their full names at once. The longer
// of the two laps (the shorter one stops early).
int gameNameLap(const Game& g);
// Local time (12-hour) with AM/PM, and the date underneath. On a holiday it's decorated
// (holidays.h); `animT` = seconds since the clock appeared, for the holiday's opening
// animation (it plays for HOLIDAY_ANIM_MS; -1 = draw it still).
static const uint32_t HOLIDAY_ANIM_MS = 2000;
void drawClock(float animT = -1);
// The holiday the clock is dressed for right now (or the preview), Holiday::None if none.
Holiday clockHoliday();
// Weather: current conditions with high/low; the next three 3-hour marks; the next three days.
void drawWeatherNow(const WeatherData& w);
void drawWeatherHours(const WeatherData& w);
void drawWeatherDays(const WeatherData& w);
// Biggest movers as a moving tape (movers.h). style 0 = columns (symbol / price / change),
// 1 = gainers over losers. `offset` = how far the tape has moved, in pixels. Returns the
// length of one lap, in pixels.
int drawMovers(const MoversData& m, int style, int count, float offset);
// World stock exchanges, open or closed (see markets.h).
void drawMarkets();
// World time, list style (the globe style is in globe.h): the time in each chosen place.
void drawWorldTime(const std::vector<WorldTimeItem>& zones);
// Score celebrations: which team's row to emphasise, and how.
struct GameHighlight {
  enum Side : uint8_t { None, Away, Home } side = None;
  enum Style : uint8_t { Plain, Solid, ScoreYellow } style = Plain;
};
void drawGame(const Game& g, const GameHighlight& hl = GameHighlight(), int nameOffset = 0);
// Boot screen: two centered lines and a loading bar along the bottom. The bar is a row
// of dim white dots that brighten from left to right as `progress` goes from 0 to 1.
void drawBootScreen(const String& l1, const String& l2, float progress, uint16_t color);
// Up to three centered lines, for boot / setup / status messages.
void drawMessage(const String& l1, const String& l2 = "", const String& l3 = "", uint16_t color = 0xFFFF);

// The clock's color while it's being picked on the settings page (the panel shows the clock
// in it right away); -1 = none. It lapses CLOCK_COLOR_PREVIEW_MS after the last change.
extern volatile int32_t clockColorPreview;
extern volatile uint32_t clockColorPreviewMs;
static const uint32_t CLOCK_COLOR_PREVIEW_MS = 15000;
bool clockColorPreviewing();
