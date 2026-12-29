// Routes:
//   GET  /                 settings page (src/web/index.html, baked into the firmware)
//   GET  /api/config       current settings (Finnhub key is never sent back)
//   POST /api/config       save settings (JSON body), applies immediately
//   GET  /api/status       device info + what's currently being displayed
//   POST /api/brightness   brightness: preview {"value": 0-255}, or save with "save": true
//   GET  /api/teams?league=nfl   ESPN team list, relayed (ESPN blocks direct browser access)
//   GET  /api/frame        what's on the panel right now, as a 64x32 BMP
//   POST /api/preview      frames of one screen as it would look (the settings page's previews)
//   POST /api/restart      reboot
//   POST /api/wifi-reset   forget WiFi and reboot into setup mode
//   POST /api/update-check  check GitHub for a newer release now (installs it if found)
//   GET  /api/flight       the flight tracker: the tracked flight and how it's going (never the key)
//   POST /api/flight       {"key": "..."} to set the Aviationstack key ("-" forgets it),
//                          {"number": "B6515"} to track a flight ("" stops)
//   POST /update           firmware upload (.bin) — over-the-air update from the browser
#include "markets.h"
#include "weather.h"
#include "ota.h"
#include "holidays.h"
#include "movers.h"
#include "screens.h"
#include "web.h"
#include "worldtime.h"
#include "globe.h"
#include "preview.h"
#include "settings.h"
#include "data.h"
#include "display.h"
#include "diag.h"
#include "http_util.h"
#include "flight.h"
#include "netwatch.h"
#include <WebServer.h>
#include <esp_system.h>
#include <esp_core_dump.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WiFi.h>
#include <Update.h>
#include <WiFiManager.h>

extern const uint8_t index_html_start[] asm("_binary_src_web_index_html_start");

static WebServer server(80);
volatile int previewBrightness = -1;

static void sendJson(JsonDocument& doc, int code = 200) {
  String body;
  serializeJson(doc, body);
  server.send(code, "application/json", body);
}

static void handleGetConfig() {
  JsonDocument doc;
  lockData();
  settingsToJson(settings, doc);
  unlockData();
  doc["hasFinnhubKey"] = doc["finnhubKey"].as<String>().length() > 0;
  doc.remove("finnhubKey");
  doc["maxStocks"] = MAX_STOCKS;
  sendJson(doc);
}

static void handlePostConfig() {
  JsonDocument in;
  if (deserializeJson(in, server.arg("plain"))) {
    server.send(400, "application/json", "{\"error\":\"bad json\"}");
    return;
  }
  // A blank key from the page means "unchanged"; send "-" to clear it.
  if (in["finnhubKey"].is<const char*>()) {
    String k = in["finnhubKey"].as<String>();
    if (k.isEmpty()) in.remove("finnhubKey");
    else if (k == "-") in["finnhubKey"] = "";
  }
  lockData();
  bool ok = settingsFromJson(settings, in.as<JsonVariantConst>());
  if (ok) saveSettings();
  if (ok) dataStore.version++;  // redraw the panel now with the new settings
  String tz = settings.tz;
  unlockData();
  if (!ok) {
    server.send(400, "application/json", "{\"error\":\"invalid settings\"}");
    return;
  }
  setenv("TZ", tz.c_str(), 1);
  tzset();
  previewBrightness = -1;
  clockColorPreview = -1;  // a saved color ends the preview
  requestRefresh();
  handleGetConfig();
}

// Why the ticker last started: helps tell crashes and power dips from normal restarts.
static const char* resetReasonText() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart (update or settings)";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "watchdog (interrupt)";
    case ESP_RST_TASK_WDT: return "watchdog (task)";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "power dip (brownout)";
    case ESP_RST_DEEPSLEEP: return "wake from sleep";
    case ESP_RST_EXT: return "reset button";
    default: return "unknown";
  }
}

// The flight tracker, for the settings page (never the key: only whether there is one).
static void handleFlight() {
  JsonDocument doc;
  doc["hasKey"] = flightHasKey();
  lockData();
  FlightInfo f = flight;
  unlockData();
  static const char* const PHASES[] = {"none", "looking", "scheduled", "enroute", "landed", "cancelled", "diverted"};
  doc["number"] = f.number;
  doc["phase"] = PHASES[(int)f.phase];
  doc["label"] = f.label;
  doc["from"] = f.from;
  doc["to"] = f.to;
  doc["dep"] = (long long)f.depUtc;
  doc["arr"] = (long long)f.arrUtc;
  doc["departed"] = f.departed;
  doc["delayMin"] = f.delayMin;
  doc["message"] = f.message;
  doc["checked"] = (long long)f.checkedAt;
  doc["next"] = (long long)f.nextCheckAt;
  doc["calls"] = f.calls;
  doc["shown"] = flightShown(f);
  doc["progress"] = flightProgress(f, time(nullptr));
  String out;
  serializeJson(doc, out);
  server.sendHeader("Cache-Control", "no-cache");
  server.send(200, "application/json", out);
}

static void handleStatus() {
  JsonDocument doc;
  doc["version"] = FIRMWARE_VERSION;
  doc["ip"] = WiFi.localIP().toString();
  doc["ssid"] = WiFi.SSID();
  doc["rssi"] = WiFi.RSSI();
  doc["netFails"] = netFails();            // requests failed in a row
  doc["netReconnects"] = netReconnects();  // reconnects made by netwatch since boot
  doc["netRestarts"] = netRestarts();      // restarts it made for trouble still going on
  doc["uptimeSec"] = millis() / 1000;
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["time"] = (long)time(nullptr);
  doc["nightActive"] = isNightNow();
  doc["lastReset"] = resetReasonText();
  doc["thisBoot"] = diagThisBoot();
  doc["previousBoot"] = diagPreviousBoot();
  doc["scrollFps"] = lastScrollFps;  // frames per second during the last slide transition
  doc["scrollMaxGapMs"] = lastScrollMaxGapMs;
  doc["globeDrawMs"] = globeDrawMs;
  doc["pushUs"] = lastPushMicros();

  lockData();
  JsonArray stocks = doc["stocks"].to<JsonArray>();
  for (auto& q : dataStore.stocks) {
    JsonObject o = stocks.add<JsonObject>();
    o["symbol"] = q.symbol;
    o["ok"] = q.ok;
    o["price"] = q.price;
    o["changePct"] = q.changePct;
    o["open"] = q.marketOpen;
    o["extended"] = q.extendedOpen;
    int cols = 0;
    for (float v : q.spark) cols += !isnan(v);
    o["sparkCols"] = cols;
  }
  // World markets: open per the screen, plus Yahoo's current or next session (UTC).
  lockData();
  WeatherData w = weather;
  OtaStatus ota = otaStatus;
  unlockData();
  JsonObject o = doc["update"].to<JsonObject>();
  o["state"] = ota.state;
  o["latest"] = ota.latest;
  o["checkedAt"] = (long)ota.checkedAt;
  o["installing"] = ota.installing;
  o["progress"] = ota.progress;
  lockData();
  MoversData mv = movers;
  unlockData();
  if (mv.ok) {
    JsonObject mo = doc["movers"].to<JsonObject>();
    mo["session"] = (long)mv.session;
    mo["ageSec"] = (millis() - mv.updatedMs) / 1000;
    JsonArray list = mo["list"].to<JsonArray>();
    for (size_t i = 0; i < mv.all.size() && i < 20; i++) {
      JsonObject q = list.add<JsonObject>();
      q["symbol"] = mv.all[i].symbol;
      q["price"] = mv.all[i].price;
      q["pct"] = mv.all[i].pct;
    }
  }
  doc["holiday"] = holidayName(clockHoliday());
  doc["holidayPreview"] = holidayPreview != Holiday::None;
  if (w.ok) {
    JsonObject wx = doc["weather"].to<JsonObject>();
    wx["temp"] = w.temp;
    wx["text"] = weatherText(w.code, w.isDay);
    wx["hi"] = w.hi;
    wx["lo"] = w.lo;
    wx["evening"] = w.evening;
    wx["ageSec"] = (millis() - w.updatedMs) / 1000;
  }
  JsonArray markets = doc["markets"].to<JsonArray>();
  Market ms[MARKET_COUNT];
  marketStatus(time(nullptr), ms);
  for (int i = 0; i < MARKET_COUNT; i++) {
    JsonObject o = markets.add<JsonObject>();
    time_t so, sc;
    marketSession(i, so, sc);
    o["name"] = ms[i].name;
    o["open"] = ms[i].open;
    o["schedule"] = marketOpenBySchedule(i, time(nullptr));
    o["sessionOpen"] = (long long)so;
    o["sessionClose"] = (long long)sc;
  }
  JsonArray games = doc["games"].to<JsonArray>();
  for (auto& g : dataStore.games) {
    JsonObject o = games.add<JsonObject>();
    o["eventId"] = g.eventId;
    o["league"] = g.league;
    o["away"] = g.away.abbr;
    o["home"] = g.home.abbr;
    o["awayScore"] = g.away.score;
    o["homeScore"] = g.home.score;
    o["state"] = g.state;
    o["detail"] = g.shortDetail;
    o["start"] = (long long)g.start;
  }
  doc["stocksAgeSec"] = dataStore.stocksUpdatedMs ? (millis() - dataStore.stocksUpdatedMs) / 1000 : -1;
  doc["sportsAgeSec"] = dataStore.sportsUpdatedMs ? (millis() - dataStore.sportsUpdatedMs) / 1000 : -1;
  unlockData();
  sendJson(doc);
}

// {"value": 0-255}               -> preview only (while the slider is being dragged)
// {"value": 0-255, "save": true} -> make it the saved brightness
static void handleBrightness() {
  JsonDocument in;
  deserializeJson(in, server.arg("plain"));
  int value = constrain(in["value"] | 80, 0, 255);
  if (in["save"] | false) {
    lockData();
    settings.brightness = value;
    saveSettings();
    unlockData();
    previewBrightness = -1;
  } else {
    previewBrightness = value;
  }
  server.send(200, "application/json", "{}");
}

// Frames of one screen for the settings page's previews (preview.h). Body:
//   {"key": "AAPL", "game": false, "t": 0, "dt": 0.05, "n": 20, "leaving": -1, "slide": 0,
//    "look": {...settings, as in /api/config...}}
// Answer: binary, see previewRender.
static void handlePreview() {
  JsonDocument in;
  if (deserializeJson(in, server.arg("plain")) || !in["key"].is<const char*>()) {
    server.send(400, "text/plain", "bad request");
    return;
  }
  PreviewRequest req;
  req.key = in["key"].as<const char*>();
  req.game = in["game"] | false;
  req.t = in["t"] | 0.0f;
  req.dt = in["dt"] | 0.05f;
  req.n = in["n"] | 1;
  req.leaving = in["leaving"] | -1.0f;
  req.slide = in["slide"] | 0.0f;
  lockData();
  req.look = settings;
  unlockData();
  if (in["look"].is<JsonObjectConst>()) settingsFromJson(req.look, in["look"].as<JsonVariantConst>());
  size_t bytes = 0;
  int count = 0, lap = 0;
  const uint8_t* buf = previewRender(req, bytes, count, lap, 4000);
  if (!buf) {
    server.send(503, "text/plain", "busy");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "application/octet-stream", (const char*)buf, bytes);
}

// The frame currently on the panel, as a 64x32 BMP image.
static void handleFrame() {
  const uint16_t* px = frameBuffer();
  if (!px) { server.send(503, "text/plain", "no display"); return; }
  const int rowBytes = PANEL_W * 3;  // 192, already a multiple of 4
  const uint32_t dataSize = rowBytes * PANEL_H, fileSize = 54 + dataSize;
  static uint8_t bmp[54 + PANEL_W * 3 * PANEL_H];
  memset(bmp, 0, 54);
  auto put32 = [](uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; };
  bmp[0] = 'B'; bmp[1] = 'M';
  put32(bmp + 2, fileSize);
  put32(bmp + 10, 54);
  put32(bmp + 14, 40);
  put32(bmp + 18, PANEL_W);
  put32(bmp + 22, PANEL_H);
  bmp[26] = 1;   // planes
  bmp[28] = 24;  // bits per pixel
  put32(bmp + 34, dataSize);
  for (int y = 0; y < PANEL_H; y++) {
    uint8_t* row = bmp + 54 + (PANEL_H - 1 - y) * rowBytes;  // BMP rows go bottom-up
    for (int x = 0; x < PANEL_W; x++) {
      uint16_t c = px[y * PANEL_W + x];
      row[x * 3 + 0] = (c & 0x1F) << 3;           // blue
      row[x * 3 + 1] = ((c >> 5) & 0x3F) << 2;    // green
      row[x * 3 + 2] = ((c >> 11) & 0x1F) << 3;   // red
    }
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "image/bmp", (const char*)bmp, fileSize);
}

// ESPN's team lists don't allow requests from other websites' pages, so the browser
// can't fetch them directly. The ticker fetches the list and relays it unchanged.
// College football is ~1.8MB, so it's streamed rather than held in memory.
static void handleTeams() {
  const char* path = leaguePath(server.arg("league"));
  if (!path) {
    server.send(400, "application/json", "{\"error\":\"unknown league\"}");
    return;
  }
  String url = String("https://site.api.espn.com/apis/site/v2/sports/") + path + "/teams?limit=1000";
  bool started = false;
  long bytes = httpPipe(url, [&](const uint8_t* buf, size_t n) {
    if (!started) {  // only commit to a 200 once ESPN has actually answered
      server.setContentLength(CONTENT_LENGTH_UNKNOWN);
      server.send(200, "application/json", "");
      started = true;
    }
    server.sendContent((const char*)buf, n);
  });
  if (!started) {
    server.send(502, "application/json", "{\"error\":\"espn unavailable\"}");
    return;
  }
  server.sendContent("");  // end of response
  Serial.printf("[web] relayed %ld bytes of %s teams\n", bytes, path);
}

// The last crash, if any: the ESP32 saves a crash dump to flash when it crashes. This
// returns the summary (which task, where, and the call chain as code addresses) so it
// can be decoded against the firmware's symbols without a USB cable.
static void handleCrash() {
  JsonDocument doc;
  esp_core_dump_summary_t sum;
  if (esp_core_dump_image_check() != ESP_OK || esp_core_dump_get_summary(&sum) != ESP_OK) {
    doc["found"] = false;
  } else {
    char hex[12];
    doc["found"] = true;
    doc["task"] = sum.exc_task;
    snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)sum.exc_pc);
    doc["pc"] = hex;
    doc["cause"] = sum.ex_info.exc_cause;
    snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)sum.ex_info.exc_vaddr);
    doc["vaddr"] = hex;
    doc["corrupted"] = sum.exc_bt_info.corrupted;
    JsonArray bt = doc["backtrace"].to<JsonArray>();
    for (uint32_t i = 0; i < sum.exc_bt_info.depth && i < 16; i++) {
      snprintf(hex, sizeof(hex), "0x%08lx", (unsigned long)sum.exc_bt_info.bt[i]);
      bt.add(hex);
    }
    doc["elfSha"] = String((const char*)sum.app_elf_sha256).substring(0, 16);
  }
  sendJson(doc);
}

static void restartSoon() {
  diagMark("restart requested");
  delay(300);
  WiFi.disconnect();  // tell the router we're leaving, so it lets us straight back in
  delay(200);
  ESP.restart();
}

void webBegin() {
  server.on("/", HTTP_GET, [] {
    server.sendHeader("Cache-Control", "no-cache");
    server.send(200, "text/html", (const char*)index_html_start);
  });
  server.on("/api/config", HTTP_GET, handleGetConfig);
  server.on("/api/config", HTTP_POST, handlePostConfig);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/brightness", HTTP_POST, handleBrightness);
  server.on("/api/frame", HTTP_GET, handleFrame);
  server.on("/api/preview", HTTP_POST, handlePreview);
  server.on("/api/crash", HTTP_GET, handleCrash);
  server.on("/api/teams", HTTP_GET, handleTeams);
  // The standard GMT list for World time: [{"id": "NYC", "name": "(GMT-05:00) Eastern Time ...",
  // "iana": "America/New_York", "lat": 40.71, "lon": -74.01}].
  server.on("/api/zones", HTTP_GET, [] {
    JsonDocument doc;
    JsonArray a = doc.to<JsonArray>();
    for (int i = 0; i < WORLD_ZONE_COUNT; i++) {
      JsonObject o = a.add<JsonObject>();
      o["id"] = WORLD_ZONES[i].id;
      o["name"] = WORLD_ZONES[i].name;
      o["iana"] = WORLD_ZONES[i].iana;
      o["lat"] = WORLD_ZONES[i].lat;
      o["lon"] = WORLD_ZONES[i].lon;
    }
    String out;
    serializeJson(doc, out);
    server.sendHeader("Cache-Control", "no-cache");  // (it can change with an update)
    server.send(200, "application/json", out);
  });
  server.on("/api/flight", HTTP_GET, handleFlight);
  server.on("/api/flight", HTTP_POST, [] {
    JsonDocument in;
    if (deserializeJson(in, server.arg("plain"))) { server.send(400, "application/json", "{\"error\":\"bad json\"}"); return; }
    if (in["key"].is<const char*>()) {
      String k = in["key"].as<String>();
      k.trim();
      flightSetKey(k == "-" ? "" : k);
    }
    if (in["number"].is<const char*>()) flightTrack(in["number"].as<String>());
    handleFlight();
  });
  server.on("/api/update-check", HTTP_POST, [] {
    otaRequestCheck();
    server.send(200, "application/json", "{\"ok\":true}");
  });
  // Shows the clock in a color while it's being picked ({"color":"#RRGGBB"}; "none" = stop).
  // With "save": true it's stored instead (and the preview ends), without refetching any data.
  // {"enabled": true/false} turns "Custom color" on or off (saved).
  server.on("/api/clock-color", HTTP_POST, [] {
    JsonDocument in;
    deserializeJson(in, server.arg("plain"));
    if (in["enabled"].is<bool>()) {
      lockData();
      settings.clockColorOn = in["enabled"];
      saveSettings();
      dataStore.version++;
      unlockData();
      clockColorPreview = -1;
      server.send(200, "application/json", "{\"ok\":true}");
      return;
    }
    String c = in["color"] | "none";
    if (c.startsWith("#")) c.remove(0, 1);
    char* end;
    unsigned long v = strtoul(c.c_str(), &end, 16);
    bool valid = c.length() == 6 && *end == 0;
    if (valid && (in["save"] | false)) {
      lockData();
      settings.clockColor = v;
      saveSettings();
      dataStore.version++;  // redraw with it
      unlockData();
      clockColorPreview = -1;
    } else if (valid) {
      clockColorPreview = (int32_t)v;
      clockColorPreviewMs = millis();
    } else {
      clockColorPreview = -1;
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });
  // Shows a holiday's clock now, to see what it looks like ({"name":"christmas"}; "none" = off).
  server.on("/api/holiday-preview", HTTP_POST, [] {
    JsonDocument in;
    deserializeJson(in, server.arg("plain"));
    holidayPreview = holidayFromName(in["name"] | "none");
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/api/restart", HTTP_POST, [] {
    server.send(200, "application/json", "{}");
    restartSoon();
  });
  server.on("/api/wifi-reset", HTTP_POST, [] {
    server.send(200, "application/json", "{}");
    diagMark("wifi: forgetting saved network");
    delay(300);
    WiFi.disconnect(true, true);  // drop the connection and erase the saved network
    delay(200);
    ESP.restart();
  });

  // Firmware update: the page POSTs the .bin built by `pio run` (.pio/build/<env>/firmware.bin).
  server.on(
      "/update", HTTP_POST,
      [] {
        bool ok = !Update.hasError();
        server.send(ok ? 200 : 500, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
        if (ok) restartSoon();
      },
      [] {
        HTTPUpload& up = server.upload();
        if (up.status == UPLOAD_FILE_START) {
          Serial.printf("[ota] receiving %s\n", up.filename.c_str());
          Update.begin(UPDATE_SIZE_UNKNOWN);
        } else if (up.status == UPLOAD_FILE_WRITE) {
          Update.write(up.buf, up.currentSize);
        } else if (up.status == UPLOAD_FILE_END) {
          Update.end(true);
          Serial.printf("[ota] done, %u bytes, error=%d\n", up.totalSize, Update.getError());
        }
      });

  server.onNotFound([] { server.send(404, "text/plain", "not found"); });
  server.begin();

  // Serve requests from a separate task on core 0 (the display animation runs on core 1),
  // so slow requests (firmware uploads, the college team list) never freeze the marquee.
  xTaskCreatePinnedToCore(
      [](void*) {
        for (;;) {
          server.handleClient();
          vTaskDelay(pdMS_TO_TICKS(2));
        }
      },
      "web", 16384, nullptr, 1, nullptr, 0);
}
