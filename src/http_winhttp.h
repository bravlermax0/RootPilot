// Blocking HTTP client built on WinHTTP. Used only from worker threads.
#pragma once

#include <string>
#include <vector>

struct HttpResult {
    bool ok = false;      // transport + 2xx
    unsigned long status = 0;
    std::string body;
    std::string error;    // human-readable transport error (empty on success)
};

// headers: raw header lines such as "Content-Type: application/json".
HttpResult http_request(const std::string& url,
                        const char* verb,
                        const std::string& body,
                        const std::vector<std::string>& headers,
                        int timeout_ms);
