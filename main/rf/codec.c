/* SPDX-License-Identifier: GPL-3.0-or-later
 * Explicit little-endian records, independent of compiler padding. */
#include "codec.h"
#include <stdlib.h>
#include <string.h>

static void put16(uint8_t *p, uint16_t x) {
    p[0] = x;
    p[1] = x >> 8;
}
static void put32(uint8_t *p, uint32_t x) {
    put16(p, x);
    put16(p + 2, x >> 16);
}
static uint16_t get16(const uint8_t *p) {
    return p[0] | p[1] << 8;
}
static uint32_t get32(const uint8_t *p) {
    return get16(p) | ((uint32_t)get16(p + 2) << 16);
}

uint32_t rf_crc32(const void *src, size_t n) {
    const uint8_t *p = src;
    uint32_t crc = 0xffffffffu;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xedb88320u);
    }
    return ~crc;
}

void rf_record_encode(const rf_frame_t *f, uint8_t *p) {
    const rf_span_t *s = &rf_spans[f->span_id];
    memcpy(p, "RFS1", 4);
    put32(p + 4, f->ms);
    put32(p + 8, f->center_khz);
    put32(p + 12, f->interval_us);
    put32(p + 16, f->captured);
    put32(p + 20, f->analyzed);
    put16(p + 24, s->nfft);
    p[26] = s->span;
    p[27] = s->msps;
    p[28] = s->filter;
    p[29] = f->floor;
    p[30] = f->flags;
    p[31] = f->mark;
    put16(p + 32, f->cap_bp);
    put16(p + 34, f->fft_bp);
    p[36] = f->gain_min;
    p[37] = f->gain_max;
    put16(p + 38, f->failures);
    put16(p + 40, f->lost);
    put16(p + 42, RF_BINS);
    memcpy(p + 44, f->power, RF_BINS);
    put32(p + RF_RECORD_SIZE - 4, rf_crc32(p, RF_RECORD_SIZE - 4));
}

bool rf_record_decode(rf_frame_t *out, const uint8_t *p, size_t n) {
    if (!p || n != RF_RECORD_SIZE || memcmp(p, "RFS1", 4) || get32(p + n - 4) != rf_crc32(p, n - 4) ||
        get16(p + 42) != RF_BINS)
        return false;
    unsigned span = 0;
    while (span < RF_SPANS && rf_spans[span].span != p[26]) ++span;
    if (span == RF_SPANS) return false;
    const rf_span_t *s = &rf_spans[span];
    rf_frame_t f = {.ms = get32(p + 4),
                    .center_khz = get32(p + 8),
                    .interval_us = get32(p + 12),
                    .captured = get32(p + 16),
                    .analyzed = get32(p + 20),
                    .span_id = (uint8_t)span,
                    .floor = p[29],
                    .flags = p[30],
                    .mark = p[31],
                    .cap_bp = get16(p + 32),
                    .fft_bp = get16(p + 34),
                    .gain_min = p[36],
                    .gain_max = p[37],
                    .failures = get16(p + 38),
                    .lost = get16(p + 40)};
    if (s->nfft != get16(p + 24) || s->msps != p[27] || s->filter != p[28] || f.center_khz < RF_MIN_KHZ ||
        f.center_khz > RF_MAX_KHZ || f.mark > 2 || (f.flags & 128u) || f.analyzed > f.captured ||
        f.analyzed % s->nfft || !f.interval_us || f.ms > 0x7fffffffu)
        return false;
    if (f.flags & RF_SIM) {
        if (f.cap_bp != RF_NO_COVERAGE || f.fft_bp != RF_NO_COVERAGE || f.captured || f.analyzed)
            return false;
    } else if (f.cap_bp != rf_coverage(f.captured, f.interval_us, s->msps) ||
               f.fft_bp != rf_coverage(f.analyzed, f.interval_us, s->msps) ||
               ((f.flags & RF_VALID) &&
                (!f.analyzed || f.gain_min > f.gain_max || f.cap_bp == RF_NO_COVERAGE)))
        return false;
    memcpy(f.power, p + 44, RF_BINS);
    bool has_data = false;
    for (unsigned i = 0; i < RF_BINS; i++) has_data |= f.power[i] != RF_UNKNOWN;
    if (has_data != !!(f.flags & RF_VALID) || has_data != (f.floor != RF_UNKNOWN)) return false;
    *out = f;
    return true;
}

void rf_defaults(rf_config_t *cfg) {
    *cfg = (rf_config_t){.center_khz = 2440000,
                         .brightness = 3,
                         .scale = 1,
                         .ref_db = 16,
                         .bgr = 1,
                         .touch = {.x0 = 194, .x1 = 3642, .y0 = 341, .y1 = 3869, .swap = 1}};
}

static bool touch_valid(const rf_touch_t *t) {
    return t->swap < 2 && abs(t->x1 - t->x0) >= 1500 && abs(t->y1 - t->y0) >= 1500 && t->x0 >= -700 &&
           t->x1 >= -700 && t->y0 >= -700 && t->y1 >= -700 && t->x0 <= 4800 && t->x1 <= 4800 &&
           t->y0 <= 4800 && t->y1 <= 4800;
}

void rf_config_encode(const rf_config_t *c, uint8_t *p) {
    memset(p, 0, RF_CONFIG_SIZE);
    memcpy(p, "RFC1", 4);
    put32(p + 4, c->center_khz);
    put16(p + 8, c->touch.x0);
    put16(p + 10, c->touch.x1);
    put16(p + 12, c->touch.y0);
    put16(p + 14, c->touch.y1);
    /* Byte 17 and bytes 32 to 43 are reserved and written as zero. */
    const uint8_t data[] = {c->touch.swap, 0,          c->brightness, c->palette, c->orientation,
                            c->invert,     c->bgr,     c->mirror,     c->span_id, c->scale,
                            c->ref_db,     c->average, c->hold,       c->speed,   c->overlay,
                            c->hide};
    memcpy(p + 16, data, sizeof(data));
    put32(p + RF_CONFIG_SIZE - 4, rf_crc32(p, RF_CONFIG_SIZE - 4));
}

bool rf_config_decode(rf_config_t *c, const uint8_t *p, size_t n) {
    rf_defaults(c);
    if (!p || n != RF_CONFIG_SIZE || memcmp(p, "RFC1", 4) || get32(p + n - 4) != rf_crc32(p, n - 4))
        return false;
    uint32_t center = get32(p + 4);
    rf_touch_t t = {(int16_t)get16(p + 8), (int16_t)get16(p + 10), (int16_t)get16(p + 12),
                    (int16_t)get16(p + 14), p[16]};
    if (!touch_valid(&t) || center < RF_MIN_KHZ || center > RF_MAX_KHZ || p[18] > 4 ||
        p[19] > RF_MONO || p[20] > 3 || p[21] > 1 || p[22] > 1 || p[23] > 1 || p[24] >= RF_SPANS ||
        p[25] > 2 || p[26] < RF_MIN_REF || p[26] > RF_MAX_REF || p[27] > 1 || p[28] > 1 || p[29] > 2 ||
        p[30] > RF_CLOCK || p[31] > 1)
        return false;
    *c = (rf_config_t){.center_khz = center,
                       .touch = t,
                       .brightness = p[18],
                       .palette = p[19],
                       .orientation = p[20],
                       .invert = p[21],
                       .bgr = p[22],
                       .mirror = p[23],
                       .span_id = p[24],
                       .scale = p[25],
                       .ref_db = p[26],
                       .average = p[27],
                       .hold = p[28],
                       .speed = p[29],
                       .overlay = p[30],
                       .hide = p[31]};
    return true;
}

bool rf_touch_map(const rf_touch_t *t, unsigned orientation, int u, int v, int *x, int *y) {
    if (!touch_valid(t) || u < 0 || u > 4095 || v < 0 || v > 4095 || orientation > 3) return false;
    int a = ((t->swap ? v : u) - t->x0) * 319 / (t->x1 - t->x0);
    int b = ((t->swap ? u : v) - t->y0) * 239 / (t->y1 - t->y0);
    if (a < -20 || a > 339 || b < -20 || b > 259) return false;
    a = a < 0 ? 0 : a > 319 ? 319 : a;
    b = b < 0 ? 0 : b > 239 ? 239 : b;
    switch (orientation) {
    case 0:
        *x = a;
        *y = b;
        break;
    case 1:
        *x = 239 - b;
        *y = a;
        break;
    case 2:
        *x = 319 - a;
        *y = 239 - b;
        break;
    default:
        *x = b;
        *y = 319 - a;
        break;
    }
    return true;
}

static void extrapolate(int a, int b, int extent, int16_t *lo, int16_t *hi) {
    int extra = (b - a) * 24 / (extent - 1 - 48);
    *lo = (int16_t)(a - extra);
    *hi = (int16_t)(b + extra);
}

/* Four targets at (24,24), (w-25,24), (24,h-25), (w-25,h-25).
 * Convert target order back to the landscape panel before fitting. */
bool rf_calibrate(rf_touch_t *result, unsigned orientation, const int16_t raw[4][2]) {
    static const uint8_t order[4][4] = {{0, 1, 2, 3}, {1, 3, 0, 2}, {3, 2, 1, 0}, {2, 0, 3, 1}};
    if (orientation > 3) return false;
    const int16_t *a = raw[order[orientation][0]], *b = raw[order[orientation][1]];
    const int16_t *c = raw[order[orientation][2]], *d = raw[order[orientation][3]];
    int x = abs(a[1] - b[1]) > abs(a[0] - b[0]), y = 1 - x;
    rf_touch_t t = {.swap = (uint8_t)x};
    extrapolate((a[x] + c[x]) / 2, (b[x] + d[x]) / 2, 320, &t.x0, &t.x1);
    extrapolate((a[y] + b[y]) / 2, (c[y] + d[y]) / 2, 240, &t.y0, &t.y1);
    if (!touch_valid(&t)) return false;
    for (unsigned j = 0; j < 4; j++) {
        int tx, ty, expected_x = j % 2 ? ((orientation & 1) ? 215 : 295) : 24;
        int expected_y = j >= 2 ? ((orientation & 1) ? 295 : 215) : 24;
        if (!rf_touch_map(&t, orientation, raw[j][0], raw[j][1], &tx, &ty) || abs(tx - expected_x) > 18 ||
            abs(ty - expected_y) > 18)
            return false;
    }
    *result = t;
    return true;
}
