// HTTPS GET + streaming JSON parse with a filter, so large responses (ESPN scoreboards
// can be >1MB) never have to fit in memory — only the fields we ask for are kept.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <functional>

bool httpGetJson(const String& url, JsonDocument& out, JsonDocument& filter, int* statusOut = nullptr);

// HTTPS GET that hands the body to `sink` in blocks as it arrives (nothing is buffered).
// Returns the number of body bytes, or -1 if the request failed before any data was sent.
long httpPipe(const String& url, const std::function<void(const uint8_t*, size_t)>& sink);
