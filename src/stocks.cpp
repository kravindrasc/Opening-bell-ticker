// Stock and index quotes.
// Primary: Yahoo Finance chart endpoint (no API key, covers indices like ^GSPC).
// Fallback: Finnhub (needs a free API key; US stocks/ETFs only, no indices).
#include "data.h"
#include "http_util.h"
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
// progress fills from the left. Yahoo's session window normally contains the prices; if
// it doesn't (it has moved on to the next session), the window starts at the first price.
static void fillSpark(JsonObjectConst result, long openAt, long closeAt, StockQuote& q) {
  for (auto& v : q.spark) v = NAN;
  for (auto& v : q.trend) v = NAN;
  q.hasSpark = false;
  JsonArrayConst ts = result["timestamp"];
  JsonArrayConst close = result["indicators"]["quote"][0]["close"];
  if (ts.isNull() || close.isNull() || ts.size() == 0 || closeAt <= openAt) return;

  long first = ts[0] | 0L;
  long t0 = openAt, len = closeAt - openAt;
  if (first < openAt || first >= closeAt) t0 = first;
  for (size_t i = 0; i < ts.size() && i < close.size(); i++) {
    if (!close[i].is<float>()) continue;  // Yahoo leaves gaps as null
    long t = ts[i] | 0L;
    float v = close[i].as<float>();
    // The last price in a column wins. The closing price is stamped at the close itself.
    int col = (int)((int64_t)(t - t0) * StockQuote::SPARK_COLS / len);
    if (t == t0 + len) col = StockQuote::SPARK_COLS - 1;
    if (col >= 0 && col < StockQuote::SPARK_COLS) { q.spark[col] = v; q.hasSpark = true; }
    int tc = (int)((int64_t)(t - t0) * StockQuote::TREND_COLS / len);
    if (t == t0 + len) tc = StockQuote::TREND_COLS - 1;
    if (tc >= 0 && tc < StockQuote::TREND_COLS) q.trend[tc] = v;
  }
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
  // 5-minute prices for the sparkline (the same request, just a finer interval).
  filter["chart"]["result"][0]["timestamp"] = true;
  filter["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;

  JsonDocument doc;
  String url = "https://query1.finance.yahoo.com/v8/finance/chart/" + urlEncode(symbol) + "?range=1d&interval=5m";
  if (!httpGetJson(url, doc, filter)) return false;

  JsonObject m = doc["chart"]["result"][0]["meta"];
  if (!m["regularMarketPrice"].is<float>()) return false;
  float price = m["regularMarketPrice"];
  float prev = m["chartPreviousClose"] | price;
  long openAt = m["currentTradingPeriod"]["regular"]["start"] | 0L;
  long closeAt = m["currentTradingPeriod"]["regular"]["end"] | 0L;
  time_t now = time(nullptr);

  q.price = price;
  q.change = price - prev;
  q.changePct = prev ? (q.change / prev) * 100 : 0;
  q.marketOpen = now >= openAt && now < closeAt;
  q.ok = true;
  String name = m["longName"] | "";
  if (name.isEmpty()) name = m["shortName"] | "";
  q.name = companyName(name);
  fillSpark(doc["chart"]["result"][0], openAt, closeAt, q);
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
