// can_text.h: one CAN frame as one line of text, the language of /dev/chaka/can. Same spelling as `cansend`:
//   120#2C01F4010300 -> 11-bit id 0x120 with 6 bytes; 18FF50E5#01 -> 29-bit id (8 digits); 120#R4 -> remote frame.
// Pure C, no QNX API. A program that uses the bridge only needs this file and can_text.c.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAN_TEXT_MAX 32u  // longest line is 26 characters, newline included

typedef struct {
    uint32_t id;  // 11 or 29 bits
    bool extended;
    bool remote;
    uint8_t dlc;  // 0..8
    uint8_t data[8];
} can_frame_t;

// Writes the frame and a newline into out (at least CAN_TEXT_MAX bytes); returns the length, no terminator counted.
size_t can_text_format(const can_frame_t *f, char *out);

// Reads one line without its newline (a trailing \r is accepted). False, with out untouched, if anything is off.
bool can_text_parse(const char *line, size_t len, can_frame_t *out);

#ifdef __cplusplus
}
#endif
