#pragma once

#include <stdbool.h>
#include <stdint.h>

// --- ESP32-WROOM DevKit V1 (30-pin) Hardware Pins ---
// Bus 0: Dedicated high-speed I2C for 60 FPS OLED
#define I2C_OLED_PORT      0
#define I2C_OLED_SDA_PIN   21
#define I2C_OLED_SCL_PIN   22
#define I2C_OLED_FREQ_HZ   800000   // 800 kHz for 60+ FPS OLED

// Bus 1: Dedicated noise-tolerant I2C for AHT20 + BMP280
#define I2C_SENS_PORT      1
#define I2C_SENS_SDA_PIN   18
#define I2C_SENS_SCL_PIN   19
#define I2C_SENS_FREQ_HZ   100000   // 100 kHz rock-solid even on long DuPont wires

// I2C Addresses
#define OLED_I2C_ADDR      0x3C
#define AHT20_I2C_ADDR     0x38
#define BMP280_I2C_ADDR_1  0x77
#define BMP280_I2C_ADDR_2  0x76     // Fallback address if SDO is pulled low

// OLED Dimensions
#define OLED_WIDTH         128
#define OLED_HEIGHT        64

// --- Timings ---
#define UI_TARGET_FPS         60
#define UI_FRAME_MS           (1000 / UI_TARGET_FPS)  // ~16 ms
#define SENSOR_POLL_MS        5000     // Poll AHT20 + BMP280 every 5 s
#define MQTT_PUBLISH_MS       10000    // Publish telemetry JSON every 10 s
#define BARO_SAMPLE_MS        60000    // 1-minute ring buffer sample (60 samples = 1 hour trend)
#define BARO_HISTORY_LEN      60

// --- Mood & Meteo-Oracle Thresholds ---
#define TEMP_HOT_C            28.0f
#define TEMP_COLD_C           18.0f
#define HUM_DRY_PCT           30.0f
#define BARO_ALERT_HPA_1H     1.5f     // Sharp pressure shift over 1h -> migraine/headache alert!
#define NIGHT_SLEEP_START_H   2        // Falls asleep at 02:00
#define NIGHT_SLEEP_END_H     7        // Wakes up at 07:00

// --- Shared Telemetry & System State ---
typedef struct {
    bool aht_ok;
    bool bmp_ok;
    bool oled_ok;

    float temp_c;        // Primary temperature (AHT20, fallback BMP280)
    float hum_pct;       // Relative humidity (AHT20)
    float press_hpa;     // Atmospheric pressure in hPa (BMP280)
    float press_mmhg;    // Atmospheric pressure in mmHg (BMP280)
    float temp_bmp_c;    // Secondary temperature from BMP280
    float dew_point_c;   // Calculated dew point
    float dp_1h_hpa;     // 1-hour barometric delta (headache oracle!)

    bool wifi_connected;
    bool mqtt_connected;
    bool ntp_synced;
    int8_t wifi_rssi;    // dBm

    uint32_t uptime_s;
    uint32_t free_heap;
    uint32_t fps;
} sara_state_t;
