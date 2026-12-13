
#ifndef TEST_DISPLAY_H
#define TEST_DISPLAY_H

#include <cstdint>
#include "driver/i2c.h"
#include "ssd1306.h"
#include "drivers/sht30/sht30.h"

namespace ui {

    struct render_data {
        float temperature;
        float humidity;
        int battery_charge;
        bool wifi_connected;
    };

    class Display {
    public:
        explicit Display(i2c_port_t port, uint8_t addr = SSD1306_I2C_ADDRESS);

        bool init();
        void render_telemetry(const render_data& data);
        void render_error(const char* message);

        void set_enabled(bool enabled);
        void toggle() { set_enabled(!enabled_); }
        bool is_enabled() const { return enabled_; }
        void draw_signal_icon(bool connected, uint8_t x = 2, uint8_t y = 2);

    private:
        void send_command(uint8_t cmd);

        bool enabled_ = true;
        i2c_port_t port_;
        uint8_t addr_; // зберігає 7-бітну I2C-адресу конкретного дисплея (0x3C або 0x3D). (Це унікальний номер кожного пристрою що підключений до I2C шини)
        ssd1306_handle_t handle_ = nullptr;
    };

}

#endif //TEST_DISPLAY_H
