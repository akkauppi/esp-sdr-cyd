/* SPDX-License-Identifier: GPL-3.0-or-later
 * Host exercise of the firmware code. No IDF, peripherals, or RF required. */
#include "display.h"
#include "input.h"
#include "dsp.h"
#include "stream.h"
#include "synthetic.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned spectrum_dc_mode = 1;
static int16_t window[RF_MAX_N], fft[2 * RF_MAX_N], twiddles[RF_MAX_N];
static float power[RF_MAX_N];
static uint32_t words[RF_SNAPSHOT_LIMIT];
static rf_dsp_t dsp = {.window = window, .fft = fft, .twiddles = twiddles, .power = power};
static rf_row_t rows[RF_HIST_ROWS];
static rf_ui_t u;
static rf_scene_t scene;
static uint16_t screen[320 * 240], strips[320 * 240];
static void reset(rf_run_t run) {
    rf_config_t c;
    rf_defaults(&c);
    rf_ui_init(&u, &c, rows, RF_HIST_ROWS, run);
}
/* Advance the clock and feed one synthetic frame, as the preview does. */
static void step(uint32_t ms) {
    rf_tick(&u, ms);
    if (!rf_ticking(&u) || u.mode != RF_SPECTRUM) return;
    rf_frame_t f;
    rf_synthetic(&f, ms, rf_view_center(&u), rf_view_span(&u));
    f.ms = ms;
    rf_ingest(&u, &f);
}
static void seal(uint8_t *p, size_t n) {
    uint32_t crc = rf_crc32(p, n - 4);
    for (unsigned j = 0; j < 4; j++) p[n - 4 + j] = crc >> (8 * j);
}
static void transforms(void) {
    /* Independent signed IQ tone. The ESP32 path conjugates the IQ stream
     * via reversed FFT indexing. Negative complex rotation appears right. */
    const double tau = 6.283185307179586;
    for (unsigned i = 0; i < RF_MAX_N / 2; i++) {
        unsigned j = 0;
        for (int k = 0; k < 10; k++) j = 2 * j + ((i >> k) & 1);
        twiddles[2 * j] = (int16_t)(INT16_MAX * cos(i * tau / RF_MAX_N));
        twiddles[2 * j + 1] = (int16_t)(INT16_MAX * sin(i * tau / RF_MAX_N));
    }
    for (unsigned span = 0; span < RF_SPANS; ++span)
        for (int mean = 0; mean <= 1; mean++) {
            const rf_span_t *s = rf_spans + span;
            unsigned n = s->nfft, count = rf_snapshot_size(span);
            assert(count <= RF_SNAPSHOT_LIMIT && !(count % n));
            double hz = s->span * 1000000.0 * (mean ? -.125 : .125);
            for (unsigned j = 0; j < count; j++) {
                double phi = tau * j * hz / (s->msps * 1000000.0);
                int i = (int)lrint(285 * cos(phi)), q = (int)lrint(-285 * sin(phi));
                words[j] = (i & 1023u) | ((q & 1023u) << 10) | ((37u + (j & 3u)) << 20);
            }
            rf_dsp_reset(&dsp, span, mean);
            rf_dsp_add(&dsp, words, count);
            assert(dsp.transforms == (mean ? count / n : 3u) || (!mean && dsp.transforms == 4));
            rf_frame_t f;
            rf_dsp_finish(&dsp, &f, span, 2440000, 123, 50000);
            assert((f.flags & (RF_VALID | RF_AGC | RF_CLIP)) == (RF_VALID | RF_AGC));
            assert(f.gain_min == 37 && f.gain_max == 40 && f.captured == count && f.analyzed <= count);
            assert(f.fft_bp <= f.cap_bp && f.fft_bp && f.cap_bp < 10000);
            unsigned bin;
            int db = rf_peak(&f, &bin);
            int delta = (int)rf_frequency_khz(&f, bin) - 2440000;
            assert(db >= 60 && abs(delta - (int)(hz / 1000)) <= (int)s->span * 1000 / RF_BINS + 1);
            if (span == RF_SPANS - 1) assert(f.power[RF_BINS / 2] == RF_UNKNOWN);
            uint8_t bytes[RF_RECORD_SIZE];
            rf_frame_t read;
            rf_record_encode(&f, bytes);
            assert(rf_record_decode(&read, bytes, sizeof(bytes)));
            bytes[16] = bytes[17] = bytes[18] = bytes[19] = 0;
            seal(bytes, sizeof(bytes));
            assert(!rf_record_decode(&read, bytes, sizeof(bytes)));
            words[0] = (words[0] & ~1023u) | 511u;
            rf_dsp_reset(&dsp, span, true);
            rf_dsp_add(&dsp, words, count);
            rf_dsp_add(&dsp, NULL, count);
            rf_dsp_finish(&dsp, &f, span, 2440000, 223, 50000);
            assert((f.flags & (RF_CLIP | RF_PARTIAL)) == (RF_CLIP | RF_PARTIAL));
            assert(f.failures == 1 && dsp.floor_q4 == -1);
            memset(words, 0, sizeof(words));
            rf_dsp_add(&dsp, words, count);
            rf_dsp_add(&dsp, words, count - 1);
            rf_dsp_finish(&dsp, &f, span, 2440000, 323, 50000);
            assert(!(f.flags & RF_VALID) && f.failures == 2 && f.floor == RF_UNKNOWN);
            assert(rf_peak(&f, NULL) == -1 && f.power[42] == RF_UNKNOWN);
        }
    assert(rf_coverage(80000, 1000, 80) == 10000);
    assert(rf_coverage(10001, 100, 80) == RF_NO_COVERAGE);
    assert(rf_coverage(0, 0, 80) == RF_NO_COVERAGE);
    assert(rf_coverage(0, 200, 40) == 0);
    uint8_t v[RF_BINS];
    memset(v, RF_UNKNOWN, sizeof(v));
    assert(rf_floor(v, 0, -1) == -1);
    memset(v, 30, sizeof(v));
    v[100] = 245;
    v[101] = 3;
    assert(rf_floor(v, 0, -1) == 30 * 16);
    assert(rf_floor(v, 0, 15 * 16) == 20 * 16);
}

static void codecs(void) {
    assert(rf_crc32("123456789", 9) == 0xcbf43926);
    uint8_t encoded[RF_RECORD_SIZE], again[RF_RECORD_SIZE];
    rf_frame_t f, copy;
    rf_reader_t stream = {0};
    for (unsigned ms = 0; ms < RF_SIM_PERIOD_MS; ms += RF_SIM_STEP_MS) {
        rf_synthetic(&f, ms, 2440000, 0);
        rf_record_encode(&f, encoded);
        rf_synthetic(&copy, ms + RF_SIM_PERIOD_MS, 2440000, 0);
        rf_record_encode(&copy, again);
        assert(!memcmp(encoded, again, sizeof(encoded)));
        assert(!memcmp(encoded, "RFS1", 4) && encoded[26] == 80 && encoded[28] == 67);
        assert(rf_stream_decode(&stream, &copy, encoded, sizeof(encoded)));
        rf_record_encode(&copy, again);
        assert(!memcmp(encoded, again, sizeof(encoded)));
        assert(!rf_stream_decode(&stream, &copy, again, sizeof(again)));
        assert((copy.flags & RF_SIM) && (copy.flags & RF_VALID) && copy.cap_bp == RF_NO_COVERAGE);
    }
    for (size_t j = 0; j < sizeof(encoded); j++) {
        assert(!rf_record_decode(&copy, encoded, j));
        encoded[j] ^= 1;
        assert(!rf_record_decode(&copy, encoded, sizeof(encoded)));
        encoded[j] ^= 1;
    }
    unsigned invalid[] = {24, 26, 27, 28, 30, 31, 32, 42};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
        memcpy(again, encoded, sizeof(again));
        again[invalid[i]] ^= 0x80;
        seal(again, sizeof(again));
        assert(!rf_record_decode(&copy, again, sizeof(again)));
    }
    rf_config_t c, d;
    rf_defaults(&c);
    c.brightness = 0;
    c.orientation = 3;
    c.span_id = 6;
    c.overlay = RF_BLE;
    c.center_khz = 2475250;
    c.ref_db = 58;
    c.average = 1;
    c.hide = 1;
    rf_config_encode(&c, encoded);
    assert(rf_config_decode(&d, encoded, RF_CONFIG_SIZE));
    rf_config_encode(&d, again);
    assert(!memcmp(encoded, again, RF_CONFIG_SIZE));
    for (unsigned i = 0; i < RF_CONFIG_SIZE; i++) {
        encoded[i] ^= 1;
        assert(!rf_config_decode(&d, encoded, RF_CONFIG_SIZE));
        assert(!d.orientation && d.center_khz == 2440000 && d.ref_db == 16);
        encoded[i] ^= 1;
    }
    for (unsigned i = 16; i <= 31; i++) {
        if (i == 17) continue; /* reserved */
        memcpy(again, encoded, RF_CONFIG_SIZE);
        again[i] = 255;
        seal(again, RF_CONFIG_SIZE);
        assert(!rf_config_decode(&d, again, RF_CONFIG_SIZE));
    }
    assert(rf_file_number("rf0912.rFs") == 912 && !rf_file_number("XRF0912.RFS"));
    assert(!rf_file_number("rf.RFS") && !rf_file_number("RF1234.RFS.tmp"));
    rf_file_list_t list = {0};
    for (unsigned i = 1; i <= 21; i += 2) rf_consider_file(&list, 11, i);
    assert(list.first == 1 && list.last == 21 && list.prev == 9 && list.next == 13);
}
static const int16_t corners[4][2] = {{674, 370}, {701, 3399}, {3494, 526}, {3551, 3376}};
/* Bilinear fixture through four measured corner contacts. Evaluate the
 * default mapping with contact offsets in both axes. Values outside the
 * inset targets are short extrapolations. This is a geometric regression
 * test, not a population model of finger precision. */
static int model_code(int x, int y, int axis) {
    double tx = (x - 24) / 271.0, ty = (y - 24) / 191.0;
    double top = (1 - tx) * corners[0][axis] + tx * corners[1][axis];
    double bottom = (1 - tx) * corners[2][axis] + tx * corners[3][axis];
    return (int)lround((1 - ty) * top + ty * bottom);
}
static void field_targets(void) {
    reset(RF_NORMAL);
    rf_button_t b[16];
    const unsigned n = rf_buttons(&u, b);
    assert(n == 7);
    rf_ui_t initial = u;
    unsigned tested = 0;
    for (unsigned i = 0; i < n; ++i) {
        assert(b[i].w >= 42 && b[i].h >= 42);
        for (int dx = -16; dx <= 16; ++dx)
            for (int dy = -16; dy <= 16; ++dy) {
                int x = b[i].x + b[i].w / 2 + dx, y = b[i].y + b[i].h / 2 + dy;
                for (int bias = 0; bias < 4; ++bias) {
                    int a = model_code(x, y, 0) + ((bias & 1) ? 12 : -12);
                    int v = model_code(x, y, 1) + ((bias & 2) ? 12 : -12);
                    rf_contact_t contact = {0};
                    assert(!rf_contact(&contact, 1000, true, a - 40, v + 40));
                    assert(rf_contact(&contact, 8000, true, a + 40, v - 40));
                    u = initial;
                    rf_raw_point(&u, contact.a, contact.b);
                    assert(u.accepted == 1 && u.pressed == b[i].key);
                    assert(u.led_until > u.now && u.button_until > u.led_until);
                    assert(!rf_contact(&contact, 500000, true, 2500, 1000));
                    ++tested;
                }
            }
    }
    printf("%u synthetic off-centre taps on seven landscape keys passed.\n", tested);
}
static void touch(void) {
    rf_contact_t c = {0};
    assert(!rf_contact(&c, 0, true, 1200, 500));
    assert(!rf_contact(&c, 1100, true, 1100, 500));
    assert(rf_contact(&c, 6800, true, 1204, 502));
    assert(c.a == 1202 && c.b == 501);
    for (unsigned ms = 12; ms < 2200; ms += 4) assert(!rf_contact(&c, ms * 1000, true, 3000, 3500));
    assert(!rf_contact(&c, 2203000, false, 0, 0));
    assert(!rf_contact(&c, 2213000, true, 3300, 3100));
    assert(!rf_contact(&c, 2260000, false, 0, 0));
    assert(!rf_contact(&c, 2267000, true, 3300, 3100));
    assert(!rf_contact(&c, 2274000, true, 1200, 1200));
    assert(!rf_contact(&c, 2281000, true, 1201, 1199));
    assert(rf_contact(&c, 2288000, true, 1202, 1198));
    rf_config_t cfg;
    rf_defaults(&cfg);
    for (int i = 0; i < 4; i++) {
        int x = -1, y = -1;
        assert(rf_touch_map(&cfg.touch, 0, corners[i][0], corners[i][1], &x, &y));
        assert((i & 1 ? x > 280 : x < 40) && (i & 2 ? y > 205 : y < 38));
    }
    const int16_t flat[4][2] = {{50, 50}, {50, 50}, {50, 50}, {50, 50}};
    assert(!rf_calibrate(&cfg.touch, 0, flat));
    for (unsigned o = 0; o < 4; o++) {
        int16_t sample[4][2];
        for (unsigned j = 0; j < 4; j++) {
            int x = (j & 1) ? ((o & 1) ? 215 : 295) : 24;
            int y = (j & 2) ? ((o & 1) ? 295 : 215) : 24;
            int a = o == 0 ? x : o == 1 ? y : o == 2 ? 319 - x : 319 - y;
            int b = o == 0 ? y : o == 1 ? 239 - x : o == 2 ? 239 - y : x;
            sample[j][0] = 200 + 15 * b;
            sample[j][1] = 3700 - 11 * a;
        }
        rf_touch_t t = {0};
        assert(rf_calibrate(&t, o, sample) && t.swap && t.x1 < t.x0);
        int x, y;
        assert(rf_touch_map(&t, o, sample[0][0], sample[0][1], &x, &y));
        assert(abs(x - 24) < 2 && abs(y - 24) < 2);
        assert(!rf_touch_map(&t, o, 4100, 2100, &x, &y));
    }
    reset(RF_SIMULATOR);
    rf_raw_point(&u, 3494, 526); /* BL, menu */
    assert(u.page == RF_MENU);
    rf_raw_point(&u, 674, 370); /* TL, back */
    assert(u.page == RF_MAIN);
    rf_raw_point(&u, 3551, 3376); /* BR, raise reference */
    assert(u.cfg.ref_db == 18 && u.pressed == KEY_UP);
    rf_raw_point(&u, 701, 3399); /* TR, light */
    assert(u.cfg.brightness == 4);
}
static void key(rf_key_t target) {
    rf_button_t b[16];
    unsigned n = rf_buttons(&u, b);
    for (unsigned j = 0; j < n; j++) {
        if (b[j].key != target) continue;
        int previous = u.accepted;
        rf_tap(&u, b[j].x + b[j].w / 2, b[j].y + b[j].h / 2);
        assert(u.accepted == previous + 1u && u.pressed == target);
        return;
    }
    fprintf(stderr, "Missing key %d on page %d\n", target, u.page);
    abort();
}
static void interactions(void) {
    reset(RF_SIMULATOR);
    assert(rf_width(&u) == 320 && !u.paused && u.mode == RF_SPECTRUM);
    uint32_t series = u.series;
    for (int i = 0; i < 800; i++) step(i * 50);
    assert(u.count == RF_HIST_ROWS && u.row_serial == 800 && u.series == series);
    assert(rf_row(&u, 0)->ms - rf_row(&u, 64)->ms == 3200);
    key(KEY_FREEZE);
    unsigned last = u.row_serial;
    assert(u.paused && u.pressed && rf_before(u.now, u.button_until));
    step(42000);
    assert(!u.pressed && u.paused && last == u.row_serial);
    int peak = u.peak_db;
    key(KEY_SCALE);
    key(KEY_UP);
    key(KEY_UP);
    key(KEY_DOWN);
    assert(u.paused && u.cfg.ref_db == 18 && u.peak_db == peak && rf_range(&u) == 60);
    assert(u.series == series && last == u.row_serial);
    key(KEY_FREEZE);
    step(u.now + 50);
    assert(!u.paused && u.row_serial == last + 1);
    rf_tap(&u, 80, 92);
    assert(u.paused && u.probe && u.probe_row == -1 && u.probe_bin >= 60 && u.probe_bin <= 68);
    assert(u.cfg.center_khz == 2440000 && u.cfg.span_id == 0);
    rf_tap(&u, 80, 145);
    assert(u.probe_row == 16);
    key(KEY_FREEZE);
    assert(!u.probe && !u.paused);
    unsigned accepted = u.accepted;
    rf_tap(&u, 100, 10); /* header outside the light key does nothing */
    assert(u.accepted == accepted && u.page == RF_MAIN);
    key(KEY_MENU);
    key(KEY_HOME);
    key(KEY_MENU);
    key(KEY_LOCK);
    assert(u.locked);
    rf_tap(&u, 281, 210);
    assert(u.cfg.ref_db == 18);
    rf_boot_button(&u, 1200);
    assert(!u.locked);
    rf_boot_button(&u, 125);
    assert(u.paused);
    rf_boot_button(&u, 125);
    assert(!u.paused);
    rf_boot_button(&u, 5300);
    assert(u.page == RF_CAL);
    rf_boot_button(&u, 100);
    assert(u.page == RF_MAIN);
    key(KEY_MENU);
    key(KEY_FILES);
    key(KEY_RECORD);
    assert(u.request == RF_WRITE && u.sd == RF_SD_BUSY);
    u.request = RF_NO_SD_OP;
    rf_sd_event(&u, RF_SD_ERROR, 0);
    assert(u.diag.sd_errors == 1 && u.mode == RF_SPECTRUM && rf_ticking(&u));
    key(KEY_MENU);
    key(KEY_FILES);
    key(KEY_FILE);
    assert(u.mode == RF_PLAY && u.request == RF_READ);
    u.request = RF_NO_SD_OP;
    rf_sd_event(&u, RF_SD_READING, 4);
    rf_sd_event(&u, RF_SD_END, 4);
    assert(u.ended && u.paused);
    key(KEY_REWIND);
    assert(u.request == RF_RESTART && !u.paused);
    u.request = RF_NO_SD_OP;
    rf_sd_event(&u, RF_SD_READING, 4);
    rf_tick(&u, u.now + 100);
    assert(u.play_ms == 100);
    key(KEY_PLAY_SPEED);
    rf_tick(&u, u.now + 50);
    assert(u.play_ms == 200);
    key(KEY_PLAY_SPEED);
    rf_tick(&u, u.now + 51);
    assert(u.play_ms == 225);
    key(KEY_HOME);
    assert(u.mode == RF_SPECTRUM && u.request == RF_CLOSE);
    u.request = RF_NO_SD_OP;
    rf_sd_event(&u, RF_SD_IDLE, 4);
    key(KEY_MENU);
    key(KEY_FILES);
    key(KEY_FILE);
    u.request = RF_NO_SD_OP;
    rf_sd_event(&u, RF_SD_ERROR, 4);
    assert(u.mode == RF_SPECTRUM && rf_ticking(&u));
    key(KEY_MENU);
    key(KEY_SETTINGS);
    key(KEY_SYSTEM);
    key(KEY_DEFAULTS);
    key(KEY_RESET);
    assert(u.cfg.ref_db == 16 && rf_range(&u) == 40);
}
static void render(bool compare) {
    rf_prepare(&scene, &u);
    if (scene.overflow) {
        fprintf(stderr, "Layout overflow on page %u mode %u orientation %u\n", u.page, u.mode,
                u.cfg.orientation);
        abort();
    }
    if (!compare) return;
    rf_draw_strip(&scene, screen, 0, scene.h);
    for (int j = 0; j < scene.h; j += 7) rf_draw_strip(&scene, strips + j * scene.w, j, 7);
    assert(!memcmp(screen, strips, sizeof(screen)));
}
/* Compare an accepted press with the same resulting scene after its
 * highlight expires. The other button faces must not flash. */
static void field_highlights(void) {
    for (int palette = RF_DAY; palette <= RF_MONO; ++palette) {
            rf_button_t b[16];
            reset(RF_NORMAL);
            u.cfg.palette = palette;
            unsigned n = rf_buttons(&u, b);
            rf_ui_t initial = u;
            for (unsigned i = 0; i < n; ++i) {
                if (b[i].key == KEY_MENU || b[i].key == KEY_HIDE) continue;
                u = initial;
                rf_tick(&u, 100);
                key(b[i].key);
                assert(u.page == RF_MAIN && u.pressed == b[i].key);
                assert(u.button_until == 450 && u.led_until == 225);
                rf_tick(&u, 449);
                assert(u.pressed == b[i].key);
                render(true);
                rf_tick(&u, 450);
                assert(u.pressed == KEY_NONE);
                rf_prepare(&scene, &u);
                rf_draw_strip(&scene, strips, 0, scene.h);
                for (unsigned k = 0; k < n; ++k) {
                    int changed = 0;
                    for (int y = b[k].y; y < b[k].y + b[k].h; ++y)
                        for (int x = b[k].x; x < b[k].x + b[k].w; ++x) {
                            int pos = scene.w * y + x;
                            changed += screen[pos] != strips[pos];
                        }
                    assert(k == i ? changed > b[k].w * b[k].h / 2 : changed == 0);
                }
            }
        }
}
static void touch_feedback(void) {
    reset(RF_SIMULATOR);
    rf_tick(&u, 100);
    key(KEY_MENU);
    assert(u.pressed_page == RF_MAIN && u.page == RF_MENU);
    render(true);
    rf_tick(&u, u.now + 370);
    rf_prepare(&scene, &u);
    rf_draw_strip(&scene, strips, 0, scene.h);
    size_t top = RF_HEADER * scene.w;
    /* A tap on Menu highlights its title. It must not light Settings
     * underneath the finger when the new page appears. */
    assert(memcmp(screen, strips, top * sizeof(*screen)) != 0);
    assert(!memcmp(screen + top, strips + top, sizeof(screen) - top * sizeof(*screen)));
    key(KEY_HOME);
    key(KEY_FREEZE);
    key(KEY_UP);
    assert(u.pressed_page == RF_MAIN && u.cfg.ref_db == 18 && u.led_until > u.now);
    render(true);
    rf_tick(&u, u.now + 365);
    rf_prepare(&scene, &u);
    rf_draw_strip(&scene, strips, 0, scene.h);
    int start = (scene.h - RF_TOOLBAR) * scene.w;
    for (int j = 0; j < RF_TOOLBAR; j++) {
        assert(!memcmp(screen + start, strips + start, 256 * sizeof(*screen)));
        start += scene.w;
    }
    assert(screen[200 * 320 + 267] != strips[200 * 320 + 267]);
    while (u.cfg.ref_db < RF_MAX_REF) key(KEY_UP);
    assert(strstr(u.notice, "above scale"));
    key(KEY_UP);
    assert(u.cfg.ref_db == RF_MAX_REF && strstr(u.notice, "Highest"));
    render(true);
    while (u.cfg.ref_db > RF_MIN_REF) key(KEY_DOWN);
    key(KEY_DOWN);
    assert(u.cfg.ref_db == RF_MIN_REF && strstr(u.notice, "Lowest"));

    reset(RF_NORMAL);
    key(KEY_MENU);
    key(KEY_FILES);
    key(KEY_FILE);
    rf_sd_event(&u, RF_SD_READING, 1);
    rf_frame_t f;
    rf_synthetic(&f, 0, 2440000, 0);
    rf_ingest(&u, &f);
    rf_tick(&u, u.now + 260);
    assert(u.waiting_frame);
    key(KEY_DOWN);
    render(true);
    for (int x = 0; x < scene.w; x++) assert(scene.trace_y[x] < 0);
    f.ms = 500;
    f.power[100] = f.floor + 60;
    rf_ingest(&u, &f);
    assert(!u.waiting_frame && (f.flags & RF_BREAK));
    assert(u.count == 3 && !rf_row(&u, 1)->flags);
}
/* Hidden buttons give their area to the plot, and one key brings them back. */
static void hiding(void) {
    for (unsigned o = 0; o < 4; o++) {
        reset(RF_SIMULATOR);
        u.cfg.orientation = o;
        for (int i = 0; i < 200; i++) step(i * 50);
        rf_button_t b[16];
        unsigned end = rf_hist_end(&u), row = u.row_serial;
        key(KEY_HIDE);
        assert(u.cfg.hide && u.saved_pending && u.row_serial == row && !u.paused);
        assert(rf_buttons(&u, b) == 1 && b[0].key == KEY_HIDE);
        assert(rf_hist_end(&u) == rf_height(&u) && rf_hist_end(&u) > end);
        assert(rf_hist_end(&u) - rf_hist_top(&u) <= RF_HIST_ROWS);
        render(true);
        /* The old Menu area now selects a history row instead. */
        rf_tap(&u, 20, (int)rf_height(&u) - 10);
        assert(u.page == RF_MAIN && u.paused && u.probe && u.probe_row > 0);
        render(true);
        key(KEY_FREEZE);
        assert(!u.paused && u.cfg.hide);
        rf_boot_button(&u, 100);
        key(KEY_HIDE);
        assert(!u.cfg.hide && u.paused && rf_buttons(&u, b) == 7 && rf_hist_end(&u) == end);
        key(KEY_FREEZE);
        key(KEY_MENU);
        key(KEY_HOME);
        /* A replay can be restarted and closed without its own controls. */
        u.mode = RF_PLAY;
        key(KEY_HIDE);
        rf_sd_event(&u, RF_SD_END, 1);
        render(true);
        key(KEY_FREEZE);
        assert(u.request == RF_RESTART && !u.paused);
        rf_boot_button(&u, 1000);
        assert(u.mode == RF_SPECTRUM && u.cfg.hide);
        rf_config_t c = u.cfg;
        rf_defaults(&c);
        assert(!c.hide);
    }
}
static void layout(void) {
    for (unsigned o = 0; o < 4; o++)
        for (int mode = RF_SPECTRUM; mode <= RF_PLAY; mode++) {
            reset(RF_SIMULATOR);
            u.cfg.orientation = o;
            for (int i = 0; i < 145; i++) step(i * 50);
            u.mode = mode;
            for (unsigned page = 0; page <= RF_PANEL; page++) {
                u.page = page;
                render(o < 2);
                rf_button_t b[16];
                unsigned n = rf_buttons(&u, b);
                assert(n <= 16);
                for (unsigned i = 0; i < n; i++) {
                    assert(b[i].x >= 0 && b[i].y >= 0 && b[i].x + b[i].w <= scene.w &&
                           b[i].y + b[i].h <= scene.h);
                    assert(b[i].w >= 40 && b[i].h >= 40);
                    for (unsigned k = 0; k < i; k++)
                        assert(b[k].x >= b[i].x + b[i].w || b[i].x >= b[k].x + b[k].w ||
                               b[k].y >= b[i].y + b[i].h || b[i].y >= b[k].y + b[k].h);
                }
            }
            u.page = RF_MAIN;
            for (int palette = 0; palette <= RF_MONO; palette++) {
                u.cfg.palette = palette;
                u.cfg.overlay = RF_WIFI;
                u.cfg.hold = true;
                rf_tap(&u, 100, 91);
                render(true);
                key(KEY_FREEZE);
            }
        }
    for (int capacity = 0; capacity <= 2; capacity++) {
        rf_config_t c;
        rf_defaults(&c);
        rf_ui_init(&u, &c, capacity ? rows : NULL, capacity, RF_SIMULATOR);
        for (int i = 0; i < 200; i++) step(i * 50);
        assert(u.diag.low_memory && u.count == (unsigned)capacity);
        render(true);
    }
}
int main(void) {
    transforms();
    codecs();
    touch();
    interactions();
    field_targets();
    field_highlights();
    touch_feedback();
    hiding();
    layout();
    puts("Measurement, codecs, touch, UI, faults and rendering passed.");
}
