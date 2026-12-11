#include "aht20.h"
#include "config.h"
#include "i2c_bus.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "AHT20";

#define AHT20_CMD_INIT       0xBE
#define AHT20_CMD_TRIGGER    0xAC
#define AHT20_CMD_SOFTRESET  0xBA
#define AHT20_STATUS_BUSY    0x80
#define AHT20_STATUS_CAL     0x08

esp_err_t aht20_init(void) {
    vTaskDelay(pdMS_TO_TICKS(40));

    uint8_t reset_cmd = AHT20_CMD_SOFTRESET;
    esp_err_t err = i2c_bus_write(AHT20_I2C_ADDR, &reset_cmd, 1);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AHT20 not responding at 0x%02X", AHT20_I2C_ADDR);
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t init_cmd[3] = {AHT20_CMD_INIT, 0x08, 0x00};
    err = i2c_bus_write(AHT20_I2C_ADDR, init_cmd, 3);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t status = 0;
    err = i2c_bus_read(AHT20_I2C_ADDR, &status, 1);
    if (err != ESP_OK) return err;

    if ((status & AHT20_STATUS_CAL) == 0) {
        ESP_LOGW(TAG, "AHT20 calibration bit not set (status=0x%02X)", status);
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "AHT20 initialized OK");
    return ESP_OK;
}

esp_err_t aht20_read(float *temp_c, float *hum_pct) {
    uint8_t trig[3] = {AHT20_CMD_TRIGGER, 0x33, 0x00};
    esp_err_t err = i2c_bus_write(AHT20_I2C_ADDR, trig, 3);
    if (err != ESP_OK) return err;

    // Wait for measurement (~80 ms typical)
    uint8_t buf[6] = {0};
    for (int i = 0; i < 20; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        err = i2c_bus_read(AHT20_I2C_ADDR, buf, 6);
        if (err != ESP_OK) return err;
        if ((buf[0] & AHT20_STATUS_BUSY) == 0) {
            break;
        }
    }

    if (buf[0] & AHT20_STATUS_BUSY) {
        return ESP_ERR_TIMEOUT;
    }

    uint32_t raw_h = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | ((uint32_t)buf[3] >> 4);
    uint32_t raw_t = (((uint32_t)buf[3] & 0x0F) << 16) | ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];

    if (hum_pct) {
        *hum_pct = ((float)raw_h * 100.0f) / 1048576.0f;
    }
    if (temp_c) {
        *temp_c = (((float)raw_t * 200.0f) / 1048576.0f) - 50.0f;
    }
    return ESP_OK;
}
