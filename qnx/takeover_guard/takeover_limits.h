// takeover_limits.h: every threshold of the takeover guard, in one file. Bench values for a toy car on a table:
// first guesses to be adjusted with measurements of the real sensors, not numbers for a real vehicle.
#pragma once

#define TAKEOVER_STOP_MM 300u      // an obstacle closer than this stops the car
#define TAKEOVER_AGREE_MM 150u     // the two sensors agree while they differ by no more than this
#define TAKEOVER_RANGE_MM 1200u    // farther readings count as this: the laser sees less far than the ultrasound
#define TAKEOVER_CONFIDENCE 70u    // the autopilot must be at least this sure, in %
#define TAKEOVER_SILENCE_MS 500u   // car and pilot talk every 100 ms; this old means silent
#define TAKEOVER_SETTLE_MS 500u    // a fault is gone, and the autopilot drives (again), after this long with all fine
#define TAKEOVER_UNDO_MS 1000u     // a press this soon after the one that gave the car back undoes it, as in the car; and
                                   // this soon after the one that answered a warning, it gives nothing back
#define TAKEOVER_DISAGREE_MS 500u  // the sensors may disagree for this long in all, as STOP; then it is a fault

// The warning follows the order of UN Regulation No. 157 (automated lane keeping), series 01. chaka is not certified and
// does not claim to comply with it. They are part of the rule, not measurements.
#define TAKEOVER_WARN_MS 10000u    // 5.4.4.1: the car goes on driving, and does not stop for this fault before this long
#define TAKEOVER_TELL_MS 500u      // added to it: the car and the box hear of a warning late, or lose its first two frames
#define TAKEOVER_RAISE_MS 4000u    // 5.4.3 and 6.4.1: with no answer, the warning is stronger at the latest after this
