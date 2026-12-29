#include "settings.h"
#include "worldtime.h"
#include <LittleFS.h>

Settings settings;

static const char* CONFIG_PATH = "/config.json";

const char* leaguePath(const String& league) {
  if (league == "nfl") return "football/nfl";
  if (league == "college-football") return "football/college-football";
  if (league == "mlb") return "baseball/mlb";
  if (league == "nba") return "basketball/nba";
  if (league == "nhl") return "hockey/nhl";
  return nullptr;
}

void settingsDefaults(Settings& s) {
  s = Settings();
  s.stocks = {{"^GSPC", "S&P500", false}, {"^DJI", "DOW", false}, {"^IXIC", "NASDAQ", false}, {"AAPL", "", false}, {"MSFT", "", false}};
  s.teams = {{"nfl", "17", "NE", "New England Patriots"}, {"mlb", "2", "BOS", "Boston Red Sox"}};
}

// "#RRGGBB" (or "RRGGBB") into `out`; anything else leaves it unchanged.
static void parseHexColor(JsonVariantConst v, uint32_t& out) {
  if (!v.is<const char*>()) return;
  const char* c = v.as<const char*>();
  if (*c == '#') c++;
  char* end;
  unsigned long n = strtoul(c, &end, 16);
  if (end - c == 6 && *end == 0) out = n;
}

void settingsToJson(const Settings& s, JsonDocument& doc) {
  doc["stocksEnabled"] = s.stocksEnabled;
  doc["sparkline"] = s.sparkline;
  doc["changeSwap"] = s.changeSwap;
  doc["stockNames"] = s.stockNames;
  doc["indexStyle"] = s.indexStyle;
  doc["stockLayout"] = s.stockLayout;
  doc["extendedHours"] = s.extendedHours;
  doc["teamNames"] = s.teamNames;
  doc["sportsEnabled"] = s.sportsEnabled;
  JsonArray order = doc["screenOrder"].to<JsonArray>();
  for (auto& k : s.screenOrder) order.add(k);
  doc["clockEnabled"] = s.clockEnabled;
  doc["marketsEnabled"] = s.marketsEnabled;
  doc["marketsWhenUsClosed"] = s.marketsWhenUsClosed;
  doc["marketsStyle"] = s.marketsStyle;
  doc["globeOutline"] = s.globeOutline;
  char landHex[8], seaHex[8];
  snprintf(landHex, sizeof(landHex), "#%06X", (unsigned)(s.globeLand & 0xFFFFFF));
  snprintf(seaHex, sizeof(seaHex), "#%06X", (unsigned)(s.globeSea & 0xFFFFFF));
  doc["globeLand"] = landHex;
  doc["globeLandLevel"] = s.globeLandLevel;
  doc["globeSea"] = seaHex;
  doc["globeSeaLevel"] = s.globeSeaLevel;
  doc["globeClosed"] = s.globeClosed;
  doc["globeMarkets"] = s.globeMarkets;
  doc["worldTimeEnabled"] = s.worldTimeEnabled;
  doc["worldTimeStyle"] = s.worldTimeStyle;
  JsonArray zones = doc["worldZones"].to<JsonArray>();
  for (auto& z : s.worldZones) {
    JsonObject o = zones.add<JsonObject>();
    o["zone"] = z.zone;
    o["label"] = z.label;
    if (!z.city.isEmpty()) {
      o["city"] = z.city;
      o["lat"] = z.lat;
      o["lon"] = z.lon;
    }
  }
  doc["moversEnabled"] = s.moversEnabled;
  doc["moversStyle"] = s.moversStyle;
  doc["moversCount"] = s.moversCount;
  doc["weatherEnabled"] = s.weatherEnabled;
  doc["weatherPlace"] = s.weatherPlace;
  if (!isnan(s.weatherLat) && !isnan(s.weatherLon)) {
    doc["weatherLat"] = s.weatherLat;
    doc["weatherLon"] = s.weatherLon;
  }
  doc["weatherCelsius"] = s.weatherCelsius;
  doc["weatherHours"] = s.weatherHours;
  doc["weatherDays"] = s.weatherDays;
  JsonArray stocks = doc["stocks"].to<JsonArray>();
  for (auto& st : s.stocks) {
    JsonObject o = stocks.add<JsonObject>();
    o["symbol"] = st.symbol;
    o["label"] = st.label;
    if (st.always) o["always"] = true;
  }
  doc["stockShow"] = s.stockRule.show;
  doc["stockMinMove"] = s.stockRule.minMove;
  doc["stockDirection"] = s.stockRule.direction;
  doc["stockTop"] = s.stockRule.top;
  doc["stockBatch"] = s.stockRule.batch;
  JsonArray teams = doc["teams"].to<JsonArray>();
  for (auto& t : s.teams) {
    JsonObject o = teams.add<JsonObject>();
    o["league"] = t.league;
    o["id"] = t.id;
    o["abbr"] = t.abbr;
    o["name"] = t.name;
  }
  doc["brightness"] = s.brightness;
  doc["rotateSeconds"] = s.rotateSeconds;
  doc["scrollEnabled"] = s.scrollEnabled;
  doc["scrollSpeed"] = s.scrollSpeed;
  doc["celebrate"] = s.celebrate;
  doc["boldText"] = s.boldText;
  doc["focusLive"] = s.focusLive;
  doc["gamesBefore"] = s.gamesBefore;
  doc["gamesAfter"] = s.gamesAfter;
  doc["nightEnabled"] = s.nightEnabled;
  doc["nightStart"] = s.nightStart;
  doc["nightEnd"] = s.nightEnd;
  doc["nightBrightness"] = s.nightBrightness;
  doc["tz"] = s.tz;
  doc["hostname"] = s.hostname;
  char hex[8];
  snprintf(hex, sizeof(hex), "#%06X", (unsigned)(s.clockColor & 0xFFFFFF));
  doc["clockColor"] = hex;
  doc["clockColorOn"] = s.clockColorOn;
  snprintf(hex, sizeof(hex), "#%06X", (unsigned)(s.textColor & 0xFFFFFF));
  doc["textColor"] = hex;
  doc["textColorOn"] = s.textColorOn;
  doc["bootMessage"] = s.bootMessage;
  doc["finnhubKey"] = s.finnhubKey;
  doc["autoUpdate"] = s.autoUpdate;
  doc["updateRepo"] = s.updateRepo;
  doc["updateFrom"] = s.updateFrom;
}

bool settingsFromJson(Settings& s, JsonVariantConst in) {
  if (!in.is<JsonObjectConst>()) return false;

  if (in["stocksEnabled"].is<bool>()) s.stocksEnabled = in["stocksEnabled"];
  if (in["sparkline"].is<bool>()) s.sparkline = in["sparkline"];
  if (in["changeSwap"].is<bool>()) s.changeSwap = in["changeSwap"];
  if (in["stockNames"].is<bool>()) s.stockNames = in["stockNames"];
  if (in["indexStyle"].is<int>()) s.indexStyle = constrain(in["indexStyle"].as<int>(), 0, 1);
  if (in["extendedHours"].is<bool>()) s.extendedHours = in["extendedHours"];
  if (in["stockLayout"].is<int>()) s.stockLayout = constrain(in["stockLayout"].as<int>(), 0, 1);
  if (in["teamNames"].is<bool>()) s.teamNames = in["teamNames"];
  if (in["sportsEnabled"].is<bool>()) s.sportsEnabled = in["sportsEnabled"];
  if (in["screenOrder"].is<JsonArrayConst>()) {
    // Keep the known kinds in the order given (once each), then add any that were left out.
    std::vector<String> order;
    auto known = [](const String& k) { for (auto* x : SCREEN_KINDS) if (k == x) return true; return false; };
    auto has = [&](const String& k) { for (auto& x : order) if (x == k) return true; return false; };
    for (JsonVariantConst v : in["screenOrder"].as<JsonArrayConst>()) {
      String k = v | "";
      if (known(k) && !has(k)) order.push_back(k);
    }
    // A kind that's new since the order was saved goes after the kind it follows by default.
    for (size_t i = 0; i < sizeof(SCREEN_KINDS) / sizeof(SCREEN_KINDS[0]); i++) {
      if (has(SCREEN_KINDS[i])) continue;
      auto at = order.end();
      if (i > 0) for (auto it = order.begin(); it != order.end(); ++it) if (*it == SCREEN_KINDS[i - 1]) at = it + 1;
      order.insert(at, SCREEN_KINDS[i]);
    }
    s.screenOrder = order;
  }
  if (in["clockEnabled"].is<bool>()) s.clockEnabled = in["clockEnabled"];
  if (in["marketsEnabled"].is<bool>()) s.marketsEnabled = in["marketsEnabled"];
  if (in["marketsWhenUsClosed"].is<bool>()) s.marketsWhenUsClosed = in["marketsWhenUsClosed"];
  if (in["marketsStyle"].is<int>()) s.marketsStyle = constrain(in["marketsStyle"].as<int>(), 0, 1);
  if (in["globeOutline"].is<bool>()) s.globeOutline = in["globeOutline"];
  parseHexColor(in["globeLand"], s.globeLand);
  parseHexColor(in["globeSea"], s.globeSea);
  if (in["globeLandLevel"].is<int>()) s.globeLandLevel = constrain(in["globeLandLevel"].as<int>(), 0, 100);
  if (in["globeSeaLevel"].is<int>()) s.globeSeaLevel = constrain(in["globeSeaLevel"].as<int>(), 0, 100);
  if (in["globeClosed"].is<int>()) s.globeClosed = constrain(in["globeClosed"].as<int>(), 0, 1);
  if (in["worldTimeEnabled"].is<bool>()) s.worldTimeEnabled = in["worldTimeEnabled"];
  if (in["worldTimeStyle"].is<int>()) s.worldTimeStyle = constrain(in["worldTimeStyle"].as<int>(), 0, 1);
  if (in["worldZones"].is<JsonArrayConst>()) {
    s.worldZones.clear();
    for (JsonObjectConst o : in["worldZones"].as<JsonArrayConst>()) {
      int i = worldZoneIndex(o["zone"] | "");
      if (i < 0 || (int)s.worldZones.size() >= WORLD_TIME_MAX) continue;
      String label = o["label"] | "";
      label.trim();
      label.toUpperCase();
      WorldTimeItem item{WORLD_ZONES[i].id, label};
      String city = o["city"] | "";
      city.trim();
      float lat = o["lat"] | NAN, lon = o["lon"] | NAN;
      if (!city.isEmpty() && lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) {
        item.city = city.substring(0, 60);
        item.lat = lat;
        item.lon = lon;
      }
      s.worldZones.push_back(item);
    }
  }
  if (in["globeMarkets"].is<int>()) {
    int m = in["globeMarkets"].as<int>() & 0x3F;
    if (m) s.globeMarkets = m;  // at least one exchange
  }
  if (in["moversEnabled"].is<bool>()) s.moversEnabled = in["moversEnabled"];
  if (in["moversStyle"].is<int>()) s.moversStyle = constrain(in["moversStyle"].as<int>(), 0, 1);
  if (in["moversCount"].is<int>()) s.moversCount = constrain(in["moversCount"].as<int>(), 4, 20);
  if (in["weatherEnabled"].is<bool>()) s.weatherEnabled = in["weatherEnabled"];
  if (in["weatherPlace"].is<const char*>()) s.weatherPlace = in["weatherPlace"].as<const char*>();
  // A location is set as a pair; null (or anything out of range) clears it.
  if (in["weatherLat"].is<float>() && in["weatherLon"].is<float>() &&
      fabsf(in["weatherLat"].as<float>()) <= 90 && fabsf(in["weatherLon"].as<float>()) <= 180) {
    s.weatherLat = in["weatherLat"];
    s.weatherLon = in["weatherLon"];
  } else if (in["weatherLat"].isNull() && in.containsKey("weatherLat")) {
    s.weatherLat = s.weatherLon = NAN;
    s.weatherPlace = "";
  }
  if (in["weatherCelsius"].is<bool>()) s.weatherCelsius = in["weatherCelsius"];
  if (in["weatherHours"].is<bool>()) s.weatherHours = in["weatherHours"];
  if (in["weatherDays"].is<bool>()) s.weatherDays = in["weatherDays"];

  if (in["stocks"].is<JsonArrayConst>()) {
    s.stocks.clear();
    for (JsonObjectConst o : in["stocks"].as<JsonArrayConst>()) {
      String sym = o["symbol"] | "";
      sym.trim();
      sym.toUpperCase();
      if (sym.isEmpty() || (int)s.stocks.size() >= MAX_STOCKS) continue;
      bool have = false;
      for (auto& x : s.stocks) have |= x.symbol == sym;
      if (have) continue;
      String label = o["label"] | "";
      label.trim();
      s.stocks.push_back({sym, label, o["always"] | false});
    }
  }
  if (in["stockShow"].is<int>()) s.stockRule.show = constrain(in["stockShow"].as<int>(), 0, 2);
  if (in["stockMinMove"].is<float>()) s.stockRule.minMove = constrain(in["stockMinMove"].as<float>(), 0.1f, 50.0f);
  if (in["stockDirection"].is<int>()) s.stockRule.direction = constrain(in["stockDirection"].as<int>(), 0, 2);
  if (in["stockTop"].is<int>()) s.stockRule.top = constrain(in["stockTop"].as<int>(), 1, MAX_STOCKS);
  if (in["stockBatch"].is<int>()) s.stockRule.batch = constrain(in["stockBatch"].as<int>(), 0, MAX_STOCKS);

  if (in["teams"].is<JsonArrayConst>()) {
    s.teams.clear();
    for (JsonObjectConst o : in["teams"].as<JsonArrayConst>()) {
      TeamItem t{o["league"] | "", o["id"] | "", o["abbr"] | "", o["name"] | ""};
      if (!leaguePath(t.league) || t.id.isEmpty() || s.teams.size() >= 20) continue;
      s.teams.push_back(t);
    }
  }

  if (in["brightness"].is<int>()) s.brightness = constrain(in["brightness"].as<int>(), 0, 255);
  if (in["rotateSeconds"].is<int>()) s.rotateSeconds = constrain(in["rotateSeconds"].as<int>(), 2, 120);
  if (in["scrollEnabled"].is<bool>()) s.scrollEnabled = in["scrollEnabled"];
  if (in["scrollSpeed"].is<int>()) s.scrollSpeed = constrain(in["scrollSpeed"].as<int>(), 10, 200);
  if (in["focusLive"].is<bool>()) s.focusLive = in["focusLive"];
  if (in["gamesBefore"].is<int>()) s.gamesBefore = constrain(in["gamesBefore"].as<int>(), 12, 72);
  if (in["gamesAfter"].is<int>()) s.gamesAfter = constrain(in["gamesAfter"].as<int>(), 12, 72);
  if (in["celebrate"].is<bool>()) s.celebrate = in["celebrate"];
  if (in["boldText"].is<int>()) s.boldText = constrain(in["boldText"].as<int>(), 0, 2);
  if (in["nightEnabled"].is<bool>()) s.nightEnabled = in["nightEnabled"];
  if (in["nightStart"].is<int>()) s.nightStart = constrain(in["nightStart"].as<int>(), 0, 23);
  if (in["nightEnd"].is<int>()) s.nightEnd = constrain(in["nightEnd"].as<int>(), 0, 23);
  if (in["nightBrightness"].is<int>()) s.nightBrightness = constrain(in["nightBrightness"].as<int>(), 0, 255);
  if (in["tz"].is<const char*>() && strlen(in["tz"]) > 0) s.tz = in["tz"].as<const char*>();
  if (in["hostname"].is<const char*>() && strlen(in["hostname"]) > 0) s.hostname = in["hostname"].as<const char*>();
  if (in["clockColorOn"].is<bool>()) s.clockColorOn = in["clockColorOn"];
  if (in["clockColor"].is<const char*>()) {  // "#RRGGBB"
    const char* c = in["clockColor"];
    if (*c == '#') c++;
    char* end;
    unsigned long v = strtoul(c, &end, 16);
    if (end - c == 6 && *end == 0) s.clockColor = v;
  }
  if (in["textColorOn"].is<bool>()) s.textColorOn = in["textColorOn"];
  parseHexColor(in["textColor"], s.textColor);
  if (in["bootMessage"].is<const char*>()) {
    // Printable ASCII only (what the panel's fonts have), trimmed, up to 15 characters
    // (the most that fit across in the small font). Blank goes back to the default.
    String m;
    for (const char* c = in["bootMessage"]; *c; c++) if (*c >= 0x20 && *c <= 0x7e) m += *c;
    m.trim();
    if (m.length() > 15) { m.remove(15); m.trim(); }
    s.bootMessage = m.length() ? m : "TICKER";
  }
  if (in["finnhubKey"].is<const char*>()) s.finnhubKey = in["finnhubKey"].as<const char*>();
  if (in["autoUpdate"].is<bool>()) s.autoUpdate = in["autoUpdate"];
  if (in["updateRepo"].is<const char*>()) {  // blank = the original project; anything malformed is ignored
    String r = in["updateRepo"].as<const char*>();
    r.trim();
    if (r.startsWith("https://github.com/")) r = r.substring(19);
    while (r.endsWith("/")) r.remove(r.length() - 1);
    if (r.endsWith(".git")) r.remove(r.length() - 4);
    if (r.isEmpty()) s.updateRepo = OTA_DEFAULT_REPO;
    else if (otaValidRepo(r)) s.updateRepo = r;
  }
  if (in["updateFrom"].is<const char*>() && otaValidRepo(in["updateFrom"].as<const char*>())) s.updateFrom = in["updateFrom"].as<const char*>();
  return true;
}

bool loadSettings() {
  settingsDefaults(settings);
  if (!LittleFS.begin(true)) {
    Serial.println("[settings] LittleFS mount failed, using defaults");
    return false;
  }
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (!f) {
    Serial.println("[settings] no saved config, using defaults");
    return false;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    Serial.printf("[settings] bad config.json (%s), using defaults\n", err.c_str());
    return false;
  }
  settingsFromJson(settings, doc.as<JsonVariantConst>());
  return true;
}

bool saveSettings() {
  JsonDocument doc;
  settingsToJson(settings, doc);
  File f = LittleFS.open(CONFIG_PATH, "w");
  if (!f) return false;
  serializeJson(doc, f);
  f.close();
  return true;
}
