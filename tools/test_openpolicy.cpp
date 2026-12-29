// Tests src/openpolicy.h and the NYSE opening times:
//   c++ -std=c++17 -Isrc tools/test_openpolicy.cpp src/markets.cpp -o /tmp/test_openpolicy && /tmp/test_openpolicy
#include "openpolicy.h"
#include "markets.h"
#include <cstdio>
using namespace openpolicy;

static int bad = 0;
static void check(const char* what, bool ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

// Polls from every starting second in the half hour before `open`; returns the latest first
// check after it, in seconds.
static int64_t worstDelay(int64_t open, const int64_t* opens, int n) {
  int64_t worst = 0;
  for (int64_t s = 1; s <= CLOSED_EVERY; s++) {
    int64_t t = open - s;
    while (t < open) t += closedWait(t, opens, n, 15 * 60);
    if (t - open > worst) worst = t - open;
  }
  return worst;
}

int main() {
  int64_t winter = daysFromCivil(2026, 12, 29) * DAY, summer = daysFromCivil(2026, 7, 1) * DAY;
  int64_t open = winter + 14 * 3600 + 1800, pre = winter + 9 * 3600;
  check("NYSE 9:30 in winter is 14:30 UTC", nyseTimeToday(winter + 12 * 3600, 570) == open);
  check("NYSE 9:30 in summer is 13:30 UTC", nyseTimeToday(summer + 12 * 3600, 570) == summer + 13 * 3600 + 1800);
  check("NYSE 4:00 in winter is 9:00 UTC", nyseTimeToday(winter + 12 * 3600, 240) == pre);
  check("late evening in New York is still that day", nyseTimeToday(winter + DAY + 2 * 3600, 570) == open);

  int64_t one[] = {open}, two[] = {pre, open}, tokyo[] = {winter, open}, none[] = {0};
  check("first check is 5 s after the open", worstDelay(open, one, 1) == 5);
  check("the same with pre-market, at both", worstDelay(pre, two, 2) == 5 && worstDelay(open, two, 2) == 5);
  check("the same from last Friday's times", worstDelay(open + 3 * DAY, one, 1) == 5);
  check("the same from tomorrow's times", worstDelay(open - DAY, one, 1) == 5);
  check("an exchange that opens at 00:00 UTC", worstDelay(winter + DAY, tokyo, 2) == 5);
  check("every minute just after the open", closedWait(open + 5, one, 1, 900) == 60 && closedWait(open + 899, one, 1, 900) == 60);
  check("every 30 minutes otherwise", closedWait(open + 900, one, 1, 900) == 1800 && closedWait(open - 7200, one, 1, 900) == 1800);
  check("no times known: every 30 minutes", closedWait(open, none, 1, 900) == 1800);

  check("a price from before the open is old 10 minutes in", missedOpen(open, open + 600, 601));
  check("but not sooner", !missedOpen(open, open + 599, 1200));
  check("a price from after the open isn't", !missedOpen(open, open + 5 * 3600, 1800));
  check("a price from two days ago is", missedOpen(open, open - 60, 2 * DAY));
  printf(bad ? "%d failed\n" : "all passed\n", bad);
  return bad != 0;
}
