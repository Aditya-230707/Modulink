#pragma once
/* Proposed UI data contract for a future asynchronous Spotify bridge client.
 * This header does not make network requests or control Spotify. */
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MUSIC_OFFLINE = 0,
    MUSIC_CONNECTING,
    MUSIC_READY,
    MUSIC_NOT_PLAYING,
    MUSIC_AUTH_REQUIRED,
    MUSIC_UNAVAILABLE,
    MUSIC_RATE_LIMITED
} music_status_t;

typedef enum {
    MUSIC_CMD_PLAY = 0,
    MUSIC_CMD_PAUSE,
    MUSIC_CMD_NEXT,
    MUSIC_CMD_PREVIOUS
} music_command_t;

typedef struct {
    music_status_t status;
    bool playing;
    char title[96];
    char artist[96];
    uint32_t progress_ms;
    uint32_t duration_ms;
    uint32_t revision;
} music_snapshot_t;
