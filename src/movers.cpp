#include "movers.h"
#include "data.h"
#include "markets.h"
#include "http_util.h"
#include "openpolicy.h"
#include <algorithm>
#include <math.h>

MoversData movers;

static const char* const LISTS[] = {"day_gainers", "day_losers", "most_actives"};

uint32_t refreshMovers() {
  JsonDocument filter;
  JsonObject f = filter["finance"]["result"][0]["quotes"][0].to<JsonObject>();
  for (const char* k : {"symbol", "quoteType", "marketCap", "regularMarketPrice", "regularMarketChangePercent", "regularMarketTime"})
    f[k] = true;

  std::vector<Mover> found;
  time_t session = 0;
  int okLists = 0;
  for (const char* id : LISTS) {
    JsonDocument doc;
    String url = String("https://query1.finance.yahoo.com/v1/finance/screener/predefined/saved?count=100&scrIds=") + id;
    if (!httpGetJson(url, doc, filter)) continue;
    JsonArray quotes = doc["finance"]["result"][0]["quotes"];
    if (quotes.isNull()) continue;
    okLists++;
    for (JsonObject q : quotes) {
      if (String(q["quoteType"] | "") != "EQUITY") continue;
      if ((q["marketCap"] | 0.0) < MOVERS_MIN_CAP) continue;
      if (!q["regularMarketChangePercent"].is<float>()) continue;
      Mover m;
      m.symbol = q["symbol"] | "";
      m.price = q["regularMarketPrice"] | 0.0f;
      m.pct = q["regularMarketChangePercent"];
      if (m.symbol.isEmpty() || m.price <= 0) continue;
      session = std::max(session, (time_t)(q["regularMarketTime"] | 0L));
      bool dup = false;
      for (auto& x : found) dup |= x.symbol == m.symbol;
      if (!dup) found.push_back(m);
    }
  }
  if (!okLists) return 2 * 60 * 1000;

  std::sort(found.begin(), found.end(), [](const Mover& a, const Mover& b) { return fabsf(a.pct) > fabsf(b.pct); });
  if (found.size() > 40) found.resize(40);
  lockData();
  movers.all = found;
  movers.session = session;
  movers.ok = !found.empty();
  movers.updatedMs = millis();
  dataStore.version++;
  unlockData();
  Serial.printf("[movers] %u large-cap movers from %d lists\n", (unsigned)found.size(), okLists);
  // Checked right at the open, then every minute for 5 minutes while Yahoo's lists switch to
  // the new day. A list that failed is retried in 2 minutes.
  time_t now = time(nullptr);
  int64_t open = nyseTimeToday(now, 9 * 60 + 30);
  int64_t wait = openpolicy::closedWait(now, &open, 1, 5 * 60);
  if (marketOpenBySchedule(NYSE_INDEX, now)) wait = std::min(wait, (int64_t)5 * 60);
  if (okLists < (int)(sizeof(LISTS) / sizeof(LISTS[0]))) wait = std::min(wait, (int64_t)2 * 60);
  return wait * 1000;
}

std::vector<Mover> topMovers(const MoversData& m, int n) {
  std::vector<Mover> out(m.all.begin(), m.all.begin() + std::min((size_t)n, m.all.size()));
  return out;
}

std::vector<Mover> topGainers(const MoversData& m, int n) {
  std::vector<Mover> out;
  for (auto& x : m.all) if (x.pct > 0 && (int)out.size() < n) out.push_back(x);  // already largest first
  return out;
}

std::vector<Mover> topLosers(const MoversData& m, int n) {
  std::vector<Mover> out;
  for (auto& x : m.all) if (x.pct < 0 && (int)out.size() < n) out.push_back(x);
  return out;
}
