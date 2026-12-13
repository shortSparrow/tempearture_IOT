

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
#include "drivers/battery/battery.h"

#include "drivers/bus/i2c_bus.h"
#include "drivers/input/button.h"
#include "drivers/sht30/sht30.h"
#include "drivers/display/display.h"
#include "drivers/network/telemetry_client/telemetry_client.h"
#include "drivers/network/wifi_manager/wifi_manager.h"

#include "esp_timer.h"

namespace {
    constexpr const char* TAG = "MAIN";

    constexpr gpio_num_t PIN_BUTTON = GPIO_NUM_2; // LP GPIO на ESP32-C6
    constexpr gpio_num_t PIN_SDA    = GPIO_NUM_4;
    constexpr gpio_num_t PIN_SCL    = GPIO_NUM_5;

    constexpr uint64_t ECO_SLEEP_US   = 10ULL * 60ULL * 1000000ULL; // 10 хв
    constexpr uint32_t ACTIVE_POLL_MS = 1000;

    RTC_DATA_ATTR bool s_eco_mode = false;

    // функція для переходу в економний режим
    [[noreturn]] void enter_eco_sleep(uint64_t sleep_us) {
        ESP_LOGI(TAG, "[ECO] Going to deep sleep for %llu s...", sleep_us / 1000000ULL);

        // Одразу зупиняємо Wi-Fi без попереднього esp_wifi_disconnect(),
        // щоб WifiManager не запускав авто-реконект
        esp_wifi_stop();

        /**
         * Налаштовуємо GP2 на пробудження по низькому рівню (замикання на GND)
         * rtc_gpio_init(PIN_BUTTON) - Перемикає мультиплексор усередині чіпа, передаючи керування ніжкою GPIO2 від основного цифрового
         *                             контролера до підсистеми LP IO (Low-Power IO), яка залишається заживленою під час Deep Sleep
         *
         * rtc_gpio_set_direction(PIN_BUTTON, RTC_GPIO_MODE_INPUT_ONLY) - Налаштовує переведений у LP-домен пін виключно на читання зовнішнього
         *                                                                сигналу (вимикає вихідний драйвер піна, щоб не витрачати струм і не
         *                                                                створити коротке замикання при натисканні кнопки на GND).
         *                                                                По суті у нас в схемі ми ніде на кнопку ніякий сигнал не надсилаємо,
         *                                                                але наш ESP цього не знає, тому ми тут явно це вказуємо, хоча наш код
         *                                                                буде чудово працювати і без цього рядка, але краще його додати для
         *                                                                перестраховки.
         *
         *
         * rtc_gpio_pullup_en(PIN_BUTTON); та rtc_gpio_pulldown_dis(PIN_BUTTON)
         * Усередині ESP32-C6 на кожній ніжці є два вбудовані резистори: один до плюса (pull-up), а другий — до мінуса (pull-down).
         * Ці резистори  потрібні, щоб наша кнопка кони не натиснута не давала хибних спрацювань через зовнішні електромагнітні поля
         * чи вібрації.
         * Коли обидва ключі розімкнені (pullup_dis + pulldown_dis): пін висить у повітрі (floating) будуть хибні
         * спрацювання від статики й наводок. За замовченням обидва резистори увімкнені і пін "висить" у повітрі, бо ESP
         * не знає який резистор ми захочемо виключити (це в тому числі робить rtc_gpio_init(PIN_BUTTON)).
         *
         * Ми вмикаємо резистор що йде до землі (підтягувальний резистор до шини 3.3V (~45 кОм) за допомогою
         * rtc_gpio_pullup_en і вимикаємо другий через rtc_gpio_pulldown_dis
         */
        rtc_gpio_init(PIN_BUTTON);
        rtc_gpio_set_direction(PIN_BUTTON, RTC_GPIO_MODE_INPUT_ONLY);
        rtc_gpio_pullup_en(PIN_BUTTON);
        rtc_gpio_pulldown_dis(PIN_BUTTON);

        /**
         * 1ULL << PIN_BUTTON
         * Функція esp_sleep_enable_ext1_wakeup(pin_mask, ...) вміє стежити одразу за кількома кнопками одночасно
         * (наприклад, розбудити плату і від кнопки на GPIO2, і від чогось на GPIO3), тому замість номера одного піна
         * вона приймає 64-бітну карту (бітову маску), де кожен біт по черзі відповідає за свій пін (біт 0 = GPIO0,
         * біт 1 = GPIO1, біт 2 = GPIO2 і так далі)
         * 1ULL << PIN_BUTTON Формує 64-бітну бітову маску пінів для контролера пробудження (для GPIO2 встановлюється
         * 2-й біт: 0b100, тобто десяткове 4). Суфікс ULL обов'язковий, щоб бітовий зсув виконувався в 64-бітному
         * регістрі без переповнення.
         * Число 1 - 0000 0001 (десяткове 1)
         * 1ULL << 1 (для GPIO1): 0000 0010 (десяткове 2)
         * 1ULL << 2 (для PIN_BUTTON = 2): 0000 0100 (десяткове 4)
         *
         * ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup(pin_mask, ESP_EXT1_WAKEUP_ANY_LOW));
         * Реєструє зовнішнє джерело пробудження EXT1 за бітовою маскою пінів із умовою спрацювання ESP_EXT1_WAKEUP_ANY_LOW — мікроконтролер
         * прокинеться, щойно на будь-якому з вказаних у масці контактів з'явиться логічний 0 (замикання кнопки на GND).
         *
         * ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(sleep_us));
         * Програмує апаратний 64-бітний RTC-таймер на заданий інтервал у мікросекундах, після спливу якого контролер
         * автоматично вийде зі сну, навіть якщо кнопку ніхто не натискав.
         *
         * vTaskDelay(pdMS_TO_TICKS(300));
         * Блокує поточну задачу FreeRTOS на 300 мс перед вимкненням ядра. Це дає змогу завершити виведення останніх байтів
         * логу через UART та перечекати фізичне відпускання кнопки (і брязкіт контактів), щоб вона не викликала миттєве
         * хибне пробудження одразу після входу в сон.
         *
         * esp_deep_sleep_start();
         * Фінальна команда: вимикає живлення основного процесорного ядра, оперативної пам'яті SRAM та всієї периферії,
         * залишаючи під напругою лише LP-домен (RTC-пам'ять, RTC-таймер та вхід GPIO2)
         */
        const uint64_t pin_mask = 1ULL << PIN_BUTTON;
        ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup(pin_mask, ESP_EXT1_WAKEUP_ANY_LOW));
        ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(sleep_us));

        vTaskDelay(pdMS_TO_TICKS(300));
        esp_deep_sleep_start();
    }
} // namespace

extern "C" void app_main(void) {
    /**
     * nvs_flash_init - ініціалізує NVS (Non-Volatile Storage), щоб дані зберігалися після перезавантаження або вимкнення живлення.
     * 
     * Потім ми маємо перевірити чи з NVS (Non-Volatile Storage) не сталася якась помилка (дані пошкоджено або що), тож перевіряємо
     * на часті помилки ESP_ERR_NVS_NO_FREE_PAGES та ESP_ERR_NVS_NEW_VERSION_FOUND. 
     * 
     * Якщо помилка таки сталася то очищаємо NVS за допомогою nvs_flash_erase().Ми повністю стираємо розділ nvs у Flash-пам'яті 
     * (записуємо в усі байти розділу 0xFF), очищаючи пошкоджені або застарілі сторінки. 
     * 
     * Після перевірки ми маємо фінальний запобіжник (ESP_ERROR_CHECK(nvs_err)): якщо навіть після форматування NVS не піднявся 
     * (наприклад, апаратна несправність мікросхеми Flash), виконання програми зупиняється з діагностичним логом замість 
     * непередбачуваної поведінки далі в коді.
     */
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

    /**
     * Повертаємо GP2 з RTC-домену та ОБОВ'ЯЗКОВО вмикаємо підтяжку до 3.3V
     * Коли ми переходимо у режим сну, то мультиплексор усередині чіпа переключив контакт GPIO2 (PIN_BUTTON) на роботу зі схемою сну,
     * і коли ми прокинулися то нам треба переключити його назад.
     * 
     * rtc_gpio_deinit(PIN_BUTTON);  Відключає контакт GPIO2 від підсистеми глибокого сну та переводить його у стан звичайного цифрового піна (GPIO).
     * Коли він це робить то всі налаштування злітають, тож треба наново налаштувати кнопку, саме тому створюємо новий екземпляр класу Button і 
     * робимо перевірку
     */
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

    hal::BatteryMonitor battery(ADC_CHANNEL_1, 2.0f);
    ESP_ERROR_CHECK(battery.init());

    // 4. передаємо назву мережі на пароль до wifi
    network::WifiManager wifi(config::WIFI_SSID, config::WIFI_PASS);
    network::TelemetryClient telemetry(config::TELEMETRY_URL);

    // ВИМІРЮВАТИ ЛИШЕ КОЛИ АКУМУЛЯТОР ПІДКЛЮЧЕНИЙ, ІНАКШЕ ТУТ БУДЕ ПРОСТО СМІТТЯ (для налагодження по компу показу 100%)
    float vbat = battery.read_voltage();
    int battery_charge_percent = hal::BatteryMonitor::voltage_to_percent(vbat);
    ESP_LOGI(TAG, "[ACTIVE] accumulator=%.2f", battery_charge_percent);

    if (!wifi.is_connected()) {
        const uint32_t wifi_timeout_ms = s_eco_mode ? 8000 : 1000;
        wifi.connect(wifi_timeout_ms);
    }

    // =========================================================================
    // РЕЖИМ 1: ЕКОНОМНИЙ (1 замір -> 1 запит на сервер -> безумовний сон)
    // =========================================================================
    if (s_eco_mode) {
        drivers::Sht30Reading reading{};
        if (sensor.read(reading) == ESP_OK) {
            ESP_LOGI(TAG, "[ECO] T = %.2f C | H = %.2f %%", reading.temperature_c, reading.humidity_pct);
            if (wifi.is_connected()) {
                network::send_data_model send_data {
                    .temperature = reading.temperature_c,
                    .humidity = reading.humidity_pct,
                    .battery_charge = battery_charge_percent,
                };
                telemetry.send(send_data);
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
            ui::render_data render_info {
                .temperature = reading.temperature_c,
                .humidity = reading.humidity_pct,
                .battery_charge = battery_charge_percent,
                .wifi_connected=wifi.is_connected()
            };
            display.render_telemetry(render_info);

            if (!wifi.is_connected()) {
                wifi.reconnect();
            }

            if (wifi.is_connected()) {
                network::send_data_model send_data {
                    .temperature = reading.temperature_c,
                    .humidity = reading.humidity_pct,
                    .battery_charge = battery_charge_percent,
                };
                // telemetry.send(send_data);
                int64_t t0 = esp_timer_get_time();
                telemetry.send(send_data);
                int64_t t1 = esp_timer_get_time();
                ESP_LOGI(TAG, "telemetry.send took %lld ms", (t1 - t0) / 1000);
            }
        } else {
            ESP_LOGW(TAG, "[ACTIVE] Sensor read error: %s", esp_err_to_name(err));
            display.render_error("SHT30 ERROR!");
        }

        vTaskDelay(pdMS_TO_TICKS(ACTIVE_POLL_MS));
    }
}