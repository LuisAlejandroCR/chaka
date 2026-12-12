// bridge_wire.c: encoder and decoder of the datagrams between the bridge and the gateway (see bridge_wire.h).
// Little-endian. Every length is checked before a byte is read.
#include "bridge_wire.h"

#include <string.h>

#define HEADER_LEN 8u
#define HELLO_TYPE 1u
#define CAN_RX_TYPE 2u
#define CAN_TX_TYPE 3u
#define STATUS_TYPE 4u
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
    p[2] = 1;  // version
    p[3] = type;
    put_u32(p + 4, seq);
}

size_t bridge_wire_hello(uint32_t seq, uint8_t *out) {
    put_header(out, HELLO_TYPE, seq);
    return HEADER_LEN;
}

size_t bridge_wire_can_tx(uint32_t seq, const can_frame_t *f, uint8_t *out) {
    put_header(out, CAN_TX_TYPE, seq);
    put_u32(out + HEADER_LEN, f->id | (f->extended ? ID_EXTENDED : 0) | (f->remote ? ID_REMOTE : 0));
    out[HEADER_LEN + 4] = f->dlc;
    memset(out + HEADER_LEN + 5, 0, 8);
    if (!f->remote) memcpy(out + HEADER_LEN + 5, f->data, f->dlc);
    return HEADER_LEN + 13;
}

static bool decode_frame(const uint8_t *p, can_frame_t *f) {
    const uint32_t word = get_u32(p);
    memset(f, 0, sizeof *f);
    f->extended = (word & ID_EXTENDED) != 0;
    f->remote = (word & ID_REMOTE) != 0;
    f->id = word & 0x1FFFFFFFu;
    f->dlc = p[4];
    if (f->dlc > 8 || (!f->extended && f->id > 0x7FFu)) return false;
    if (!f->remote) memcpy(f->data, p + 5, f->dlc);
    return true;
}

bridge_msg_t bridge_wire_decode(const uint8_t *buf, size_t len, uint32_t *seq, can_frame_t *frame,
                                gateway_status_t *status) {
    if (len < HEADER_LEN || buf[0] != 'C' || buf[1] != 'H' || buf[2] != 1) return BRIDGE_BAD;
    const uint8_t *p = buf + HEADER_LEN;
    *seq = get_u32(buf + 4);
    if (buf[3] == CAN_RX_TYPE && len == HEADER_LEN + 13) return decode_frame(p, frame) ? BRIDGE_FRAME : BRIDGE_BAD;
    if (buf[3] == STATUS_TYPE && len == HEADER_LEN + 20) {
        status->bus_state = p[0];
        status->tx_err = p[1];
        status->rx_err = p[2];
        status->rx_frames = get_u32(p + 4);
        status->tx_frames = get_u32(p + 8);
        status->dropped = get_u32(p + 12);
        return BRIDGE_STATUS;
    }
    return BRIDGE_BAD;
}

const char *bridge_bus_name(uint8_t bus_state) {
    static const char *const names[] = {"stopped", "running", "recovering", "bus-off"};
    return bus_state < 4 ? names[bus_state] : "unknown";
}
