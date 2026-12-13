// test_bridge.cpp: host tests of the bridge's pure C files (no QNX needed): the text lines of /dev/chaka/can, and
// the datagrams, compared with the firmware's own encoder and decoder in chaka_core. Run with: make test
#include <cstdio>
#include <cstring>
#include <string>

#include "../bridge_wire.h"
#include "chaka_wire.h"

static int failures = 0, checks = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            printf("FAIL %s:%d %s\n", __func__, __LINE__, #cond);         \
        }                                                                 \
    } while (0)

static bool parse(const std::string &s, can_frame_t &f) { return can_text_parse(s.data(), s.size(), &f); }

static void text_round_trips() {
    for (const char *line : {"120#2C01F4010300", "000#", "7FF#00", "1FFFFFFF#1122334455667788", "00000001#AB",
                             "120#R0", "120#R4", "18FF50E5#R8"}) {
        can_frame_t f;
        char out[CAN_TEXT_MAX];
        CHECK(parse(line, f));
        const size_t n = can_text_format(&f, out);
        CHECK(std::string(out, n) == std::string(line) + "\n");
        CHECK(n < CAN_TEXT_MAX);
    }
    can_frame_t f;
    CHECK(parse("1a0#ff0b\r", f) && f.id == 0x1A0 && f.dlc == 2 && f.data[0] == 0xFF && f.data[1] == 0x0B);
    CHECK(parse("120#R", f) && f.remote && f.dlc == 0);
}

static void text_refuses_the_rest() {
    can_frame_t f;
    memset(&f, 0x55, sizeof f);
    const can_frame_t before = f;
    for (const char *line : {"", "#", "120", "12#00", "1200#00", "800#00", "20000000#00", "120#0", "120#GG", "120#00 ",
                             " 120#00", "120#112233445566778899", "120#R9", "120#R12", "12x#00", "120##00", "AUTO"})
        CHECK(!parse(line, f));
    CHECK(memcmp(&f, &before, sizeof f) == 0);
}

static void sends_what_the_gateway_reads() {
    uint8_t buf[BRIDGE_WIRE_MAX];
    chaka::Message m;
    CHECK(chaka::decode(buf, bridge_wire_hello(7, buf), m) == chaka::DecodeError::None);
    CHECK(m.type == chaka::MsgType::Hello && m.seq == 7);
    for (const char *line : {"230#010801", "18FF50E5#1122334455667788", "120#R4", "001#"}) {
        can_frame_t f;
        CHECK(parse(line, f));
        const size_t n = bridge_wire_can_tx(0x01020304, &f, buf);
        CHECK(chaka::decode(buf, n, m) == chaka::DecodeError::None);
        CHECK(m.type == chaka::MsgType::CanTx && m.seq == 0x01020304);
        CHECK(m.frame.id == f.id && m.frame.extended == f.extended && m.frame.remote == f.remote);
        CHECK(m.frame.dlc == f.dlc && memcmp(m.frame.data, f.data, 8) == 0);
    }
}

static void reads_what_the_gateway_sends() {
    uint8_t buf[chaka::kMaxMsgLen];
    uint32_t seq = 0;
    can_frame_t f;
    gateway_status_t s;
    chaka::CanFrame in;
    in.id = 0x18FF50E5;
    in.extended = true;
    in.dlc = 3;
    in.data[2] = 0x99;
    size_t n = chaka::encode_frame(chaka::MsgType::CanRx, 42, in, buf, sizeof buf);
    CHECK(bridge_wire_decode(buf, n, &seq, &f, &s) == BRIDGE_FRAME);
    CHECK(seq == 42 && f.id == in.id && f.extended && !f.remote && f.dlc == 3 && f.data[2] == 0x99);

    chaka::GatewayStatus g;
    g.bus_state = chaka::BusState::BusOff;
    g.tx_err = 128;
    g.rx_err = 5;
    g.rx_frames = 70000;
    g.tx_frames = 9;
    g.dropped = 3;
    n = chaka::encode_status(43, g, buf, sizeof buf);
    CHECK(bridge_wire_decode(buf, n, &seq, &f, &s) == BRIDGE_STATUS);
    CHECK(s.bus_state == 3 && s.tx_err == 128 && s.rx_err == 5);
    CHECK(s.rx_frames == 70000 && s.tx_frames == 9 && s.dropped == 3);
    CHECK(strcmp(bridge_bus_name(s.bus_state), "bus-off") == 0 && strcmp(bridge_bus_name(9), "unknown") == 0);
}

static void drops_malformed_datagrams() {
    uint8_t buf[64];
    uint32_t seq;
    can_frame_t f;
    gateway_status_t s;
    chaka::CanFrame in;
    in.id = 0x120;
    in.dlc = 8;
    const size_t n = chaka::encode_frame(chaka::MsgType::CanRx, 1, in, buf, sizeof buf);
    for (size_t len = 0; len < n; len++) CHECK(bridge_wire_decode(buf, len, &seq, &f, &s) == BRIDGE_BAD);
    CHECK(bridge_wire_decode(buf, n + 1, &seq, &f, &s) == BRIDGE_BAD);
    auto spoiled = [&](size_t at, uint8_t v) {
        uint8_t copy[64];
        memcpy(copy, buf, n);
        copy[at] = v;
        return bridge_wire_decode(copy, n, &seq, &f, &s) == BRIDGE_BAD;
    };
    CHECK(spoiled(0, 'X') && spoiled(1, 'X') && spoiled(2, 2));
    CHECK(spoiled(3, 3) && spoiled(3, 4) && spoiled(3, 9));  // CAN_TX never comes from the gateway
    CHECK(spoiled(12, 9) && spoiled(9, 0x08));               // dlc 9, and an 11-bit id above 0x7FF
}

int main() {
    text_round_trips();
    text_refuses_the_rest();
    sends_what_the_gateway_reads();
    reads_what_the_gateway_sends();
    drops_malformed_datagrams();
    printf("test_bridge: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
