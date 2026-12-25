/* SPDX-License-Identifier: GPL-3.0-or-later
 * Adapted from main/targets/esp32/cyd_ui.c at 2d32152 by andrewsharmon.
 * The caller supplies ESP-SDR's existing FFT workspace and IQ10 snapshots. */
#include "dsp.h"
#include "spectrum_fft.h"
#include "spectrum_math.h"
#include <math.h>
#include <string.h>

unsigned rf_snapshot_size(unsigned span_id) {
    unsigned n = rf_spans[span_id].nfft;
    return (RF_SNAPSHOT_LIMIT / n) * n;
}

static void clear_batch(rf_dsp_t *d) {
    memset(d->power, 0, d->n * sizeof(float));
    d->transforms = d->pairs = d->errors = d->rail_pairs = 0;
    d->gain_min = 255;
    d->gain_max = 0;
    d->clipped = false;
}

void rf_dsp_reset(rf_dsp_t *d, unsigned span_id, bool mean) {
    d->mean = mean;
    d->floor_q4 = -1;
    d->dc = (spectrum_dc_t){0};
    d->rotating = 0;
    unsigned n = rf_spans[span_id].nfft;
    if (d->n != n) {
        d->n = n;
        for (unsigned j = 0; j < n; ++j)
            d->window[j] = (int16_t)lrintf(16383.5f * (1 - cosf(6.28318530718f * j / n)));
    }
    clear_batch(d);
}

static inline int32_t signed10(uint32_t w) {
    return (int32_t)((w & 1023u) ^ 512u) - 512;
}

static void no_poll(void *arg) {
    (void)arg;
}

static void transform(rf_dsp_t *d, const uint32_t *words) {
    unsigned n = d->n;
    for (unsigned j = 0; j < n; ++j) {
        uint32_t word = words[j];
        int32_t i = signed10(word), q = signed10(word >> 10);
        if (i == -512 || i == 511 || q == -512 || q == 511) {
            d->clipped = true;
            d->rail_pairs++;
        }
        uint8_t gain = (uint8_t)(word >> 20);
        if (gain < d->gain_min) d->gain_min = gain;
        if (gain > d->gain_max) d->gain_max = gain;
        d->fft[2 * j] = spectrum_sat16((i * d->window[j]) >> 9);
        d->fft[2 * j + 1] = spectrum_sat16((q * d->window[j]) >> 9);
    }
    spectrum_fft_poll(d->fft, n, d->twiddles, no_poll, NULL);
    spectrum_dc_apply(&d->dc, d->fft, n);
    for (unsigned k = 0; k < n; ++k) {
        uint32_t p = spectrum_complex_power(d->fft[2 * k], d->fft[2 * k + 1]);
        if (d->mean) {
            d->power[k] += (float)p;
        } else {
            /* The shared workspace is a float/uint32 union. Copy the representation
             * so both the native optimiser and Xtensa see alias-safe stores. */
            uint32_t previous;
            memcpy(&previous, d->power + k, sizeof(previous));
            if (p > previous) memcpy(d->power + k, &p, sizeof(p));
        }
    }
    ++d->transforms;
}

void rf_dsp_add(rf_dsp_t *d, const uint32_t *words, unsigned count) {
    unsigned n = d->n;
    if (!words || !n || count < n || count > RF_SNAPSHOT_LIMIT || count % n) {
        ++d->errors;
        return;
    }
    unsigned blocks = count / n;
    uint32_t energy[RF_SNAPSHOT_LIMIT / 1024u] = {0};
    bool varying = false;
    for (unsigned b = 0; b < blocks; b++) {
        uint32_t e = 0;
        for (unsigned j = b * n; j < (b + 1) * n; j += 4) {
            int32_t i = signed10(words[j]), q = signed10(words[j] >> 10);
            e += (uint32_t)(i * i + q * q);
            varying |= ((words[j] ^ words[0]) & 0xfffffu) != 0;
        }
        energy[b] = e;
    }
    /* A periodic input can have a constant decimated sequence. Check all
     * pairs before rejecting the entire capture as a stuck converter. */
    if (!varying) {
        for (unsigned j = 1; j < count && !varying; ++j) varying = ((words[j] ^ words[0]) & 0xfffffu) != 0;
        if (!varying) {
            ++d->errors;
            return;
        }
    }
    d->pairs += count;
    if (d->mean) {
        for (unsigned b = 0; b < blocks; ++b) transform(d, words + b * n);
        return;
    }
    unsigned selected = 0;
    for (unsigned k = 0; k < 3 && k < blocks; ++k) {
        unsigned best = blocks;
        for (unsigned b = 0; b < blocks; b++) {
            if (!(selected & (1u << b)) && (best == blocks || energy[b] > energy[best])) best = b;
        }
        selected |= 1u << best;
    }
    d->rotating = (d->rotating + 1) % blocks;
    selected |= 1u << d->rotating;
    for (unsigned b = 0; b < blocks; ++b)
        if (selected & (1u << b)) transform(d, words + b * n);
}

static unsigned reverse_bits(unsigned k, unsigned n) {
    unsigned r = 0;
    for (; n > 1; n >>= 1, k >>= 1) r = (r << 1) | (k & 1);
    return r;
}

void rf_dsp_finish(rf_dsp_t *d, rf_frame_t *f, unsigned span_id, uint32_t center, uint32_t ms,
                   uint32_t interval_us) {
    rf_blank(f, center, span_id, ms);
    const rf_span_t *s = &rf_spans[span_id];
    unsigned n = s->nfft, shown = n * s->span / s->msps, first = (n - shown) / 2;
    f->interval_us = interval_us;
    f->captured = d->pairs;
    f->analyzed = d->transforms * d->n;
    f->cap_bp = rf_coverage(f->captured, interval_us, s->msps);
    f->fft_bp = rf_coverage(f->analyzed, interval_us, s->msps);
    f->failures = d->errors > 65535 ? 65535 : (uint16_t)d->errors;
    f->flags = RF_AGC | (d->mean ? RF_MEAN : 0) | (d->errors ? RF_PARTIAL : 0);
    if (!d->transforms || n != d->n || f->cap_bp == RF_NO_COVERAGE) {
        clear_batch(d);
        return;
    }
    f->gain_min = d->gain_min;
    f->gain_max = d->gain_max;
    for (unsigned x = 0; x < RF_BINS; ++x) {
        unsigned begin = first + x * shown / RF_BINS;
        unsigned end = first + (x + 1) * shown / RF_BINS;
        int value = -1;
        for (unsigned j = begin; j < end; j++) {
            if (j + 1 >= n / 2 && j <= n / 2 + 1) continue;
            unsigned slot = reverse_bits((n / 2 - j) & (n - 1), n);
            int code;
            if (d->mean)
                code = spectrum_mean_power_code(d->power[slot] / (float)d->transforms);
            else {
                uint32_t v;
                memcpy(&v, d->power + slot, sizeof(v));
                code = spectrum_power_code(v);
            }
            if (code > value) value = code;
        }
        /* Never interpolate the centre-bin blind spot into a peak. */
        if (value >= 0) f->power[x] = value < 255 ? (uint8_t)value : 254;
    }
    int floor = rf_floor(f->power, span_id, d->floor_q4);
    if (floor >= 0) {
        f->floor = (uint8_t)(floor >> 4);
        f->flags |= RF_VALID;
        if (!d->clipped) d->floor_q4 = floor;
    }
    if (d->clipped) f->flags |= RF_CLIP;
    clear_batch(d);
}
