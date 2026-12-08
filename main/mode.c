#include "mode.h"
#include "nvs.h"
#include "esp_log.h"

#define NS  "s3gate"
#define KEY "mode"

ride_mode_t mode_load(void)
{
    nvs_handle_t h;
    uint8_t v = RIDE_MODE_MOTO;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, KEY, &v);
        nvs_close(h);
    }
    return v < RIDE_MODE_COUNT ? (ride_mode_t)v : RIDE_MODE_MOTO;
}

bool mode_saved(void)
{
    nvs_handle_t h;
    uint8_t v;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    esp_err_t r = nvs_get_u8(h, KEY, &v);
    nvs_close(h);
    return r == ESP_OK && v < RIDE_MODE_COUNT;
}

void mode_save(ride_mode_t mode)
{
    ESP_LOGI("mode", "模式存进 NVS：%s", mode_name(mode));
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, KEY, (uint8_t)mode);
    nvs_commit(h);
    nvs_close(h);
}

ride_mode_t mode_next(ride_mode_t mode)
{
    return (ride_mode_t)((mode + 1) % RIDE_MODE_COUNT);
}

const char *mode_name(ride_mode_t mode)
{
    static const char *names[RIDE_MODE_COUNT] = {"MOTO", "BIKE", "CAR"};
    return mode < RIDE_MODE_COUNT ? names[mode] : "?";
}

int mode_dial_load(ride_mode_t mode)
{
    nvs_handle_t h;
    uint8_t v = 0;
    char key[8] = "dial0";
    key[4] = '0' + mode;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, key, &v);
        nvs_close(h);
    }
    return v;
}

void mode_dial_save(ride_mode_t mode, int dial)
{
    nvs_handle_t h;
    char key[8] = "dial0";
    key[4] = '0' + mode;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, (uint8_t)dial);
    nvs_commit(h);
    nvs_close(h);
}

static void pal_key(char key[8], ride_mode_t mode, int dial)
{
    // "palMMDD"：模式 0..2、表盘 0..99
    key[0] = 'p';
    key[1] = 'a';
    key[2] = 'l';
    key[3] = '0' + (mode / 10) % 10;
    key[4] = '0' + mode % 10;
    key[5] = '0' + (dial / 10) % 10;
    key[6] = '0' + dial % 10;
    key[7] = 0;
}

int mode_pal_load(ride_mode_t mode, int dial)
{
    nvs_handle_t h;
    uint8_t v;
    char key[8];
    pal_key(key, mode, dial);
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return -1;
    esp_err_t r = nvs_get_u8(h, key, &v);
    nvs_close(h);
    return r == ESP_OK ? v : -1;
}

void mode_pal_save(ride_mode_t mode, int dial, int pal)
{
    nvs_handle_t h;
    char key[8];
    pal_key(key, mode, dial);
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, (uint8_t)pal);
    nvs_commit(h);
    nvs_close(h);
}
