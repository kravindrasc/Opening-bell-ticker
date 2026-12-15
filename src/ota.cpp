#include "ota.h"
#include "data.h"
#include "settings.h"
#include "diag.h"
#include "http_util.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Update.h>

#ifndef FIRMWARE_ENV
#define FIRMWARE_ENV "esp32s3_n16r8"
#endif

OtaStatus otaStatus;
static volatile bool checkRequested = false;
static uint32_t nextCheckMs = 3 * 60 * 1000;  // first check 3 minutes after boot
static const uint32_t CHECK_EVERY_MS = 6UL * 60 * 60 * 1000;

void otaRequestCheck() { checkRequested = true; }

bool otaValidRepo(const String& repo) {
  int slash = repo.indexOf('/');
  if (slash <= 0 || slash != repo.lastIndexOf('/') || slash == (int)repo.length() - 1 || repo.length() > 140) return false;
  for (char c : repo) if (!(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '/')) return false;
  return repo.indexOf("..") < 0;
}

// "v0.4.10" -> 4010 style comparison: true if `a` is a newer version than `b`.
static bool newer(const String& a, const String& b) {
  int x[3] = {0, 0, 0}, y[3] = {0, 0, 0};
  sscanf(a.c_str() + (a.startsWith("v") ? 1 : 0), "%d.%d.%d", &x[0], &x[1], &x[2]);
  sscanf(b.c_str() + (b.startsWith("v") ? 1 : 0), "%d.%d.%d", &y[0], &y[1], &y[2]);
  for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] > y[i];
  return false;
}

static void setState(const String& s) {
  lockData();
  otaStatus.state = s;
  unlockData();
  Serial.printf("[ota] %s\n", s.c_str());
}

// Downloads the .bin and writes it to the spare app slot. GitHub answers the asset URL
// with a redirect to its download server, which HTTPClient follows.
static bool install(const String& url, const String& version, const String& repo) {
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(20000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("Mozilla/5.0 (compatible; LEDTicker/" FIRMWARE_VERSION ")");
  if (!http.begin(client, url)) { setState("Update failed: couldn't connect"); return false; }
  int code = http.GET();
  int size = http.getSize();
  if (code != HTTP_CODE_OK || size <= 0) {
    setState("Update failed: download error " + String(code));
    http.end();
    return false;
  }
  if (!Update.begin(size)) {
    setState("Update failed: not enough room");
    http.end();
    return false;
  }

  diagMark("ota: installing %s", version.c_str());
  lockData();
  otaStatus.installing = true;
  otaStatus.progress = 0;
  otaStatus.state = "Installing v" + version + "…";
  unlockData();

  auto* stream = http.getStreamPtr();
  uint8_t buf[2048];
  int written = 0;
  uint32_t lastData = millis();
  while (written < size && millis() - lastData < 20000) {
    size_t avail = stream->available();
    if (!avail) {
      if (!stream->connected()) break;
      delay(5);
      continue;
    }
    int n = stream->readBytes(buf, min(avail, sizeof(buf)));
    if (n <= 0) continue;
    if (Update.write(buf, n) != (size_t)n) break;
    written += n;
    lastData = millis();
    lockData();
    otaStatus.progress = (float)written / size;
    unlockData();
  }
  http.end();

  // Update.end() checks the image (its header and checksum) before marking it bootable.
  bool ok = written == size && Update.end();
  if (!ok) {
    Update.abort();
    lockData();
    otaStatus.installing = false;
    unlockData();
    setState("Update failed after " + String(written / 1024) + " KB (error " + String(Update.getError()) + ")");
    return false;
  }
  // Remember where it came from, so a later switch to another repo is noticed.
  lockData();
  settings.updateFrom = repo;
  unlockData();
  saveSettings();
  setState("Installed v" + version + ", restarting");
  diagMark("ota: installed %s, restarting", version.c_str());
  delay(1500);  // let the panel show "done"
  ESP.restart();
  return true;
}

static void check(bool force) {
  JsonDocument filter;
  filter["tag_name"] = true;
  filter["assets"][0]["name"] = true;
  filter["assets"][0]["browser_download_url"] = true;
  JsonDocument doc;
  int status = 0;
  lockData();
  String repo = settings.updateRepo, from = settings.updateFrom;
  unlockData();
  if (!httpGetJson("https://api.github.com/repos/" + repo + "/releases/latest", doc, filter, &status)) {
    setState(status == 404 ? "No releases in " + repo : "Couldn't reach GitHub (" + String(status) + ")");
    return;
  }
  String tag = doc["tag_name"] | "";
  String version = tag.startsWith("v") ? tag.substring(1) : tag;
  String url;
  for (JsonObject a : doc["assets"].as<JsonArray>()) {
    if (String(a["name"] | "") == "firmware-" FIRMWARE_ENV ".bin") url = a["browser_download_url"] | "";
  }
  lockData();
  otaStatus.latest = version;
  otaStatus.checkedAt = time(nullptr);
  bool autoOn = settings.autoUpdate;
  unlockData();

  // Switching to another repo installs its latest release, whatever its version number.
  bool switching = !repo.equalsIgnoreCase(from);
  if (version.isEmpty()) { setState("No releases in " + repo); return; }
  if (!switching && !newer(version, FIRMWARE_VERSION)) { setState("Up to date"); return; }
  if (url.isEmpty()) { setState("v" + version + " has no build for this board"); return; }
  if (!autoOn && !force) { setState("v" + version + (switching ? " from " + repo : "") + " is available"); return; }
  install(url, version, repo);
}

void otaTick() {
  bool force = checkRequested;
  if (!force && (int32_t)(millis() - nextCheckMs) < 0) return;
  checkRequested = false;
  lockData();
  bool autoOn = settings.autoUpdate;
  unlockData();
  // With automatic updates off, only the settings page's "Check now" checks.
  if (force || autoOn) check(force);
  nextCheckMs = millis() + CHECK_EVERY_MS;
}
