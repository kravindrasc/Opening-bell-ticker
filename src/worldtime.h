// World time: the time in other places, from the standard GMT list (WORLD_ZONES).
//
// Each zone carries its POSIX rule (offset and daylight saving) and a representative city,
// whose position puts its dot on the globe. The time is worked out from the rule directly
// (zoneLocal) rather than through the C library's TZ setting, which is one for the whole
// ticker (the clock's).
#pragma once
#include <Arduino.h>
#include <time.h>

struct WorldZone {
  const char* id;     // short code, also the default label on the panel, e.g. "NYC"
  const char* name;   // for the settings page, e.g. "(GMT-05:00) Eastern Time (US & Canada)"
  const char* iana;   // the same zone's tz database name, for the settings page's clock
  const char* posix;  // e.g. "EST5EDT,M3.2.0,M11.1.0"
  float lat, lon;     // the city the dot marks
};

extern const WorldZone WORLD_ZONES[];
extern const int WORLD_ZONE_COUNT;
static const int WORLD_TIME_MAX = 6;  // zones on the screen at most

// The zone with this id (case ignored), -1 if none.
int worldZoneIndex(const String& id);

// A zone's local time at `utc`: hour (0-23) and minute; `day` = 6:00 AM to 5:59 PM there.
struct ZoneTime {
  int hour = 0, minute = 0;
  bool day = false;
};
ZoneTime zoneLocal(int zone, time_t utc);

// Seconds to add to UTC for a POSIX TZ rule at `utc` (daylight saving included). Rules of the
// form "STD offset [DST [offset] ,Mm.w.d[/time],Mm.w.d[/time]]" (names may be <+05>).
long posixOffset(const char* rule, time_t utc);

// "9:41", and "AM" / "PM" (12-hour, like the clock).
String zoneClock(const ZoneTime& t);
const char* zoneAmPm(const ZoneTime& t);
