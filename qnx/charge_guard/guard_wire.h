// guard_wire.h: the C side of chaka-udp v1 and of the demo CAN frames, only what the guard sends and reads.
// The layout is owned by firmware/lib/chaka_core (chaka_wire.h, demo_frames.h); test/test_guard.cpp checks
// this file against that code byte for byte. Pure C, no QNX API.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIRE_HELLO_LEN 8u
#define WIRE_FRAME_LEN 21u
#define WIRE_STATUS_LEN 28u

enum { WIRE_HELLO = 1, WIRE_CAN_RX = 2, WIRE_CAN_TX = 3, WIRE_STATUS = 4 };

#define ID_BMS_STATUS 0x110u
#define ID_BMS_LIMITS 0x111u
#define ID_BMS_ACK 0x112u
#define ID_CHARGE_REQUEST 0x210u
#define ID_GUARD_DECISION 0x220u

typedef struct {
    uint8_t type;      // WIRE_CAN_RX or WIRE_STATUS; the gateway sends nothing else
    uint32_t seq;
    uint32_t id;       // CAN_RX only: 11-bit id; frames the demo does not use come out as id 0
    uint8_t dlc;
    uint8_t data[8];
} wire_msg_t;

typedef struct { uint8_t state, soc_pct; } bms_status_t;
typedef struct { uint8_t faults; } bms_limits_t;
typedef struct { uint8_t counter; bool accepted; } bms_ack_t;

// Each encoder writes one datagram into out (at least WIRE_FRAME_LEN bytes) and returns its length.
size_t wire_hello(uint32_t seq, uint8_t *out);
size_t wire_charge_request(uint32_t seq, uint16_t current_da, uint8_t counter, uint8_t *out);
size_t wire_guard_decision(uint32_t seq, uint8_t decision, uint8_t reason, uint8_t counter, uint8_t *out);

// Returns false, and the datagram must be dropped, unless every length and field checks out.
bool wire_decode(const uint8_t *buf, size_t len, wire_msg_t *out);

bool wire_bms_status(const wire_msg_t *m, bms_status_t *out);
bool wire_bms_limits(const wire_msg_t *m, bms_limits_t *out);
bool wire_bms_ack(const wire_msg_t *m, bms_ack_t *out);

#ifdef __cplusplus
}
#endif
