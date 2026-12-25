/* SPDX-License-Identifier: GPL-3.0-or-later
 * Lazy SPI3 worker. Only bounded copies on the live path. No filesystem calls
 * there, no raw capture buffers or identifiers, no card format operation. */
#include "rf_board.h"
#include "stream.h"
#if defined(RF_CARD_HOST_TEST) && !defined(ESP_PLATFORM)
#include "rf_card_host.h"
#else
#define ROOT "/sd"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_vfs_fat.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

#define DEPTH 6
typedef struct {
    uint32_t id;
    rf_sd_op_t op; /* RF_NO_SD_OP transports one processed frame */
    unsigned number;
    rf_frame_t frame;
} request_t;
typedef struct {
    uint32_t id;
    rf_sd_status_t status;
    unsigned number;
    bool row;
    rf_frame_t frame;
} result_t;
static QueueHandle_t jobs, events;
static TaskHandle_t task;
/* Only the worker touches these objects. */
static sdmmc_card_t *card;
static bool bus, reading, writing;
static int fd = -1;
static unsigned number;
static uint32_t generation;
static rf_reader_t reader;
static uint8_t record[RF_RECORD_SIZE];

static bool unmount(void) {
    bool ok = true;
    if (fd >= 0) {
        if (writing && fsync(fd)) ok = false;
        if (close(fd)) ok = false;
        fd = -1;
    }
    writing = reading = false;
    if (card) {
        if (esp_vfs_fat_sdcard_unmount(ROOT, card) != ESP_OK) ok = false;
        card = NULL;
    }
    if (bus) {
        if (spi_bus_free(SPI3_HOST) == ESP_OK)
            bus = false;
        else
            ok = false;
    }
    return ok;
}
static bool mount_card(void) {
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    host.max_freq_khz = 10000;
    spi_bus_config_t pins = {.mosi_io_num = CARD_MOSI,
                             .miso_io_num = CARD_MISO,
                             .sclk_io_num = CARD_CLK,
                             .quadwp_io_num = -1,
                             .quadhd_io_num = -1,
                             .max_transfer_sz = 4096};
    if (!bus && spi_bus_initialize(SPI3_HOST, &pins, SPI_DMA_CH_AUTO) != ESP_OK) return false;
    bus = true;
    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = SPI3_HOST;
    dev.gpio_cs = CARD_CS;
    esp_vfs_fat_sdmmc_mount_config_t opts = {.format_if_mount_failed = false, .max_files = 2};
    sdmmc_card_t *found = NULL;
    if (esp_vfs_fat_sdspi_mount(ROOT, &host, &dev, &opts, &found) != ESP_OK) return false;
    card = found;
    return true;
}
static unsigned choose(rf_sd_op_t op, unsigned current) {
    if (op == RF_RESTART) return current;
    DIR *dir = opendir(ROOT);
    if (!dir) return 0;
    rf_file_list_t list = {0};
    unsigned scans = 0;
    int err;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            err = errno;
            break;
        }
        rf_consider_file(&list, current, rf_file_number(entry->d_name));
        if (!(++scans % 64)) vTaskDelay(1);
    }
    if (closedir(dir) || err) return 0;
    if (op == RF_WRITE) return list.last == 9999 ? 0 : list.last + 1;
    if (op == RF_PREVIOUS) return list.prev ? list.prev : list.last;
    if (op == RF_NEXT) return list.next ? list.next : list.first;
    return list.last;
}
static bool begin(const request_t *req) {
    if (!mount_card()) return false;
    number = choose(req->op, req->number);
    if (!number || number > 9999) return false;
    char path[24];
    snprintf(path, sizeof(path), ROOT "/RF%04u.RFS", number);
    bool write_new = req->op == RF_WRITE;
    fd = open(path, write_new ? (O_CREAT | O_EXCL | O_WRONLY) : O_RDONLY, 0600);
    if (fd < 0) return false;
    reader = (rf_reader_t){0};
    writing = write_new;
    reading = !writing;
    return true;
}
static void report(rf_sd_status_t status) {
    result_t result = {.id = generation, .number = number, .status = status};
    while (!xQueueSend(events, &result, pdMS_TO_TICKS(40))) {
        if (uxQueueMessagesWaiting(jobs)) break;
    }
}
static void file_error(void) {
    unmount();
    report(RF_SD_ERROR);
}
static void worker_step(void) {
    request_t req;
    static uint32_t base;
    static unsigned written;
    if (xQueueReceive(jobs, &req, reading ? 0 : portMAX_DELAY)) {
        if (req.op != RF_NO_SD_OP) {
            generation = req.id;
            written = 0;
            if (!unmount()) {
                report(RF_SD_ERROR);
                return;
            }
            if (req.op == RF_CLOSE) {
                report(RF_SD_IDLE);
                return;
            }
            if (!begin(&req)) {
                file_error();
                return;
            }
            report(reading ? RF_SD_READING : RF_SD_WRITING);
        } else if (writing && generation == req.id) {
            if (!written) base = req.frame.ms;
            req.frame.ms -= base;
            rf_record_encode(&req.frame, record);
            if (req.frame.ms > INT32_MAX || write(fd, record, sizeof(record)) != sizeof(record) ||
                (!(++written % 16) && fsync(fd)))
                file_error();
        }
        return;
    }
    if (!reading) return;
    if (!uxQueueSpacesAvailable(events)) {
        vTaskDelay(pdMS_TO_TICKS(6));
        return;
    }
    result_t result = {.id = generation, .number = number, .row = true};
    ssize_t n = read(fd, record, sizeof(record));
    if (n == 0 && reader.started) {
        report(unmount() ? RF_SD_END : RF_SD_ERROR);
    } else if (n != (ssize_t)sizeof(record) ||
               !rf_stream_decode(&reader, &result.frame, record, sizeof(record))) {
        file_error();
    } else
        xQueueSend(events, &result, 0); /* sole producer */
}
static void worker(void *arg) {
    (void)arg;
    for (;;) worker_step();
}
static bool start_worker(void) {
    if (task) return true;
    if (heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL) < 22000) return false;
    jobs = xQueueCreate(DEPTH + 1, sizeof(request_t));
    events = xQueueCreate(DEPTH, sizeof(result_t));
    if (jobs && events && xTaskCreate(worker, "rf_sd", 5632, NULL, 1, &task) == pdPASS) return true;
    if (jobs) vQueueDelete(jobs);
    if (events) vQueueDelete(events);
    events = jobs = NULL;
    task = NULL;
    return false;
}
static uint16_t lost;
void rf_card_record(rf_ui_t *u, const rf_frame_t *f) {
    request_t req = {.id = u->storage_id, .frame = *f};
    req.frame.lost = lost;
    if (!jobs || uxQueueSpacesAvailable(jobs) <= 1 || !xQueueSend(jobs, &req, 0)) {
        u->diag.drops++;
        if (lost < UINT16_MAX) ++lost;
    } else
        lost = 0;
}
void rf_card_step(rf_ui_t *u) {
    if (u->request) {
        request_t req = {.op = u->request, .id = u->storage_id, .number = u->file_id};
        if (!start_worker()) {
            u->request = RF_NO_SD_OP;
            rf_sd_event(u, RF_SD_ERROR, u->file_id);
            return;
        }
        if (!xQueueSend(jobs, &req, 0)) return;
        lost = 0;
        u->request = RF_NO_SD_OP;
    }
    if (!task) return;
    if (u->page == RF_INFO || u->page == RF_INFO2 || u->diag.lines % 32 == 0)
        u->diag.sd_stack = uxTaskGetStackHighWaterMark(task);
    result_t e;
    for (int i = 0; i < DEPTH && xQueuePeek(events, &e, 0); i++) {
        if (e.id == u->storage_id && e.row && u->mode == RF_PLAY && (!rf_ticking(u) || e.frame.ms > u->play_ms))
            return;
        if (!xQueueReceive(events, &e, 0) || e.id != u->storage_id) continue;
        if (!e.row) {
            rf_sd_event(u, e.status, e.number);
            if (e.status == RF_SD_READING) continue;
            return;
        }
        if (u->mode == RF_PLAY && u->sd == RF_SD_READING) rf_ingest(u, &e.frame);
    }
}
