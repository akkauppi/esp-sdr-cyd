/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "ui.h"

#define RF_MAX_ITEMS  144
#define RF_TEXT_BYTES 1450
typedef struct {
    uint16_t bg, surface, key, key2, text, soft, line, grid, trace, under, accent, warn, danger, dark;
    uint16_t water[128];
} rf_theme_t;
typedef struct {
    int16_t x, y, w, h;
    uint16_t color, at;
    uint8_t kind, size;
} rf_item_t;
typedef struct {
    rf_theme_t colors;
    const rf_ui_t *ui;
    rf_item_t items[RF_MAX_ITEMS];
    char chars[RF_TEXT_BYTES];
    uint16_t used, length;
    int w, h, top, bottom, floor_y, threshold_y, hist, hist_end;
    int16_t trace_y[320], hold_y[320];
    uint8_t bin[320], in_band[320];
    uint8_t theme_id;
    bool graph, overflow;
} rf_scene_t;

/* Prepare one immutable scene per refresh, then stream it in small DMA strips.
 * Each pixel is byte-swapped RGB565 to match the panel's wire order. */
void rf_prepare(rf_scene_t *s, const rf_ui_t *u);
void rf_draw_strip(const rf_scene_t *s, uint16_t *pixels, int start, int rows);
int rf_text_width(const char *text, unsigned size);
