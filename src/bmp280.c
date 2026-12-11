#include "bmp280.h"
#include "config.h"
#include "i2c_bus.h"
#include "esp_log.h"

static const char *TAG = "BMP280";

typedef struct {
    uint16_t dig_T1;
    int16_t  dig_T2;
    int16_t  dig_T3;
    uint16_t dig_P1;
    int16_t  dig_P2;
    int16_t  dig_P3;
    int16_t  dig_P4;
    int16_t  dig_P5;
    int16_t  dig_P6;
    int16_t  dig_P7;
    int16_t  dig_P8;
    int16_t  dig_P9;
} bmp280_calib_t;

static uint8_t s_addr = BMP280_I2C_ADDR_1;
static bmp280_calib_t s_cal;
static int32_t s_t_fine = 0;

static esp_err_t bmp_read_reg(uint8_t reg, uint8_t *buf, size_t len) {
    return i2c_bus_write_read(s_addr, &reg, 1, buf, len);
}

static esp_err_t bmp_write_reg(uint8_t reg, uint8_t val) {
    uint8_t tx[2] = {reg, val};
    return i2c_bus_write(s_addr, tx, 2);
}

esp_err_t bmp280_init(void) {
    const uint8_t candidates[2] = {BMP280_I2C_ADDR_1, BMP280_I2C_ADDR_2};
    uint8_t chip_id = 0;
    bool found = false;

    for (int i = 0; i < 2; i++) {
        s_addr = candidates[i];
        if (bmp_read_reg(0xD0, &chip_id, 1) == ESP_OK && (chip_id == 0x58 || chip_id == 0x60)) {
            found = true;
            break;
        }
    }

    if (!found) {
        ESP_LOGW(TAG, "BMP280 not found at 0x77 or 0x76");
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t raw[24] = {0};
    esp_err_t err = bmp_read_reg(0x88, raw, 24);
    if (err != ESP_OK) return err;

    s_cal.dig_T1 = (uint16_t)(raw[0]  | (raw[1]  << 8));
    s_cal.dig_T2 = (int16_t) (raw[2]  | (raw[3]  << 8));
    s_cal.dig_T3 = (int16_t) (raw[4]  | (raw[5]  << 8));
    s_cal.dig_P1 = (uint16_t)(raw[6]  | (raw[7]  << 8));
    s_cal.dig_P2 = (int16_t) (raw[8]  | (raw[9]  << 8));
    s_cal.dig_P3 = (int16_t) (raw[10] | (raw[11] << 8));
    s_cal.dig_P4 = (int16_t) (raw[12] | (raw[13] << 8));
    s_cal.dig_P5 = (int16_t) (raw[14] | (raw[15] << 8));
    s_cal.dig_P6 = (int16_t) (raw[16] | (raw[17] << 8));
    s_cal.dig_P7 = (int16_t) (raw[18] | (raw[19] << 8));
    s_cal.dig_P8 = (int16_t) (raw[20] | (raw[21] << 8));
    s_cal.dig_P9 = (int16_t) (raw[22] | (raw[23] << 8));

    // Config: standby=62.5ms (001), IIR filter=16 (100)
    err = bmp_write_reg(0xF5, (1 << 5) | (4 << 2));
    if (err != ESP_OK) return err;

    // Ctrl_meas: temp os=x2 (010), press os=x16 (101), normal mode (11)
    err = bmp_write_reg(0xF4, (2 << 5) | (5 << 2) | 3);
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "BMP280 initialized OK at 0x%02X (chip_id=0x%02X)", s_addr, chip_id);
    return ESP_OK;
}

esp_err_t bmp280_read(float *temp_c, float *press_hpa) {
    uint8_t d[6] = {0};
    esp_err_t err = bmp_read_reg(0xF7, d, 6);
    if (err != ESP_OK) return err;

    int32_t adc_P = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | ((int32_t)d[2] >> 4);
    int32_t adc_T = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | ((int32_t)d[5] >> 4);

    // Bosch datasheet temperature compensation
    int32_t var1 = ((((adc_T >> 3) - ((int32_t)s_cal.dig_T1 << 1))) * ((int32_t)s_cal.dig_T2)) >> 11;
    int32_t var2 = (((((adc_T >> 4) - ((int32_t)s_cal.dig_T1)) * ((adc_T >> 4) - ((int32_t)s_cal.dig_T1))) >> 12) *
                    ((int32_t)s_cal.dig_T3)) >> 14;
    s_t_fine = var1 + var2;
    int32_t T = (s_t_fine * 5 + 128) >> 8;

    // Bosch datasheet 64-bit pressure compensation
    int64_t p_var1 = ((int64_t)s_t_fine) - 128000;
    int64_t p_var2 = p_var1 * p_var1 * (int64_t)s_cal.dig_P6;
    p_var2 = p_var2 + ((p_var1 * (int64_t)s_cal.dig_P5) << 17);
    p_var2 = p_var2 + (((int64_t)s_cal.dig_P4) << 35);
    p_var1 = ((p_var1 * p_var1 * (int64_t)s_cal.dig_P3) >> 8) + ((p_var1 * (int64_t)s_cal.dig_P2) << 12);
    p_var1 = (((((int64_t)1) << 47) + p_var1)) * ((int64_t)s_cal.dig_P1) >> 33;

    if (p_var1 == 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    int64_t p = 1048576 - adc_P;
    p = (((p << 31) - p_var2) * 3125) / p_var1;
    p_var1 = (((int64_t)s_cal.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
    p_var2 = (((int64_t)s_cal.dig_P8) * p) >> 19;
    p = ((p + p_var1 + p_var2) >> 8) + (((int64_t)s_cal.dig_P7) << 4);

    if (temp_c) {
        *temp_c = (float)T / 100.0f;
    }
    if (press_hpa) {
        *press_hpa = ((float)p / 256.0f) / 100.0f;
    }
    return ESP_OK;
}
