/* SPDX-License-Identifier: GPL-3.0-or-later
 * Latch one press after two stable reads. A sustained press or a finger
 * sliding onto a neighbouring control must never become a second command. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef struct {
    uint32_t first_us, last_down_us;
    int a, b;
    bool candidate, latched;
} rf_contact_t;

static inline bool rf_contact(rf_contact_t *c, uint32_t now_us, bool down, int a, int b) {
    if (!down) {
        c->candidate = false;
        if (now_us - c->last_down_us >= 35000) c->latched = false;
        return false;
    }
    c->last_down_us = now_us;
    if (c->latched) return false;
    if (c->candidate && (abs(a - c->a) > 150 || abs(b - c->b) > 150 || now_us - c->first_us > 110000)) {
        /* Let the main loop make progress even with a persistently wet panel. */
        c->candidate = false;
        return false;
    }
    if (!c->candidate) {
        c->candidate = true;
        c->first_us = now_us;
        c->a = a;
        c->b = b;
        return false;
    }
    if (now_us - c->first_us < 5500) return false;
    c->candidate = false;
    c->latched = true;
    c->a = (a + c->a) / 2;
    c->b = (b + c->b) / 2;
    return true;
}
