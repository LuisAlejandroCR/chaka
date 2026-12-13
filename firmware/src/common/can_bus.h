// can_bus.h: thin wrapper over the ESP-IDF TWAI driver (legacy driver/twai.h, the API of arduino-esp32 2.x)
// with the three bench modes of chaka. Both nodes use it.
#pragma once

#include <stdint.h>

#include "chaka_wire.h"

namespace canbus {

enum class Mode : uint8_t {
  Transceiver = 0,  // TX/RX to an SN65HVD230 module per board; CANH/CANL twisted pair, 120 ohm at each end
  OpenDrain = 1,    // no transceiver: one shared wire with a 4.7k pull-up to 3V3, each board drives it low only
  SelfTest = 2,     // one board alone: TX and RX on the same pin, no ACK needed, frames come back to itself
};

#ifndef CHAKA_CAN_MODE
#define CHAKA_CAN_MODE 0
#endif
constexpr Mode kMode = static_cast<Mode>(CHAKA_CAN_MODE);

bool begin(Mode mode, int tx_pin, int rx_pin, unsigned long bitrate);
bool send(const chaka::CanFrame& f, uint32_t timeout_ms);
bool receive(chaka::CanFrame& out, uint32_t timeout_ms);

struct Health {
  chaka::BusState state = chaka::BusState::Stopped;
  uint8_t tx_err = 0;
  uint8_t rx_err = 0;
  uint32_t tx_failed = 0;
  uint32_t arb_lost = 0;
  uint32_t bus_errors = 0;
  uint32_t rx_missed = 0;   // frames lost because nobody emptied the receive queue in time
  uint32_t rx_overrun = 0;  // frames lost inside the controller, before the queue
};
Health health();
// Call often: starts recovery when the controller went bus-off and restarts it once recovered.
void service();
const char* mode_name(Mode m);

}  // namespace canbus
