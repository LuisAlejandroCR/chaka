// main.c: the chaka bridge, a QNX 8.0 resource manager that gives a real CAN bus to QNX running in QEMU.
// The bus is on an ESP32-S3 gateway reached over UDP (chaka-udp v1). Here it becomes two paths any program can use:
//   /dev/chaka/can     read: one line per frame from the bus, blocking like a pipe; write: lines go to the bus.
//   /dev/chaka/status  whether the gateway answers, the state of the bus and the counters.
// It supports blocking reads, O_NONBLOCK and select()/ionotify(), so `cat`, `echo` and an event loop all work.
// It decides nothing and knows no frame: policy belongs to its clients (see ../takeover_guard).
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

struct bridge_ocb;
#define IOFUNC_OCB_T struct bridge_ocb
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "bridge_wire.h"

#define CAN_PATH "/dev/chaka/can"
#define STATUS_PATH "/dev/chaka/status"
#define DEFAULT_PORT 7100
#define HELLO_MS 500u
#define GATEWAY_WINDOW_MS 2500u  // the gateway sends STATUS once per second
#define RING 256u                // frames a slow reader may fall behind before it loses the oldest
#define WRITE_MAX 512u           // bytes accepted in one write()
#define WRITE_FRAMES 16u

// One per open(). Every reader has its own place in the ring, so readers never steal frames from each other.
struct bridge_ocb {
    iofunc_ocb_t hdr;            // must stay first
    struct bridge_ocb *next;
    uint64_t at;                 // /dev/chaka/can: number of the next frame to read
    rcvid_t waiter;              // a client blocked in read(), 0 if none
    size_t waiter_room;
    iofunc_notify_t notify[3];   // clients waiting in select() or ionotify()
    size_t len, used;            // text[used..len) is still to be delivered
    char text[320];              // one line of /dev/chaka/can, or the whole snapshot of /dev/chaka/status
};

static struct {
    int sock;
    uint32_t seq;
    can_frame_t ring[RING];
    uint64_t head;               // number of the next frame to arrive; frame n lives in ring[n % RING]
    struct bridge_ocb *readers;  // open descriptors of /dev/chaka/can
    bool gateway_seen;
    uint64_t gateway_ms;
    uint32_t gateway_seq;
    gateway_status_t gateway;
    uint32_t from_bus, to_bus, udp_gaps, overruns;
} br;

static iofunc_attr_t can_attr, status_attr;

static void die(const char *what) {
    fprintf(stderr, "chaka_bridge: %s: %s\n", what, strerror(errno));
    exit(EXIT_FAILURE);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static bool link_up(void) { return br.gateway_seen && now_ms() - br.gateway_ms < GATEWAY_WINDOW_MS; }

// ---- /dev/chaka/can: reading ----

static bool has_data(const struct bridge_ocb *ocb) { return ocb->used < ocb->len || ocb->at < br.head; }

// Copies as many whole lines as fit. A line is split only when the buffer cannot hold even one.
static size_t take_text(struct bridge_ocb *ocb, char *out, size_t room) {
    size_t n = 0;
    while (n < room) {
        if (ocb->used == ocb->len) {
            if (br.head - ocb->at > RING) {
                br.overruns += (uint32_t)(br.head - ocb->at - RING);
                ocb->at = br.head - RING;
            }
            if (ocb->at == br.head) break;
            ocb->len = can_text_format(&br.ring[ocb->at++ % RING], ocb->text);
            ocb->used = 0;
        }
        size_t piece = ocb->len - ocb->used;
        if (piece > room - n) {
            if (n > 0) break;  // the line stays in text for the next read
            piece = room;
        }
        memcpy(out + n, ocb->text + ocb->used, piece);
        ocb->used += piece;
        n += piece;
    }
    return n;
}

// New frames arrived: answer the clients blocked in read() and wake the ones waiting in select().
static void wake_readers(void) {
    char out[2048];
    for (struct bridge_ocb *ocb = br.readers; ocb != NULL; ocb = ocb->next) {
        if (!has_data(ocb)) continue;
        if (ocb->waiter != 0) {
            const size_t n = take_text(ocb, out, ocb->waiter_room < sizeof out ? ocb->waiter_room : sizeof out);
            MsgReply(ocb->waiter, (long)n, out, n);
            ocb->waiter = 0;
        } else if (IOFUNC_NOTIFY_INPUT_CHECK(ocb->notify, 1, 0)) {
            iofunc_notify_trigger(ocb->notify, 1, IOFUNC_NOTIFY_INPUT);
        }
    }
}

static int on_can_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    static char out[2048];
    int nonblock = 0;
    const int status = iofunc_read_verify(ctp, msg, &ocb->hdr, &nonblock);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    const size_t room = msg->i.nbytes;
    if (room == 0 || has_data(ocb)) {
        const size_t n = take_text(ocb, out, room < sizeof out ? room : sizeof out);
        _IO_SET_READ_NBYTES(ctp, (int)n);
        if (n == 0) return _RESMGR_NPARTS(0);
        SETIOV(ctp->iov, out, n);
        return _RESMGR_NPARTS(1);
    }
    if (nonblock) return EAGAIN;
    if (ocb->waiter != 0) return EBUSY;  // two threads reading one descriptor: open it twice instead
    ocb->waiter = ctp->rcvid;            // the reply comes from wake_readers()
    ocb->waiter_room = room;
    return _RESMGR_NOREPLY;
}

// A blocked reader got a signal or is being killed (Ctrl-C on `cat`): let it go.
static int on_can_unblock(resmgr_context_t *ctp, io_pulse_t *msg, RESMGR_OCB_T *ocb) {
    const int status = iofunc_unblock_default(ctp, msg, &ocb->hdr);
    if (status != _RESMGR_DEFAULT) return status;
    if (ocb->waiter != 0) {
        MsgError(ocb->waiter, EINTR);
        ocb->waiter = 0;
    }
    return _RESMGR_NOREPLY;
}

static int on_can_notify(resmgr_context_t *ctp, io_notify_t *msg, RESMGR_OCB_T *ocb) {
    const int ready = _NOTIFY_COND_OUTPUT | (has_data(ocb) ? _NOTIFY_COND_INPUT : 0);
    return iofunc_notify(ctp, msg, ocb->notify, ready, NULL, NULL);
}

// The bus cannot be rewound: say so, like a pipe, or a program that peeks and seeks back would lose frames.
static int on_can_lseek(resmgr_context_t *ctp, io_lseek_t *msg, RESMGR_OCB_T *ocb) {
    (void)ctp, (void)msg, (void)ocb;
    return ESPIPE;
}

static int on_can_close(resmgr_context_t *ctp, void *reserved, RESMGR_OCB_T *ocb) {
    if (ocb->waiter != 0) MsgError(ocb->waiter, EBADF);
    ocb->waiter = 0;
    iofunc_notify_trigger_strict(ctp, ocb->notify, INT_MAX, IOFUNC_NOTIFY_INPUT);
    iofunc_notify_remove(ctp, ocb->notify);
    return iofunc_close_ocb_default(ctp, reserved, &ocb->hdr);
}

// ---- /dev/chaka/can: writing ----

// All or nothing: one bad line refuses the whole write, so a typo never puts half a message on the bus.
static int parse_lines(const char *text, size_t n, can_frame_t *frames, size_t *count) {
    *count = 0;
    while (n > 0) {
        const char *end = memchr(text, '\n', n);
        const size_t line = end != NULL ? (size_t)(end - text) : n;
        if (line > 0) {
            if (*count == WRITE_FRAMES) return EMSGSIZE;
            if (!can_text_parse(text, line, &frames[(*count)++])) return EINVAL;
        }
        const size_t step = end != NULL ? line + 1 : line;
        text += step;
        n -= step;
    }
    return EOK;
}

static int on_can_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb) {
    static char text[WRITE_MAX];
    can_frame_t frames[WRITE_FRAMES];
    size_t count;
    int status = iofunc_write_verify(ctp, msg, &ocb->hdr, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    const size_t n = msg->i.nbytes;
    if (n > sizeof text) return EMSGSIZE;
    if (n > 0 && resmgr_msgget(ctp, text, n, sizeof msg->i) < (ssize_t)n) return EFAULT;
    status = parse_lines(text, n, frames, &count);
    if (status != EOK) return status;
    if (!link_up()) return ENETDOWN;  // the writer must know that nothing reached a bus
    for (size_t i = 0; i < count; i++) {
        uint8_t buf[BRIDGE_WIRE_MAX];
        const size_t len = bridge_wire_can_tx(br.seq++, &frames[i], buf);
        if (send(br.sock, buf, len, 0) != (ssize_t)len) return EIO;
        br.to_bus++;
    }
    _IO_SET_WRITE_NBYTES(ctp, (int)n);
    return _RESMGR_NPARTS(0);
}

// ---- /dev/chaka/status: a snapshot taken at open() ----

static void write_status(struct bridge_ocb *ocb) {
    const bool up = link_up();
    unsigned readers = 0;
    for (const struct bridge_ocb *r = br.readers; r != NULL; r = r->next) readers++;
    const int n = snprintf(ocb->text, sizeof ocb->text,
                           "link: %s\nbus: %s\nbus errors: tx %u, rx %u\n"
                           "gateway: from bus %u, to bus %u, dropped %u\n"
                           "bridge: from bus %u, to bus %u, udp gaps %u, overruns %u, open %u\n",
                           up ? "up" : "down", up ? bridge_bus_name(br.gateway.bus_state) : "unknown",
                           br.gateway.tx_err, br.gateway.rx_err, br.gateway.rx_frames, br.gateway.tx_frames,
                           br.gateway.dropped, br.from_bus, br.to_bus, br.udp_gaps, br.overruns, readers);
    ocb->len = n < 0 ? 0 : (size_t)n < sizeof ocb->text ? (size_t)n : sizeof ocb->text - 1;
}

static int on_status_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    const int status = iofunc_read_verify(ctp, msg, &ocb->hdr, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    // By offset, so a reader that looks first and then seeks back works too (grep does that).
    const size_t at = ocb->hdr.offset < (off_t)ocb->len ? (size_t)ocb->hdr.offset : ocb->len;
    size_t n = ocb->len - at;
    if (n > msg->i.nbytes) n = msg->i.nbytes;
    _IO_SET_READ_NBYTES(ctp, (int)n);
    if (n == 0) return _RESMGR_NPARTS(0);
    SETIOV(ctp->iov, ocb->text + at, n);
    ocb->hdr.offset += (off_t)n;
    return _RESMGR_NPARTS(1);
}

// Root ignores the 0444 mode, so writing is refused here.
static int on_status_open(resmgr_context_t *ctp, io_open_t *msg, iofunc_attr_t *attr, void *extra) {
    if (msg->connect.ioflag & _IO_FLAG_WR) return EROFS;
    return iofunc_open_default(ctp, msg, attr, extra);
}

// ---- What comes from the gateway ----

static void handle_datagram(const uint8_t *buf, size_t len) {
    uint32_t seq;
    can_frame_t frame;
    gateway_status_t status;
    const bridge_msg_t kind = bridge_wire_decode(buf, len, &seq, &frame, &status);
    if (kind == BRIDGE_BAD) return;
    if (!link_up()) printf("chaka_bridge: gateway up\n");
    // UDP promises nothing: count the holes. A sequence that goes back is a gateway that restarted.
    else if (seq > br.gateway_seq + 1) br.udp_gaps += seq - br.gateway_seq - 1;
    br.gateway_seq = seq;
    br.gateway_seen = true;
    br.gateway_ms = now_ms();
    if (kind == BRIDGE_STATUS) {
        br.gateway = status;
    } else {
        br.ring[br.head++ % RING] = frame;
        br.from_bus++;
    }
}

static int on_socket(select_context_t *ctp, int fd, unsigned flags, void *handle) {
    (void)ctp, (void)flags, (void)handle;
    uint8_t buf[64];
    // Bounded, so a flood of datagrams cannot keep the clients waiting; select_attach() fires again if any is left.
    for (int i = 0; i < 32; i++) {
        const ssize_t n = recv(fd, buf, sizeof buf, MSG_DONTWAIT);
        if (n < 0) break;  // nothing left, or the gateway port is closed: either way there is no news
        handle_datagram(buf, (size_t)n);
    }
    wake_readers();
    return 0;
}

// The gateway answers whoever greeted it last, so the path through the QEMU and WSL2 NATs stays open.
static int on_hello(message_context_t *ctp, int code, unsigned flags, void *handle) {
    (void)ctp, (void)code, (void)flags, (void)handle;
    uint8_t buf[BRIDGE_WIRE_MAX];
    (void)send(br.sock, buf, bridge_wire_hello(br.seq++, buf), 0);
    if (br.gateway_seen && !link_up()) {
        br.gateway_seen = false;
        printf("chaka_bridge: gateway down\n");
    }
    return 0;
}

// ---- Start-up ----

static struct bridge_ocb *ocb_calloc(resmgr_context_t *ctp, iofunc_attr_t *attr) {
    (void)ctp;
    struct bridge_ocb *ocb = calloc(1, sizeof *ocb);
    if (ocb == NULL) return NULL;
    IOFUNC_NOTIFY_INIT(ocb->notify);
    if (attr == &status_attr) {
        write_status(ocb);
    } else {
        ocb->at = br.head;  // a reader sees what happens from now on
        ocb->next = br.readers;
        br.readers = ocb;
    }
    return ocb;
}

static void ocb_free(struct bridge_ocb *ocb) {
    for (struct bridge_ocb **p = &br.readers; *p != NULL; p = &(*p)->next) {
        if (*p != ocb) continue;
        *p = ocb->next;
        break;
    }
    free(ocb);
}

static void attach_path(dispatch_t *dpp, const char *path, mode_t mode, iofunc_attr_t *attr,
                        const resmgr_connect_funcs_t *connect_funcs, const resmgr_io_funcs_t *io_funcs) {
    static iofunc_funcs_t ocb_funcs = {.nfuncs = _IOFUNC_NFUNCS, .ocb_calloc = ocb_calloc, .ocb_free = ocb_free};
    static iofunc_mount_t mount;
    iofunc_mount_init(&mount, sizeof mount);
    mount.funcs = &ocb_funcs;
    iofunc_attr_init(attr, S_IFCHR | mode, NULL, NULL);
    attr->mount = &mount;

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    if (resmgr_attach(dpp, &rattr, path, _FTYPE_ANY, 0, connect_funcs, io_funcs, attr) == -1) die(path);
}

static void attach_devices(dispatch_t *dpp) {
    static resmgr_connect_funcs_t can_connect, status_connect;
    static resmgr_io_funcs_t can_io, status_io;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &can_connect, _RESMGR_IO_NFUNCS, &can_io);
    can_io.read = on_can_read;
    can_io.write = on_can_write;
    can_io.lseek = on_can_lseek;
    can_io.notify = on_can_notify;
    can_io.unblock = on_can_unblock;
    can_io.close_ocb = on_can_close;
    attach_path(dpp, CAN_PATH, 0666, &can_attr, &can_connect, &can_io);

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &status_connect, _RESMGR_IO_NFUNCS, &status_io);
    status_connect.open = on_status_open;
    status_io.read = on_status_read;
    attach_path(dpp, STATUS_PATH, 0444, &status_attr, &status_connect, &status_io);
}

static int open_socket(const char *host, int port) {
    struct sockaddr_in gw;
    memset(&gw, 0, sizeof gw);
    gw.sin_family = AF_INET;
    gw.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &gw.sin_addr) != 1) {
        fprintf(stderr, "chaka_bridge: bad IPv4 address %s\n", host);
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
    if (access(CAN_PATH, F_OK) == 0) {
        fprintf(stderr, "chaka_bridge: %s already exists, another bridge is running\n", CAN_PATH);
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    br.sock = open_socket(argv[1], port);

    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) die("dispatch_create");
    attach_devices(dpp);
    if (select_attach(dpp, NULL, br.sock, SELECT_FLAG_READ | SELECT_FLAG_REARM, on_socket, NULL) == -1)
        die("select_attach");

    const int coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL);
    if (coid == -1) die("message_connect");
    const int code = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, on_hello, NULL);
    if (code == -1) die("pulse_attach");
    struct sigevent event;
    SIGEV_PULSE_INIT(&event, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    timer_t hello;
    const struct itimerspec every = {.it_value = {.tv_nsec = 1}, .it_interval = {.tv_nsec = HELLO_MS * 1000000L}};
    if (timer_create(CLOCK_MONOTONIC, &event, &hello) == -1) die("timer_create");
    if (timer_settime(hello, 0, &every, NULL) == -1) die("timer_settime");

    printf("chaka_bridge: gateway %s:%d, frames on %s\n", argv[1], port, CAN_PATH);
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) die("dispatch_context_alloc");
    for (;;) {
        dispatch_context_t *next = dispatch_block(ctp);
        if (next == NULL) {
            if (errno == EINTR) continue;
            die("dispatch_block");
        }
        ctp = next;
        dispatch_handler(ctp);
    }
}
