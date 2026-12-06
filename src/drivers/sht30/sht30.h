
#ifndef TEST_SHT30_H
#define TEST_SHT30_H

#include "driver/i2c.h"
#include "esp_err.h"

namespace drivers {

    struct Sht30Reading {
        float temperature_c = 0.0f;
        float humidity_pct = 0.0f;
    };

    class Sht30 {
    public:
        explicit Sht30(i2c_port_t port, uint8_t addr = 0x44);

        void set_address(uint8_t addr) { addr_ = addr; }
        uint8_t address() const { return addr_; }

        esp_err_t read(Sht30Reading& out) const;

    private:
        static bool check_crc(const uint8_t* data, uint8_t crc);

        i2c_port_t port_;
        uint8_t addr_;
    };

} // namespace drivers
#endif //TEST_SHT30_H
