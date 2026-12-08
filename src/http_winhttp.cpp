#include "http_winhttp.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include "util.h"

namespace {

struct UrlParts {
    bool https = false;
    std::wstring host;
    INTERNET_PORT port = 80;
    std::wstring path;
};

bool crack_url(const std::string& url, UrlParts* out, std::string* err) {
    // Accept "http(s)://host[:port][/path]" and bare "host[:port][/path]" (http assumed).
    std::string s = util::trim(url);
    if (s.empty()) { *err = "empty URL"; return false; }
    std::string rest = s;
    if (util::starts_with(rest, "https://")) {
        out->https = true;
        rest = rest.substr(8);
    } else if (util::starts_with(rest, "http://")) {
        out->https = false;
        rest = rest.substr(7);
    }
    size_t slash = rest.find('/');
    std::string hostport = slash == std::string::npos ? rest : rest.substr(0, slash);
    out->path = slash == std::string::npos ? L"/" : util::utf8_to_wide(rest.substr(slash));
    if (out->path.empty() || out->path[0] != '/') out->path = L"/" + out->path;

    if (hostport.empty()) { *err = "URL has no host"; return false; }
    if (util::starts_with(hostport, "[")) { // IPv6 literal
        size_t close = hostport.find(']');
        if (close == std::string::npos) { *err = "bad IPv6 literal in URL"; return false; }
        out->host = util::utf8_to_wide(hostport.substr(1, close - 1));
        std::string port = hostport.substr(close + 1);
        if (util::starts_with(port, ":")) out->port = (INTERNET_PORT)atoi(port.c_str() + 1);
    } else {
        size_t colon = hostport.rfind(':');
        if (colon != std::string::npos) {
            out->host = util::utf8_to_wide(hostport.substr(0, colon));
            out->port = (INTERNET_PORT)atoi(hostport.c_str() + colon + 1);
        } else {
            out->host = util::utf8_to_wide(hostport);
        }
    }
    if (out->port == 0) out->port = out->https ? 443 : 80;
    if (out->host.empty()) { *err = "URL has no host"; return false; }
    return true;
}

std::string last_error(const char* where) {
    DWORD code = GetLastError();
    LPWSTR buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code,
                             MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                             (LPWSTR)&buf, 0, nullptr);
    std::string msg = n && buf ? util::wide_to_utf8(buf) : ("error code " + std::to_string(code));
    if (buf) LocalFree(buf);
    return std::string(where) + " failed: " + msg;
}

} // namespace

HttpResult http_request(const std::string& url, const char* verb, const std::string& body,
                        const std::vector<std::string>& headers, int timeout_ms) {
    HttpResult res;
    UrlParts parts;
    std::string err;
    if (!crack_url(url, &parts, &err)) {
        res.error = err;
        return res;
    }

    HINTERNET session = WinHttpOpen(L"LLM-PC-Agent/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { res.error = last_error("WinHttpOpen"); return res; }

    HINTERNET connect = nullptr, request = nullptr;
    do {
        if (!WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms)) {
            res.error = last_error("WinHttpSetTimeouts");
            break;
        }
        connect = WinHttpConnect(session, parts.host.c_str(), parts.port, 0);
        if (!connect) { res.error = last_error("WinHttpConnect"); break; }

        DWORD flags = parts.https ? WINHTTP_FLAG_SECURE : 0;
        request = WinHttpOpenRequest(connect, util::utf8_to_wide(verb).c_str(), parts.path.c_str(),
                                     nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!request) { res.error = last_error("WinHttpOpenRequest"); break; }

        if (parts.https) {
            // Local LLM servers often use self-signed certificates; do not hard-fail on them.
            DWORD sec_flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                              SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                              SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                              SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
            WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &sec_flags, sizeof(sec_flags));
        }

        std::wstring hdrs = L"Content-Type: application/json\r\nAccept: application/json\r\n";
        for (const auto& h : headers) hdrs += util::utf8_to_wide(h) + L"\r\n";

        BOOL sent = WinHttpSendRequest(request, hdrs.c_str(), (DWORD)-1,
                                       body.empty() ? WINHTTP_NO_REQUEST_DATA
                                                    : (LPVOID)body.data(),
                                       (DWORD)body.size(), (DWORD)body.size(), 0);
        if (!sent) { res.error = last_error("WinHttpSendRequest"); break; }
        if (!WinHttpReceiveResponse(request, nullptr)) { res.error = last_error("WinHttpReceiveResponse"); break; }

        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        res.status = status;

        std::string raw;
        char chunk[65536];
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(request, &avail)) { res.error = last_error("WinHttpQueryDataAvailable"); break; }
            if (avail == 0) break;
            DWORD to_read = avail < sizeof(chunk) ? avail : sizeof(chunk);
            DWORD read = 0;
            if (!WinHttpReadData(request, chunk, to_read, &read)) { res.error = last_error("WinHttpReadData"); break; }
            if (read == 0) break;
            raw.append(chunk, read);
        }
        if (!res.error.empty()) break;

        res.body = std::move(raw);
        res.ok = status >= 200 && status < 300;
        if (!res.ok && res.error.empty())
            res.error = "HTTP status " + std::to_string(status);
    } while (false);

    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return res;
}
