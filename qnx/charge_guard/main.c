// main.c: the chaka charge guard, a QNX 8.0 process. It is the chaka-udp v1 client of the gateway: it reads
// the battery's CAN frames, asks to charge, and publishes ALLOW or BLOCK to the gateway and to /dev/chaka.
// One thread and one channel: a one-shot timer pulse owns "the battery went silent", a periodic pulse paces
// what is sent, select_attach() delivers the UDP socket and resmgr_attach() serves /dev/chaka.
// The rule itself is in guard_policy.c. If this process dies, its decisions stop and /dev/chaka goes away. The box only
// carries these frames: its screen shows the car, never the battery.
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

// Each open of /dev/chaka keeps its own snapshot, so one reader never sees half of two decisions.
struct chaka_ocb;
#define IOFUNC_OCB_T struct chaka_ocb
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "guard_policy.h"
#include "guard_wire.h"

#define DEVICE_PATH "/dev/chaka"
#define DEFAULT_PORT 7100
#define TICK_MS 100u
#define DECISION_TICKS 2u          // GUARD_DECISION every 200 ms
#define HELLO_TICKS 5u             // HELLO and CHARGE_REQUEST every 500 ms
#define GATEWAY_WINDOW_MS 2500u    // the gateway sends STATUS once per second
#define REQUEST_CURRENT_DA 50u     // 5.0 A
#define DEADLINE_PRIORITY 21       // the silence pulse is served before ordinary traffic

struct chaka_ocb {
    iofunc_ocb_t hdr;              // must stay first
    size_t len;
    char text[192];
};

typedef struct {
    int sock;
    timer_t bms_deadline;
    guard_policy_t policy;
    guard_verdict_t verdict;       // the last one published
    bool gateway_seen;
    uint64_t gateway_ms;
    uint32_t seq;
    uint8_t request_counter, decision_counter;
    uint32_t ticks;
} guard_app_t;

static guard_app_t app;

static void die(const char *what) {
    fprintf(stderr, "charge_guard: %s: %s\n", what, strerror(errno));
    exit(EXIT_FAILURE);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static bool gateway_up(uint64_t now) { return app.gateway_seen && now - app.gateway_ms < GATEWAY_WINDOW_MS; }

// ---- What goes out to the gateway ----

// A datagram that cannot be sent is simply lost: the gateway and the BMS both fail closed without it.
static void send_datagram(const uint8_t *buf, size_t len) { (void)send(app.sock, buf, len, 0); }

static void send_decision(void) {
    uint8_t buf[WIRE_FRAME_LEN];
    send_datagram(buf, wire_guard_decision(app.seq++, (uint8_t)app.verdict.decision, (uint8_t)app.verdict.reason,
                                           ++app.decision_counter, buf));
}

static void send_hello_and_request(uint64_t now) {
    uint8_t buf[WIRE_FRAME_LEN];
    send_datagram(buf, wire_hello(app.seq++, buf));
    guard_on_request_sent(&app.policy, ++app.request_counter, now);
    send_datagram(buf, wire_charge_request(app.seq++, REQUEST_CURRENT_DA, app.request_counter, buf));
}

// Asks the policy again; a changed verdict goes out at once instead of waiting for the next tick.
static void refresh_verdict(uint64_t now) {
    const guard_verdict_t v = guard_decide(&app.policy, now);
    if (v.decision == app.verdict.decision && v.reason == app.verdict.reason) return;
    app.verdict = v;
    printf("charge_guard: %s (%s)\n", guard_decision_name(v.decision), guard_reason_name(v.reason));
    send_decision();
}

// ---- The silence deadline: a one-shot CLOCK_MONOTONIC timer that every BMS_STATUS pushes back ----

static void arm_bms_deadline(void) {
    const struct itimerspec once = {
        .it_value = {.tv_sec = GUARD_BMS_WINDOW_MS / 1000u, .tv_nsec = (GUARD_BMS_WINDOW_MS % 1000u) * 1000000L},
    };
    if (timer_settime(app.bms_deadline, 0, &once, NULL) == -1) die("timer_settime deadline");
}

static int on_bms_deadline(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags, (void)handle;
    const uint64_t now = now_ms();
    if (guard_on_bms_deadline(&app.policy, now)) printf("charge_guard: deadline pulse, the BMS went silent\n");
    refresh_verdict(now);
    return 0;
}

static int on_tick(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags, (void)handle;
    const uint64_t now = now_ms();
    if (app.ticks % HELLO_TICKS == 0) send_hello_and_request(now);
    refresh_verdict(now);
    if (app.ticks % DECISION_TICKS == 0) send_decision();
    app.ticks++;
    return 0;
}

// ---- What comes in from the gateway ----

static void handle_datagram(const uint8_t *buf, size_t len, uint64_t now) {
    wire_msg_t m;
    bms_status_t status;
    bms_limits_t limits;
    bms_ack_t ack;
    if (!wire_decode(buf, len, &m)) return;
    app.gateway_seen = true;
    app.gateway_ms = now;
    if (wire_bms_status(&m, &status)) {
        guard_on_bms_status(&app.policy, status.state, status.soc_pct, now);
        arm_bms_deadline();
    } else if (wire_bms_limits(&m, &limits)) {
        guard_on_bms_limits(&app.policy, limits.faults);
    } else if (wire_bms_ack(&m, &ack)) {
        guard_on_bms_ack(&app.policy, ack.counter, ack.accepted);
    }
}

static int on_socket(select_context_t *ctp, int fd, unsigned flags, void *handle) {
    (void)ctp, (void)flags, (void)handle;
    uint8_t buf[64];
    // Bounded, so a flood of datagrams cannot keep the pulses waiting; select_attach() fires again if any is left.
    for (int i = 0; i < 32; i++) {
        const ssize_t n = recv(fd, buf, sizeof buf, MSG_DONTWAIT);
        if (n < 0) break;  // nothing left, or the gateway port is closed: either way there is no news
        handle_datagram(buf, (size_t)n, now_ms());
    }
    refresh_verdict(now_ms());
    return 0;
}

// ---- /dev/chaka: the decision as a read-only path ----

static struct chaka_ocb *ocb_calloc(resmgr_context_t *ctp, iofunc_attr_t *attr) {
    (void)ctp, (void)attr;
    struct chaka_ocb *ocb = calloc(1, sizeof *ocb);
    if (ocb == NULL) return NULL;
    const uint64_t now = now_ms();
    refresh_verdict(now);
    const guard_policy_t *p = &app.policy;
    const int n = snprintf(ocb->text, sizeof ocb->text,
                           "decision: %s\nreason: %s\nbms: %s, soc %u %%, faults 0x%02X\ngateway: %s\n",
                           guard_decision_name(app.verdict.decision), guard_reason_name(app.verdict.reason),
                           p->bms_fresh ? "fresh" : "silent", p->soc_pct, p->faults, gateway_up(now) ? "up" : "down");
    ocb->len = n < 0 ? 0 : (size_t)n < sizeof ocb->text ? (size_t)n : sizeof ocb->text - 1;
    return ocb;
}

static void ocb_free(struct chaka_ocb *ocb) { free(ocb); }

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

static void attach_device(dispatch_t *dpp) {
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
    if (resmgr_attach(dpp, &rattr, DEVICE_PATH, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1)
        die("resmgr_attach " DEVICE_PATH);
}

// ---- Start-up ----

static timer_t attach_timer(dispatch_t *dpp, int coid, int priority,
                            int (*handler)(message_context_t *, int, unsigned, void *)) {
    const int code = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, handler, NULL);
    if (code == -1) die("pulse_attach");
    struct sigevent event;
    SIGEV_PULSE_INIT(&event, coid, priority, code, 0);
    timer_t timer;
    if (timer_create(CLOCK_MONOTONIC, &event, &timer) == -1) die("timer_create");
    return timer;
}

static int open_socket(const char *host, int port) {
    struct sockaddr_in gw;
    memset(&gw, 0, sizeof gw);
    gw.sin_family = AF_INET;
    gw.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &gw.sin_addr) != 1) {
        fprintf(stderr, "charge_guard: bad IPv4 address %s\n", host);
        exit(2);
    }
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd == -1) die("socket");
    // connect() on UDP: the kernel then drops datagrams that do not come from the gateway's address and port.
    if (connect(fd, (struct sockaddr *)&gw, sizeof gw) == -1) die("connect");
    return fd;
}

int main(int argc, char **argv) {
    const int port = argc > 2 ? atoi(argv[2]) : DEFAULT_PORT;
    if (argc < 2 || argc > 3 || port < 1 || port > 65535) {
        fprintf(stderr, "usage: %s <gateway-ipv4> [port]\n", argv[0]);
        return 2;
    }
    if (access(DEVICE_PATH, F_OK) == 0) {
        fprintf(stderr, "charge_guard: %s already exists, another guard is running\n", DEVICE_PATH);
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);

    guard_init(&app.policy);
    app.verdict = guard_decide(&app.policy, now_ms());  // BLOCK: nothing has been heard yet
    app.sock = open_socket(argv[1], port);

    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) die("dispatch_create");
    attach_device(dpp);
    if (select_attach(dpp, NULL, app.sock, SELECT_FLAG_READ | SELECT_FLAG_REARM, on_socket, NULL) == -1)
        die("select_attach");

    const int coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (coid == -1) die("message_connect");
    app.bms_deadline = attach_timer(dpp, coid, DEADLINE_PRIORITY, on_bms_deadline);
    const timer_t tick = attach_timer(dpp, coid, SIGEV_PULSE_PRIO_INHERIT, on_tick);
    const struct itimerspec every = {
        .it_value = {.tv_nsec = TICK_MS * 1000000L},
        .it_interval = {.tv_nsec = TICK_MS * 1000000L},
    };
    if (timer_settime(tick, 0, &every, NULL) == -1) die("timer_settime tick");

    printf("charge_guard: gateway %s:%d, decision on %s, starts as %s (%s)\n", argv[1], port, DEVICE_PATH,
           guard_decision_name(app.verdict.decision), guard_reason_name(app.verdict.reason));

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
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
