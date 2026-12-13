// main.c: the takeover guard, a QNX 8.0 process that decides who drives: AUTO, STOP, TAKEOVER or DRIVER.
// It is an ordinary client of the bridge (../bridge): it reads and writes text lines on /dev/chaka/can and knows
// nothing about UDP or the ESP32. It publishes the decision on the bus and on /dev/chaka/decision.
// One thread and one channel: two one-shot timer pulses own "the car went silent" and "the autopilot went silent",
// a periodic pulse paces what is sent and ends a warning nobody answers, select_attach() delivers the bridge and resmgr_attach() serves the path.
// The rule itself is in takeover_policy.c. If this process dies, the box stops hearing decisions: UNSURE.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// Each open of /dev/chaka/decision keeps its own snapshot, so one reader never sees half of two decisions.
struct decision_ocb;
#define IOFUNC_OCB_T struct decision_ocb
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "takeover_frames.h"
#include "takeover_limits.h"
#include "takeover_policy.h"

#define BRIDGE_PATH "/dev/chaka/can"
#define DECISION_PATH "/dev/chaka/decision"
#define TICK_MS 100u
#define DECISION_TICKS 2u      // the decision goes out every 200 ms
#define DEADLINE_PRIORITY 21   // the silence pulses are served before ordinary traffic

struct decision_ocb {
    iofunc_ocb_t hdr;          // must stay first
    size_t len;
    char text[320];
};

static struct {
    dispatch_t *dpp;
    int bridge;                // descriptor of /dev/chaka/can, -1 while there is no bridge
    timer_t car_deadline, pilot_deadline;
    takeover_policy_t policy;
    takeover_verdict_t verdict;  // the last one published
    uint8_t decision_counter;
    uint32_t ticks;
} app = {.bridge = -1};

static void die(const char *what) {
    fprintf(stderr, "takeover_guard: %s: %s\n", what, strerror(errno));
    exit(EXIT_FAILURE);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

// ---- The bridge, used as any other program would ----

static void leave_bridge(const char *why) {
    printf("takeover_guard: bridge lost (%s)\n", why);
    select_detach(app.dpp, app.bridge);
    close(app.bridge);
    app.bridge = -1;
}

static void send_decision(void) {
    if (app.bridge == -1) return;
    char line[CAN_TEXT_MAX];
    const can_frame_t f = takeover_decision_frame(app.verdict, ++app.decision_counter);
    const size_t n = can_text_format(&f, line);
    // ENETDOWN and EIO: the bridge is there but the gateway is not. The box fails closed without our frames.
    if (write(app.bridge, line, n) == -1 && errno != ENETDOWN && errno != EIO) leave_bridge(strerror(errno));
}

// Asks the policy again; a changed answer goes out at once instead of waiting for the next tick.
static void refresh_verdict(uint64_t now) {
    const takeover_verdict_t v = takeover_decide(&app.policy, now);
    const bool same = v.decision == app.verdict.decision && v.reason == app.verdict.reason &&
                      v.still_wrong == app.verdict.still_wrong && v.raised == app.verdict.raised;
    app.verdict = v;  // also when only the seconds left changed: those wait for the next tick
    if (same) return;
    printf("takeover_guard: %s (%s)\n", takeover_decision_name(v.decision), takeover_reason_name(v.reason));
    send_decision();
}

// ---- The silence deadlines: one-shot CLOCK_MONOTONIC timers that every new frame pushes back ----

static void push_back(timer_t deadline) {
    const struct itimerspec once = {
        .it_value = {.tv_sec = TAKEOVER_SILENCE_MS / 1000u, .tv_nsec = (TAKEOVER_SILENCE_MS % 1000u) * 1000000L},
    };
    if (timer_settime(deadline, 0, &once, NULL) == -1) die("timer_settime deadline");
}

static int on_deadline(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags;
    takeover_sender_t *sender = handle;
    const uint64_t now = now_ms();
    if (takeover_on_deadline(sender, now))
        printf("takeover_guard: deadline pulse, the %s went silent\n", sender == &app.policy.car ? "car" : "autopilot");
    refresh_verdict(now);
    return 0;
}

static void handle_line(const char *line, size_t len, uint64_t now) {
    can_frame_t f;
    car_status_t car;
    pilot_status_t pilot;
    if (!can_text_parse(line, len, &f)) return;
    if (takeover_read_car(&f, &car)) {
        if (takeover_on_car(&app.policy, &car, now)) push_back(app.car_deadline);
    } else if (takeover_read_pilot(&f, &pilot)) {
        if (takeover_on_pilot(&app.policy, &pilot, now)) push_back(app.pilot_deadline);
    }
}

static int on_bridge(select_context_t *ctp, int fd, unsigned flags, void *handle) {
    (void)ctp, (void)flags, (void)handle;
    char text[1024];  // the bridge only hands out whole lines when the buffer can hold one
    const ssize_t n = read(fd, text, sizeof text);
    if (n == 0 || (n == -1 && errno != EAGAIN && errno != EINTR)) {
        leave_bridge(n == 0 ? "end of file" : strerror(errno));
        return 0;
    }
    const uint64_t now = now_ms();
    for (ssize_t at = 0; at < n;) {
        const char *end = memchr(text + at, '\n', (size_t)(n - at));
        if (end == NULL) break;
        handle_line(text + at, (size_t)(end - (text + at)), now);
        at = end - text + 1;
    }
    refresh_verdict(now);  // the policy judged every line; this publishes where they left it
    return 0;
}

static void find_bridge(void) {
    app.bridge = open(BRIDGE_PATH, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (app.bridge == -1) return;
    if (select_attach(app.dpp, NULL, app.bridge, SELECT_FLAG_READ | SELECT_FLAG_REARM, on_bridge, NULL) == -1)
        die("select_attach " BRIDGE_PATH);
    printf("takeover_guard: using %s\n", BRIDGE_PATH);
}

static int on_tick(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags, (void)handle;
    if (app.bridge == -1) find_bridge();
    refresh_verdict(now_ms());
    if (app.ticks++ % DECISION_TICKS == 0) send_decision();
    return 0;
}

// ---- /dev/chaka/decision: the answer as a read-only path ----

static struct decision_ocb *ocb_calloc(resmgr_context_t *ctp, iofunc_attr_t *attr) {
    (void)ctp, (void)attr;
    struct decision_ocb *ocb = calloc(1, sizeof *ocb);
    if (ocb == NULL) return NULL;
    refresh_verdict(now_ms());
    const takeover_policy_t *p = &app.policy;
    char laser[16] = "missing", ultrasonic[16] = "missing";
    if (p->last_car.laser_valid) snprintf(laser, sizeof laser, "%u mm", p->last_car.laser_mm);
    if (p->last_car.ultrasonic_valid) snprintf(ultrasonic, sizeof ultrasonic, "%u mm", p->last_car.ultrasonic_mm);
    char warning[40] = "none";
    if (app.verdict.decision == TAKEOVER_WARNING)
        snprintf(warning, sizeof warning, "%u s left%s", app.verdict.seconds_left, app.verdict.raised ? ", raised" : "");
    const int n = snprintf(ocb->text, sizeof ocb->text,
                           "decision: %s\nreason: %s\ncar: %s, laser %s, ultrasonic %s\n"
                           "autopilot: %s, confidence %u %%\ndriver: %s\nbridge: %s\n"
                           "warning: %s\nstill wrong: %s\n",
                           takeover_decision_name(app.verdict.decision), takeover_reason_name(app.verdict.reason),
                           p->car.fresh ? "fresh" : "silent", laser, ultrasonic, p->pilot.fresh ? "fresh" : "silent",
                           p->last_pilot.confidence_pct, p->driver_has_control ? "has control" : "watching",
                           app.bridge == -1 ? "missing" : "open", warning,
                           takeover_reason_name(app.verdict.still_wrong));
    ocb->len = n < 0 ? 0 : (size_t)n < sizeof ocb->text ? (size_t)n : sizeof ocb->text - 1;
    return ocb;
}

static void ocb_free(struct decision_ocb *ocb) { free(ocb); }

// Root ignores the 0444 mode, so writing is refused here: nobody can write a decision into the guard.
static int on_open(resmgr_context_t *ctp, io_open_t *msg, iofunc_attr_t *attr, void *extra) {
    if (msg->connect.ioflag & _IO_FLAG_WR) return EROFS;
    return iofunc_open_default(ctp, msg, attr, extra);
}

static int on_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    const int status = iofunc_read_verify(ctp, msg, &ocb->hdr, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    const size_t at = ocb->hdr.offset < (off_t)ocb->len ? (size_t)ocb->hdr.offset : ocb->len;
    size_t n = ocb->len - at;
    if (n > msg->i.nbytes) n = msg->i.nbytes;
    _IO_SET_READ_NBYTES(ctp, (int)n);
    if (n == 0) return _RESMGR_NPARTS(0);
    SETIOV(ctp->iov, ocb->text + at, n);
    ocb->hdr.offset += (off_t)n;
    return _RESMGR_NPARTS(1);
}

static void attach_decision(void) {
    static resmgr_connect_funcs_t connect_funcs;
    static resmgr_io_funcs_t io_funcs;
    static iofunc_funcs_t ocb_funcs = {.nfuncs = _IOFUNC_NFUNCS, .ocb_calloc = ocb_calloc, .ocb_free = ocb_free};
    static iofunc_mount_t mount;
    static iofunc_attr_t attr;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    connect_funcs.open = on_open;
    io_funcs.read = on_read;
    iofunc_mount_init(&mount, sizeof mount);
    mount.funcs = &ocb_funcs;
    iofunc_attr_init(&attr, S_IFCHR | 0444, NULL, NULL);
    attr.mount = &mount;

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    if (resmgr_attach(app.dpp, &rattr, DECISION_PATH, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1)
        die("resmgr_attach " DECISION_PATH);
}

// ---- Start-up ----

static timer_t attach_timer(int coid, int priority, int (*handler)(message_context_t *, int, unsigned, void *),
                            void *handle) {
    const int code = pulse_attach(app.dpp, MSG_FLAG_ALLOC_PULSE, 0, handler, handle);
    if (code == -1) die("pulse_attach");
    struct sigevent event;
    SIGEV_PULSE_INIT(&event, coid, priority, code, 0);
    timer_t timer;
    if (timer_create(CLOCK_MONOTONIC, &event, &timer) == -1) die("timer_create");
    return timer;
}

int main(void) {
    if (access(DECISION_PATH, F_OK) == 0) {
        fprintf(stderr, "takeover_guard: %s already exists, another guard is running\n", DECISION_PATH);
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    takeover_init(&app.policy);
    app.verdict = takeover_decide(&app.policy, now_ms());  // DRIVER: nothing has been heard yet

    app.dpp = dispatch_create();
    if (app.dpp == NULL) die("dispatch_create");
    attach_decision();
    const int coid = message_connect(app.dpp, MSG_FLAG_SIDE_CHANNEL);
    if (coid == -1) die("message_connect");
    app.car_deadline = attach_timer(coid, DEADLINE_PRIORITY, on_deadline, &app.policy.car);
    app.pilot_deadline = attach_timer(coid, DEADLINE_PRIORITY, on_deadline, &app.policy.pilot);
    const timer_t tick = attach_timer(coid, SIGEV_PULSE_PRIO_INHERIT, on_tick, NULL);
    const struct itimerspec every = {
        .it_value = {.tv_nsec = TICK_MS * 1000000L},
        .it_interval = {.tv_nsec = TICK_MS * 1000000L},
    };
    if (timer_settime(tick, 0, &every, NULL) == -1) die("timer_settime tick");
    printf("takeover_guard: decision on %s, starts as %s (%s)\n", DECISION_PATH,
           takeover_decision_name(app.verdict.decision), takeover_reason_name(app.verdict.reason));

    dispatch_context_t *ctp = dispatch_context_alloc(app.dpp);
    if (ctp == NULL) die("dispatch_context_alloc");
    for (;;) {
        dispatch_context_t *next = dispatch_block(ctp);
        if (next == NULL) {
            if (errno == EINTR) continue;
            die("dispatch_block");  // without its event loop the guard must not pretend to be alive
        }
        ctp = next;
        dispatch_handler(ctp);
    }
}
