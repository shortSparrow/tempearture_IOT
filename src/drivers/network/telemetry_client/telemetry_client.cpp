#include <cstring>
#include "telemetry_client.h"
#include <cstdio>
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_crt_bundle.h"

namespace network {

    static const char* TAG = "TelemetryClient";

    TelemetryClient::TelemetryClient(std::string endpoint_url)
        : url_(std::move(endpoint_url)) {}

    bool TelemetryClient::send(const drivers::Sht30Reading& data) {
        char payload[96];
        std::snprintf(payload, sizeof(payload),
                      R"({"temperature": %.2f, "humidity": %.2f})",
                      data.temperature_c, data.humidity_pct);

        esp_http_client_config_t config = {};
        config.url = url_.c_str();
        config.method = HTTP_METHOD_POST;
        config.timeout_ms = 5000;
        config.crt_bundle_attach = esp_crt_bundle_attach;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr) {
            ESP_LOGE(TAG, "Failed to init HTTP client");
            return false;
        }

        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, payload, std::strlen(payload));

        esp_err_t err = esp_http_client_perform(client);
        bool success = false;

        if (err == ESP_OK) {
            int status = esp_http_client_get_status_code(client);
            ESP_LOGI(TAG, "POST %s -> HTTP %d", url_.c_str(), status);
            success = (status >= 200 && status < 300);
        } else {
            ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(err));
        }

        esp_http_client_cleanup(client);
        return success;
    }

}