/* SPDX-License-Identifier: GPL-3.0-or-later
 * ESP32-2432S028R. Do not copy this pin map to an S3. */
#pragma once
#include "ui.h"

enum {
    LCD_MOSI = 13,
    LCD_CLK = 14,
    LCD_CS = 15,
    LCD_DC = 2,
    LIGHT = 21,
    TP_CLK = 25,
    TP_MOSI = 32,
    TP_MISO = 39,
    TP_CS = 33,
    TP_IRQ = 36,
    BOOT_BUTTON = 0,
    LED_R = 4,
    LED_G = 16,
    LED_B = 17,
    CARD_MOSI = 23,
    CARD_MISO = 19,
    CARD_CLK = 18,
    CARD_CS = 5
};
void rf_board_start(bool radio_ok, bool nvs_ok);
bool rf_panel_open(void);
bool rf_panel_update(rf_ui_t *ui);
uint8_t rf_panel_madctl(const rf_config_t *cfg);
void rf_card_step(rf_ui_t *ui);
void rf_card_record(rf_ui_t *ui, const rf_frame_t *frame);
