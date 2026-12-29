// Whether the world's major stock exchanges are open.
//
// Two sources, combined (an exchange counts as open only if both agree):
//   1. Local schedule, from the clock alone: each exchange's trading hours, weekends,
//      lunch breaks, daylight saving time, and the NYSE's holidays (fixed rules).
//   2. Yahoo Finance's market-time feed, fetched every 15 minutes: the current or next
//      trading session per exchange. It skips holidays and knows early closes, so it
//      covers the holidays that follow the lunar calendar or are set each year
//      (Hong Kong, Shanghai, Tokyo, London, Frankfurt).
// If Yahoo can't be reached, the local schedule is used on its own.
#pragma once
#include <stdint.h>
#include <time.h>

struct Market {
  const char* name;  // short name shown on the panel, e.g. "NYSE"
  bool open;
};

static const int MARKET_COUNT = 6;
static const int NYSE_INDEX = 5;

// Fills `out` in display order: Asia (JPX, HKEX, SSE), then Europe and the US
// (XETRA, LSE, NYSE). `now` is a UTC timestamp.
void marketStatus(time_t now, Market out[MARKET_COUNT]);

// The local schedule only (source 1 above).
bool marketOpenBySchedule(int index, time_t now);

// The UTC time of `minute` (after midnight, New York time) on New York's current date.
time_t nyseTimeToday(time_t now, int minute);

// True if the NYSE is closed all day on this date for a holiday.
bool nyseHoliday(int year, int month, int day);

// Calendar helpers (also used for the clock's holidays). Dates are days since 1970-01-01.
int64_t daysFromCivil(int y, int m, int d);
int weekday(int64_t days);                       // 0 = Sunday
int64_t nthWeekday(int y, int m, int wd, int n);  // nth `wd` of a month; n = -1: the last
int64_t easter(int y);                           // Easter Sunday

// Fetches the Yahoo sessions (source 2). Network I/O: call from the data task only.
// Returns how long to wait before the next refresh, in milliseconds.
uint32_t refreshMarketSessions();

// For /api/status: Yahoo's session for an exchange (0 = not known).
void marketSession(int index, time_t& open, time_t& close);
