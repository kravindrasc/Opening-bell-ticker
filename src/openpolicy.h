// When to check prices while the market is closed, so a new session never waits for the
// 30-minute check. No hardware in here, so it can be tested on a computer
// (tools/test_openpolicy.cpp).
//
// Opening times are UTC timestamps of any one day's open: they repeat daily. That makes a few
// needless checks on weekends and holidays, but can't miss an open.
#pragma once
#include <stdint.h>

namespace openpolicy {

static const int64_t DAY = 86400;
static const int64_t CLOSED_EVERY = 30 * 60;  // seconds between checks while closed
static const int64_t AFTER_OPEN = 5;          // check this long after an open: the first trades take a moment
static const int64_t EAGER_EVERY = 60;        // just after an open, keep checking until prices move

// Seconds since the latest daily repeat of `open` (0 .. DAY-1).
inline int64_t sinceOpen(int64_t open, int64_t now) { return ((now - open) % DAY + DAY) % DAY; }

// Seconds to wait before the next check while nothing is trading. `opens`: the opening times
// that matter (0 = unknown). `eagerFor`: how long after an open to check every minute.
inline int64_t closedWait(int64_t now, const int64_t* opens, int n, int64_t eagerFor) {
  int64_t wait = CLOSED_EVERY;
  for (int i = 0; i < n; i++) {
    if (opens[i] <= 0) continue;
    int64_t since = sinceOpen(opens[i], now);
    int64_t w = since < AFTER_OPEN ? AFTER_OPEN - since : since < eagerFor ? EAGER_EVERY : DAY - since + AFTER_OPEN;
    if (w < wait) wait = w;
  }
  return wait;
}

// True if a price `ageSec` old is from before the latest open, and that open was at least 10
// minutes ago. Checks run every minute after an open, so this means they are failing.
inline bool missedOpen(int64_t open, int64_t now, int64_t ageSec) {
  if (open <= 0) return false;
  int64_t since = sinceOpen(open, now);
  return since >= 10 * 60 && ageSec > since;
}

}  // namespace openpolicy
