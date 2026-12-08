#include "imu.h"
#include "bsp/esp-bsp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_check.h"

// 寄存器与取值核对自微雪 1.75C 示例自带的 SensorLib（QMI8658Constants.h）。
#define ADDR        0x6B
#define REG_WHOAMI  0x00
#define WHOAMI_VAL  0x05
#define REG_CTRL1   0x02
#define REG_CTRL2   0x03
#define REG_CTRL3   0x04
#define REG_CTRL7   0x08
#define REG_TEMP_L  0x33   // 温度 2 字节，后面紧跟加速度 6 字节（0x35）、角速度 6 字节（0x3B）
#define REG_RESET   0x60
#define RESET_CMD   0xB0

static const char *TAG = "imu";
static i2c_master_dev_handle_t s_dev;

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = {reg, val};
    return i2c_master_transmit(s_dev, b, 2, 50);
}

static esp_err_t rd(uint8_t reg, uint8_t *buf, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, n, 50);
}

esp_err_t imu_init(void)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bsp_i2c_get_handle(), &cfg, &s_dev), TAG, "add device");
    ESP_RETURN_ON_ERROR(wr(REG_RESET, RESET_CMD), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(30));

    uint8_t id = 0;
    ESP_RETURN_ON_ERROR(rd(REG_WHOAMI, &id, 1), TAG, "whoami");
    if (id != WHOAMI_VAL) {
        ESP_LOGE(TAG, "whoami 0x%02x, expected 0x%02x", id, WHOAMI_VAL);
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_ERROR(wr(REG_CTRL1, 0x40), TAG, "ctrl1");  // 地址自增，小端
    ESP_RETURN_ON_ERROR(wr(REG_CTRL2, 0x16), TAG, "ctrl2");  // ±4g，ODR 档 6
    // 陀螺仪 ±512 °/s（摩托倾角变化率一般在 100 °/s 以内），ODR 档 6（两个都开时约 112 Hz，任务 50 Hz 读）
    ESP_RETURN_ON_ERROR(wr(REG_CTRL3, 0x56), TAG, "ctrl3");
    ESP_RETURN_ON_ERROR(wr(REG_CTRL7, 0x03), TAG, "ctrl7");  // 开加速度计和陀螺仪
    vTaskDelay(pdMS_TO_TICKS(60));                            // 陀螺仪起振
    return ESP_OK;
}

static float i16(const uint8_t *b)
{
    return (int16_t)(b[0] | (b[1] << 8));
}

esp_err_t imu_read(imu_sample_t *out)
{
    uint8_t b[14];
    esp_err_t err = rd(REG_TEMP_L, b, sizeof b);
    if (err != ESP_OK) return err;
    out->temp[0] = b[0];
    out->temp[1] = b[1];
    for (int i = 0; i < 3; i++) {
        out->acc[i] = i16(b + 2 + 2 * i) * (4.0f / 32768.0f);
        out->gyr[i] = i16(b + 8 + 2 * i) * (512.0f / 32768.0f);
    }
    return ESP_OK;
}

