#include "music_remote.h"
#include <string.h>

/* Single-threaded reference state machine. Add FreeRTOS synchronization
   before wiring to HTTP server task + UI task. */
static music_snapshot_t state;
static music_command_t pending;

static void copy_field(char *dst, unsigned capacity, const char *src)
{
    if (!src) src = "";
    unsigned i = 0;
    while (src[i] && i + 1 < capacity) {
        unsigned char c = (unsigned char)src[i];
        /* Initial display font is ASCII-only; normalize unsupported bytes. */
        dst[i] = (c >= 32 && c <= 126) ? (char)c : '?';
        i++;
    }
    dst[i] = '\0';
}

void music_remote_init(void)
{
    memset(&state, 0, sizeof(state));
    pending = MUSIC_CMD_NONE;
}

void music_remote_set_status(const char *title, const char *artist,
                             bool playing, uint32_t elapsed_ms,
                             uint32_t duration_ms)
{
    copy_field(state.title, sizeof(state.title), title);
    copy_field(state.artist, sizeof(state.artist), artist);
    state.connected = true;
    state.playing = playing;
    state.elapsed_ms = elapsed_ms;
    state.duration_ms = duration_ms;
    state.revision++;
}

void music_remote_disconnect(void)
{
    state.connected = false;
    state.playing = false;
    state.revision++;
}

music_snapshot_t music_remote_snapshot(void) { return state; }

void music_remote_queue_command(music_command_t command)
{
    if (command >= MUSIC_CMD_PLAY && command <= MUSIC_CMD_PREVIOUS)
        pending = command;
}

music_command_t music_remote_take_command(void)
{
    music_command_t result = pending;
    pending = MUSIC_CMD_NONE;
    return result;
}
