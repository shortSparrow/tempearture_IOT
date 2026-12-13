#include "telemetry_client.h"
#include <cstdio>
#include <cstring>
#include "esp_crt_bundle.h"
#include "esp_log.h"

namespace network {

    static const char* TAG = "TelemetryClient";

    TelemetryClient::TelemetryClient(std::string endpoint_url)
        : url_(std::move(endpoint_url)) {}

    TelemetryClient::~TelemetryClient() {
        if (client_ != nullptr) {
            esp_http_client_cleanup(client_);
        }
    }

    bool TelemetryClient::send(const send_data_model& data) const {
        char payload[96];
        std::snprintf(payload, sizeof(payload),
                      R"({"temperature": %.2f, "humidity": %.2f, "battery_percent": %d})",
                      data.temperature, data.humidity, data.battery_charge);

        // Ініціалізуємо клієнт лише 1 раз і тримаємо сокет відкритим (keep-alive)
        if (client_ == nullptr) {
            esp_http_client_config_t config = {};
            config.url = url_.c_str();
            config.method = HTTP_METHOD_POST;
            config.timeout_ms = 5000;
            config.keep_alive_enable = true;
            config.crt_bundle_attach = esp_crt_bundle_attach;

            client_ = esp_http_client_init(&config);
            if (client_ == nullptr) {
                ESP_LOGE(TAG, "Failed to init HTTP client");
                return false;
            }
        }

        esp_http_client_set_header(client_, "Content-Type", "application/json");
        esp_http_client_set_post_field(client_, payload, std::strlen(payload));

        esp_err_t err = esp_http_client_perform(client_);
        if (err == ESP_OK) {
            int status = esp_http_client_get_status_code(client_);
            ESP_LOGI(TAG, "POST %s -> HTTP %d", url_.c_str(), status);
            return (status >= 200 && status < 300);
        }

        // Якщо сервер сам закрив keep-alive з'єднання по таймауту — скидаємо клієнт,
        // щоб на наступній ітерації він відкрився заново
        ESP_LOGW(TAG, "HTTP POST failed (%s), resetting client", esp_err_to_name(err));
        esp_http_client_cleanup(client_);
        client_ = nullptr;
        return false;
    }

} // namespace network