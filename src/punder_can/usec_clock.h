// usec_clock.h
// A 64-bit microsecond clock for libcanard, built from a 32-bit millisecond
// counter such as Arduino's millis() or an STM32 HAL tick. The millisecond
// counter wraps every ~49.7 days; this clock doesn't, as long as it is
// advanced at least once per wrap. libcanard needs a monotonic timestamp for
// every received frame and for canardCleanupStaleTransfers().
//
// No framework dependency: the caller passes in the current time.
#pragma once

#include <stdint.h>

namespace punder_can {

class UsecClock {
public:
  // Starts the clock at `nowMs`. The first reading is 1 us, never 0.
  void reset(uint32_t nowMs) {
    fLastMs = nowMs;
    fUsec = 1;
  }

  // Advances to `nowMs` and returns the time in microseconds. Elapsed time is
  // the unsigned difference from the last call, so a wrap of the millisecond
  // counter between calls counts correctly.
  uint64_t advance(uint32_t nowMs) {
    fUsec += (uint64_t)(uint32_t)(nowMs - fLastMs) * 1000u;
    fLastMs = nowMs;
    return fUsec;
  }

  // The last value advance() returned, without advancing.
  uint64_t now() const { return fUsec; }

private:
  uint32_t fLastMs = 0;
  uint64_t fUsec = 1;
};

}  // namespace punder_can
