#ifndef TEST_TELEMETRY_CLIENT_H
#define TEST_TELEMETRY_CLIENT_H

#include <string>
#include "drivers/sht30/sht30.h"

namespace network {

    class TelemetryClient {
    public:
        explicit TelemetryClient(std::string endpoint_url);

        // Відправляє POST із JSON і повертає true, якщо сервер відповів HTTP 200..299
        bool send(const drivers::Sht30Reading& data);

    private:
        std::string url_;
    };

} // namespace network

#endif // TEST_TELEMETRY_CLIENT_H