/* SPDX-License-Identifier: GPL-3.0-or-later
 * Deterministic synthetic spectrum for the browser preview and host tests.
 * Not part of the firmware. Rows carry RF_SIM and are labelled as simulated. */
#pragma once
#include "measurement.h"

#define RF_SIM_PERIOD_MS 16000
#define RF_SIM_STEP_MS   50

static inline uint32_t rf_sim_scramble(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

static inline int rf_sim_band(int freq, int at, int half, int roll, int level) {
    int delta = freq > at ? freq - at : at - freq;
    if (delta <= half) return level;
    if (delta >= half + roll) return 0;
    return level * (half + roll - delta) / roll;
}

/* A wide burst, a narrow carrier and a hopping signal over a noise floor.
 * The same time always produces the same row. Positions are in kHz, so a
 * span change zooms in on the same scene. */
static inline void rf_synthetic(rf_frame_t *f, uint32_t ms, uint32_t center_khz, unsigned span_id) {
    unsigned t = (ms % RF_SIM_PERIOD_MS) / RF_SIM_STEP_MS;
    rf_blank(f, center_khz, span_id, t * RF_SIM_STEP_MS);
    f->interval_us = RF_SIM_STEP_MS * 1000;
    f->flags = RF_SIM | RF_VALID;
    int hop = 2405000 + 2000 * (int)(rf_sim_scramble(t / 4 + 19) % 37);
    for (unsigned i = 0; i < RF_BINS; i++) {
        int freq = (int)rf_frequency_khz(f, i);
        uint32_t seed = rf_sim_scramble(i + t * 271 + 7);
        int level = 0;
        if (t % 70 < 57) level = rf_sim_band(freq, 2437000, 7700, 2200, 46 + (int)(seed % 10));
        if (t % 13 < 9) {
            int v = rf_sim_band(freq, 2441500, 340, 580, 76);
            if (v > level) level = v;
        }
        if (t % 4 < 3) {
            int v = rf_sim_band(freq, hop, 410, 600, 64);
            if (v > level) level = v;
        }
        f->power[i] = (uint8_t)(41 + (int)((seed >> 8) % 11) + level);
    }
    f->floor = (uint8_t)(rf_floor(f->power, span_id, -1) >> 4);
}
