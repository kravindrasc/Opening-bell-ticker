// Weather from Open-Meteo (free, no API key): current conditions, the next hours and the
// next days for the location set on the settings page.
#pragma once
#include <Arduino.h>
#include <time.h>

enum class WxIcon : uint8_t { Sun, Moon, Partly, PartlyNight, Cloud, Rain, Snow, Storm, Fog };

struct WeatherHour { int hour = 0; int temp = 0; WxIcon icon = WxIcon::Sun; };   // hour = 0-23, local to the location
struct WeatherDay { int wday = 0; int hi = 0, lo = 0; WxIcon icon = WxIcon::Sun; };  // wday = 0 (Sunday) - 6

struct WeatherData {
  bool ok = false;           // false until the first successful fetch
  int temp = 0;              // now
  int code = 0;              // WMO weather code
  bool isDay = true;
  int hi = 0, lo = 0;        // today
  bool evening = false;      // after today's sunset: show tonight's low and tomorrow's high instead
  int tonightLow = 0, tomorrowHi = 0;
  WeatherHour hours[3];      // the next three 3-hour marks (e.g. 3 PM, 6 PM, 9 PM)
  WeatherDay days[3];        // tomorrow and the two days after
  uint32_t updatedMs = 0;
};

// The latest data. Guarded by lockData()/unlockData() like the rest of the data store.
extern WeatherData weather;

// Fetches the weather (network I/O: call from the data task only). Returns how long to
// wait before the next refresh, in milliseconds.
uint32_t refreshWeather();

WxIcon weatherIcon(int code, bool isDay);
const char* weatherText(int code, bool isDay);  // e.g. "PARTLY CLOUDY"
