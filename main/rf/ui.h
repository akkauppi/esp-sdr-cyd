/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "codec.h"

#define RF_VERSION       "0.10.0"
#define RF_HEIGHT_MAX    320
#define RF_HIST_ROWS     144
#define RF_SAVE_AFTER_MS 5000
#define RF_TOOLBAR       46
#define RF_HEADER        42
#define RF_SECONDARY     40

typedef enum {
    RF_MAIN,
    RF_MENU,
    RF_TUNE,
    RF_PLOT,
    RF_SETTINGS,
    RF_SYSTEM,
    RF_FILES,
    RF_INFO,
    RF_INFO2,
    RF_CAL,
    RF_PATTERN,
    RF_DEFAULTS,
    RF_PANEL
} rf_page_t;
typedef enum {
    KEY_NONE,
    KEY_PROBE,
    KEY_BACK,
    KEY_HOME,
    KEY_MENU,
    KEY_FREEZE,
    KEY_SCALE,
    KEY_DOWN,
    KEY_UP,
    KEY_LIGHT,
    KEY_SETTINGS,
    KEY_PLOT,
    KEY_TUNE,
    KEY_LOCK,
    KEY_HOLD,
    KEY_AVG,
    KEY_SPEED,
    KEY_OVERLAY,
    KEY_CLEAR,
    KEY_DAY,
    KEY_ORIENT,
    KEY_SYSTEM,
    KEY_PANEL,
    KEY_INVERT,
    KEY_BGR,
    KEY_MIRROR,
    KEY_CAL,
    KEY_PATTERN,
    KEY_DEFAULTS,
    KEY_RESET,
    KEY_INFO,
    KEY_INFO2,
    KEY_FREQ_MINUS,
    KEY_FREQ_PLUS,
    KEY_SPAN_MINUS,
    KEY_SPAN_PLUS,
    KEY_1,
    KEY_6,
    KEY_11,
    KEY_WHOLE,
    KEY_REWIND,
    KEY_PLAY_SPEED,
    KEY_FILES,
    KEY_RECORD,
    KEY_FILE,
    KEY_PREV_FILE,
    KEY_NEXT_FILE,
    KEY_HIDE
} rf_key_t;
typedef enum { RF_NO_SD_OP, RF_WRITE, RF_READ, RF_PREVIOUS, RF_NEXT, RF_RESTART, RF_CLOSE } rf_sd_op_t;
typedef enum { RF_SD_IDLE, RF_SD_BUSY, RF_SD_WRITING, RF_SD_READING, RF_SD_END, RF_SD_ERROR } rf_sd_status_t;
typedef enum { RF_NORMAL, RF_SIMULATOR } rf_run_t;
typedef enum { RF_REDRAW_NONE = 0, RF_REDRAW_LINE = 1, RF_REDRAW_FULL = 2 } rf_dirty_t;
typedef struct {
    uint32_t ms;
    uint8_t level[RF_BINS], flags;
} rf_row_t;
typedef struct {
    uint32_t heap, low, largest, stack, sd_stack;
    uint32_t render_us, poll_us, response_us, ready_ms, uptime_ms;
    uint32_t fft_s, fps10, rows10, redraw10, failures, drops, lcd_faults, sd_errors, lines;
    uint32_t reset, capture_us, process_us, max_response_us;
    uint32_t shown, live_frames, clips, rail_pairs, long_frames, max_interval_us;
    uint32_t largest_gap_ms, late_taps;
    bool scroll, nvs_bad, touch_bad, low_memory, rx_bad;
} rf_diag_t;
typedef struct {
    int x, y, w, h;
    rf_key_t key;
} rf_button_t;

typedef struct {
    rf_config_t cfg;
    rf_diag_t diag;
    rf_frame_t frame;
    rf_row_t *rows;
    unsigned capacity, count, head;
    uint8_t peak[RF_BINS], pending[RF_BINS];
    uint8_t pending_flags;
    bool pending_valid;
    uint32_t last_row_ms, row_serial, series, acquisition_id;
    int peak_db;
    unsigned peak_bin;
    rf_page_t page;
    enum rf_mode mode;
    rf_run_t run;
    rf_sd_status_t sd;
    rf_sd_op_t request;
    uint16_t file_id;
    rf_page_t pressed_page;
    uint32_t now, play_ms;
    uint32_t cfg_changed, button_until, notice_until, led_until, last_live_ms;
    uint32_t next_info, accepted, storage_id;
    uint8_t speed, cal_index;
    int16_t raw[4][2];
    int button_x, button_y;
    int probe_row;
    unsigned probe_bin;
    bool probe;
    rf_key_t pressed;
    rf_dirty_t dirty;
    bool paused, locked, saved_pending, break_pending;
    bool shifted, ended, waiting_frame;
    char notice[64];
} rf_ui_t;

static inline bool rf_before(uint32_t now, uint32_t deadline) {
    return (int32_t)(deadline - now) > 0;
}
static inline unsigned rf_view_center(const rf_ui_t *u) {
    return u->mode == RF_PLAY ? u->frame.center_khz : u->cfg.center_khz;
}
static inline unsigned rf_view_span(const rf_ui_t *u) {
    return u->mode == RF_PLAY ? u->frame.span_id : u->cfg.span_id;
}
static inline unsigned rf_width(const rf_ui_t *u) {
    return u->cfg.orientation & 1 ? 240u : 320u;
}
static inline int rf_header_end(const rf_ui_t *u) {
    return rf_width(u) == 320 ? 176 : 106;
}
static inline unsigned rf_height(const rf_ui_t *u) {
    return u->cfg.orientation & 1 ? 320u : 240u;
}
static inline unsigned rf_range(const rf_ui_t *u) {
    return 20u + 20u * u->cfg.scale;
}
static inline unsigned rf_hist_top(const rf_ui_t *u) {
    if (rf_width(u) == 320) return 129u;
    /* Without buttons the plot also grows, so the history stays within its stored rows. */
    return u->cfg.hide ? 320u - RF_HIST_ROWS : 161u;
}
static inline unsigned rf_hist_end(const rf_ui_t *u) {
    if (u->cfg.hide) return rf_height(u);
    return rf_height(u) - RF_TOOLBAR - (u->mode == RF_SPECTRUM ? 0 : RF_SECONDARY);
}
static inline bool rf_stop_page(rf_page_t p) {
    return p == RF_PATTERN || p == RF_CAL;
}
static inline bool rf_ticking(const rf_ui_t *u) {
    return !u->paused && !rf_stop_page(u->page);
}
/* Synthetic rows: the browser preview, or a file written by it. */
static inline bool rf_is_demo(const rf_ui_t *u) {
    return u->mode == RF_PLAY ? (u->frame.flags & RF_SIM) != 0 : u->run == RF_SIMULATOR;
}

void rf_ui_init(rf_ui_t *u, const rf_config_t *config, rf_row_t *rows, unsigned capacity, rf_run_t run);
void rf_tick(rf_ui_t *u, uint32_t now_ms);
void rf_ingest(rf_ui_t *u, rf_frame_t *frame);
const rf_row_t *rf_row(const rf_ui_t *u, unsigned age);
void rf_press(rf_ui_t *u, rf_key_t key);
void rf_tap(rf_ui_t *u, int x, int y);
void rf_boot_button(rf_ui_t *u, uint32_t held_ms);
void rf_raw_point(rf_ui_t *u, int a, int b);
void rf_sd_event(rf_ui_t *u, rf_sd_status_t status, unsigned file);
void rf_notice(rf_ui_t *u, const char *text);
unsigned rf_buttons(const rf_ui_t *u, rf_button_t out[16]);
void rf_label(const rf_ui_t *u, rf_key_t key, char *label, unsigned size);
