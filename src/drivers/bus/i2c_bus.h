#ifndef TEST_I2C_BUS_H
#define TEST_I2C_BUS_H

#include "driver/i2c.h"
#include "esp_err.h"

namespace hal {

    class I2CBus {
    public:
        I2CBus(i2c_port_t port, gpio_num_t sda, gpio_num_t scl, uint32_t clk_hz = 100000);

        esp_err_t init();
        bool probe(uint8_t addr) const;
        void scan() const;

        i2c_port_t port() const { return port_; }

    private:
        i2c_port_t port_;
        gpio_num_t sda_;
        gpio_num_t scl_;
        uint32_t clk_hz_;
    };

}

#endif //TEST_I2C_BUS_H
