#ifndef TEST_BUTTON_H
#define TEST_BUTTON_H

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_err.h"
#include <atomic>
#include <cstdint>

namespace hal {

    class Button {
    public:
        explicit Button(gpio_num_t pin, uint32_t debounce_ms = 200);
        ~Button();

        esp_err_t init();
        bool consume_press();

    private:
        static void IRAM_ATTR isr_handler(void* arg);

        gpio_num_t pin_;
        uint64_t debounce_us_;
        std::atomic<bool> pressed_{false};
        std::atomic<int64_t> last_press_us_{0};
    };

}

#endif // TEST_BUTTON_H