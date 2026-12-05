#include "wireless.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"

static radio_snapshot_t status;
static SemaphoreHandle_t lock;
static bool nvs_ok, wifi_initialized, wifi_setup_attempted, ble_initialized, ble_ready;
static uint8_t own_addr;
static uint16_t ble_handle = BLE_HS_CONN_HANDLE_NONE;
static int64_t wifi_deadline;
static wifi_ap_record_t aps[RADIO_MAX_RESULTS];
static ble_addr_t peers[RADIO_MAX_RESULTS];

static void enter(void) { xSemaphoreTake(lock, portMAX_DELAY); }
static void leave(void) { xSemaphoreGive(lock); }
static void changed(void) { status.revision++; }
static void wifi_state(radio_state_t state, const char *message)
{
    status.wifi = state;
    snprintf(status.wifi_message, sizeof(status.wifi_message), "%s", message);
    changed();
}
static void ble_state(radio_state_t state, const char *message)
{
    status.ble = state;
    snprintf(status.ble_message, sizeof(status.ble_message), "%s", message);
    changed();
}

void radio_init(void)
{
    lock = xSemaphoreCreateMutex();
    configASSERT(lock);
    // Never erase an existing user's NVS automatically.
    nvs_ok = nvs_flash_init() == ESP_OK;
    wifi_state(RADIO_OFF, "Wifi off");
    ble_state(RADIO_OFF, "BLE idle");
}

void radio_snapshot(radio_snapshot_t *out)
{
    enter();
    *out = status;
    leave();
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t count = RADIO_MAX_RESULTS;
        // Driver scan memory is released by get_ap_records (or clear on failure).
        esp_err_t rc = esp_wifi_scan_get_ap_records(&count, aps);
        if (rc != ESP_OK) esp_wifi_clear_ap_list();
        enter();
        if (status.wifi_on && status.wifi == RADIO_SCANNING) {
            status.wifi_count = rc == ESP_OK ? count : 0;
            for (int i = 0; i < status.wifi_count; i++) {
                radio_peer_t *p = &status.wifi_peers[i];
                memset(p, 0, sizeof(*p));
                memcpy(p->name, aps[i].ssid, 32);
                p->rssi = aps[i].rssi;
                p->secured = aps[i].authmode != WIFI_AUTH_OPEN;
                p->available = p->name[0] &&
                    (aps[i].authmode == WIFI_AUTH_OPEN ||
                     aps[i].authmode == WIFI_AUTH_WPA2_PSK ||
                     aps[i].authmode == WIFI_AUTH_WPA_WPA2_PSK ||
                     aps[i].authmode == WIFI_AUTH_WPA3_PSK ||
                     aps[i].authmode == WIFI_AUTH_WPA2_WPA3_PSK);
            }
            wifi_state(rc == ESP_OK ? RADIO_IDLE : RADIO_ERROR,
                       rc == ESP_OK ? (count ? "Select your network" : "No networks found") : "Scan failed");
        }
        leave();
    } else {
        enter();
        if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED &&
            status.wifi_on && status.wifi == RADIO_CONNECTING) {
            ESP_LOGI("MODULINK_WIFI", "Wi-Fi link established; waiting for DHCP");
            wifi_state(RADIO_CONNECTING, "Getting IP address...");
        } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP &&
            status.wifi_on && status.wifi == RADIO_CONNECTING) {
            const ip_event_got_ip_t *e = data;
            snprintf(status.ip, sizeof(status.ip), IPSTR, IP2STR(&e->ip_info.ip));
            wifi_state(RADIO_CONNECTED, "Connected");
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED &&
                   status.wifi_on &&
                   (status.wifi == RADIO_CONNECTING || status.wifi == RADIO_CONNECTED)) {
            const wifi_event_sta_disconnected_t *event = data;
            char message[40];
            unsigned reason = event ? (unsigned)event->reason : 0;
            snprintf(message, sizeof(message), "Disconnected (reason %u)", reason);
            ESP_LOGW("MODULINK_WIFI", "Station disconnected, reason %u", reason);
            status.ip[0] = 0;
            wifi_state(RADIO_ERROR, message);
        }
        leave();
    }
}

static esp_err_t wifi_setup(void)
{
    if (!nvs_ok) return ESP_FAIL;
    if (wifi_initialized) return ESP_OK;
    if (wifi_setup_attempted) return ESP_FAIL;
    wifi_setup_attempted = true;
    esp_err_t rc = esp_netif_init();
    if (rc != ESP_OK) return rc;
    rc = esp_event_loop_create_default();
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_STATE) return rc;
    if (!esp_netif_create_default_wifi_sta()) return ESP_FAIL;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    rc = esp_wifi_init(&cfg);
    if (rc != ESP_OK) return rc;
    // Credentials are session-only; no plaintext Wi-Fi password in NVS.
    if ((rc = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) return rc;
    if ((rc = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) return rc;
    if ((rc = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL)) != ESP_OK) return rc;
    if ((rc = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL)) != ESP_OK) return rc;
    wifi_initialized = true;
    return ESP_OK;
}

void radio_wifi_toggle(void)
{
    enter();
    bool on = status.wifi_on;
    radio_state_t state = status.wifi;
    leave();
    // Avoid stopping the driver while an asynchronous scan is completing.
    if (state == RADIO_SCANNING || state == RADIO_STARTING) return;
    if (on) {
        enter();
        status.wifi_on = false;
        status.wifi_count = 0;
        status.ip[0] = status.wifi_name[0] = 0;
        wifi_state(RADIO_OFF, "Wifi off");
        leave();
        esp_err_t rc = esp_wifi_stop();
        if (rc != ESP_OK) {
            enter(); status.wifi_on = true; wifi_state(RADIO_ERROR, "Stop failed"); leave();
        }
        return;
    }
    esp_err_t rc = wifi_setup();
    if (rc == ESP_OK) rc = esp_wifi_start();
    enter();
    status.wifi_on = rc == ESP_OK;
    wifi_state(rc == ESP_OK ? RADIO_IDLE : RADIO_ERROR,
               rc == ESP_OK ? "Ready to scan" : "Wifi init failed; reboot");
    leave();
}

void radio_wifi_scan(void)
{
    enter();
    if (!status.wifi_on || status.wifi == RADIO_SCANNING ||
        status.wifi == RADIO_CONNECTING || status.wifi == RADIO_CONNECTED) {
        leave(); return;
    }
    status.wifi_count = 0;
    wifi_state(RADIO_SCANNING, "Scanning...");
    leave();
    // Passive scan: ordinary network discovery, no disruptive frames.
    wifi_scan_config_t scan = { .scan_type = WIFI_SCAN_TYPE_PASSIVE };
    if (esp_wifi_scan_start(&scan, false) != ESP_OK) {
        enter(); wifi_state(RADIO_ERROR, "Scan failed"); leave();
    }
}

void radio_wifi_connect(int index, const char *password)
{
    enter();
    if (!status.wifi_on || (status.wifi != RADIO_IDLE && status.wifi != RADIO_ERROR) ||
        index < 0 || index >= status.wifi_count || !status.wifi_peers[index].available) {
        wifi_state(RADIO_ERROR, "Rescan and select Wi-Fi");
        leave(); return;
    }
    wifi_config_t cfg = {0};
    size_t len = strlen(password);
    bool secured = status.wifi_peers[index].secured;
    if (secured && (len < 8 || len > 63)) {
        wifi_state(RADIO_ERROR, "Password needs 8-63 chars");
        leave(); return;
    }
    memcpy(cfg.sta.ssid, aps[index].ssid, sizeof(cfg.sta.ssid));
    if (secured) memcpy(cfg.sta.password, password, len);
    // Match the chosen security level; never fall back to an open network
    // when the user selected a secured one.
    cfg.sta.threshold.authmode = aps[index].authmode == WIFI_AUTH_WPA3_PSK
        ? WIFI_AUTH_WPA3_PSK : (secured ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN);
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.pmf_cfg.required = aps[index].authmode == WIFI_AUTH_WPA3_PSK;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    // Start on the discovered channel but allow a fresh SSID scan for secured
    // hotspots. A hotspot can change its BSSID between discovery and joining.
    cfg.sta.channel = aps[index].primary;
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    cfg.sta.failure_retry_cnt = 2;
    cfg.sta.bssid_set = !secured;
    if (cfg.sta.bssid_set)
        memcpy(cfg.sta.bssid, aps[index].bssid, sizeof(cfg.sta.bssid));
    ESP_LOGI("MODULINK_WIFI", "Join: channel=%u authmode=%d RSSI=%d",
             (unsigned)aps[index].primary, (int)aps[index].authmode,
             (int)aps[index].rssi);
    snprintf(status.wifi_name, sizeof(status.wifi_name), "%s", status.wifi_peers[index].name);
    status.ip[0] = 0;
    wifi_deadline = esp_timer_get_time() + 40000000LL;
    wifi_state(RADIO_CONNECTING, "Connecting...");
    leave();
    // Diagnostic baseline: keep the radio awake while testing association.
    // This increases power consumption; revisit after hotspot testing.
    esp_err_t ps_rc = esp_wifi_set_ps(WIFI_PS_NONE);
    if (ps_rc != ESP_OK)
        ESP_LOGW("MODULINK_WIFI", "Power-save setting failed: %s", esp_err_to_name(ps_rc));
    esp_err_t rc = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    // Wipe our temporary copy even if configuration fails.
    volatile unsigned char *p = (volatile unsigned char *)&cfg;
    for (size_t i = 0; i < sizeof(cfg); i++) p[i] = 0;
    if (rc == ESP_OK) rc = esp_wifi_connect();
    if (rc != ESP_OK) {
        ESP_LOGW("MODULINK_WIFI", "Join start failed: %s", esp_err_to_name(rc));
        enter(); wifi_state(RADIO_ERROR, "Connect failed"); leave();
    }
}

void radio_wifi_disconnect(void)
{
    enter();
    if (status.wifi != RADIO_CONNECTED && status.wifi != RADIO_CONNECTING) {
        leave(); return;
    }
    status.ip[0] = status.wifi_name[0] = 0;
    wifi_state(RADIO_IDLE, "Disconnected");
    leave();
    esp_wifi_disconnect();
}

void radio_tick(void)
{
    enter();
    bool timeout = status.wifi == RADIO_CONNECTING && esp_timer_get_time() >= wifi_deadline;
    if (timeout) wifi_state(RADIO_ERROR, "Connection timed out");
    leave();
    if (timeout) esp_wifi_disconnect();
}

static int ble_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields fields = {0};
        if (ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data)) return 0;
        enter();
        if (status.ble != RADIO_SCANNING) { leave(); return 0; }
        int i;
        for (i = 0; i < status.ble_count; i++) {
            if (peers[i].type == event->disc.addr.type &&
                !memcmp(peers[i].val, event->disc.addr.val, 6)) break;
        }
        if (i == RADIO_MAX_RESULTS) { leave(); return 0; }
        radio_peer_t *p = &status.ble_peers[i];
        if (i == status.ble_count) {
            peers[i] = event->disc.addr;
            memset(p, 0, sizeof(*p));
            snprintf(p->name, sizeof(p->name), "BLE %02X%02X%02X",
                     peers[i].val[2], peers[i].val[1], peers[i].val[0]);
            status.ble_count++;
        }
        if (fields.name && fields.name_len) {
            size_t n = fields.name_len > 32 ? 32 : fields.name_len;
            memcpy(p->name, fields.name, n);
            p->name[n] = 0;
        }
        p->rssi = event->disc.rssi;
        if (event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
            event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) p->available = true;
        leave();
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        enter();
        if (status.ble == RADIO_SCANNING)
            ble_state(RADIO_IDLE, status.ble_count ? "Select your BLE device" : "No BLE devices found");
        leave();
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        enter();
        if (event->connect.status == 0) {
            ble_handle = event->connect.conn_handle;
            ble_state(RADIO_CONNECTED, "BLE link connected");
        } else {
            ble_handle = BLE_HS_CONN_HANDLE_NONE;
            ble_state(RADIO_ERROR, "BLE connect failed");
        }
        leave();
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        enter();
        ble_handle = BLE_HS_CONN_HANDLE_NONE;
        status.ble_name[0] = 0;
        ble_state(RADIO_IDLE, "BLE disconnected");
        leave();
        return 0;
    default: return 0;
    }
}

static void ble_reset(int reason)
{
    (void)reason;
    enter();
    ble_ready = false;
    ble_handle = BLE_HS_CONN_HANDLE_NONE;
    ble_state(RADIO_ERROR, "BLE reset");
    leave();
}

static void ble_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (!rc) rc = ble_hs_id_infer_auto(0, &own_addr);
    enter();
    ble_ready = rc == 0;
    ble_state(ble_ready ? RADIO_IDLE : RADIO_ERROR, ble_ready ? "Ready to scan" : "BLE address failed");
    leave();
    if (rc == 0) radio_ble_scan();
}

static void ble_host(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void radio_ble_scan(void)
{
    enter();
    if (status.ble == RADIO_SCANNING || status.ble == RADIO_STARTING ||
        status.ble == RADIO_CONNECTING || status.ble == RADIO_CONNECTED) { leave(); return; }
    bool initialized = ble_initialized, ready = ble_ready;
    leave();
    if (!initialized) {
        enter(); ble_state(RADIO_STARTING, "Starting BLE..."); leave();
        if (!nvs_ok || nimble_port_init() != ESP_OK) {
            enter(); ble_state(RADIO_ERROR, "BLE init failed"); leave(); return;
        }
        ble_hs_cfg.sync_cb = ble_sync;
        ble_hs_cfg.reset_cb = ble_reset;
        enter(); ble_initialized = true; leave();
        nimble_port_freertos_init(ble_host);
        return; // The host sync callback starts discovery.
    }
    if (!ready) return;
    enter();
    status.ble_count = 0;
    ble_state(RADIO_SCANNING, "Scanning for BLE...");
    leave();
    struct ble_gap_disc_params params = { .passive = 0, .filter_duplicates = 0 };
    if (ble_gap_disc(own_addr, 5000, &params, ble_event, NULL)) {
        enter(); ble_state(RADIO_ERROR, "BLE scan failed"); leave();
    }
}

void radio_ble_connect(int index)
{
    enter();
    if (!ble_ready || (status.ble != RADIO_IDLE && status.ble != RADIO_ERROR) ||
        index < 0 || index >= status.ble_count || !status.ble_peers[index].available) {
        leave(); return;
    }
    ble_addr_t addr = peers[index];
    snprintf(status.ble_name, sizeof(status.ble_name), "%s", status.ble_peers[index].name);
    ble_state(RADIO_CONNECTING, "Connecting...");
    leave();
    if (ble_gap_connect(own_addr, &addr, 15000, NULL, ble_event, NULL)) {
        enter(); ble_state(RADIO_ERROR, "BLE connect failed"); leave();
    }
}

void radio_ble_disconnect(void)
{
    enter();
    radio_state_t state = status.ble;
    uint16_t handle = ble_handle;
    leave();
    if (state == RADIO_CONNECTING) ble_gap_conn_cancel();
    else if (state == RADIO_CONNECTED) ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
}
