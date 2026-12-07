#include "diag.h"
#include <esp_attr.h>
#include <stdarg.h>

static const uint32_t MAGIC = 0x7E5710C5;
static const size_t LOG_SIZE = 1536;

// RTC_NOINIT memory is left alone by a restart or crash, so it still holds the previous
// boot's log when we start up.
RTC_NOINIT_ATTR static uint32_t logMagic;
RTC_NOINIT_ATTR static uint32_t logLen;
RTC_NOINIT_ATTR static char logBuf[LOG_SIZE];

static String previous;

void diagBegin() {
  if (logMagic == MAGIC && logLen < LOG_SIZE) previous = String(logBuf).substring(0, logLen);
  logMagic = MAGIC;
  logLen = 0;
  logBuf[0] = 0;
}

void diagMark(const char* fmt, ...) {
  char line[120];
  int n = snprintf(line, sizeof(line), "[%lus] ", (unsigned long)(millis() / 1000));
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line + n, sizeof(line) - n, fmt, ap);
  va_end(ap);
  Serial.println(line);
  size_t len = strlen(line);
  if (logLen + len + 2 >= LOG_SIZE) return;  // full: keep the earliest lines (startup matters most)
  memcpy(logBuf + logLen, line, len);
  logLen += len;
  logBuf[logLen++] = '\n';
  logBuf[logLen] = 0;
}

String diagThisBoot() { return String(logBuf).substring(0, logLen); }
String diagPreviousBoot() { return previous; }
