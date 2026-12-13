// test_guard.cpp: host tests of the guard's pure C files (no QNX needed). Two parts: the charging rule, one
// case per reason, and the bytes, compared with the firmware's own encoder and decoder in chaka_core.
// Run with: make test
#include <cstdio>
#include <cstring>

#include "../guard_policy.h"
#include "../guard_wire.h"
#include "demo_frames.h"

static int failures = 0, checks = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            printf("FAIL %s:%d %s\n", __func__, __LINE__, #cond);         \
        }                                                                 \
    } while (0)

static bool says(guard_policy_t &g, uint64_t now, guard_decision_t d, guard_reason_t r) {
    const guard_verdict_t v = guard_decide(&g, now);
    return v.decision == d && v.reason == r;
}

// A healthy handshake at t=1000: fresh status, no faults, request 1 accepted.
static guard_policy_t healthy() {
    guard_policy_t g;
    guard_init(&g);
    guard_on_request_sent(&g, 1, 1000);
    guard_on_bms_limits(&g, 0);
    guard_on_bms_ack(&g, 1, true);
    guard_on_bms_status(&g, 1, 42, 1000);
    return g;
}

static void starts_blocked() {
    guard_policy_t g;
    guard_init(&g);
    CHECK(says(g, 0, GUARD_BLOCK, GUARD_REASON_BMS_SILENT));       // clock at zero must not look fresh
    CHECK(says(g, 100000, GUARD_BLOCK, GUARD_REASON_BMS_SILENT));
    guard_on_bms_status(&g, 1, 42, 100000);
    CHECK(says(g, 100000, GUARD_BLOCK, GUARD_REASON_NO_ACK));      // talking is not a handshake
}

static void allows_only_with_handshake() {
    guard_policy_t g = healthy();
    CHECK(says(g, 1000, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
    CHECK(says(g, 1499, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
}

static void silence_blocks() {
    guard_policy_t g = healthy();
    CHECK(says(g, 1500, GUARD_BLOCK, GUARD_REASON_BMS_SILENT));    // by the clock alone
    g = healthy();
    CHECK(!guard_on_bms_deadline(&g, 1499));                       // an old pulse loses to a newer status
    CHECK(says(g, 1499, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
    CHECK(guard_on_bms_deadline(&g, 1500));
    CHECK(!g.bms_fresh);
    CHECK(says(g, 1500, GUARD_BLOCK, GUARD_REASON_BMS_SILENT));
    guard_on_bms_status(&g, 1, 42, 1600);
    CHECK(says(g, 1600, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
}

static void fault_blocks() {
    guard_policy_t g = healthy();
    guard_on_bms_limits(&g, 0x01);
    CHECK(says(g, 1000, GUARD_BLOCK, GUARD_REASON_BMS_FAULT));
    guard_on_bms_limits(&g, 0);
    CHECK(says(g, 1000, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
    guard_on_bms_status(&g, GUARD_BMS_STATE_FAULT, 42, 1000);      // the state alone is enough
    CHECK(says(g, 1000, GUARD_BLOCK, GUARD_REASON_BMS_FAULT));
}

static void reject_blocks() {
    guard_policy_t g = healthy();
    guard_on_request_sent(&g, 2, 1100);
    guard_on_bms_ack(&g, 2, false);
    CHECK(says(g, 1100, GUARD_BLOCK, GUARD_REASON_BMS_REJECTED));
    guard_on_request_sent(&g, 3, 1200);
    guard_on_bms_ack(&g, 3, true);
    CHECK(says(g, 1200, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
}

static void late_or_unknown_acks_do_not_allow() {
    guard_policy_t g = healthy();
    guard_on_request_sent(&g, 2, 1100);
    guard_on_request_sent(&g, 3, 1200);
    guard_on_bms_ack(&g, 3, false);
    guard_on_bms_ack(&g, 2, true);                                 // reordered: older than the rejection
    CHECK(says(g, 1200, GUARD_BLOCK, GUARD_REASON_BMS_REJECTED));
    guard_on_bms_ack(&g, 77, true);                                // never asked
    guard_on_bms_ack(&g, 3, true);                                 // a duplicate that changes its mind
    CHECK(says(g, 1200, GUARD_BLOCK, GUARD_REASON_BMS_REJECTED));
}

static void no_ack_blocks() {
    guard_policy_t g = healthy();
    guard_on_request_sent(&g, 2, 1000);
    guard_on_bms_status(&g, 1, 42, 2000);
    CHECK(says(g, 2000, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));     // still inside the window
    guard_on_bms_status(&g, 1, 42, 2001);
    CHECK(says(g, 2001, GUARD_BLOCK, GUARD_REASON_NO_ACK));
    guard_on_request_sent(&g, 3, 2001);
    guard_on_bms_ack(&g, 3, true);
    CHECK(says(g, 2001, GUARD_BLOCK, GUARD_REASON_NO_ACK));        // request 2 is still unanswered
}

static void full_blocks_even_when_rejected() {
    guard_policy_t g = healthy();
    guard_on_bms_status(&g, 1, 99, 1000);
    CHECK(says(g, 1000, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
    guard_on_bms_status(&g, 1, 100, 1000);
    CHECK(says(g, 1000, GUARD_BLOCK, GUARD_REASON_FULL));
    guard_on_request_sent(&g, 2, 1000);
    guard_on_bms_ack(&g, 2, false);                                // what bms_sim does at 100 %
    CHECK(says(g, 1000, GUARD_BLOCK, GUARD_REASON_FULL));
}

static void counter_wraps() {
    guard_policy_t g;
    guard_init(&g);
    uint64_t now = 0;
    uint8_t counter = 0;
    for (int i = 0; i < 600; i++, now += 500) {                    // more than two turns of the 8-bit counter
        guard_on_request_sent(&g, ++counter, now);
        if (i >= 150 && i < 350) {                                 // a long stretch with no answers
            guard_on_bms_status(&g, 1, 42, now);
            if (i > 153) CHECK(says(g, now, GUARD_BLOCK, GUARD_REASON_NO_ACK));
            continue;
        }
        guard_on_bms_ack(&g, counter, true);
        guard_on_bms_status(&g, 1, 42, now);
        if (i < 150 || i > 357) CHECK(says(g, now, GUARD_ALLOW, GUARD_REASON_HANDSHAKE));
    }
}

static void sent_bytes_match_firmware() {
    uint8_t ours[64], theirs[64];
    size_t n = wire_hello(0x01020304, ours);
    CHECK(n == chaka::encode_hello(0x01020304, theirs, sizeof theirs) && memcmp(ours, theirs, n) == 0);

    chaka::ChargeRequest r;
    r.cmd = chaka::ChargeCmd::Start;
    r.current_da = 0x1234;
    r.counter = 200;
    n = wire_charge_request(7, 0x1234, 200, ours);
    CHECK(n == chaka::encode_frame(chaka::MsgType::CanTx, 7, chaka::pack(r), theirs, sizeof theirs) &&
          memcmp(ours, theirs, n) == 0);

    const guard_reason_t reasons[] = {GUARD_REASON_BMS_SILENT, GUARD_REASON_BMS_FAULT, GUARD_REASON_BMS_REJECTED,
                                      GUARD_REASON_NO_ACK, GUARD_REASON_FULL, GUARD_REASON_HANDSHAKE};
    const chaka::Reason fw[] = {chaka::Reason::BmsSilent, chaka::Reason::BmsFault, chaka::Reason::BmsRejected,
                                chaka::Reason::NoAck, chaka::Reason::Full, chaka::Reason::Handshake};
    for (int i = 0; i < 6; i++) {
        chaka::GuardDecision d;
        d.decision = reasons[i] == GUARD_REASON_HANDSHAKE ? chaka::Decision::Allow : chaka::Decision::Block;
        d.reason = fw[i];
        d.counter = 9;
        const uint8_t dec = reasons[i] == GUARD_REASON_HANDSHAKE ? GUARD_ALLOW : GUARD_BLOCK;
        n = wire_guard_decision(8, dec, static_cast<uint8_t>(reasons[i]), 9, ours);
        CHECK(n == chaka::encode_frame(chaka::MsgType::CanTx, 8, chaka::pack(d), theirs, sizeof theirs) &&
              memcmp(ours, theirs, n) == 0);
    }
}

static size_t from_gateway(const chaka::CanFrame &f, uint8_t *buf) {
    return chaka::encode_frame(chaka::MsgType::CanRx, 5, f, buf, 64);
}

static void received_bytes_match_firmware() {
    uint8_t buf[64];
    wire_msg_t m;
    chaka::BmsStatus s;
    s.state = chaka::BmsState::Fault;
    s.soc_pct = 87;
    bms_status_t st;
    CHECK(wire_decode(buf, from_gateway(chaka::pack(s), buf), &m) && m.seq == 5);
    CHECK(wire_bms_status(&m, &st) && st.state == GUARD_BMS_STATE_FAULT && st.soc_pct == 87);

    chaka::BmsLimits l;
    l.faults = chaka::kFaultCellImbalance;
    bms_limits_t li;
    CHECK(wire_decode(buf, from_gateway(chaka::pack(l), buf), &m) && wire_bms_limits(&m, &li) && li.faults == 4);
    CHECK(!wire_bms_status(&m, &st));

    chaka::BmsAck a;
    a.counter = 33;
    a.result = chaka::AckResult::Accept;
    bms_ack_t ack;
    CHECK(wire_decode(buf, from_gateway(chaka::pack(a), buf), &m) && wire_bms_ack(&m, &ack));
    CHECK(ack.counter == 33 && ack.accepted);
    a.result = chaka::AckResult::Reject;
    CHECK(wire_decode(buf, from_gateway(chaka::pack(a), buf), &m) && wire_bms_ack(&m, &ack) && !ack.accepted);

    chaka::GatewayStatus gs;
    CHECK(wire_decode(buf, chaka::encode_status(6, gs, buf, sizeof buf), &m) && m.type == WIRE_STATUS);
}

static void malformed_datagrams_are_dropped() {
    uint8_t buf[64];
    wire_msg_t m;
    chaka::BmsStatus s;
    const size_t n = from_gateway(chaka::pack(s), buf);
    for (size_t len = 0; len < 64; len++) CHECK(wire_decode(buf, len, &m) == (len == n));
    for (int i = 0; i < 4; i++) {                                  // magic, version and type
        const uint8_t keep = buf[i];
        buf[i] = 0xEE;
        CHECK(!wire_decode(buf, n, &m));
        buf[i] = keep;
    }
    buf[12] = 9;                                                   // dlc over 8
    CHECK(!wire_decode(buf, n, &m));
    from_gateway(chaka::pack(s), buf);
    buf[13] = 4;                                                   // a BMS state that does not exist
    bms_status_t st;
    CHECK(wire_decode(buf, n, &m) && !wire_bms_status(&m, &st));
    buf[13] = 1;
    buf[11] = 0x80;                                                // same id, but extended: not our frame
    CHECK(wire_decode(buf, n, &m) && !wire_bms_status(&m, &st));
}

int main() {
    starts_blocked();
    allows_only_with_handshake();
    silence_blocks();
    fault_blocks();
    reject_blocks();
    late_or_unknown_acks_do_not_allow();
    no_ack_blocks();
    full_blocks_even_when_rejected();
    counter_wraps();
    sent_bytes_match_firmware();
    received_bytes_match_firmware();
    malformed_datagrams_are_dropped();
    printf("test_guard: 12 tests, %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
