// Stock and index quotes.
// Primary: Yahoo Finance chart endpoint (no API key, covers indices like ^GSPC).
// Fallback: Finnhub (needs a free API key; US stocks/ETFs only, no indices).
#include "data.h"
#include "http_util.h"
#include "settings.h"
#include <time.h>

static String urlEncode(const String& s) {
  String out;
  for (char c : s) {
    if (isalnum(c) || c == '-' || c == '.' || c == '_') out += c;
    else { char buf[4]; snprintf(buf, sizeof(buf), "%%%02X", (uint8_t)c); out += buf; }
  }
  return out;
}

// Spreads the session's prices over the sparkline's columns by time, so a session in
// progress fills from the left. Prices outside the regular session (regStart..regEnd) are
// marked as extended-hours (sparkExt / trendExt).
// The day runs dayStart..dayEnd: the regular session, or with "Pre-market and after-hours" on,
// 4:00 AM to 8:00 PM. Which part of it is charted goes like a phone's stock app: during
// pre-market, pre-market alone; otherwise the regular session followed by after-hours (no
// pre-market), which overnight is the last session's.
// Yahoo's day normally contains the prices; if it doesn't (overnight it still has the last
// session's), the day moves back (or on) by whole days to the prices' own day.
// Returns the index of the latest charted price (-1 if none); *latestExt = it's extended-hours.
static int fillSpark(JsonObjectConst result, long dayStart, long dayEnd, long regStart, long regEnd, bool preMarket,
                     StockQuote& q, bool* latestExt) {
  for (auto& v : q.spark) v = NAN;
  for (auto& v : q.trend) v = NAN;
  for (auto& v : q.sparkExt) v = 0;
  for (auto& v : q.trendExt) v = 0;
  q.hasSpark = false;
  *latestExt = false;
  JsonArrayConst ts = result["timestamp"];
  JsonArrayConst close = result["indicators"]["quote"][0]["close"];
  if (ts.isNull() || close.isNull() || ts.size() == 0 || regEnd <= regStart) return -1;

  long first = ts[0] | 0L;
  if (first < dayStart || first >= dayEnd) {
    long long d = first - (long long)dayStart;
    long shift = (long)((d >= 0 ? d / 86400 : -((-d + 86399) / 86400)) * 86400);
    dayStart += shift; dayEnd += shift; regStart += shift; regEnd += shift;
    preMarket = false;  // (not today's prices: there's no pre-market to show yet)
  }
  long t0 = preMarket ? dayStart : regStart, t1 = preMarket ? regStart : dayEnd;
  if (first >= t1 || (ts[ts.size() - 1] | 0L) < t0) t0 = first, t1 = first + (regEnd - regStart);  // still not: start at the first price
  long len = t1 - t0;
  int latest = -1;
  for (size_t i = 0; i < ts.size() && i < close.size(); i++) {
    if (!close[i].is<float>()) continue;  // Yahoo leaves gaps as null
    long t = ts[i] | 0L;
    if (t < t0 || t > t1) continue;       // not this part of the day
    float v = close[i].as<float>();
    bool ext = t < regStart || t > regEnd;  // (the regular session's close is stamped at regEnd)
    // The last price in a column wins. A price stamped at the very end goes in the last column.
    int col = min((int)((int64_t)(t - t0) * StockQuote::SPARK_COLS / len), StockQuote::SPARK_COLS - 1);
    q.spark[col] = v; q.sparkExt[col] = ext; q.hasSpark = true;
    int tc = min((int)((int64_t)(t - t0) * StockQuote::TREND_COLS / len), StockQuote::TREND_COLS - 1);
    q.trend[tc] = v; q.trendExt[tc] = ext;
    latest = i;
    *latestExt = ext;
  }
  return latest;
}

// A company's name as people say it: "NVIDIA Corporation" -> "NVIDIA", "Apple Inc." ->
// "Apple". Legal endings are dropped (repeatedly: "Alphabet Inc. Class A" keeps its class).
static String companyName(String n) {
  n.trim();
  static const char* const ENDINGS[] = {", Inc.", " Inc.", ", Inc", " Inc", " Incorporated", " Corporation",
                                        " Corp.", " Corp", ", Ltd.", " Ltd.", " Ltd", " Limited", " plc", " PLC",
                                        " N.V.", " S.A.", " SE", " AG", " Co., Ltd.", ","};
  for (bool again = true; again;) {
    again = false;
    for (const char* e : ENDINGS) {
      if (n.length() > strlen(e) + 1 && n.endsWith(e)) { n.remove(n.length() - strlen(e)); n.trim(); again = true; }
    }
  }
  n.replace("&amp;", "&");
  return n;
}

static bool fetchYahoo(const String& symbol, StockQuote& q) {
  JsonDocument filter;
  JsonObject meta = filter["chart"]["result"][0]["meta"].to<JsonObject>();
  meta["regularMarketPrice"] = true;
  meta["chartPreviousClose"] = true;
  meta["shortName"] = true;
  meta["longName"] = true;
  meta["currentTradingPeriod"]["regular"]["start"] = true;
  meta["currentTradingPeriod"]["regular"]["end"] = true;
  meta["currentTradingPeriod"]["pre"]["start"] = true;
  meta["currentTradingPeriod"]["post"]["end"] = true;
  // 5-minute prices for the sparkline (the same request, just a finer interval).
  filter["chart"]["result"][0]["timestamp"] = true;
  filter["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;

  JsonDocument doc;
  String url = "https://query1.finance.yahoo.com/v8/finance/chart/" + urlEncode(symbol) + "?range=1d&interval=5m";
  bool extended = settings.extendedHours;
  if (extended) url += "&includePrePost=true";  // pre-market and after-hours prices too
  if (!httpGetJson(url, doc, filter)) return false;

  JsonObject m = doc["chart"]["result"][0]["meta"];
  if (!m["regularMarketPrice"].is<float>()) return false;
  float price = m["regularMarketPrice"];
  float prev = m["chartPreviousClose"] | price;
  long openAt = m["currentTradingPeriod"]["regular"]["start"] | 0L;
  long closeAt = m["currentTradingPeriod"]["regular"]["end"] | 0L;
  long preAt = m["currentTradingPeriod"]["pre"]["start"] | 0L;
  long postEnd = m["currentTradingPeriod"]["post"]["end"] | 0L;
  if (!extended || preAt <= 0 || preAt > openAt || postEnd < closeAt) preAt = openAt, postEnd = closeAt;
  time_t now = time(nullptr);

  q.marketOpen = now >= openAt && now < closeAt;
  bool preMarket = extended && now >= preAt && now < openAt;
  JsonObjectConst result = doc["chart"]["result"][0];
  bool latestExt;
  int latest = fillSpark(result, preAt, postEnd, openAt, closeAt, preMarket, q, &latestExt);
  // Outside the regular session the latest price is pre-market's or after-hours' if there is
  // one (an index has none: it doesn't trade then), and only a symbol trading now counts as
  // live (extendedOpen): an index stays closed.
  if (extended && latest >= 0 && !q.marketOpen && latestExt)
    price = result["indicators"]["quote"][0]["close"][latest].as<float>();
  q.extendedOpen = extended && !q.marketOpen && now >= preAt && now < postEnd && latestExt;
  q.openAt = openAt;
  q.preAt = preAt;
  q.price = price;
  q.change = price - prev;
  q.changePct = prev ? (q.change / prev) * 100 : 0;
  q.ok = true;
  String name = m["longName"] | "";
  if (name.isEmpty()) name = m["shortName"] | "";
  q.name = companyName(name);
  return true;
}

static bool fetchFinnhub(const String& symbol, const String& key, StockQuote& q) {
  if (key.isEmpty() || symbol.startsWith("^")) return false;
  JsonDocument filter;
  filter["c"] = true;
  filter["d"] = true;
  filter["dp"] = true;
  filter["t"] = true;

  JsonDocument doc;
  String url = "https://finnhub.io/api/v1/quote?symbol=" + urlEncode(symbol) + "&token=" + key;
  if (!httpGetJson(url, doc, filter)) return false;
  if (!doc["c"].is<float>() || doc["c"].as<float>() == 0) return false;  // unknown symbol

  q.price = doc["c"];
  q.change = doc["d"] | 0.0f;
  q.changePct = doc["dp"] | 0.0f;
  long t = doc["t"] | 0L;
  q.marketOpen = time(nullptr) - t < 15 * 60;  // Finnhub doesn't say; recent trade = open
  q.ok = true;
  return true;
}

bool fetchQuote(const String& symbol, const String& finnhubKey, StockQuote& out) {
  if (fetchYahoo(symbol, out)) return true;
  return fetchFinnhub(symbol, finnhubKey, out);
}
