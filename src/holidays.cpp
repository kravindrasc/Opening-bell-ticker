#include "holidays.h"
#include "markets.h"

volatile Holiday holidayPreview = Holiday::None;

static void civil(int64_t days, int& m, int& d) {
  // The month and day of a date in a known year: walk from Jan 1 (only a few calls a minute).
  int y = 1970;
  while (daysFromCivil(y + 1, 1, 1) <= days) y++;
  for (m = 12; m > 1 && daysFromCivil(y, m, 1) > days; m--) {}
  d = (int)(days - daysFromCivil(y, m, 1)) + 1;
}

void holidayDate(Holiday h, int year, int& month, int& day) {
  switch (h) {
    case Holiday::NewYear: month = 1; day = 1; return;
    case Holiday::StPatrick: month = 3; day = 17; return;
    case Holiday::July4: month = 7; day = 4; return;
    case Holiday::Christmas: month = 12; day = 25; return;
    case Holiday::Easter: civil(easter(year), month, day); return;
    case Holiday::Mothers: civil(nthWeekday(year, 5, 0, 2), month, day); return;
    case Holiday::Fathers: civil(nthWeekday(year, 6, 0, 3), month, day); return;
    case Holiday::Thanksgiving: civil(nthWeekday(year, 11, 4, 4), month, day); return;
    default: month = 0; day = 0; return;
  }
}

Holiday holidayOn(int year, int month, int day) {
  for (int i = (int)Holiday::NewYear; i <= (int)Holiday::Christmas; i++) {
    int m, d;
    holidayDate((Holiday)i, year, m, d);
    if (m == month && d == day) return (Holiday)i;
  }
  return Holiday::None;
}

static const char* const NAMES[] = {"none", "newyear", "stpatrick", "easter", "mothers", "fathers", "july4", "thanksgiving", "christmas"};

const char* holidayName(Holiday h) { return NAMES[(int)h]; }

Holiday holidayFromName(const String& name) {
  for (int i = 0; i < 9; i++) if (name.equalsIgnoreCase(NAMES[i])) return (Holiday)i;
  return Holiday::None;
}
