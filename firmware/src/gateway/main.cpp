// main.cpp: the chaka gateway (the box). Bridges the CAN bus to QNX over UDP and shows the QNX decision.
//   CAN -> UDP: every frame on the bus goes to the last QNX that sent a HELLO (chaka-udp v1, see chaka_wire.h).
//   UDP -> CAN: QNX sends CAN_TX messages (the decisions of its guard, or any frame); they go on the bus.
// QNX is the client and sends HELLO every 500 ms: replies travel back through the QEMU and WSL2 NATs on the
// path QNX opened, so nothing has to be forwarded into the guest. The gateway decides nothing.
// The speaker beeps when the shown state changes; the box button says the state aloud.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include "announce.h"
#include "can_bus.h"
#include "demo_frames.h"
#include "pins.h"
#include "screen_task.h"
#include "speaker.h"
#include "chaka_wire.h"
#include "takeover_frames.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "src/gateway/secrets.h missing: copy secrets.h.example and fill it in. Building without Wi-Fi."
#define WIFI_SSID ""
#define WIFI_PASS ""
#endif

namespace {

constexpr char kFirmware[] = "chaka-gateway/0.8.7";
constexpr uint16_t kUdpPort = 7100;
constexpr uint32_t kQnxWindowMs = 1500;       // HELLO every 500 ms: three missed = link lost
constexpr uint32_t kDecisionWindowMs = 1000;  // decision every 200 ms
constexpr uint32_t kBmsWindowMs = 500;        // status every 100 ms
constexpr uint32_t kCarWindowMs = 500;        // status every 100 ms
constexpr uint32_t kAnnounceHoldMs = 300;     // a state must hold this long before it beeps

ScreenModel model;
WiFiUDP udp;
bool udp_open = false;
bool wifi_off = false;  // "wifi off" on the serial port: out of the network until "wifi on" or a reset

IPAddress peer_ip;
uint16_t peer_port = 0;
chaka::Freshness qnx(kQnxWindowMs);
chaka::Freshness decision_seen(kDecisionWindowMs);
chaka::Freshness bms_seen(kBmsWindowMs);
chaka::Freshness car_seen(kCarWindowMs);

uint32_t tx_seq = 0;
uint32_t rx_frames = 0, tx_frames = 0, dropped = 0, udp_bad = 0;
uint32_t last_status_ms = 0, last_draw_ms = 0, last_wifi_try_ms = 0;
uint32_t worst_loop_us = 0;  // the longest gap between two turns of loop() since the last "perf" line
bool echo_frames = false;  // serial "candump" of every frame, toggled with "dump"
chaka::AnnounceDebounce announcer(kAnnounceHoldMs);
bool qnx_ever = false;  // QNX link was up once: its loss is announced as "lost", not "unsure"
bool takeover_shown = true;  // which demo is on screen: the speaker says what that screen says

void print_frame(const char* dir, const chaka::CanFrame& f) {
  Serial.printf("%s %03lX [%u]", dir, (unsigned long)f.id, f.dlc);
  for (uint8_t i = 0; i < f.dlc; ++i) Serial.printf(" %02X", f.data[i]);
  Serial.println();
}

// The two demos share the box. The last one seen on the bus is the one shown; a decision of the other is forgotten.
void show_demo(bool takeover) {
  if (model.takeover == takeover) return;
  model.takeover = takeover;
  decision_seen.reset();
}

void note_frame(const chaka::CanFrame& f, uint32_t now) {
  chaka::CarStatus c;
  chaka::TakeoverDecision w;
  chaka::BmsStatus s;
  chaka::BmsLimits l;
  chaka::GuardDecision d;
  if (chaka::unpack(f, c)) {
    show_demo(true);
    model.car = c;
    car_seen.seen(now);
  } else if (chaka::unpack(f, w)) {
    show_demo(true);
    model.who_drives = w;
    decision_seen.seen(now);
  } else if (chaka::unpack(f, s)) {
    show_demo(false);
    model.bms = s;
    bms_seen.seen(now);
  } else if (chaka::unpack(f, l)) {
    model.bms_faults = l.faults;
  } else if (chaka::unpack(f, d)) {
    show_demo(false);
    model.decision = d;
    decision_seen.seen(now);
  }
}

void send_udp(const uint8_t* buf, size_t len) {
  if (!udp_open || peer_port == 0 || len == 0) return;
  udp.beginPacket(peer_ip, peer_port);
  udp.write(buf, len);
  if (!udp.endPacket()) ++dropped;
}

void forward_to_qnx(const chaka::CanFrame& f, uint32_t now) {
  if (!qnx.alive(now)) {
    ++dropped;
    return;
  }
  uint8_t buf[chaka::kMaxMsgLen];
  send_udp(buf, chaka::encode_frame(chaka::MsgType::CanRx, tx_seq++, f, buf, sizeof(buf)));
}

void poll_can(uint32_t now) {
  chaka::CanFrame f;
  for (int i = 0; i < 16 && canbus::receive(f, 0); ++i) {
    ++rx_frames;
    if (echo_frames) print_frame("rx", f);
    note_frame(f, now);
    forward_to_qnx(f, now);
  }
}

void poll_udp(uint32_t now) {
  if (!udp_open) return;
  for (int i = 0; i < 8; ++i) {
    const int n = udp.parsePacket();
    if (n <= 0) return;
    uint8_t buf[64];
    const int len = udp.read(buf, sizeof(buf));
    chaka::Message msg;
    const chaka::DecodeError e = chaka::decode(buf, len < 0 ? 0 : static_cast<size_t>(len), msg);
    if (e != chaka::DecodeError::None) {
      if (++udp_bad % 50 == 1) Serial.printf("ERR udp %s from %s\n", chaka::decode_error_name(e),
                                             udp.remoteIP().toString().c_str());
      continue;
    }
    // Any valid message from QNX refreshes the link and moves the reply address (QNX may restart on a new port).
    if (peer_ip != udp.remoteIP() || peer_port != udp.remotePort()) {
      peer_ip = udp.remoteIP();
      peer_port = udp.remotePort();
      Serial.printf("qnx: subscriber %s:%u\n", peer_ip.toString().c_str(), peer_port);
    }
    qnx.seen(now);
    if (msg.type == chaka::MsgType::CanTx) {
      const bool sent = canbus::send(msg.frame, 5);
      if (sent) {
        ++tx_frames;
        if (echo_frames) print_frame("tx", msg.frame);
      } else {
        ++dropped;
      }
      chaka::TakeoverDecision w;
      if (sent || (chaka::unpack(msg.frame, w) && chaka::shows_undelivered(w)))
        note_frame(msg.frame, now);  // our own frames do not come back from the bus in normal mode
    }
  }
}

void send_status(uint32_t now) {
  const canbus::Health h = canbus::health();
  chaka::GatewayStatus s;
  s.bus_state = h.state;
  s.tx_err = h.tx_err;
  s.rx_err = h.rx_err;
  s.rx_frames = rx_frames;
  s.tx_frames = tx_frames;
  s.dropped = dropped;
  s.uptime_ms = now;
  if (qnx.alive(now)) {
    uint8_t buf[chaka::kMaxMsgLen];
    send_udp(buf, chaka::encode_status(tx_seq++, s, buf, sizeof(buf)));
  }
  model.bus = h.state;
  model.tec = h.tx_err;
  model.rec = h.rx_err;
  Serial.printf("stat bus %u tec %u rec %u rx %lu tx %lu drop %lu bad %lu qnx %s bms %s car %s heap %u shows %s\n",
                (unsigned)h.state, h.tx_err, h.rx_err, (unsigned long)rx_frames, (unsigned long)tx_frames,
                (unsigned long)dropped, (unsigned long)udp_bad, qnx.alive(now) ? "up" : "down",
                bms_seen.alive(now) ? "up" : "down", car_seen.alive(now) ? "up" : "down",
                (unsigned)ESP.getFreeHeap(), chaka::announce_name(announcer.current()));

  // How the screen runs, and whether it costs anything to the bridge. Times in ms: per frame, and the worst ones.
  const screen_task::Stats p = screen_task::take_stats();
  const float per_frame = p.frames ? 0.001f / p.frames : 0;
  Serial.printf("perf %s fps %u dec %.1f send %.1f worst %.1f skip %u bad %u loop %.1f canmiss %lu canover %lu\n",
                p.clips ? "clips" : "drawn", p.frames, p.decode_us * per_frame, p.send_us * per_frame,
                p.worst_us * 0.001f, p.skipped, p.failed, worst_loop_us * 0.001f, (unsigned long)h.rx_missed,
                (unsigned long)h.rx_overrun);
  worst_loop_us = 0;
}

void service_wifi(uint32_t now) {
  if (strlen(WIFI_SSID) == 0) return;
  const bool up = WiFi.status() == WL_CONNECTED;
  if (up && !udp_open) {
    udp_open = udp.begin(kUdpPort) == 1;
    snprintf(model.ip, sizeof(model.ip), "%s", WiFi.localIP().toString().c_str());
    Serial.printf("wifi: %s, udp %u %s\n", model.ip, kUdpPort, udp_open ? "open" : "FAILED");
  } else if (!up && udp_open) {
    udp.stop();
    udp_open = false;
    Serial.println("wifi: lost");
  }
  if (!up && !wifi_off && now - last_wifi_try_ms > 10000) {
    last_wifi_try_ms = now;
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
  model.wifi_up = up && udp_open;
}

// "demo N" freezes the screen in one of the designed states so the design can be checked without the bus or QNX;
// "demo 0" goes back to live data. Battery: 1 nothing linked, 2 allowed, 3 BMS silent, 4 QNX lost.
// Takeover: 5 AUTO, 6 STOP, 7 DRIVER, 8 QNX lost.
int demo_state = 0;
constexpr int kDemoStates = 8;

ScreenModel demo_takeover(int v) {
  ScreenModel d;
  d.bus = chaka::BusState::Running;
  d.wifi_up = d.car_alive = true;
  d.qnx_alive = d.decision_fresh = v != 8;
  d.car.flags = chaka::kLaserValid | chaka::kUltrasonicValid;
  d.car.laser_mm = v == 6 ? 190 : 900;
  d.car.ultrasonic_mm = v == 5 || v == 8 ? 910 : 200;
  using chaka::Takeover;
  using chaka::TakeoverReason;
  d.who_drives.decision = v == 5 ? Takeover::Auto : v == 6 ? Takeover::Stop : Takeover::Driver;
  d.who_drives.reason = v == 5   ? TakeoverReason::PathClear
                        : v == 6 ? TakeoverReason::Obstacle
                                 : TakeoverReason::SensorsDisagree;
  return d;
}

ScreenModel demo_model(int v) {
  if (v >= 5) return demo_takeover(v);
  ScreenModel d;
  d.takeover = false;
  d.bus = chaka::BusState::Running;
  const bool bms = v == 2 || v == 4, qnx = v == 2 || v == 3;
  d.bms_alive = bms;
  d.bms_ever = v >= 2;
  d.bms.soc_pct = 42;
  d.wifi_up = v >= 2;
  d.qnx_alive = qnx;
  d.decision_fresh = qnx;
  d.decision.decision = v == 2 ? chaka::Decision::Allow : chaka::Decision::Block;
  return d;
}

void handle_serial() {
  static char line[48];
  static size_t len = 0;
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c != '\n' && c != '\r') {
      if (len < sizeof(line) - 1) line[len++] = static_cast<char>(c);
      continue;
    }
    if (len == 0) continue;
    line[len] = 0;
    len = 0;
    int v = 0;
    if (strcmp(line, "dump") == 0) {
      echo_frames = !echo_frames;
      Serial.printf("dump %s\n", echo_frames ? "on" : "off");
    } else if (sscanf(line, "rot %d", &v) == 1) {
      screen_task::set_rotation(v);  // the screen task answers this one and the next six
    } else if (sscanf(line, "inv %d", &v) == 1) {
      screen_task::set_invert(v != 0);
    } else if (sscanf(line, "bgr %d", &v) == 1) {
      screen_task::set_swap_rb(v != 0);
    } else if (sscanf(line, "spi %d", &v) == 1 && v >= 5 && v <= 80) {
      screen_task::set_spi_mhz(v);
    } else if (sscanf(line, "drive %d", &v) == 1 && v >= 0 && v <= 3) {
      screen_task::set_drive(v);
    } else if (sscanf(line, "hold %d", &v) == 1) {
      screen_task::set_hold(v != 0);
    } else if (sscanf(line, "tail %d", &v) == 1 && v >= 96 && v <= 3000) {
      speaker::set_tail(v);
      Serial.printf("tail %d ms\n", v);
    } else if (strcmp(line, "intro") == 0) {
      screen_task::replay_intro();
    } else if (sscanf(line, "demo %d", &v) == 1) {
      demo_state = v < 0 || v > kDemoStates ? 0 : v;
      screen_task::set_links_seen(demo_state >= 3);  // links seen up once: they read "lost"
      Serial.printf("demo %d\n", demo_state);
    } else if (strcmp(line, "say") == 0) {
      const chaka::Announce a = chaka::spoken(announcer.current(), takeover_shown);
      speaker::say(a);
      Serial.printf("say %s\n", chaka::announce_name(a));
    } else if (sscanf(line, "cue %d", &v) == 1 && v >= 0 && v < chaka::kAnnounceCount) {
      speaker::tone(static_cast<chaka::Announce>(v), true);  // a manual test plays even when muted
      Serial.printf("cue %s\n", chaka::announce_name(static_cast<chaka::Announce>(v)));
    } else if (sscanf(line, "mute %d", &v) == 1) {
      speaker::set_muted(v != 0);
      Serial.printf("mute %d (tones only; the button still speaks)\n", v != 0);
    } else if (strcmp(line, "wifi off") == 0) {
      wifi_off = true;
      WiFi.disconnect();
      Serial.println("ok wifi off");
    } else if (strcmp(line, "wifi on") == 0) {
      wifi_off = false;  // service_wifi() connects again, as after any other loss
      Serial.println("ok wifi on");
    } else if (strcmp(line, "ip") == 0) {
      Serial.printf("ip %s port %u wifi %s\n", model.ip, kUdpPort, model.wifi_up ? "up" : "down");
    } else {
      Serial.println("commands: dump | ip | wifi <on|off> | demo <0-8> | say | cue <0-6> | mute <0|1> | rot <0-7> | inv <0|1> | bgr <0|1> | spi <5-80> | drive <0-3> | hold <0|1> | tail <96-3000> | intro");
    }
  }
}

// The state the screen card shows, as the speaker names it. A tone once it changed and held.
void announce(const ScreenModel& m, uint32_t now) {
  qnx_ever |= model.qnx_alive;  // the live link only: a demo state must not count as "QNX was up"
  const bool ever = demo_state ? demo_state >= 3 : qnx_ever;  // demo 3 and 4 had QNX up before
  const chaka::Announce a =
      m.takeover ? chaka::announce_state(m.qnx_alive, ever, m.decision_fresh, m.who_drives.decision)
                 : chaka::announce_state(m.qnx_alive, ever, m.decision_fresh, m.decision.decision);
  takeover_shown = m.takeover;
  const chaka::Announce before = chaka::spoken(announcer.current(), m.takeover);
  chaka::Announce changed;
  if (announcer.update(a, now, changed)) {
    Serial.printf("state %s\n", chaka::announce_name(changed));
    // One tone when the wheel changes hands. Losing the decision and then the link is one change for who listens.
    const chaka::Announce after = chaka::spoken(changed, m.takeover);
    if (after != before) speaker::tone(after);
  }
}

// Box button: press says the current state aloud. 40 ms debounce, acts on the press.
void handle_button(uint32_t now) {
  static bool was_down = false;
  static uint32_t changed = 0;
  const bool down = digitalRead(pins::BOX_BUTTON) == LOW;
  if (down != was_down && now - changed > 40) {
    changed = now;
    was_down = down;
    if (down) {
      const chaka::Announce a = chaka::spoken(announcer.current(), takeover_shown);
      Serial.printf("button: say %s\n", chaka::announce_name(a));
      speaker::say(a);
    }
  }
}

}  // namespace

void setup() {
  speaker::pins_low();  // first, before the display starts its SPI traffic
  Serial.setTxBufferSize(1024);  // a status line must not stop loop() while it leaves at 115200 baud
  Serial.begin(115200);
  delay(300);
  Serial.printf("{\"t\":\"hello\",\"fw\":\"%s\"}\n", kFirmware);
  if (!screen_task::begin()) Serial.println("screen: task FAILED");
  pinMode(pins::BOX_BUTTON, INPUT_PULLUP);
  if (!speaker::begin()) Serial.println("speaker: task FAILED");
  model.udp_port = kUdpPort;
  model.can_mode = canbus::mode_name(canbus::kMode);
  canbus::begin(canbus::kMode, pins::CAN_TX, pins::CAN_RX, pins::CAN_BITRATE);
  if (strlen(WIFI_SSID) > 0) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // power save adds tens of ms of jitter to every packet
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    last_wifi_try_ms = millis();
  } else {
    Serial.println("wifi: no secrets.h, CAN only");
  }
}

void loop() {
  static uint32_t last_turn_us = 0;
  const uint32_t turn_us = micros();
  if (last_turn_us != 0 && turn_us - last_turn_us > worst_loop_us) worst_loop_us = turn_us - last_turn_us;
  last_turn_us = turn_us;

  const uint32_t now = millis();
  canbus::service();
  service_wifi(now);
  poll_can(now);
  poll_udp(now);
  handle_serial();
  handle_button(now);

  if (now - last_status_ms >= 1000) {
    last_status_ms = now;
    send_status(now);
  }
  if (now - last_draw_ms >= 100) {
    last_draw_ms = now;
    model.bms_alive = bms_seen.alive(now);
    model.bms_ever = bms_seen.ever();
    model.car_alive = car_seen.alive(now);
    model.bms_age_ms = bms_seen.age_ms(now);
    model.qnx_alive = qnx.alive(now);
    model.decision_fresh = decision_seen.alive(now);
    model.rx_frames = rx_frames;
    const ScreenModel shown = demo_state ? demo_model(demo_state) : model;
    screen_task::show(shown);
    announce(shown, now);
  }
  delay(1);
}
