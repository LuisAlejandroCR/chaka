// takeover_frames.c: reads the car and autopilot frames and builds the decision frame (see takeover_frames.h).
// Little-endian. A frame with the wrong id, length or range is refused.
#include "takeover_frames.h"

#define LASER_VALID 0x01u
#define ULTRASONIC_VALID 0x02u
#define OBSTACLE_CUT 0x08u
#define ASKS_BY_ITSELF 0x10u
#define RAISED 0x80u

static bool is(const can_frame_t *f, uint32_t id, uint8_t dlc) {
    return !f->extended && !f->remote && f->id == id && f->dlc == dlc;
}

bool takeover_read_car(const can_frame_t *f, car_status_t *out) {
    if (!is(f, ID_CAR_STATUS, 7) || f->data[5] > DRIVER_GIVE_BACK) return false;
    out->laser_mm = (uint16_t)(f->data[0] | f->data[1] << 8);
    out->ultrasonic_mm = (uint16_t)(f->data[2] | f->data[3] << 8);
    out->laser_valid = (f->data[4] & LASER_VALID) != 0;
    out->ultrasonic_valid = (f->data[4] & ULTRASONIC_VALID) != 0;
    out->driver = (driver_request_t)f->data[5];
    out->counter = f->data[6];
    out->obstacle_cut = (f->data[4] & OBSTACLE_CUT) != 0;
    out->asks_by_itself = (f->data[4] & ASKS_BY_ITSELF) != 0;
    return true;
}

bool takeover_read_pilot(const can_frame_t *f, pilot_status_t *out) {
    if (!is(f, ID_PILOT_STATUS, 2) || f->data[0] > 100) return false;
    out->confidence_pct = f->data[0];
    out->counter = f->data[1];
    return true;
}

can_frame_t takeover_decision_frame(takeover_verdict_t v, uint8_t counter) {
    const uint8_t more = v.decision == TAKEOVER_WARNING  ? (uint8_t)(v.seconds_left | (v.raised ? RAISED : 0))
                         : v.decision == TAKEOVER_DRIVER ? (uint8_t)v.still_wrong
                                                         : 0;
    return (can_frame_t){.id = ID_TAKEOVER_DECISION,
                         .dlc = 5,
                         .data = {(uint8_t)v.decision, (uint8_t)v.reason, counter, more, v.heard}};
}
