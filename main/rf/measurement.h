/* SPDX-License-Identifier: GPL-3.0-or-later
 * Fixed size, orientation-independent spectrum frames. No packet or ID fields. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define RF_BINS        256
#define RF_SPANS       8
#define RF_UNKNOWN     255u
#define RF_NO_COVERAGE 65535u
#define RF_MIN_KHZ     2400000u
#define RF_MAX_KHZ     2483500u

enum {
    RF_VALID = 1u,
    RF_CLIP = 2u,
    RF_PARTIAL = 4u,
    RF_SIM = 8u,
    RF_MEAN = 16u,
    RF_AGC = 32u,
    RF_BREAK = 64u
};

typedef struct {
    uint16_t nfft, step_khz;
    uint8_t span, rate_code, msps, filter;
} rf_span_t;
extern const rf_span_t rf_spans[RF_SPANS];

typedef struct {
    uint32_t ms, center_khz, interval_us;
    uint32_t captured, analyzed;
    uint16_t cap_bp, fft_bp, failures, lost;
    uint8_t span_id, floor, flags, mark, gain_min, gain_max;
    uint8_t power[RF_BINS]; /* 0.5 dB codes, 255 means no measurement */
} rf_frame_t;

uint16_t rf_coverage(uint32_t pairs, uint32_t interval_us, uint8_t msps);
int rf_in_band(unsigned x, unsigned span_id);
int rf_peak(const rf_frame_t *frame, unsigned *index);
unsigned rf_frequency_khz(const rf_frame_t *frame, unsigned index);
int rf_floor(const uint8_t *power, unsigned span_id, int previous_q4);
void rf_blank(rf_frame_t *f, uint32_t center, unsigned span_id, uint32_t ms);
