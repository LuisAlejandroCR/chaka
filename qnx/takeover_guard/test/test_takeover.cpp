// test_takeover.cpp: host tests of the takeover guard's pure C files (no QNX needed). Two parts: the rule, one
// case per reason for AUTO, STOP and DRIVER, and the button and the bytes with the firmware's own code in chaka_core.
// Run with: make test
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../takeover_frames.h"
#include "../takeover_limits.h"
#include "car_inputs.h"
#include "takeover_frames.h"

static int failures = 0, checks = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            printf("FAIL %s:%d %s\n", __func__, __LINE__, #cond);         \
        }                                                                 \
    } while (0)

constexpr uint16_t kFar = 900, kNear = TAKEOVER_STOP_MM - 100;

// A car and an autopilot on the bench: every step sends both frames and lets 100 ms go by.
struct Bench {
    takeover_policy_t t;
    uint64_t now = 100000;
    car_status_t car{kFar, kFar, true, true, DRIVER_NONE, 0};
    pilot_status_t pilot{90, 0};
    bool car_talks = true, pilot_talks = true;

    Bench() { takeover_init(&t); }
    void send_car() {
        car.counter++;
        takeover_on_car(&t, &car, now);
    }
    void send_pilot() {
        pilot.counter++;
        takeover_on_pilot(&t, &pilot, now);
    }
    void step(int n = 1) {
        for (int i = 0; i < n; i++) {
            now += 100;
            car.counter++;
            pilot.counter++;
            if (car_talks) takeover_on_car(&t, &car, now);
            if (pilot_talks) takeover_on_pilot(&t, &pilot, now);
            takeover_decide(&t, now);
        }
    }
    bool says(takeover_decision_t d, takeover_reason_t r) {
        const takeover_verdict_t v = takeover_decide(&t, now);
        if (v.decision != d || v.reason != r)
            printf("  got %s (%s)\n", takeover_decision_name(v.decision), takeover_reason_name(v.reason));
        return v.decision == d && v.reason == r;
    }
    bool drives() { return says(TAKEOVER_AUTO, REASON_PATH_CLEAR); }
    bool waits_for_the_button() { return says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK); }
    // One press on the car, as firmware/src/test_bench sends it: the request in three frames, and then nothing.
    void press() {
        car.driver = DRIVER_GIVE_BACK;
        step(3);
        car.driver = DRIVER_NONE;
        step(3);
    }
};

static Bench healthy() {
    Bench b;
    b.step(10);
    b.press();
    CHECK(b.drives());
    return b;
}

static void starts_with_the_driver() {
    takeover_policy_t t;
    takeover_init(&t);
    for (uint64_t now : {0ull, 1ull, 100000ull}) {  // a clock at zero must not look fresh
        const takeover_verdict_t v = takeover_decide(&t, now);
        CHECK(v.decision == TAKEOVER_DRIVER && v.reason == REASON_CAR_SILENT);
    }
}

static void auto_when_everything_is_fine() {
    Bench b;
    b.step(5);
    // Fine, but not for long enough yet. The last thing wrong was the autopilot: the car was heard first.
    CHECK(b.says(TAKEOVER_DRIVER, REASON_PILOT_SILENT));
    b.step();
    CHECK(b.waits_for_the_button());
    b.step(50);
    CHECK(b.waits_for_the_button());                    // nobody handed the car over since the guard started
    b.press();
    CHECK(b.drives());
    b.car.laser_mm = b.car.ultrasonic_mm = 8190;        // nothing in range of either sensor is a clear path
    b.step();
    CHECK(b.drives());
    b.car.ultrasonic_mm = 3000;                         // beyond the laser's reach the two are not compared
    b.car.laser_mm = TAKEOVER_RANGE_MM;
    b.step();
    CHECK(b.drives());
}

static void stop_when_both_see_an_obstacle() {
    Bench b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));      // at once, no settling
    b.car.laser_mm = 20;                                // both near but far apart: still an obstacle
    b.car.ultrasonic_mm = TAKEOVER_STOP_MM - 1;
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.car.laser_mm = TAKEOVER_STOP_MM - 10;             // they agree and the nearest is inside the limit
    b.car.ultrasonic_mm = TAKEOVER_STOP_MM + 10;
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.pilot.confidence_pct = 5;                         // an unsure or silent autopilot does not cancel the stop
    b.pilot_talks = false;
    b.step(10);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));

    b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = TAKEOVER_STOP_MM;
    b.step();
    CHECK(b.drives());                                  // exactly at the limit is not closer than the limit
}

static void driver_when_sensors_disagree() {
    Bench b = healthy();
    b.car.ultrasonic_mm = kNear;                        // glass: the laser goes through, the ultrasound does not
    b.step(1 + TAKEOVER_ONE_SIDED_MS / 100);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.car.laser_mm = 600;
    b.car.ultrasonic_mm = 600 + TAKEOVER_AGREE_MM;
    b.step(6);
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.drives());
    b.car.ultrasonic_mm++;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));  // none of them sees an obstacle: at once
}

// A hand in front of the car, or leaving it, reaches one sensor before the other. If that were a fault, every
// obstacle would end in DRIVER and the button, never in STOP.
static void one_sensor_sees_the_obstacle_first() {
    Bench b = healthy();
    for (int i = 0; i < 3; i++) {
        b.car.laser_mm = kNear;
        b.step(TAKEOVER_ONE_SIDED_MS / 100);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));  // it brakes at once, for the nearest one
        b.car.ultrasonic_mm = kNear;
        b.step(20);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        b.car.laser_mm = kFar;
        b.step(TAKEOVER_ONE_SIDED_MS / 100);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        b.car.ultrasonic_mm = kFar;
        b.step(5);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        b.step();
        CHECK(b.drives());                              // and nobody had to press anything
    }
    b.car.laser_mm = kNear;                             // the other one never sees it: they disagree
    b.step(TAKEOVER_ONE_SIDED_MS / 100);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));

    b = healthy();
    for (int i = 0; i < 20; i++) {                      // a sensor that flickers does not stop the clock
        b.car.laser_mm = i % 2 ? kFar : kNear;
        b.step();
    }
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
}

static void driver_when_a_sensor_is_missing() {
    for (int which = 0; which < 3; which++) {
        Bench b = healthy();
        b.car.laser_valid = which == 1;
        b.car.ultrasonic_valid = which == 0;
        b.step();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSOR_MISSING));
    }
}

static void driver_when_confidence_is_low() {
    Bench b = healthy();
    b.pilot.confidence_pct = TAKEOVER_CONFIDENCE - 1;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
    b.pilot.confidence_pct = TAKEOVER_CONFIDENCE;
    b.step(6);
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.drives());
}

static void driver_when_someone_goes_silent() {
    Bench b = healthy();
    b.pilot_talks = false;
    b.step(4);
    CHECK(b.drives());
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_PILOT_SILENT));
    b = healthy();
    b.car_talks = false;
    b.step(5);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));

    b = healthy();                                      // a frozen sender repeats its counter: not alive
    for (int i = 0; i < 5; i++) {
        b.now += 100;
        b.pilot.counter++;
        takeover_on_pilot(&b.t, &b.pilot, b.now);
        CHECK(!takeover_on_car(&b.t, &b.car, b.now));
    }
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
}

static void deadline_pulse_loses_to_a_newer_frame() {
    Bench b = healthy();
    CHECK(!takeover_on_deadline(&b.t.car, b.now + TAKEOVER_SILENCE_MS - 1));
    CHECK(b.drives());
    CHECK(takeover_on_deadline(&b.t.car, b.now + TAKEOVER_SILENCE_MS));
    CHECK(!b.t.car.fresh && b.t.pilot.fresh);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
}

static void driver_keeps_control_until_giving_it_back() {
    Bench b = healthy();
    b.car.driver = DRIVER_TAKE;
    b.step();
    CHECK(b.waits_for_the_button());                    // at once, no settling
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;       // the human drives, even towards an obstacle
    b.step();
    CHECK(b.waits_for_the_button());
    b.car.laser_mm = b.car.ultrasonic_mm = kFar;
    b.car.driver = DRIVER_NONE;                         // the car box restarted: the driver still has control
    b.step(20);
    CHECK(b.waits_for_the_button());
    b.car_talks = false;
    b.step(20);
    b.car_talks = true;
    b.step(20);
    CHECK(b.waits_for_the_button());
    b.car.driver = DRIVER_GIVE_BACK;
    b.step(5);
    CHECK(b.waits_for_the_button());                    // and the autopilot still waits for things to settle
    b.step();
    CHECK(b.drives());

    b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;
    b.step();
    b.car.driver = DRIVER_TAKE;                         // taken from a car that had stopped: at once too
    b.step();
    CHECK(b.waits_for_the_button());
}

// The causes of DRIVER that are not the button, each one as something that breaks and gets fixed.
struct Fault {
    takeover_reason_t reason;
    void (*set)(Bench &b, bool broken);
};
static const Fault kFaults[] = {
    {REASON_CAR_SILENT, [](Bench &b, bool broken) { b.car_talks = !broken; }},
    {REASON_SENSOR_MISSING, [](Bench &b, bool broken) { b.car.laser_valid = !broken; }},
    {REASON_SENSORS_DISAGREE, [](Bench &b, bool broken) { b.car.ultrasonic_mm = broken ? 600 : kFar; }},
    {REASON_PILOT_SILENT, [](Bench &b, bool broken) { b.pilot_talks = !broken; }},
    {REASON_LOW_CONFIDENCE, [](Bench &b, bool broken) { b.pilot.confidence_pct = broken ? 40 : 90; }},
};

static void a_fixed_fault_waits_for_the_button() {
    for (const Fault &f : kFaults) {
        Bench b = healthy();
        f.set(b, true);
        b.step(5);
        CHECK(b.says(TAKEOVER_DRIVER, f.reason));
        f.set(b, false);
        b.step(5);
        CHECK(b.says(TAKEOVER_DRIVER, f.reason));       // the reason stays until it is gone for good
        b.step();
        CHECK(b.waits_for_the_button());
        b.step(100);
        CHECK(b.waits_for_the_button());                // it never comes back by itself
        b.car.driver = DRIVER_GIVE_BACK;
        b.step(5);
        CHECK(b.waits_for_the_button());                // not the fault that is already fixed
        b.car.driver = DRIVER_NONE;
        b.step();
        CHECK(b.drives());                              // one press is enough
        b.step(20);
        CHECK(b.drives());
    }
}

static void a_press_during_the_fault_is_not_kept() {
    for (const Fault &f : kFaults) {
        Bench b = healthy();
        f.set(b, true);
        b.step(5);
        b.press();
        CHECK(b.says(TAKEOVER_DRIVER, f.reason));
        f.set(b, false);
        b.step(20);
        CHECK(b.waits_for_the_button());
        b.press();                                      // the same press, once everything is fine, does count
        CHECK(b.drives());

        f.set(b, true);                                 // pressed a moment too early: the fault is not gone for good yet
        b.step(5);
        f.set(b, false);
        b.step(2);
        b.press();
        b.step(20);
        CHECK(b.waits_for_the_button());

        // Pressed during the fault by a car that repeats it for ever: fixing the fault is not a press either.
        b.press();
        f.set(b, true);
        b.step(5);
        b.car.driver = DRIVER_GIVE_BACK;
        b.step(10);
        f.set(b, false);
        b.step(20);
        CHECK(b.waits_for_the_button());
    }
}

static void a_repeated_give_back_is_one_press() {
    Bench b;
    b.car.driver = DRIVER_GIVE_BACK;                    // the guard starts next to a car that already says it
    b.step(50);
    CHECK(b.waits_for_the_button());
    b.car.driver = DRIVER_NONE;
    b.step();
    b.car.driver = DRIVER_GIVE_BACK;
    b.step(6);
    CHECK(b.drives());
    b.pilot.confidence_pct = 0;                         // and it goes on saying it when the next fault comes and goes
    b.step();
    b.pilot.confidence_pct = 90;
    b.step(50);
    CHECK(b.waits_for_the_button());
}

// The button of the firmware and this rule together: what the car sends after a press, with frames lost on the way.
static void the_button_of_the_firmware_needs_one_press() {
    for (int lost = 0; lost < 3; lost++) {
        Bench b = healthy();
        chaka::DriverRequests button;
        const auto run = [&](int steps, int losing = 0) {
            for (int i = 0; i < steps; i++) {
                const bool qnx_says_driver = takeover_decide(&b.t, b.now).decision == TAKEOVER_DRIVER;
                b.car.driver = static_cast<driver_request_t>(button.now(qnx_says_driver, static_cast<uint32_t>(b.now)));
                b.car_talks = i >= losing;
                b.step();
            }
        };
        const auto press = [&] {
            button.press(takeover_decide(&b.t, b.now).decision == TAKEOVER_DRIVER, static_cast<uint32_t>(b.now));
        };
        for (int fault = 0; fault < 3; fault++) {
            b.pilot.confidence_pct = 40;
            run(5);
            press();
            run(10);
            b.pilot.confidence_pct = 90;
            run(20);
            CHECK(b.waits_for_the_button());
            press();
            run(10, lost);
            CHECK(b.drives());
        }
        press();                                        // and one press takes it
        run(3, lost);
        run(2);
        CHECK(b.waits_for_the_button());
        run(20);
        CHECK(b.waits_for_the_button());
    }
}

// One read of the bridge can bring several frames, and the guard asks only once at the end: a fault in the first one
// counts although the next one is fine again.
static void a_fault_counts_when_the_next_frame_hides_it() {
    for (uint16_t distance : {kFar, kNear}) {
        Bench b = healthy();
        b.car.laser_mm = b.car.ultrasonic_mm = distance;
        b.step(10);
        b.car.laser_valid = false;
        b.send_car();
        b.car.laser_valid = true;
        b.send_car();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSOR_MISSING));
        b.car.laser_mm = b.car.ultrasonic_mm = kFar;
        b.step(20);
        CHECK(b.waits_for_the_button());
        b.press();
        CHECK(b.drives());
    }
    Bench b = healthy();
    b.pilot.confidence_pct = 40;
    b.send_pilot();
    b.pilot.confidence_pct = 90;
    b.send_pilot();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
    b.step(20);
    CHECK(b.waits_for_the_button());
}

static void an_obstacle_does_not_need_the_button() {
    Bench b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;
    b.step(50);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.car.laser_mm = b.car.ultrasonic_mm = kFar;
    b.step(6);
    CHECK(b.drives());

    b.pilot.confidence_pct = 40;                        // a fault, then an obstacle: the human still has the car
    b.step();
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;
    b.step(20);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
    b.press();                                          // the obstacle does not hide the fault from the button
    b.pilot.confidence_pct = 90;
    b.car.laser_mm = b.car.ultrasonic_mm = kFar;
    b.step(20);
    CHECK(b.waits_for_the_button());
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;       // the fault and the press arrive together: still a fault
    b.step(10);
    b.pilot.confidence_pct = 40;
    b.pilot.counter++;
    takeover_on_pilot(&b.t, &b.pilot, b.now);
    b.car.driver = DRIVER_GIVE_BACK;
    b.car.counter++;
    takeover_on_car(&b.t, &b.car, b.now);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
    b.car.driver = DRIVER_NONE;
    b.pilot.confidence_pct = 90;
    b.step(20);                                         // given back in front of an obstacle: the autopilot brakes
    b.step();
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.car.laser_mm = b.car.ultrasonic_mm = kFar;
    b.step(6);
    CHECK(b.drives());
}

// The car had only braked, and then something broke: the obstacle going away does not make up for it.
static void a_fault_during_a_stop_waits_for_the_button() {
    const Fault faults[] = {
        {REASON_SENSOR_MISSING, [](Bench &b, bool broken) { b.car.laser_valid = !broken; }},
        {REASON_SENSOR_MISSING, [](Bench &b, bool broken) { b.car.ultrasonic_valid = !broken; }},
        {REASON_CAR_SILENT, [](Bench &b, bool broken) { b.car_talks = !broken; }},
    };
    for (const Fault &f : faults) {
        Bench b = healthy();
        b.car.laser_mm = b.car.ultrasonic_mm = kNear;
        b.step(10);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        f.set(b, true);
        b.step(5);
        CHECK(b.says(TAKEOVER_DRIVER, f.reason));
        f.set(b, false);                                // fixed with the obstacle still there
        b.step(20);
        CHECK(b.waits_for_the_button());
        b.car.laser_mm = b.car.ultrasonic_mm = kFar;
        b.step(20);
        CHECK(b.waits_for_the_button());
        b.press();
        CHECK(b.drives());
    }
}

static void autopilot_returns_only_when_things_settle() {
    Bench b = healthy();
    for (int i = 0; i < 10; i++) {                      // a reading that flickers never gives the car back
        b.car.ultrasonic_mm = i % 2 ? kFar : 600;
        b.step();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    }
    b.step(4);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.step();
    CHECK(b.waits_for_the_button());
    b.car.driver = DRIVER_GIVE_BACK;
    b.step(3);
    b.car.ultrasonic_mm = 600;                          // it fails again right after the press: the press is spent
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.car.ultrasonic_mm = kFar;
    b.step(20);
    CHECK(b.waits_for_the_button());
}

static can_frame_t from_firmware(const chaka::CanFrame &in) {
    can_frame_t f{in.id, in.extended, in.remote, in.dlc, {}};
    memcpy(f.data, in.data, 8);
    return f;
}

static void reads_the_frames_of_the_firmware() {
    chaka::CarStatus in;
    in.laser_mm = 0x1234;
    in.ultrasonic_mm = 0xABCD;
    in.flags = chaka::kLaserValid;
    in.driver = chaka::DriverRequest::GiveBack;
    in.counter = 77;
    can_frame_t f = from_firmware(chaka::pack(in));
    car_status_t car;
    CHECK(takeover_read_car(&f, &car));
    CHECK(car.laser_mm == 0x1234 && car.ultrasonic_mm == 0xABCD && car.laser_valid && !car.ultrasonic_valid);
    CHECK(car.driver == DRIVER_GIVE_BACK && car.counter == 77);
    f.data[4] = chaka::kUltrasonicValid | chaka::kFromSensors;
    CHECK(takeover_read_car(&f, &car) && !car.laser_valid && car.ultrasonic_valid);
    f.data[5] = 3;
    CHECK(!takeover_read_car(&f, &car));
    f.data[5] = 0;
    f.dlc = 6;
    CHECK(!takeover_read_car(&f, &car));
    f.dlc = 7;
    f.extended = true;
    CHECK(!takeover_read_car(&f, &car));

    chaka::PilotStatus p;
    p.confidence_pct = 100;
    p.counter = 255;
    f = from_firmware(chaka::pack(p));
    pilot_status_t pilot;
    CHECK(takeover_read_pilot(&f, &pilot) && pilot.confidence_pct == 100 && pilot.counter == 255);
    CHECK(!takeover_read_car(&f, &car));
    f.data[0] = 101;
    CHECK(!takeover_read_pilot(&f, &pilot));
}

static void firmware_reads_the_decision() {
    for (int d = TAKEOVER_DRIVER; d <= TAKEOVER_STOP; d++) {
        for (int r = REASON_DRIVER_TOOK; r <= REASON_PATH_CLEAR; r++) {
            const takeover_verdict_t v{static_cast<takeover_decision_t>(d), static_cast<takeover_reason_t>(r)};
            const can_frame_t f = takeover_decision_frame(v, 9);
            chaka::CanFrame out;
            out.id = f.id;
            out.dlc = f.dlc;
            memcpy(out.data, f.data, 8);
            chaka::TakeoverDecision seen;
            CHECK(chaka::unpack(out, seen) && seen.counter == 9);
            // Same words on both sides: what QNX prints is what the box says.
            CHECK(strcmp(chaka::takeover_name(seen.decision), takeover_decision_name(v.decision)) == 0);
            CHECK(strcmp(chaka::takeover_reason_name(seen.reason), takeover_reason_name(v.reason)) == 0);
        }
    }
}

int main() {
    starts_with_the_driver();
    auto_when_everything_is_fine();
    stop_when_both_see_an_obstacle();
    driver_when_sensors_disagree();
    one_sensor_sees_the_obstacle_first();
    driver_when_a_sensor_is_missing();
    driver_when_confidence_is_low();
    driver_when_someone_goes_silent();
    deadline_pulse_loses_to_a_newer_frame();
    driver_keeps_control_until_giving_it_back();
    a_fixed_fault_waits_for_the_button();
    a_press_during_the_fault_is_not_kept();
    a_repeated_give_back_is_one_press();
    the_button_of_the_firmware_needs_one_press();
    a_fault_counts_when_the_next_frame_hides_it();
    an_obstacle_does_not_need_the_button();
    a_fault_during_a_stop_waits_for_the_button();
    autopilot_returns_only_when_things_settle();
    reads_the_frames_of_the_firmware();
    firmware_reads_the_decision();
    printf("test_takeover: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
