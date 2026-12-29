// Biggest movers: the US stocks with the largest moves in the current (or last) session.
//
// Yahoo Finance publishes three ready-made lists: the day's gainers, losers and most
// active stocks. They include a lot of small and obscure listings, so only companies
// worth at least MOVERS_MIN_CAP are kept. The three lists are merged and ranked by the
// size of the move, up or down.
#pragma once
#include <Arduino.h>
#include <vector>
#include <time.h>

static const double MOVERS_MIN_CAP = 10e9;  // $10B

struct Mover {
  String symbol;
  float price = 0;
  float pct = 0;  // change since the previous close, in percent
};

struct MoversData {
  bool ok = false;
  std::vector<Mover> all;  // largest move first (up or down), at most 40
  time_t session = 0;      // when the newest quote traded (which session this is)
  uint32_t updatedMs = 0;
};

extern MoversData movers;  // guarded by lockData()/unlockData()

// Fetches the lists. Network I/O: data task only. Returns how long to wait before the next
// refresh, in milliseconds: 5 minutes while the NYSE is open, up to 30 when it's
// closed (never past the open).
uint32_t refreshMovers();

// The top `n` by size of move; gainers only (largest first); losers only (largest drop first).
std::vector<Mover> topMovers(const MoversData& m, int n);
std::vector<Mover> topGainers(const MoversData& m, int n);
std::vector<Mover> topLosers(const MoversData& m, int n);
