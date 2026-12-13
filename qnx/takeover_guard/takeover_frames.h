// takeover_frames.h: the C side of the takeover demo CAN frames, only what the guard reads and sends.
// The layout is owned by firmware/lib/chaka_core/takeover_frames.h; test/test_takeover.cpp checks this file
// against that code byte for byte. Frames travel as can_frame_t, the type of the bridge's text lines.
#pragma once

#include "../bridge/can_text.h"
#include "takeover_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ID_CAR_STATUS 0x120u
#define ID_PILOT_STATUS 0x121u
#define ID_TAKEOVER_DECISION 0x230u

// Each returns false, with out untouched, unless the id, the length and the ranges are right.
bool takeover_read_car(const can_frame_t *f, car_status_t *out);
bool takeover_read_pilot(const can_frame_t *f, pilot_status_t *out);

// Three bytes, and a fourth one only if it says something: the seconds left of a warning, or the fault still there.
can_frame_t takeover_decision_frame(takeover_verdict_t v, uint8_t counter);

#ifdef __cplusplus
}
#endif
