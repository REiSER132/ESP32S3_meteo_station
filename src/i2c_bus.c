#include "i2c_bus.h"
#include "config.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "I2C_BUS";

#define MAX_I2C_DEVICES 8

typedef struct {
    uint8_t addr;
    i2c_master_dev_handle_t handle;
} i2c_dev_entry_t;

static i2c_master_bus_handle_t s_bus_oled = NULL;
static i2c_master_bus_handle_t s_bus_sens = NULL;
static i2c_dev_entry_t s_devs[MAX_I2C_DEVICES];
static int s_dev_count = 0;
static SemaphoreHandle_t s_mutex_oled = NULL;
static SemaphoreHandle_t s_mutex_sens = NULL;

static bool is_oled_addr(uint8_t addr) {
    return addr == OLED_I2C_ADDR;
}

static SemaphoreHandle_t get_mutex(uint8_t addr) {
    return is_oled_addr(addr) ? s_mutex_oled : s_mutex_sens;
}

static i2c_master_dev_handle_t get_or_add_dev(uint8_t addr) {
    for (int i = 0; i < s_dev_count; i++) {
        if (s_devs[i].addr == addr) {
            return s_devs[i].handle;
        }
    }
    if (s_dev_count >= MAX_I2C_DEVICES) {
        return NULL;
    }

    bool oled = is_oled_addr(addr);
    i2c_master_bus_handle_t bus = oled ? s_bus_oled : s_bus_sens;
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = oled ? I2C_OLED_FREQ_HZ : I2C_SENS_FREQ_HZ,
    };

    i2c_master_dev_handle_t handle = NULL;
    if (i2c_master_bus_add_device(bus, &dev_cfg, &handle) != ESP_OK) {
        return NULL;
    }

    s_devs[s_dev_count].addr = addr;
    s_devs[s_dev_count].handle = handle;
    s_dev_count++;
    return handle;
}

esp_err_t i2c_bus_init(void) {
    if (!s_mutex_oled) s_mutex_oled = xSemaphoreCreateMutex();
    if (!s_mutex_sens) s_mutex_sens = xSemaphoreCreateMutex();

    i2c_master_bus_config_t oled_cfg = {
        .i2c_port = I2C_OLED_PORT,
        .sda_io_num = I2C_OLED_SDA_PIN,
        .scl_io_num = I2C_OLED_SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&oled_cfg, &s_bus_oled);
    if (err != ESP_OK) return err;

    i2c_master_bus_config_t sens_cfg = {
        .i2c_port = I2C_SENS_PORT,
        .sda_io_num = I2C_SENS_SDA_PIN,
        .scl_io_num = I2C_SENS_SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    err = i2c_new_master_bus(&sens_cfg, &s_bus_sens);
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "I2C0 OLED: SDA=%d SCL=%d @ %d Hz | I2C1 Sensors: SDA=%d SCL=%d @ %d Hz",
             I2C_OLED_SDA_PIN, I2C_OLED_SCL_PIN, I2C_OLED_FREQ_HZ,
             I2C_SENS_SDA_PIN, I2C_SENS_SCL_PIN, I2C_SENS_FREQ_HZ);
    return ESP_OK;
}

esp_err_t i2c_bus_write(uint8_t addr, const uint8_t *data, size_t len) {
    SemaphoreHandle_t mtx = get_mutex(addr);
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(150)) != pdTRUE) return ESP_ERR_TIMEOUT;
    i2c_master_dev_handle_t dev = get_or_add_dev(addr);
    esp_err_t err = dev ? i2c_master_transmit(dev, data, len, 150) : ESP_ERR_NO_MEM;
    xSemaphoreGive(mtx);
    return err;
}

esp_err_t i2c_bus_read(uint8_t addr, uint8_t *data, size_t len) {
    SemaphoreHandle_t mtx = get_mutex(addr);
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(150)) != pdTRUE) return ESP_ERR_TIMEOUT;
    i2c_master_dev_handle_t dev = get_or_add_dev(addr);
    esp_err_t err = dev ? i2c_master_receive(dev, data, len, 150) : ESP_ERR_NO_MEM;
    xSemaphoreGive(mtx);
    return err;
}

esp_err_t i2c_bus_write_read(uint8_t addr, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len) {
    SemaphoreHandle_t mtx = get_mutex(addr);
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(150)) != pdTRUE) return ESP_ERR_TIMEOUT;
    i2c_master_dev_handle_t dev = get_or_add_dev(addr);
    esp_err_t err = dev ? i2c_master_transmit_receive(dev, tx, tx_len, rx, rx_len, 150) : ESP_ERR_NO_MEM;
    xSemaphoreGive(mtx);
    return err;
}

void i2c_bus_scan(void) {
    ESP_LOGI(TAG, "Probing I2C0 (OLED, SDA=%d SCL=%d)...", I2C_OLED_SDA_PIN, I2C_OLED_SCL_PIN);
    if (i2c_master_probe(s_bus_oled, OLED_I2C_ADDR, 50) == ESP_OK) {
        ESP_LOGI(TAG, "  I2C0 Found OLED at 0x%02X", OLED_I2C_ADDR);
    } else {
        ESP_LOGW(TAG, "  I2C0 OLED not found at 0x%02X", OLED_I2C_ADDR);
    }

    ESP_LOGI(TAG, "Probing I2C1 (Sensors, SDA=%d SCL=%d)...", I2C_SENS_SDA_PIN, I2C_SENS_SCL_PIN);
    const uint8_t sens_targets[] = {AHT20_I2C_ADDR, BMP280_I2C_ADDR_1, BMP280_I2C_ADDR_2};
    int found = 0;
    for (size_t i = 0; i < sizeof(sens_targets); i++) {
        if (i2c_master_probe(s_bus_sens, sens_targets[i], 50) == ESP_OK) {
            ESP_LOGI(TAG, "  I2C1 Found sensor at 0x%02X", sens_targets[i]);
            found++;
        }
    }
    if (found == 0) {
        ESP_LOGW(TAG, "  I2C1 No sensors found!");
    }
}
