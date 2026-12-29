#include "netwatch.h"
#include "netpolicy.h"
#include "data.h"
#include "diag.h"
#include "ota.h"
#include <WiFi.h>
#include <esp_attr.h>

static volatile uint32_t fails = 0, firstFail = 0, beat = 0, reconnects = 0;

// Restarts made for the current trouble: kept through a restart (but not a power cut).
static const uint32_t MAGIC = 0x4E457457;
RTC_NOINIT_ATTR static uint32_t restartMagic;
RTC_NOINIT_ATTR static uint32_t restarts;

void netBeat() { beat = millis(); }
uint32_t netFails() { return fails; }
uint32_t netReconnects() { return reconnects; }
uint32_t netRestarts() { return restartMagic == MAGIC ? restarts : 0; }

void netResult(bool ok) {
  netBeat();
  if (ok) {
    if (fails >= NetPolicy::MIN_FAILS) diagMark("net: working again");
    fails = 0;
    restarts = 0;
    restartMagic = MAGIC;
  } else {
    if (fails == 0) firstFail = millis();
    fails = fails + 1;
  }
}

static void watch(void*) {
  NetPolicy policy;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(5000));
    lockData();
    bool installing = otaStatus.installing;
    unlockData();
    if (installing) { netBeat(); continue; }  // (a firmware download has its own timeouts)

    bool up = WiFi.status() == WL_CONNECTED;
    uint32_t b = beat, f = fails, ff = firstFail;  // (read before the clock, so none is ahead of it)
    NetPolicy::Action a = policy.step(millis(), up, f, ff, b, netRestarts());
    if (a == NetPolicy::Reconnect) {
      reconnects = reconnects + 1;
      if (reconnects <= 5 || reconnects % 30 == 0) diagMark("net: %s, reconnecting (%lu)", policy.why, (unsigned long)reconnects);
      WiFi.reconnect();
      requestRefresh();  // fetch as soon as it's back
    } else if (a == NetPolicy::Restart) {
      uint32_t n = netRestarts() + 1;
      restartMagic = MAGIC;
      restarts = n;
      diagMark("net: %s, restarting (%lu)", policy.why, (unsigned long)n);
      WiFi.disconnect();  // tell the router we're leaving, so it lets us straight back in
      delay(200);
      ESP.restart();
    }
  }
}

void netWatchBegin() {
  if (restartMagic != MAGIC) { restartMagic = MAGIC; restarts = 0; }  // (after a power cut it's noise)
  netBeat();
  xTaskCreatePinnedToCore(watch, "netwatch", 4096, nullptr, 1, nullptr, 0);
}
