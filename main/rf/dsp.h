/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "measurement.h"
#include "spectrum_dc.h"

#define RF_MAX_N          2048
#define RF_SNAPSHOT_LIMIT 16380u

typedef struct {
    int16_t *fft, *window, *twiddles;
    float *power;
    spectrum_dc_t dc;
    unsigned n, rotating, transforms, pairs, errors, rail_pairs;
    uint8_t gain_min, gain_max;
    int floor_q4;
    bool mean, clipped;
} rf_dsp_t;

unsigned rf_snapshot_size(unsigned span_id);
void rf_dsp_reset(rf_dsp_t *dsp, unsigned span_id, bool mean);
void rf_dsp_add(rf_dsp_t *dsp, const uint32_t *words, unsigned count);
void rf_dsp_finish(rf_dsp_t *dsp, rf_frame_t *frame, unsigned span_id, uint32_t center_khz, uint32_t ms,
                   uint32_t interval_us);
