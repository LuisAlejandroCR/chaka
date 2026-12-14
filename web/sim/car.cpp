// car.cpp: the car and the guard of the Demo, for the browser. It decides nothing of its own: the rule of who drives is
// qnx/takeover_guard/takeover_policy.c, and what the wheels may do is manual_drive.cpp and motor_rule.cpp of the board, all
// compiled as they are. Here are only the parts that join them, in the order of takeover_guard/main.c and of test_bench/main.cpp,
// with the real frames in between and a clock that the page moves. build.py makes web/site/assets/car.wasm from it.
#include <string.h>

#include "../../qnx/takeover_guard/takeover_frames.h"
#include "car_inputs.h"
#include "manual_drive.h"
#include "motor_rule.h"
#include "remote_link.h"
#include "takeover_frames.h"

namespace {

constexpr uint32_t kWatchMs = 20, kFrameMs = 100, kTickMs = 100, kDecisionMs = 200;  // as in those two files
constexpr uint32_t kStart = 100000;

// What the page changes: the road, the pilot and the links.
struct World {
  chaka::Distance laser{900, true}, ultrasonic{900, true};
  int confidence = 90;  // below zero the pilot is silent
  bool can = true, wifi = true, qnx = true;
  bool linked() const { return can && wifi && qnx; }
};

struct Guard {
  takeover_policy_t policy;
  takeover_verdict_t verdict;
  uint8_t counter;
};

struct Car {
  chaka::CarStatus status;
  chaka::PilotStatus pilot;
  chaka::TakeoverDecision decision;
  chaka::Freshness seen{chaka::kMotorDecisionMs};
  chaka::MotorRule rule;
  chaka::ManualDrive manual;
  chaka::DriverRequests requests;
  chaka::Turning turning;
  bool given = false;  // the person gave it, and QNX has not said AUTO yet
};

World world;
Guard guard;
Car car;
uint32_t now = kStart;

can_frame_t to_qnx(const chaka::CanFrame& f) {
  can_frame_t out = {f.id, f.extended, f.remote, f.dlc, {}};
  memcpy(out.data, f.data, sizeof out.data);
  return out;
}

chaka::CanFrame to_car(const can_frame_t& f) {
  chaka::CanFrame out;
  out.id = f.id, out.extended = f.extended, out.remote = f.remote, out.dlc = f.dlc;
  memcpy(out.data, f.data, sizeof out.data);
  return out;
}

// ---- the guard, as in takeover_guard/main.c ----

void guard_starts() {
  takeover_init(&guard.policy);
  guard.counter = 0;
  guard.verdict = takeover_decide(&guard.policy, now);
}

void send_decision() {
  const can_frame_t f = takeover_decision_frame(guard.verdict, ++guard.counter);
  if (!world.linked() || !chaka::unpack(to_car(f), car.decision)) return;
  car.seen.seen(now);
  car.rule.decision(car.decision, now);
}

void refresh_verdict() {
  if (!world.qnx) return;
  const takeover_verdict_t before = guard.verdict, v = takeover_decide(&guard.policy, now);
  guard.verdict = v;
  if (v.decision != before.decision || v.reason != before.reason || v.still_wrong != before.still_wrong || v.raised != before.raised)
    send_decision();
}

void guard_hears(const chaka::CanFrame& frame) {
  if (!world.linked()) return;
  const can_frame_t f = to_qnx(frame);
  car_status_t status;
  pilot_status_t pilot;
  if (takeover_read_car(&f, &status)) takeover_on_car(&guard.policy, &status, now);
  else if (takeover_read_pilot(&f, &pilot)) takeover_on_pilot(&guard.policy, &pilot, now);
  refresh_verdict();
}

// ---- the board, as in test_bench/main.cpp ----

bool decision_fresh() { return car.seen.alive(now) && !car.rule.decisions_lost(); }
bool qnx_says_driver() { return decision_fresh() && car.decision.decision == chaka::Takeover::Driver; }

void send_car() {
  chaka::CarStatus& s = car.status;
  ++s.counter;
  s.laser_mm = world.laser.mm;
  s.ultrasonic_mm = world.ultrasonic.mm;
  s.flags = chaka::car_flags(world.laser, world.ultrasonic, chaka::Source::Simulated);
  if (car.rule.tells_obstacle(s.counter)) s.flags |= chaka::kObstacleCut;
  s.driver = car.requests.now(qnx_says_driver(), car.rule.decisions_lost(), now);
  if (car.requests.by_itself()) s.flags |= chaka::kAsksByItself;
  if (car.manual.blocked()) s.flags |= chaka::kBlockedByHand;
  guard_hears(chaka::pack(s));
}

void send_pilot() {
  ++car.pilot.counter;
  car.pilot.confidence_pct = static_cast<uint8_t>(world.confidence < 0 ? 0 : world.confidence);
  if (world.confidence >= 0) guard_hears(chaka::pack(car.pilot));
}

bool wheels_wait() { return car.rule.state() == chaka::MotorState::WaitsForDriver && car.decision.decision == chaka::Takeover::Auto; }
bool qnx_can_obey() { return wheels_wait() || chaka::button_gives_back(car.decision); }

// The button here is always the one of the phone: row 8 of manual_drive.h.
void press_driver_button() {
  if (car.manual.giving()) return car.manual.stop_giving(now);
  const bool gives = (qnx_says_driver() || wheels_wait()) && car.manual.still();
  if (gives && car.decision.reason != chaka::TakeoverReason::NobodyTook) {
    const bool braked = car.manual.braked(now), in_steps = car.manual.gear() != chaka::Gear::D || car.manual.hand();
    const bool starts = braked && in_steps && qnx_can_obey() && car.manual.start_giving(car.rule, now);
    if (starts || !braked || in_steps || car.rule.sees_obstacle()) return;
  }
  const chaka::DriverRequest asked = car.requests.press(gives, qnx_can_obey(), now);
  car.rule.driver(asked);
  // As given_braked of main.cpp: a press that answers "nobody took over" gives nothing, and QNX must be able to obey it.
  car.given = asked == chaka::DriverRequest::GiveBack && car.decision.reason != chaka::TakeoverReason::NobodyTook && qnx_can_obey();
  send_car();
}

void follow_the_phone() {
  if (car.manual.giving() && !car.manual.goes_on_giving(car.rule, decision_fresh() && qnx_can_obey(), now)) {
  } else if (car.manual.shown(now)) {
    car.manual.stop_giving(now);
    press_driver_button();
  }
  if (decision_fresh() && car.decision.decision == chaka::Takeover::Auto) car.given = false;  // a STOP on the way is not AUTO (main.cpp)
  if (car.given && !car.manual.braked(now)) {
    car.given = false;
    car.rule.driver(chaka::DriverRequest::Take);
    car.requests.withdraw(now);
    send_car();
  }
  if (!car.manual.takes_the_car(car.rule, car.decision, now)) return;
  car.given = false;
  car.rule.driver(chaka::DriverRequest::Take);
  if (car.requests.take(now)) send_car();
}

void one_ms() {
  ++now;
  if (world.qnx && now % kTickMs == 0) {
    refresh_verdict();
    if (now % kDecisionMs == 0) send_decision();
  }
  if (now % kWatchMs == 0 && car.rule.sees(world.laser, world.ultrasonic)) send_car();
  follow_the_phone();
  car.turning = car.manual.update(car.rule, now);
  if (now % kFrameMs == 0) send_car(), send_pilot();
}

chaka::Distance distance(int mm) { return mm < 0 ? chaka::Distance{} : chaka::typed_distance(mm); }

}  // namespace

// ---- what the page calls ----

#define EXPORT(name) extern "C" __attribute__((export_name(#name)))

EXPORT(start) void start() {
  now = kStart;
  world = World{};
  car = Car{};
  guard_starts();
}

EXPORT(run) void run(int ms) {
  for (int i = 0; i < ms; ++i) one_ms();
}

// One message of the phone (remote_link.h). touched is 2 when the only finger is the one on the brake, as remote_link.cpp reads it.
// cuts: the count of obstacles that it has seen, of the last view.
EXPORT(hands) void hands(int throttle, int steering, int brake, int touched, int level, int cuts) {
  if (touched == 2 && (brake == 0 || throttle != 0)) return;  // remote_link.cpp drops it whole
  chaka::Controls c;
  c.throttle = static_cast<uint8_t>(throttle), c.steering = static_cast<int8_t>(steering);
  c.brake = brake != 0, c.touched = touched != 0, c.foot = touched == 2;
  c.level = static_cast<uint8_t>(level), c.cuts_seen = static_cast<uint8_t>(cuts);
  car.manual.controls(c, now);
}

EXPORT(gear) int gear(int wanted) { return car.manual.shift(static_cast<chaka::Gear>(wanted & 3), now); }
EXPORT(button) void button() { press_driver_button(); }
EXPORT(goodbye) void goodbye() { car.manual.lost(); }

// Below zero: that sensor, or the pilot, does not answer.
EXPORT(road) void road(int laser_mm, int ultrasonic_mm, int confidence) {
  world.laser = distance(laser_mm), world.ultrasonic = distance(ultrasonic_mm), world.confidence = confidence;
}

// A guard that comes back starts from zero, as the real one.
EXPORT(links) void links(int can, int wifi, int qnx) {
  const bool back = qnx != 0 && !world.qnx;
  world.can = can != 0, world.wifi = wifi != 0, world.qnx = qnx != 0;
  if (back) guard_starts();
}

// Numbers, in this order: seconds left and raised, of the guard; the same two on the phone, fresh, gear, moving, gives back,
// cuts, blocked; then the two sides of the wheels, in % of the PWM, and whether a person turns them; giving, something near, and
// what the last frame of the car asks for (DriverRequest), from which live_server.py writes a press. Only read: it changes nothing.
EXPORT(view) const int* view() {
  static int out[16];
  const chaka::CarView v = chaka::car_view(car.decision, decision_fresh(), car.rule.heard_qnx(), car.manual, now);
  const takeover_verdict_t& q = guard.verdict;
  const int all[16] = {q.seconds_left, q.raised, v.seconds_left, v.raised, decision_fresh(), static_cast<int>(v.gear), v.moving,
                       v.gives_back, v.cuts, car.manual.blocked(), car.turning.left, car.turning.right, car.manual.by_hand(),
                       v.giving, v.near, static_cast<int>(car.status.driver)};
  memcpy(out, all, sizeof out);
  return out;
}

// The words of both sides: 0 the decision of the guard, 1 its reason, 2 the fault that is still there (or none); 3 the state on the
// phone, 4 its cause, 5 the fault it still names.
EXPORT(words) const char* words(int which) {
  const chaka::CarView v = chaka::car_view(car.decision, decision_fresh(), car.rule.heard_qnx(), car.manual, now);
  switch (which) {
    case 0: return takeover_decision_name(guard.verdict.decision);
    case 1: return takeover_reason_name(guard.verdict.reason);
    case 2: return takeover_reason_name(guard.verdict.still_wrong);
    case 3: return v.state;
    case 4: return v.why;
    default: return v.still_wrong;
  }
}
