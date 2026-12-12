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
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "host/ble_store.h"
#include "os/os_mbuf.h"

void ble_store_config_init(void);

static radio_snapshot_t status;
static SemaphoreHandle_t lock;
static bool nvs_ok, wifi_initialized, wifi_setup_attempted, ble_initialized, ble_ready;
static uint8_t own_addr;
static uint16_t ble_handle = BLE_HS_CONN_HANDLE_NONE;
static int64_t wifi_deadline, wifi_retry_at;
static uint16_t music_report_handle;
static bool music_subscribed, music_encrypted, music_release_pending;
static int64_t music_release_at;
static void music_advertise(void);
static void music_tick(void);
static unsigned wifi_retries;
#define WIFI_MAX_JOIN_RETRIES 2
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
    esp_err_t rc = nvs_flash_init();
    nvs_ok = rc == ESP_OK;
    if (!nvs_ok)
        ESP_LOGE("MODULINK_WIFI", "NVS init failed: %s", esp_err_to_name(rc));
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
        // Drain the driver's scan results even if the scan was cancelled.
        const wifi_event_sta_scan_done_t *event = data;
        enter();
        esp_err_t rc = esp_wifi_scan_get_ap_records(&count, aps);
        if (rc != ESP_OK) esp_wifi_clear_ap_list();
        if (event && event->status != 0) rc = ESP_FAIL;
        ESP_LOGI("MODULINK_WIFI", "Active scan: %s, results=%u",
                 esp_err_to_name(rc), rc == ESP_OK ? (unsigned)count : 0);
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
            wifi_retry_at = 0;
            ESP_LOGI("MODULINK_WIFI", "Wi-Fi link established; waiting for DHCP");
            wifi_state(RADIO_CONNECTING, "Getting IP address...");
        } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP &&
            status.wifi_on && status.wifi == RADIO_CONNECTING) {
            const ip_event_got_ip_t *e = data;
            snprintf(status.ip, sizeof(status.ip), IPSTR, IP2STR(&e->ip_info.ip));
            wifi_retry_at = 0;
            wifi_state(RADIO_CONNECTED, "Connected");
            ESP_LOGI("MODULINK_WIFI", "DHCP acquired IP address");
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED &&
                   status.wifi_on &&
                   (status.wifi == RADIO_CONNECTING || status.wifi == RADIO_CONNECTED)) {
            const wifi_event_sta_disconnected_t *event = data;
            char message[40];
            unsigned reason = event ? (unsigned)event->reason : 0;
            snprintf(message, sizeof(message), "Disconnected (reason %u)", reason);
            ESP_LOGW("MODULINK_WIFI", "Station disconnected, reason %u", reason);
            status.ip[0] = 0;
            // Retry only transient discovery/authentication timeouts during
            // a user-initiated join. Do not retry rejected credentials.
            int64_t now = esp_timer_get_time();
            if (status.wifi == RADIO_CONNECTING &&
                (reason == WIFI_REASON_NO_AP_FOUND || reason == WIFI_REASON_AUTH_EXPIRE) &&
                (wifi_retry_at != 0 || wifi_retries < WIFI_MAX_JOIN_RETRIES) &&
                now + 1000000LL < wifi_deadline) {
                if (wifi_retry_at == 0) {
                    wifi_retries++;
                    wifi_retry_at = now + 1000000LL;
                }
                snprintf(message, sizeof(message), "Retrying Wi-Fi (%u/%u)", wifi_retries,
                         (unsigned)WIFI_MAX_JOIN_RETRIES);
                wifi_state(RADIO_CONNECTING, message);
            } else {
                wifi_retry_at = 0;
                wifi_state(RADIO_ERROR, message);
            }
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
        wifi_retry_at = 0;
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
    if (rc != ESP_OK)
        ESP_LOGE("MODULINK_WIFI", "Wi-Fi start failed: %s", esp_err_to_name(rc));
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
    // Active discovery uses ordinary Wi-Fi probe requests.
    wifi_scan_config_t scan = { .scan_type = WIFI_SCAN_TYPE_ACTIVE };
    esp_err_t rc = esp_wifi_scan_start(&scan, false);
    if (rc != ESP_OK) {
        ESP_LOGW("MODULINK_WIFI", "Scan start failed: %s", esp_err_to_name(rc));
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
    // Serialize new BLE discovery/connection attempts with Wi-Fi joining.
    // A scan normally lasts five seconds; let it finish rather than cancelling
    // a host operation from another task.
    if (status.ble == RADIO_SCANNING || status.ble == RADIO_STARTING ||
        status.ble == RADIO_CONNECTING) {
        wifi_state(RADIO_ERROR, "BLE busy; retry Wi-Fi");
        leave(); return;
    }
    wifi_config_t cfg = {0};
    size_t len = password ? strlen(password) : 0;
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
    // Scan all channels afresh for secured hotspots. Preserve the selected
    // BSSID for open networks so a same-name AP is not silently substituted.
    cfg.sta.channel = 0;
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
    wifi_retries = 0;
    wifi_retry_at = 0;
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
    wifi_retry_at = 0;
    wifi_state(RADIO_IDLE, "Disconnected");
    leave();
    esp_wifi_disconnect();
}

void radio_tick(void)
{
    music_tick();
    enter();
    int64_t now = esp_timer_get_time();
    bool timeout = status.wifi == RADIO_CONNECTING && now >= wifi_deadline;
    bool retry = status.wifi == RADIO_CONNECTING && !timeout &&
                 wifi_retry_at != 0 && now >= wifi_retry_at;
    unsigned attempt = wifi_retries;
    if (timeout) {
        wifi_retry_at = 0;
        wifi_state(RADIO_ERROR, "Connection timed out");
    } else if (retry) {
        wifi_retry_at = 0;
        wifi_state(RADIO_CONNECTING, "Connecting...");
    }
    leave();
    if (timeout) esp_wifi_disconnect();
    else if (retry) {
        ESP_LOGI("MODULINK_WIFI", "Fresh connection attempt %u/%u",
                 attempt, (unsigned)WIFI_MAX_JOIN_RETRIES);
        esp_err_t rc = esp_wifi_connect();
        if (rc != ESP_OK) {
            ESP_LOGW("MODULINK_WIFI", "Retry start failed: %s", esp_err_to_name(rc));
            enter();
            wifi_retry_at = 0;
            wifi_state(RADIO_ERROR, "Connect failed");
            leave();
        }
    }
}

/* HID over GATT, consumer-control only. No keyboard or audio streaming. */
static const uint8_t music_map[] = {
    0x05,0x0c, 0x09,0x01, 0xa1,0x01, 0x85,0x01,
    0x15,0x00, 0x26,0xff,0x03, 0x19,0x00, 0x2a,0xff,0x03,
    0x75,0x10, 0x95,0x01, 0x81,0x00, 0xc0
};
static const uint8_t hid_info[] = {0x11,0x01,0x00,0x02};
static const uint8_t report_ref[] = {1,1};
static const uint8_t zero_report[] = {0,0};
static int music_access(uint16_t conn, uint16_t attr,
                        struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn; (void)attr;
    uintptr_t kind = (uintptr_t)arg;
    if (kind == 4) {
        uint8_t value;
        if (OS_MBUF_PKTLEN(ctxt->om) != 1 ||
            os_mbuf_copydata(ctxt->om, 0, 1, &value) || value > 1)
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        return 0; // HID suspend/exit suspend; no background reports.
    }
    const uint8_t *data = kind == 1 ? hid_info : kind == 2 ? music_map :
                          kind == 3 ? report_ref : zero_report;
    size_t len = kind == 1 ? sizeof(hid_info) : kind == 2 ? sizeof(music_map) : 2;
    return os_mbuf_append(ctxt->om, data, len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}
static const struct ble_gatt_dsc_def music_descriptors[] = {
    { .uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ | BLE_ATT_F_READ_ENC,
      .access_cb = music_access, .arg = (void *)3 },
    {0}
};
static const struct ble_gatt_chr_def music_chars[] = {
    { .uuid = BLE_UUID16_DECLARE(0x2a4a), .access_cb = music_access, .arg = (void *)1,
      .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC },
    { .uuid = BLE_UUID16_DECLARE(0x2a4b), .access_cb = music_access, .arg = (void *)2,
      .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC },
    { .uuid = BLE_UUID16_DECLARE(0x2a4c), .access_cb = music_access, .arg = (void *)4,
      .flags = BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC },
    { .uuid = BLE_UUID16_DECLARE(0x2a4d), .access_cb = music_access,
      .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_NOTIFY,
      .descriptors = music_descriptors, .val_handle = &music_report_handle },
    {0}
};
static const struct ble_gatt_svc_def music_services[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x1812),
      .characteristics = music_chars },
    {0}
};

static void music_refresh(void)
{
    status.music_ready = status.music_mode && status.ble == RADIO_CONNECTED &&
                         music_encrypted && music_subscribed;
    changed();
}
static int music_notify(uint16_t handle, uint16_t usage)
{
    uint8_t bytes[] = {usage & 0xff, usage >> 8};
    struct os_mbuf *om = ble_hs_mbuf_from_flat(bytes, sizeof(bytes));
    if (!om) return BLE_HS_ENOMEM;
    return ble_gatts_notify_custom(handle, music_report_handle, om);
}
bool radio_music_send(uint16_t usage)
{
    /* Android media remotes use the consumer-page Play/Pause toggle (0xCD). */
    if (usage != RADIO_MEDIA_PLAY_PAUSE && usage != 0xb0 && usage != 0xb1 &&
        usage != 0xb5 && usage != 0xb6 &&
        usage != 0xe9 && usage != 0xea) return false;
    enter();
    if (!status.music_ready || music_release_pending) { leave(); return false; }
    uint16_t handle = ble_handle;
    music_release_pending = true;
    music_release_at = esp_timer_get_time() + 60000;
    leave();
    int rc = music_notify(handle, usage);
    if (rc) {
        enter(); music_release_pending = false; leave();
        ESP_LOGW("MODULINK_MUSIC", "Report failed: %d", rc);
        return false;
    }
    ESP_LOGI("MODULINK_MUSIC", "Media usage sent: 0x%04x", (unsigned)usage);
    return true;
}
static void music_tick(void)
{
    enter();
    if (!music_release_pending || esp_timer_get_time() < music_release_at) {
        leave(); return;
    }
    uint16_t handle = ble_handle;
    bool ready = status.music_ready;
    leave();
    int rc = ready ? music_notify(handle, 0) : 0;
    enter();
    if (ble_handle == handle) {
        music_release_pending = rc != 0 && status.music_ready;
        music_release_at = esp_timer_get_time() + 60000;
    }
    leave();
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
    case BLE_GAP_EVENT_CONNECT: {
        enter();
        if (event->connect.status == 0) {
            ble_handle = event->connect.conn_handle;
            ESP_LOGI("MODULINK_BLE", "Connected: handle=%u", (unsigned)ble_handle);
            ble_state(RADIO_CONNECTED, status.music_mode ? "Pairing music remote" : "BLE link connected");
            music_subscribed = music_encrypted = false;
            music_release_pending = false;
            music_refresh();
        } else {
            ble_handle = BLE_HS_CONN_HANDLE_NONE;
            status.music_mode = false;
            ble_state(RADIO_ERROR, "BLE connect failed");
        }
        bool secure = status.music_mode && event->connect.status == 0;
        leave();
        if (secure) {
            int rc = ble_gap_security_initiate(event->connect.conn_handle);
            ESP_LOGI("MODULINK_MUSIC", "Security request: %d", rc);
        }
        return 0;
    }
    case BLE_GAP_EVENT_ENC_CHANGE: {
        struct ble_gap_conn_desc desc;
        bool encrypted = event->enc_change.status == 0 &&
            ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0 && desc.sec_state.encrypted;
        enter();
        if (status.music_mode && ble_handle == event->enc_change.conn_handle) {
            music_encrypted = encrypted;
            music_refresh();
        }
        leave();
        return 0;
    }
    case BLE_GAP_EVENT_SUBSCRIBE:
        enter();
        if (status.music_mode && ble_handle == event->subscribe.conn_handle &&
            event->subscribe.attr_handle == music_report_handle) {
            music_subscribed = event->subscribe.cur_notify;
            music_refresh();
        }
        leave();
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        enter();
        if (status.music_mode && status.ble == RADIO_STARTING) {
            status.music_mode = false;
            ble_state(RADIO_IDLE, "Music advertising ended");
        }
        leave();
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW("MODULINK_BLE", "Disconnected: reason=0x%X (%d)",
                 (unsigned int)event->disconnect.reason,
                 event->disconnect.reason);
        enter();
        ble_handle = BLE_HS_CONN_HANDLE_NONE;
        status.ble_name[0] = 0;
        status.music_mode = false;
        music_subscribed = music_encrypted = music_release_pending = false;
        music_refresh();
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
    status.music_mode = false;
    music_subscribed = music_encrypted = music_release_pending = false;
    music_refresh();
    ble_state(RADIO_ERROR, "BLE reset");
    leave();
}

static void ble_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (!rc) rc = ble_hs_id_infer_auto(0, &own_addr);
    enter();
    ble_ready = rc == 0;
    bool pairing = status.music_mode;
    ble_state(ble_ready ? RADIO_IDLE : RADIO_ERROR, ble_ready ? "Ready to scan" : "BLE address failed");
    leave();
    if (rc == 0) { if (pairing) music_advertise(); else radio_ble_scan(); }
}

static void ble_host(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool ble_start_host(void)
{
    if (!nvs_ok || nimble_port_init() != ESP_OK) return false;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("MODULINK Music");
    int rc = ble_gatts_count_cfg(music_services);
    if (!rc) rc = ble_gatts_add_svcs(music_services);
    if (rc) { ESP_LOGE("MODULINK_MUSIC", "HID registration failed: %d", rc); nimble_port_deinit(); return false; }
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
    ble_hs_cfg.sync_cb = ble_sync;
    ble_hs_cfg.reset_cb = ble_reset;
    enter(); ble_initialized = true; leave();
    nimble_port_freertos_init(ble_host);
    return true;
}

void radio_ble_scan(void)
{
    enter();
    if (status.music_mode || status.ble == RADIO_SCANNING || status.ble == RADIO_STARTING ||
        status.ble == RADIO_CONNECTING || status.ble == RADIO_CONNECTED) { leave(); return; }
    if (status.wifi == RADIO_CONNECTING) {
        ble_state(RADIO_ERROR, "Wi-Fi joining; retry BLE");
        leave(); return;
    }
    bool initialized = ble_initialized;
    // Reserve the BLE state before unlocking so Wi-Fi cannot start during
    // the small gap before the host starts discovery.
    if (!initialized) {
        ble_state(RADIO_STARTING, "Starting BLE...");
        leave();
        if (!ble_start_host()) {
            enter(); ble_state(RADIO_ERROR, "BLE init failed"); leave();
        }
        return; // The host sync callback starts discovery.
    }
    if (!ble_ready) { leave(); return; }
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
    if (status.wifi == RADIO_CONNECTING) {
        if (status.ble == RADIO_IDLE || status.ble == RADIO_ERROR)
            ble_state(RADIO_ERROR, "Wi-Fi joining; retry BLE");
        leave(); return;
    }
    if (status.music_mode || !ble_ready || (status.ble != RADIO_IDLE && status.ble != RADIO_ERROR) ||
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

static void music_advertise(void)
{
    enter();
    if (!status.music_mode || !ble_ready) { if (!ble_ready) { status.music_mode = false; ble_state(RADIO_ERROR, "BLE not ready"); } leave(); return; }
    ble_state(RADIO_STARTING, "Music pairing");
    leave();
    const char *name = "MODULINK Music";
    ble_uuid16_t uuid = BLE_UUID16_INIT(0x1812);
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids16 = &uuid; f.num_uuids16 = 1; f.uuids16_is_complete = 1;
    f.appearance = 0x03c0; f.appearance_is_present = 1;
    f.name = (const uint8_t *)name; f.name_len = strlen(name); f.name_is_complete = 1;
    struct ble_gap_adv_params p = {0};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    int rc = ble_gap_adv_set_fields(&f);
    if (!rc) rc = ble_gap_adv_start(own_addr, NULL, 120000, &p, ble_event, NULL);
    if (rc) {
        enter(); status.music_mode = false; ble_state(RADIO_ERROR, "Music pairing failed"); leave();
        ESP_LOGW("MODULINK_MUSIC", "Advertising failed: %d", rc);
    }
}
void radio_music_pair(void)
{
    enter();
    if (status.music_mode || status.wifi == RADIO_CONNECTING ||
        status.ble == RADIO_SCANNING || status.ble == RADIO_STARTING ||
        status.ble == RADIO_CONNECTING || status.ble == RADIO_CONNECTED) {
        leave(); return;
    }
    status.music_mode = true;
    bool initialized = ble_initialized;
    ble_state(RADIO_STARTING, "Starting music BLE");
    leave();
    if (initialized) music_advertise();
    else if (!ble_start_host()) {
        enter(); status.music_mode = false; ble_state(RADIO_ERROR, "BLE init failed"); leave();
    }
}
void radio_music_stop(void)
{
    enter();
    if (!status.music_mode || !ble_ready) { leave(); return; }
    uint16_t handle = ble_handle;
    bool connected = status.ble == RADIO_CONNECTED;
    bool starting = status.ble == RADIO_STARTING;
    status.music_mode = false;
    music_refresh();
    if (!connected) ble_state(RADIO_IDLE, "Music stopped");
    leave();
    if (connected) ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    else if (starting && ble_gap_adv_active()) {
        int rc = ble_gap_adv_stop();
        ESP_LOGI("MODULINK_MUSIC", "Cancel pairing advertising: %d", rc);
    }
}
