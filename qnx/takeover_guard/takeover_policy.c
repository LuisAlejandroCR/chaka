// takeover_policy.c: the rule itself (see takeover_policy.h). takeover_decide() is the one place in chaka where
// "may the autopilot drive?" is answered; the bridge, the gateway and its screen only repeat the answer.
// The autopilot loses the car at once when nobody else watches the road, and after a warning otherwise; giving it back
// needs everything fine for a while, and a person.
#include "takeover_policy.h"

#include <string.h>

#include "takeover_limits.h"

#define WARNING_MS (TAKEOVER_WARN_MS + TAKEOVER_TELL_MS)

static takeover_verdict_t answer(takeover_decision_t d, takeover_reason_t why) {
    return (takeover_verdict_t){.decision = d, .reason = why};
}

void takeover_init(takeover_policy_t *t) {
    memset(t, 0, sizeof *t);
    t->driver_has_control = true;
    t->agreeing = true;
    t->refused = answer(TAKEOVER_DRIVER, REASON_CAR_SILENT);
}

static bool window_over(const takeover_sender_t *s, uint64_t now_ms) {
    return now_ms - s->at_ms >= TAKEOVER_SILENCE_MS;
}

static bool alive(const takeover_sender_t *s, uint64_t now_ms) { return s->fresh && !window_over(s, now_ms); }

static bool sign_of_life(takeover_sender_t *s, uint8_t counter, uint64_t now_ms) {
    if (s->heard && counter == s->counter) return false;
    *s = (takeover_sender_t){.heard = true, .fresh = true, .counter = counter, .at_ms = now_ms};
    return true;
}

bool takeover_on_deadline(takeover_sender_t *sender, uint64_t now_ms) {
    if (!window_over(sender, now_ms)) return false;
    sender->fresh = false;
    return true;
}

bool takeover_on_pilot(takeover_policy_t *t, const pilot_status_t *pilot, uint64_t now_ms) {
    if (!sign_of_life(&t->pilot, pilot->counter, now_ms)) return false;
    t->last_pilot = *pilot;
    takeover_decide(t, now_ms);
    return true;
}

static unsigned in_range(uint16_t mm) { return mm < TAKEOVER_RANGE_MM ? mm : TAKEOVER_RANGE_MM; }

// An obstacle that comes or goes makes the sensors disagree for a moment; a broken one, or glass, for longer. The time
// adds up, so a sensor that flickers gets there too: only TAKEOVER_SETTLE_MS of agreement in a row clears it.
static bool disagreed_for_long(takeover_policy_t *t, bool agree, uint64_t now_ms) {
    if (agree != t->agreeing) {
        const uint64_t lasted_ms = now_ms - t->agreeing_since_ms;
        if (agree) t->disagreed_ms += lasted_ms;
        else if (lasted_ms >= TAKEOVER_SETTLE_MS) t->disagreed_ms = 0;
        t->agreeing = agree;
        t->agreeing_since_ms = now_ms;
    }
    return !agree && t->disagreed_ms + (now_ms - t->agreeing_since_ms) >= TAKEOVER_DISAGREE_MS;
}

// Everything that is known right now, before asking who has the car.
typedef struct {
    takeover_reason_t fault;  // REASON_NONE: nothing is wrong
    bool blind;               // and nobody watches the road: no warning, the car has to stop now
    bool near;                // a sensor that answers sees something inside the limit
    bool doubt;               // the sensors disagree, not yet for long enough to be a fault
} road_t;

// While the human drives, sensors that disagree are a fault from the first moment: that keeps the button from giving the
// car back to an autopilot that would brake at once.
static road_t look(takeover_policy_t *t, uint64_t now_ms) {
    const car_status_t *car = &t->last_car;
    if (!alive(&t->car, now_ms)) return (road_t){.fault = REASON_CAR_SILENT, .blind = true};
    if (!car->laser_valid && !car->ultrasonic_valid) return (road_t){.fault = REASON_SENSOR_MISSING, .blind = true};

    const unsigned laser = car->laser_valid ? in_range(car->laser_mm) : TAKEOVER_RANGE_MM;
    const unsigned ultrasonic = car->ultrasonic_valid ? in_range(car->ultrasonic_mm) : TAKEOVER_RANGE_MM;
    const unsigned nearest = laser < ultrasonic ? laser : ultrasonic;
    const unsigned farthest = laser < ultrasonic ? ultrasonic : laser;
    // As close as the nearest one says: 290 and 310 mm is an obstacle, not a clear path.
    road_t r = {.near = nearest < TAKEOVER_STOP_MM || car->obstacle_cut};
    if (!car->laser_valid || !car->ultrasonic_valid) {
        r.fault = REASON_SENSOR_MISSING;
        return r;
    }
    // Both inside the limit agree on what matters, however far apart: 20 and 290 mm is an obstacle.
    const bool agree = farthest - nearest <= TAKEOVER_AGREE_MM || farthest < TAKEOVER_STOP_MM;
    if (disagreed_for_long(t, agree, now_ms) || (!agree && t->driver_has_control)) r.fault = REASON_SENSORS_DISAGREE;
    else if (!alive(&t->pilot, now_ms)) r.fault = REASON_PILOT_SILENT;
    else if (t->last_pilot.confidence_pct < TAKEOVER_CONFIDENCE) r.fault = REASON_LOW_CONFIDENCE;
    r.doubt = !agree;
    return r;
}

static bool settled(const takeover_policy_t *t, uint64_t now_ms) {
    return t->settling && now_ms - t->settling_since_ms >= TAKEOVER_SETTLE_MS;
}

static void settle(takeover_policy_t *t, uint64_t now_ms) {
    if (t->settling) return;
    t->settling = true;
    t->settling_since_ms = now_ms;
}

// Something is wrong, or in the way: what is answered now, and until everything was fine for a while.
static takeover_verdict_t refuse(takeover_policy_t *t, takeover_decision_t d, takeover_reason_t why) {
    t->settling = false;
    return t->refused = answer(d, why);
}

static void driver_takes(takeover_policy_t *t, takeover_reason_t how_the_warning_ended) {
    t->driver_has_control = true;
    t->driving = t->warning = false;
    t->ended = how_the_warning_ended;
}

// The autopilot has the car and something is wrong now, or was during this warning. The warning never cancels itself.
// Something in the way ends it at once: the car may not go on by itself after that obstacle with a fault in between.
static void warn_or_take(takeover_policy_t *t, const road_t *r, uint64_t now_ms) {
    if (!t->warning) t->warned_since_ms = now_ms;
    if (r->fault != REASON_NONE) t->warned_for = r->fault;
    if (r->blind || r->near || !(t->warning || t->driving)) {
        refuse(t, TAKEOVER_DRIVER, t->warned_for);
        driver_takes(t, REASON_NONE);
    } else if (now_ms - t->warned_since_ms >= WARNING_MS) {
        driver_takes(t, REASON_NOBODY_TOOK);
    } else {
        t->warning = true;
    }
}

bool takeover_on_car(takeover_policy_t *t, const car_status_t *car, uint64_t now_ms) {
    if (!sign_of_life(&t->car, car->counter, now_ms)) return false;
    t->last_car = *car;
    const bool pressed = car->driver == DRIVER_GIVE_BACK && !t->give_back_spent;
    t->give_back_spent = car->driver == DRIVER_GIVE_BACK;
    // Two quick presses are a driver who thought better of it. The car says TAKE for the second one, unless it has not
    // heard yet that the first one could count; only here is that known for sure. And a press during a warning is the
    // answer to it, whatever the car believed when it was made.
    const bool undo = pressed && !t->driver_has_control && now_ms - t->given_back_ms < TAKEOVER_UNDO_MS;
    const bool takes = car->driver == DRIVER_TAKE || undo || (pressed && t->warning);
    const road_t r = look(t, now_ms);
    // Latched here and not in the car: a car that restarts says NONE, and that must not give the control back.
    if (takes) {
        const bool warned = t->warning || t->ended != REASON_NONE;
        const bool answered = !car->asks_by_itself || t->ended == REASON_DRIVER_TOOK;
        if (answered && t->ended == REASON_NOBODY_TOOK) t->answered_ms = now_ms;
        driver_takes(t, !warned ? REASON_NONE : answered ? REASON_DRIVER_TOOK : REASON_NOBODY_TOOK);
        // A STOP becomes DRIVER at once. A fault stays the reason until the button works again: the car relies on that.
        if (t->refused.decision != TAKEOVER_DRIVER) t->refused = answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
    } else if (pressed && t->driver_has_control) {
        if (t->ended == REASON_NOBODY_TOOK) {
            t->ended = REASON_DRIVER_TOOK;  // it only answers, and so does a second one in the same hurry
            t->answered_ms = now_ms;
        } else if (settled(t, now_ms) && r.fault == REASON_NONE && now_ms - t->answered_ms >= TAKEOVER_UNDO_MS) {
            t->driver_has_control = false;
            t->ended = REASON_NONE;
            t->refused = answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
            t->given_back_ms = now_ms;
            t->settling_since_ms = now_ms;  // the autopilot still waits for a while of its own
        }
    }
    takeover_decide(t, now_ms);
    return true;
}

// While the human drives there is no STOP, not even towards an obstacle: the wheels stand still either way, and whatever
// is wrong is the reason. Every fault comes before the obstacle, because STOP ends by itself and the fault would be
// forgotten when the obstacle leaves.
static takeover_verdict_t driver_answer(takeover_policy_t *t, const road_t *r, uint64_t now_ms) {
    if (r->fault != REASON_NONE) refuse(t, TAKEOVER_DRIVER, r->fault);
    else settle(t, now_ms);
    const takeover_verdict_t v = settled(t, now_ms) ? answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK) : t->refused;
    if (t->ended == REASON_NONE) return v;
    // After a warning the person reads how it ended, and the car still has to know whether the button works.
    takeover_verdict_t told = answer(TAKEOVER_DRIVER, t->ended);
    if (v.reason != REASON_DRIVER_TOOK) told.still_wrong = v.reason;
    else if (t->ended == REASON_DRIVER_TOOK) t->ended = REASON_NONE;
    return told;
}

static takeover_verdict_t decide(takeover_policy_t *t, uint64_t now_ms) {
    const road_t r = look(t, now_ms);
    if (r.near) t->driving = false;
    if (!t->driver_has_control && (r.fault != REASON_NONE || t->warning)) warn_or_take(t, &r, now_ms);
    if (t->driver_has_control) return driver_answer(t, &r, now_ms);

    if (t->warning) {
        if (r.fault != REASON_NONE || r.doubt) refuse(t, TAKEOVER_DRIVER, t->warned_for);
        else settle(t, now_ms);
        const uint64_t warned_ms = now_ms - t->warned_since_ms;
        takeover_verdict_t v = answer(TAKEOVER_WARNING, t->warned_for);
        const uint64_t left_ms = WARNING_MS - warned_ms;
        v.seconds_left = (uint8_t)(((left_ms < TAKEOVER_WARN_MS ? left_ms : TAKEOVER_WARN_MS) + 999u) / 1000u);
        v.raised = warned_ms >= TAKEOVER_RAISE_MS;
        return v;
    }
    // While they disagree, at any distance, the car brakes at once: it may be an obstacle that only one of them sees yet.
    if (r.near || r.doubt) return refuse(t, TAKEOVER_STOP, REASON_OBSTACLE);
    settle(t, now_ms);
    if (!settled(t, now_ms)) return t->refused;
    t->driving = true;
    return answer(TAKEOVER_AUTO, REASON_PATH_CLEAR);
}

takeover_verdict_t takeover_decide(takeover_policy_t *t, uint64_t now_ms) {
    takeover_verdict_t v = decide(t, now_ms);
    v.heard = t->car.counter;
    return v;
}

const char *takeover_decision_name(takeover_decision_t d) {
    switch (d) {
        case TAKEOVER_DRIVER: return "DRIVER";
        case TAKEOVER_AUTO: return "AUTO";
        case TAKEOVER_STOP: return "STOP";
        case TAKEOVER_WARNING: return "TAKEOVER";
    }
    return "unknown";
}

const char *takeover_reason_name(takeover_reason_t r) {
    switch (r) {
        case REASON_DRIVER_TOOK: return "driver took over";
        case REASON_CAR_SILENT: return "car silent";
        case REASON_SENSOR_MISSING: return "sensor missing";
        case REASON_SENSORS_DISAGREE: return "sensors disagree";
        case REASON_PILOT_SILENT: return "pilot silent";
        case REASON_LOW_CONFIDENCE: return "low confidence";
        case REASON_OBSTACLE: return "obstacle ahead";
        case REASON_PATH_CLEAR: return "path clear";
        case REASON_NOBODY_TOOK: return "nobody took over";
        case REASON_NONE: return "none";
    }
    return "unknown";
}
