// guard_wire.c: encoder and decoder of the datagrams the guard exchanges with the gateway (see guard_wire.h).
// Little-endian. Every length is checked before a byte is read.
#include "guard_wire.h"

#include <string.h>

#define HEADER_LEN 8u
#define VERSION 1u
#define ID_EXTENDED 0x80000000u
#define ID_REMOTE 0x40000000u

static void put_u32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t get_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_header(uint8_t *p, uint8_t type, uint32_t seq) {
    p[0] = 'C';
    p[1] = 'H';
    p[2] = VERSION;
    p[3] = type;
    put_u32(p + 4, seq);
}

static size_t put_can_tx(uint32_t seq, uint32_t id, const uint8_t *data, uint8_t dlc, uint8_t *out) {
    put_header(out, WIRE_CAN_TX, seq);
    put_u32(out + HEADER_LEN, id);
    out[HEADER_LEN + 4] = dlc;
    memset(out + HEADER_LEN + 5, 0, 8);
    memcpy(out + HEADER_LEN + 5, data, dlc);
    return WIRE_FRAME_LEN;
}

size_t wire_hello(uint32_t seq, uint8_t *out) {
    put_header(out, WIRE_HELLO, seq);
    return WIRE_HELLO_LEN;
}

size_t wire_charge_request(uint32_t seq, uint16_t current_da, uint8_t counter, uint8_t *out) {
    const uint8_t data[4] = {1 /* start */, (uint8_t)current_da, (uint8_t)(current_da >> 8), counter};
    return put_can_tx(seq, ID_CHARGE_REQUEST, data, sizeof data, out);
}

size_t wire_guard_decision(uint32_t seq, uint8_t decision, uint8_t reason, uint8_t counter, uint8_t *out) {
    const uint8_t data[3] = {decision, reason, counter};
    return put_can_tx(seq, ID_GUARD_DECISION, data, sizeof data, out);
}

bool wire_decode(const uint8_t *buf, size_t len, wire_msg_t *out) {
    if (len < HEADER_LEN || buf[0] != 'C' || buf[1] != 'H' || buf[2] != VERSION) return false;
    memset(out, 0, sizeof *out);
    out->type = buf[3];
    out->seq = get_u32(buf + 4);
    if (out->type == WIRE_STATUS) return len == WIRE_STATUS_LEN;
    if (out->type != WIRE_CAN_RX || len != WIRE_FRAME_LEN) return false;

    const uint32_t word = get_u32(buf + HEADER_LEN);
    const uint8_t dlc = buf[HEADER_LEN + 4];
    if (dlc > 8) return false;
    if (word & (ID_EXTENDED | ID_REMOTE)) return true;  // valid traffic, but not a demo frame: id stays 0
    if (word > 0x7FFu) return false;
    out->id = word;
    out->dlc = dlc;
    memcpy(out->data, buf + HEADER_LEN + 5, dlc);
    return true;
}

static bool is(const wire_msg_t *m, uint32_t id, uint8_t dlc) {
    return m->type == WIRE_CAN_RX && m->id == id && m->dlc == dlc;
}

bool wire_bms_status(const wire_msg_t *m, bms_status_t *out) {
    if (!is(m, ID_BMS_STATUS, 8) || m->data[0] > 3) return false;
    out->state = m->data[0];
    out->soc_pct = m->data[1];
    return true;
}

bool wire_bms_limits(const wire_msg_t *m, bms_limits_t *out) {
    if (!is(m, ID_BMS_LIMITS, 5)) return false;
    out->faults = m->data[4];
    return true;
}

bool wire_bms_ack(const wire_msg_t *m, bms_ack_t *out) {
    if (!is(m, ID_BMS_ACK, 3) || m->data[1] > 1) return false;
    out->counter = m->data[0];
    out->accepted = m->data[1] == 0;
    return true;
}
