#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "secrets.h"

#include "drivers/bus/i2c_bus.h"
#include "drivers/input/button.h"
#include "drivers/sht30/sht30.h"
#include "drivers/display/display.h"
#include "drivers/network/telemetry_client/telemetry_client.h"
#include "drivers/network/wifi_manager/wifi_manager.h"

static constexpr const char* TAG = "APP";           // це ідентифікатор для логування
static constexpr gpio_num_t PIN_SDA = GPIO_NUM_4;   // це пін із яким ми будемо працювати на мікроконтролері
static constexpr gpio_num_t PIN_SCL = GPIO_NUM_5;   // це пін із яким ми будемо працювати на мікроконтролері
static constexpr gpio_num_t PIN_BUTTON = GPIO_NUM_2;

/**
 * У мікроконтролері ESP32-C6 сам I2C-контролер сидить глибоко всередині кристала і не має власних жорстких ніжок назовні.
 * Між ним і зовнішніми контактами плати стоїть комутатор — GPIO Matrix (цифрова матриця перемикачів).
 *  - Коли ти передаєш sda_io_num = 4 та scl_io_num = 5, функція записує в регістри матриці номери 4 і 5.
 *  - Фізично всередині чіпа замикаються електронні ключі, які з'єднують вхід/вихід даних I2C-контролера саме з 4-ю ніжкою плати,
 *    а тактовий генератор I2C — із 5-ю. Без цього сигналу з контролера просто не вийдуть на макетку.
 *
 * Тобто ми програмно кажемо що це ніжки будуть SDA та SCL (ми це кажемо у I2CBus::init() на рядочку із 2c_param_config(port_, &conf))
 *
 */


extern "C" void app_main(void) {
    // 1. Піднімаємо шину I2C та перевіряємо пристрої
    hal::I2CBus bus(I2C_NUM_0, PIN_SDA, PIN_SCL, 100000);
    ESP_ERROR_CHECK(bus.init());
    bus.scan();

    // 2. Ініціалізуємо кнопку на GP2
    hal::Button button(PIN_BUTTON);
    ESP_ERROR_CHECK(button.init());

    // 3. Ініціалізуємо дисплей
    ui::Display display(bus.port());
    if (!display.init()) {
        ESP_LOGE(TAG, "OLED initialization failed!");
        return;
    }

    // 4. Налаштовуємо датчик SHT30 (автовибір адреси 0x44 або 0x45)
    drivers::Sht30 sensor(bus.port(), 0x44);
    if (!bus.probe(0x44) && bus.probe(0x45)) {
        sensor.set_address(0x45);
    }
    ESP_LOGI(TAG, "SHT30 configured at 0x%02X", sensor.address());

    network::WifiManager wifi(config::WIFI_SSID, config::WIFI_PASS);
    network::TelemetryClient telemetry(config::TELEMETRY_URL);

    if (!wifi.connect()) {
        display.render_error("WiFi Failed!");
    }

    // 5. Головний цикл телеметрії
    drivers::Sht30Reading reading{};
    bool has_reading = false;

    while (true) {
        if (button.consume_press()) {
            display.toggle();
            ESP_LOGI(TAG, "Display: %s", display.is_enabled() ? "ON" : "OFF");
            if (display.is_enabled() && has_reading) {
                display.render_telemetry(reading);
            }
        }

        esp_err_t err = sensor.read(reading);
        if (err == ESP_OK) {
            has_reading = true;
            ESP_LOGI(TAG, "T = %.2f C | H = %.2f %%", reading.temperature_c, reading.humidity_pct);
            display.render_telemetry(reading);

            if (wifi.is_connected()) {
                telemetry.send(reading);
            }
        } else {
            ESP_LOGW(TAG, "Sensor read error: %s", esp_err_to_name(err));
            display.render_error("SHT30 ERROR!");
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
