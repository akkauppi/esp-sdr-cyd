/* SPDX-License-Identifier: GPL-3.0-or-later
 * Run only in the fresh test directory created by scripts/test.sh. */
#define RF_CARD_HOST_TEST 1
#include "../main/targets/esp32/rf_storage.c"
#include <sys/stat.h>
#include "synthetic.h"

static rf_ui_t u;
static rf_row_t rows[RF_HIST_ROWS];
static rf_frame_t frame;

static void complete(rf_key_t key) {
    rf_press(&u, key);
    assert(u.request != RF_NO_SD_OP);
    rf_card_step(&u);
    if (task) worker_step();
    rf_card_step(&u);
}
static void store(unsigned i) {
    rf_synthetic(&frame, i * 50, 2440000, 0);
    frame.ms = 14000 + i * 50;
    frame.mark = i == 2 ? 1 : 0;
    rf_card_record(&u, &frame);
}
static void check_alone(void) {
    assert(!reading && !writing && !bus && !card && fd < 0);
    assert(u.mode == RF_SPECTRUM && rf_ticking(&u));
}
static void playback(void) {
    complete(KEY_FILE);
    assert(u.mode == RF_PLAY && u.sd == RF_SD_READING && u.file_id == 1);
    /* Prefetch while paused. The queue stays bounded. */
    rf_press(&u, KEY_FREEZE);
    assert(u.paused);
    for (int j = 0; j < 20; j++) {
        worker_step();
        rf_card_step(&u);
    }
    assert(!u.count && events->used == DEPTH);
    rf_press(&u, KEY_FREEZE);
    rf_card_step(&u);
    assert(u.count == 1 && u.frame.ms == 0);
    for (int j = 1; j <= 5; j++) {
        rf_tick(&u, u.now + 50);
        worker_step();
        rf_card_step(&u);
        assert(u.frame.ms == (unsigned)j * 50);
        if (j == 2) assert(u.frame.mark == 1); /* reserved byte survives the file */
    }
    assert(!u.ended);
    rf_tick(&u, u.now + 100);
    worker_step();
    rf_card_step(&u);
    assert(u.ended && u.paused && u.frame.lost == 1 && u.frame.ms == 350);
    assert(rf_row(&u, 1)->flags == 0);
    complete(KEY_REWIND);
    assert(!u.paused && u.sd == RF_SD_READING);
    worker_step();
    rf_card_step(&u);
    assert(u.frame.ms == 0);
    /* Leave a prefetched result in the queue, then leave replay. */
    worker_step();
    complete(KEY_HOME);
    check_alone();
    assert(u.sd == RF_SD_IDLE && u.mode == RF_SPECTRUM && !u.count);
}
int main(void) {
    rf_config_t cfg;
    rf_defaults(&cfg);
    rf_ui_init(&u, &cfg, rows, RF_HIST_ROWS, RF_NORMAL);
    assert(!task && !card);
    ram = 1000;
    complete(KEY_RECORD);
    assert(!task && u.sd == RF_SD_ERROR);
    ram = 90000;
    card_present = false;
    complete(KEY_RECORD);
    assert(task && u.sd == RF_SD_ERROR);
    check_alone();
    card_present = true;
    complete(KEY_RECORD);
    assert(u.sd == RF_SD_WRITING && u.file_id == 1);
    for (unsigned j = 0; j <= DEPTH; j++) store(j);
    assert(u.diag.drops == 1 && lost == 1 && jobs->used == DEPTH);
    worker_step();
    store(7);
    assert(!lost && jobs->used == DEPTH);
    rf_press(&u, KEY_RECORD);
    rf_card_step(&u);
    assert(jobs->used == DEPTH + 1);
    while (jobs->used) worker_step();
    rf_card_step(&u);
    check_alone();
    struct stat st;
    assert(stat("RF0001.RFS", &st) == 0 && st.st_size == 7 * RF_RECORD_SIZE);
    playback();
    complete(KEY_RECORD);
    assert(u.sd == RF_SD_WRITING && u.file_id == 2);
    store(0);
    worker_step();
    card_present = false;
    store(1);
    worker_step();
    rf_card_step(&u);
    assert(u.sd == RF_SD_ERROR);
    check_alone();
    card_present = true;
    complete(KEY_RECORD);
    assert(u.file_id == 3);
    write_short = true;
    store(0);
    worker_step();
    rf_card_step(&u);
    write_short = false;
    assert(u.sd == RF_SD_ERROR);
    check_alone();
    complete(KEY_FILE);
    assert(u.sd == RF_SD_READING);
    worker_step();
    rf_card_step(&u);
    assert(u.sd == RF_SD_ERROR);
    check_alone();
    complete(KEY_RECORD);
    assert(u.file_id == 4);
    for (int i = 0; i < 16; i++) {
        store(i);
        fail_sync = i == 15;
        worker_step();
        rf_card_step(&u);
    }
    fail_sync = false;
    assert(u.sd == RF_SD_ERROR);
    check_alone();
    /* A corrupted record is never turned into a row of zeros. */
    int f = open("RF0004.RFS", O_WRONLY);
    assert(f >= 0 && write(f, "ERR", 3) == 3 && !close(f));
    complete(KEY_FILE);
    worker_step();
    rf_card_step(&u);
    assert(u.sd == RF_SD_ERROR && u.file_id == 4);
    check_alone();
    complete(KEY_NEXT_FILE);
    assert(u.file_id == 1 && u.sd == RF_SD_READING);
    complete(KEY_PREV_FILE);
    assert(u.file_id == 4 && u.sd == RF_SD_READING);
    complete(KEY_HOME);
    check_alone();
    assert(!stat("RF0001.RFS", &st) && st.st_size == 7 * RF_RECORD_SIZE);
    vQueueDelete(events);
    vQueueDelete(jobs);
    puts(
        "SD worker with simulated hardware passed read, write, rewind, overflow, removal, CRC and sync failure.");
}
