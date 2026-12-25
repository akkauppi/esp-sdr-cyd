/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "display.h"
#include "font/bitmap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

enum { SMALL, NORMAL, LARGE };
enum { RECT, LABEL, SUN };
enum { LEFT, CENTER, RIGHT };
#define C         (s->colors)
static int min2(int a, int b) {
    return a < b ? a : b;
}
static int max2(int a, int b) {
    return a > b ? a : b;
}
static uint16_t sw(uint16_t c) {
    return (c >> 8) | (c << 8);
}
static uint16_t rgb(uint32_t c) {
    return sw(((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31));
}

static void theme(rf_scene_t *s, unsigned id) {
    if (s->theme_id == id + 1) return;
    s->theme_id = (uint8_t)(id + 1);
    bool night = id == RF_NIGHT;
    C = (rf_theme_t){.bg = rgb(night ? 0x070203 : 0x06121c),
                     .surface = rgb(night ? 0x200b06 : 0x102536),
                     .key = rgb(night ? 0x35130c : 0x16344b),
                     .key2 = rgb(night ? 0x442018 : 0x204965),
                     .text = rgb(night ? 0xffbc8a : 0xf5fbff),
                     .soft = rgb(night ? 0xef9163 : 0xb6d2e6),
                     .line = rgb(night ? 0x99432c : 0x4e7389),
                     .grid = rgb(night ? 0x421f12 : 0x264456),
                     .trace = rgb(night ? 0xff9560 : 0x50f3cd),
                     .under = rgb(night ? 0x34150d : 0x06443f),
                     .accent = rgb(night ? 0xfb7f44 : 0x42ebcd),
                     .warn = rgb(night ? 0xffce88 : 0xffcb50),
                     .danger = rgb(night ? 0xed553b : 0xff755f),
                     .dark = rgb(0x040e14)};
    static const uint32_t colors[3][10] = {
        {0x04111d, 0x072043, 0x114783, 0x057ab5, 0x0cc1c6, 0x62e6a3, 0xf7de56, 0xff963c, 0xff5348, 0xfff9e6},
        {0x060001, 0x1c0505, 0x410a0a, 0x64100a, 0x851808, 0xa92d12, 0xc84819, 0xe66631, 0xec9754, 0xffcd94},
        {0x060606, 0x191919, 0x313131, 0x505050, 0x6a6a6a, 0x8a8a8a, 0xababab, 0xc5c5c5, 0xe4e4e4, 0xffffff}};
    for (unsigned i = 0; i < 128; i++) C.water[i] = rgb(colors[id][i * 9 / 127]);
}

static unsigned glyph(const char **at) {
    uint8_t c = (uint8_t)*(*at)++;
    if (c >= 32 && c < 127) return c - 32;
    if (c == 0xc3 && **at) {
        switch ((uint8_t)*(*at)++) {
        case 0x84: return 95;
        case 0x96: return 96;
        case 0xa4: return 97;
        case 0xb6: return 98;
        case 0x85: return 99;
        case 0xa5: return 100;
        }
    }
    return '?' - 32;
}

int rf_text_width(const char *t, unsigned size) {
    int n = 0;
    while (*t && *t != '\n') n += rf_font[size][glyph(&t)].advance;
    return n;
}

static void item(rf_scene_t *s, rf_item_t i) {
    if (s->used >= RF_MAX_ITEMS) {
        s->overflow = true;
        return;
    }
    s->items[s->used++] = i;
}

static void box(rf_scene_t *s, int x, int y, int w, int h, uint16_t color) {
    if (w > 0 && h > 0) item(s, (rf_item_t){.x = x, .y = y, .w = w, .h = h, .color = color, .kind = RECT});
}

static void text(rf_scene_t *s, int anchor, int baseline, unsigned size, int align, uint16_t color,
                 const char *t) {
    size_t n = strlen(t) + 1;
    if (s->length + n > sizeof(s->chars)) {
        s->overflow = true;
        return;
    }
    int w = rf_text_width(t, size), x = anchor - (align == CENTER ? w / 2 : align == RIGHT ? w : 0);
    if (x < 0 || x + w > s->w) s->overflow = true;
    int h = size == SMALL ? 13 : size == NORMAL ? 16 : 24;
    item(s, (rf_item_t){.x = x,
                        .y = baseline - h,
                        .w = w,
                        .h = h + 6,
                        .color = color,
                        .at = s->length,
                        .kind = LABEL,
                        .size = size});
    memcpy(s->chars + s->length, t, n);
    s->length += (uint16_t)n;
}

static void fmt(rf_scene_t *s, int x, int y, unsigned size, int align, uint16_t color, const char *format,
                ...) {
    char buf[86];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof(buf)) {
        s->overflow = true;
        return;
    }
    text(s, x, y, size, align, color, buf);
}

static void fit(rf_scene_t *s, int x, int y, int width, uint16_t color, const char *t) {
    unsigned size = rf_text_width(t, NORMAL) <= width ? NORMAL : SMALL;
    if (rf_text_width(t, size) > width) s->overflow = true;
    text(s, x, y, size, CENTER, color, t);
}

static void button(rf_scene_t *s, rf_button_t b) {
    const rf_ui_t *u = s->ui;
    rf_key_t k = b.key;
    bool main = u->page == RF_MAIN, hot = u->pressed_page == u->page && u->pressed == k;
    bool header = (main || (u->page == RF_MENU && k == KEY_LIGHT)) && b.y == 0;
    bool ref = main && (k == KEY_UP || k == KEY_DOWN);
    bool active = (k == KEY_FREEZE && u->paused) || (k == KEY_HOLD && u->cfg.hold) ||
                  (k == KEY_RECORD && u->sd == RF_SD_WRITING);
    uint16_t bg = hot               ? C.text
                  : active          ? C.accent
                  : ref             ? C.warn
                  : header          ? C.surface
                  : k == KEY_FREEZE ? C.key2
                                    : C.key;
    uint16_t ink = hot || active || ref ? C.dark : C.text;
    if (u->locked) {
        bg = C.surface;
        ink = C.line;
    }
    box(s, b.x + 1, b.y + 1, b.w - 2, b.h - 2, bg);
    int x = b.x + b.w / 2, y = b.y + b.h / 2;
    if (header && k == KEY_LIGHT) {
        item(s, (rf_item_t){.x = x - 12, .y = y - 12, .w = 25, .h = 25, .color = ink, .kind = SUN});
        return;
    }
    if (ref) {
        text(s, x, y - 5, SMALL, CENTER, ink, "Level");
        box(s, x - 8, y + 9, 17, 3, ink);
        if (k == KEY_UP) box(s, x - 1, y + 2, 3, 17, ink);
        return;
    }
    char label[64];
    rf_label(u, k, label, sizeof(label));
    char *value = strchr(label, '\n');
    if (value) {
        *value++ = '\0';
        if (rf_text_width(label, SMALL) > b.w - 4) s->overflow = true;
        text(s, x, y - 3, SMALL, CENTER, ink, label);
        fit(s, x, y + 14, b.w - 5, hot || active ? ink : C.accent, value);
    } else
        fit(s, x, y + 5, b.w - 5, ink, label);
}

static void buttons(rf_scene_t *s) {
    rf_button_t b[16];
    unsigned n = rf_buttons(s->ui, b);
    for (unsigned i = 0; i < n; ++i) button(s, b[i]);
}

static int db_y(const rf_scene_t *s, int code) {
    int delta = code * (s->floor_y - s->top) / (2 * (int)rf_range(s->ui));
    return max2(s->top, min2(s->bottom - 1, s->floor_y - delta));
}

static int x_for(const rf_scene_t *s, int khz) {
    const rf_frame_t *f = &s->ui->frame;
    int span = rf_spans[f->span_id].span * 1000;
    int offset = khz - (int)f->center_khz + span / 2;
    return offset < 0 || offset > span ? -1 : offset * (s->w - 1) / span;
}

static void axis(rf_scene_t *s) {
    const rf_ui_t *u = s->ui;
    const rf_frame_t *f = &u->frame;
    const rf_span_t *sp = &rf_spans[f->span_id];
    unsigned low = f->center_khz - sp->span * 500u, high = f->center_khz + sp->span * 500u;
    int y = RF_HEADER + 14;
    box(s, 0, RF_HEADER, s->w, 17, C.bg);
    if (low % 1000 == 0 && sp->span % 4 == 0) {
        int size = s->w == 320 ? NORMAL : SMALL;
        fmt(s, 4, y, size, LEFT, C.text, "%u", low / 1000);
        fmt(s, s->w / 4, y, SMALL, CENTER, C.soft, "%u", low / 1000 + sp->span / 4);
        fmt(s, s->w / 2, y, size, CENTER, C.text, "%u MHz", (unsigned)f->center_khz / 1000);
        fmt(s, 3 * s->w / 4, y, SMALL, CENTER, C.soft, "%u", high / 1000 - sp->span / 4);
        fmt(s, s->w - 4, y, size, RIGHT, C.text, "%u", high / 1000);
    } else {
        fmt(s, 4, y, SMALL, LEFT, C.text, "%u.%02u", low / 1000, low / 10 % 100);
        fmt(s, s->w / 2, y, SMALL, CENTER, C.text, "%u.%02u MHz", (unsigned)f->center_khz / 1000,
            (unsigned)f->center_khz / 10 % 100);
        fmt(s, s->w - 4, y, SMALL, RIGHT, C.text, "%u.%02u", high / 1000, high / 10 % 100);
    }
    if (!u->cfg.overlay) return;
    /* Reference allocations, never a classification. */
    const int wifi[] = {2412, 2437, 2462};
    const int ble[] = {2402, 2426, 2480};
    const int clock[] = {2400, 2440, 2480};
    const int *channel = u->cfg.overlay == RF_WIFI ? wifi : u->cfg.overlay == RF_BLE ? ble : clock;
    const char *tag = u->cfg.overlay == RF_WIFI  ? "Wi-Fi"
                      : u->cfg.overlay == RF_BLE ? "BT LE"
                                                 : "Clock";
    if (u->cfg.overlay == RF_WIFI) {
        for (int mhz = 2412; mhz <= 2472; mhz += 5) {
            int x = x_for(s, mhz * 1000);
            if (x >= 0) box(s, x, s->top, 1, 4, C.soft);
        }
    }
    for (int i = 0; i < 3; i++) {
        int x = x_for(s, channel[i] * 1000);
        if (x < 0) continue;
        box(s, x, s->top, 1, 12, C.warn);
        if (u->cfg.overlay != RF_CLOCK)
            fmt(s, max2(10, min2(s->w - 10, x)), s->top + 24, SMALL, CENTER, C.warn, "%d",
                u->cfg.overlay == RF_WIFI ? 1 + 5 * i : 37 + i);
    }
    fmt(s, s->w - 4, s->top + 12, SMALL, RIGHT, C.soft, "%s %s", tag, "guide");
}

static void graph(rf_scene_t *s) {
    const rf_ui_t *u = s->ui;
    const rf_frame_t *f = &u->frame;
    s->graph = true;
    s->top = RF_HEADER + 17;
    s->bottom = s->hist - 19;
    s->floor_y = s->bottom - 7;
    s->threshold_y = db_y(s, 2 * u->cfg.ref_db);
    for (int x = 0; x < s->w; x++) {
        unsigned i = (unsigned)x * RF_BINS / s->w;
        s->bin[x] = (uint8_t)i;
        s->in_band[x] = rf_in_band(i, f->span_id);
        s->trace_y[x] = u->waiting_frame || !(f->flags & RF_VALID) || f->power[i] == RF_UNKNOWN
                            ? -1
                            : db_y(s, (int)f->power[i] - f->floor);
        s->hold_y[x] = !u->cfg.hold || u->peak[i] == RF_UNKNOWN ? -1 : db_y(s, u->peak[i]);
    }
    axis(s);
    box(s, 0, s->top, 26, 13, C.bg);
    fmt(s, 3, s->top + 11, SMALL, LEFT, C.soft, "+%u", rf_range(u));
    box(s, 0, s->floor_y - 7, 12, 13, C.bg);
    text(s, 3, s->floor_y + 4, SMALL, LEFT, C.soft, "0");
    if (u->cfg.hold && !u->cfg.overlay) {
        text(s, s->w - 3, s->top + 11, SMALL, RIGHT, C.soft, "Peak hold");
    }
    box(s, 0, s->bottom, s->w, 19, C.surface);
    bool reliable = u->peak_db >= 0 && !(f->flags & RF_CLIP);
    if (u->waiting_frame)
        text(s, 4, s->bottom + 14, SMALL, LEFT, C.warn, "Gap");
    else if (f->flags & RF_CLIP)
        text(s, 4, s->bottom + 14, SMALL, LEFT, C.danger, "Clipping");
    else if (!reliable)
        text(s, 4, s->bottom + 14, SMALL, LEFT, C.warn, "Gap");
    else if (f->flags & RF_PARTIAL)
        text(s, 4, s->bottom + 14, SMALL, LEFT, C.warn, "Partial");
    else
        text(s, 4, s->bottom + 14, SMALL, LEFT, C.soft, "Floor 0 dB");
    fmt(s, s->w / 2, s->bottom + 14, SMALL, CENTER, C.warn, "%s %s+%u dB", "Level",
        u->cfg.ref_db > rf_range(u) ? "^" : "", u->cfg.ref_db);
    const rf_row_t *old =
        rf_row(u, (unsigned)(s->hist_end - s->hist - 1) < u->count ? (unsigned)(s->hist_end - s->hist - 1)
                  : u->count                                       ? u->count - 1
                                                                   : 0);
    unsigned ms = old ? (unsigned)(f->ms - old->ms) : 0;
    if (ms >= 100000)
        fmt(s, s->w - 4, s->bottom + 14, SMALL, RIGHT, C.soft, "%u min", ms / 60000);
    else
        fmt(s, s->w - 4, s->bottom + 14, SMALL, RIGHT, C.soft, "%s%u.%u s",
            s->w == 320 ? "History " : "", ms / 1000, ms / 100 % 10);
    if (!(f->flags & RF_VALID) || u->waiting_frame) {
        box(s, s->w / 2 - 73, s->top + 15, 146, 23, C.bg);
        text(s, s->w / 2, s->top + 32, NORMAL, CENTER, C.warn,
             u->count ? "No measurement" : "Waiting...");
    }
}

static void probe(rf_scene_t *s) {
    const rf_ui_t *u = s->ui;
    const rf_row_t *r = u->probe_row < 0 ? NULL : rf_row(u, (unsigned)u->probe_row);
    unsigned i = u->probe_bin;
    int x = ((2 * (int)i + 1) * s->w) / (RF_BINS * 2);
    int y = r ? min2(s->hist_end - 1, s->hist + u->probe_row) : s->trace_y[x];
    int v = r ? r->level[i] : u->frame.power[i];
    unsigned flags = r ? r->flags : u->frame.flags;
    if (y < 0) y = s->floor_y;
    for (int top = s->top; top < s->hist_end; top += 7) {
        box(s, x - 1, top, 3, 4, C.dark);
        box(s, x, top, 1, 4, C.text);
    }
    box(s, x - 7, y - 1, 15, 3, C.dark);
    box(s, x - 6, y, 13, 1, C.text);
    box(s, x - 1, y - 1, 3, 3, C.warn);
    unsigned khz = rf_frequency_khz(&u->frame, i);
    char value[22], age[24];
    if (v == RF_UNKNOWN || !(flags & RF_VALID))
        snprintf(value, sizeof(value), "%s", "No data");
    else if (flags & RF_CLIP)
        snprintf(value, sizeof(value), "%s", "Clipping");
    else {
        if (!r) v = max2(0, v - (int)u->frame.floor);
        snprintf(value, sizeof(value), "+%d dB", (v + 1) / 2);
    }
    unsigned dt = r ? u->frame.ms - r->ms : 0;
    if (r)
        snprintf(age, sizeof(age), "-%u.%u s", dt / 1000, (dt / 100) % 10);
    else if (!rf_in_band(i, u->frame.span_id))
        snprintf(age, sizeof(age), "%s", "Edge");
    else
        snprintf(age, sizeof(age), "%s", "Trace");
    box(s, 0, s->bottom, s->w, 19, C.text);
    if (rf_spans[u->frame.span_id].span >= 20) {
        khz += 50;
        fmt(s, 4, s->bottom + 14, SMALL, LEFT, C.dark, "~%u.%u MHz", khz / 1000, khz / 100 % 10);
    } else {
        khz += 5;
        fmt(s, 4, s->bottom + 14, SMALL, LEFT, C.dark, "~%u.%02u MHz", khz / 1000, khz / 10 % 100);
    }
    text(s, s->w / 2 + 8, s->bottom + 14, SMALL, CENTER, C.dark, value);
    text(s, s->w - 4, s->bottom + 14, SMALL, RIGHT, C.dark, age);
}

static void header(rf_scene_t *s) {
    const rf_ui_t *u = s->ui;
    const rf_frame_t *f = &u->frame;
    const rf_span_t *sp = &rf_spans[f->span_id];
    bool wide = s->w == 320, sim = rf_is_demo(u), clip = (f->flags & RF_CLIP) != 0;
    int end = rf_header_end(u);
    bool replay = u->mode == RF_PLAY;
    uint16_t source = sim || replay ? C.warn : C.accent;
    box(s, 0, 0, end, RF_HEADER, C.surface);
    box(s, 0, 0, 3, RF_HEADER, source);
    const char *title = replay ? (sim ? "SD SIMULATED" : "SD REPLAY") : sim ? "SIMULATED" : "LIVE";
    int db = u->waiting_frame ? -1 : u->peak_db;
    if (u->waiting_frame) clip = false;
    if (u->probe) {
        const rf_row_t *r = u->probe_row < 0 ? NULL : rf_row(u, (unsigned)u->probe_row);
        int v = r ? r->level[u->probe_bin] : f->power[u->probe_bin];
        clip = ((r ? r->flags : f->flags) & RF_CLIP) != 0;
        db = v == RF_UNKNOWN ? -1 : (max2(0, v - (r ? 0 : (int)f->floor)) + 1) / 2;
    }
    bool highlight = db >= u->cfg.ref_db;
    char peak[18];
    if (db < 0)
        snprintf(peak, sizeof(peak), "--");
    else
        snprintf(peak, sizeof(peak), "+%d", db);
    char value[26];
    snprintf(value, sizeof(value), "%s dB%s", peak, clip ? "!" : "");
    int title_size = wide ? NORMAL : SMALL;
    int size = wide ? LARGE : SMALL;
    while (size > SMALL && rf_text_width(value, size) + rf_text_width(title, title_size) > end - 17) --size;
    if (rf_text_width(value, size) + rf_text_width(title, title_size) > end - 17) {
        if (wide)
            title_size = SMALL;
        else
            snprintf(value, sizeof(value), "%s%s", peak, clip ? "!" : "");
    }
    if (!wide) title = replay ? (sim ? "SD SIM" : "SD") : sim ? "SIM" : "LIVE";
    bool enter = u->pressed && u->pressed_page != u->page;
    if (enter) box(s, 2, 1, rf_text_width(title, title_size) + 10, 22, source);
    text(s, 7, 17, title_size, LEFT, enter ? C.dark : source, title);
    text(s, end - 5, size == LARGE ? 21 : 17, size, RIGHT,
         clip        ? C.danger
         : highlight ? C.warn
                     : C.text,
         value);
    if (u->locked || u->paused || (u->diag.rx_bad && u->mode != RF_PLAY) || u->sd == RF_SD_BUSY ||
        u->sd == RF_SD_WRITING || u->diag.low_memory || u->diag.touch_bad) {
        const char *status = u->locked   ? "LOCKED"
                             : u->ended  ? "END"
                             : u->paused ? (u->probe && wide ? "FROZEN   Selected"
                                                             : "FROZEN")
                             : u->sd == RF_SD_WRITING ? "SD REC"
                             : u->sd == RF_SD_BUSY    ? "SD ..."
                             : u->diag.rx_bad         ? "RF ERROR"
                             : u->diag.touch_bad      ? "TOUCH?"
                                                      : "LOW RAM";
        fmt(s, 7, 36, SMALL, LEFT, C.warn, "%s  %u MHz", status, sp->span);
    } else if (u->mode == RF_PLAY) {
        unsigned seconds = (u->waiting_frame ? u->play_ms : f->ms) / 1000;
        fmt(s, 7, 36, SMALL, LEFT, C.soft, "%u MHz  %02u:%02u", sp->span, seconds / 60, seconds % 60);
    } else if (f->cap_bp == RF_NO_COVERAGE || sim) {
        fmt(s, 7, 36, SMALL, LEFT, C.soft, "%u MHz  %s", sp->span, sim ? "simulated" : "-- %");
    } else if (wide) {
        fmt(s, 7, 36, SMALL, LEFT, C.soft, "%u MHz   %s %u.%02u %%", sp->span, "Coverage",
            f->cap_bp / 100, f->cap_bp % 100);
    } else
        fmt(s, 7, 36, SMALL, LEFT, C.soft, "%u MHz  %u.%u%%", sp->span, f->cap_bp / 100, f->cap_bp / 10 % 10);
}

static const char *page_name(const rf_ui_t *u) {
    switch (u->page) {
    case RF_MENU: return "Menu";
    case RF_TUNE: return "Tune";
    case RF_PLOT: return "View";
    case RF_SETTINGS: return "Settings";
    case RF_SYSTEM: return "Device";
    case RF_PANEL: return "Panel";
    case RF_FILES: return "MicroSD";
    case RF_INFO:
    case RF_INFO2: return "Metrics";
    case RF_DEFAULTS: return "Reset";
    default: return "";
    }
}

static void metrics(rf_scene_t *s) {
    const rf_ui_t *u = s->ui;
    const rf_frame_t *f = &u->frame;
    const rf_span_t *sp = &rf_spans[f->span_id];
    const rf_diag_t *d = &u->diag;
    int dy = (s->h - RF_HEADER - RF_TOOLBAR) / 9;
    int y = RF_HEADER + dy - 2;
#define LINE(...)                                                                                            \
    do {                                                                                                     \
        fmt(s, 6, y, SMALL, LEFT, C.text, __VA_ARGS__);                                                      \
        y += dy;                                                                                             \
    } while (0)
    if (u->page == RF_INFO) {
        LINE("%s  %s   %s", RF_VERSION,
             rf_is_demo(u)         ? "SIM"
             : u->mode == RF_PLAY ? "SD"
                                  : "RF",
             f->flags & RF_MEAN ? "AVG" : "MAX");
        LINE("%u.%02u MHz   %s %u MHz", (unsigned)f->center_khz / 1000, (unsigned)f->center_khz / 10 % 100,
             "span", sp->span);
        LINE("%u MS/s   %s ~%u MHz", sp->msps, "filter", sp->filter);
        LINE("FFT %u   %u.%u kHz   Hann", sp->nfft, sp->msps * 1000u / sp->nfft,
             sp->msps * 10000u / sp->nfft % 10);
        if (f->gain_min != RF_UNKNOWN)
            LINE("AGC %u-%u   %s %u/2 dB", f->gain_min, f->gain_max, "floor code", f->floor);
        else
            LINE("AGC --   %s --", "floor code");
        if (f->cap_bp != RF_NO_COVERAGE && f->fft_bp != RF_NO_COVERAGE)
            LINE("RF %u.%02u %%   FFT %u.%02u %%", f->cap_bp / 100, f->cap_bp % 100, f->fft_bp / 100,
                 f->fft_bp % 100);
        else
            LINE("RF --   FFT --");
        LINE("%u / %u %s", (unsigned)f->analyzed, (unsigned)f->captured, "samples");
        LINE("%u FFT/s   %u.%u %s", (unsigned)d->fft_s, (unsigned)d->rows10 / 10, (unsigned)d->rows10 % 10,
             "rows/s");
        LINE("%s %u   %s %u", "Faults", (unsigned)d->failures, "SD drops",
             (unsigned)d->drops);
    } else {
        LINE("RF %s   %us   RST %u", RF_VERSION, (unsigned)d->uptime_ms / 1000, (unsigned)d->reset);
        LINE("RAM %u   min %u B", (unsigned)d->heap, (unsigned)d->low);
        LINE("Max %u B   %s %u", (unsigned)d->largest, "stack", (unsigned)d->stack);
        LINE("LCD %u us   %s %u", (unsigned)d->render_us, "scroll", d->scroll);
        LINE("DSP %u us   RX %u us", (unsigned)d->process_us, (unsigned)d->capture_us);
        LINE("%s %u us   max %u", "Input", (unsigned)d->response_us,
             (unsigned)d->max_response_us);
        LINE("%s %u ms   %s %u B", "Ready", (unsigned)d->ready_ms, "SD stack",
             (unsigned)d->sd_stack);
        LINE("LCD err %u   SD err %u", (unsigned)d->lcd_faults, (unsigned)d->sd_errors);
        LINE("NVS %s   TP %s   RX %s", d->nvs_bad ? "!" : "OK", d->touch_bad ? "!" : "OK",
             d->rx_bad ? "!" : "OK");
    }
#undef LINE
}

static void panel(rf_scene_t *s) {
    const rf_ui_t *u = s->ui;
    bool test = u->page == RF_PATTERN;
    const uint16_t color[] = {rgb(0xff0000), rgb(0x00ff00), rgb(0x0000ff), rgb(0xffffff)};
    const char *names[] = {"TL", "TR", "BL", "BR"};
    for (unsigned j = 0; j < 4; j++) {
        int x = (j & 1) ? s->w - 25 : 24, y = (j & 2) ? s->h - 25 : 24;
        if (test) {
            box(s, x - 23, y - 23, 47, 47, color[j]);
            text(s, x, y + 5, NORMAL, CENTER, j == 0 || j == 2 ? rgb(0xffffff) : 0, names[j]);
        } else if (j == u->cal_index) {
            box(s, x - 22, y - 22, 45, 45, C.warn);
            box(s, x - 14, y - 1, 29, 3, C.dark);
            box(s, x - 1, y - 14, 3, 29, C.dark);
        }
    }
    text(s, s->w / 2, 30, NORMAL, CENTER, C.text, "TOP");
    if (test) {
        static const char *labels[4] = {"Red", "Green", "Blue", "White"};
        for (int j = 0; j < 4; j++) {
            box(s, j * s->w / 4, s->h / 2 - 23, s->w / 4, 46, color[j]);
            text(s, (2 * j + 1) * s->w / 8, s->h / 2 + 5, SMALL, CENTER, j == 2 ? rgb(0xffffff) : 0,
                 labels[j]);
        }
        text(s, s->w / 2, s->h / 2 + 57, NORMAL, CENTER, C.text, "Tap to return");
    } else {
        fmt(s, s->w / 2, s->h / 2 - 20, NORMAL, CENTER, C.accent, "Touch %u/4",
            u->cal_index + 1);
        text(s, s->w / 2, s->h / 2 + 6, NORMAL, CENTER, C.text,
             "Press the centre of +");
        text(s, s->w / 2, s->h / 2 + 31, SMALL, CENTER, C.soft,
             "Press BOOT to cancel");
    }
}

void rf_prepare(rf_scene_t *s, const rf_ui_t *u) {
    s->ui = u;
    s->used = s->length = 0;
    s->overflow = s->graph = false;
    s->w = (int)rf_width(u);
    s->h = (int)rf_height(u);
    s->hist = (int)rf_hist_top(u);
    s->hist_end = (int)rf_hist_end(u);
    theme(s, u->cfg.palette);
    if (u->page == RF_MAIN) {
        graph(s);
        header(s);
        if (u->probe && u->paused)
            probe(s);
        else if (!u->accepted && u->mode == RF_SPECTRUM && u->count < 43 && s->w == 320)
            text(s, s->w / 2, s->hist_end - 6, SMALL, CENTER, C.soft, "Tap a peak to see its frequency");
    } else if (u->page == RF_CAL || u->page == RF_PATTERN)
        panel(s);
    else {
        /* Never echo an old touch coordinate over a different page. Show
         * the destination's name in the confirmation colour instead. */
        bool enter = u->pressed && u->pressed_page != u->page;
        if (enter) box(s, 76, 1, s->w - 148, RF_HEADER - 2, C.accent);
        fit(s, s->w / 2, 26, s->w - 150, enter ? C.dark : C.accent, page_name(u));
        if (u->page == RF_INFO || u->page == RF_INFO2) metrics(s);
        if (u->page == RF_FILES) {
            fmt(s, s->w / 2, 62, NORMAL, CENTER, C.text, "%s %04u", "File", u->file_id);
            const char *st = u->sd == RF_SD_BUSY      ? "Please wait"
                             : u->sd == RF_SD_ERROR   ? "Check card"
                             : u->sd == RF_SD_WRITING ? "Recording"
                             : u->mode == RF_PLAY
                                 ? "Replay"
                                 : "Card optional for live view";
            text(s, s->w / 2, 81, SMALL, CENTER, C.soft, st);
        }
        if (u->page == RF_DEFAULTS) {
            text(s, s->w / 2, s->h / 2 - 20, NORMAL, CENTER, C.text,
                 "Restore all settings?");
            text(s, s->w / 2, s->h / 2 + 8, SMALL, CENTER, C.soft,
                 "SD files will be kept.");
        }
    }
    buttons(s);
    if (u->notice[0]) {
        int w = min2(s->w - 4, rf_text_width(u->notice, NORMAL) + 26);
        int y = u->page == RF_MAIN ? s->hist + (u->mode == RF_SPECTRUM ? 2 : -8) : s->h / 2 - 15;
        box(s, (s->w - w) / 2, y, w, 28, C.text);
        fit(s, s->w / 2, y + 19, w - 4, C.dark, u->notice);
    }
}

static uint16_t blend(uint16_t bg, uint16_t fg, unsigned amount) {
    if (amount == 3) return fg;
    unsigned a = sw(bg), b = sw(fg);
    unsigned g = ((a & 0x07e0) * (3 - amount) + (b & 0x07e0) * amount) / 3;
    /* Separate packed components for accurate two-bit coverage. */
    unsigned r = (((a >> 11) * (3 - amount) + (b >> 11) * amount) / 3) << 11;
    unsigned blue = (((a & 31) * (3 - amount) + (b & 31) * amount) / 3);
    return sw((uint16_t)(r | (g & 0x07e0) | blue));
}

static void paint_text(const rf_scene_t *s, uint16_t *pix, int start, int end, const rf_item_t *it) {
    const char *p = s->chars + it->at;
    int x = it->x;
    while (*p) {
        const rf_glyph_t *g = &rf_font[it->size][glyph(&p)];
        int top = it->y + it->h - 6 + g->y, left = x + g->x;
        int last = min2(end, top + g->h);
        for (int y = max2(top, start); y < last; y++) {
            uint16_t *row = pix + (y - start) * s->w;
            unsigned offset = (unsigned)(y - top) * g->w;
            for (int k = 0; k < g->w; k++) {
                unsigned i = offset + k;
                unsigned opacity = (rf_bits[g->at + i / 4] >> ((i & 3) * 2)) & 3u;
                if (opacity && (unsigned)(left + k) < (unsigned)s->w)
                    row[left + k] = blend(row[left + k], it->color, opacity);
            }
        }
        x += g->advance;
    }
}

static void paint_icon(const rf_scene_t *s, uint16_t *pix, int start, int end, const rf_item_t *it) {
    for (int y = max2(start, it->y); y < min2(end, it->y + 25); y++) {
        uint16_t *row = pix + (y - start) * s->w + it->x;
        for (int j = 0; j < 25; j++) {
            int dx = j - 12, dy = y - it->y - 12, a = abs(dx), b = abs(dy), t = dx * dx + dy * dy;
            bool on = (t <= 31) || (t > 60 && t < 145 && (a <= 1 || b <= 1 || abs(a - b) <= 1));
            if (on) row[j] = it->color;
        }
    }
}

static void paint_plot(const rf_scene_t *s, uint16_t *dst, int y) {
    const rf_ui_t *u = s->ui;
    bool horizontal = y == s->floor_y || y == (s->top + s->floor_y) / 2;
    bool moving = u->pressed == KEY_UP || u->pressed == KEY_DOWN;
    bool threshold = abs(y - s->threshold_y) <= (int)moving && u->cfg.ref_db <= rf_range(u);
    int prev = -1;
    for (int x = 0; x < s->w; x++) {
        int height = s->trace_y[x];
        uint16_t c = s->in_band[x] ? C.bg : C.surface;
        if (height >= 0 && y >= height && y < s->floor_y) c = C.under;
        if (horizontal && (x & 3) < 2) c = y == s->floor_y ? C.soft : C.grid;
        if ((x == s->w / 4 || x == 3 * s->w / 4 || x == s->w / 2) && (y & 3) == 0) c = C.line;
        if (threshold && (x & 7) < 5) c = C.warn;
        if (s->hold_y[x] == y) c = C.soft;
        if (height >= 0 && ((y >= height && y <= height + 1) ||
                            (prev >= 0 && y >= min2(prev, height) && y <= max2(prev, height)))) {
            c = !s->in_band[x]                                             ? C.soft
                : height <= s->threshold_y && u->cfg.ref_db <= rf_range(u) ? C.warn
                                                                           : C.trace;
        }
        if (height < 0 && !u->waiting_frame && (u->frame.flags & RF_VALID) && ((x + y) & 3) == 0) c = C.line;
        dst[x] = c;
        prev = height;
    }
}

static void paint_history(const rf_scene_t *s, uint16_t *dst, unsigned age) {
    const rf_row_t *row = rf_row(s->ui, age);
    if (!row) {
        for (int x = 0; x < s->w; x++) dst[x] = C.bg;
        return;
    }
    bool invalid = !(row->flags & RF_VALID);
    unsigned range = rf_range(s->ui) * 2;
    unsigned factor = (127u << 8) / range;
    for (int x = 0; x < s->w; x++) {
        unsigned v = row->level[s->bin[x]];
        if (invalid || v == RF_UNKNOWN) {
            dst[x] = ((age + (unsigned)x) % 8 < 3) ? C.line : C.bg;
        } else {
            unsigned k = v < range ? (v * factor) >> 8 : 127;
            dst[x] = C.water[k];
        }
    }
    if (row->flags & RF_CLIP)
        for (int x = 0; x < 8; x++) dst[x] = C.danger;
    if (row->flags & RF_PARTIAL)
        for (int x = s->w - 6; x < s->w; x++) dst[x] = C.warn;
}

void rf_draw_strip(const rf_scene_t *s, uint16_t *pixels, int start, int rows) {
    int end = min2(s->h, start + rows);
    if (start < 0 || end <= start) return;
    for (int y = start; y < end; y++) {
        uint16_t *dst = pixels + (y - start) * s->w;
        if (s->graph && y >= s->top && y < s->bottom)
            paint_plot(s, dst, y);
        else if (s->graph && y >= s->hist && y < s->hist_end)
            paint_history(s, dst, (unsigned)(y - s->hist));
        else
            for (int x = 0; x < s->w; x++) dst[x] = C.bg;
    }
    for (unsigned j = 0; j < s->used; j++) {
        const rf_item_t *it = s->items + j;
        if (it->y >= end || it->y + it->h <= start) continue;
        if (it->kind == LABEL)
            paint_text(s, pixels, start, end, it);
        else if (it->kind == RECT) {
            int left = max2(0, it->x), right = min2(s->w, it->x + it->w);
            for (int y = max2(it->y, start); y < min2(end, it->y + it->h); y++) {
                uint16_t *dst = pixels + (y - start) * s->w;
                for (int x = left; x < right; x++) dst[x] = it->color;
            }
        } else
            paint_icon(s, pixels, start, end, it);
    }
}
