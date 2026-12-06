#include "../wifi_manager/wifi_manager.h"
#include <cstring>
#include <cstdio>
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

namespace network {

    static const char* TAG = "WifiManager";

    WifiManager::WifiManager(const char* ssid, const char* password, uint8_t max_retries)
        : ssid_(ssid), password_(password), max_retries_(max_retries) {}

    WifiManager::~WifiManager() {
        if (wifi_event_inst_) {
            esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_inst_);
        }
        if (ip_event_inst_) {
            esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, ip_event_inst_);
        }
        if (event_group_) {
            vEventGroupDelete(event_group_);
        }
    }

    bool WifiManager::connect(uint32_t timeout_ms) {
        // 1. Ініціалізація NVS (потрібна для калібрувальних даних PHY радіомодуля)
        esp_err_t ret = nvs_flash_init();
        if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            ESP_ERROR_CHECK(nvs_flash_erase());
            ret = nvs_flash_init();
        }
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(ret));
            return false;
        }

        // 2. Ініціалізація мережевого стека LwIP та системної шини подій
        ESP_ERROR_CHECK(esp_netif_init());
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        esp_netif_create_default_wifi_sta();

        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));

        event_group_ = xEventGroupCreate();

        // 3. Реєстрація обробників подій (передаємо `this` як контекст у C-колбек)
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            WIFI_EVENT, ESP_EVENT_ANY_ID, &WifiManager::event_handler, this, &wifi_event_inst_));
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            IP_EVENT, IP_EVENT_STA_GOT_IP, &WifiManager::event_handler, this, &ip_event_inst_));

        // 4. Налаштування параметрів точки доступу (SSID / Password)
        wifi_config_t wifi_config = {};
        std::strncpy(reinterpret_cast<char*>(wifi_config.sta.ssid), ssid_, sizeof(wifi_config.sta.ssid) - 1);
        std::strncpy(reinterpret_cast<char*>(wifi_config.sta.password), password_, sizeof(wifi_config.sta.password) - 1);
        wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
        ESP_ERROR_CHECK(esp_wifi_start());

        // 5. Блокуємо поточну FreeRTOS-задачу, доки не спрацює один із бітів події
        EventBits_t bits = xEventGroupWaitBits(
            event_group_,
            WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
            pdFALSE,
            pdFALSE,
            pdMS_TO_TICKS(timeout_ms)
        );

        if (bits & WIFI_CONNECTED_BIT) {
            ESP_LOGI(TAG, "Connected to %s, IP: %s", ssid_, get_ip_str().c_str());
            return true;
        }

        ESP_LOGE(TAG, "Failed to connect to %s", ssid_);
        return false;
    }

    void WifiManager::event_handler(void* arg, esp_event_base_t event_base,
                                    int32_t event_id, void* event_data) {
        auto* self = static_cast<WifiManager*>(arg);
        self->handle_event(event_base, event_id, event_data);
    }

    void WifiManager::handle_event(esp_event_base_t event_base, int32_t event_id, void* event_data) {
        if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
            esp_wifi_connect();
        } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
            connected_ = false;
            if (retry_count_ < max_retries_) {
                retry_count_++;
                ESP_LOGW(TAG, "Disconnected, retrying (%d/%d)...", retry_count_, max_retries_);
                esp_wifi_connect();
            } else {
                xEventGroupSetBits(event_group_, WIFI_FAIL_BIT);
            }
        } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
            auto* event = static_cast<ip_event_got_ip_t*>(event_data);
            ip_addr_ = event->ip_info.ip.addr;
            retry_count_ = 0;
            connected_ = true;
            xEventGroupSetBits(event_group_, WIFI_CONNECTED_BIT);
        }
    }

    std::string WifiManager::get_ip_str() const {
        char buf[16];
        esp_ip4_addr_t ip = { .addr = ip_addr_ };
        std::snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip));
        return std::string(buf);
    }

}