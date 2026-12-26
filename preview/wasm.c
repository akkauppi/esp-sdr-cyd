/* SPDX-License-Identifier: GPL-3.0-or-later
 * Browser adapters only. State transitions, record validation, layout, fonts,
 * palette and pixel output are the device implementation. The browser has
 * no receiver: the live view shows one labelled synthetic scene. */
#include "display.h"
#include "stream.h"
#include "synthetic.h"
#include <string.h>
#define API(name) __attribute__((export_name(#name)))
#define MAX_ROWS  12000
static rf_ui_t u;
static rf_scene_t scene;
static rf_row_t rows[RF_HIST_ROWS];
static uint16_t screen[320 * 240];
static uint8_t settings[RF_CONFIG_SIZE], file[MAX_ROWS][RF_RECORD_SIZE], input[MAX_ROWS][RF_RECORD_SIZE];
static uint32_t count, pos, base, recorded_id, next_ms;
static bool fail_card;
static char label[80];
static rf_button_t bounds[16];

static void init(const rf_config_t *cfg, bool low) {
    rf_ui_init(&u, cfg, rows, low ? 10 : RF_HIST_ROWS, RF_SIMULATOR);
    if (low) rf_notice(&u, "Low memory. Short history.");
    rf_tick(&u, 0);
}
API(start) void start(int saved) {
    rf_config_t c;
    bool ok = rf_config_decode(&c, settings, saved ? sizeof(settings) : 0);
    init(&c, false);
    if (saved && !ok) {
        u.diag.nvs_bad = true;
        rf_notice(&u, "Corrupt settings. Defaults.");
    }
}
API(config) uint8_t *config(void) {
    return settings;
}
API(commit) int commit(void) {
    if (!u.saved_pending || u.now - u.cfg_changed < RF_SAVE_AFTER_MS) return 0;
    rf_config_encode(&u.cfg, settings);
    u.saved_pending = false;
    return RF_CONFIG_SIZE;
}
API(status) unsigned status(int index) {
    switch (index) {
    case 0: return rf_width(&u);
    case 1: return u.mode;
    case 2: return u.page;
    case 3: return u.cfg.ref_db;
    case 4: return rf_range(&u);
    case 5: return u.paused;
    case 6: return u.accepted;
    case 7: return u.sd;
    case 8: return u.probe;
    case 9: return u.cfg.brightness;
    case 10: return u.locked;
    case 11: return u.row_serial;
    case 12: return u.cfg.orientation;
    case 13: return u.diag.nvs_bad;
    case 14: return u.diag.low_memory;
    case 15: return fail_card;
    case 16: return rf_is_demo(&u);
    case 17: return rf_view_center(&u);
    case 18: return u.cfg.invert;
    case 19: return u.cfg.mirror;
    case 20: return u.speed;
    case 21: return u.cfg.bgr;
    case 22: return u.cfg.hide;
    default: return 0;
    }
}
/* Feed the synthetic scene at the instrument's own 50 ms cadence. */
static void simulate(void) {
    if (u.mode != RF_SPECTRUM || !rf_ticking(&u)) {
        next_ms = u.now;
        return;
    }
    if (u.now - next_ms > 6 * RF_SIM_STEP_MS) next_ms = u.now - RF_SIM_STEP_MS;
    while (!rf_before(u.now, next_ms + RF_SIM_STEP_MS)) {
        next_ms += RF_SIM_STEP_MS;
        rf_frame_t f;
        rf_synthetic(&f, next_ms, rf_view_center(&u), rf_view_span(&u));
        f.ms = next_ms;
        rf_ingest(&u, &f);
    }
}
static void card(void) {
    if (u.request) {
        rf_sd_op_t op = u.request;
        u.request = RF_NO_SD_OP;
        if (op == RF_CLOSE)
            rf_sd_event(&u, RF_SD_IDLE, 1);
        else if (fail_card)
            rf_sd_event(&u, RF_SD_ERROR, 0);
        else if (op == RF_WRITE) {
            count = 0;
            recorded_id = u.diag.lines;
            rf_sd_event(&u, RF_SD_WRITING, 1);
        } else if (count) {
            pos = 0;
            rf_sd_event(&u, RF_SD_READING, 1);
        } else
            rf_sd_event(&u, RF_SD_ERROR, 0);
    }
    if (u.sd == RF_SD_WRITING && u.diag.lines != recorded_id) {
        if (count >= MAX_ROWS) {
            rf_sd_event(&u, RF_SD_ERROR, 1);
            return;
        }
        recorded_id = u.diag.lines;
        rf_frame_t f = u.frame;
        if (!count) base = f.ms;
        f.ms -= base;
        rf_record_encode(&f, file[count++]);
    }
    if (u.sd == RF_SD_READING && rf_ticking(&u)) {
        if (pos >= count) {
            rf_sd_event(&u, RF_SD_END, 1);
            return;
        }
        for (int j = 0; j < 6 && pos < count; j++) {
            rf_frame_t frame;
            if (!rf_record_decode(&frame, file[pos], RF_RECORD_SIZE)) {
                rf_sd_event(&u, RF_SD_ERROR, 1);
                return;
            }
            if (frame.ms > u.play_ms) break;
            rf_ingest(&u, &frame);
            pos++;
        }
    }
}
API(file_in) uint8_t *file_in(void) {
    return input[0];
}
API(file_limit) unsigned file_limit(void) {
    return sizeof(input);
}
API(file_out) uint8_t *file_out(void) {
    return file[0];
}
API(file_size) unsigned file_size(void) {
    return count * RF_RECORD_SIZE;
}
API(load_file) int load_file(unsigned bytes) {
    if (!bytes || bytes % RF_RECORD_SIZE || bytes > sizeof(file) || u.sd == RF_SD_WRITING || fail_card)
        return 0;
    rf_reader_t stream = {0};
    rf_frame_t f;
    for (unsigned j = 0; j < bytes / RF_RECORD_SIZE; j++)
        if (!rf_stream_decode(&stream, &f, input[j], RF_RECORD_SIZE)) return 0;
    memcpy(file, input, bytes);
    count = bytes / RF_RECORD_SIZE;
    rf_press(&u, KEY_FILE);
    card();
    return 1;
}
API(tick) void tick(unsigned dt) {
    /* Keep a browser recording complete when a repaint arrives late. */
    while (u.sd == RF_SD_WRITING && dt > RF_SIM_STEP_MS) {
        rf_tick(&u, u.now + RF_SIM_STEP_MS);
        simulate();
        card();
        dt -= RF_SIM_STEP_MS;
    }
    rf_tick(&u, u.now + dt);
    simulate();
    card();
}
API(pixels) uint16_t *pixels(void) {
    if (!u.dirty) return NULL;
    rf_prepare(&scene, &u);
    rf_draw_strip(&scene, screen, 0, scene.h);
    u.dirty = RF_REDRAW_NONE;
    return screen;
}
API(tap) void tap(int x, int y) {
    if (u.page == RF_CAL) {
        int a, b;
        switch (u.cfg.orientation) {
        case 0:
            a = x;
            b = y;
            break;
        case 1:
            a = y;
            b = 239 - x;
            break;
        case 2:
            a = 319 - x;
            b = 239 - y;
            break;
        default:
            a = 319 - y;
            b = x;
            break;
        }
        rf_raw_point(&u, 341 + b * 3528 / 239, 194 + a * 3448 / 319);
    } else
        rf_tap(&u, x, y);
    card();
}
API(boot) void boot(unsigned ms) {
    rf_boot_button(&u, ms);
    card();
}
API(fault) void fault(int id) {
    if (id == 1) {
        fail_card = !fail_card;
        if (fail_card)
            rf_sd_event(&u, RF_SD_ERROR, 0);
        else
            rf_sd_event(&u, RF_SD_IDLE, 0);
    } else if (id == 2) {
        rf_config_encode(&u.cfg, settings);
        settings[12] ^= 1;
        start(1);
    } else if (id == 3) {
        rf_config_t c = u.cfg;
        init(&c, !u.diag.low_memory);
    } else {
        fail_card = false;
        rf_config_t c;
        rf_defaults(&c);
        init(&c, false);
    }
}
API(targets) unsigned targets(void) {
    return rf_buttons(&u, bounds);
}
API(geometry) int geometry(unsigned n, int part) {
    if (n >= 16) return 0;
    rf_button_t b = bounds[n];
    return part == 0 ? b.x : part == 1 ? b.y : part == 2 ? b.w : part == 3 ? b.h : (int)b.key;
}
API(caption) const char *caption(unsigned n) {
    if (n >= 16) return "";
    rf_label(&u, bounds[n].key, label, sizeof(label));
    return label;
}
API(hint) const char *hint(void) {
    return u.notice;
}
