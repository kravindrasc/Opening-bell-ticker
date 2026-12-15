// Scores from ESPN's public site API (no key). Endpoints used:
//   /apis/site/v2/sports/{sport}/{league}/scoreboard              — today's/this week's games, live
//   /apis/site/v2/sports/{sport}/{league}/scoreboard?dates=YYYYMMDD — one day's games (recent finals, upcoming)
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
  if (league == "nhl") return Sport::Hockey;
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
  t.name = c["team"]["displayName"] | "";
  t.color = c["team"]["color"] | "";
  t.altColor = c["team"]["alternateColor"] | "";
  t.score = c["score"] | "";
  t.record = c["records"][0]["summary"] | "";
}

bool fetchScoreboard(const String& league, std::vector<Game>& out, const String& date) {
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
  cp["team"]["displayName"] = true;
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
  // A date (YYYYMMDD, US Eastern) asks for that day's games instead of the current board.
  if (date.length()) url += String(url.indexOf('?') < 0 ? "?" : "&") + "dates=" + date;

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
