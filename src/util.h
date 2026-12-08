// Small shared utilities: UTF conversions, base64, time strings.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace util {

std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& s);

// Multi-byte -> UTF-8 using a Win32 code page (used for console output of run_command).
std::string convert_to_utf8(const std::string& bytes, unsigned code_page);

std::string base64_encode(const uint8_t* data, size_t len);
inline std::string base64_encode(const std::vector<uint8_t>& data) {
    return base64_encode(data.data(), data.size());
}

// "HH:MM:SS" local time, for the event log.
std::string now_hms();

std::string trim(const std::string& s);

bool starts_with(const std::string& s, const std::string& prefix);
bool ends_with(const std::string& s, const std::string& suffix);

} // namespace util
