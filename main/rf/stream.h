/* SPDX-License-Identifier: GPL-3.0-or-later
 * Small streaming helpers used by the firmware and host tests. */
#pragma once
#include "codec.h"
#include <strings.h>

typedef struct {
    uint32_t last;
    bool started, sim;
} rf_reader_t;

static inline bool rf_stream_decode(rf_reader_t *r, rf_frame_t *f, const uint8_t *bytes, size_t n) {
    if (!rf_record_decode(f, bytes, n)) return false;
    bool sim = (f->flags & RF_SIM) != 0;
    if (r->started ? (sim != r->sim || f->ms <= r->last) : f->ms != 0) return false;
    r->started = true;
    r->last = f->ms;
    r->sim = sim;
    return true;
}

/* Numbered short names only. Do not retain, log or open unrelated files. */
static inline unsigned rf_file_number(const char *s) {
    if (strncasecmp(s, "RF", 2)) return 0;
    unsigned n = 0;
    for (unsigned i = 2; i < 6; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        n = n * 10 + (unsigned)(s[i] - '0');
    }
    return strcasecmp(s + 6, ".RFS") ? 0 : n;
}
typedef struct {
    unsigned first, last, prev, next;
} rf_file_list_t;
static inline void rf_consider_file(rf_file_list_t *list, unsigned current, unsigned n) {
    if (!n || n > 9999) return;
    if (!list->first || n < list->first) list->first = n;
    if (n > list->last) list->last = n;
    if (n < current && n > list->prev) list->prev = n;
    if (n > current && (!list->next || n < list->next)) list->next = n;
}
