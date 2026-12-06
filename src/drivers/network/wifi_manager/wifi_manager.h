#ifndef TEST_WIFI_MANAGER_H
#define TEST_WIFI_MANAGER_H


#include <cstdint>
#include <string>
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

namespace network {

    class WifiManager {
    public:
        WifiManager(const char* ssid, const char* password, uint8_t max_retries = 5);
        ~WifiManager();

        // Блокує виконання до отримання IP-адреси або вичерпання спроб
        bool connect(uint32_t timeout_ms = 15000);
        bool is_connected() const { return connected_; }
        std::string get_ip_str() const;

    private:
        static void event_handler(void* arg, esp_event_base_t event_base,
                                  int32_t event_id, void* event_data);
        void handle_event(esp_event_base_t event_base, int32_t event_id, void* event_data);

        const char* ssid_;
        const char* password_;
        uint8_t max_retries_;
        uint8_t retry_count_ = 0;
        bool connected_ = false;
        uint32_t ip_addr_ = 0;

        EventGroupHandle_t event_group_ = nullptr;
        esp_event_handler_instance_t wifi_event_inst_ = nullptr;
        esp_event_handler_instance_t ip_event_inst_ = nullptr;

        static constexpr EventBits_t WIFI_CONNECTED_BIT = BIT0;
        static constexpr EventBits_t WIFI_FAIL_BIT      = BIT1;
    };

}


#endif //TEST_WIFI_MANAGER_H
