// Tests src/netpolicy.h with simulated outages:
//   c++ -std=c++17 -Isrc tools/test_netpolicy.cpp -o /tmp/test_netpolicy && /tmp/test_netpolicy
#include "netpolicy.h"
#include <cstdio>
#include <functional>
#include <vector>

static int bad = 0;
static void check(const char* what, bool ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

struct Run { std::vector<double> reconnects; double restart = -1; };
struct In { bool up; uint32_t fails; double firstFailMin; double beatMin; };
// Steps every 5 s for `minutes`, starting at `t0`, until a restart.
static Run run(double minutes, uint32_t restarts, uint32_t t0, std::function<In(double)> at) {
  NetPolicy p; Run r;
  for (uint32_t ms = 0; ms <= minutes * 60000; ms += 5000) {
    double m = ms / 60000.0;
    In in = at(m);
    auto a = p.step(t0 + ms, in.up, in.fails, t0 + (uint32_t)(in.firstFailMin * 60000), t0 + (uint32_t)(in.beatMin * 60000), restarts);
    if (a == NetPolicy::Reconnect) r.reconnects.push_back(m);
    if (a == NetPolicy::Restart) { r.restart = m; break; }
  }
  return r;
}

int main() {
  for (uint32_t t0 : {1000u, 0xFFFFFFFFu - 4 * 60000u}) {  // the second wraps millis() mid-run
    printf("-- starting at %u ms\n", t0);
    Run r = run(1440, 0, t0, [](double m) { return In{true, 0, 0, m}; });
    check("a good day: never steps in", r.reconnects.empty() && r.restart < 0);
    r = run(60, 0, t0, [](double m) { return In{m < 2 || m > 2.5, 0, 0, m}; });
    check("a 30 s drop: left to the library", r.reconnects.empty() && r.restart < 0);
    r = run(60, 0, t0, [](double m) { return In{m < 2 || m > 5.5, 0, 0, m}; });
    check("a 3.5 min drop: reconnects each minute, no restart", r.reconnects.size() == 3 && r.reconnects[0] == 3 && r.restart < 0);
    r = run(60, 0, t0, [](double m) { return In{m < 2, 0, 0, m}; });
    check("WiFi never back: restarts at 15 min", r.restart == 17);
    r = run(60, 0, t0, [](double m) { return In{true, m < 2 ? 0u : 5u, 2, m}; });
    check("up but nothing answers: reconnects at 5 and 10 min, restarts at 15", r.reconnects.size() == 2 && r.reconnects[0] == 7 && r.restart == 17);
    r = run(60, 0, t0, [](double m) { return In{true, 2, 0, m}; });
    check("two failed requests: not trouble", r.reconnects.empty() && r.restart < 0);
    r = run(60, 0, t0, [](double m) { return In{!(m > 7 && m < 7.3), m < 2 ? 0u : 5u, 2, m}; });
    check("the reconnect's own blip doesn't reset the 15 min", r.restart == 17);
    r = run(200, 2, t0, [](double m) { return In{m < 2, 0, 0, m}; });
    check("after 2 restarts: waits 60 min", r.restart == 62);
    r = run(60, 0, t0, [](double m) { return In{true, 0, 0, m < 3 ? m : 3}; });
    check("fetch task stuck: restarts after 10 min", r.restart == 13);
  }
  check("the wait doubles up to 8 hours", NetPolicy::restartAfter(1) == 30 * 60000 && NetPolicy::restartAfter(40) == 480 * 60000);
  printf(bad ? "%d failed\n" : "all passed\n", bad);
  return bad != 0;
}
