#include "sht30.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace drivers {

    Sht30::Sht30(i2c_port_t port, uint8_t addr)
        : port_(port), addr_(addr) {}

    bool Sht30::check_crc(const uint8_t* data, uint8_t crc) {
        uint8_t calc = 0xFF;
        for (int i = 0; i < 2; ++i) {
            calc ^= data[i];
            for (int b = 0; b < 8; ++b) {
                calc = (calc & 0x80) ? (calc << 1) ^ 0x31 : (calc << 1);
            }
        }
        return calc == crc;
    }

    esp_err_t Sht30::read(Sht30Reading& out) const {
        const uint8_t cmd[2] = {0x24, 0x00}; // Single Shot, High Repeatability
        esp_err_t err = i2c_master_write_to_device(port_, addr_, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
        if (err != ESP_OK) return err;

        vTaskDelay(pdMS_TO_TICKS(20));

        uint8_t rx[6] = {};
        err = i2c_master_read_from_device(port_, addr_, rx, sizeof(rx), pdMS_TO_TICKS(100));
        if (err != ESP_OK) return err;

        if (!check_crc(&rx[0], rx[2]) || !check_crc(&rx[3], rx[5])) {
            return ESP_ERR_INVALID_CRC;
        }

        uint16_t raw_t = (static_cast<uint16_t>(rx[0]) << 8) | rx[1];
        uint16_t raw_h = (static_cast<uint16_t>(rx[3]) << 8) | rx[4];

        out.temperature_c = -45.0f + 175.0f * (static_cast<float>(raw_t) / 65535.0f);
        out.humidity_pct  = 100.0f * (static_cast<float>(raw_h) / 65535.0f);
        return ESP_OK;
    }

} // namespace drivers