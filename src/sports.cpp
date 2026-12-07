// Scores from ESPN's public site API (no key). Endpoints used:
//   /apis/site/v2/sports/{sport}/{league}/scoreboard   — today's/this week's games, live
//   /apis/site/v2/sports/{sport}/{league}/teams/{id}    — a team's next game (when not on the scoreboard)
// These are unofficial and could change; parsing is kept in this one file to make fixes easy.
#include "data.h"
#include "settings.h"
#include "http_util.h"

static const char* ESPN = "https://site.api.espn.com/apis/site/v2/sports/";

// "2026-11-29T18:00Z" -> UTC epoch
static time_t parseIsoUtc(const char* s) {
  int y, mo, d, h, mi;
  if (!s || sscanf(s, "%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) != 5) return 0;
  // days since 1970-01-01 (civil-from-days algorithm)
  y -= mo <= 2;
  int era = y / 400;
  int yoe = y - era * 400;
  int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = era * 146097L + doe - 719468L;
  return (time_t)(days * 86400L + h * 3600L + mi * 60L);
}

static Sport sportFor(const String& league) {
  if (league == "mlb") return Sport::Baseball;
  if (league == "nba") return Sport::Basketball;
  return Sport::Football;
}

static bool truthy(JsonVariantConst v) { return v.is<bool>() ? v.as<bool>() : !v.isNull(); }

static void readStatus(JsonVariantConst status, Game& g) {
  g.state = status["type"]["state"] | "";
  g.statusName = status["type"]["name"] | "";
  g.shortDetail = status["type"]["shortDetail"] | "";
  g.period = status["period"] | 0;
  g.clock = status["displayClock"] | "";
}

static void readCompetitor(JsonVariantConst c, TeamLine& t) {
  t.id = c["team"]["id"] | "";
  t.abbr = c["team"]["abbreviation"] | "";
  t.color = c["team"]["color"] | "";
  t.altColor = c["team"]["alternateColor"] | "";
  t.score = c["score"] | "";
  t.record = c["records"][0]["summary"] | "";
}

bool fetchScoreboard(const String& league, std::vector<Game>& out) {
  const char* path = leaguePath(league);
  if (!path) return false;

  JsonDocument filter;
  JsonObject ev = filter["events"][0].to<JsonObject>();
  ev["id"] = true;
  ev["date"] = true;
  JsonObject comp = ev["competitions"][0].to<JsonObject>();
  comp["status"]["displayClock"] = true;
  comp["status"]["period"] = true;
  comp["status"]["type"]["state"] = true;
  comp["status"]["type"]["name"] = true;
  comp["status"]["type"]["shortDetail"] = true;
  JsonObject cp = comp["competitors"][0].to<JsonObject>();
  cp["homeAway"] = true;
  cp["score"] = true;
  cp["team"]["id"] = true;
  cp["team"]["abbreviation"] = true;
  cp["team"]["color"] = true;
  cp["team"]["alternateColor"] = true;
  cp["records"][0]["summary"] = true;
  JsonObject sit = comp["situation"].to<JsonObject>();
  for (const char* k : {"shortDownDistanceText", "possessionText", "possession", "isRedZone",
                        "balls", "strikes", "outs", "onFirst", "onSecond", "onThird"}) {
    sit[k] = true;
  }
  comp["broadcasts"][0]["names"][0] = true;

  String url = String(ESPN) + path + "/scoreboard";
  // College: ask for every FBS game, not just ESPN's featured top-25 list.
  if (league == "college-football") url += "?groups=80&limit=300";

  JsonDocument doc;
  if (!httpGetJson(url, doc, filter)) return false;

  for (JsonObjectConst e : doc["events"].as<JsonArrayConst>()) {
    JsonObjectConst c = e["competitions"][0];
    Game g;
    g.eventId = e["id"] | "";
    g.league = league;
    g.sport = sportFor(league);
    g.start = parseIsoUtc(e["date"]);
    readStatus(c["status"], g);
    for (JsonObjectConst side : c["competitors"].as<JsonArrayConst>()) {
      String ha = side["homeAway"] | "";
      readCompetitor(side, ha == "home" ? g.home : g.away);
    }
    JsonObjectConst s = c["situation"];
    if (!s.isNull()) {
      g.downDistance = s["shortDownDistanceText"] | "";
      g.ballOn = s["possessionText"] | "";
      g.redZone = s["isRedZone"] | false;
      String poss = s["possession"] | "";
      g.away.hasBall = poss.length() && poss == g.away.id;
      g.home.hasBall = poss.length() && poss == g.home.id;
      g.balls = s["balls"] | 0;
      g.strikes = s["strikes"] | 0;
      g.outs = s["outs"] | 0;
      g.onFirst = truthy(s["onFirst"]);
      g.onSecond = truthy(s["onSecond"]);
      g.onThird = truthy(s["onThird"]);
    }
    g.broadcast = c["broadcasts"][0]["names"][0] | "";
    out.push_back(g);
  }
  return true;
}

bool fetchNextGame(const String& league, const String& teamId, Game& g) {
  const char* path = leaguePath(league);
  if (!path) return false;

  JsonDocument filter;
  JsonObject team = filter["team"].to<JsonObject>();
  team["record"]["items"][0]["summary"] = true;
  team["color"] = true;
  team["alternateColor"] = true;
  JsonObject ev = team["nextEvent"][0].to<JsonObject>();
  ev["id"] = true;
  ev["date"] = true;
  JsonObject comp = ev["competitions"][0].to<JsonObject>();
  comp["status"]["type"]["state"] = true;
  comp["status"]["type"]["name"] = true;
  comp["status"]["type"]["shortDetail"] = true;
  comp["competitors"][0]["homeAway"] = true;
  comp["competitors"][0]["team"]["id"] = true;
  comp["competitors"][0]["team"]["abbreviation"] = true;
  comp["broadcasts"][0]["media"]["shortName"] = true;

  JsonDocument doc;
  if (!httpGetJson(String(ESPN) + path + "/teams/" + teamId, doc, filter)) return false;

  JsonObjectConst e = doc["team"]["nextEvent"][0];
  if (e.isNull()) return false;  // off-season
  JsonObjectConst c = e["competitions"][0];

  g = Game();
  g.eventId = e["id"] | "";
  g.league = league;
  g.sport = sportFor(league);
  g.start = parseIsoUtc(e["date"]);
  readStatus(c["status"], g);
  for (JsonObjectConst side : c["competitors"].as<JsonArrayConst>()) {
    String ha = side["homeAway"] | "";
    TeamLine& t = ha == "home" ? g.home : g.away;
    t.id = side["team"]["id"] | "";
    t.abbr = side["team"]["abbreviation"] | "";
    if (t.id == teamId) {
      t.color = doc["team"]["color"] | "";
      t.altColor = doc["team"]["alternateColor"] | "";
      t.record = doc["team"]["record"]["items"][0]["summary"] | "";
    }
  }
  g.broadcast = c["broadcasts"][0]["media"]["shortName"] | "";
  return g.eventId.length() > 0;
}
