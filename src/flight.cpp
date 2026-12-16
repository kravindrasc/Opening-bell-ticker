#include "flight.h"
#include "data.h"
#include "http_util.h"
#include "worldtime.h"  // posixOffset
#include "tzrules.h"
#include "airports.h"
#include <ArduinoJson.h>
#include <LittleFS.h>

FlightInfo flight;
static String apiKey;            // never leaves the ticker except in requests to Aviationstack
static int callsMonth = 0;       // the month `flight.calls` counts (year * 100 + month, UTC)
static String fromTz, toTz;      // the airports' time zones (where to draw one not in airports.h)
static volatile bool checkNow = false;
static const char* FLIGHT_PATH = "/flight.json";
static const int MONTHLY_LIMIT = 100;  // Aviationstack's free plan

// ---------- saved state ----------
static void save() {  // (call with the lock held)
  JsonDocument d;
  d["key"] = apiKey;
  d["number"] = flight.number;
  d["calls"] = flight.calls;
  d["month"] = callsMonth;
  d["phase"] = (int)flight.phase;
  d["label"] = flight.label;
  d["from"] = flight.from;
  d["to"] = flight.to;
  d["fromTz"] = fromTz;
  d["toTz"] = toTz;
  d["dep"] = (long long)flight.depUtc;
  d["arr"] = (long long)flight.arrUtc;
  d["departed"] = flight.departed;
  d["delay"] = flight.delayMin;
  d["message"] = flight.message;
  d["checked"] = (long long)flight.checkedAt;
  d["next"] = (long long)flight.nextCheckAt;
  File f = LittleFS.open(FLIGHT_PATH, "w");
  if (!f) return;
  serializeJson(d, f);
  f.close();
}

// Where an airport goes on the globe: its own position if it's in airports.h, else its time
// zone's main city (tzrules.h). False if neither is known.
static const TzRule* tzRuleFind(const String& name) {
  int lo = 0, hi = TZ_RULE_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(TZ_RULES[mid].name, name.c_str());
    if (c == 0) return &TZ_RULES[mid];
    if (c < 0) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}
static bool airportPos(const String& iata, const String& tz, float& lat, float& lon) {
  int lo = 0, hi = AIRPORT_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    int c = strcmp(AIRPORTS[mid].iata, iata.c_str());
    if (c == 0) { lat = AIRPORTS[mid].lat; lon = AIRPORTS[mid].lon; return true; }
    if (c < 0) lo = mid + 1; else hi = mid - 1;
  }
  const TzRule* r = tzRuleFind(tz);
  if (r && !isnan(r->lat)) { lat = r->lat; lon = r->lon; return true; }
  return false;
}
void flightLoad() {
  if (!LittleFS.begin(true)) return;
  File f = LittleFS.open(FLIGHT_PATH, "r");
  if (!f) return;
  JsonDocument d;
  if (deserializeJson(d, f)) { f.close(); return; }
  f.close();
  lockData();
  apiKey = d["key"] | "";
  flight.number = d["number"] | "";
  flight.calls = d["calls"] | 0;
  callsMonth = d["month"] | 0;
  flight.phase = flight.number.isEmpty() ? FlightPhase::None : (FlightPhase)(int)(d["phase"] | 1);
  flight.label = d["label"] | "";
  flight.from = d["from"] | "";
  flight.to = d["to"] | "";
  flight.depUtc = (time_t)(d["dep"] | 0LL);
  flight.arrUtc = (time_t)(d["arr"] | 0LL);
  flight.departed = d["departed"] | false;
  flight.delayMin = d["delay"] | 0;
  flight.message = d["message"] | "";
  flight.checkedAt = (time_t)(d["checked"] | 0LL);
  flight.nextCheckAt = (time_t)(d["next"] | 0LL);
  fromTz = d["fromTz"] | "";
  toTz = d["toTz"] | "";
  float la, lo;  // (the file keeps the codes and zones: the positions come from the tables)
  if (airportPos(flight.from, fromTz, la, lo)) { flight.fromLat = la; flight.fromLon = lo; }
  if (airportPos(flight.to, toTz, la, lo)) { flight.toLat = la; flight.toLon = lo; }
  unlockData();
}

bool flightHasKey() {
  lockData();
  bool has = !apiKey.isEmpty();
  unlockData();
  return has;
}

void flightSetKey(const String& key) {
  lockData();
  apiKey = key;
  apiKey.trim();
  if (!flight.number.isEmpty() && flight.phase == FlightPhase::Looking) checkNow = true;
  save();
  unlockData();
}

void flightTrack(const String& number) {
  String n;
  for (char c : number) if (isalnum((unsigned char)c)) n += (char)toupper((unsigned char)c);
  lockData();
  int calls = flight.calls;
  flight = FlightInfo();
  flight.calls = calls;
  flight.number = n;
  flight.phase = n.isEmpty() ? FlightPhase::None : FlightPhase::Looking;
  flight.message = n.isEmpty() ? "" : "Looking it up…";
  save();
  unlockData();
  checkNow = !n.isEmpty();
}

// ---------- times ----------
// Days since 1970-01-01 for a calendar date (proleptic Gregorian).
static long daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}
// "2026-12-16T15:30:00+00:00" in the airport's own time zone (Aviationstack gives local times,
// though it labels them +00:00) -> UTC. 0 if missing or unreadable.
static time_t localToUtc(const char* s, const TzRule* zone) {
  if (!s || strlen(s) < 16) return 0;
  int Y, M, D, h, m, sec = 0;
  if (sscanf(s, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &sec) < 5) return 0;
  time_t local = (time_t)(daysFromCivil(Y, M, D) * 86400LL + h * 3600 + m * 60 + sec);
  if (!zone) return local;  // (unknown zone: taken as UTC)
  long off = posixOffset(zone->posix, local);  // a first guess (it's local, not UTC)...
  off = posixOffset(zone->posix, local - off);  // ...then the offset at the real moment
  return local - off;
}

// ---------- checking ----------
static int monthKey(time_t t) {
  struct tm tm;
  gmtime_r(&t, &tm);
  return (tm.tm_year + 1900) * 100 + tm.tm_mon + 1;
}

// When to check next, by where the flight is (seconds from now), slowed as the month's
// requests run low. 0 = no more checks.
static long nextCheck(const FlightInfo& f, time_t now) {
  long s;
  switch (f.phase) {
    case FlightPhase::Landed:
    case FlightPhase::Cancelled:
    case FlightPhase::Diverted:
      return 0;
    case FlightPhase::Looking:
      s = 3 * 3600;  // not listed yet (Aviationstack lists a flight on its day), or a failed check
      break;
    case FlightPhase::Scheduled: {
      long d = (long)(f.depUtc - now);
      if (d > 3 * 3600) s = d - 2 * 3600;      // two hours before it leaves
      else if (d > 50 * 60) s = d - 30 * 60;   // half an hour before
      else s = 15 * 60;                        // around departure, until it's in the air
      break;
    }
    default: {  // in the air
      long a = (long)(f.arrUtc - now);
      if (a > 75 * 60) s = min(30L * 60, a - 60 * 60);
      else if (a > 25 * 60) s = 15 * 60;
      else if (a > -30 * 60) s = 8 * 60;
      else s = 15 * 60;  // overdue: Aviationstack can be slow to say it landed
      break;
    }
  }
  if (f.calls >= MONTHLY_LIMIT - 15) s = max(s * 2, 60L * 60);
  return max(s, 5L * 60);
}

static FlightPhase phaseOf(const char* status) {
  String s = status ? status : "";
  if (s == "active" || s == "incident") return FlightPhase::EnRoute;
  if (s == "landed") return FlightPhase::Landed;
  if (s == "cancelled") return FlightPhase::Cancelled;
  if (s == "diverted") return FlightPhase::Diverted;
  return FlightPhase::Scheduled;
}

// One check. Returns false if it failed (the message says why).
static bool check(const String& number, const String& key) {
  bool icao = number.length() > 3 && isalpha((unsigned char)number[0]) && isalpha((unsigned char)number[1]) &&
              isalpha((unsigned char)number[2]);
  String url = "https://api.aviationstack.com/v1/flights?access_key=" + key + (icao ? "&flight_icao=" : "&flight_iata=") + number;
  JsonDocument filter;
  JsonObject e = filter["data"].add<JsonObject>();
  e["flight_status"] = true;
  for (const char* side : {"departure", "arrival"})
    for (const char* k : {"iata", "timezone", "scheduled", "estimated", "actual", "delay"}) e[side][k] = true;
  e["airline"]["iata"] = true;
  e["flight"]["number"] = true;
  e["flight"]["iata"] = true;
  filter["error"]["code"] = true;
  JsonDocument doc;
  int status = 0;
  bool ok = httpGetJson(url, doc, filter, &status);
  time_t now = time(nullptr);

  lockData();
  flight.checkedAt = now;
  if (!ok) {
    flight.message = status == 401 ? "Aviationstack didn't accept the API key"
                   : status == 429 ? "This month's Aviationstack requests are used up"
                   : status == 403 ? "Aviationstack's plan doesn't allow this lookup"
                   : "Couldn't reach Aviationstack (" + String(status) + ")";
    if (flight.phase == FlightPhase::None) flight.phase = FlightPhase::Looking;
    unlockData();
    return false;
  }
  if (!doc["error"].isNull()) {  // (Aviationstack can answer an error with a 200)
    String code = doc["error"]["code"] | "";
    flight.message = code == "invalid_access_key" || code == "missing_access_key" ? "Aviationstack didn't accept the API key"
                   : code == "usage_limit_reached" ? "This month's Aviationstack requests are used up"
                   : code == "function_access_restricted" ? "Aviationstack's plan doesn't allow this lookup"
                   : "Aviationstack said: " + code;
    if (flight.phase == FlightPhase::None) flight.phase = FlightPhase::Looking;
    unlockData();
    return false;
  }
  if (monthKey(now) != callsMonth) { callsMonth = monthKey(now); flight.calls = 0; }
  flight.calls++;  // (only answered requests count against the allowance)

  // The flight's listings (Aviationstack may list several days): the one still to come or under
  // way, earliest first; failing that, the last to land.
  JsonVariantConst best;
  time_t bestDep = 0, bestArr = 0, lastArr = 0;
  JsonVariantConst last;
  for (JsonVariantConst f : doc["data"].as<JsonArrayConst>()) {
    const TzRule* dz = tzRuleFind(f["departure"]["timezone"] | "");
    const TzRule* az = tzRuleFind(f["arrival"]["timezone"] | "");
    auto pick = [&](JsonVariantConst side, const TzRule* z) {
      for (const char* k : {"actual", "estimated", "scheduled"}) {
        time_t t = localToUtc(side[k] | (const char*)nullptr, z);
        if (t) return t;
      }
      return (time_t)0;
    };
    time_t dep = pick(f["departure"], dz), arr = pick(f["arrival"], az);
    if (!dep || !arr) continue;
    FlightPhase p = phaseOf(f["flight_status"]);
    bool over = (p == FlightPhase::Landed || p == FlightPhase::Cancelled || p == FlightPhase::Diverted) && arr + 3600 < now;
    if (!over && (!bestDep || dep < bestDep)) { best = f; bestDep = dep; bestArr = arr; }
    if (arr > lastArr) { last = f; lastArr = arr; }
  }
  if (best.isNull() && !last.isNull()) {
    best = last;
    const TzRule* dz = tzRuleFind(last["departure"]["timezone"] | "");
    bestDep = localToUtc(last["departure"]["actual"] | (last["departure"]["estimated"] | (last["departure"]["scheduled"] | "")), dz);
    bestArr = lastArr;
  }
  if (best.isNull()) {
    flight.phase = FlightPhase::Looking;
    flight.message = "Not listed yet: Aviationstack lists a flight on the day it flies";
    unlockData();
    return true;
  }
  flight.phase = phaseOf(best["flight_status"]);
  flight.from = best["departure"]["iata"] | "";
  flight.to = best["arrival"]["iata"] | "";
  flight.depUtc = bestDep;
  flight.arrUtc = bestArr;
  flight.departed = !best["departure"]["actual"].isNull() || flight.phase == FlightPhase::EnRoute || flight.phase == FlightPhase::Landed;
  flight.delayMin = best["arrival"]["delay"] | (best["departure"]["delay"] | 0);
  String air = best["airline"]["iata"] | "", num = best["flight"]["number"] | "";
  flight.label = air.length() && num.length() ? air + " " + num : flight.number;
  fromTz = best["departure"]["timezone"] | "";
  toTz = best["arrival"]["timezone"] | "";
  float la, lo;
  flight.fromLat = flight.fromLon = flight.toLat = flight.toLon = NAN;
  if (airportPos(flight.from, fromTz, la, lo)) { flight.fromLat = la; flight.fromLon = lo; }
  if (airportPos(flight.to, toTz, la, lo)) { flight.toLat = la; flight.toLon = lo; }
  flight.message = isnan(flight.fromLat) || isnan(flight.toLat) ? "Found, but one of its airports isn't on the map" : "";
  unlockData();
  return true;
}

uint32_t refreshFlight() {
  time_t now = time(nullptr);
  if (now < 1700000000) return 5000;  // (no clock yet)
  lockData();
  String number = flight.number, key = apiKey;
  FlightPhase phase = flight.phase;
  // Forget it an hour after it lands (or would have, cancelled); and one that's long overdue
  // with no word, six hours after it was due.
  bool done = (phase == FlightPhase::Landed || phase == FlightPhase::Cancelled || phase == FlightPhase::Diverted)
                  ? flight.arrUtc && now > flight.arrUtc + 3600
                  : flight.arrUtc && now > flight.arrUtc + 6 * 3600;
  if (!number.isEmpty() && done) {
    int calls = flight.calls;
    flight = FlightInfo();
    flight.calls = calls;
    save();
    unlockData();
    dataStore.version++;
    return 60 * 1000;
  }
  // In the air but overdue with no word for three hours: take it as landed.
  if (phase == FlightPhase::EnRoute && flight.arrUtc && now > flight.arrUtc + 3 * 3600) flight.phase = FlightPhase::Landed;
  if (monthKey(now) != callsMonth) { callsMonth = monthKey(now); flight.calls = 0; }
  bool due = checkNow || (flight.nextCheckAt && now >= flight.nextCheckAt);
  bool spent = flight.calls >= MONTHLY_LIMIT;
  unlockData();
  if (number.isEmpty() || key.isEmpty() || !due) return 30 * 1000;
  if (spent) {
    lockData();
    flight.message = "This month's 100 Aviationstack requests are used up";
    flight.nextCheckAt = now + 6 * 3600;
    save();
    unlockData();
    return 30 * 1000;
  }
  checkNow = false;
  bool ok = check(number, key);
  lockData();
  long s = ok ? nextCheck(flight, now) : 30 * 60;
  flight.nextCheckAt = s ? now + s : 0;
  save();
  dataStore.version++;
  unlockData();
  return 30 * 1000;
}

bool flightShown(const FlightInfo& f) {
  return f.phase != FlightPhase::None && f.phase != FlightPhase::Looking && !isnan(f.fromLat) && !isnan(f.toLat) &&
         f.depUtc && f.arrUtc;
}

float flightProgress(const FlightInfo& f, time_t now) {
  if (f.phase == FlightPhase::Landed) return 1;
  if (f.phase == FlightPhase::Cancelled || !f.depUtc || f.arrUtc <= f.depUtc || now <= f.depUtc) return 0;
  return constrain((float)(now - f.depUtc) / (float)(f.arrUtc - f.depUtc), 0.0f, 0.999f);
}
