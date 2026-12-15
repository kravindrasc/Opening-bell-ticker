// Automatic firmware updates from GitHub releases.
//
// A GitHub Action (.github/workflows/release.yml) builds each new FIRMWARE_VERSION and
// publishes it as a release with one .bin per board, e.g. firmware-esp32s3_n16r8.bin.
// The ticker asks GitHub for the latest release every 6 hours (first check a few minutes
// after boot) and, when it's newer than what's running, downloads it, installs it and
// restarts. The settings page can also check right away.
#pragma once
#include <Arduino.h>

// The original project. settings.updateRepo can point at a fork instead (any public GitHub
// repo whose releases carry the same .bin files, e.g. one forked from this one).
#define OTA_DEFAULT_REPO "kravindrasc/Opening-bell-ticker"
// "owner/name" as GitHub allows them: letters, digits, '-', '_' and '.' (no other characters).
bool otaValidRepo(const String& repo);

struct OtaStatus {
  String state = "Not checked yet";  // shown on the settings page
  String latest;                     // newest release seen, e.g. "0.4.2"
  time_t checkedAt = 0;              // last successful check (0 = never)
  bool installing = false;
  float progress = 0;                // 0-1 while installing
};

extern OtaStatus otaStatus;  // guarded by lockData()/unlockData()

// Called from the data task every loop. Checks when it's due (or when asked to), and
// installs a newer release. After switching to another repo (settings.updateRepo differs from
// settings.updateFrom), its latest release is installed whatever its version number. Network I/O: data task only. Doesn't return if it installs.
void otaTick();
// Ask for a check now (from the settings page); a newer release is installed even if
// automatic updates are off.
void otaRequestCheck();
