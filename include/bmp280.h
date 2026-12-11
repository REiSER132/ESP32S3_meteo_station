#pragma once

#include "esp_err.h"

esp_err_t bmp280_init(void);
esp_err_t bmp280_read(float *temp_c, float *press_hpa);
