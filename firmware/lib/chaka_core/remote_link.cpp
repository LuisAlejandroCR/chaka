// remote_link.cpp: the texts between the phone and the car, and who drives (see remote_link.h).
#include "remote_link.h"

#include <stdio.h>
#include <string.h>

#include <initializer_list>

namespace chaka {
namespace {

// " 123" or " -35", inside the limits. Not sscanf: it would let through what the page never sends.
bool number(const char*& p, int low, int high, int& out) {
  if (*p != ' ') return false;
  ++p;
  const bool negative = *p == '-';
  if (negative) ++p;
  int v = 0, digits = 0;
  for (; *p >= '0' && *p <= '9' && digits < 4; ++p, ++digits) v = v * 10 + (*p - '0');
  if (negative) v = -v;
  if (digits == 0 || v < low || v > high) return false;
  out = v;
  return true;
}

}  // namespace

bool parse_phone(const char* text, PhoneMessage& out) {
  if (strcmp(text, "b") == 0 || strcmp(text, "x") == 0) {
    out.kind = *text == 'b' ? PhoneMessage::Kind::Button : PhoneMessage::Kind::Goodbye;
    return true;
  }
  if (strncmp(text, "g ", 2) == 0) {
    for (const Gear g : {Gear::P, Gear::R, Gear::N, Gear::D})
      if (text[2] == gear_letter(g) && text[3] == 0) {
        out.kind = PhoneMessage::Kind::Shift;
        out.gear = g;
        return true;
      }
    return false;
  }
  int throttle, steering, brake, touched, level, cuts;
  const char* p = text + 1;
  if (*text != 'c' || !number(p, 0, 100, throttle) || !number(p, -100, 100, steering) || !number(p, 0, 1, brake) ||
      !number(p, 0, 1, touched) || !number(p, 1, kLevels, level) || !number(p, 0, 255, cuts) || *p != 0)
    return false;
  out.kind = PhoneMessage::Kind::Controls;
  out.controls.throttle = static_cast<uint8_t>(throttle);
  out.controls.steering = static_cast<int8_t>(steering);
  out.controls.brake = brake != 0;
  out.controls.touched = touched != 0;
  out.controls.level = static_cast<uint8_t>(level);
  out.controls.cuts_seen = static_cast<uint8_t>(cuts);
  return true;
}

PhoneAsks Phones::message(int who, const char* text, uint32_t now_ms, ManualDrive& drive) {
  PhoneMessage m;
  if (!parse_phone(text, m)) return PhoneAsks::Nothing;
  if (who != driver_) {
    const bool free = driver_ == kNobody || static_cast<int32_t>(now_ms - heard_ms_) >= static_cast<int32_t>(kSeatMs);
    if (!free || m.kind != PhoneMessage::Kind::Controls)
      return m.kind == PhoneMessage::Kind::Shift ? PhoneAsks::Refused : PhoneAsks::Nothing;
    drive.lost();
    driver_ = who;
  }
  heard_ms_ = now_ms;
  switch (m.kind) {
    case PhoneMessage::Kind::Controls: drive.controls(m.controls, now_ms); break;
    case PhoneMessage::Kind::Shift: return drive.shift(m.gear, now_ms) ? PhoneAsks::Nothing : PhoneAsks::Refused;
    case PhoneMessage::Kind::Button: return PhoneAsks::Press;
    case PhoneMessage::Kind::Goodbye: closed(who, drive); break;
  }
  return PhoneAsks::Nothing;
}

void Phones::closed(int who, ManualDrive& drive) {
  if (who != driver_) return;
  driver_ = kNobody;
  drive.lost();
}

CarView car_view(const TakeoverDecision& d, bool fresh, bool ever_heard, const ManualDrive& drive) {
  CarView v = {takeover_name(d.decision), takeover_reason_name(d.reason), "", d.seconds_left, d.raised,
               drive.gear(),              drive.moving(),                 false, drive.cuts()};
  if (!fresh) {
    v.state = ever_heard ? "UNSURE" : takeover_name(Takeover::Driver);
    v.why = ever_heard ? "no fresh decision" : "waiting for QNX";
    v.seconds_left = 0;
    v.raised = false;
  } else {
    if (d.still_wrong != TakeoverReason::None) v.still_wrong = takeover_reason_name(d.still_wrong);
    v.gives_back = button_gives_back(d) && !drive.moving();
  }
  if (drive.blocked()) {
    v.state = takeover_name(Takeover::Stop);
    v.why = takeover_reason_name(TakeoverReason::Obstacle);
    v.seconds_left = 0;
    v.raised = v.gives_back = false;
  }
  return v;
}

void write_view(char* out, size_t size, const CarView& v) {
  snprintf(out, size, "{\"s\":\"%s\",\"w\":\"%s\",\"f\":\"%s\",\"t\":%u,\"r\":%u,\"g\":\"%c\",\"m\":%u,\"b\":%u,\"k\":%u}", v.state,
           v.why, v.still_wrong, v.seconds_left, v.raised, gear_letter(v.gear), v.moving, v.gives_back, v.cuts);
}

void make_password(char (&out)[kPasswordSize], uint32_t (*random)()) {
  constexpr char kLetters[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no i, l, o, 0 or 1
  for (size_t i = 0; i < kPasswordSize - 1; ++i) out[i] = kLetters[random() % (sizeof(kLetters) - 1)];
  out[kPasswordSize - 1] = 0;
}

}  // namespace chaka
