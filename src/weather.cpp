#include "weather.h"
#include "data.h"
#include "settings.h"
#include "http_util.h"
#include <math.h>

WeatherData weather;

// WMO weather codes, as Open-Meteo reports them.
WxIcon weatherIcon(int code, bool isDay) {
  if (code <= 1) return isDay ? WxIcon::Sun : WxIcon::Moon;
  if (code == 2) return isDay ? WxIcon::Partly : WxIcon::PartlyNight;
  if (code == 3) return WxIcon::Cloud;
  if (code == 45 || code == 48) return WxIcon::Fog;
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return WxIcon::Snow;
  if (code >= 95) return WxIcon::Storm;
  return WxIcon::Rain;  // drizzle, rain, freezing rain, showers
}

const char* weatherText(int code, bool isDay) {
  switch (code) {
    case 0: return isDay ? "SUNNY" : "CLEAR";
    case 1: return isDay ? "MOSTLY SUNNY" : "MOSTLY CLEAR";
    case 2: return "PARTLY CLOUDY";
    case 3: return "CLOUDY";
    case 45: case 48: return "FOG";
    case 51: case 53: case 55: return "DRIZZLE";
    case 56: case 57: return "FREEZING DRIZZLE";
    case 61: return "LIGHT RAIN";
    case 63: return "RAIN";
    case 65: return "HEAVY RAIN";
    case 66: case 67: return "FREEZING RAIN";
    case 71: return "LIGHT SNOW";
    case 73: case 77: return "SNOW";
    case 75: return "HEAVY SNOW";
    case 80: case 81: return "SHOWERS";
    case 82: return "HEAVY SHOWERS";
    case 85: case 86: return "SNOW SHOWERS";
    case 95: case 96: case 99: return "T-STORMS";
    default: return "";
  }
}

uint32_t refreshWeather() {
  lockData();
  float lat = settings.weatherLat, lon = settings.weatherLon;
  bool celsius = settings.weatherCelsius;
  unlockData();
  if (isnan(lat) || isnan(lon)) return 60 * 1000;

  JsonDocument filter;
  filter["utc_offset_seconds"] = true;
  filter["current"]["temperature_2m"] = true;
  filter["current"]["weather_code"] = true;
  filter["current"]["is_day"] = true;
  for (const char* k : {"time", "temperature_2m", "weather_code", "is_day"}) filter["hourly"][k] = true;
  for (const char* k : {"time", "weather_code", "temperature_2m_max", "temperature_2m_min", "sunrise", "sunset"})
    filter["daily"][k] = true;

  char url[420];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,weather_code,is_day"
           "&hourly=temperature_2m,weather_code,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset"
           "&temperature_unit=%s&timezone=auto&timeformat=unixtime&forecast_days=4&forecast_hours=24",
           lat, lon, celsius ? "celsius" : "fahrenheit");
  JsonDocument doc;
  if (!httpGetJson(url, doc, filter)) return 2 * 60 * 1000;

  JsonObject cur = doc["current"];
  JsonObject hourly = doc["hourly"], daily = doc["daily"];
  JsonArray hTime = hourly["time"], hTemp = hourly["temperature_2m"], hCode = hourly["weather_code"], hDay = hourly["is_day"];
  JsonArray dTime = daily["time"], dCode = daily["weather_code"], dMax = daily["temperature_2m_max"],
            dMin = daily["temperature_2m_min"], dRise = daily["sunrise"], dSet = daily["sunset"];
  if (!cur["temperature_2m"].is<float>() || dMax.size() < 4 || hTime.size() < 12) return 2 * 60 * 1000;

  long offset = doc["utc_offset_seconds"] | 0L;
  time_t now = time(nullptr);
  WeatherData w;
  w.temp = lroundf(cur["temperature_2m"].as<float>());
  w.code = cur["weather_code"] | 0;
  w.isDay = (cur["is_day"] | 1) == 1;
  w.hi = lroundf(dMax[0].as<float>());
  w.lo = lroundf(dMin[0].as<float>());

  // After sunset, today's high is history: show tonight's low (the coldest hour before
  // tomorrow's sunrise) and tomorrow's high instead.
  long sunset = dSet[0] | 0L, sunriseTomorrow = dRise[1] | 0L;
  w.evening = sunset && now >= sunset;
  w.tomorrowHi = lroundf(dMax[1].as<float>());
  float low = INFINITY;
  for (size_t i = 0; i < hTime.size() && i < hTemp.size(); i++) {
    long t = hTime[i] | 0L;
    if (t + 3600 <= now) continue;
    if (sunriseTomorrow && t > sunriseTomorrow) break;
    if (hTemp[i].is<float>()) low = min(low, hTemp[i].as<float>());
  }
  w.tonightLow = isinf(low) ? lroundf(dMin[1].as<float>()) : lroundf(low);

  // The next three 3-hour marks after now, in the location's local time.
  int n = 0;
  for (size_t i = 0; i < hTime.size() && n < 3; i++) {
    long t = hTime[i] | 0L;
    if (t <= now) continue;
    int hour = (int)(((t + offset) % 86400 + 86400) % 86400 / 3600);
    if (hour % 3 != 0 || n > 0 && hour == w.hours[n - 1].hour) continue;
    w.hours[n].hour = hour;
    w.hours[n].temp = lroundf(hTemp[i].as<float>());
    w.hours[n].icon = weatherIcon(hCode[i] | 0, (hDay[i] | 1) == 1);
    n++;
  }

  for (int d = 0; d < 3; d++) {
    long t = dTime[d + 1] | 0L;
    w.days[d].wday = (int)((((t + offset) / 86400) % 7 + 4) % 7);  // 1 Jan 1970 was a Thursday
    w.days[d].hi = lroundf(dMax[d + 1].as<float>());
    w.days[d].lo = lroundf(dMin[d + 1].as<float>());
    w.days[d].icon = weatherIcon(dCode[d + 1] | 0, true);
  }
  w.ok = n == 3;
  w.updatedMs = millis();
  if (!w.ok) return 2 * 60 * 1000;

  lockData();
  weather = w;
  dataStore.version++;
  unlockData();
  return 15 * 60 * 1000;
}
