// Settings web page + JSON API, served by the device on the home network.
#pragma once

void webBegin();  // starts the web server on its own task
// Set by the web page's brightness slider so the panel previews changes immediately.
extern volatile int previewBrightness;  // -1 = none
// True while night mode is dimming the panel (defined in main.cpp).
bool isNightNow();
// Frames per second during the last slide transition (defined in main.cpp).
extern volatile float lastScrollFps;
extern volatile float lastScrollMaxGapMs;
