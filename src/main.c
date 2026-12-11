#include "aht20.h"
#include "anime_ui.h"
#include "bmp280.h"
#include "config.h"
#include "i2c_bus.h"
#include "net_mqtt.h"
#include "ssd1306.h"

#include <math.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "SARA_MAIN";

static sara_state_t s_state = {0};
static float s_baro_ring[BARO_HISTORY_LEN];
static int s_baro_count = 0;
static int s_baro_head = 0;

static uint32_t millis(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static float calc_dew_point(float t, float h) {
    if (h <= 1.0f) return t;
    float gamma = logf(h / 100.0f) + (17.625f * t) / (243.04f + t);
    return (243.04f * gamma) / (17.625f - gamma);
}

static void record_baro_sample(float p_hpa) {
    s_baro_ring[s_baro_head] = p_hpa;
    s_baro_head = (s_baro_head + 1) % BARO_HISTORY_LEN;
    if (s_baro_count < BARO_HISTORY_LEN) {
        s_baro_count++;
    }
    int oldest_idx = (s_baro_count == BARO_HISTORY_LEN) ? s_baro_head : 0;
    s_state.dp_1h_hpa = p_hpa - s_baro_ring[oldest_idx];
}

// Core 0 Task: Sensor polling (AHT20 ~80ms wait never stalls OLED!) + MQTT telemetry
static void sensor_and_mqtt_task(void *arg) {
    (void)arg;
    uint32_t last_baro_ms = 0;
    uint32_t last_mqtt_ms = 0;

    while (true) {
        uint32_t now_ms = millis();
        float t_aht = 0.0f, h_aht = 0.0f;
        float t_bmp = 0.0f, p_hpa = 0.0f;

        if (s_state.aht_ok) {
            if (aht20_read(&t_aht, &h_aht) == ESP_OK) {
                s_state.temp_c = t_aht;
                s_state.hum_pct = h_aht;
                s_state.dew_point_c = calc_dew_point(t_aht, h_aht);
            } else {
                ESP_LOGW(TAG, "AHT20 read failed");
            }
        }

        if (s_state.bmp_ok) {
            if (bmp280_read(&t_bmp, &p_hpa) == ESP_OK) {
                s_state.temp_bmp_c = t_bmp;
                s_state.press_hpa = p_hpa;
                s_state.press_mmhg = p_hpa * 0.75006168f;
                if (!s_state.aht_ok) {
                    s_state.temp_c = t_bmp;
                }
                if (s_baro_count == 0 || (now_ms - last_baro_ms) >= BARO_SAMPLE_MS) {
                    record_baro_sample(p_hpa);
                    last_baro_ms = now_ms;
                }
            } else {
                ESP_LOGW(TAG, "BMP280 read failed");
            }
        }

        // Update network & system telemetry
        s_state.wifi_connected = net_is_wifi_connected();
        s_state.mqtt_connected = net_is_mqtt_connected();
        s_state.ntp_synced     = net_is_ntp_synced();
        s_state.wifi_rssi      = net_get_wifi_rssi();
        s_state.uptime_s       = now_ms / 1000U;
        s_state.free_heap      = esp_get_free_heap_size();

        if ((now_ms - last_mqtt_ms) >= MQTT_PUBLISH_MS) {
            time_t now_t = 0;
            struct tm ti = {0};
            time(&now_t);
            localtime_r(&now_t, &ti);
            sara_mood_t mood = anime_ui_compute_mood(&s_state, ti.tm_hour, ti.tm_min);
            net_mqtt_publish_telemetry(&s_state, anime_ui_mood_name(mood));
            last_mqtt_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(SENSOR_POLL_MS));
    }
}

// Core 1 Task: Dedicated 60 FPS OLED renderer (zero-stutter!)
static void ui_render_task(void *arg) {
    (void)arg;
    esp_task_wdt_add(NULL);
    anime_ui_init();

    uint32_t fps_window_ms = millis();
    uint32_t frame_counter = 0;

    while (true) {
        uint32_t frame_start = millis();

        time_t now_t = 0;
        struct tm ti = {0};
        time(&now_t);
        localtime_r(&now_t, &ti);

        if (s_state.oled_ok) {
            anime_ui_render(&s_state, ti.tm_hour, ti.tm_min, ti.tm_sec, frame_start);
            ssd1306_flush();
        }

        frame_counter++;
        uint32_t now_after = millis();
        if ((now_after - fps_window_ms) >= 1000U) {
            s_state.fps = frame_counter;
            frame_counter = 0;
            fps_window_ms = now_after;
        }

        esp_task_wdt_reset();

        uint32_t elapsed = now_after - frame_start;
        if (elapsed < UI_FRAME_MS) {
            vTaskDelay(pdMS_TO_TICKS(UI_FRAME_MS - elapsed));
        } else {
            vTaskDelay(1);
        }
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "=== S.A.R.A. Meteo Station (ESP32-WROOM / ESP-IDF 60 FPS) ===");

    ESP_ERROR_CHECK(i2c_bus_init());
    i2c_bus_scan();

    s_state.oled_ok = (ssd1306_init() == ESP_OK);
    s_state.aht_ok  = (aht20_init() == ESP_OK);
    s_state.bmp_ok  = (bmp280_init() == ESP_OK);

    // Start Wi-Fi + SNTP + MQTT on Core 0
    net_mqtt_init();

    // Sensor polling & MQTT publishing on Core 0
    xTaskCreatePinnedToCore(
        sensor_and_mqtt_task,
        "sara_sensor_task",
        4096,
        NULL,
        4,
        NULL,
        0
    );

    // Dedicated 60 FPS OLED renderer on Core 1
    xTaskCreatePinnedToCore(
        ui_render_task,
        "sara_ui_task",
        6144,
        NULL,
        5,
        NULL,
        1
    );
}
