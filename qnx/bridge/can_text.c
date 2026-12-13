// can_text.c: formats and parses the text lines of /dev/chaka/can (see can_text.h).
// The parser is strict: a line that is not exactly one valid frame is refused, never guessed.
#include "can_text.h"

#include <stdio.h>
#include <string.h>

size_t can_text_format(const can_frame_t *f, char *out) {
    int n = snprintf(out, CAN_TEXT_MAX, f->extended ? "%08X#" : "%03X#", (unsigned)f->id);
    if (f->remote) n += snprintf(out + n, CAN_TEXT_MAX - (size_t)n, "R%u", f->dlc);
    else for (int i = 0; i < f->dlc && i < 8; i++) n += snprintf(out + n, CAN_TEXT_MAX - (size_t)n, "%02X", f->data[i]);
    out[n++] = '\n';
    out[n] = 0;
    return (size_t)n;
}

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool can_text_parse(const char *line, size_t len, can_frame_t *out) {
    if (len > 0 && line[len - 1] == '\r') len--;
    const char *mark = memchr(line, '#', len);
    if (mark == NULL) return false;
    const size_t digits = (size_t)(mark - line);
    if (digits != 3 && digits != 8) return false;

    can_frame_t f;
    memset(&f, 0, sizeof f);
    f.extended = digits == 8;
    for (size_t i = 0; i < digits; i++) {
        const int v = hex(line[i]);
        if (v < 0) return false;
        f.id = f.id << 4 | (uint32_t)v;
    }
    if (f.id > (f.extended ? 0x1FFFFFFFu : 0x7FFu)) return false;

    const char *p = mark + 1;
    const size_t rest = len - digits - 1;
    if (rest > 0 && p[0] == 'R') {
        if (rest > 2 || (rest == 2 && (p[1] < '0' || p[1] > '8'))) return false;
        f.remote = true;
        f.dlc = rest == 2 ? (uint8_t)(p[1] - '0') : 0;
    } else {
        if (rest > 16 || rest % 2 != 0) return false;
        for (size_t i = 0; i < rest; i += 2) {
            const int hi = hex(p[i]), lo = hex(p[i + 1]);
            if (hi < 0 || lo < 0) return false;
            f.data[f.dlc++] = (uint8_t)(hi << 4 | lo);
        }
    }
    *out = f;
    return true;
}
