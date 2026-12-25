/* SPDX-License-Identifier: GPL-3.0-or-later
 * Span choices and percentile tracker adapted from andrewsharmon's CYD display. */
#include "measurement.h"
#include <string.h>

/* N, step (kHz), displayed MHz, ESP-SDR clock selector, MS/s, approximate filter MHz */
const rf_span_t rf_spans[RF_SPANS] = {{1024, 5000, 80, 0, 80, 67}, {1024, 5000, 60, 0, 80, 62},
                                      {1024, 2000, 40, 1, 40, 40}, {2048, 1000, 20, 1, 40, 24},
                                      {1024, 1000, 16, 6, 16, 14}, {2048, 500, 10, 6, 16, 12},
                                      {2048, 250, 5, 6, 16, 12},   {2048, 100, 2, 6, 16, 12}};

uint16_t rf_coverage(uint32_t pairs, uint32_t interval_us, uint8_t msps) {
    if (!interval_us || !msps) return RF_NO_COVERAGE;
    uint64_t all = (uint64_t)interval_us * msps;
    if (pairs > all) return RF_NO_COVERAGE;
    return (uint16_t)(((uint64_t)pairs * 10000 + all / 2) / all);
}

int rf_in_band(unsigned x, unsigned span_id) {
    const rf_span_t *s = &rf_spans[span_id];
    unsigned d = 2 * x + 1;
    return (d >= RF_BINS ? d - RF_BINS : RF_BINS - d) * s->span <= RF_BINS * s->filter;
}

unsigned rf_frequency_khz(const rf_frame_t *f, unsigned index) {
    unsigned width = (unsigned)rf_spans[f->span_id].span * 1000;
    return f->center_khz - width / 2 + ((2 * index + 1) * width + RF_BINS) / (RF_BINS * 2);
}

int rf_peak(const rf_frame_t *f, unsigned *index) {
    if (!(f->flags & RF_VALID) || f->floor == RF_UNKNOWN) return -1;
    int best = -1;
    for (unsigned x = 0; x < RF_BINS; ++x) {
        if (f->power[x] == RF_UNKNOWN || !rf_in_band(x, f->span_id)) continue;
        if (f->power[x] > best) {
            best = f->power[x];
            if (index) *index = x;
        }
    }
    if (best < 0) return -1;
    return best > f->floor ? (best - f->floor + 1) / 2 : 0;
}

int rf_floor(const uint8_t *power, unsigned span_id, int previous_q4) {
    uint16_t hist[256] = {0};
    unsigned count = 0;
    for (unsigned i = 0; i < RF_BINS; ++i) {
        if (power[i] == RF_UNKNOWN || !rf_in_band(i, span_id)) continue;
        hist[power[i]]++;
        count++;
    }
    if (!count) return -1;
    unsigned sum = 0, k = 0;
    while (k < 254 && (sum += hist[k]) < (count + 4) / 5) ++k;
    int level = (int)k * 16;
    return previous_q4 < 0 ? level : previous_q4 + (level - previous_q4) / 3;
}

void rf_blank(rf_frame_t *f, uint32_t center, unsigned span_id, uint32_t ms) {
    *f = (rf_frame_t){.ms = ms,
                      .center_khz = center,
                      .span_id = (uint8_t)span_id,
                      .floor = RF_UNKNOWN,
                      .gain_min = RF_UNKNOWN,
                      .gain_max = RF_UNKNOWN,
                      .cap_bp = RF_NO_COVERAGE,
                      .fft_bp = RF_NO_COVERAGE};
    memset(f->power, RF_UNKNOWN, sizeof(f->power));
}
