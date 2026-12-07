// A small boot log kept in memory that survives restarts and crashes (but not power
// loss). Each boot records its key steps; after a crash, the next boot can show what
// the crashed boot was doing. Visible on /api/status as "thisBoot" and "previousBoot".
#pragma once
#include <Arduino.h>

void diagBegin();                          // call first thing in setup()
void diagMark(const char* fmt, ...);       // add a line: "[seconds since boot] message"
String diagThisBoot();
String diagPreviousBoot();
