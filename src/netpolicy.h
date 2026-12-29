// When to step in on a bad connection: the decisions only, with no hardware in them, so they
// can be tested on a computer (tools/test_netpolicy.cpp). netwatch.cpp carries them out.
//
//   WiFi down:                       reconnect after 1 minute, then every minute.
//   WiFi up, but nothing answers:    reconnect after 5 minutes of only failures, then every 5.
//   Either one for 15 minutes:       restart. Each restart that doesn't help doubles the wait
//                                    before the next (up to 8 hours), so an internet outage
//                                    doesn't restart the ticker over and over.
//   The fetch task stuck 10 minutes: restart.
#pragma once
#include <stdint.h>

struct NetPolicy {
  enum Action { None, Reconnect, Restart };
  static const uint32_t MIN_MS = 60000;
  static const uint32_t DOWN_RETRY = 1 * MIN_MS, FAIL_RETRY = 5 * MIN_MS;
  static const uint32_t RESTART_BASE = 15 * MIN_MS, RESTART_MAX = 480 * MIN_MS, STUCK = 10 * MIN_MS;
  static const uint32_t MIN_FAILS = 3;  // failed requests in a row before it counts as trouble

  bool down = false;
  uint32_t downSince = 0, lastTry = 0;
  bool tried = false;
  const char* why = "";

  static uint32_t restartAfter(uint32_t restarts) {
    uint32_t w = RESTART_BASE;
    while (restarts-- && w < RESTART_MAX) w *= 2;
    return w < RESTART_MAX ? w : RESTART_MAX;
  }

  // Times are millis() (differences survive its wrap at 49 days). `fails`: requests failed in a
  // row, the first at `firstFail`. `beat`: the fetch task's last sign of life. `restarts`:
  // restarts already made for this trouble.
  Action step(uint32_t now, bool wifiUp, uint32_t fails, uint32_t firstFail, uint32_t beat, uint32_t restarts) {
    if ((int32_t)(now - beat) >= (int32_t)STUCK) { why = "fetching is stuck"; return Restart; }
    if (wifiUp) down = false;
    else if (!down) { down = true; downSince = now; }

    bool failing = wifiUp && fails >= MIN_FAILS;
    if (!down && !failing) { tried = tried && fails > 0; return None; }
    uint32_t bad = now - (down ? downSince : firstFail);
    why = down ? "WiFi is down" : "nothing answers";
    if (bad >= restartAfter(restarts)) return Restart;
    uint32_t every = down ? DOWN_RETRY : FAIL_RETRY;
    if (bad < every || (tried && now - lastTry < every)) return None;
    tried = true;
    lastTry = now;
    return Reconnect;
  }
};
