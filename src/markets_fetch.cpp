// Fetches each exchange's current or next trading session from Yahoo Finance's
// market-time feed (see markets.h). The feed skips weekends and holidays, so a session
// that starts on a later day means the exchange is closed today.
#include "markets.h"
#include "http_util.h"

void setMarketSession(int index, int64_t open, int64_t close);  // markets.cpp

// Yahoo's region code for each exchange, in the same order as markets.cpp.
static const char* REGIONS[MARKET_COUNT] = {"JP", "HK", "CN", "DE", "GB", "US"};

// "2026-12-04T21:00:00Z" -> UTC timestamp (0 if it doesn't parse).
static int64_t parseIsoUtc(const char* s) {
  int y, mo, d, h, mi, sec;
  if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6) return 0;
  // Days since 1970 without mktime (which would apply the ticker's own time zone).
  int yy = y - (mo <= 2);
  int era = (yy >= 0 ? yy : yy - 399) / 400;
  int yoe = yy - era * 400;
  int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  int64_t days = (int64_t)era * 146097 + doe - 719468;
  return days * 86400 + h * 3600 + mi * 60 + sec;
}

uint32_t refreshMarketSessions() {
  int ok = 0;
  for (int i = 0; i < MARKET_COUNT; i++) {
    JsonDocument filter;
    JsonObject f = filter["finance"]["marketTimes"][0]["marketTime"][0].to<JsonObject>();
    f["open"] = true;
    f["close"] = true;

    JsonDocument doc;
    String url = String("https://query1.finance.yahoo.com/v6/finance/markettime?formatted=true&lang=en-US&region=") + REGIONS[i];
    if (!httpGetJson(url, doc, filter)) continue;
    JsonObject mt = doc["finance"]["marketTimes"][0]["marketTime"][0];
    int64_t open = parseIsoUtc(mt["open"] | "");
    int64_t close = parseIsoUtc(mt["close"] | "");
    if (open <= 0 || close <= open) continue;  // keep the last good session
    setMarketSession(i, open, close);
    ok++;
  }
  // All good: every 15 minutes. Any failure: try again in 2 minutes.
  return ok == MARKET_COUNT ? 15 * 60 * 1000 : 2 * 60 * 1000;
}
