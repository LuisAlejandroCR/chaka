// takeover_policy.h: who drives, AUTO, STOP, TAKEOVER or DRIVER, as pure C with no QNX API.
// The caller feeds it what the car and the autopilot said and the current time; it answers who drives and why.
// When something fails in AUTO and a sensor still watches the road, it is TAKEOVER: the autopilot goes on driving and the
// person is warned for TAKEOVER_WARN_MS. It ends in DRIVER, with the button or without it, also if the fault fixes itself.
// Anything worse, or something in the way meanwhile, is DRIVER at once. It stays DRIVER until a person presses the
// driver's button: a fault that fixes itself never gives the car back. An obstacle, or sensors that disagree for a moment
// as it comes and goes, is STOP, and STOP ends by itself. The numbers are in takeover_limits.h.
// Tested on the host by test/test_takeover.cpp.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Same values as Takeover, TakeoverReason and DriverRequest in firmware/lib/chaka_core/takeover_frames.h.
typedef enum { TAKEOVER_DRIVER = 0, TAKEOVER_AUTO = 1, TAKEOVER_STOP = 2, TAKEOVER_WARNING = 3 } takeover_decision_t;

typedef enum {
    REASON_NONE = 0,  // never the reason of an answer
    REASON_DRIVER_TOOK = 1,
    REASON_CAR_SILENT = 2,
    REASON_SENSOR_MISSING = 3,
    REASON_SENSORS_DISAGREE = 4,
    REASON_PILOT_SILENT = 5,
    REASON_LOW_CONFIDENCE = 6,
    REASON_OBSTACLE = 7,
    REASON_PATH_CLEAR = 8,
    REASON_NOBODY_TOOK = 9,  // the warning ran out with no answer; it stays until somebody presses the button
} takeover_reason_t;

typedef enum { DRIVER_NONE = 0, DRIVER_TAKE = 1, DRIVER_GIVE_BACK = 2 } driver_request_t;

typedef struct {
    uint16_t laser_mm, ultrasonic_mm;
    bool laser_valid, ultrasonic_valid;
    driver_request_t driver;
    uint8_t counter;
    bool obstacle_cut;  // it cut its wheels for an obstacle that may not be in these distances any more
    bool asks_by_itself;  // its TAKE is not a press, the car lost the decisions: it takes the car and answers no warning
} car_status_t;

typedef struct {
    uint8_t confidence_pct;
    uint8_t counter;
} pilot_status_t;

typedef struct {
    takeover_decision_t decision;
    takeover_reason_t reason;
    takeover_reason_t still_wrong;  // DRIVER after a warning: the fault that is still there, so the button does nothing
    uint8_t seconds_left;           // TAKEOVER: rounded up, so never 0
    bool raised;                    // TAKEOVER: nobody answered for TAKEOVER_RAISE_MS
    uint8_t heard;                  // the counter of the last car frame that counted for this answer
} takeover_verdict_t;

// A periodic sender: alive until its deadline expires. Zeroed means never heard, which is silent.
typedef struct {
    bool heard, fresh;
    uint8_t counter;
    uint64_t at_ms;
} takeover_sender_t;

typedef struct {
    takeover_sender_t car, pilot;
    car_status_t last_car;
    pilot_status_t last_pilot;
    bool driver_has_control;     // from the start, and after every DRIVER, until the driver gives it back
    bool give_back_spent;        // the car repeats a request in every frame: only its first GIVE_BACK is a press
    uint64_t given_back_ms;      // when the driver gave the car back; it counts only while driver_has_control is false
    bool settling;               // nothing is wrong, but not yet for TAKEOVER_SETTLE_MS
    uint64_t settling_since_ms;
    bool agreeing;               // the two sensors, and since when they agree or disagree
    uint64_t agreeing_since_ms;
    uint64_t disagreed_ms;       // in all, before that: see disagreed_for_long()
    takeover_verdict_t refused;  // what is answered until things settle
    bool driving;                // the last answer was AUTO, and nothing came inside the limit since
    bool warning;                // TAKEOVER, since when, and what for
    uint64_t warned_since_ms;
    takeover_reason_t warned_for;
    takeover_reason_t ended;     // how the last warning ended: DRIVER_TOOK or NOBODY_TOOK. NONE once that is told
    uint64_t answered_ms;        // when a press answered a warning that had run out
} takeover_policy_t;

void takeover_init(takeover_policy_t *t);

// Both return false, and the frame does not count as a sign of life, if it only repeats the previous counter.
// Each frame is judged as it arrives: a fault counts even if the next frame, in the same read, is fine again.
// A GIVE_BACK counts once, and only while the answer is DRIVER with nothing wrong: with a fault still there, or just gone,
// it gives nothing back, now or later. During a warning any press takes the car. After a warning that nobody answered, the
// first press only says that somebody is there, and it does not matter if the car said TAKE for it because it still rolled:
// whoever presses to end the noise never sets the car off.
bool takeover_on_car(takeover_policy_t *t, const car_status_t *car, uint64_t now_ms);
bool takeover_on_pilot(takeover_policy_t *t, const pilot_status_t *pilot, uint64_t now_ms);

// A silence deadline expired. Returns true if that sender is now silent, false if a newer frame won the race.
bool takeover_on_deadline(takeover_sender_t *sender, uint64_t now_ms);

takeover_verdict_t takeover_decide(takeover_policy_t *t, uint64_t now_ms);

const char *takeover_decision_name(takeover_decision_t d);
const char *takeover_reason_name(takeover_reason_t r);

#ifdef __cplusplus
}
#endif
