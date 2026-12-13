#include "display.h"
#include <cstdio>
#include "driver/i2c.h"

namespace ui {

    Display::Display(i2c_port_t port, uint8_t addr)
        : port_(port), addr_(addr) {}

    bool Display::init() {
        /**
         * ssd1306_create(port_, addr_): виділяє в купі (heap) ESP32 оперативну пам'ять під відеобуфер дисплея (128 х 64/8 = 1024 байти),
         * надсилає дисплею по I2C послідовність стартових команд (увімкнути живлення матриці, задати режим адресації пам'яті, контрастність)
         * і повертає вказівник-дескриптор handle_.
         * Якщо пам'яті не вистачило або драйвер не створився — повертає nullptr.
         */
        handle_ = ssd1306_create(port_, addr_);
        if (handle_ == nullptr) return false;

        // заповнює весь 1024-байтний буфер у RAM нулями (0x00 = усі пікселі вимкнені; якби передали 0xFF, увесь екран засвітився б).
        ssd1306_clear_screen(handle_, 0x00);
        // передає цей буфер по шині I2C на адресу 0x3C у внутрішню відеопам'ять контролера SSD1306 (GRAM — Graphic RAM),
        // очищаючи «сміття», яке могло залишитися на екрані після подачі живлення.
        ssd1306_refresh_gram(handle_);
        return true;
    }

    /**
     * Функція send_command надсилає контролеру дисплея SSD1306 керувальну команду (а не пікселі зображення),
     * щоб ми могли апаратно вмикати (0xAF) і присипляти (0xAE) екран замість того, щоб просто малювати чорний фон.
     *
     * Контролер SSD1306 приймає по I2C два типи даних — команди налаштування та дані відеопам'яті (пікселі).
     * Щоб чип розумів, що саме йому прийшло, перший байт після адреси пристрою (0x3C) є керувальним байтом (Control Byte):
     *      0x00 означає: «наступний байт — це інструкція для регістрів контролера»;
     *      0xAE (Display OFF / Sleep Mode): фізично вимикає внутрішній підвищувальний перетворювач напруги
     *                                      і знеструмлює саму матрицю. Струм споживання дисплея падає з ~10–15 мА до
     *                                      лічених мікроампер, хоча його I2C-інтерфейс залишається на зв'язку й не підвішує шину.
     *      0xAF (Display ON / Normal Mode): знову запускає генератор напруги матриці, і дисплей миттєво показує вміст своєї відеопам'яті.
     */
    void Display::send_command(uint8_t cmd) {
        const uint8_t packet[2] = {0x00, cmd};
        i2c_master_write_to_device(port_, addr_, packet, sizeof(packet), pdMS_TO_TICKS(50));
    }

    void Display::set_enabled(bool enabled) {
        if (handle_ == nullptr || enabled_ == enabled) {
            enabled_ = enabled;
            return;
        }

        enabled_ = enabled;
        if (enabled_) {
            send_command(0xAF); // Display ON
        } else {
            ssd1306_clear_screen(handle_, 0x00);
            ssd1306_refresh_gram(handle_);
            send_command(0xAE); // Display OFF
        }
    }


    void Display::render_telemetry(const render_data& data) {
        if (handle_ == nullptr || !enabled_) return;

        char line_bat[12];
        char line_temp[24];
        char line_hum[24];

        std::snprintf(line_bat,  sizeof(line_bat),  "BAT:%d%%", data.battery_charge);
        std::snprintf(line_temp, sizeof(line_temp), "Temp: %.1f C", data.temperature);
        std::snprintf(line_hum,  sizeof(line_hum),  "Hum : %.1f %%", data.humidity);

        ssd1306_clear_screen(handle_, 0x00);

        // Верхня жовта смуга (Y = 0..15): іконка Wi-Fi зліва + заряд справа
        draw_signal_icon(data.wifi_connected, 2, 2);
        ssd1306_draw_string(handle_, 76, 2, reinterpret_cast<const uint8_t*>(line_bat), 12, 1);

        // Основна синя зона (Y = 16..63): два великі рядки по 16 px
        ssd1306_draw_string(handle_, 10, 20, reinterpret_cast<const uint8_t*>(line_temp), 16, 1);
        ssd1306_draw_string(handle_, 10, 42, reinterpret_cast<const uint8_t*>(line_hum),  16, 1);

        ssd1306_refresh_gram(handle_);
    }

    void Display::render_error(const char* message) {
        if (handle_ == nullptr || !enabled_) return;

        ssd1306_clear_screen(handle_, 0x00);
        ssd1306_draw_string(handle_, 10, 26, reinterpret_cast<const uint8_t*>(message), 16, 1);
        ssd1306_refresh_gram(handle_);
    }

    void Display::draw_signal_icon(bool connected, uint8_t x, uint8_t y) {
        // Розмір 16x12 пікселів (ідеально для верхньої жовтої зони Y = 0..15)
        static constexpr const char* ICON_CONNECTED[12] = {
            "#######.........",
            ".#...#........##",
            "..#.#.........##",
            "...#.......##.##",
            "...#.......##.##",
            "...#....##.##.##",
            "...#....##.##.##",
            "...#.##.##.##.##",
            "...#.##.##.##.##",
            "...#.##.##.##.##",
            "...#.##.##.##.##",
            "...#.##.##.##.##"
        };

        static constexpr const char* ICON_DISCONNECTED[12] = {
            "#######.........",
            ".#...#..........",
            "..#.#...........",
            "...#............",
            "...#............",
            "...#....##...##.",
            "...#.....##.##..",
            "...#......###...",
            "...#.....##.##..",
            "...#....##...##.",
            "...#............",
            "...#............"
        };

        const auto& icon = connected ? ICON_CONNECTED : ICON_DISCONNECTED;

        for (uint8_t row = 0; row < 12; ++row) {
            for (uint8_t col = 0; col < 16; ++col) {
                const uint8_t color = (icon[row][col] == '#') ? 1 : 0;
                ssd1306_fill_point(handle_, x + col, y + row, color);
            }
        }
    }

}