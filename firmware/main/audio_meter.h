#pragma once
#include <stdbool.h>
#include <stdint.h>

/* UI-task-owned microphone meter; never stores or transmits recordings. */
typedef struct {
    bool running;
    bool has_signal;
    bool error;
    unsigned level;
    int dbfs;
    unsigned revision;
} audio_snapshot_t;

bool audio_start(void);
void audio_stop(void);
void audio_tick(void);
audio_snapshot_t audio_snapshot(void);
