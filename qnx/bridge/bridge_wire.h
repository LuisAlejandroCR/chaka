// bridge_wire.h: the QNX side of chaka-udp v1 for any CAN frame, as the bridge needs it. The layout is owned by
// firmware/lib/chaka_core/chaka_wire.h; test/test_bridge.cpp checks this file against that code byte for byte.
// Differs from charge_guard/guard_wire.h, which only knows the frames of the battery demo. Pure C, no QNX API.
#pragma once

#include "can_text.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BRIDGE_WIRE_MAX 28u

typedef struct {
    uint8_t bus_state;  // 0 stopped, 1 running, 2 recovering, 3 bus-off
    uint8_t tx_err, rx_err;
    uint32_t rx_frames, tx_frames, dropped;
} gateway_status_t;

typedef enum { BRIDGE_BAD = 0, BRIDGE_FRAME = 2, BRIDGE_STATUS = 4 } bridge_msg_t;

// Each encoder writes one datagram into out (at least BRIDGE_WIRE_MAX bytes) and returns its length.
size_t bridge_wire_hello(uint32_t seq, uint8_t *out);
size_t bridge_wire_can_tx(uint32_t seq, const can_frame_t *f, uint8_t *out);

// Says what the datagram was and fills seq plus frame or status. BRIDGE_BAD must be dropped.
bridge_msg_t bridge_wire_decode(const uint8_t *buf, size_t len, uint32_t *seq, can_frame_t *frame,
                                gateway_status_t *status);

const char *bridge_bus_name(uint8_t bus_state);

#ifdef __cplusplus
}
#endif
