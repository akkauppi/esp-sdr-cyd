/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "measurement.h"

#define RF_RECORD_SIZE (48 + RF_BINS)
#define RF_CONFIG_SIZE 48
#define RF_MIN_REF     4
#define RF_MAX_REF     60

enum rf_mode { RF_SPECTRUM, RF_PLAY };
enum rf_overlay { RF_NONE, RF_WIFI, RF_BLE, RF_CLOCK };
enum rf_palette { RF_DAY, RF_NIGHT, RF_MONO };
typedef struct {
    int16_t x0, x1, y0, y1; /* controller units at landscape display edges */
    uint8_t swap;
} rf_touch_t;
typedef struct {
    uint32_t center_khz;
    rf_touch_t touch;
    uint8_t brightness, palette, orientation, invert, bgr, mirror;
    uint8_t span_id, scale, ref_db, average, hold, speed, overlay, hide;
} rf_config_t;

uint32_t rf_crc32(const void *src, size_t n);
void rf_record_encode(const rf_frame_t *frame, uint8_t *dest);
bool rf_record_decode(rf_frame_t *frame, const uint8_t *src, size_t n);
void rf_defaults(rf_config_t *cfg);
void rf_config_encode(const rf_config_t *cfg, uint8_t *bytes);
bool rf_config_decode(rf_config_t *cfg, const uint8_t *bytes, size_t n);
bool rf_touch_map(const rf_touch_t *t, unsigned orientation, int u, int v, int *x, int *y);
bool rf_calibrate(rf_touch_t *result, unsigned orientation, const int16_t raw[4][2]);
