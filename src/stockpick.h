// Which stocks take their turn on the panel ("Which stocks to show" on the settings page).
// No hardware in here, so it can be tested on a computer (tools/test_stockpick.cpp). The
// settings page has the same rules (pickStocks in index.html): keep the two alike.
#pragma once
#include <math.h>
#include <algorithm>
#include <vector>

struct StockRule {
  enum Show { All, BigMoves, Biggest };
  enum Direction { Either, Up, Down };
  int show = All;
  float minMove = 3;       // BigMoves: today's change, up or down, in percent, is at least this
  int direction = Either;  // BigMoves and Biggest: which way it moved
  int top = 10;            // Biggest: how many
  int batch = 0;           // All and BigMoves: at most this many each time around, taking turns (0 = all)
};

struct StockState {
  bool ok = false;      // has a price
  float pct = 0;        // today's change
  bool always = false;  // starred: shown whatever the rule
};

inline bool stockQualifies(const StockState& s, const StockRule& r) {
  if (r.show == StockRule::All) return true;
  if (!s.ok) return false;
  if (r.direction == StockRule::Up && s.pct <= 0) return false;
  if (r.direction == StockRule::Down && s.pct >= 0) return false;
  // (compared as shown on the panel, to two decimals: a 3.00% on screen counts as 3)
  return r.show == StockRule::Biggest || lroundf(fabsf(s.pct) * 100) >= lroundf(r.minMove * 100);
}

// The stocks to show this time around, as indexes into `all`, in the order to show them: the
// list's own, or the largest move first for Biggest. When only some fit, starred ones come
// first and don't count toward the limit. `from`: where taking turns starts. `last`: the
// last one that took a turn (-1 = none), so the next time around starts after it.
inline std::vector<int> pickStocks(const std::vector<StockState>& all, const StockRule& r, int from, int& last) {
  const int n = (int)all.size();
  last = -1;
  std::vector<int> out;
  bool some = r.show == StockRule::Biggest || r.batch > 0;
  if (!some) {
    for (int i = 0; i < n; i++) if (all[i].always || stockQualifies(all[i], r)) out.push_back(i);
    return out;
  }
  for (int i = 0; i < n; i++) if (all[i].always) out.push_back(i);
  std::vector<int> rest;
  bool biggest = r.show == StockRule::Biggest;
  for (int k = 0; k < n; k++) {
    int i = biggest ? k : (from + k) % n;
    if (!all[i].always && stockQualifies(all[i], r)) rest.push_back(i);
  }
  if (biggest) std::stable_sort(rest.begin(), rest.end(), [&](int a, int b) { return fabsf(all[a].pct) > fabsf(all[b].pct); });
  size_t limit = biggest ? r.top : r.batch;
  if (rest.size() > limit) rest.resize(limit);
  if (!biggest && !rest.empty()) last = rest.back();
  out.insert(out.end(), rest.begin(), rest.end());
  return out;
}
