

// static constexpr const char* TAG = "APP";           // це ідентифікатор для логування
// static constexpr gpio_num_t PIN_SDA = GPIO_NUM_4;   // це пін із яким ми будемо працювати на мікроконтролері
// static constexpr gpio_num_t PIN_SCL = GPIO_NUM_5;   // це пін із яким ми будемо працювати на мікроконтролері
// static constexpr gpio_num_t PIN_BUTTON = GPIO_NUM_2;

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
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "secrets.h"

#include "drivers/bus/i2c_bus.h"
#include "drivers/input/button.h"
#include "drivers/sht30/sht30.h"
#include "drivers/display/display.h"
#include "drivers/network/telemetry_client/telemetry_client.h"
#include "drivers/network/wifi_manager/wifi_manager.h"


namespace {
    constexpr const char* TAG = "MAIN";

    constexpr gpio_num_t PIN_BUTTON = GPIO_NUM_2; // LP GPIO на ESP32-C6
    constexpr gpio_num_t PIN_SDA    = GPIO_NUM_4;
    constexpr gpio_num_t PIN_SCL    = GPIO_NUM_5;

    constexpr uint64_t ECO_SLEEP_US   = 10ULL * 60ULL * 1000000ULL; // 10 хв
    constexpr uint32_t ACTIVE_POLL_MS = 1000;

    RTC_DATA_ATTR bool s_eco_mode = false;

    [[noreturn]] void enter_eco_sleep(uint64_t sleep_us) {
        ESP_LOGI(TAG, "[ECO] Going to deep sleep for %llu s...", sleep_us / 1000000ULL);

        // Одразу зупиняємо Wi-Fi без попереднього esp_wifi_disconnect(),
        // щоб WifiManager не запускав авто-реконект
        esp_wifi_stop();

        // Налаштовуємо GP2 на пробудження по низькому рівню (замикання на GND)
        rtc_gpio_init(PIN_BUTTON);
        rtc_gpio_set_direction(PIN_BUTTON, RTC_GPIO_MODE_INPUT_ONLY);
        rtc_gpio_pullup_en(PIN_BUTTON);
        rtc_gpio_pulldown_dis(PIN_BUTTON);

        const uint64_t pin_mask = 1ULL << PIN_BUTTON;
        ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup(pin_mask, ESP_EXT1_WAKEUP_ANY_LOW));
        ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(sleep_us));

        vTaskDelay(pdMS_TO_TICKS(300));
        esp_deep_sleep_start();
    }
} // namespace

extern "C" void app_main(void) {
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    // Визначаємо причину пробудження
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    if (cause == ESP_SLEEP_WAKEUP_EXT1) {
        s_eco_mode = false;
        ESP_LOGI(TAG, "Wakeup by BUTTON -> Switching to ACTIVE mode");
    } else if (cause == ESP_SLEEP_WAKEUP_TIMER) {
        s_eco_mode = true;
        ESP_LOGI(TAG, "Wakeup by TIMER -> Staying in ECO mode");
    } else {
        s_eco_mode = false;
        ESP_LOGI(TAG, "Cold boot -> Starting in ACTIVE mode");
    }

    // Повертаємо GP2 з RTC-домену та ОБОВ'ЯЗКОВО вмикаємо підтяжку до 3.3V
    rtc_gpio_deinit(PIN_BUTTON);
    hal::Button button(PIN_BUTTON);
    ESP_ERROR_CHECK(button.init());

    // 1. Піднімаємо шину I2C
    hal::I2CBus bus(I2C_NUM_0, PIN_SDA, PIN_SCL, 100000);
    ESP_ERROR_CHECK(bus.init());

    // 2. Ініціалізуємо дисплей (в ECO-режимі матриця лишається вимкненою)
    ui::Display display(bus.port());
    if (display.init()) {
        display.set_enabled(!s_eco_mode);
    } else {
        ESP_LOGE(TAG, "OLED initialization failed!");
    }

    // 3. Налаштовуємо SHT30
    drivers::Sht30 sensor(bus.port(), 0x44);
    if (!bus.probe(0x44) && bus.probe(0x45)) {
        sensor.set_address(0x45);
    }

    network::WifiManager wifi(config::WIFI_SSID, config::WIFI_PASS);
    network::TelemetryClient telemetry(config::TELEMETRY_URL);

    // =========================================================================
    // РЕЖИМ 1: ЕКОНОМНИЙ (1 замір -> 1 запит на сервер -> безумовний сон)
    // =========================================================================
    if (s_eco_mode) {
        drivers::Sht30Reading reading{};
        if (sensor.read(reading) == ESP_OK) {
            ESP_LOGI(TAG, "[ECO] T = %.2f C | H = %.2f %%", reading.temperature_c, reading.humidity_pct);
            if (wifi.connect()) {
                telemetry.send(reading);
            } else {
                ESP_LOGW(TAG, "[ECO] WiFi connect failed");
            }
        } else {
            ESP_LOGW(TAG, "[ECO] SHT30 read error");
        }

        // Якщо під час відправки користувач реально натиснув кнопку (переривання зафіксувало клік)
        if (button.consume_press()) {
            ESP_LOGI(TAG, "[ECO] Button pressed during wake -> Switching to ACTIVE mode");
            s_eco_mode = false;
            display.set_enabled(true);
        } else {
            // Залізно засинаємо знову на 10 хв
            enter_eco_sleep(ECO_SLEEP_US);
        }
    }

    // =========================================================================
    // РЕЖИМ 2: АКТИВНИЙ (дисплей увімкнений, оновлення щосекунди)
    // =========================================================================
    while (gpio_get_level(PIN_BUTTON) == 0) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    button.consume_press();

    if (!wifi.is_connected() && !wifi.connect()) {
        display.render_error("WiFi Failed!");
    }

    drivers::Sht30Reading reading{};
    while (true) {
        if (button.consume_press()) {
            ESP_LOGI(TAG, "Button pressed -> Switching to ECO mode");
            s_eco_mode = true;
            display.set_enabled(false);
            enter_eco_sleep(ECO_SLEEP_US);
        }

        esp_err_t err = sensor.read(reading);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "[ACTIVE] T = %.2f C | H = %.2f %%", reading.temperature_c, reading.humidity_pct);
            display.render_telemetry(reading);

            if (wifi.is_connected()) {
                telemetry.send(reading);
            }
        } else {
            ESP_LOGW(TAG, "[ACTIVE] Sensor read error: %s", esp_err_to_name(err));
            display.render_error("SHT30 ERROR!");
        }

        vTaskDelay(pdMS_TO_TICKS(ACTIVE_POLL_MS));
    }
}