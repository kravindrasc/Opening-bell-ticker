// Keeps the ticker online. The ESP32's WiFi library reconnects by itself after most drops, but
// gives up after some (a refused login, being moved by a mesh network), and can't tell when
// WiFi is up but nothing gets through. This watches for both: see netpolicy.h for when it
// reconnects or restarts.
#pragma once
#include <Arduino.h>

void netWatchBegin();       // once WiFi is connected
void netResult(bool ok);    // after each request: true if a server answered at all
void netBeat();             // the fetch task is alive
uint32_t netFails();        // requests failed in a row
uint32_t netReconnects();   // reconnects made since boot
uint32_t netRestarts();     // restarts made for the current trouble (0 once a request works)
