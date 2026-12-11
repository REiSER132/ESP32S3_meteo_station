#include "net_mqtt.h"
#include "secrets.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "mqtt_client.h"
#include "nvs_flash.h"

static const char *TAG = "NET_MQTT";

static volatile bool s_wifi_connected = false;
static volatile bool s_mqtt_connected = false;
static volatile bool s_ntp_synced = false;
static esp_mqtt_client_handle_t s_mqtt_client = NULL;

static void sntp_sync_cb(struct timeval *tv) {
    (void)tv;
    s_ntp_synced = true;
    time_t now = 0;
    struct tm ti;
    time(&now);
    localtime_r(&now, &ti);
    ESP_LOGI(TAG, "NTP synced: %04d-%02d-%02d %02d:%02d:%02d",
             ti.tm_year + 1900, ti.tm_mon + 1, ti.tm_mday,
             ti.tm_hour, ti.tm_min, ti.tm_sec);
}

static void start_sntp_once(void) {
    static bool s_started = false;
    if (s_started) return;
    s_started = true;

    setenv("TZ", TIMEZONE_POSIX, 1);
    tzset();

    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_set_time_sync_notification_cb(sntp_sync_cb);
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP started (TZ=%s)", TIMEZONE_POSIX);
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)handler_args;
    (void)base;
    (void)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_mqtt_connected = true;
            ESP_LOGI(TAG, "MQTT connected to %s", MQTT_BROKER_URI);
            break;
        case MQTT_EVENT_DISCONNECTED:
            s_mqtt_connected = false;
            ESP_LOGW(TAG, "MQTT disconnected (will auto-reconnect)");
            break;
        case MQTT_EVENT_ERROR:
            ESP_LOGW(TAG, "MQTT transport error");
            break;
        default:
            break;
    }
}

static void start_mqtt_once(void) {
    if (s_mqtt_client != NULL) return;

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
        .credentials.client_id = MQTT_CLIENT_ID,
        .session.keepalive = 60,
        .network.reconnect_timeout_ms = 5000,
    };

    if (strlen(MQTT_USERNAME) > 0) {
        cfg.credentials.username = MQTT_USERNAME;
        cfg.credentials.authentication.password = MQTT_PASSWORD;
    }

    s_mqtt_client = esp_mqtt_client_init(&cfg);
    esp_mqtt_client_register_event(s_mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt_client);
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_connected = false;
        s_mqtt_connected = false;
        ESP_LOGW(TAG, "Wi-Fi disconnected, retrying...");
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        s_wifi_connected = true;
        ESP_LOGI(TAG, "Wi-Fi connected! IP: " IPSTR, IP2STR(&event->ip_info.ip));
        start_sntp_once();
        start_mqtt_once();
    }
}

void net_mqtt_init(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, WIFI_SSID, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, WIFI_PASS, sizeof(wifi_cfg.sta.password) - 1);
    wifi_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE)); // Keep Wi-Fi responsive, zero latency spikes
    ESP_ERROR_CHECK(esp_wifi_start());
}

bool net_is_wifi_connected(void) { return s_wifi_connected; }
bool net_is_mqtt_connected(void) { return s_mqtt_connected; }
bool net_is_ntp_synced(void)     { return s_ntp_synced; }

int8_t net_get_wifi_rssi(void) {
    if (!s_wifi_connected) return -127;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        return ap.rssi;
    }
    return -100;
}

void net_mqtt_publish_telemetry(const sara_state_t *st, const char *mood_name) {
    if (!s_mqtt_connected || s_mqtt_client == NULL) return;

    char payload[256];
    snprintf(
        payload, sizeof(payload),
        "{\"t\":%.1f,\"h\":%.1f,\"p\":%.1f,\"p_mmhg\":%.1f,\"dp\":%.2f,"
        "\"t_bmp\":%.1f,\"dew\":%.1f,\"rssi\":%d,\"uptime\":%lu,\"heap\":%lu,\"mood\":\"%s\"}",
        st->temp_c,
        st->hum_pct,
        st->press_hpa,
        st->press_mmhg,
        st->dp_1h_hpa,
        st->temp_bmp_c,
        st->dew_point_c,
        (int)st->wifi_rssi,
        (unsigned long)st->uptime_s,
        (unsigned long)st->free_heap,
        mood_name
    );

    esp_mqtt_client_publish(s_mqtt_client, MQTT_TOPIC_PUB, payload, 0, 0, 0);
}
