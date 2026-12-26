/* SPDX-License-Identifier: GPL-3.0-or-later
 * One source of truth for both touch hit boxes and displayed controls. */
#include "ui.h"
#include <stdio.h>
#include <string.h>

static void grid(rf_button_t *b, const rf_key_t *keys, int w, int y, int h, int cols, int rows) {
    for (int j = 0; j < rows; j++)
        for (int i = 0; i < cols; i++) {
            int x0 = w * i / cols, y0 = h * j / rows;
            int n = j * cols + i;
            b[n] = (rf_button_t){x0, y + y0, w * (i + 1) / cols - x0, h * (j + 1) / rows - y0, keys[n]};
        }
}

unsigned rf_buttons(const rf_ui_t *u, rf_button_t b[16]) {
    static const rf_key_t bottom[] = {KEY_MENU, KEY_FREEZE, KEY_SCALE, KEY_DOWN, KEY_UP};
    static const rf_key_t player[] = {KEY_REWIND, KEY_PLAY_SPEED, KEY_HOME};
    static const struct {
        rf_key_t keys[8];
        int rows;
    } grids[] = {
        [RF_MENU] = {{KEY_HOME, KEY_TUNE, KEY_PLOT, KEY_FILES, KEY_SETTINGS, KEY_LOCK}, 3},
        [RF_TUNE] = {{KEY_FREQ_MINUS, KEY_FREQ_PLUS, KEY_SPAN_MINUS, KEY_SPAN_PLUS, KEY_1, KEY_6, KEY_11,
                      KEY_WHOLE},
                     4},
        [RF_PLOT] = {{KEY_HOLD, KEY_CLEAR, KEY_AVG, KEY_SPEED, KEY_OVERLAY, KEY_DAY, KEY_SCALE, KEY_INFO}, 4},
        [RF_SETTINGS] = {{KEY_LIGHT, KEY_DAY, KEY_ORIENT, KEY_SYSTEM}, 2},
        [RF_SYSTEM] = {{KEY_PANEL, KEY_CAL, KEY_INFO, KEY_DEFAULTS}, 2},
        [RF_FILES] = {{KEY_RECORD, KEY_FILE, KEY_PREV_FILE, KEY_NEXT_FILE}, 2},
        [RF_PANEL] = {{KEY_ORIENT, KEY_INVERT, KEY_BGR, KEY_MIRROR, KEY_PATTERN, KEY_CAL}, 3}};
    int w = (int)rf_width(u), h = (int)rf_height(u);
    if (u->page == RF_CAL || u->page == RF_PATTERN) return 0;
    if (u->page == RF_MAIN) {
        /* Hiding leaves this key in place, plus a way to resume after a tap on a peak. */
        rf_button_t hide = {w - 104, 0, 62, RF_HEADER, KEY_HIDE};
        if (u->cfg.hide) {
            b[0] = hide;
            b[1] = (rf_button_t){w - 42, 0, 42, RF_HEADER, KEY_FREEZE};
            return u->paused ? 2 : 1;
        }
        b[0] = (rf_button_t){w - 42, 0, 42, RF_HEADER, KEY_LIGHT};
        grid(b + 1, bottom, w, h - RF_TOOLBAR, RF_TOOLBAR, 5, 1);
        b[6] = hide;
        if (u->mode == RF_SPECTRUM) return 7;
        grid(b + 7, player, w, h - RF_TOOLBAR - RF_SECONDARY, RF_SECONDARY, 3, 1);
        return 10;
    }
    b[0] = (rf_button_t){0, 0, 76, RF_HEADER, KEY_BACK};
    /* The menu already has a large Spectrum key. Keep brightness in its
     * familiar top-right corner and avoid two different home targets. */
    b[1] = (rf_button_t){w - 72, 0, 72, RF_HEADER, u->page == RF_MENU ? KEY_LIGHT : KEY_HOME};
    if (u->page == RF_INFO || u->page == RF_INFO2) {
        b[2] = (rf_button_t){0, h - RF_TOOLBAR, w, RF_TOOLBAR, KEY_INFO2};
        return 3;
    }
    if (u->page == RF_DEFAULTS) {
        b[2] = (rf_button_t){0, h - RF_TOOLBAR, w / 2, RF_TOOLBAR, KEY_BACK};
        b[3] = (rf_button_t){w / 2, h - RF_TOOLBAR, w / 2, RF_TOOLBAR, KEY_RESET};
        return 4;
    }
    if (u->page >= sizeof(grids) / sizeof(*grids) || !grids[u->page].rows) return 2;
    int rows = grids[u->page].rows;
    int y = RF_HEADER;
    if (u->page == RF_FILES) y += 50;
    grid(b + 2, grids[u->page].keys, w, y, h - y, 2, rows);
    return 2 + rows * 2;
}

#define TXT(t)                                                                                               \
    do {                                                                                                     \
        snprintf(label, size, "%s", t);                                                                      \
        return;                                                                                              \
    } while (0)
#define FMT(...)                                                                                             \
    do {                                                                                                     \
        snprintf(label, size, __VA_ARGS__);                                                                  \
        return;                                                                                              \
    } while (0)
void rf_label(const rf_ui_t *u, rf_key_t key, char *label, unsigned size) {
    const rf_config_t *c = &u->cfg;
    const char *on = "On", *off = "Off";
    bool small = rf_width(u) == 240;
    switch (key) {
    case KEY_MENU: TXT("Menu");
    case KEY_BACK: TXT("Back");
    case KEY_HOME: TXT(u->page == RF_MAIN ? "Live" : "Spectrum");
    case KEY_FREEZE: TXT(u->ended ? "Start" : u->paused ? (small || c->hide ? "Run" : "Resume") : "Freeze");
    case KEY_SCALE: FMT("Scale\n%u dB", rf_range(u));
    case KEY_DOWN: TXT("Level -");
    case KEY_UP: TXT("Level +");
    case KEY_LIGHT: FMT("Light\n%u/5", c->brightness + 1);
    case KEY_SETTINGS: TXT("Settings");
    case KEY_HIDE: FMT("Buttons\n%s", c->hide ? "Show" : "Hide");
    case KEY_PLOT: TXT("View options");
    case KEY_TUNE: TXT("Frequency");
    case KEY_LOCK: TXT("Lock");
    case KEY_HOLD: FMT("Peak hold\n%s", c->hold ? on : off);
    case KEY_CLEAR: TXT("Clear peaks");
    case KEY_AVG: FMT("Detector\n%s", c->average ? "Mean" : "Peak");
    case KEY_SPEED: FMT("Waterfall\n%s", c->speed == 0 ? "Fast" : c->speed == 1 ? "Medium" : "Slow");
    case KEY_OVERLAY:
        FMT("Guides\n%s", c->overlay == RF_NONE   ? off
                           : c->overlay == RF_WIFI ? "Wi-Fi"
                           : c->overlay == RF_BLE  ? "BT LE"
                                                   : "40 MHz clock");
    case KEY_DAY: FMT("Palette\n%s", c->palette == RF_DAY ? "Day" : c->palette == RF_NIGHT ? "Night" : "Grey");
    case KEY_ORIENT: FMT("Rotation\n%s %u", c->orientation & 1 ? "Tall" : "Wide", 1 + c->orientation / 2);
    case KEY_SYSTEM: TXT("Device");
    case KEY_PANEL: TXT("Panel");
    case KEY_INVERT: FMT("Inversion\n%s", c->invert ? on : off);
    case KEY_BGR: TXT(c->bgr ? "BGR" : "RGB");
    case KEY_MIRROR: FMT("Mirror\n%s", c->mirror ? on : off);
    case KEY_CAL: TXT("Calibrate");
    case KEY_PATTERN: TXT("Test pattern");
    case KEY_DEFAULTS: TXT("Defaults");
    case KEY_RESET: TXT("Reset");
    case KEY_INFO: TXT("Diagnostics");
    case KEY_INFO2: TXT(u->page == RF_INFO ? "Device 2/2" : "Metrics 1/2");
    case KEY_FREQ_MINUS:
    case KEY_FREQ_PLUS:
        FMT("Centre %s\n%u.%02u MHz", key == KEY_FREQ_MINUS ? "-" : "+", rf_view_center(u) / 1000,
            rf_view_center(u) / 10 % 100);
    case KEY_SPAN_MINUS:
    case KEY_SPAN_PLUS: FMT("Span %s\n%u MHz", key == KEY_SPAN_MINUS ? "-" : "+", rf_spans[rf_view_span(u)].span);
    case KEY_1: TXT("2412 MHz");
    case KEY_6: TXT("2437 MHz");
    case KEY_11: TXT("2462 MHz");
    case KEY_WHOLE: TXT("Full span");
    case KEY_REWIND: TXT("Rewind");
    case KEY_PLAY_SPEED: TXT(u->speed == 0 ? "0.5x" : u->speed == 1 ? "1x" : "2x");
    case KEY_FILES: TXT("Recording");
    case KEY_RECORD: TXT(u->sd == RF_SD_WRITING ? "Stop" : "Record SD");
    case KEY_FILE: TXT("Play SD");
    case KEY_PREV_FILE: TXT("Previous");
    case KEY_NEXT_FILE: TXT("Next");
    default: TXT("");
    }
}
