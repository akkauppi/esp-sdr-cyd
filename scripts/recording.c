/* SPDX-License-Identifier: GPL-3.0-or-later
 * Local streaming inspection and prefix recovery. Use the same decoder as
 * device playback. Neither damaged data nor holes are replaced by fake rows. */
#include "stream.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    bool recover = argc == 4 && !strcmp(argv[1], "--recover");
    if (argc != 2 && !recover) {
        fputs("Usage: scripts/recording.sh [--recover NEW.RFS] INPUT.RFS\n", stderr);
        return 2;
    }
    const char *path = argv[argc - 1];
    FILE *source = fopen(path, "rb");
    if (!source) {
        perror("Could not read recording");
        return 2;
    }
    FILE *copy = NULL;
    rf_reader_t reader = {0};
    uint8_t bytes[RF_RECORD_SIZE];
    uint64_t count = 0, drops = 0, invalid = 0, marks = 0, clips = 0, breaks = 0, partial = 0;
    int status = 0;
    for (;;) {
        size_t used = fread(bytes, 1, sizeof(bytes), source);
        if (ferror(source)) {
            perror("Read error");
            status = 2;
            break;
        }
        if (!used && count) break;
        rf_frame_t frame;
        if (!rf_stream_decode(&reader, &frame, bytes, used)) {
            fprintf(stderr, "%s at byte %" PRIu64 ". Stopped before this row.\n",
                    used == sizeof(bytes) ? "Invalid record" : "Incomplete or empty record",
                    count * sizeof(bytes));
            status = 1;
            break;
        }
        if (recover) {
            if (!copy) {
                /* C11 exclusive create also protects a source path or symlink. */
                copy = fopen(argv[2], "wbx");
                if (!copy) {
                    perror("Cannot create new destination");
                    status = 2;
                    break;
                }
            }
            if (fwrite(bytes, 1, sizeof(bytes), copy) != sizeof(bytes)) {
                perror("Write error");
                status = 2;
                break;
            }
        }
        count++;
        drops += frame.lost;
        invalid += !(frame.flags & RF_VALID);
        marks += !!frame.mark;
        clips += !!(frame.flags & RF_CLIP);
        partial += !!(frame.flags & RF_PARTIAL);
        breaks += !!(frame.flags & RF_BREAK);
    }
    if (fclose(source)) status = 2;
    if (copy && fclose(copy)) {
        perror("Could not close new destination");
        status = 2;
    }
    if (status == 2) {
        if (copy) fputs("Incomplete destination. Check before use.\n", stderr);
        return status;
    }
    printf("source=%s records=%" PRIu64 " last_ms=%" PRIu32 " gaps=%" PRIu64 " invalid=%" PRIu64
           " partial=%" PRIu64 " clipped=%" PRIu64 " dropped=%" PRIu64 " marks=%" PRIu64 "\n",
           !count       ? "unknown"
           : reader.sim ? "simulation"
                        : "measurement",
           count, reader.last, breaks, invalid, partial, clips, drops, marks);
    if (copy) fprintf(stderr, "Copied %" PRIu64 " verified rows into a new file.\n", count);
    return status;
}
