#ifndef TEST_BATTERY_H
#define TEST_BATTERY_H


#include "esp_err.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"

namespace hal {

    class BatteryMonitor {
    public:
        // Для ESP32-C6: GPIO0 відповідає каналу ADC_CHANNEL_0 на блоці ADC_UNIT_1
        explicit BatteryMonitor(adc_channel_t channel = ADC_CHANNEL_0, float divider_ratio = 2.0f);
        ~BatteryMonitor();

        esp_err_t init();

        // Повертає реальну напругу акумулятора у Вольтах (наприклад, 3.85f)
        float read_voltage();

        // Переводить напругу у відсотки заряду (0..100%)
        static int voltage_to_percent(float voltage);

    private:
        adc_channel_t channel_;
        float divider_ratio_;
        adc_oneshot_unit_handle_t adc_handle_ = nullptr;
        adc_cali_handle_t cali_handle_ = nullptr;
        bool is_calibrated_ = false;
    };

} // namespace hal

#endif //TEST_BATTERY_H
