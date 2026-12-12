// can_bus.cpp: TWAI setup for the three chaka bench modes. The open-drain and self-test pin tricks re-route the
// GPIO after twai_driver_install(), because the legacy driver leaves the RX pin as input-only.
// Open-drain between two boards is NOT documented by Espressif: see the bench notes before trusting it.
#include "can_bus.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/twai.h>
#include <esp_rom_gpio.h>
#include <soc/gpio_sig_map.h>

namespace canbus {
namespace {

Mode g_mode = Mode::Transceiver;
bool g_started = false;

twai_timing_config_t timing_for(unsigned long bitrate) {
  switch (bitrate) {
    case 1000000: return TWAI_TIMING_CONFIG_1MBITS();
    case 500000: return TWAI_TIMING_CONFIG_500KBITS();
    case 250000: return TWAI_TIMING_CONFIG_250KBITS();
    case 50000: return TWAI_TIMING_CONFIG_50KBITS();
    case 25000: return TWAI_TIMING_CONFIG_25KBITS();
    default: return TWAI_TIMING_CONFIG_125KBITS();
  }
}

// One pin is both TX and RX: output re-enabled after the driver made it input-only.
void single_pin(int pin, bool open_drain) {
  gpio_set_direction(static_cast<gpio_num_t>(pin), open_drain ? GPIO_MODE_INPUT_OUTPUT_OD : GPIO_MODE_INPUT_OUTPUT);
  if (open_drain) gpio_pullup_en(static_cast<gpio_num_t>(pin));  // weak; the external 4.7k does the real work
  esp_rom_gpio_connect_out_signal(pin, TWAI_TX_IDX, false, false);
  esp_rom_gpio_connect_in_signal(pin, TWAI_RX_IDX, false);
}

}  // namespace

bool begin(Mode mode, int tx_pin, int rx_pin, unsigned long bitrate) {
  g_mode = mode;
  const bool one_pin = (mode != Mode::Transceiver);
  const int rx = one_pin ? tx_pin : rx_pin;
  const twai_mode_t twai_mode = (mode == Mode::SelfTest) ? TWAI_MODE_NO_ACK : TWAI_MODE_NORMAL;

  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(static_cast<gpio_num_t>(tx_pin), static_cast<gpio_num_t>(rx),
                                                        twai_mode);
  g.tx_queue_len = 16;
  g.rx_queue_len = 32;
  g.alerts_enabled = TWAI_ALERT_NONE;
  const twai_timing_config_t t = timing_for(bitrate);
  const twai_filter_config_t f = TWAI_FILTER_CONFIG_ACCEPT_ALL();

  if (twai_driver_install(&g, &t, &f) != ESP_OK) {
    Serial.println("ERR can: driver install failed");
    return false;
  }
  if (one_pin) single_pin(tx_pin, mode == Mode::OpenDrain);
  if (twai_start() != ESP_OK) {
    Serial.println("ERR can: start failed");
    return false;
  }
  g_started = true;
  Serial.printf("can: mode %s, tx %d, rx %d, %lu bit/s\n", mode_name(mode), tx_pin, rx, bitrate);
  return true;
}

bool send(const chaka::CanFrame& f, uint32_t timeout_ms) {
  if (!g_started || f.dlc > 8) return false;
  twai_message_t m = {};
  m.identifier = f.id;
  m.extd = f.extended ? 1 : 0;
  m.rtr = f.remote ? 1 : 0;
  m.self = (g_mode == Mode::SelfTest) ? 1 : 0;  // self reception request: the frame comes back to this board
  m.data_length_code = f.dlc;
  for (uint8_t i = 0; i < f.dlc; ++i) m.data[i] = f.data[i];
  return twai_transmit(&m, pdMS_TO_TICKS(timeout_ms)) == ESP_OK;
}

bool receive(chaka::CanFrame& out, uint32_t timeout_ms) {
  if (!g_started) return false;
  twai_message_t m;
  if (twai_receive(&m, pdMS_TO_TICKS(timeout_ms)) != ESP_OK) return false;
  out = chaka::CanFrame{};
  out.id = m.identifier;
  out.extended = m.extd != 0;
  out.remote = m.rtr != 0;
  out.dlc = m.data_length_code > 8 ? 8 : m.data_length_code;
  if (!out.remote) {
    for (uint8_t i = 0; i < out.dlc; ++i) out.data[i] = m.data[i];
  }
  return true;
}

Health health() {
  Health h;
  if (!g_started) return h;
  twai_status_info_t s;
  if (twai_get_status_info(&s) != ESP_OK) return h;
  switch (s.state) {
    case TWAI_STATE_STOPPED: h.state = chaka::BusState::Stopped; break;
    case TWAI_STATE_RUNNING: h.state = chaka::BusState::Running; break;
    case TWAI_STATE_BUS_OFF: h.state = chaka::BusState::BusOff; break;
    case TWAI_STATE_RECOVERING: h.state = chaka::BusState::Recovering; break;
  }
  h.tx_err = s.tx_error_counter > 255 ? 255 : static_cast<uint8_t>(s.tx_error_counter);
  h.rx_err = s.rx_error_counter > 255 ? 255 : static_cast<uint8_t>(s.rx_error_counter);
  h.tx_failed = s.tx_failed_count;
  h.arb_lost = s.arb_lost_count;
  h.bus_errors = s.bus_error_count;
  h.rx_missed = s.rx_missed_count;
  h.rx_overrun = s.rx_overrun_count;
  return h;
}

void service() {
  if (!g_started) return;
  twai_status_info_t s;
  if (twai_get_status_info(&s) != ESP_OK) return;
  if (s.state == TWAI_STATE_BUS_OFF) {
    twai_initiate_recovery();  // needs 128 x 11 recessive bits on the bus, then the state becomes STOPPED
  } else if (s.state == TWAI_STATE_STOPPED) {
    twai_start();
  }
}

const char* mode_name(Mode m) {
  switch (m) {
    case Mode::Transceiver: return "transceiver";
    case Mode::OpenDrain: return "open-drain";
    case Mode::SelfTest: return "self-test";
  }
  return "?";
}

}  // namespace canbus
