#include "battery.h"
#include "esp_adc/adc_cali_scheme.h"
#include <algorithm>

namespace hal {

BatteryMonitor::BatteryMonitor(adc_channel_t channel, float divider_ratio)
    : channel_(channel), divider_ratio_(divider_ratio) {}

BatteryMonitor::~BatteryMonitor() {
    if (is_calibrated_ && cali_handle_) {
        adc_cali_delete_scheme_curve_fitting(cali_handle_);
    }
    if (adc_handle_) {
        adc_oneshot_del_unit(adc_handle_);
    }
}

esp_err_t BatteryMonitor::init() {
    // 1. Ініціалізуємо блок ADC1 у режимі одиночних вимірювань (oneshot)
    adc_oneshot_unit_init_cfg_t init_config = {};
    init_config.unit_id = ADC_UNIT_1;
    esp_err_t err = adc_oneshot_new_unit(&init_config, &adc_handle_);
    if (err != ESP_OK) return err;

    // 2. Налаштовуємо канал (GPIO0 = ADC_CHANNEL_0) з ослабленням 12 dB (діапазон 0..2500+ мВ)
    adc_oneshot_chan_cfg_t config = {};
    config.bitwidth = ADC_BITWIDTH_DEFAULT; // 12 біт (значення від 0 до 4095)
    config.atten = ADC_ATTEN_DB_12;
    err = adc_oneshot_config_channel(adc_handle_, channel_, &config);
    if (err != ESP_OK) return err;

    // 3. Вмикаємо заводське калібрування (Curve Fitting для ESP32-C6)
    adc_cali_curve_fitting_config_t cali_config = {};
    cali_config.unit_id = ADC_UNIT_1;
    cali_config.chan = channel_;
    cali_config.atten = ADC_ATTEN_DB_12;
    cali_config.bitwidth = ADC_BITWIDTH_DEFAULT;

    if (adc_cali_create_scheme_curve_fitting(&cali_config, &cali_handle_) == ESP_OK) {
        is_calibrated_ = true;
    }

    return ESP_OK;
}

float BatteryMonitor::read_voltage() {
    // Робимо серію з 16 замірів і усереднюємо, щоб прибрати випадковий шум АЦП
    int raw_sum = 0;
    constexpr int samples = 16;
    for (int i = 0; i < samples; ++i) {
        int raw = 0;
        if (adc_oneshot_read(adc_handle_, channel_, &raw) == ESP_OK) {
            raw_sum += raw;
        }
    }
    const int raw_avg = raw_sum / samples;

    int voltage_mv = 0;
    if (is_calibrated_) {
        // Перетворюємо сирі попугаї (0..4095) у точні мілівольти на піні GPIO0
        adc_cali_raw_to_voltage(cali_handle_, raw_avg, &voltage_mv);
    } else {
        // Фолбек, якщо калібрування недоступне
        voltage_mv = (raw_avg * 2500) / 4095;
    }

    // Множимо на коефіцієнт дільника (2.0) і переводимо з мВ у Вольти
    return (static_cast<float>(voltage_mv) / 1000.0f) * divider_ratio_;
}

int BatteryMonitor::voltage_to_percent(float voltage) {
    // Лінійна апроксимація для Li-Ion 18650 (3.20 В = 0%, 4.20 В = 100%)
    constexpr float min_v = 3.20f;
    constexpr float max_v = 4.20f;
    float pct = ((voltage - min_v) / (max_v - min_v)) * 100.0f;
    return static_cast<int>(std::clamp(pct, 0.0f, 100.0f));
}

} // namespace hal