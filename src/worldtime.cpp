#include "worldtime.h"
#include "markets.h"  // calendar helpers

// The standard GMT list, west to east. Offsets in the names are standard time; the rules carry
// daylight saving where the place has it.
const WorldZone WORLD_ZONES[] = {
    {"HNL", "(GMT-10:00) Hawaii", "Pacific/Honolulu", "HST10", 21.31f, -157.86f},
    {"ANC", "(GMT-09:00) Alaska", "America/Anchorage", "AKST9AKDT,M3.2.0,M11.1.0", 61.22f, -149.90f},
    {"LA", "(GMT-08:00) Pacific Time (US & Canada)", "America/Los_Angeles", "PST8PDT,M3.2.0,M11.1.0", 34.05f, -118.24f},
    {"PHX", "(GMT-07:00) Arizona", "America/Phoenix", "MST7", 33.45f, -112.07f},
    {"DEN", "(GMT-07:00) Mountain Time (US & Canada)", "America/Denver", "MST7MDT,M3.2.0,M11.1.0", 39.74f, -104.99f},
    {"CHI", "(GMT-06:00) Central Time (US & Canada)", "America/Chicago", "CST6CDT,M3.2.0,M11.1.0", 41.88f, -87.63f},
    {"MEX", "(GMT-06:00) Mexico City", "America/Mexico_City", "CST6", 19.43f, -99.13f},
    {"NYC", "(GMT-05:00) Eastern Time (US & Canada)", "America/New_York", "EST5EDT,M3.2.0,M11.1.0", 40.71f, -74.01f},
    {"BOG", "(GMT-05:00) Bogota, Lima", "America/Bogota", "<-05>5", 4.71f, -74.07f},
    {"SJU", "(GMT-04:00) Puerto Rico, Caracas, La Paz", "America/Puerto_Rico", "AST4", 18.47f, -66.11f},
    {"HFX", "(GMT-04:00) Atlantic Time (Canada)", "America/Halifax", "AST4ADT,M3.2.0,M11.1.0", 44.65f, -63.57f},
    {"SCL", "(GMT-04:00) Santiago", "America/Santiago", "<-04>4<-03>,M9.1.6/24,M4.1.6/24", -33.45f, -70.67f},
    {"NFL", "(GMT-03:30) Newfoundland", "America/St_Johns", "NST3:30NDT,M3.2.0,M11.1.0", 47.56f, -52.71f},
    {"SAO", "(GMT-03:00) Brasilia, Sao Paulo", "America/Sao_Paulo", "<-03>3", -23.55f, -46.63f},
    {"BUE", "(GMT-03:00) Buenos Aires", "America/Argentina/Buenos_Aires", "<-03>3", -34.60f, -58.38f},
    {"AZO", "(GMT-01:00) Azores", "Atlantic/Azores", "<-01>1<+00>,M3.5.0/0,M10.5.0/1", 37.74f, -25.67f},
    {"UTC", "(GMT+00:00) Coordinated Universal Time", "UTC", "UTC0", 51.48f, 0.0f},
    {"LON", "(GMT+00:00) London, Dublin, Lisbon", "Europe/London", "GMT0BST,M3.5.0/1,M10.5.0", 51.51f, -0.13f},
    {"PAR", "(GMT+01:00) Paris, Berlin, Madrid, Rome", "Europe/Paris", "CET-1CEST,M3.5.0,M10.5.0/3", 48.86f, 2.35f},
    {"LOS", "(GMT+01:00) Lagos, West Central Africa", "Africa/Lagos", "WAT-1", 6.52f, 3.38f},
    {"ATH", "(GMT+02:00) Athens, Kyiv, Helsinki", "Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4", 37.98f, 23.73f},
    {"CAI", "(GMT+02:00) Cairo", "Africa/Cairo", "EET-2EEST,M4.5.5/0,M10.5.4/24", 30.04f, 31.24f},
    {"JRS", "(GMT+02:00) Jerusalem", "Asia/Jerusalem", "IST-2IDT,M3.4.4/26,M10.5.0", 31.77f, 35.21f},
    {"JNB", "(GMT+02:00) Johannesburg", "Africa/Johannesburg", "SAST-2", -26.20f, 28.05f},
    {"IST", "(GMT+03:00) Istanbul", "Europe/Istanbul", "<+03>-3", 41.01f, 28.98f},
    {"MOW", "(GMT+03:00) Moscow", "Europe/Moscow", "MSK-3", 55.76f, 37.62f},
    {"RUH", "(GMT+03:00) Riyadh, Kuwait", "Asia/Riyadh", "<+03>-3", 24.71f, 46.68f},
    {"NBO", "(GMT+03:00) Nairobi", "Africa/Nairobi", "EAT-3", -1.29f, 36.82f},
    {"THR", "(GMT+03:30) Tehran", "Asia/Tehran", "<+0330>-3:30", 35.69f, 51.39f},
    {"DXB", "(GMT+04:00) Dubai, Abu Dhabi", "Asia/Dubai", "<+04>-4", 25.20f, 55.27f},
    {"KBL", "(GMT+04:30) Kabul", "Asia/Kabul", "<+0430>-4:30", 34.56f, 69.21f},
    {"KHI", "(GMT+05:00) Karachi", "Asia/Karachi", "PKT-5", 24.86f, 67.01f},
    {"IND", "(GMT+05:30) Mumbai, New Delhi, Kolkata", "Asia/Kolkata", "IST-5:30", 19.08f, 72.88f},
    {"KTM", "(GMT+05:45) Kathmandu", "Asia/Kathmandu", "<+0545>-5:45", 27.72f, 85.32f},
    {"DAC", "(GMT+06:00) Dhaka", "Asia/Dhaka", "<+06>-6", 23.81f, 90.41f},
    {"BKK", "(GMT+07:00) Bangkok, Hanoi, Jakarta", "Asia/Bangkok", "<+07>-7", 13.76f, 100.50f},
    {"SIN", "(GMT+08:00) Singapore, Kuala Lumpur", "Asia/Singapore", "<+08>-8", 1.35f, 103.82f},
    {"HKG", "(GMT+08:00) Hong Kong", "Asia/Hong_Kong", "HKT-8", 22.32f, 114.17f},
    {"SHA", "(GMT+08:00) Beijing, Shanghai", "Asia/Shanghai", "CST-8", 31.23f, 121.47f},
    {"TPE", "(GMT+08:00) Taipei", "Asia/Taipei", "CST-8", 25.03f, 121.57f},
    {"PER", "(GMT+08:00) Perth", "Australia/Perth", "AWST-8", -31.95f, 115.86f},
    {"SEL", "(GMT+09:00) Seoul", "Asia/Seoul", "KST-9", 37.57f, 126.98f},
    {"TYO", "(GMT+09:00) Tokyo", "Asia/Tokyo", "JST-9", 35.68f, 139.69f},
    {"DRW", "(GMT+09:30) Darwin", "Australia/Darwin", "ACST-9:30", -12.46f, 130.84f},
    {"ADL", "(GMT+09:30) Adelaide", "Australia/Adelaide", "ACST-9:30ACDT,M10.1.0,M4.1.0/3", -34.93f, 138.60f},
    {"BNE", "(GMT+10:00) Brisbane", "Australia/Brisbane", "AEST-10", -27.47f, 153.03f},
    {"SYD", "(GMT+10:00) Sydney, Melbourne, Canberra", "Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3", -33.87f, 151.21f},
    {"AKL", "(GMT+12:00) Auckland, Wellington", "Pacific/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3", -36.85f, 174.76f},
};
const int WORLD_ZONE_COUNT = sizeof(WORLD_ZONES) / sizeof(WORLD_ZONES[0]);

int worldZoneIndex(const String& id) {
  for (int i = 0; i < WORLD_ZONE_COUNT; i++)
    if (id.equalsIgnoreCase(WORLD_ZONES[i].id)) return i;
  return -1;
}

// ---------- POSIX TZ rules ----------
static void skipName(const char*& p) {
  if (*p == '<') {
    while (*p && *p != '>') p++;
    if (*p) p++;
  } else {
    while (isalpha((unsigned char)*p)) p++;
  }
}
// [+-]hh[:mm[:ss]] in seconds, as written (POSIX: positive = west of Greenwich).
static bool readTime(const char*& p, long& out) {
  int sign = 1;
  if (*p == '+' || *p == '-') sign = *p++ == '-' ? -1 : 1;
  if (!isdigit((unsigned char)*p)) return false;
  long v = 0, part = 0;
  for (int field = 0; field < 3; field++) {
    part = 0;
    while (isdigit((unsigned char)*p)) part = part * 10 + (*p++ - '0');
    v += part * (field == 0 ? 3600 : field == 1 ? 60 : 1);
    if (*p != ':' || field == 2) break;
    p++;
  }
  out = sign * v;
  return true;
}
struct Rule { int m = 0, w = 0, d = 0; long at = 7200; };
static bool readRule(const char*& p, Rule& r) {
  if (*p != ',') return false;
  p++;
  if (*p != 'M') return false;  // (only the Mm.w.d form: every zone in the list uses it)
  p++;
  r.m = strtol(p, (char**)&p, 10);
  if (*p++ != '.') return false;
  r.w = strtol(p, (char**)&p, 10);
  if (*p++ != '.') return false;
  r.d = strtol(p, (char**)&p, 10);
  r.at = 7200;
  if (*p == '/') { p++; readTime(p, r.at); }
  return r.m >= 1 && r.m <= 12 && r.w >= 1 && r.w <= 5 && r.d >= 0 && r.d <= 6;
}
// When a rule's change happens in `year`, in seconds of local time (the clock it's stated in).
static int64_t ruleLocal(int year, const Rule& r) {
  return nthWeekday(year, r.m, r.d, r.w == 5 ? -1 : r.w) * 86400LL + r.at;
}

long posixOffset(const char* rule, time_t utc) {
  const char* p = rule;
  skipName(p);
  long stdW = 0;
  if (!readTime(p, stdW)) return 0;
  long stdAdd = -stdW;
  if (!*p) return stdAdd;  // no daylight saving
  skipName(p);
  long dstAdd = stdAdd + 3600, w;
  if (*p == '+' || *p == '-' || isdigit((unsigned char)*p)) {
    if (readTime(p, w)) dstAdd = -w;
  }
  Rule start, end;
  if (!readRule(p, start) || !readRule(p, end)) return stdAdd;

  time_t local = utc + stdAdd;
  struct tm tm;
  gmtime_r(&local, &tm);
  int year = tm.tm_year + 1900;
  int64_t on = ruleLocal(year, start) - stdAdd;  // as UTC
  int64_t off = ruleLocal(year, end) - dstAdd;
  bool dst = on < off ? (utc >= on && utc < off) : (utc < off || utc >= on);  // (south: wraps the new year)
  return dst ? dstAdd : stdAdd;
}

ZoneTime zoneLocal(int zone, time_t utc) {
  ZoneTime z;
  if (zone < 0 || zone >= WORLD_ZONE_COUNT) return z;
  time_t local = utc + posixOffset(WORLD_ZONES[zone].posix, utc);
  struct tm tm;
  gmtime_r(&local, &tm);
  z.hour = tm.tm_hour;
  z.minute = tm.tm_min;
  z.day = z.hour >= 6 && z.hour < 18;
  return z;
}

String zoneClock(const ZoneTime& t) {
  int h = t.hour % 12;
  if (h == 0) h = 12;
  char buf[8];
  snprintf(buf, sizeof(buf), "%d:%02d", h, t.minute);
  return buf;
}

const char* zoneAmPm(const ZoneTime& t) { return t.hour < 12 ? "AM" : "PM"; }
