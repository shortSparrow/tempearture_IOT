#include "button.h"
#include "esp_timer.h"

namespace hal {

    Button::Button(gpio_num_t pin, uint32_t debounce_ms)
        : pin_(pin), debounce_us_(static_cast<uint64_t>(debounce_ms) * 1000ULL) {}

    Button::~Button() {
        gpio_isr_handler_remove(pin_);
    }

    esp_err_t Button::init() {
        gpio_config_t io_conf = {};
        io_conf.pin_bit_mask = (1ULL << pin_);
        io_conf.mode = GPIO_MODE_INPUT;
        io_conf.pull_up_en = GPIO_PULLUP_ENABLE;
        io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
        io_conf.intr_type = GPIO_INTR_NEGEDGE;

        esp_err_t err = gpio_config(&io_conf);
        if (err != ESP_OK) return err;

        err = gpio_install_isr_service(0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            return err;
        }

        return gpio_isr_handler_add(pin_, &Button::isr_handler, this);
    }

    void IRAM_ATTR Button::isr_handler(void* arg) {
        auto* self = static_cast<Button*>(arg);
        const int64_t now = esp_timer_get_time();

        if ((now - self->last_press_us_.load(std::memory_order_relaxed)) >= static_cast<int64_t>(self->debounce_us_)) {
            self->last_press_us_.store(now, std::memory_order_relaxed);
            self->pressed_.store(true, std::memory_order_release);
        }
    }

    bool Button::consume_press() {
        return pressed_.exchange(false, std::memory_order_acq_rel);
    }

}