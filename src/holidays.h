// Holidays the clock screen dresses up for (see drawClock in screens.cpp).
// Fixed dates, plus the ones that move, worked out from rules each year:
// Easter (the Gregorian Easter calculation), Mother's Day (2nd Sunday of May),
// Father's Day (3rd Sunday of June) and Thanksgiving (4th Thursday of November).
#pragma once
#include <Arduino.h>

enum class Holiday : uint8_t { None, NewYear, StPatrick, Easter, Mothers, Fathers, July4, Thanksgiving, Christmas };

// The holiday on a calendar date (month 1-12), or None.
Holiday holidayOn(int year, int month, int day);
// The date of a holiday in a year.
void holidayDate(Holiday h, int year, int& month, int& day);

// Name used by the preview API ("christmas", "july4", ...), and back.
const char* holidayName(Holiday h);
Holiday holidayFromName(const String& name);

// Preview: show a holiday's clock instead of today's (None = off). Not saved; it lasts
// until cleared or restarted.
extern volatile Holiday holidayPreview;
