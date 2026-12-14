// test_takeover.cpp: host tests of the takeover guard's pure C files (no QNX needed). Two parts: the rule, one
// case per reason for AUTO, STOP, TAKEOVER and DRIVER, and the button and the bytes with the firmware's own code in chaka_core.
// Run with: make test
#include <cstdio>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <utility>

#include "../takeover_frames.h"
#include "../takeover_limits.h"
#include "car_inputs.h"
#include "motor_rule.h"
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
    car_status_t car{kFar, kFar, true, true, DRIVER_NONE, 0, false, false};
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
    takeover_verdict_t now_says() { return takeover_decide(&t, now); }
    bool warns(takeover_reason_t r) { return says(TAKEOVER_WARNING, r); }
    // Nothing is wrong, and a press gives the car back.
    bool waits_for_the_button() {
        return says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK) && now_says().still_wrong == REASON_NONE;
    }
    // The driver has the car, and a press does nothing because of this fault.
    bool refuses(takeover_reason_t why) {
        const takeover_verdict_t v = now_says();
        if (v.decision != TAKEOVER_DRIVER || (v.reason != why && v.still_wrong != why))
            printf("  got %s (%s), still wrong %s\n", takeover_decision_name(v.decision), takeover_reason_name(v.reason),
                   takeover_reason_name(v.still_wrong));
        return v.decision == TAKEOVER_DRIVER && (v.reason == why || v.still_wrong == why);
    }
    // One press while the autopilot has the car, in one frame.
    void take() {
        car.driver = DRIVER_TAKE;
        step();
        car.driver = DRIVER_NONE;
    }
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
    b.pilot.confidence_pct = 5;                         // an unsure autopilot is a fault, and it comes before the stop
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
    b.pilot_talks = false;                              // and so is a silent one
    b.step(10);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_PILOT_SILENT));

    b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = TAKEOVER_STOP_MM;
    b.step();
    CHECK(b.drives());                                  // exactly at the limit is not closer than the limit
}

static void sensors_that_disagree_are_a_fault() {
    Bench b = healthy();
    b.car.ultrasonic_mm = kNear;                        // glass: the laser goes through, the ultrasound does not
    b.step(TAKEOVER_DISAGREE_MS / 100);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));      // it brakes at once, for the nearest one
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.car.laser_mm = 600;
    b.car.ultrasonic_mm = 600 + TAKEOVER_AGREE_MM;
    b.step(6);
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.drives());
    b.car.ultrasonic_mm++;                              // none of them is inside the limit: it brakes the same
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.step(TAKEOVER_DISAGREE_MS / 100);
    CHECK(b.warns(REASON_SENSORS_DISAGREE));            // but nothing is in the way, so the car goes on and warns
}

// A hand in front of the car, or leaving it, reaches one sensor before the other. If that were a fault, every
// obstacle would end in DRIVER and the button, never in STOP.
static void one_sensor_sees_the_obstacle_first() {
    Bench b = healthy();
    for (int i = 0; i < 3; i++) {
        b.car.laser_mm = kNear;
        b.step(TAKEOVER_DISAGREE_MS / 100);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));  // it brakes at once, for the nearest one
        b.car.ultrasonic_mm = kNear;
        b.step(20);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        b.car.laser_mm = kFar;
        b.step(TAKEOVER_DISAGREE_MS / 100);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        b.car.ultrasonic_mm = kFar;
        b.step(5);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        b.step();
        CHECK(b.drives());                              // and nobody had to press anything
    }
    b.car.laser_mm = kNear;                             // the other one never sees it: they disagree
    b.step(TAKEOVER_DISAGREE_MS / 100);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
}

// On its way in or out, an obstacle also gives readings that disagree with none of them inside the limit.
static void a_moving_obstacle_never_needs_the_button() {
    const uint16_t ways[][2] = {{kFar, 400}, {400, kFar}, {kFar, 600}, {600, kFar}, {kFar, 250}, {250, kFar}};
    for (const auto &way : ways) {
        for (int frames = 1; frames <= 2; frames++) {
            Bench b = healthy();
            b.car.laser_mm = way[0];                    // it comes
            b.car.ultrasonic_mm = way[1];
            b.step(frames);
            CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
            b.car.laser_mm = b.car.ultrasonic_mm = 250;
            b.step(3);                                  // even a quick hand, gone before the agreement counts as one
            CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
            b.car.laser_mm = way[0];                    // and it goes
            b.car.ultrasonic_mm = way[1];
            b.step(frames);
            CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
            b.car.laser_mm = b.car.ultrasonic_mm = kFar;
            b.step(5);
            CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
            b.step();
            CHECK(b.drives());
        }
    }
}

// The time in disagreement adds up, so a sensor that comes and goes ends in DRIVER too, with the way clear or not.
static void a_sensor_that_flickers_ends_in_driver() {
    for (const uint16_t steady : {kFar, kNear}) {
        for (int agreeing = 1; agreeing <= 4; agreeing++) {
            Bench b = healthy();
            b.car.laser_mm = b.car.ultrasonic_mm = steady;
            b.step(10);
            for (int i = 0; i <= 5 * (agreeing + 1); i++) {  // five bad readings add up to 500 ms: the next one counts
                b.car.laser_mm = i % (agreeing + 1) ? steady : kFar + kNear - steady;
                b.step();
                if (i < 5 * (agreeing + 1)) CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
            }
            CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
            b.car.laser_mm = b.car.ultrasonic_mm = kFar;
            b.step(20);
            CHECK(b.waits_for_the_button());
        }
    }
    Bench b = healthy();                                // agreeing for long enough clears it: no old time is kept
    for (int i = 0; i < 10; i++) {
        b.car.laser_mm = kNear;
        b.step(4);
        b.car.laser_mm = kFar;
        b.step(1 + TAKEOVER_SETTLE_MS / 100);
        CHECK(b.drives());
    }
}

static void a_missing_sensor_warns_and_both_stop_the_car() {
    for (int which = 0; which < 3; which++) {
        Bench b = healthy();
        b.car.laser_valid = which == 1;
        b.car.ultrasonic_valid = which == 0;
        b.step();
        CHECK(b.says(which == 2 ? TAKEOVER_DRIVER : TAKEOVER_WARNING, REASON_SENSOR_MISSING));
    }
}

// Never AUTO with one sensor (Q12 of the spec of manual driving): with one of them silent the button does nothing, however
// many times it is pressed. Back, the car stays the driver's until the next press.
static void never_auto_with_one_sensor() {
    for (const bool laser : {false, true}) {
        Bench b;
        b.step(10);
        (laser ? b.car.laser_valid : b.car.ultrasonic_valid) = false;
        for (int i = 0; i < 5; i++) {
            b.press();
            for (int j = 0; j < 20; j++) {
                b.step();
                CHECK(b.now_says().decision != TAKEOVER_AUTO);
            }
        }
        CHECK(b.refuses(REASON_SENSOR_MISSING));
        (laser ? b.car.laser_valid : b.car.ultrasonic_valid) = true;
        b.step(20);
        CHECK(b.now_says().decision == TAKEOVER_DRIVER);
        b.press();
        CHECK(b.drives());
    }
}

static void warns_when_confidence_is_low() {
    Bench b = healthy();
    b.pilot.confidence_pct = TAKEOVER_CONFIDENCE - 1;
    b.step();
    CHECK(b.warns(REASON_LOW_CONFIDENCE));
    b.take();
    CHECK(b.refuses(REASON_LOW_CONFIDENCE));
    b.pilot.confidence_pct = TAKEOVER_CONFIDENCE;
    b.step(6);
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.drives());
}

static void a_silent_pilot_warns_and_a_silent_car_does_not() {
    Bench b = healthy();
    b.pilot_talks = false;
    b.step(4);
    CHECK(b.drives());
    b.step();
    CHECK(b.warns(REASON_PILOT_SILENT));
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

// Everything that fails, each one as something that breaks and gets fixed.
struct Fault {
    takeover_reason_t reason;
    void (*set)(Bench &b, bool broken);
};
// Steps with the fault until QNX answers any of them: what disagrees takes the longest.
constexpr int kFaultSteps = 1 + TAKEOVER_DISAGREE_MS / 100;
constexpr int kWarnSteps = (TAKEOVER_WARN_MS + TAKEOVER_TELL_MS) / 100;
static const Fault kFaults[] = {
    {REASON_CAR_SILENT, [](Bench &b, bool broken) { b.car_talks = !broken; }},
    {REASON_SENSOR_MISSING, [](Bench &b, bool broken) { b.car.laser_valid = !broken; }},
    {REASON_SENSORS_DISAGREE, [](Bench &b, bool broken) { b.car.ultrasonic_mm = broken ? 600 : kFar; }},
    {REASON_PILOT_SILENT, [](Bench &b, bool broken) { b.pilot_talks = !broken; }},
    {REASON_LOW_CONFIDENCE, [](Bench &b, bool broken) { b.pilot.confidence_pct = broken ? 40 : 90; }},
};

// It breaks in AUTO, and the person answers the warning. A silent car warns nobody: there the fault is the answer.
static void breaks(Bench &b, const Fault &f) {
    f.set(b, true);
    b.step(kFaultSteps);
    if (f.reason == REASON_CAR_SILENT) CHECK(b.says(TAKEOVER_DRIVER, f.reason));
    else CHECK(b.warns(f.reason));
    b.take();
    CHECK(b.refuses(f.reason));
}

static void a_fixed_fault_waits_for_the_button() {
    for (const Fault &f : kFaults) {
        Bench b = healthy();
        breaks(b, f);
        f.set(b, false);
        b.step(5);
        CHECK(b.refuses(f.reason));                     // the fault stays until it is gone for good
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
        breaks(b, f);
        b.press();
        CHECK(b.refuses(f.reason));
        f.set(b, false);
        b.step(20);
        CHECK(b.waits_for_the_button());
        b.press();                                      // the same press, once everything is fine, does count
        CHECK(b.drives());

        breaks(b, f);                                   // pressed a moment too early: the fault is not gone for good yet
        f.set(b, false);
        b.step(2);
        b.press();
        b.step(20);
        CHECK(b.waits_for_the_button());

        // Pressed during the fault by a car that repeats it for ever: fixing the fault is not a press either.
        b.press();
        breaks(b, f);
        b.car.driver = DRIVER_GIVE_BACK;
        b.step(10);
        f.set(b, false);
        b.step(20);
        CHECK(b.waits_for_the_button());
    }
}

static void a_press_in_the_same_frame_as_a_fault_does_not_count() {
    Bench b;
    b.step(20);
    CHECK(b.waits_for_the_button());
    b.car.ultrasonic_mm = 600;                          // the first frame of the press is the only one that disagrees
    b.car.driver = DRIVER_GIVE_BACK;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.car.ultrasonic_mm = kFar;
    b.step(2);
    b.car.driver = DRIVER_NONE;
    b.step(20);
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.drives());
}

// "driver took over" is how the car knows that a press counts. After a loss the car asks for DRIVER as soon as it is
// heard, and the button does not work until everything was fine for a while: until then the reason is still the loss.
static void the_reason_says_when_a_press_counts() {
    Bench b = healthy();
    b.car_talks = false;
    b.step(10);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
    b.car_talks = true;
    b.car.driver = DRIVER_TAKE;
    for (int i = 0; i < 5; i++) {
        b.step();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
        b.car.driver = DRIVER_NONE;
    }
    b.step();
    CHECK(b.waits_for_the_button());
    b.press();
    CHECK(b.drives());
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;       // taken during a STOP: DRIVER at once, with its own reason
    b.step(3);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.car.driver = DRIVER_TAKE;
    b.step();
    CHECK(b.waits_for_the_button());
}

// The car may hear late that the button works again, and then it sends the second of two quick presses as one more
// GIVE_BACK. QNX knows that the first one counted, so for QNX the second one undoes it.
static void a_second_give_back_undoes_the_first() {
    Bench b;
    b.step(20);
    b.press();                                          // 600 ms, and the next press begins
    b.press();
    CHECK(b.waits_for_the_button());
    b.step(20);
    CHECK(b.waits_for_the_button());
    b.press();                                          // a third one gives the car back, however soon
    CHECK(b.drives());
    b.step(10);
    b.press();                                          // not quick any more: nothing to undo, the autopilot has it
    CHECK(b.drives());

    b = Bench();
    b.step(20);
    b.car.driver = DRIVER_GIVE_BACK;
    b.step(2);
    b.pilot.confidence_pct = 40;                        // a fault undid it already, so the next press is a first one
    b.step();
    b.car.driver = DRIVER_NONE;
    b.pilot.confidence_pct = 90;
    b.step(6);
    b.press();
    CHECK(b.drives());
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
    CHECK(b.warns(REASON_LOW_CONFIDENCE));              // not an answer to the warning either
    b.step(kWarnSteps);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));
}

// The button of the firmware and this rule together: what the car sends after a press, with frames lost on the way.
static void the_button_of_the_firmware_needs_one_press() {
    for (int lost = 0; lost < 3; lost++) {
        Bench b = healthy();
        chaka::DriverRequests button;
        const auto run = [&](int steps, int losing = 0) {
            for (int i = 0; i < steps; i++) {
                const bool qnx_says_driver = takeover_decide(&b.t, b.now).decision == TAKEOVER_DRIVER;
                b.car.driver =
                    static_cast<driver_request_t>(button.now(qnx_says_driver, false, static_cast<uint32_t>(b.now)));
                b.car_talks = i >= losing;
                b.step();
            }
        };
        const auto press = [&] {
            const takeover_verdict_t heard = takeover_decide(&b.t, b.now);
            chaka::TakeoverDecision d;
            d.decision = static_cast<chaka::Takeover>(heard.decision);
            d.reason = static_cast<chaka::TakeoverReason>(heard.reason);
            d.still_wrong = static_cast<chaka::TakeoverReason>(heard.still_wrong);
            button.press(heard.decision == TAKEOVER_DRIVER, chaka::button_gives_back(d), static_cast<uint32_t>(b.now));
        };
        for (int fault = 0; fault < 3; fault++) {
            b.pilot.confidence_pct = 40;
            run(5);
            CHECK(b.warns(REASON_LOW_CONFIDENCE));
            press();                                    // the answer to the warning
            run(10);
            CHECK(b.refuses(REASON_LOW_CONFIDENCE));
            press();                                    // and one that gives nothing back
            run(10);
            b.pilot.confidence_pct = 90;
            run(20);
            CHECK(b.waits_for_the_button());
            press();
            run(10, lost);
            CHECK(b.drives());
        }
        for (int soon = 6; soon < 10; soon++) {         // pressed during the fault, and again as soon as it can count
            b.pilot.confidence_pct = 40;
            run(5);
            press();
            run(6);
            press();
            b.pilot.confidence_pct = 90;
            run(soon);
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
        for (int later = 5; later < 10; later++) {      // given back, and then the driver thinks better of it
            press();
            run(later, lost);
            press();
            run(3, lost);
            CHECK(b.waits_for_the_button());
            run(20);
            CHECK(b.waits_for_the_button());
        }
    }
}

// QNX hears the car, but the car does not hear QNX: the rule and the car together, as in firmware/src/test_bench.
static void decisions_that_do_not_arrive_need_the_button() {
    for (int deaf : {4, 5, 6, 8, 10, 15, 40}) {         // steps of 100 ms without a decision
        Bench b = healthy();
        chaka::DriverRequests button;
        chaka::MotorRule wheels;
        chaka::TakeoverDecision heard;
        chaka::Freshness seen(chaka::kMotorDecisionMs);
        chaka::Speeds turning;
        bool turned = false, rolled = false;
        const auto run = [&](int steps, bool hears) {
            for (int i = 0; i < steps; i++) {
                b.step();
                const uint32_t now = static_cast<uint32_t>(b.now);
                if (hears) {
                    heard.decision = static_cast<chaka::Takeover>(takeover_decide(&b.t, b.now).decision);
                    heard.counter++;
                    seen.seen(now);
                    wheels.decision(heard, now);
                }
                turning = wheels.update(now);
                turned |= wheels.state() == chaka::MotorState::Running;
                rolled = wheels.state() == chaka::MotorState::SlowingDown;
                const bool driver = seen.alive(now) && heard.decision == chaka::Takeover::Driver;
                b.car.driver = static_cast<driver_request_t>(button.now(driver, wheels.decisions_lost(), now));
            }
        };
        const auto press = [&](bool qnx_says_driver) {
            wheels.driver(button.press(qnx_says_driver, qnx_says_driver, static_cast<uint32_t>(b.now)));
        };
        wheels.sees({kFar, true}, {kFar, true});
        wheels.driver(chaka::DriverRequest::GiveBack);
        run(5, true);
        CHECK(b.drives() && turning.any());
        run(deaf, false);
        if (deaf < 5) {                                 // the next one comes in time: not a loss
            run(5, true);
            CHECK(b.drives() && turning.any());
            continue;
        }
        if (deaf > 5) CHECK(turning.any() == rolled);   // the gentle stop, and nothing after it
        if (deaf == 10) press(false);                   // a press in the middle of the fault does not count
        turned = false;
        run(30, true);
        CHECK(!turned);                                 // not even for the AUTO that was on its way
        CHECK(b.waits_for_the_button());
        CHECK(b.car.driver == DRIVER_NONE);             // the car asked, QNX heard it, and that is over
        press(true);
        run(10, true);
        CHECK(b.drives() && turning.any());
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
        CHECK(b.says(distance == kFar ? TAKEOVER_WARNING : TAKEOVER_DRIVER, REASON_SENSOR_MISSING));
        b.take();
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
    CHECK(b.warns(REASON_LOW_CONFIDENCE));
    b.step(20);
    CHECK(b.warns(REASON_LOW_CONFIDENCE));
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
        {REASON_SENSORS_DISAGREE, [](Bench &b, bool broken) { b.car.laser_mm = broken ? kFar : kNear; }},
        {REASON_CAR_SILENT, [](Bench &b, bool broken) { b.car_talks = !broken; }},
        {REASON_PILOT_SILENT, [](Bench &b, bool broken) { b.pilot_talks = !broken; }},
        {REASON_LOW_CONFIDENCE, [](Bench &b, bool broken) { b.pilot.confidence_pct = broken ? 40 : 90; }},
    };
    for (const Fault &f : faults) {
        Bench b = healthy();
        b.car.laser_mm = b.car.ultrasonic_mm = kNear;
        b.step(10);
        CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
        f.set(b, true);
        b.step(kFaultSteps);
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
    b.car.ultrasonic_mm = 600;
    b.step(kFaultSteps);
    b.take();
    for (int i = 0; i < 10; i++) {                      // a reading that flickers never gives the car back
        b.car.ultrasonic_mm = i % 2 ? kFar : 600;
        b.step();
        CHECK(b.refuses(REASON_SENSORS_DISAGREE));
    }
    b.step(4);
    CHECK(b.refuses(REASON_SENSORS_DISAGREE));
    b.step();
    CHECK(b.waits_for_the_button());
    b.car.driver = DRIVER_GIVE_BACK;
    b.step(3);
    b.car.ultrasonic_valid = false;                     // it fails again right after the press: the press is spent
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSOR_MISSING));
    b.car.ultrasonic_valid = true;
    b.car.ultrasonic_mm = kFar;
    b.step(20);
    CHECK(b.waits_for_the_button());
}

// ---- The warning. Row by row of the rule, with the wheels left to firmware/test/test_core and tools/host/rehearse.py ----

// The faults that leave somebody watching the road.
static bool warned_about(const Fault &f) { return f.reason != REASON_CAR_SILENT; }

static void the_warning_lasts_ten_seconds() {
    CHECK(TAKEOVER_WARN_MS >= 10000 && TAKEOVER_RAISE_MS <= 4000);
    for (const Fault &f : kFaults) {
        if (!warned_about(f)) continue;
        Bench b = healthy();
        f.set(b, true);
        while (b.now_says().decision != TAKEOVER_WARNING) b.step();
        const uint64_t since = b.now;
        for (int i = 0; i < kWarnSteps; i++) {          // the car goes on driving for all of it
            CHECK(b.warns(f.reason));
            const takeover_verdict_t v = b.now_says();
            const uint64_t left_ms = kWarnSteps * 100 - (b.now - since);
            CHECK(v.seconds_left == (left_ms >= 10000 ? 10 : (left_ms + 999) / 1000));
            CHECK(v.raised == (b.now - since >= TAKEOVER_RAISE_MS));
            b.step();
        }
        CHECK(b.now - since == TAKEOVER_WARN_MS + TAKEOVER_TELL_MS);
        CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));
        CHECK(b.now_says().still_wrong == f.reason);
        b.step(200);
        CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));  // and it waits, however long
        f.set(b, false);
        b.step(20);
        CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK) && b.now_says().still_wrong == REASON_NONE);
        b.press();                                      // fixed, and then the button: the first press only answers
        b.step(50);
        CHECK(b.waits_for_the_button());
        b.press();                                      // and the second one gives the car back
        CHECK(b.drives());
    }
}

// Somebody who only wants the noise to end, and presses twice in a hurry, does not set the car off. While it still rolls,
// the first press is a TAKE, which the car repeats for a second or until the next press.
static void a_nervous_answer_never_sets_the_car_off() {
    for (const driver_request_t first : {DRIVER_GIVE_BACK, DRIVER_TAKE})
    for (int between = 5; between < 10; between++) {    // the button of the car counts a press every 530 ms at most
        Bench b = healthy();
        b.pilot.confidence_pct = 40;
        b.step(2);
        b.pilot.confidence_pct = 90;
        b.step(kWarnSteps);
        CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK) && b.now_says().still_wrong == REASON_NONE);
        for (int i = 0; i < 2; i++) {
            b.car.driver = i == 0 ? first : DRIVER_GIVE_BACK;
            b.step(3);
            if (b.car.driver == DRIVER_GIVE_BACK) b.car.driver = DRIVER_NONE;
            b.step(between - 3);
        }
        b.step(50);
        CHECK(b.waits_for_the_button());
        b.press();
        CHECK(b.drives());
    }
}

static void a_press_answers_the_warning() {
    for (const driver_request_t asked : {DRIVER_TAKE, DRIVER_GIVE_BACK}) {  // a car that believed it was still DRIVER
        for (const Fault &f : kFaults) {
            if (!warned_about(f)) continue;
            Bench b = healthy();
            f.set(b, true);
            b.step(kFaultSteps + 20);
            CHECK(b.warns(f.reason));
            b.car.driver = asked;
            b.step();
            CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK) && b.now_says().still_wrong == f.reason);
            b.step(2);
            b.car.driver = DRIVER_NONE;
            b.step(2 * kWarnSteps);                     // the old warning is over for good
            CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK) && b.now_says().still_wrong == f.reason);
            f.set(b, false);
            b.step(6);
            CHECK(b.waits_for_the_button());
            b.press();
            CHECK(b.drives());
        }
    }
}

static void a_late_press_still_answers() {
    Bench b = healthy();
    b.pilot.confidence_pct = 40;
    b.step(1 + kWarnSteps);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));
    b.press();                                          // the fault is still there: it answers, and gives nothing back
    CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK) && b.now_says().still_wrong == REASON_LOW_CONFIDENCE);
    b.pilot.confidence_pct = 90;
    b.step(50);
    CHECK(b.waits_for_the_button());

    b = healthy();                                      // the same with the TAKE of a car that still rolls
    b.pilot.confidence_pct = 40;
    b.step();
    b.pilot.confidence_pct = 90;
    b.step(kWarnSteps);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));
    b.take();
    b.step(50);
    CHECK(b.waits_for_the_button());
}

// The car asks for the driver when it loses the decisions. It gets the car, but nobody answered: the box goes on calling.
static void a_lost_link_is_not_an_answer() {
    for (const bool during : {true, false}) {
        Bench b = healthy();
        b.pilot.confidence_pct = 40;
        b.step(during ? 20 : 1 + kWarnSteps);
        CHECK(during ? b.warns(REASON_LOW_CONFIDENCE) : b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));
        b.car.asks_by_itself = true;
        b.take();
        b.car.asks_by_itself = false;
        for (int i = 0; i < 2 * kWarnSteps; i++) {
            CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK) && b.now_says().still_wrong == REASON_LOW_CONFIDENCE);
            b.step();
        }
        b.take();                                       // now somebody is there
        CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));
        b.car.asks_by_itself = true;                    // and a link lost after that does not call again
        b.take();
        b.car.asks_by_itself = false;
        CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));
        b.pilot.confidence_pct = 90;
        b.step(10);                                     // a press sooner than this is one more of the same hurry
        CHECK(b.waits_for_the_button());
        b.press();
        CHECK(b.drives());
    }
    Bench b = healthy();                                // with no warning it is as a press: DRIVER, and the button
    b.car.asks_by_itself = true;
    b.take();
    b.step(20);
    CHECK(b.waits_for_the_button());
}

static void a_fixed_fault_does_not_cancel_the_warning() {
    for (const Fault &f : kFaults) {
        if (!warned_about(f)) continue;
        Bench b = healthy();
        f.set(b, true);
        while (b.now_says().decision != TAKEOVER_WARNING) b.step();
        b.step(10);
        f.set(b, false);
        b.step(kWarnSteps - 11);
        CHECK(b.warns(f.reason));
        b.step();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK) && b.now_says().still_wrong == REASON_NONE);
    }
    Bench b = healthy();                                // a second fault names itself, and does not start the clock again
    b.pilot.confidence_pct = 40;
    b.step(50);
    b.pilot.confidence_pct = 90;
    b.car.laser_valid = false;
    b.step();
    CHECK(b.warns(REASON_SENSOR_MISSING));
    b.step(kWarnSteps - 50);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_NOBODY_TOOK));
}

static void an_obstacle_ends_the_warning() {
    for (const bool fixed : {false, true}) {
        for (const Fault &f : kFaults) {
            if (!warned_about(f)) continue;
            Bench b = healthy();
            f.set(b, true);
            b.step(kFaultSteps);
            if (fixed) f.set(b, false);
            b.step(10);
            CHECK(b.warns(f.reason));
            b.car.laser_mm = b.car.ultrasonic_mm = kNear;
            b.step();
            CHECK(b.says(TAKEOVER_DRIVER, f.reason));
            b.car.laser_mm = b.car.ultrasonic_mm = kFar;
            f.set(b, false);
            b.step(200);                                // neither the warning nor AUTO comes back by itself
            CHECK(b.waits_for_the_button());
            b.press();
            CHECK(b.drives());
        }
    }
}

// What is left of a sensor that failed watches the road alone. What it measured last does not.
static void only_sensors_that_answer_see_the_obstacle() {
    for (const bool laser : {false, true}) {            // one that sees it is enough, the only one or not
        for (const bool missing : {false, true}) {
            Bench b = healthy();
            b.pilot.confidence_pct = 40;
            if (missing) (laser ? b.car.ultrasonic_valid : b.car.laser_valid) = false;
            b.step(10);
            (laser ? b.car.laser_mm : b.car.ultrasonic_mm) = kNear;
            b.step();
            CHECK(b.now_says().decision == TAKEOVER_DRIVER);
        }
    }
    Bench b = healthy();
    b.car.laser_valid = false;
    b.car.laser_mm = 0;
    b.step(20);
    CHECK(b.warns(REASON_SENSOR_MISSING));
    b.car.ultrasonic_valid = false;                     // the last one fails too: nobody watches, no more warning
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSOR_MISSING));
}

static void a_silent_car_ends_the_warning() {
    Bench b = healthy();
    b.pilot.confidence_pct = 40;
    b.step(10);
    CHECK(b.warns(REASON_LOW_CONFIDENCE));
    b.car_talks = false;
    b.step(5);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
}

// Only a car that the autopilot was driving is warned about: one that stands still has nothing to go on with.
static void a_standing_car_is_never_warned_about() {
    for (const Fault &f : kFaults) {
        if (f.reason == REASON_CAR_SILENT || f.reason == REASON_PILOT_SILENT) continue;  // half a second: AUTO is first
        Bench b;                                        // given back, and it fails before the first AUTO
        b.step(20);
        b.car.driver = DRIVER_GIVE_BACK;
        b.step(2);
        b.car.driver = DRIVER_NONE;
        f.set(b, true);
        for (int i = 0; i < 2 * kFaultSteps; i++) {
            b.step();
            CHECK(b.now_says().decision != TAKEOVER_WARNING);
        }
        CHECK(b.refuses(f.reason));
    }
    Bench b = healthy();                                // an obstacle, and the fault while it clears
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;
    b.step();
    b.car.laser_mm = b.car.ultrasonic_mm = kFar;
    b.step(3);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.pilot.confidence_pct = 40;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
}

// What the distances do not say any more, because it was there between two frames: the car repeats it.
static void an_obstacle_that_the_car_tells_counts() {
    Bench b = healthy();
    b.car.obstacle_cut = true;
    b.step(8);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.car.obstacle_cut = false;
    b.step(5);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.step();
    CHECK(b.drives());
    b.pilot.confidence_pct = 40;
    b.step();
    CHECK(b.warns(REASON_LOW_CONFIDENCE));
    b.car.obstacle_cut = true;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
}

static can_frame_t from_firmware(const chaka::CanFrame &in) {
    can_frame_t f{in.id, in.extended, in.remote, in.dlc, {}};
    memcpy(f.data, in.data, 8);
    return f;
}

static chaka::CanFrame to_firmware(const can_frame_t &in) {
    chaka::CanFrame f;
    f.id = in.id;
    f.dlc = in.dlc;
    memcpy(f.data, in.data, 8);
    return f;
}

// The motors of the firmware and this rule with a slow link in between. An AUTO that was on its way when an obstacle came
// and went does not move the car again, nor does any other until QNX went back to AUTO after the obstacle; and then it
// does move. Also when every frame the car sent while it saw the obstacle is lost.
static void a_decision_on_its_way_does_not_know_the_obstacle() {
    for (const int delay : {10, 60, 80, 120, 300})
        for (int phase = 0; phase < 200; phase += 10)
            for (const bool all_lost : {false, true}) {
                takeover_policy_t t;
                takeover_init(&t);
                chaka::MotorRule wheels;
                chaka::CarStatus car;
                pilot_status_t pilot{90, 0};
                std::deque<std::pair<uint64_t, chaka::CanFrame>> to_qnx, to_car;
                takeover_verdict_t verdict = takeover_decide(&t, 0);
                uint8_t counter = 0;
                const uint64_t start = 100000, comes = start + 4000 + phase, goes = comes + 100, end = goes + 3000;
                uint64_t auto_since = 0;
                bool old_one_moved = false, moves = false, moved_before = false;
                for (uint64_t now = start; now < end; now += 10) {
                    const uint32_t ms = static_cast<uint32_t>(now);
                    const bool obstacle = now >= comes && now < goes;
                    // QNX
                    while (!to_qnx.empty() && to_qnx.front().first <= now) {
                        const can_frame_t f = from_firmware(to_qnx.front().second);
                        car_status_t heard;
                        CHECK(takeover_read_car(&f, &heard));
                        takeover_on_car(&t, &heard, now);
                        to_qnx.pop_front();
                    }
                    if (now % 100 == 0) pilot.counter++, takeover_on_pilot(&t, &pilot, now);
                    const takeover_verdict_t v = takeover_decide(&t, now);
                    const bool changed = v.decision != verdict.decision;
                    if (changed && v.decision == TAKEOVER_AUTO) auto_since = now;
                    verdict = v;
                    if (changed || now % 200 == 50) {
                        const can_frame_t f = takeover_decision_frame(v, ++counter);
                        to_car.emplace_back(now + delay, to_firmware(f));
                    }
                    // The car
                    while (!to_car.empty() && to_car.front().first <= now) {
                        chaka::TakeoverDecision d;
                        CHECK(chaka::unpack(to_car.front().second, d));
                        wheels.decision(d, ms);
                        to_car.pop_front();
                    }
                    const chaka::Distance d{obstacle ? kNear : kFar, true};
                    const bool pressed = now >= start + 2000 && now < start + 2300;
                    if (now == start + 2000) wheels.driver(chaka::DriverRequest::GiveBack);
                    if ((now % 20 == 0 && wheels.sees(d, d)) || now % 100 == 70) {
                        car.laser_mm = car.ultrasonic_mm = d.mm;
                        car.counter++;
                        car.flags = chaka::kLaserValid | chaka::kUltrasonicValid;
                        if (wheels.tells_obstacle(car.counter)) car.flags |= chaka::kObstacleCut;
                        car.driver = pressed ? chaka::DriverRequest::GiveBack : chaka::DriverRequest::None;
                        if (!obstacle || !all_lost) to_qnx.emplace_back(now + delay, chaka::pack(car));
                    }
                    moves = wheels.update(ms).any();
                    if (now < comes) moved_before = moves;
                    else if (moves && now > comes + 20 && auto_since < comes) old_one_moved = true;
                }
                CHECK(moved_before);
                CHECK(!old_one_moved);
                CHECK(moves);
            }
}

static void reads_the_frames_of_the_firmware() {
    CHECK(chaka::kObstacleMm == TAKEOVER_STOP_MM);      // the car cuts by itself where this rule says STOP
    CHECK(chaka::kAgreeMm == TAKEOVER_AGREE_MM);        // and calls a doubt what this rule calls one
    // and ends a warning by itself only when this rule did not: its DRIVER has half a second to arrive
    CHECK(chaka::kWarningMaxMs == TAKEOVER_WARN_MS + TAKEOVER_TELL_MS + 500);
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
    CHECK(!car.obstacle_cut && !car.asks_by_itself);
    f.data[4] = chaka::kUltrasonicValid | chaka::kFromSensors;
    CHECK(takeover_read_car(&f, &car) && !car.laser_valid && car.ultrasonic_valid && !car.obstacle_cut);
    f.data[4] = chaka::kObstacleCut;
    CHECK(takeover_read_car(&f, &car) && !car.laser_valid && !car.ultrasonic_valid && car.obstacle_cut && !car.asks_by_itself);
    f.data[4] = chaka::kAsksByItself;
    CHECK(takeover_read_car(&f, &car) && !car.obstacle_cut && car.asks_by_itself);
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
    for (int d = TAKEOVER_DRIVER; d <= TAKEOVER_WARNING; d++) {
        for (int r = REASON_DRIVER_TOOK; r <= REASON_NOBODY_TOOK; r++) {
            const bool warning = d == TAKEOVER_WARNING;
            if (warning && (r < REASON_CAR_SILENT || r > REASON_LOW_CONFIDENCE)) continue;  // not a cause of one
            takeover_verdict_t v{};
            v.decision = static_cast<takeover_decision_t>(d);
            v.reason = static_cast<takeover_reason_t>(r);
            if (warning) v.seconds_left = 6, v.raised = r & 1;
            if (d == TAKEOVER_DRIVER && r == REASON_NOBODY_TOOK) v.still_wrong = REASON_PILOT_SILENT;
            v.heard = 200;
            const chaka::CanFrame out = to_firmware(takeover_decision_frame(v, 9));
            chaka::TakeoverDecision seen;
            CHECK(chaka::unpack(out, seen) && seen.counter == 9 && seen.heard == 200);
            CHECK(seen.seconds_left == v.seconds_left && seen.raised == v.raised);
            CHECK(static_cast<int>(seen.still_wrong) == v.still_wrong);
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
    sensors_that_disagree_are_a_fault();
    one_sensor_sees_the_obstacle_first();
    a_moving_obstacle_never_needs_the_button();
    a_sensor_that_flickers_ends_in_driver();
    a_missing_sensor_warns_and_both_stop_the_car();
    never_auto_with_one_sensor();
    warns_when_confidence_is_low();
    a_silent_pilot_warns_and_a_silent_car_does_not();
    deadline_pulse_loses_to_a_newer_frame();
    driver_keeps_control_until_giving_it_back();
    a_fixed_fault_waits_for_the_button();
    a_press_during_the_fault_is_not_kept();
    a_press_in_the_same_frame_as_a_fault_does_not_count();
    the_reason_says_when_a_press_counts();
    a_second_give_back_undoes_the_first();
    a_repeated_give_back_is_one_press();
    the_button_of_the_firmware_needs_one_press();
    decisions_that_do_not_arrive_need_the_button();
    a_fault_counts_when_the_next_frame_hides_it();
    an_obstacle_does_not_need_the_button();
    a_fault_during_a_stop_waits_for_the_button();
    autopilot_returns_only_when_things_settle();
    the_warning_lasts_ten_seconds();
    a_nervous_answer_never_sets_the_car_off();
    a_press_answers_the_warning();
    a_late_press_still_answers();
    a_lost_link_is_not_an_answer();
    a_fixed_fault_does_not_cancel_the_warning();
    an_obstacle_ends_the_warning();
    only_sensors_that_answer_see_the_obstacle();
    a_silent_car_ends_the_warning();
    a_standing_car_is_never_warned_about();
    an_obstacle_that_the_car_tells_counts();
    a_decision_on_its_way_does_not_know_the_obstacle();
    reads_the_frames_of_the_firmware();
    firmware_reads_the_decision();
    printf("test_takeover: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
