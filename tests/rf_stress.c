/* SPDX-License-Identifier: GPL-3.0-or-later
 * Repeatable interactions across simulated time rollover, held contacts, menu
 * transitions, pauses, settings reloads, memory pressure and failed card I/O.
 * Run on the host. This never talks to a device. */
#include "display.h"
#include "input.h"
#include "synthetic.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static rf_ui_t ui;
static rf_scene_t scene;
static rf_row_t history[RF_HIST_ROWS];
static uint16_t band[320 * 8];
static uint32_t state = 0xeffa3391U;

static uint32_t next_random(void) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
static void render(unsigned step) {
    rf_prepare(&scene, &ui);
    if (scene.overflow) {
        fprintf(stderr, "Overflow step %u page %u mode %u orientation %u notice %s key %d\n", step, ui.page,
                ui.mode, ui.cfg.orientation, ui.notice, ui.pressed);
        abort();
    }
    assert(scene.h * scene.w == 76800);
    rf_draw_strip(&scene, band, (next_random() % (scene.h / 8)) * 8, 8);
}

static void contacts(void) {
    rf_contact_t c = {0};
    uint32_t now = UINT32_MAX - 3900;
    assert(!rf_contact(&c, now, true, 3551, 3376));
    now += 7600;
    assert(rf_contact(&c, now, true, 3555, 3376));
    for (unsigned j = 0; j < 800; j++) {
        now += 4100;
        assert(!rf_contact(&c, now, j % 8 != 0, 250, 1000));
    }
    assert(!rf_contact(&c, now + 36000, false, 0, 0));
    assert(!rf_contact(&c, now + 48000, true, 674, 370));
    assert(rf_contact(&c, now + 54500, true, 674, 370));
}

static void settings(void) {
    uint8_t bytes[RF_CONFIG_SIZE], check[RF_CONFIG_SIZE];
    rf_config_t c;
    rf_config_encode(&ui.cfg, bytes);
    assert(rf_config_decode(&c, bytes, sizeof(bytes)));
    rf_config_encode(&c, check);
    assert(!memcmp(bytes, check, sizeof(bytes)));
    bytes[next_random() % sizeof(bytes)] ^= 1u << (next_random() % 8);
    assert(!rf_config_decode(&c, bytes, sizeof(bytes)));
    assert(c.ref_db == 16 && !c.orientation);
}
static void test_user(unsigned which) {
    rf_config_t c;
    rf_defaults(&c);
    c.orientation = (which >> 1) & 3;
    c.palette = which % 3;
    c.overlay = which % 4;
    c.scale = (which / 3) % 3;
    c.span_id = (which * 5) % RF_SPANS;
    c.hold = which % 2;
    c.speed = (which / 4) % 3;
    c.hide = (which / 5) % 2;
    unsigned capacity = which % 6 == 0 ? 0 : which % 6 == 1 ? 9 : RF_HIST_ROWS;
    rf_ui_init(&ui, &c, capacity ? history : NULL, capacity, RF_SIMULATOR);
    ui.now = UINT32_MAX - 11000u;
    rf_tick(&ui, ui.now);
    for (unsigned j = 0; j < 1600; j++) {
        uint32_t v = next_random();
        rf_tick(&ui, ui.now + (v % 201));
        if (rf_ticking(&ui) && ui.mode == RF_SPECTRUM) {
            rf_frame_t f;
            rf_synthetic(&f, ui.now, rf_view_center(&ui), rf_view_span(&ui));
            f.ms = ui.now;
            rf_ingest(&ui, &f);
        }
        rf_button_t b[16];
        unsigned count = rf_buttons(&ui, b);
        assert(count <= 16);
        uint32_t accepted = ui.accepted;
        if (ui.locked && (v & 3))
            rf_boot_button(&ui, 1100);
        else if (ui.page == RF_CAL && (v & 3))
            rf_raw_point(&ui, next_random() % 4096, next_random() % 4096);
        else if (v % 19 == 0)
            rf_boot_button(&ui, (uint32_t[]){25, 190, 1150, 3020, 5220}[next_random() % 5]);
        else if (count && v % 8 < 5) {
            rf_button_t key = b[next_random() % count];
            rf_tap(&ui, key.x + next_random() % key.w, key.y + next_random() % key.h);
        } else {
            int x = (int)(next_random() % (rf_width(&ui) + 6)) - 3;
            int y = (int)(next_random() % (rf_height(&ui) + 6)) - 3;
            rf_tap(&ui, x, y);
        }
        assert(ui.accepted - accepted <= 1);
        if (ui.request) {
            ui.request = RF_NO_SD_OP;
            rf_sd_event(&ui, RF_SD_ERROR, 0);
        }
        assert(ui.page <= RF_PANEL && ui.mode <= RF_PLAY);
        assert(ui.cfg.span_id < RF_SPANS && ui.frame.span_id < RF_SPANS);
        assert(ui.cfg.ref_db >= RF_MIN_REF && ui.cfg.ref_db <= RF_MAX_REF);
        assert(ui.count <= ui.capacity && !rf_row(&ui, ui.count));
        assert(!ui.count || rf_row(&ui, 0));
        assert(!ui.probe || (ui.paused && ui.probe_bin < RF_BINS));
        if ((j % 13) == 0) settings();
        render(1600 * which + j);
    }
}
int main(void) {
    contacts();
    for (unsigned run = 0; run < 24; run++) test_user(run);
    puts("38,400 deterministic input steps, settings reloads and timer rollover passed.");
    return 0;
}
