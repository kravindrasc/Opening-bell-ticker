// Market hours and holidays (no network here; the Yahoo fetch is in markets_fetch.cpp).
#include "markets.h"
#include <stdint.h>
#ifdef ARDUINO
#include "data.h"  // lockData / unlockData guard the Yahoo sessions
#else
static void lockData() {}
static void unlockData() {}
#endif

// ---------- dates ----------

// Days since 1970-01-01 for a calendar date (Howard Hinnant's days_from_civil).
int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  int yoe = (int)(y - era * 400);
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// The calendar date for days since 1970 (civil_from_days).
static void civilFromDays(int64_t z, int& y, int& m, int& d) {
  z += 719468;
  int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  int doe = (int)(z - era * 146097);
  int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  int mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = (int)(yoe + era * 400) + (m <= 2);
}

int weekday(int64_t days) { return (int)(((days % 7) + 11) % 7); }  // 0 = Sunday

// Days since 1970 of the nth `wd` weekday (1-based) of a month; n = -1 means the last one.
int64_t nthWeekday(int y, int m, int wd, int n) {
  if (n < 0) {
    int64_t last = (m == 12 ? daysFromCivil(y + 1, 1, 1) : daysFromCivil(y, m + 1, 1)) - 1;
    return last - (weekday(last) - wd + 7) % 7;
  }
  int64_t first = daysFromCivil(y, m, 1);
  return first + (wd - weekday(first) + 7) % 7 + 7 * (n - 1);
}

static int64_t sunday(int y, int m, int n) { return nthWeekday(y, m, 0, n); }

static int yearOf(int64_t utc) {
  int y, m, d;
  civilFromDays(utc / 86400, y, m, d);
  return y;
}

// Easter Sunday (anonymous Gregorian algorithm), as days since 1970.
int64_t easter(int y) {
  int a = y % 19, b = y / 100, c = y % 100, d = b / 4, e = b % 4;
  int f = (b + 8) / 25, g = (b - f + 1) / 3, h = (19 * a + b - d - g + 15) % 30;
  int i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
  int m = (a + 11 * h + 22 * l) / 451;
  int month = (h + l - 7 * m + 114) / 31, day = (h + l - 7 * m + 114) % 31 + 1;
  return daysFromCivil(y, month, day);
}

// ---------- NYSE holidays ----------
// A holiday on Saturday is taken on the Friday before, and on Sunday the Monday after.
// Exception: when New Year's Day is a Saturday, the Friday before (Dec 31) stays open.

static bool observedOn(int64_t day, int y, int m, int d, bool skipSaturday = false) {
  int64_t h = daysFromCivil(y, m, d);
  int wd = weekday(h);
  if (wd == 6) return !skipSaturday && day == h - 1;
  if (wd == 0) return day == h + 1;
  return day == h;
}

bool nyseHoliday(int y, int m, int d) {
  int64_t day = daysFromCivil(y, m, d);
  return observedOn(day, y, 1, 1, true) ||                         // New Year's Day
         day == nthWeekday(y, 1, 1, 3) ||                          // Martin Luther King Jr. Day
         day == nthWeekday(y, 2, 1, 3) ||                          // Washington's Birthday
         day == easter(y) - 2 ||                                   // Good Friday
         day == nthWeekday(y, 5, 1, -1) ||                         // Memorial Day
         (y >= 2022 && observedOn(day, y, 6, 19)) ||               // Juneteenth
         observedOn(day, y, 7, 4) ||                               // Independence Day
         day == nthWeekday(y, 9, 1, 1) ||                          // Labor Day
         day == nthWeekday(y, 11, 4, 4) ||                         // Thanksgiving
         observedOn(day, y, 12, 25);                               // Christmas
}

// ---------- trading hours ----------

enum class Dst { None, US, EU };

// Is daylight saving time in effect at `utc`? The switch moments are given in UTC.
static bool inDst(Dst rule, int64_t utc) {
  int y = yearOf(utc);
  int64_t start, end;
  if (rule == Dst::US) {  // 2am local: second Sunday of March to first Sunday of November (New York)
    start = sunday(y, 3, 2) * 86400 + 7 * 3600;
    end = sunday(y, 11, 1) * 86400 + 6 * 3600;
  } else if (rule == Dst::EU) {  // 01:00 UTC: last Sunday of March to last Sunday of October
    start = sunday(y, 3, -1) * 86400 + 3600;
    end = sunday(y, 10, -1) * 86400 + 3600;
  } else {
    return false;
  }
  return utc >= start && utc < end;
}

struct Session { int from, to; };  // minutes after local midnight

struct Exchange {
  const char* name;
  int utcOffsetMin;  // standard time
  Dst dst;
  Session sessions[2];  // second session is {0, 0} when there's no lunch break
};

static const Exchange EXCHANGES[MARKET_COUNT] = {
    {"JPX", 9 * 60, Dst::None, {{9 * 60, 11 * 60 + 30}, {12 * 60 + 30, 15 * 60 + 30}}},
    {"HKEX", 8 * 60, Dst::None, {{9 * 60 + 30, 12 * 60}, {13 * 60, 16 * 60}}},
    {"SSE", 8 * 60, Dst::None, {{9 * 60 + 30, 11 * 60 + 30}, {13 * 60, 15 * 60}}},
    {"XETRA", 60, Dst::EU, {{9 * 60, 17 * 60 + 30}, {0, 0}}},
    {"LSE", 0, Dst::EU, {{8 * 60, 16 * 60 + 30}, {0, 0}}},
    {"NYSE", -5 * 60, Dst::US, {{9 * 60 + 30, 16 * 60}, {0, 0}}},
};

bool marketOpenBySchedule(int i, time_t now) {
  const Exchange& e = EXCHANGES[i];
  int64_t local = (int64_t)now + (e.utcOffsetMin + (inDst(e.dst, now) ? 60 : 0)) * 60;
  int64_t days = local / 86400;
  int minute = (int)((local % 86400) / 60);
  int wd = weekday(days);
  if (wd < 1 || wd > 5) return false;
  if (i == NYSE_INDEX) {
    int y, m, d;
    civilFromDays(days, y, m, d);
    if (nyseHoliday(y, m, d)) return false;
  }
  for (auto& s : e.sessions) {
    if (minute >= s.from && minute < s.to) return true;
  }
  return false;
}

time_t nyseTimeToday(time_t now, int minute) {
  const Exchange& e = EXCHANGES[NYSE_INDEX];
  int64_t offset = (e.utcOffsetMin + (inDst(e.dst, now) ? 60 : 0)) * 60;
  return (time_t)(((int64_t)now + offset) / 86400 * 86400 + minute * 60 - offset);
}

// ---------- Yahoo sessions ----------

static int64_t yahooOpen[MARKET_COUNT], yahooClose[MARKET_COUNT];

void setMarketSession(int i, int64_t open, int64_t close) {
  lockData();
  yahooOpen[i] = open;
  yahooClose[i] = close;
  unlockData();
}

void marketSession(int i, time_t& open, time_t& close) {
  lockData();
  open = (time_t)yahooOpen[i];
  close = (time_t)yahooClose[i];
  unlockData();
}

void marketStatus(time_t now, Market out[MARKET_COUNT]) {
  for (int i = 0; i < MARKET_COUNT; i++) {
    bool open = marketOpenBySchedule(i, now);
    time_t yo, yc;
    marketSession(i, yo, yc);
    // Yahoo gives the session in progress or the next one (skipping weekends and holidays).
    // A session that has already ended is out of date: ignore it until the next refresh.
    if (open && yo && now < yc) open = now >= yo;
    out[i] = {EXCHANGES[i].name, open};
  }
}
