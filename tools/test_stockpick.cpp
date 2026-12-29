// Tests src/stockpick.h:
//   c++ -std=c++17 -Isrc tools/test_stockpick.cpp -o /tmp/test_stockpick && /tmp/test_stockpick
#include "stockpick.h"
#include <cstdio>
#include <set>

static int bad = 0;
static void check(const char* what, bool ok) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
typedef std::vector<int> V;

int main() {
  // 0 starred and flat, 1 up 1%, 2 up 3.5%, 3 down 4%, 4 no price yet, 5 up 2.996% (shows as 3.00)
  std::vector<StockState> s = {{true, 0.1f, true}, {true, 1}, {true, 3.5f}, {true, -4}, {false, 0}, {true, 2.996f}};
  int last;
  StockRule r;
  check("all: everything, in order", pickStocks(s, r, 3, last) == V({0, 1, 2, 3, 4, 5}));
  r.show = StockRule::BigMoves;
  check("big moves, either way, plus the starred one", pickStocks(s, r, 0, last) == V({0, 2, 3, 5}));
  r.direction = StockRule::Up;
  check("only up", pickStocks(s, r, 0, last) == V({0, 2, 5}));
  r.direction = StockRule::Down;
  check("only down", pickStocks(s, r, 0, last) == V({0, 3}));
  r.direction = StockRule::Either; r.minMove = 50;
  check("nothing moved enough: just the starred one", pickStocks(s, r, 0, last) == V({0}));
  r.show = StockRule::Biggest; r.top = 2;
  check("biggest 2: largest first, starred extra", pickStocks(s, r, 0, last) == V({0, 3, 2}));

  r = StockRule(); r.batch = 2;
  V a = pickStocks(s, r, 0, last);
  check("two at a time: first two", a == V({0, 1, 2}) && last == 2);
  a = pickStocks(s, r, last + 1, last);
  check("then the next two", a == V({0, 3, 4}) && last == 4);
  a = pickStocks(s, r, last + 1, last);
  check("then around again", a == V({0, 5, 1}) && last == 1);

  std::vector<StockState> many(100);
  for (int i = 0; i < 100; i++) many[i] = {true, (float)(i % 7) - 3, false};
  r = StockRule(); r.show = StockRule::BigMoves; r.minMove = 2; r.batch = 10;
  std::set<int> seen, want;
  int from = 0;
  for (int turn = 0; turn < 6; turn++) { for (int i : pickStocks(many, r, from, last)) seen.insert(i); from = last + 1; }
  for (int i = 0; i < 100; i++) if (fabsf(many[i].pct) >= 2) want.insert(i);
  check("100 stocks, 10 at a time: every match gets a turn, nothing else does", seen == want && want.size() > 50);
  check("no stocks at all", pickStocks({}, r, 0, last).empty() && last == -1);
  printf(bad ? "%d failed\n" : "all passed\n", bad);
  return bad != 0;
}
