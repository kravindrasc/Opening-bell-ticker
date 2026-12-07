// One function per kind of screen. Each draws a full 64x32 frame into the current
// drawing target (see setTarget in display.h); the caller decides when it appears.
#pragma once
#include "data.h"
#include "weather.h"
#include "holidays.h"
#include "movers.h"

void drawStock(const StockQuote& q);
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
// Score celebrations: which team's row to emphasise, and how.
struct GameHighlight {
  enum Side : uint8_t { None, Away, Home } side = None;
  enum Style : uint8_t { Plain, Solid, ScoreYellow } style = Plain;
};
void drawGame(const Game& g, const GameHighlight& hl = GameHighlight());
// Boot screen: two centered lines and a loading bar along the bottom. The bar is a row
// of dim white dots that brighten from left to right as `progress` goes from 0 to 1.
void drawBootScreen(const String& l1, const String& l2, float progress, uint16_t color);
// Up to three centered lines, for boot / setup / status messages.
void drawMessage(const String& l1, const String& l2 = "", const String& l3 = "", uint16_t color = 0xFFFF);
