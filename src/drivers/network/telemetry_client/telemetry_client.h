#pragma once

#include <string>
#include "esp_http_client.h"

namespace network {

    struct send_data_model {
        float temperature;
        float humidity;
        int battery_charge;
    };

    class TelemetryClient {
    public:
        explicit TelemetryClient(std::string endpoint_url);
        ~TelemetryClient();

        bool send(const send_data_model& data) const;

    private:
        std::string url_;
        mutable esp_http_client_handle_t client_ = nullptr;
    };

} // namespace network