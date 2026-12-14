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

// " 4294967295", the last word of a message: a moment on the clock of the car.
bool moment(const char* p, uint32_t& out) {
  if (*p != ' ') return false;
  uint64_t v = 0;
  int digits = 0;
  for (++p; *p >= '0' && *p <= '9' && digits < 10; ++p, ++digits) v = v * 10 + static_cast<uint64_t>(*p - '0');
  if (digits == 0 || *p != 0 || v > UINT32_MAX) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

}  // namespace

bool parse_phone(const char* text, PhoneMessage& out) {
  uint32_t heard_ms;
  if (strcmp(text, "x") == 0) {
    out.kind = PhoneMessage::Kind::Goodbye;
    return true;
  }
  if (*text == 'b') {
    if (!moment(text + 1, heard_ms)) return false;
    out.kind = PhoneMessage::Kind::Button;
    out.heard_ms = heard_ms;
    return true;
  }
  if (strncmp(text, "g ", 2) == 0) {
    for (const Gear g : {Gear::P, Gear::R, Gear::N, Gear::D})
      if (text[2] == gear_letter(g) && moment(text + 3, heard_ms)) {
        out.kind = PhoneMessage::Kind::Shift;
        out.gear = g;
        out.heard_ms = heard_ms;
        return true;
      }
    return false;
  }
  int throttle, steering, brake, touched, level, cuts;
  const char* p = text + 1;
  if (*text != 'c' || !number(p, 0, 100, throttle) || !number(p, -100, 100, steering) || !number(p, 0, 1, brake) ||
      !number(p, 0, 2, touched) || !number(p, 1, kLevels, level) || !number(p, 0, 255, cuts) ||
      !moment(p, heard_ms) || (touched == 2 && (brake == 0 || throttle != 0)))
    return false;
  out.kind = PhoneMessage::Kind::Controls;
  out.controls.throttle = static_cast<uint8_t>(throttle);
  out.controls.steering = static_cast<int8_t>(steering);
  out.controls.brake = brake != 0;
  out.controls.touched = touched != 0;
  out.controls.foot = touched == 2;
  out.controls.level = static_cast<uint8_t>(level);
  out.controls.cuts_seen = static_cast<uint8_t>(cuts);
  out.heard_ms = heard_ms;
  return true;
}

PhoneAsks Phones::message(int who, const char* text, uint32_t now_ms, ManualDrive& drive) {
  PhoneMessage m;
  if (!parse_phone(text, m)) return PhoneAsks::Nothing;
  if (m.kind == PhoneMessage::Kind::Goodbye) {
    closed(who, drive);
    return PhoneAsks::Nothing;
  }
  const bool counts = drive.counts(m.heard_ms, now_ms);
  if (who != driver_) {
    const bool free = driver_ == kNobody || static_cast<int32_t>(now_ms - heard_ms_) >= static_cast<int32_t>(kSeatMs);
    if (!free || !counts || m.kind != PhoneMessage::Kind::Controls) return PhoneAsks::Nothing;
    drive.lost();
    driver_ = who;
  }
  if (m.kind == PhoneMessage::Kind::Shift) return counts && drive.shift(m.gear, now_ms) ? PhoneAsks::Nothing : PhoneAsks::Refused;
  if (!counts) {  // it was sent long ago: all it can do is stop the car or take it, and a press can be just that
    m.controls.touched = m.controls.touched || m.kind == PhoneMessage::Kind::Button;
    drive.late(m.controls);
    return PhoneAsks::Nothing;
  }
  heard_ms_ = m.heard_ms;
  if (m.kind == PhoneMessage::Kind::Button) return PhoneAsks::Press;
  drive.controls(m.controls, m.heard_ms);
  return PhoneAsks::Nothing;
}

void Phones::closed(int who, ManualDrive& drive) {
  if (who != driver_) return;
  driver_ = kNobody;
  drive.lost();
}

CarView car_view(const TakeoverDecision& d, bool fresh, bool ever_heard, const ManualDrive& drive, uint32_t now_ms) {
  CarView v = {takeover_name(d.decision), takeover_reason_name(d.reason), "", d.seconds_left, d.raised,
               drive.gear(),              drive.moving(),                 false, drive.giving(), drive.near(), drive.cuts(), now_ms,
               alone_text(drive.alone(), drive.lets_one_sensor(), drive.capped())};
  if (!fresh) {
    v.state = ever_heard ? "UNSURE" : takeover_name(Takeover::Driver);
    v.why = ever_heard ? "no fresh decision" : "waiting for QNX";
    v.seconds_left = 0;
    v.raised = false;
  } else {
    if (d.still_wrong != TakeoverReason::None) v.still_wrong = takeover_reason_name(d.still_wrong);
    v.gives_back = button_gives_back(d) && drive.still() && !drive.near();
  }
  if (drive.blocked()) {
    v.state = takeover_name(Takeover::Stop);
    v.why = takeover_reason_name(TakeoverReason::Obstacle);
    v.seconds_left = 0;
    v.raised = v.gives_back = false;
  }
  return v;
}

const char* alone_text(Alone a, bool lets_go, bool capped) {
  if (capped) return "One sensor only \xC2\xB7 release, then press again";
  switch (a) {
    case Alone::LaserMissing: return "Laser does not answer \xC2\xB7 speed 1";
    case Alone::UltrasonicMissing: return "Ultrasonic does not answer \xC2\xB7 speed 1";
    case Alone::NoneAnswers: return "No sensor answers \xC2\xB7 speed 1";
    case Alone::OnlyOneSees: return lets_go ? "Only one sensor sees it \xC2\xB7 go slowly" : "";  // before: STOP
    default: return "";
  }
}

void write_view(char* out, size_t size, const CarView& v) {
  snprintf(out, size,
           "{\"s\":\"%s\",\"w\":\"%s\",\"f\":\"%s\",\"t\":%u,\"r\":%u,\"g\":\"%c\",\"m\":%u,\"b\":%u,\"k\":%u,\"n\":%lu,\"a\":\"%s\"}",
           v.state, v.why, v.still_wrong, v.seconds_left, v.raised, gear_letter(v.gear), v.moving, v.giving ? 2 : v.near ? 3 : v.gives_back, v.cuts,
           static_cast<unsigned long>(v.said_ms), v.alone ? v.alone : "");
}

bool is_own_page(const char* origin, const char* address_of_the_car) {
  constexpr char kHttp[] = "http://";
  return strncmp(origin, kHttp, sizeof(kHttp) - 1) == 0 && strcmp(origin + sizeof(kHttp) - 1, address_of_the_car) == 0;
}

bool Talk::takes_one(uint32_t now_ms) {
  if (now_ms - since_ >= kTalkWindowMs) since_ = now_ms, said_ = 0;
  return ++said_ <= kTalkMax;
}

void make_password(char (&out)[kPasswordSize], uint32_t (*random)()) {
  constexpr char kLetters[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no i, l, o, 0 or 1
  for (size_t i = 0; i < kPasswordSize - 1; ++i) out[i] = kLetters[random() % (sizeof(kLetters) - 1)];
  out[kPasswordSize - 1] = 0;
}

}  // namespace chaka
