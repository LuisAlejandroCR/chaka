// test_box.cpp: what a person sees and hears from the box: its real loop(), speaker, screen and painter, with a clock, a bus
// and a QNX of their own. Each turn of loop() is one millisecond, and each test is a box that has just been switched on.
// The rules that the box puts together have their own tests in test/test_core. Run: make test
#include <sys/wait.h>
#include <unistd.h>

#include <condition_variable>
#include <mutex>
#include <thread>

#include "Arduino.h"
#include "WiFiUdp.h"
#include "can_bus.h"
#include "clip_frame.h"
#include "clip_jpeg.h"
#include "esp_idf.h"
#include "inter_text.h"

static int painted(const chaka::ClipPack& pack, const chaka::Shot& shot, bool swap_rb, const FrameMemory& mem, StripSink sink, void* ctx);
#define paint_frame painted  // to read what the screen is told
#include "../src/gateway/screen_task.cpp"
#undef paint_frame

using chaka::Caption;
using chaka::DriverRequest;
using chaka::Takeover;
using chaka::TakeoverReason;

void setup();
void loop();

// ---- The clock, and the tasks of the box: one thread runs at a time.

int64_t clock_us = 0;
static std::mutex baton;
static std::condition_variable passed;
static int whose_turn = 0;  // 0: the test
static thread_local int me = 0;
static std::vector<int64_t> wakes = {0};

static void pass_to(int who) {
  std::unique_lock<std::mutex> l(baton);
  whose_turn = who;
  passed.notify_all();
  passed.wait(l, [] { return whose_turn == me; });
}
int this_task() { return me; }
void wake_task(int task) { wakes[static_cast<size_t>(task)] = clock_us; }
void block_us(int64_t us) {
  wakes[static_cast<size_t>(me)] = clock_us + us;
  pass_to(0);
}
int start_task(void (*f)(void*)) {
  const int id = static_cast<int>(wakes.size());
  wakes.push_back(clock_us);
  std::thread([f, id] {
    me = id;
    {
      std::unique_lock<std::mutex> l(baton);
      passed.wait(l, [] { return whose_turn == me; });
    }
    f(nullptr);
  }).detach();
  return pdPASS;
}

uint32_t millis() { return static_cast<uint32_t>(clock_us / 1000); }
uint32_t micros() { return static_cast<uint32_t>(clock_us); }
void delay(uint32_t) {}

// ---- The world around the box: QNX decides and greets, and the car tells its state, each in its period.

static std::string typed, printed;
HostSerial Serial{&printed};
HostEsp ESP;
HostWiFi WiFi;
uint16_t panel[240][320];
std::vector<uint8_t> clips_partition;
int HostSerial::available() { return static_cast<int>(typed.size()); }
int HostSerial::read() {
  const char c = typed[0];
  typed.erase(0, 1);
  return c;
}

static std::deque<std::vector<uint8_t>> to_box;
static std::deque<chaka::CanFrame> on_bus;
static bool link_up = true, car_on = true;
static chaka::TakeoverDecision decision;
static chaka::CarStatus car;

std::string IPAddress::toString() const { return "host"; }
IPAddress HostWiFi::localIP() const { return {1}; }
int WiFiUDP::begin(uint16_t) { return 1; }
void WiFiUDP::stop() {}
int WiFiUDP::parsePacket() {
  if (to_box.empty()) return 0;
  in_len_ = to_box.front().size();
  memcpy(in_, to_box.front().data(), in_len_);
  to_box.pop_front();
  return static_cast<int>(in_len_);
}
int WiFiUDP::read(uint8_t* out, size_t size) {
  const size_t n = size < in_len_ ? size : in_len_;
  memcpy(out, in_, n);
  return static_cast<int>(n);
}
size_t WiFiUDP::write(const uint8_t*, size_t len) { return len; }
int WiFiUDP::endPacket() { return 1; }

namespace canbus {
bool begin(Mode, int, int, unsigned long) { return true; }
bool send(const chaka::CanFrame&, uint32_t) { return true; }
bool receive(chaka::CanFrame& out, uint32_t) {
  if (on_bus.empty()) return false;
  out = on_bus.front();
  on_bus.pop_front();
  return true;
}
Health health() {
  Health h;
  h.state = chaka::BusState::Running;
  return h;
}
void service() {}
}  // namespace canbus

static void send_decision() {
  ++decision.counter;
  uint8_t b[chaka::kMaxMsgLen];
  if (link_up) to_box.emplace_back(b, b + chaka::encode_frame(chaka::MsgType::CanTx, 0, chaka::pack(decision), b, sizeof(b)));
}
static void send_hello() {
  uint8_t b[chaka::kMaxMsgLen];
  if (link_up) to_box.emplace_back(b, b + chaka::encode_hello(0, b, sizeof(b)));
}
static void send_car() {
  ++car.counter;
  if (car_on) on_bus.push_back(chaka::pack(car));
}

// ---- What the box shows and plays.

static chaka::Shot shot;
static std::vector<Caption> captions;  // each one that came with a word
struct Heard {
  std::string name;
  uint32_t from, to;
  bool cut;
};
static std::vector<Heard> sounds;

static int painted(const chaka::ClipPack& pack, const chaka::Shot& s, bool swap_rb, const FrameMemory& mem, StripSink sink, void* ctx) {
  if (s.word && (captions.empty() || captions.back() != s.caption)) captions.push_back(s.caption);
  shot = s;
  return paint_frame(pack, s, swap_rb, mem, sink, ctx);
}
int clip_jpeg(ClipJpegRead, ClipJpegBlock, void*, int, int, void*, size_t) { return 0; }  // the clips of this test are empty

// The speaker says at the end of each sound which one it was and how long it took.
static void listen() {
  for (size_t end; (end = printed.find('\n')) != std::string::npos; printed.erase(0, end + 1)) {
    const std::string line = printed.substr(0, end);
    char name[24];
    unsigned ms = 0;
    if (sscanf(line.c_str(), "sound %23s ms %u", name, &ms) == 2) sounds.push_back({name, millis() - ms, millis(), line.find(" cut") != std::string::npos});
    if (getenv("V") && line.compare(0, 4, "stat") && line.compare(0, 4, "perf")) ::printf("%7u %s\n", millis(), line.c_str());
  }
}

static void run(uint32_t ms) {
  for (const int64_t end = clock_us + ms * 1000LL; clock_us < end;) {
    const int64_t turn_us = clock_us + 1000;
    for (;;) {  // the tasks that are due before this turn of loop(), in their order
      size_t next = 1;
      for (size_t i = 1; i < wakes.size(); ++i)
        if (wakes[i] < wakes[next]) next = i;
      if (next >= wakes.size() || wakes[next] >= turn_us) break;
      if (wakes[next] > clock_us) clock_us = wakes[next];
      pass_to(static_cast<int>(next));
    }
    clock_us = turn_us;
    if (millis() % 100 == 0) send_car();
    if (millis() % 200 == 50) send_decision();
    if (millis() % 500 == 0) send_hello();
    loop();
    listen();
  }
}

static int count(const char* name, uint32_t since) {
  int n = 0;
  for (const Heard& h : sounds) n += h.name == name && h.from >= since;
  return n;
}
static bool was_shown(Caption c) {
  for (const Caption x : captions)
    if (x == c) return true;
  return false;
}
static bool shows(Caption c, bool take_over = false) { return shot.word && shot.caption == c && shot.take_over == take_over; }

static int checks = 0, failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    ++checks;                                                         \
    if (!(cond)) {                                                    \
      ++failures;                                                     \
      fprintf(stderr, "FAIL %s:%d %s\n", __func__, __LINE__, #cond);  \
    }                                                                 \
  } while (0)

// ---- What happens to the box.

static void says(Takeover t, TakeoverReason why, bool raised = false) {
  decision = {};
  decision.decision = t;
  decision.reason = why;
  decision.raised = raised;
  if (t == Takeover::TakeOver) decision.seconds_left = 5;
  send_decision();
}
static void car_asks(DriverRequest r, bool by_itself = false) {
  car.driver = r;
  car.flags = static_cast<uint8_t>(chaka::kLaserValid | chaka::kUltrasonicValid | (by_itself ? chaka::kAsksByItself : 0));
  send_car();
}
static void press_box() {
  button_down = true;
  run(60);
  button_down = false;
}
static void power_on() {
  setup();
  car_asks(DriverRequest::None);
}
// A person gave the car to the autopilot, and all was fine for a while.
static void drive() {
  says(Takeover::Driver, TakeoverReason::DriverTook);
  run(1500);
  car_asks(DriverRequest::GiveBack);
  run(300);
  car_asks(DriverRequest::None);
  run(300);
  says(Takeover::Auto, TakeoverReason::PathClear);
  run(3000);
  CHECK(shows(Caption::PathClear));
  captions.clear();
}
// The person takes the car, QNX hears it at once, and the car asks for a second.
static void take() {
  car_asks(DriverRequest::Take);
  says(Takeover::Driver, TakeoverReason::DriverTook);
  run(1000);
  car_asks(DriverRequest::None);
}

static void a_person_who_takes_the_car_is_not_called() {
  power_on();
  drive();
  const uint32_t since = millis();
  take();
  run(9000);
  CHECK(shows(Caption::YouAreDriving));
  CHECK(count("driver", since) == 1);
  CHECK(sounds.back().name == "driver");
}

// Finding 1. The link is lost for 800 ms: the car stops at 600 and asks for the driver by itself. Nobody has answered.
static void a_short_loss_does_not_make_a_driver() {
  power_on();
  drive();
  const uint32_t since = millis();
  link_up = false;
  run(600);
  car_asks(DriverRequest::Take, true);
  run(150);
  CHECK(shows(Caption::GuardSilent));  // the car has stopped: this is no longer AUTO
  run(50);
  link_up = true;
  says(Takeover::Driver, TakeoverReason::PilotSilent);
  run(500);
  says(Takeover::Driver, TakeoverReason::DriverTook);
  run(700);
  car_asks(DriverRequest::None);
  run(9000);
  CHECK(shows(Caption::NobodyTook));
  CHECK(!was_shown(Caption::YouAreDriving));
  CHECK(count("unsure", since) == 1 && count("say-lost", since) == 1 && count("say-takeover", since) == 1);
  CHECK(count("harder", since) >= 3);
  CHECK(count("driver", since) == 0);
  press_box();
  const uint32_t answered = millis();
  run(9000);
  CHECK(shows(Caption::YouAreDriving));
  CHECK(count("say-driver", answered - 100) == 1);
  CHECK(sounds.back().name == "say-driver");
}

// Finding 1. The car does not hear QNX any more, but QNX hears the car: it says that a driver took over.
static void a_deaf_car_does_not_make_a_driver() {
  power_on();
  drive();
  const uint32_t since = millis();
  car_asks(DriverRequest::Take, true);
  run(10);
  says(Takeover::Driver, TakeoverReason::DriverTook);
  run(9000);
  CHECK(shows(Caption::NobodyTook));
  CHECK(!was_shown(Caption::YouAreDriving));
  CHECK(count("harder", since) >= 3);
  car_asks(DriverRequest::Take);  // the button of the car: now it is a person
  const uint32_t answered = millis();
  run(9000);
  CHECK(shows(Caption::YouAreDriving));
  CHECK(count("harder", answered + 100) == 0);
}

// Finding 2. The button says what is on the screen, also before the new state has held for long enough to have its tone.
static void the_button_never_names_the_autopilot_in_a_warning() {
  power_on();
  for (const uint32_t after : {10, 150, 350}) {
    drive();
    const uint32_t since = millis();
    says(Takeover::TakeOver, TakeoverReason::SensorMissing);
    run(after);
    press_box();
    run(3000);
    CHECK(shows(Caption::SensorMissing, true));
    CHECK(count("say-auto", since) == 0);
    CHECK(count("say-takeover", since) == 2);  // the alarm says it, and the button too
    take();
    run(1000);
  }
}

// Finding 3. The box starts again while the car drives: the car has stopped, and it asks for the driver until QNX is back.
static void a_box_that_restarts_calls_the_person() {
  link_up = false;
  power_on();
  car_asks(DriverRequest::Take, true);
  run(2000);
  CHECK(shows(Caption::QnxLost) || shows(Caption::GuardSilent));
  CHECK(count("unsure", 0) == 1);
  link_up = true;
  says(Takeover::Driver, TakeoverReason::CarSilent);
  run(500);
  says(Takeover::Driver, TakeoverReason::DriverTook);
  run(100);
  car_asks(DriverRequest::None);
  run(9000);
  CHECK(shows(Caption::NobodyTook));
  CHECK(!was_shown(Caption::YouAreDriving) && !was_shown(Caption::WaitQnx));
  CHECK(count("harder", 2500) >= 3);
}

// A car that never heard QNX does not ask for anything: the person has been at the wheel since power-on.
static void a_first_start_calls_nobody() {
  link_up = false;
  power_on();
  run(3000);
  CHECK(shows(Caption::WaitQnx));
  link_up = true;
  says(Takeover::Driver, TakeoverReason::CarSilent);
  run(500);
  says(Takeover::Driver, TakeoverReason::DriverTook);
  run(9000);
  CHECK(shows(Caption::YouAreDriving));
  CHECK(count("unsure", 0) == 0 && count("harder", 0) == 0);
}

// Finding 4. A press that came before the failure is not its answer.
static void a_press_from_before_answers_nothing() {
  power_on();
  drive();
  press_box();
  run(200);
  const uint32_t since = millis();
  says(Takeover::Driver, TakeoverReason::SensorMissing);
  run(9000);
  CHECK(count("harder", since) >= 3);
}

// Nor is one that comes with it, before the alarm could be heard. And the box does not say that this person drives.
static void a_press_with_the_failure_answers_nothing() {
  power_on();
  drive();
  const uint32_t since = millis();
  says(Takeover::Driver, TakeoverReason::SensorMissing);
  press_box();
  run(9000);
  CHECK(count("harder", since) >= 3);
  CHECK(count("say-driver", since) == 0 && count("say-takeover", since) == 1);
  press_box();
  const uint32_t answered = millis();
  run(9000);
  CHECK(count("say-driver", answered - 100) == 1 && count("harder", answered) == 0);
}

// Finding 5. A demo that was left on hides nothing that needs a person.
static void an_alarm_ends_the_demo() {
  power_on();
  drive();
  typed = "demo 5\n";
  run(2000);
  const uint32_t since = millis();
  says(Takeover::TakeOver, TakeoverReason::SensorMissing);
  run(300);
  CHECK(shows(Caption::SensorMissing, true));
  run(1000);
  CHECK(count("takeover", since) == 1);
  take();
  run(1000);
  // And what a demo plays is not a live alarm.
  typed = "demo 5\n";
  run(1000);
  typed = "demo 8\n";
  const uint32_t lost = millis();
  run(4000);
  CHECK(shows(Caption::QnxLost));
  CHECK(count("unsure", lost) == 2);
  typed = "demo 0\n";
  run(1000);
  CHECK(shows(Caption::YouAreDriving));
}

// Empty clips with the real lengths: enough to know which one is on the screen.
static void insert_clips() {
  constexpr uint16_t kLen[chaka::kClipCount] = {192, 48, 24, 48, 19, 36, 19, 72, 36, 48, 24, 24};
  uint16_t total = 0;
  for (const uint16_t n : kLen) total = static_cast<uint16_t>(total + n);
  const size_t data = chaka::kPackHeaderLen + chaka::kPackEntryLen * (chaka::kClipCount + total);
  std::vector<uint8_t>& p = clips_partition;
  p.assign(data + 4, 0);
  const auto put = [&](size_t at, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) p[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
  };
  memcpy(p.data(), "CHKCLIP1", 8);
  put(8, 320, 2), put(10, 240, 2), put(12, 24, 1), put(13, chaka::kClipCount, 1), put(14, total, 2), put(16, static_cast<uint32_t>(p.size()), 4);
  size_t at = chaka::kPackHeaderLen;
  uint16_t first = 0;
  for (uint8_t i = 0; i < chaka::kClipCount; ++i, at += chaka::kPackEntryLen) {
    put(at, i, 1), put(at + 2, first, 2), put(at + 4, kLen[i], 2);
    first = static_cast<uint16_t>(first + kLen[i]);
  }
  for (; at < data; at += chaka::kPackEntryLen) put(at, static_cast<uint32_t>(data), 4), put(at + 4, 4 | 0x80000000u, 4);
  memcpy(p.data() + data, "\xFF\xD8\xFF\xD9", 4);
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = chaka::kPackHeaderLen; i < data; ++i)
    for (int b = 0; b < 8; ++b) crc = ((crc ^ (p[i] >> b)) & 1) ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
  put(20, ~crc, 4);
}

// Finding 6. The logo plays while there is nothing to say, and not over a decision of QNX or an alarm.
static void a_decision_ends_the_logo() {
  insert_clips();
  link_up = false;
  power_on();
  run(1500);
  CHECK(!shot.word && shot.clip == chaka::ClipId::Intro && count("piece1", 0) == 1);
  link_up = true;
  says(Takeover::Auto, TakeoverReason::PathClear);
  run(300);
  CHECK(shows(Caption::PathClear));
}
static void an_alarm_ends_the_logo() {
  insert_clips();
  link_up = false;
  power_on();
  car_asks(DriverRequest::Take, true);
  run(500);
  CHECK(shot.word && !shows(Caption::WaitQnx));
  CHECK(count("piece1", 0) == 0);
}

// Finding 7. "Autopilot on" is over as soon as it is no longer true.
static void a_phrase_ends_with_its_state() {
  power_on();
  drive();
  press_box();
  run(150);
  const uint32_t stopped = millis();
  says(Takeover::Stop, TakeoverReason::Obstacle);
  run(1500);
  bool cut = false;
  for (const Heard& h : sounds) cut |= h.name == "say-auto" && h.cut && h.to < stopped + 300;  // the next look, and the silence after a sound
  CHECK(cut);
  CHECK(count("stop", stopped) == 1);
}

// A tone that waited for the phrase before it is not played once its state is over.
static void an_old_tone_is_not_played() {
  power_on();
  drive();
  says(Takeover::Stop, TakeoverReason::Obstacle);
  run(1500);
  typed = "demo say-stop\n";  // it lasts 1.35 s
  run(100);
  const uint32_t since = millis();
  says(Takeover::Auto, TakeoverReason::PathClear);
  run(600);
  says(Takeover::Stop, TakeoverReason::Obstacle);
  run(3000);
  CHECK(count("auto", since) == 0);
  CHECK(count("stop", since) == 1);
}

// Finding 7. Both sensors fail and the person presses while the car still rolls: that is an answer.
static void a_press_while_the_car_rolls_is_an_answer() {
  power_on();
  drive();
  const uint32_t since = millis();
  says(Takeover::Driver, TakeoverReason::SensorMissing);
  run(700);
  CHECK(count("harder", since) == 1);
  car_asks(DriverRequest::Take);
  run(9000);
  CHECK(count("harder", since) == 1);
}

// An alarm that starts silences whatever sounds, and a tone of an alarm that ended does not go on.
static void an_alarm_cuts_the_sound_before_it() {
  power_on();
  drive();
  typed = "demo say-stop\n";  // a test of the speaker: no state ends it
  run(200);
  const uint32_t asked = millis();
  says(Takeover::TakeOver, TakeoverReason::SensorMissing);
  run(700);
  CHECK(sounds.size() > 1 && sounds.back().name == "takeover" && sounds[sounds.size() - 2].name == "say-stop" && sounds[sounds.size() - 2].cut);
  CHECK(sounds.back().from < asked + 400);
  run(4000);
  says(Takeover::TakeOver, TakeoverReason::SensorMissing, true);
  for (int ms = 0; ms < 2000 && count("harder", asked) == 0; ++ms) run(1);  // it has just ended
  run(730);                                                                 // and the next one has just started
  take();
  bool cut = false;
  for (const Heard& h : sounds) cut |= h.name == "harder" && h.cut;
  CHECK(cut);
}

// The person drives with the phone, and the car holds the wheels for an obstacle. QNX goes on saying DRIVER.
static void an_obstacle_that_stops_the_person_is_shown() {
  power_on();
  drive();
  take();
  run(2000);
  const uint32_t since = millis();
  car.flags |= chaka::kBlockedByHand;
  run(200);
  CHECK(shows(Caption::ObstacleAhead));
  run(3000);
  CHECK(count("stop", since) == 1);
  press_box();
  run(2000);
  CHECK(count("say-stop", since) == 1 && count("say-driver", since) == 0);
  car.flags &= static_cast<uint8_t>(~chaka::kBlockedByHand);
  run(200);
  CHECK(shows(Caption::YouAreDriving));
  run(9000);
  CHECK(count("stop", since) == 1 && count("driver", since) == 1 && sounds.back().name == "driver");
  // With a fault pending too: the person has the car, and the phone says STOP.
  says(Takeover::Driver, TakeoverReason::SensorsDisagree);
  car.flags |= chaka::kBlockedByHand;
  run(1000);
  CHECK(shows(Caption::ObstacleAhead));
  // A car that is off the bus says nothing any more.
  car_on = false;
  run(1000);
  CHECK(shows(Caption::SensorsDisagree));
}

static void a_blocked_car_hides_no_call() {
  power_on();
  drive();
  car.flags |= chaka::kBlockedByHand;
  says(Takeover::TakeOver, TakeoverReason::LowConfidence);
  run(3000);
  CHECK(shows(Caption::LowConfidence, true));
  says(Takeover::Driver, TakeoverReason::NobodyTook);
  run(3000);
  CHECK(shows(Caption::NobodyTook));
  press_box();
  run(1000);
  CHECK(shows(Caption::NobodyTook));
  link_up = false;
  run(3000);
  CHECK(shows(Caption::QnxLost));
  CHECK(!was_shown(Caption::ObstacleAhead));
}

// The word is painted as it is named: the rightmost light of its line tells which one it is.
static void the_panel_says_take_over() {
  power_on();
  drive();
  says(Takeover::TakeOver, TakeoverReason::SensorMissing);
  run(500);
  const auto is_painted = [](const TextMask& m) {
    for (int y = 0; y < m.h; ++y)
      for (int x = 0; x < m.w; ++x) {
        const int i = y * m.w + x, ink = m.bits[i / 2] >> (i % 2 * 4) & 15;
        if ((ink > 7) != (panel[210 + m.dy + y][14 + m.dx + x] != 0) && (ink == 0 || ink == 15)) return false;
      }
    return true;
  };
  CHECK(is_painted(kWordTakeOver));
  take();
  run(500);
  CHECK(is_painted(kWordDriver) && !is_painted(kWordTakeOver));
}

int main(int argc, char** argv) {
#define TEST(f) {#f, f}
  static const struct {
    const char* name;
    void (*run)();
  } tests[] = {TEST(a_person_who_takes_the_car_is_not_called), TEST(a_short_loss_does_not_make_a_driver), TEST(a_deaf_car_does_not_make_a_driver),
               TEST(the_button_never_names_the_autopilot_in_a_warning), TEST(a_box_that_restarts_calls_the_person), TEST(a_first_start_calls_nobody),
               TEST(a_press_from_before_answers_nothing), TEST(a_press_with_the_failure_answers_nothing), TEST(an_alarm_ends_the_demo), TEST(a_decision_ends_the_logo), TEST(an_alarm_ends_the_logo),
               TEST(a_phrase_ends_with_its_state), TEST(an_old_tone_is_not_played), TEST(a_press_while_the_car_rolls_is_an_answer), TEST(an_alarm_cuts_the_sound_before_it),
               TEST(an_obstacle_that_stops_the_person_is_shown), TEST(a_blocked_car_hides_no_call), TEST(the_panel_says_take_over)};
  int bad = 0, all = 0;
  for (const auto& t : tests) {
    if (argc > 1 && strcmp(argv[1], t.name) != 0) continue;
    ++all;
    fflush(stdout);
    const pid_t child = fork();  // a box of its own: what one test leaves behind is not there for the next one
    if (child == 0) {
      alarm(60);  // a test that never ends is a failure too
      t.run();
      fflush(stdout);
      _exit(failures || !checks);
    }
    int status = 0;
    waitpid(child, &status, 0);
    if (status != 0) ++bad, fprintf(stderr, "FAIL %s\n", t.name);
  }
  printf("test_box: %d tests, %d failed\n", all, bad);
  return bad ? 1 : 0;
}
