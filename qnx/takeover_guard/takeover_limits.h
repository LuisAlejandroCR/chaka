// takeover_limits.h: every threshold of the takeover guard, in one file. Bench values for a toy car on a table:
// first guesses to be adjusted with measurements of the real sensors, not numbers for a real vehicle.
#pragma once

#define TAKEOVER_STOP_MM 300u      // an obstacle closer than this stops the car
#define TAKEOVER_AGREE_MM 150u     // the two sensors agree while they differ by no more than this
#define TAKEOVER_RANGE_MM 1200u    // farther readings count as this: the laser sees less far than the ultrasound
#define TAKEOVER_CONFIDENCE 70u    // the autopilot must be at least this sure, in %
#define TAKEOVER_SILENCE_MS 500u   // car and pilot talk every 100 ms; this old means silent
#define TAKEOVER_SETTLE_MS 500u    // a fault is gone, and the autopilot drives (again), after this long with all fine
#define TAKEOVER_UNDO_MS 1000u     // a press this soon after the one that gave the car back undoes it, as in the car
#define TAKEOVER_DISAGREE_MS 500u  // the sensors may disagree for this long in all, as STOP; then it is DRIVER
