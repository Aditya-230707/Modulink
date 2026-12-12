#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RADIO_MAX_RESULTS 12
#define RADIO_MEDIA_PLAY_PAUSE 0x00cdu
typedef enum {
    RADIO_OFF, RADIO_STARTING, RADIO_IDLE, RADIO_SCANNING,
    RADIO_CONNECTING, RADIO_CONNECTED, RADIO_ERROR
} radio_state_t;

typedef struct {
    char name[33];
    int8_t rssi;
    bool available;
    bool secured;
} radio_peer_t;

typedef struct {
    radio_state_t wifi, ble;
    bool wifi_on;
    bool music_mode, music_ready;
    unsigned revision;
    int wifi_count, ble_count;
    radio_peer_t wifi_peers[RADIO_MAX_RESULTS];
    radio_peer_t ble_peers[RADIO_MAX_RESULTS];
    char wifi_name[33], ble_name[33], ip[16];
    char wifi_message[40], ble_message[40];
} radio_snapshot_t;

void radio_init(void);
void radio_snapshot(radio_snapshot_t *out);
void radio_tick(void);
void radio_wifi_toggle(void);
void radio_wifi_scan(void);
void radio_wifi_connect(int index, const char *password);
void radio_wifi_disconnect(void);
void radio_ble_scan(void);
void radio_ble_connect(int index);
void radio_ble_disconnect(void);

void radio_music_pair(void);
void radio_music_stop(void);
bool radio_music_send(uint16_t usage);
