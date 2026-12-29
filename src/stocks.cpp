// Stock and index quotes.
// Primary: Yahoo Finance's spark endpoint (up to 20 symbols a request), then its chart endpoint
// for any it left out (no API key, both cover indices like ^GSPC).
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
  int i = -1;
  auto at = ts.begin();
  for (JsonVariantConst price : close) {  // (side by side: looking each up by index starts from the first every time)
    if (at == ts.end()) break;
    long t = *at | 0L;
    ++at;
    i++;
    if (!price.is<float>()) continue;  // Yahoo leaves gaps as null
    if (t < t0 || t > t1) continue;       // not this part of the day
    float v = price.as<float>();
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

// The parts of Yahoo's answer for a symbol that are used (the rest is skipped as it arrives).
static void quoteFilter(JsonVariant f) {
  JsonObject meta = f["meta"].to<JsonObject>();
  meta["regularMarketPrice"] = true;
  meta["chartPreviousClose"] = true;
  meta["shortName"] = true;
  meta["longName"] = true;
  meta["currentTradingPeriod"]["regular"]["start"] = true;
  meta["currentTradingPeriod"]["regular"]["end"] = true;
  meta["currentTradingPeriod"]["pre"]["start"] = true;
  meta["currentTradingPeriod"]["post"]["end"] = true;
  // 5-minute prices for the sparkline (the same request, just a finer interval).
  f["timestamp"] = true;
  f["indicators"]["quote"][0]["close"] = true;
}

// Reads one symbol's answer (the chart and spark endpoints use the same format).
static bool parseYahoo(JsonObjectConst result, bool extended, StockQuote& q) {
  JsonObjectConst m = result["meta"];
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

static String yahooOptions(bool extended) {
  String o = "range=1d&interval=5m";
  if (extended) o += "&includePrePost=true";  // pre-market and after-hours prices too
  return o;
}

static bool fetchYahoo(const String& symbol, StockQuote& q) {
  JsonDocument filter, doc;
  quoteFilter(filter["chart"]["result"][0].to<JsonVariant>());
  bool extended = settings.extendedHours;
  String url = "https://query1.finance.yahoo.com/v8/finance/chart/" + urlEncode(symbol) + "?" + yahooOptions(extended);
  if (!httpGetJson(url, doc, filter)) return false;
  return parseYahoo(doc["chart"]["result"][0], extended, q);
}

// Many symbols' prices take a lot of memory while they're read: use the big, slower PSRAM when
// the board has it (the small internal memory is needed for secure connections).
struct PsramAllocator : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return psramFound() ? ps_malloc(n) : malloc(n); }
  void deallocate(void* p) override { free(p); }
  void* reallocate(void* p, size_t n) override { return psramFound() ? ps_realloc(p, n) : realloc(p, n); }
};

#ifdef BOARD_HAS_PSRAM
static const size_t SPARK_SYMBOLS = 20;  // the most Yahoo takes in one request
#else
static const size_t SPARK_SYMBOLS = 4;
#endif

// Several symbols in one request, out[from..to). Sets got[] for those that came through (it
// leaves out ones it doesn't know, and answers in its own order). Returns the HTTP status.
static int fetchSpark(std::vector<StockQuote>& out, size_t from, size_t to, std::vector<bool>& got) {
  static PsramAllocator psram;
  JsonDocument filter, doc(&psram);
  JsonObject f = filter["spark"]["result"][0].to<JsonObject>();
  f["symbol"] = true;
  quoteFilter(f["response"][0].to<JsonVariant>());
  bool extended = settings.extendedHours;
  String url = "https://query1.finance.yahoo.com/v7/finance/spark?symbols=";
  for (size_t i = from; i < to; i++) url += (i > from ? "," : "") + urlEncode(out[i].symbol);
  int status = 0;
  if (!httpGetJson(url + "&" + yahooOptions(extended), doc, filter, &status)) return status;
  for (JsonObjectConst r : doc["spark"]["result"].as<JsonArrayConst>()) {
    const char* sym = r["symbol"] | "";
    for (size_t i = from; i < to; i++) {
      if (!got[i] && out[i].symbol.equalsIgnoreCase(sym)) { got[i] = parseYahoo(r["response"][0], extended, out[i]); break; }
    }
  }
  return status;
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

std::vector<bool> fetchQuotes(std::vector<StockQuote>& quotes, const String& finnhubKey) {
  std::vector<bool> got(quotes.size(), false);
  for (size_t from = 0; from < quotes.size(); from += SPARK_SYMBOLS) {
    size_t to = min(from + SPARK_SYMBOLS, quotes.size());
    int status = fetchSpark(quotes, from, to, got);
    if (status <= 0) continue;  // no connection: asking for each one would only take longer to fail
    // Any that didn't come through get a request of their own, then the backup source. (Not
    // from Yahoo when it's turning us away for asking too often.)
    for (size_t i = from; i < to; i++) {
      if (!got[i]) got[i] = (status != 429 && fetchYahoo(quotes[i].symbol, quotes[i])) || fetchFinnhub(quotes[i].symbol, finnhubKey, quotes[i]);
    }
  }
  return got;
}
