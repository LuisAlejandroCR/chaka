// guard_policy.h: the charging rule of chaka, "no handshake, no charge", as pure C with no QNX API.
// The caller feeds it what the battery said and the current time; it answers ALLOW or BLOCK and why.
// Anything missing, late or unknown is BLOCK. Tested on the host by test/test_guard.cpp.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GUARD_BMS_WINDOW_MS 500u     // BMS_STATUS comes every 100 ms; this old means the battery went silent
#define GUARD_ACK_WINDOW_MS 1000u    // every charge request must be answered within this time
#define GUARD_ACK_FORGET_MS 3000u    // an unanswered request keeps blocking until it is this old
#define GUARD_SOC_FULL 100u

// Same values as Decision, Reason and BmsState in firmware/lib/chaka_core/demo_frames.h.
typedef enum { GUARD_BLOCK = 0, GUARD_ALLOW = 1 } guard_decision_t;

typedef enum {
    GUARD_REASON_BMS_SILENT = 1,
    GUARD_REASON_BMS_FAULT = 2,
    GUARD_REASON_BMS_REJECTED = 3,
    GUARD_REASON_NO_ACK = 4,
    GUARD_REASON_FULL = 5,
    GUARD_REASON_HANDSHAKE = 6,
} guard_reason_t;

#define GUARD_BMS_STATE_FAULT 3u

typedef struct {
    guard_decision_t decision;
    guard_reason_t reason;
} guard_verdict_t;

typedef struct {
    bool bms_fresh;          // set by a BMS_STATUS, cleared when its deadline expires
    uint64_t bms_ms;         // when the last BMS_STATUS arrived
    uint8_t bms_state;
    uint8_t soc_pct;
    uint8_t faults;          // fault bits of the last BMS_LIMITS
    bool pending[256];       // by request counter: sent and not answered yet
    uint64_t sent_ms[256];
    bool ack_seen;
    bool ack_accepted;       // answer to the newest request that was answered
    uint64_t ack_sent_ms;    // when that request was sent
} guard_policy_t;

void guard_init(guard_policy_t *g);
void guard_on_bms_status(guard_policy_t *g, uint8_t state, uint8_t soc_pct, uint64_t now_ms);
void guard_on_bms_limits(guard_policy_t *g, uint8_t faults);
void guard_on_request_sent(guard_policy_t *g, uint8_t counter, uint64_t now_ms);
void guard_on_bms_ack(guard_policy_t *g, uint8_t counter, bool accepted);

// The silence deadline expired. Returns true if the battery is now silent, false if a newer BMS_STATUS won.
bool guard_on_bms_deadline(guard_policy_t *g, uint64_t now_ms);

guard_verdict_t guard_decide(guard_policy_t *g, uint64_t now_ms);

const char *guard_decision_name(guard_decision_t d);
const char *guard_reason_name(guard_reason_t r);

#ifdef __cplusplus
}
#endif
