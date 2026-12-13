// guard_policy.c: the charging rule itself (see guard_policy.h). guard_decide() is the one place in chaka
// where "may this battery be charged?" is answered; the gateway only carries the answer, and its screen does not show it.
#include "guard_policy.h"

#include <string.h>

void guard_init(guard_policy_t *g) { memset(g, 0, sizeof *g); }

static bool bms_window_over(const guard_policy_t *g, uint64_t now_ms) {
    return now_ms - g->bms_ms >= GUARD_BMS_WINDOW_MS;
}

void guard_on_bms_status(guard_policy_t *g, uint8_t state, uint8_t soc_pct, uint64_t now_ms) {
    g->bms_fresh = true;
    g->bms_ms = now_ms;
    g->bms_state = state;
    g->soc_pct = soc_pct;
}

void guard_on_bms_limits(guard_policy_t *g, uint8_t faults) { g->faults = faults; }

void guard_on_request_sent(guard_policy_t *g, uint8_t counter, uint64_t now_ms) {
    g->pending[counter] = true;
    g->sent_ms[counter] = now_ms;
}

void guard_on_bms_ack(guard_policy_t *g, uint8_t counter, bool accepted) {
    if (!g->pending[counter]) return;  // never asked, already answered, or too old to count
    g->pending[counter] = false;
    // UDP may reorder: a late answer to an older request must not replace the answer to a newer one.
    if (g->ack_seen && g->sent_ms[counter] < g->ack_sent_ms) return;
    g->ack_seen = true;
    g->ack_accepted = accepted;
    g->ack_sent_ms = g->sent_ms[counter];
}

bool guard_on_bms_deadline(guard_policy_t *g, uint64_t now_ms) {
    if (!bms_window_over(g, now_ms)) return false;
    g->bms_fresh = false;
    return true;
}

static bool request_overdue(guard_policy_t *g, uint64_t now_ms) {
    bool overdue = false;
    for (int i = 0; i < 256; i++) {
        if (!g->pending[i]) continue;
        const uint64_t age = now_ms - g->sent_ms[i];
        if (age > GUARD_ACK_FORGET_MS) g->pending[i] = false;
        else if (age > GUARD_ACK_WINDOW_MS) overdue = true;
    }
    return overdue;
}

static guard_verdict_t block(guard_reason_t why) { return (guard_verdict_t){GUARD_BLOCK, why}; }

guard_verdict_t guard_decide(guard_policy_t *g, uint64_t now_ms) {
    const bool overdue = request_overdue(g, now_ms);
    if (!g->bms_fresh || bms_window_over(g, now_ms)) return block(GUARD_REASON_BMS_SILENT);
    if (g->faults != 0 || g->bms_state == GUARD_BMS_STATE_FAULT) return block(GUARD_REASON_BMS_FAULT);
    // Before the ack checks: a full battery also rejects requests, and "full" is the useful reason.
    if (g->soc_pct >= GUARD_SOC_FULL) return block(GUARD_REASON_FULL);
    if (g->ack_seen && !g->ack_accepted) return block(GUARD_REASON_BMS_REJECTED);
    if (!g->ack_seen || overdue) return block(GUARD_REASON_NO_ACK);
    return (guard_verdict_t){GUARD_ALLOW, GUARD_REASON_HANDSHAKE};
}

const char *guard_decision_name(guard_decision_t d) { return d == GUARD_ALLOW ? "ALLOW" : "BLOCK"; }

const char *guard_reason_name(guard_reason_t r) {
    switch (r) {
        case GUARD_REASON_BMS_SILENT: return "BMS silent";
        case GUARD_REASON_BMS_FAULT: return "BMS fault";
        case GUARD_REASON_BMS_REJECTED: return "BMS rejected";
        case GUARD_REASON_NO_ACK: return "no BMS ack";
        case GUARD_REASON_FULL: return "battery full";
        case GUARD_REASON_HANDSHAKE: return "BMS handshake ok";
    }
    return "unknown";
}
