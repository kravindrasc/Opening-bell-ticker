// Automatic firmware updates from GitHub releases.
//
// A GitHub Action (.github/workflows/release.yml) builds each new FIRMWARE_VERSION and
// publishes it as a release with one .bin per board, e.g. firmware-esp32s3_n16r8.bin.
// The ticker asks GitHub for the latest release every 6 hours (first check a few minutes
// after boot) and, when it's newer than what's running, downloads it, installs it and
// restarts. The settings page can also check right away.
#pragma once
#include <Arduino.h>

#define OTA_REPO "kravindrasc/Opening-bell-ticker"

struct OtaStatus {
  String state = "Not checked yet";  // shown on the settings page
  String latest;                     // newest release seen, e.g. "0.4.2"
  time_t checkedAt = 0;              // last successful check (0 = never)
  bool installing = false;
  float progress = 0;                // 0-1 while installing
};

extern OtaStatus otaStatus;  // guarded by lockData()/unlockData()

// Called from the data task every loop. Checks when it's due (or when asked to), and
// installs a newer release. Network I/O: data task only. Doesn't return if it installs.
void otaTick();
// Ask for a check now (from the settings page); a newer release is installed even if
// automatic updates are off.
void otaRequestCheck();
