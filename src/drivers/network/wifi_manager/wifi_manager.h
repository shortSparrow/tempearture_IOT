#ifndef TEST_WIFI_MANAGER_H
#define TEST_WIFI_MANAGER_H

#include <atomic>
#include <cstdint>
#include "esp_event.h"

namespace network {

    class WifiManager {
    public:
        WifiManager(const char* ssid, const char* password);

        bool connect(uint32_t timeout_ms = 10000);
        void reconnect();
        bool is_connected() const { return connected_.load(); }

    private:
        static void on_event(void* arg, esp_event_base_t base, int32_t id, void* data);

        const char* ssid_;
        const char* password_;
        std::atomic<bool> connected_{false};
    };

} // namespace network
#endif // TEST_WIFI_MANAGER_H