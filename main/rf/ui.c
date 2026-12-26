/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ui.h"
#include <stdio.h>
#include <string.h>

static void clear_peaks(rf_ui_t *u) {
    memset(u->peak, RF_UNKNOWN, sizeof(u->peak));
}

static void clear_history(rf_ui_t *u) {
    clear_peaks(u);
    u->break_pending = u->waiting_frame = false;
    u->head = u->count = 0;
    u->series++;
    u->pending_valid = false;
    u->pending_flags = 0;
    u->peak_db = -1;
    u->probe = false;
    rf_blank(&u->frame, rf_view_center(u), rf_view_span(u), u->now);
    u->dirty = RF_REDRAW_FULL;
}

void rf_notice(rf_ui_t *u, const char *text) {
    snprintf(u->notice, sizeof(u->notice), "%s", text);
    u->notice_until = u->now + 1100;
    u->dirty = RF_REDRAW_FULL;
}

static void saved_later(rf_ui_t *u) {
    u->cfg_changed = u->now;
    u->saved_pending = true;
}

static void set_page(rf_ui_t *u, rf_page_t page) {
    if (rf_stop_page(u->page) && !rf_stop_page(page)) {
        u->acquisition_id++;
        if (u->mode != RF_PLAY && u->count && !u->paused) u->break_pending = true;
    }
    u->page = page;
    u->next_info = u->now + 500;
    u->dirty = RF_REDRAW_FULL;
}

static void sd_op(rf_ui_t *u, rf_sd_op_t op) {
    u->request = op;
    u->storage_id++;
    u->sd = RF_SD_BUSY;
    u->dirty = RF_REDRAW_FULL;
}

static void rewind_play(rf_ui_t *u) {
    u->play_ms = 0;
    u->shifted = false;
    u->ended = u->paused = false;
    clear_history(u);
    sd_op(u, RF_RESTART);
}

/* Return to the live spectrum, closing any card replay. */
static void live(rf_ui_t *u) {
    bool different = u->mode == RF_PLAY;
    if (different && u->sd != RF_SD_IDLE && u->sd != RF_SD_ERROR) sd_op(u, RF_CLOSE);
    if (u->paused && !different) u->break_pending = true;
    u->paused = u->ended = u->locked = u->probe = false;
    u->mode = RF_SPECTRUM;
    set_page(u, RF_MAIN);
    if (different) {
        u->acquisition_id++;
        clear_history(u);
    }
}

void rf_ui_init(rf_ui_t *u, const rf_config_t *c, rf_row_t *rows, unsigned capacity, rf_run_t run) {
    memset(u, 0, sizeof(*u));
    u->cfg = *c;
    u->rows = rows;
    u->capacity = rows ? capacity : 0;
    u->diag.low_memory = u->capacity < RF_HIST_ROWS;
    u->run = run;
    u->mode = RF_SPECTRUM;
    u->speed = 1;
    clear_history(u);
}

const rf_row_t *rf_row(const rf_ui_t *u, unsigned age) {
    if (age >= u->count) return NULL;
    unsigned j = u->head >= age ? u->head - age : u->head + u->capacity - age;
    return &u->rows[j];
}

static void add_row(rf_ui_t *u, uint32_t ms, const uint8_t *level, uint8_t flags) {
    if (!u->capacity) return;
    if (++u->head == u->capacity) u->head = 0;
    if (u->count < u->capacity) ++u->count;
    rf_row_t *r = u->rows + u->head;
    r->ms = ms;
    r->flags = flags;
    if (level)
        memcpy(r->level, level, RF_BINS);
    else
        memset(r->level, RF_UNKNOWN, RF_BINS);
    u->row_serial++;
    u->last_row_ms = ms;
}

/* Waterfall decimation retains brief peaks and invalid rows.
 * The spectrum above it still follows each independent source frame. */
static void accumulate(rf_ui_t *u, const rf_frame_t *f) {
    if (!(f->flags & RF_VALID) || (f->flags & RF_BREAK) || f->lost) {
        if (u->pending_valid) add_row(u, u->frame.ms, u->pending, u->pending_flags);
        if (u->count) add_row(u, f->ms, NULL, 0);
        u->pending_valid = false;
        if (!(f->flags & RF_VALID)) {
            if (!u->count) add_row(u, f->ms, NULL, 0);
            return;
        }
    }
    if (!u->pending_valid) {
        memset(u->pending, RF_UNKNOWN, sizeof(u->pending));
        u->pending_valid = true;
        u->pending_flags = 0;
    }
    u->pending_flags |= f->flags;
    for (unsigned i = 0; i < RF_BINS; ++i) {
        if (f->power[i] == RF_UNKNOWN) continue;
        uint8_t rel = f->power[i] > f->floor ? f->power[i] - f->floor : 0;
        if (u->pending[i] == RF_UNKNOWN || rel > u->pending[i]) u->pending[i] = rel;
        if (!(f->flags & RF_CLIP) && (u->peak[i] == RF_UNKNOWN || rel > u->peak[i])) u->peak[i] = rel;
    }
    static const unsigned minimum[] = {0, 100, 250};
    if (!u->count || f->ms - u->last_row_ms >= minimum[u->cfg.speed] || (f->flags & RF_BREAK)) {
        add_row(u, f->ms, u->pending, u->pending_flags);
        u->pending_valid = false;
    }
}

void rf_ingest(rf_ui_t *u, rf_frame_t *f) {
    if (!rf_ticking(u) || f->span_id >= RF_SPANS) return;
    if (u->count && (f->center_khz != u->frame.center_khz || f->span_id != u->frame.span_id ||
                     ((f->flags ^ u->frame.flags) & (RF_SIM | RF_MEAN))))
        clear_history(u);
    if (u->break_pending) {
        f->flags |= RF_BREAK;
        u->break_pending = false;
    }
    if (u->waiting_frame) {
        u->waiting_frame = false;
        u->dirty = RF_REDRAW_FULL;
    }
    accumulate(u, f);
    u->frame = *f;
    u->peak_bin = 0;
    u->peak_db = rf_peak(f, &u->peak_bin);
    u->last_live_ms = u->now;
    u->diag.lines++;
    if (u->page == RF_MAIN && u->dirty == RF_REDRAW_NONE) u->dirty = RF_REDRAW_LINE;
}

void rf_tick(rf_ui_t *u, uint32_t now) {
    uint32_t dt = now - u->now;
    u->now = now;
    if (u->pressed && !rf_before(now, u->button_until)) {
        u->pressed = KEY_NONE;
        u->dirty = RF_REDRAW_FULL;
    }
    if (*u->notice && !rf_before(now, u->notice_until)) {
        *u->notice = 0;
        u->dirty = RF_REDRAW_FULL;
    }
    if ((u->page == RF_INFO || u->page == RF_INFO2) && !rf_before(now, u->next_info)) {
        u->dirty = RF_REDRAW_FULL;
        u->next_info = now + 500;
    }
    if (!rf_ticking(u) || u->mode != RF_PLAY || u->sd != RF_SD_READING) return;
    /* Use half-millisecond ticks at half speed, including odd scheduling steps. */
    if (!u->speed) {
        unsigned odd = dt + (unsigned)u->shifted;
        u->play_ms += odd / 2;
        u->shifted = (odd & 1) != 0;
    } else
        u->play_ms += dt * u->speed;
    /* During a long hole in a file, keep the previous history but never
     * imply that its final value is still being measured. */
    if (!u->waiting_frame && u->play_ms > u->frame.ms && u->play_ms - u->frame.ms > 250) {
        u->waiting_frame = true;
        u->break_pending = true;
        u->probe = false;
        u->dirty = RF_REDRAW_FULL;
    }
}

void rf_sd_event(rf_ui_t *u, rf_sd_status_t status, unsigned file) {
    u->sd = status;
    u->file_id = file;
    if (status == RF_SD_ERROR) {
        u->diag.sd_errors++;
        if (u->mode == RF_PLAY) live(u);
        rf_notice(u, "SD error. Check card.");
        u->notice_until = u->now + 2600;
    } else if (status == RF_SD_END && u->mode == RF_PLAY) {
        u->ended = u->paused = true;
        rf_notice(u, u->cfg.hide ? "End. Tap Start." : "End. Tap Rewind.");
    } else if (status == RF_SD_READING) {
        u->play_ms = 0;
        u->ended = u->paused = false;
        clear_history(u);
    } else if (status == RF_SD_WRITING)
        rf_notice(u, "Recording started");
    u->dirty = RF_REDRAW_FULL;
}

static void pause_toggle(rf_ui_t *u) {
    if (u->ended) {
        rewind_play(u);
        return;
    }
    u->paused = !u->paused;
    u->probe = false;
    u->acquisition_id++;
    if (!u->paused && u->mode != RF_PLAY && u->run != RF_SIMULATOR) u->break_pending = true;
    rf_notice(u, u->paused ? "Frozen" : "Resumed");
}

static void retune(rf_ui_t *u) {
    clear_history(u);
    u->acquisition_id++;
    u->paused = u->ended = false;
    saved_later(u);
}

static void adjust_ref(rf_ui_t *u, int delta) {
    int ref = u->cfg.ref_db + delta;
    if (ref < RF_MIN_REF || ref > RF_MAX_REF) {
        rf_notice(u, ref < RF_MIN_REF ? "Lowest level +4 dB" : "Highest level +60 dB");
        return;
    }
    u->cfg.ref_db = ref;
    saved_later(u);
    rf_notice(u, "");
    if (ref > (int)rf_range(u)) {
        snprintf(u->notice, sizeof(u->notice), "Level +%u dB above scale", u->cfg.ref_db);
    } else {
        snprintf(u->notice, sizeof(u->notice), "Yellow line +%u dB", u->cfg.ref_db);
        u->notice_until = u->now + 800;
    }
}

static void change_light(rf_ui_t *u) {
    u->cfg.brightness = (u->cfg.brightness + 1) % 5;
    saved_later(u);
    rf_notice(u, "");
    snprintf(u->notice, sizeof(u->notice), "Light %u/5", u->cfg.brightness + 1);
}

void rf_press(rf_ui_t *u, rf_key_t key) {
    if (key == KEY_NONE) return;
    if (u->locked) {
        rf_notice(u, "Locked. Hold BOOT 1 s.");
        return;
    }
    u->accepted++;
    u->button_until = u->now + 350;
    u->pressed_page = u->page;
    u->led_until = u->now + 125;
    u->pressed = key;
    u->dirty = RF_REDRAW_FULL;
    *u->notice = 0;
    rf_config_t *c = &u->cfg;
    uint32_t *center = &c->center_khz;
    uint8_t *span = &c->span_id;
    switch (key) {
    case KEY_PROBE: {
        if (u->waiting_frame) {
            rf_notice(u, "No measurement");
            return;
        }
        /* Inspect the touched column, snapping to a nearby peak within
         * four display pixels. Use the actual history row when present. */
        int age = u->button_y - (int)rf_hist_top(u);
        const rf_row_t *row = age >= 0 ? rf_row(u, (unsigned)age) : NULL;
        if (age >= 0 && !row) {
            rf_notice(u, "No data here yet");
            return;
        }
        if (!u->paused) pause_toggle(u);
        *u->notice = 0;
        u->probe = true;
        u->probe_row = row ? age : -1;
        const uint8_t *v = row ? row->level : u->frame.power;
        int w = (int)rf_width(u);
        int target = u->button_x * RF_BINS / w;
        int best = target;
        for (int d = 1; d <= 4; d++) {
            for (int x = u->button_x - d; x <= u->button_x + d; x += 2 * d) {
                if (x < 0 || x >= w) continue;
                int i = x * RF_BINS / w;
                if (v[i] != RF_UNKNOWN && (v[best] == RF_UNKNOWN || v[i] > v[best])) best = i;
            }
        }
        u->probe_bin = (unsigned)best;
        return;
    }
    case KEY_MENU: set_page(u, RF_MENU); return;
    case KEY_BACK:
        if (u->page == RF_PATTERN || u->page == RF_CAL)
            set_page(u, RF_PANEL);
        else if (u->page == RF_DEFAULTS || u->page == RF_PANEL)
            set_page(u, RF_SYSTEM);
        else if (u->page == RF_SYSTEM)
            set_page(u, RF_SETTINGS);
        else
            set_page(u, RF_MAIN);
        return;
    case KEY_HOME: live(u); return;
    case KEY_SETTINGS: set_page(u, RF_SETTINGS); return;
    case KEY_SYSTEM: set_page(u, RF_SYSTEM); return;
    case KEY_TUNE:
        if (u->mode == RF_PLAY) {
            rf_notice(u, "Recorded span is fixed");
            return;
        }
        set_page(u, RF_TUNE);
        return;
    case KEY_PLOT: set_page(u, RF_PLOT); return;
    case KEY_FREEZE: pause_toggle(u); return;
    case KEY_LIGHT: change_light(u); return;
    case KEY_SCALE:
        c->scale = (c->scale + 1) % 3;
        rf_notice(u, "");
        snprintf(u->notice, sizeof(u->notice),
                 c->ref_db > rf_range(u) ? "%u dB scale. Level above" : "Top of scale +%u dB", rf_range(u));
        u->notice_until = u->now + 900;
        break;
    case KEY_DOWN: adjust_ref(u, -2); return;
    case KEY_UP: adjust_ref(u, 2); return;
    case KEY_LOCK:
        u->locked = true;
        set_page(u, RF_MAIN);
        rf_notice(u, "Hold BOOT 1 s to unlock.");
        return;
    case KEY_ORIENT: c->orientation = (c->orientation + 1) % 4; break;
    case KEY_HOLD:
        c->hold = !c->hold;
        clear_peaks(u);
        break;
    case KEY_AVG:
        if (u->mode == RF_PLAY || rf_is_demo(u)) {
            rf_notice(u, "Live acquisition only");
            return;
        }
        c->average = !c->average;
        retune(u);
        return;
    case KEY_CLEAR:
        clear_peaks(u);
        rf_notice(u, "Peaks cleared");
        return;
    case KEY_SPEED: c->speed = (c->speed + 1) % 3; break;
    case KEY_OVERLAY: c->overlay = (c->overlay + 1) % 4; break;
    case KEY_HIDE:
        c->hide = !c->hide;
        u->probe = false; /* the selected row may move or leave the screen */
        break;
    case KEY_DAY: c->palette = (c->palette + 1) % 3; break;
    case KEY_PANEL: set_page(u, RF_PANEL); return;
    case KEY_INVERT: c->invert = !c->invert; break;
    case KEY_BGR: c->bgr = !c->bgr; break;
    case KEY_MIRROR: c->mirror = !c->mirror; break;
    case KEY_CAL:
        u->cal_index = 0;
        set_page(u, RF_CAL);
        return;
    case KEY_PATTERN: set_page(u, RF_PATTERN); return;
    case KEY_DEFAULTS: set_page(u, RF_DEFAULTS); return;
    case KEY_RESET:
        rf_defaults(c);
        live(u);
        retune(u);
        rf_notice(u, "Defaults restored");
        break;
    case KEY_INFO: set_page(u, RF_INFO); return;
    case KEY_INFO2: set_page(u, u->page == RF_INFO ? RF_INFO2 : RF_INFO); return;
    case KEY_FREQ_MINUS:
    case KEY_FREQ_PLUS: {
        int step = rf_spans[*span].step_khz;
        int khz = (int)*center + (key == KEY_FREQ_PLUS ? step : -step);
        uint32_t next = khz<(int)RF_MIN_KHZ ? RF_MIN_KHZ : khz>(int) RF_MAX_KHZ ? RF_MAX_KHZ : (unsigned)khz;
        if (next == *center) {
            rf_notice(u, "Frequency limit");
            return;
        }
        *center = next;
        retune(u);
        return;
    }
    case KEY_SPAN_MINUS:
        if (*span < RF_SPANS - 1) {
            ++*span;
            retune(u);
        } else
            rf_notice(u, "Narrowest span");
        return;
    case KEY_SPAN_PLUS:
        if (*span) {
            --*span;
            retune(u);
        } else
            rf_notice(u, "Widest span");
        return;
    case KEY_1:
    case KEY_6:
    case KEY_11:
    case KEY_WHOLE:
        *center = key == KEY_1 ? 2412000u : key == KEY_6 ? 2437000u : key == KEY_11 ? 2462000u : 2440000u;
        *span = key == KEY_WHOLE ? 0 : 3;
        retune(u);
        set_page(u, RF_MAIN);
        return;
    case KEY_REWIND: rewind_play(u); return;
    case KEY_PLAY_SPEED: u->speed = (u->speed + 1) % 3; return;
    case KEY_FILES: set_page(u, RF_FILES); return;
    case KEY_RECORD:
        if (u->sd == RF_SD_BUSY) return;
        if (u->sd == RF_SD_WRITING) {
            sd_op(u, RF_CLOSE);
            rf_notice(u, "Closing recording");
        } else if (u->mode == RF_PLAY || u->paused) {
            rf_notice(u, "Resume live view first");
            return;
        } else
            sd_op(u, RF_WRITE);
        set_page(u, RF_MAIN);
        return;
    case KEY_FILE:
    case KEY_PREV_FILE:
    case KEY_NEXT_FILE:
        if (u->sd == RF_SD_WRITING || u->sd == RF_SD_BUSY) {
            rf_notice(u, "SD busy");
            return;
        }
        if (u->mode != RF_PLAY) {
            u->acquisition_id++;
            u->mode = RF_PLAY;
        }
        u->paused = u->ended = u->locked = false;
        u->play_ms = 0;
        clear_history(u);
        sd_op(u, key == KEY_PREV_FILE ? RF_PREVIOUS : key == KEY_NEXT_FILE ? RF_NEXT : RF_READ);
        set_page(u, RF_MAIN);
        return;
    default: return;
    }
    saved_later(u);
}

void rf_tap(rf_ui_t *u, int x, int y) {
    if (x < 0 || y < 0 || (unsigned)x >= rf_width(u) || (unsigned)y >= rf_height(u)) return;
    u->button_x = x;
    u->button_y = y;
    if (u->page == RF_PATTERN) {
        rf_press(u, KEY_BACK);
        return;
    }
    rf_button_t b[16];
    unsigned count = rf_buttons(u, b);
    for (unsigned i = 0; i < count; i++) {
        if (x >= b[i].x && x < b[i].x + b[i].w && y >= b[i].y && y < b[i].y + b[i].h &&
            b[i].key != KEY_NONE) {
            rf_press(u, b[i].key);
            return;
        }
    }
    if (u->page == RF_MAIN) {
        if (y >= RF_HEADER) rf_press(u, KEY_PROBE);
    } else if (u->page == RF_INFO || u->page == RF_INFO2)
        rf_press(u, KEY_INFO2);
    else if (u->page != RF_CAL)
        rf_notice(u, "Tap a button");
}

void rf_raw_point(rf_ui_t *u, int a, int b) {
    if (u->page == RF_CAL) {
        if (a < 0 || b < 0 || a > 4095 || b > 4095) return;
        u->raw[u->cal_index][0] = (int16_t)a;
        u->raw[u->cal_index++][1] = (int16_t)b;
        u->accepted++;
        u->led_until = u->now + 80;
        u->dirty = RF_REDRAW_FULL;
        if (u->cal_index == 4) {
            if (rf_calibrate(&u->cfg.touch, u->cfg.orientation, u->raw)) {
                saved_later(u);
                rf_notice(u, "Touch calibrated");
            } else
                rf_notice(u, "Rejected. Old mapping kept.");
            u->cal_index = 0;
            set_page(u, RF_PANEL);
        }
        return;
    }
    int x, y;
    if (rf_touch_map(&u->cfg.touch, u->cfg.orientation, a, b, &x, &y)) rf_tap(u, x, y);
}

void rf_boot_button(rf_ui_t *u, uint32_t held_ms) {
    if (held_ms < 35) return;
    if (u->locked) {
        if (held_ms >= 900) {
            u->locked = false;
            rf_notice(u, "Unlocked");
        } else
            pause_toggle(u);
        return;
    }
    if (u->page == RF_CAL || u->page == RF_PATTERN) {
        set_page(u, RF_MAIN);
        return;
    }
    if (held_ms >= 5000) {
        rf_press(u, KEY_CAL);
        return;
    }
    if (held_ms >= 2600) {
        change_light(u);
        return;
    }
    if (held_ms >= 800) {
        live(u);
        rf_notice(u, "Live view");
        return;
    }
    if (u->page != RF_MAIN)
        rf_press(u, KEY_BACK);
    else
        rf_press(u, KEY_FREEZE);
}
