/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sdkconfig.h"
#include "rf_board.h"
#include "cyd_ui.h"
#include "input.h"
#include "dsp.h"
#include "spectrum.h"
#include "dsps_fft2r.h"
#include "burst_serial.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define INTERNAL (MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)
#define LINE_US  54000u
static rf_ui_t u;
static rf_dsp_t dsp;
static rf_contact_t contact;
static bool lcd, nvs_available;
static uint32_t last_tap_us, retry_ms, last_read, start_us, fft_count;
static uint32_t next_stats, stats_lines, stats_rows, stats_shown, stats_start, acquisition_id = UINT32_MAX;
static int raw_a, raw_b, pressure;
static bool touch_down;
static uint32_t micros(void) {
    return (uint32_t)esp_timer_get_time();
}
static uint32_t millis(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* SPI3 is reserved for the card. XPT2046 is only clocked while a contact
 * is present. Every conversion powers down (PD=00), restoring PENIRQ. */
static int xpt(unsigned command) {
    unsigned bits = 0;
    gpio_set_level(TP_CS, 0);
    for (unsigned mask = 128; mask; mask >>= 1) {
        gpio_set_level(TP_MOSI, (command & mask) != 0);
        esp_rom_delay_us(1);
        gpio_set_level(TP_CLK, 1);
        esp_rom_delay_us(1);
        gpio_set_level(TP_CLK, 0);
    }
    for (unsigned i = 0; i < 16; ++i) {
        esp_rom_delay_us(1);
        gpio_set_level(TP_CLK, 1);
        bits = (bits << 1) | gpio_get_level(TP_MISO);
        esp_rom_delay_us(1);
        gpio_set_level(TP_CLK, 0);
    }
    gpio_set_level(TP_CS, 1);
    return (bits >> 3) & 4095u;
}
static void output(int pin, int level) {
    gpio_set_level(pin, level);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
}
static void controls_init(void) {
    output(LED_R, 1);
    output(LED_G, 1);
    output(LED_B, 1);
    output(TP_CS, 1);
    output(TP_MOSI, 0);
    output(TP_CLK, 0);
    gpio_set_direction(TP_MISO, GPIO_MODE_INPUT);
    gpio_set_direction(TP_IRQ, GPIO_MODE_INPUT);
    gpio_set_direction(BOOT_BUTTON, GPIO_MODE_INPUT);
    gpio_pullup_en(BOOT_BUTTON);
    xpt(0xd0);
}
static int median3(int a, int b, int c) {
    if (a > b) {
        int t = a;
        a = b;
        b = t;
    }
    return c < a ? a : c > b ? b : c;
}
static bool sample_touch(void) {
    pressure = 0;
    if (gpio_get_level(TP_IRQ)) return false;
    int z1 = xpt(0xb0), z2 = xpt(0xc0);
    pressure = z1 + 4095 - z2;
    if (pressure < 380 || !z1 || z2 == 4095) return false;
    xpt(0xd0);
    int a[3], b[3];
    for (int i = 0; i < 3; i++) {
        a[i] = xpt(0xd0);
        b[i] = xpt(0x90);
    }
    raw_a = median3(a[0], a[1], a[2]);
    raw_b = median3(b[0], b[1], b[2]);
    return raw_a > 10 && raw_a < 4085 && raw_b > 10 && raw_b < 4085 && !gpio_get_level(TP_IRQ);
}
static void controls(void) {
    static uint32_t boot_down, rejected;
    static bool held;
    uint32_t now = micros();
    if (last_read && now - last_read < 3800) return;
    if (last_read && now - last_read > u.diag.poll_us) u.diag.poll_us = now - last_read;
    last_read = now;
    if (!gpio_get_level(BOOT_BUTTON)) {
        if (!held) {
            boot_down = u.now;
            held = true;
        }
    } else if (held) {
        rf_boot_button(&u, u.now - boot_down);
        held = false;
    }
    /* No further conversions needed while latched. */
    touch_down = contact.latched ? !gpio_get_level(TP_IRQ) : sample_touch();
    if (!touch_down) pressure = 0;
    if (rf_contact(&contact, now, touch_down, raw_a, raw_b)) {
        unsigned before = u.accepted;
        rf_raw_point(&u, contact.a, contact.b);
        if (u.accepted != before) {
            last_tap_us = contact.first_us;
            rejected = 0;
            u.diag.touch_bad = false;
        } else if (!u.locked && ++rejected >= 3) {
            u.diag.touch_bad = true;
            rf_notice(&u, "Calibrate: BOOT 5 s");
            rejected = 0;
        }
    }
}

static bool load_settings(rf_config_t *c) {
    rf_defaults(c);
    if (!nvs_available) return false;
    nvs_handle_t nvs;
    esp_err_t e = nvs_open("cydrf", NVS_READONLY, &nvs);
    if (e != ESP_OK) return e == ESP_ERR_NVS_NOT_FOUND;
    uint8_t bytes[RF_CONFIG_SIZE];
    size_t n = sizeof(bytes);
    e = nvs_get_blob(nvs, "settings", bytes, &n);
    nvs_close(nvs);
    return e == ESP_ERR_NVS_NOT_FOUND || (e == ESP_OK && rf_config_decode(c, bytes, n));
}
static void save_settings(void) {
    if (!u.saved_pending || u.now - u.cfg_changed < RF_SAVE_AFTER_MS) return;
    u.saved_pending = false;
    nvs_handle_t nvs;
    bool ok = false;
    if (nvs_available && nvs_open("cydrf", NVS_READWRITE, &nvs) == ESP_OK) {
        uint8_t bytes[RF_CONFIG_SIZE];
        rf_config_encode(&u.cfg, bytes);
        ok = nvs_set_blob(nvs, "settings", bytes, sizeof(bytes)) == ESP_OK && nvs_commit(nvs) == ESP_OK;
        nvs_close(nvs);
    }
    u.diag.nvs_bad = !ok;
    if (!ok) rf_notice(&u, "Settings not saved");
}
static void stats(void) {
    rf_diag_t *d = &u.diag;
    d->uptime_ms = u.now;
    d->heap = heap_caps_get_free_size(INTERNAL);
    d->low = heap_caps_get_minimum_free_size(INTERNAL);
    d->largest = heap_caps_get_largest_free_block(INTERNAL);
    d->stack = uxTaskGetStackHighWaterMark(NULL);
    if (u.now != stats_start) {
        d->fps10 = (d->lines - stats_lines) * 10000u / (u.now - stats_start);
        d->rows10 = (u.row_serial - stats_rows) * 10000u / (u.now - stats_start);
        d->redraw10 = (d->shown - stats_shown) * 10000u / (u.now - stats_start);
        d->fft_s = fft_count * 1000u / (u.now - stats_start);
    }
    stats_rows = u.row_serial;
    stats_shown = d->shown;
    stats_lines = d->lines;
    stats_start = u.now;
    fft_count = 0;
    next_stats = u.now + 2000;
}
void rf_board_start(bool radio_ok, bool nvs_ok) {
    controls_init();
    nvs_available = nvs_ok;
    rf_config_t cfg;
    bool settings_ok = load_settings(&cfg);
    lcd = rf_panel_open();
    bool fft = radio_ok && spectrum_fft_init();
    if (fft) {
        spectrum_workspace_t ws = spectrum_workspace();
        dsp.fft = ws.fft;
        dsp.window = ws.window;
        dsp.power = ws.power;
        dsp.twiddles = dsps_fft_w_table_sc16;
        spectrum_dc_mode = 1;
    }
    rf_row_t *rows = NULL;
    unsigned capacity = RF_HIST_ROWS;
    while (capacity && !rows) {
        size_t bytes = capacity * sizeof(*rows);
        if (heap_caps_get_free_size(INTERNAL) > bytes + 18000)
            rows = heap_caps_calloc(capacity, sizeof(*rows), INTERNAL);
        if (!rows) capacity /= 2;
    }
    rf_ui_init(&u, &cfg, rows, capacity, RF_NORMAL);
    u.now = millis();
    u.diag.reset = esp_reset_reason();
    u.diag.rx_bad = !fft;
    u.diag.nvs_bad = !settings_ok;
    if (!settings_ok) rf_notice(&u, "Using defaults");
    stats();
    retry_ms = u.now + 2000;
}
static void acquire_live(unsigned center, cyd_acquire_fn acquire, cyd_retune_fn retune) {
    if (u.mode == RF_PLAY || !rf_ticking(&u)) return;
    unsigned span = u.cfg.span_id;
    const rf_span_t *s = rf_spans + span;
    if (acquisition_id != u.acquisition_id) {
        if (!u.diag.rx_bad) {
            if (center != u.cfg.center_khz) retune(u.cfg.center_khz);
            rf_dsp_reset(&dsp, span, u.cfg.average);
        }
        acquisition_id = u.acquisition_id;
        start_us = micros();
    }
    if (!u.diag.rx_bad) {
        const uint32_t *words = NULL;
        unsigned capture_time = 0, n = rf_snapshot_size(span);
        bool ok = acquire(n, s->rate_code, s->filter, &words, &capture_time);
        u.diag.capture_us = capture_time;
        uint32_t begin = micros();
        unsigned old = dsp.transforms;
        rf_dsp_add(&dsp, ok ? words : NULL, n);
        u.diag.process_us = micros() - begin;
        fft_count += dsp.transforms - old;
    }
    uint32_t now = micros(), dt = now - start_us;
    if (dt < LINE_US) return;
    start_us = now;
    rf_frame_t frame;
    if (!u.diag.rx_bad) {
        u.diag.rail_pairs += dsp.rail_pairs;
        rf_dsp_finish(&dsp, &frame, span, u.cfg.center_khz, millis(), dt);
    } else {
        rf_blank(&frame, u.cfg.center_khz, span, millis());
        frame.failures = 1;
        frame.interval_us = dt;
        frame.fft_bp = frame.cap_bp = 0;
    }
    u.diag.live_frames++;
    if (frame.flags & RF_CLIP) u.diag.clips++;
    if (dt > u.diag.max_interval_us) u.diag.max_interval_us = dt;
    if (dt > 100000) u.diag.long_frames++;
    u.diag.failures += frame.failures;
    if (dt > 3 * LINE_US) frame.flags |= RF_BREAK;
    rf_ingest(&u, &frame);
    if (u.sd == RF_SD_WRITING) rf_card_record(&u, &frame);
}
void cyd_step(unsigned center, bool host_active, cyd_acquire_fn acquire, cyd_retune_fn retune) {
    rf_tick(&u, millis());
    controls();
    rf_card_step(&u);
    if (!rf_before(u.now, next_stats)) stats();
    /* A confirmed touch goes directly to the LCD before another FFT. */
    if (!last_tap_us && !contact.candidate) acquire_live(center, acquire, retune);
    gpio_set_level(LED_G, !(rf_before(u.now, u.led_until) && u.led_until));
    if (!lcd && !rf_before(u.now, retry_ms)) {
        lcd = rf_panel_open();
        retry_ms = u.now + 3000;
        u.dirty = RF_REDRAW_FULL;
    }
    if (lcd && u.dirty && !contact.candidate) {
        uint32_t begin = micros();
        if (rf_panel_update(&u)) {
            ++u.diag.shown;
            uint32_t done = micros();
            u.diag.render_us = done - begin;
            if (!u.diag.ready_ms) u.diag.ready_ms = millis();
            if (last_tap_us) {
                u.diag.response_us = done - last_tap_us;
                if (u.diag.response_us >= 200000) u.diag.late_taps++;
                if (u.diag.response_us > u.diag.max_response_us) u.diag.max_response_us = u.diag.response_us;
            }
        } else {
            ++u.diag.lcd_faults;
            lcd = false;
            retry_ms = u.now + 2000;
        }
    }
    last_tap_us = 0;
    save_settings();
}

/* The firmware accepts queries only. They neither change RF ownership nor
 * reset waterfall history. Transmit numeric aggregate diagnostics with CRC. */
bool cyd_passive_command(const char *line) {
    char text[1024];
    int n;
    if (!strcmp(line, "CYDTOUCH?")) {
        n = snprintf(text, sizeof(text), "CYDTOUCH %d raw=%d,%d z=%d irq=%d boot=%d\n",
                     touch_down ? u.button_x : -1, raw_a, raw_b, pressure, gpio_get_level(TP_IRQ),
                     gpio_get_level(BOOT_BUTTON));
    } else if (!strcmp(line, "RF?")) {
        const rf_frame_t *f = &u.frame;
        const rf_diag_t *d = &u.diag;
#define U(v) ((unsigned)(v))
        n = snprintf(
            text, sizeof(text),
            "RF1 lines=%u uptime_ms=%u heap=%u min_heap=%u largest=%u stack=%u sd_stack=%u"
            " render_us=%u ready_ms=%u fps10=%u fft_s=%u cap_bp=%u fft_bp=%u"
            " failures=%u lcd_faults=%u sd_errors=%u drops=%u poll_us=%u response_us=%u max_response_us=%u"
            " capture_us=%u process_us=%u reset=%u scroll=%u madctl=%u center=%u span=%u floor=%u"
            " peak_bin=%u peak_db=%d flags=%u nfft=%u rows=%u series=%u capacity=%u row_serial=%u"
            " taps=%u page=%u mode=%u paused=%u ref=%u scale=%u light=%u nvs_bad=%u saved_pending=%u"
            " rx_bad=%u sd=%u x=%d y=%d shown=%u live=%u"
            " clips=%u rails=%u long_frames=%u max_interval_us=%u late_taps=%u rows10=%u redraw10=%u hidden=%u",

            U(d->lines), U(millis()), U(d->heap), U(d->low), U(d->largest), U(d->stack), U(d->sd_stack),
            U(d->render_us), U(d->ready_ms), U(d->fps10), U(d->fft_s), U(f->cap_bp), U(f->fft_bp),
            U(d->failures), U(d->lcd_faults), U(d->sd_errors), U(d->drops), U(d->poll_us), U(d->response_us),
            U(d->max_response_us), U(d->capture_us), U(d->process_us), U(d->reset), U(d->scroll),
            U(rf_panel_madctl(&u.cfg)), U(f->center_khz), U(rf_spans[f->span_id].span), U(f->floor),
            u.peak_bin, u.peak_db, U(f->flags), U(rf_spans[f->span_id].nfft), u.count, U(u.series),
            u.capacity, U(u.row_serial), U(u.accepted), U(u.page), U(u.mode), U(u.paused), U(u.cfg.ref_db),
            rf_range(&u), U(u.cfg.brightness), U(d->nvs_bad), U(u.saved_pending), U(d->rx_bad), U(u.sd),
            u.button_x, u.button_y, U(d->shown), U(d->live_frames),
            U(d->clips), U(d->rail_pairs), U(d->long_frames), U(d->max_interval_us), U(d->late_taps),
            U(d->rows10), U(d->redraw10), U(u.cfg.hide));
#undef U
        if (n < 0 || n > (int)sizeof(text) - 20) return false;
        uint32_t crc = rf_crc32(text, n);
        n += snprintf(text + n, sizeof(text) - n, " crc=%" PRIu32 "\n", crc);
    } else
        return false;
    return n > 0 && n < (int)sizeof(text) && burst_serial_send(text, n);
}
