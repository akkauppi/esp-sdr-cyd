/* SPDX-License-Identifier: GPL-3.0-or-later
 * Common ILI9341/ST7789 commands and SPI strip transport adapted from
 * andrewsharmon's esp-sdr-art CYD backend. The native panel has 320 rows. */
#include "rf_board.h"
#include <string.h>
#include "display.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define ROWS  8
#define BYTES (320 * ROWS * sizeof(uint16_t))
static rf_scene_t scene;
static uint16_t *stripe[2];
static SemaphoreHandle_t available;
static esp_lcd_panel_io_handle_t io;
static int last_mad = -1, last_invert = -1, last_light = -1;
static bool pwm, bus_up, scroll;
static unsigned offset, serial;

uint8_t rf_panel_madctl(const rf_config_t *c) {
    static const uint8_t rotation[] = {0x20, 0x40, 0xe0, 0x80};
    return (rotation[c->orientation] ^ (c->mirror ? 0x40 : 0)) | (c->bgr ? 8 : 0);
}
static bool transfer_done(esp_lcd_panel_io_handle_t handle, esp_lcd_panel_io_event_data_t *evt, void *arg) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(available, &woken);
    return woken == pdTRUE;
}
static bool param(uint8_t command, const void *data, size_t n) {
    return esp_lcd_panel_io_tx_param(io, command, data, n) == ESP_OK;
}
static void backlight(unsigned level) {
    static const uint16_t duty[] = {20, 85, 250, 610, 1023};
    if ((int)level == last_light) return;
    if (pwm && (ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty[level]) != ESP_OK ||
                ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0) != ESP_OK))
        pwm = false;
    if (!pwm) {
        gpio_reset_pin(LIGHT);
        gpio_set_direction(LIGHT, GPIO_MODE_OUTPUT);
        gpio_set_level(LIGHT, 1);
    }
    last_light = level;
}
static void light_init(void) {
    gpio_set_direction(LIGHT, GPIO_MODE_OUTPUT);
    gpio_set_level(LIGHT, 0);
    ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE,
                                 .duty_resolution = LEDC_TIMER_10_BIT,
                                 .timer_num = LEDC_TIMER_0,
                                 .freq_hz = 12000,
                                 .clk_cfg = LEDC_AUTO_CLK};
    ledc_channel_config_t light = {.gpio_num = LIGHT,
                                   .speed_mode = LEDC_LOW_SPEED_MODE,
                                   .channel = LEDC_CHANNEL_0,
                                   .timer_sel = LEDC_TIMER_0,
                                   .duty = 0};
    pwm = ledc_timer_config(&timer) == ESP_OK && ledc_channel_config(&light) == ESP_OK;
}
static bool wait_idle(void) {
    if (!xSemaphoreTake(available, pdMS_TO_TICKS(100))) return false;
    bool ok = xSemaphoreTake(available, pdMS_TO_TICKS(100));
    xSemaphoreGive(available);
    if (ok) xSemaphoreGive(available);
    return ok;
}
bool rf_panel_open(void) {
    if (!bus_up) {
        light_init();
        spi_bus_config_t bus = {.mosi_io_num = LCD_MOSI,
                                .miso_io_num = -1,
                                .sclk_io_num = LCD_CLK,
                                .quadwp_io_num = -1,
                                .quadhd_io_num = -1,
                                .max_transfer_sz = BYTES + 16};
        if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;
        bus_up = true;
    }
    if (!available) available = xSemaphoreCreateCounting(2, 2);
    if (!available || !wait_idle()) return false;
    if (!io) {
        esp_lcd_panel_io_spi_config_t cfg = {.cs_gpio_num = LCD_CS,
                                             .dc_gpio_num = LCD_DC,
                                             .spi_mode = 0,
                                             .pclk_hz = 40000000,
                                             .trans_queue_depth = 4,
                                             .on_color_trans_done = transfer_done,
                                             .lcd_cmd_bits = 8,
                                             .lcd_param_bits = 8};
        if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &cfg, &io) != ESP_OK) return false;
    }
    for (int i = 0; i < 2; ++i) {
        if (!stripe[i]) stripe[i] = heap_caps_malloc(BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!stripe[i]) return false;
    }
    last_mad = last_invert = -1;
    scroll = false;
    if (!param(0x01, NULL, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(150));
    if (!param(0x11, NULL, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(120));
    uint8_t format = 0x55;
    if (!param(0x3a, &format, 1) || !param(0x13, NULL, 0) || !param(0x29, NULL, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
    return true;
}
static bool draw(int start, int end, int dest, int w) {
    int last = dest + end - start - 1;
    uint8_t x[] = {0, 0, (w - 1) >> 8, w - 1}, y[] = {dest >> 8, dest, last >> 8, last};
    if (!param(0x2a, x, 4) || !param(0x2b, y, 4)) return false;
    for (int row = start, k = 0; row < end; row += ROWS, k ^= 1) {
        int n = end - row < ROWS ? end - row : ROWS;
        if (!xSemaphoreTake(available, pdMS_TO_TICKS(100))) return false;
        rf_draw_strip(&scene, stripe[k], row, n);
        if (w != scene.w) {
            for (int j = 1; j < n; j++)
                memmove(stripe[k] + j * w, stripe[k] + j * scene.w, w * sizeof(uint16_t));
        }
        if (esp_lcd_panel_io_tx_color(io, row == start ? 0x2c : 0x3c, stripe[k], w * n * 2) != ESP_OK) {
            xSemaphoreGive(available);
            return false;
        }
    }
    return wait_idle();
}
static bool scroll_to(unsigned row) {
    uint8_t start[] = {row >> 8, row};
    return param(0x37, start, 2);
}
static bool region(unsigned top, unsigned end) {
    unsigned area = end - top, foot = 320 - end;
    uint8_t bounds[] = {top >> 8, top, area >> 8, area, foot >> 8, foot};
    offset = 0;
    return param(0x33, bounds, 6) && scroll_to(top);
}
bool rf_panel_update(rf_ui_t *u) {
    uint8_t mad = rf_panel_madctl(&u->cfg);
    bool next_scroll = u->page == RF_MAIN && u->cfg.orientation == 1 && u->mode == RF_SPECTRUM && !*u->notice;
    bool full = u->dirty == RF_REDRAW_FULL || u->page != RF_MAIN || next_scroll != scroll ||
                mad != last_mad || u->row_serial - serial > 1;
    if (scroll && !next_scroll && !region(0, 320)) return false;
    scroll = u->diag.scroll = next_scroll;
    if (last_mad != mad) {
        if (!param(0x36, &mad, 1)) return false;
        last_mad = mad;
    }
    if (last_invert != u->cfg.invert) {
        if (!param(u->cfg.invert ? 0x21 : 0x20, NULL, 0)) return false;
        last_invert = u->cfg.invert;
    }
    rf_prepare(&scene, u);
    unsigned top = rf_hist_top(u), end = rf_hist_end(u);
    bool changed = serial != u->row_serial;
    if (full) {
        if (scroll && !region(top, end)) return false;
        if (!draw(0, scene.h, 0, scene.w)) return false;
    } else {
        if (scroll && changed) {
            offset = offset ? offset - 1 : end - top - 1;
            if (!draw(top, top + 1, top + offset, scene.w) || !scroll_to(top + offset)) return false;
        }
        /* Leave the axes, icons and fixed controls in the LCD's GRAM.
         * All changes to them (including changing span) request a full frame. */
        if (!draw(0, RF_HEADER, 0, rf_header_end(u))) return false;
        int bottom = !scroll && changed ? scene.hist_end : (int)top;
        if (!draw(scene.top, bottom, scene.top, scene.w)) return false;
    }
    backlight(u->cfg.brightness);
    serial = u->row_serial;
    u->dirty = RF_REDRAW_NONE;
    return true;
}
