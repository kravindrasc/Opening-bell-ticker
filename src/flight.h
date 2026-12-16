// The flight tracker: one flight at a time, entered on the settings page (with the owner's own
// Aviationstack key), shown as its own screen while it's on its way.
//
// Aviationstack's free plan allows 100 requests a month, so the flight is checked only as
// often as it needs (see nextCheck in flight.cpp): every few hours before departure, every
// 30 minutes in the air, more often as it nears landing, and not at all once it has landed.
// A flight is about 15-25 requests. Each check is counted, and the checks slow down as the
// month's allowance runs low.
//
// The screen shows from when the flight is found until an hour after it lands (or would have
// landed, if it's cancelled); then the tracker forgets it.
//
// The key, the flight and the count are kept in their own file (/flight.json), not in the
// settings: the settings page never sees the key, and saving the settings never undoes a
// flight added meanwhile.
#pragma once
#include <Arduino.h>
#include <time.h>

enum class FlightPhase : uint8_t {
  None,       // nothing tracked
  Looking,    // tracked, not found yet (or the last check failed)
  Scheduled,  // found, not departed
  EnRoute,
  Landed,
  Cancelled,
  Diverted,
};

struct FlightInfo {
  FlightPhase phase = FlightPhase::None;
  String number;      // as entered, e.g. "B6515"
  String label;       // as shown, e.g. "B6 515"
  String from, to;    // IATA codes, e.g. "JFK", "SJC"
  float fromLat = NAN, fromLon = NAN, toLat = NAN, toLon = NAN;
  time_t depUtc = 0;  // departure: the actual time once it has left, else the estimate, else the schedule
  time_t arrUtc = 0;  // arrival: likewise
  bool departed = false;  // Aviationstack has an actual departure time (or says it's in the air)
  int delayMin = 0;       // the arrival's delay against the schedule, in minutes
  String message;         // for the settings page: how the last check went
  time_t checkedAt = 0;   // the last request
  time_t nextCheckAt = 0; // the next one
  int calls = 0;          // requests this month (Aviationstack's count may differ a little)
};

extern FlightInfo flight;  // read and written under lockData()

void flightLoad();          // at boot: the saved key, flight and last answer
bool flightHasKey();
void flightSetKey(const String& key);  // blank = forget it
void flightTrack(const String& number);  // starts tracking (checks right away); blank = stop
// The fetch task (data.cpp): checks the flight when it's due. Returns ms until it wants to run.
uint32_t refreshFlight();

// The screen is in the rotation: a flight with both airports known, until it expires.
bool flightShown(const FlightInfo& f);
// How far along it is (0 at the gate, 1 landed), by time between departure and arrival.
float flightProgress(const FlightInfo& f, time_t now);
