#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Pure in-memory music display state; no audio is stored or transmitted. */
typedef enum {
    MUSIC_CMD_NONE = 0,
    MUSIC_CMD_PLAY,
    MUSIC_CMD_PAUSE,
    MUSIC_CMD_NEXT,
    MUSIC_CMD_PREVIOUS
} music_command_t;

typedef struct {
    char title[97];
    char artist[65];
    bool connected;
    bool playing;
    uint32_t elapsed_ms;
    uint32_t duration_ms;
    uint32_t revision;
} music_snapshot_t;

/* Initialize once during startup; caller owns synchronization if called
   from multiple FreeRTOS tasks. Transport binding is not implemented yet. */
void music_remote_init(void);
void music_remote_set_status(const char *title, const char *artist,
                             bool playing, uint32_t elapsed_ms,
                             uint32_t duration_ms);
void music_remote_disconnect(void);
music_snapshot_t music_remote_snapshot(void);
void music_remote_queue_command(music_command_t command);
music_command_t music_remote_take_command(void);
