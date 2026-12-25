/* SPDX-License-Identifier: GPL-3.0-or-later
 * Synchronous substitutes for the FreeRTOS queues and the card mount layer.
 * The product's actual worker, file I/O and parser run in a temporary directory. */
#pragma once
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define ROOT             "."
#define pdMS_TO_TICKS(n) (n)
enum {
    ESP_OK = 0,
    SPI3_HOST = 1,
    SPI_DMA_CH_AUTO = 3,
    MALLOC_CAP_8BIT = 1,
    MALLOC_CAP_INTERNAL = 2,
    portMAX_DELAY = 5000,
    pdPASS = 1
};
typedef int sdmmc_card_t;
typedef struct {
    int slot, max_freq_khz;
} sdmmc_host_t;
typedef struct {
    int host_id, gpio_cs;
} sdspi_device_config_t;
typedef struct {
    bool format_if_mount_failed;
    unsigned max_files;
} esp_vfs_fat_sdmmc_mount_config_t;
typedef struct {
    int mosi_io_num, miso_io_num, sclk_io_num, quadwp_io_num, quadhd_io_num, max_transfer_sz;
} spi_bus_config_t;
#define SDSPI_HOST_DEFAULT()          ((sdmmc_host_t){0})
#define SDSPI_DEVICE_CONFIG_DEFAULT() ((sdspi_device_config_t){0})
static bool card_present = true;
static bool write_short, fail_sync;
static unsigned ram = 94000;
static int device;
static int esp_vfs_fat_sdspi_mount(const char *root, sdmmc_host_t *h, sdspi_device_config_t *s,
                                   esp_vfs_fat_sdmmc_mount_config_t *opts, sdmmc_card_t **out) {
    assert(!opts->format_if_mount_failed && !strcmp(root, "."));
    assert(h->slot == SPI3_HOST && s->gpio_cs == CARD_CS);
    if (!card_present) return -1;
    *out = &device;
    return 0;
}
static int esp_vfs_fat_sdcard_unmount(const char *root, sdmmc_card_t *dev) {
    assert(!strcmp(root, ROOT) && dev == &device);
    return 0;
}
static int spi_bus_initialize(int host, spi_bus_config_t *pins, int dma) {
    assert(host == SPI3_HOST && pins->miso_io_num == CARD_MISO && dma == SPI_DMA_CH_AUTO);
    return 0;
}
static int spi_bus_free(int host) {
    assert(host == SPI3_HOST);
    return 0;
}
static size_t heap_caps_get_free_size(unsigned caps) {
    (void)caps;
    return ram;
}
static ssize_t test_write(int h, const void *data, size_t n) {
    if (!card_present) {
        errno = EIO;
        return -1;
    }
    return write(h, data, write_short ? n / 2 : n);
}
static int test_sync(int h) {
    if (!card_present || fail_sync) {
        errno = EIO;
        return -1;
    }
    return fsync(h);
}
#define write test_write
#define fsync test_sync

typedef struct {
    unsigned used, capacity, size;
    unsigned char bytes[];
} *QueueHandle_t;
typedef void *TaskHandle_t;
static QueueHandle_t xQueueCreate(unsigned count, unsigned size) {
    QueueHandle_t q = calloc(1, sizeof(*q) + count * size);
    assert(q);
    q->capacity = count;
    q->size = size;
    return q;
}
static unsigned uxQueueSpacesAvailable(QueueHandle_t q) {
    return q->capacity - q->used;
}
static unsigned uxQueueMessagesWaiting(QueueHandle_t q) {
    return q->used;
}
static bool xQueueSend(QueueHandle_t q, const void *data, unsigned ms) {
    (void)ms;
    if (!uxQueueSpacesAvailable(q)) return false;
    memcpy(q->bytes + q->size * q->used++, data, q->size);
    return true;
}
static bool xQueuePeek(QueueHandle_t q, void *data, unsigned ms) {
    (void)ms;
    if (!q->used) return false;
    memcpy(data, q->bytes, q->size);
    return true;
}
static bool xQueueReceive(QueueHandle_t q, void *data, unsigned ms) {
    if (!xQueuePeek(q, data, ms)) return false;
    --q->used;
    memmove(q->bytes, q->bytes + q->size, q->size * q->used);
    return true;
}
static void vQueueDelete(QueueHandle_t q) {
    free(q);
}
static int xTaskCreate(void (*entry)(void *), const char *name, int size, void *arg, int priority,
                       TaskHandle_t *task) {
    assert(entry && name && size >= 4096 && !arg && priority == 1);
    *task = &device;
    return pdPASS;
}
static int uxTaskGetStackHighWaterMark(TaskHandle_t task) {
    assert(task);
    return 1234;
}
static void vTaskDelay(int ticks) {
    (void)ticks;
}
