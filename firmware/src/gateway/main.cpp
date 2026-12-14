// main.cpp: the chaka gateway (the box). Bridges the CAN bus to QNX over UDP and shows the QNX decision.
//   CAN -> UDP: every frame on the bus goes to the last QNX that sent a HELLO (chaka-udp v1, see chaka_wire.h).
//   UDP -> CAN: QNX sends CAN_TX messages (the decisions of its guard, or any frame); they go on the bus.
// QNX is the client and sends HELLO every 500 ms: replies travel back through the QEMU and WSL2 NATs on the
// path QNX opened, so nothing has to be forwarded into the guest. The gateway decides nothing.
// The speaker beeps when the shown state changes, and repeats a tone while QNX asks for the driver and until a person
// answers, with a phrase after the first one; the box button says the state aloud, and it is an answer too.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include "announce.h"
#include "can_bus.h"
#include "demo_frames.h"
#include "pins.h"
#include "screen_task.h"
#include "sounds.h"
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

constexpr char kFirmware[] = "chaka-gateway/0.13.0";
constexpr uint16_t kUdpPort = 7100;
constexpr uint32_t kQnxWindowMs = 1500;       // HELLO every 500 ms: three missed = link lost
constexpr uint32_t kDecisionWindowMs = 1000;  // decision every 200 ms
constexpr uint32_t kBmsWindowMs = 500;        // status every 100 ms; only the "stat" line tells it
constexpr uint32_t kCarWindowMs = 500;        // status every 100 ms
constexpr uint32_t kAnnounceHoldMs = 300;     // a state must hold this long before it beeps

ScreenModel model;
WiFiUDP udp;
bool udp_open = false;
char own_ip[16] = "";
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
chaka::AlarmRule alarm_rule, demo_rule;              // what really happens, and what a demo shows
chaka::StartSounds start_sounds, demo_start_sounds;  // of this power-on, and of "demo 10"

void print_frame(const char* dir, const chaka::CanFrame& f) {
  Serial.printf("%s %03lX [%u]", dir, (unsigned long)f.id, f.dlc);
  for (uint8_t i = 0; i < f.dlc; ++i) Serial.printf(" %02X", f.data[i]);
  Serial.println();
}

// The box shows the car alone. Any other frame is only carried to QNX, the ones of the battery example too.
void note_frame(const chaka::CanFrame& f, uint32_t now) {
  chaka::CarStatus c;
  chaka::TakeoverDecision w;
  chaka::BmsStatus s;
  if (chaka::unpack(f, c)) {
    car_seen.seen(now);
    model.car_flags = c.flags;
    alarm_rule.car_says(c, now);
    if (c.flags & chaka::kAsksByItself) model.decided_ever = true;  // it heard QNX before: this box was reset
  } else if (chaka::unpack(f, w)) {
    model.who_drives = w;
    decision_seen.seen(now);
  } else if (chaka::unpack(f, s)) {
    bms_seen.seen(now);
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
  Serial.printf("stat bus %u tec %u rec %u rx %lu tx %lu drop %lu bad %lu qnx %s bms %s car %s heap %u word %s shows %s\n",
                (unsigned)h.state, h.tx_err, h.rx_err, (unsigned long)rx_frames, (unsigned long)tx_frames,
                (unsigned long)dropped, (unsigned long)udp_bad, qnx.alive(now) ? "up" : "down",
                bms_seen.alive(now) ? "up" : "down", car_seen.alive(now) ? "up" : "down",
                (unsigned)ESP.getFreeHeap(), chaka::announce_name(chaka::spoken(announcer.current(), model.decided_ever)),
                chaka::announce_name(announcer.current()));

  // How the screen runs, and whether it costs anything to the bridge. Times in ms: per frame, and the worst ones.
  const screen_task::Stats p = screen_task::take_stats();
  const float per_frame = p.frames ? 0.001f / p.frames : 0;
  Serial.printf("perf %s fps %u dec %.1f send %.1f worst %.1f skip %u bad %u loop %.1f canmiss %lu canover %lu gap %.0f\n",
                p.clips ? "clips" : "words", p.frames, p.decode_us * per_frame, p.send_us * per_frame,
                p.worst_us * 0.001f, p.skipped, p.failed, worst_loop_us * 0.001f, (unsigned long)h.rx_missed,
                (unsigned long)h.rx_overrun, p.gap_us * 0.001f);
  worst_loop_us = 0;
}

void service_wifi(uint32_t now) {
  if (strlen(WIFI_SSID) == 0) return;
  const bool up = WiFi.status() == WL_CONNECTED;
  if (up && !udp_open) {
    udp_open = udp.begin(kUdpPort) == 1;
    snprintf(own_ip, sizeof(own_ip), "%s", WiFi.localIP().toString().c_str());
    Serial.printf("wifi: %s, udp %u %s\n", own_ip, kUdpPort, udp_open ? "open" : "FAILED");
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

// "demo N" freezes the screen in one state so it can be checked without the bus or QNX: 5 AUTO, 6 STOP, 7 DRIVER,
// 8 QNX lost (after 5 it insists, because the autopilot was driving), 9 a whole TAKE OVER that nobody answers, 10 the whole
// start, with its links arriving one by one. Any other number goes back to live data, as "demo 0", and so does an alarm.
int demo_state = 0;
uint32_t demo_since_ms = 0;
constexpr int kFirstDemo = 5, kStartDemo = 10, kLastDemo = 10;

ScreenModel demo_model(int v) {
  using chaka::Takeover;
  using chaka::TakeoverReason;
  ScreenModel d;
  d.bus = chaka::BusState::Running;
  if (v == kStartDemo) {  // the animation lasts 8 s: one link comes during it, the others make the box wait
    const uint32_t ms = millis() - demo_since_ms;
    d.car_alive = ms >= 4000;
    d.wifi_up = ms >= 11000;
    d.qnx_alive = d.qnx_ever = d.decision_fresh = d.decided_ever = ms >= 14000;
    return d;
  }
  d.wifi_up = d.car_alive = d.qnx_ever = d.decided_ever = true;
  d.qnx_alive = d.decision_fresh = v != 8;
  d.who_drives.decision = v == 5 ? Takeover::Auto : v == 6 ? Takeover::Stop : Takeover::Driver;
  d.who_drives.reason = v == 5   ? TakeoverReason::PathClear
                        : v == 6 ? TakeoverReason::Obstacle
                                 : TakeoverReason::SensorsDisagree;
  if (v == 9) {  // it only plays the warning: its real times are in qnx/takeover_guard/takeover_limits.h
    const uint32_t s = (millis() - demo_since_ms) / 1000;
    d.who_drives.decision = s < 10 ? Takeover::TakeOver : Takeover::Driver;
    if (s >= 10) d.who_drives.reason = TakeoverReason::NobodyTook;
    else d.who_drives.seconds_left = static_cast<uint8_t>(10 - s), d.who_drives.raised = s >= 4;
  }
  return d;
}

// "demo <name>" plays one sound or one phrase alone, also when muted. The names are in sounds.cpp.
bool demo_sound(const char* name) {
  const chaka::Sound s = chaka::sound_named(name);
  const chaka::Phrase p = chaka::phrase_named(name);
  if (s != chaka::Sound::None) speaker::play(s, true);
  else if (p != chaka::Phrase::None) speaker::speak(p);
  else return false;
  Serial.printf("demo %s\n", name);
  return true;
}

chaka::AlarmRule& rule_now() { return demo_state ? demo_rule : alarm_rule; }

// The alarm as it is now, to the speaker.
void set_alarm() {
  static chaka::Alarm last = chaka::Alarm::Quiet;
  const chaka::Alarm level = rule_now().level();
  speaker::alarm = level;
  if (level != last) Serial.printf("alarm %s\n", chaka::alarm_name(level));
  last = level;
}

// The state behind the screen, as the speaker names it: a phrase ends with it at once. A tone once it changed and held,
// unless the alarm already sounds.
void announce(const ScreenModel& m, uint32_t now) {
  static chaka::Announce said = chaka::Announce::Driver;  // power-on is silent: the person is at the wheel
  const chaka::Announce a = chaka::announce_state(m.qnx_alive, m.qnx_ever, m.decision_fresh, m.who_drives.decision);
  // DRIVER while an alarm calls has no driver yet: who presses too early hears that, and not "You are driving".
  speaker::state = m.alarm && a == chaka::Announce::Driver ? chaka::Announce::TakeOver : chaka::spoken(a, m.decided_ever);
  chaka::Announce changed;
  if (!announcer.update(a, now, changed)) return;
  Serial.printf("state %s\n", chaka::announce_name(changed));
  // One tone when the wheel changes hands. Losing the decision and then the link is one change for who listens.
  const chaka::Announce now_says = chaka::spoken(changed, m.decided_ever);
  if (now_says != said && !m.alarm) speaker::tone(now_says);
  said = now_says;
}

ScreenModel shown;  // the model, or the one of a demo, with what the car says about itself

// What QNX and the car say now, to the screen and to the speaker.
void look(uint32_t now) {
  const auto level = [now](chaka::AlarmRule& rule, const ScreenModel& m) {
    return rule.update(chaka::announce_state(m.qnx_alive, m.qnx_ever, m.decision_fresh, m.who_drives.decision), m.who_drives, now);
  };
  model.car_alive = car_seen.alive(now);
  model.qnx_alive = qnx.alive(now);
  model.qnx_ever |= model.qnx_alive;  // the live link only: a demo state must not count as "QNX was up"
  model.decision_fresh = decision_seen.alive(now);
  model.decided_ever |= model.qnx_alive && model.decision_fresh;
  if (level(alarm_rule, model) != chaka::Alarm::Quiet && demo_state != 0) {
    demo_state = 0;
    Serial.println("demo 0, an alarm ended it");
  }
  shown = demo_state ? demo_model(demo_state) : model;
  if (demo_state) level(demo_rule, shown);
  shown.alarm = rule_now().level() != chaka::Alarm::Quiet;
  shown.decision_fresh = shown.decision_fresh && rule_now().shows(shown.who_drives, now);
  screen_task::show(shown);
  set_alarm();
  announce(shown, now);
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
      screen_task::set_rotation(v);  // the screen task answers this one and the next five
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
      const bool was_live = demo_state == 0;
      demo_state = v < kFirstDemo || v > kLastDemo ? 0 : v;
      demo_since_ms = millis();
      last_draw_ms = demo_since_ms - 200;  // its model is shown in this turn of loop()
      if (was_live || demo_state == kStartDemo) demo_rule = chaka::AlarmRule();
      if (demo_state == kStartDemo) {
        demo_start_sounds = chaka::StartSounds();
        screen_task::replay_intro();
      }
      Serial.printf("demo %d\n", demo_state);
    } else if (strncmp(line, "demo ", 5) == 0 && demo_sound(line + 5)) {
    } else if (strcmp(line, "say") == 0) {
      speaker::say(speaker::state);
      Serial.printf("say %s\n", chaka::announce_name(speaker::state));
    } else if (sscanf(line, "cue %d", &v) == 1 && v >= 0 && v < chaka::kAnnounceCount) {
      speaker::tone(static_cast<chaka::Announce>(v), true);  // a manual test plays even when muted
      Serial.printf("cue %s\n", chaka::announce_name(static_cast<chaka::Announce>(v)));
    } else if (sscanf(line, "mute %d", &v) == 1) {
      speaker::set_muted(v != 0);
      Serial.printf("mute %d (tones only; the button still speaks)\n", v != 0);
    } else if (sscanf(line, "vol %d", &v) == 1 && v >= 0 && v <= 100) {
      speaker::set_volume(v);
      Serial.printf("vol %d\n", v);
    } else if (strcmp(line, "wifi off") == 0) {
      wifi_off = true;
      WiFi.disconnect();
      Serial.println("ok wifi off");
    } else if (strcmp(line, "wifi on") == 0) {
      wifi_off = false;  // service_wifi() connects again, as after any other loss
      Serial.println("ok wifi on");
    } else if (strcmp(line, "ip") == 0) {
      Serial.printf("ip %s port %u wifi %s\n", own_ip, kUdpPort, model.wifi_up ? "up" : "down");
    } else {
      Serial.println("commands: dump | ip | wifi <on|off> | demo <0|5-10|name of a sound> | say | cue <0-5> | mute <0|1> | vol <0-100> | rot <0-7> | inv <0|1> | bgr <0|1> | spi <5-80> | drive <0-3> | hold <0|1> | tail <96-3000> | intro");
    }
  }
}

// What the box plays while it starts. It looks at every turn of loop(), because a note goes with a frame of the animation.
void play_start(const ScreenModel& m, uint32_t now) {
  if (demo_state != 0 && demo_state != kStartDemo) return;
  chaka::StartView v;
  v.intro_frame = screen_task::intro_frame();
  v.can_up = m.car_alive && m.bus == chaka::BusState::Running;
  v.wifi_up = m.wifi_up;
  v.qnx_up = m.qnx_alive;
  v.alarm = m.alarm;
  const chaka::Sound s = (demo_state ? demo_start_sounds : start_sounds).next(v, now);
  if (s != chaka::Sound::None) speaker::play(s);
}

// Box button: press says aloud what the screen says at that moment, and tells the alarm that somebody is there. 40 ms
// debounce, acts on the press.
void handle_button(uint32_t now) {
  static bool was_down = false;
  static uint32_t changed = 0;
  const bool down = digitalRead(pins::BOX_BUTTON) == LOW;
  if (down != was_down && now - changed > 40) {
    changed = now;
    was_down = down;
    if (down) {
      rule_now().pressed();  // it answers the alarm that was on before, not one that starts with this look
      look(now);             // the last one may be 100 ms old. And the alarm ends before the phrase, which it would cut
      Serial.printf("button: say %s\n", chaka::announce_name(speaker::state));
      speaker::say(speaker::state);
    }
  }
}

}  // namespace

void setup() {
  speaker::pins_low();  // first, before the display starts its SPI traffic
  Serial.setTxBufferSize(1024);  // a status line must not stop loop() while it leaves at 115200 baud
  Serial.begin(115200);
  if (!screen_task::begin()) Serial.println("screen: task FAILED");  // soon: its light is always on, so until then it is white
  delay(300);
  Serial.printf("{\"t\":\"hello\",\"fw\":\"%s\"}\n", kFirmware);
  pinMode(pins::BOX_BUTTON, INPUT_PULLUP);
  if (!speaker::begin()) Serial.println("speaker: task FAILED");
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
    look(now);
  }
  play_start(shown, now);
  delay(1);
}
