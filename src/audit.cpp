#include "audit.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>

#include <cstdio>
#include <ctime>

#include "json.h"
#include "util.h"

namespace {

std::wstring ensure_dir(std::wstring path) {
    if (!path.empty()) CreateDirectoryW(path.c_str(), nullptr); // ok if exists
    return path;
}

// YYYYMMDD as int, for rotation decisions.
int today_yyyymmdd() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

std::string date_string(int yyyymmdd) {
    return std::to_string(yyyymmdd);
}

std::string iso_utc_now() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900,
                  tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

// Deletes files matching <dir>\<prefix>-<8 digits>.<ext> whose date is older than keep_days.
void prune_old_files(const std::wstring& dir, const std::wstring& prefix, const std::wstring& ext,
                     int keep_days) {
    std::wstring mask = dir + L"\\" + prefix + L"-????????" + ext;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(mask.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::time_t now = std::time(nullptr);
    do {
        const std::wstring name = fd.cFileName;
        size_t dash = name.rfind(L'-');
        size_t dot = name.rfind(L'.');
        if (dash == std::wstring::npos || dot == std::wstring::npos || dot <= dash + 1) continue;
        std::wstring num = name.substr(dash + 1, dot - dash - 1);
        if (num.size() != 8) continue;
        int file_day = _wtoi(num.c_str());
        if (file_day <= 0) continue;
        std::tm tmf{};
        tmf.tm_year = file_day / 10000 - 1900;
        tmf.tm_mon = (file_day / 100) % 100 - 1;
        tmf.tm_mday = file_day % 100;
        tmf.tm_hour = 12;
        std::time_t tf = _mkgmtime(&tmf);
        if (tf <= 0) continue;
        if (difftime(now, tf) / 86400.0 > keep_days)
            DeleteFileW((dir + L"\\" + name).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

bool append_line(const std::wstring& path, const std::string& line) {
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    SetFilePointer(h, 0, nullptr, FILE_END);
    DWORD written = 0;
    std::string data = line + "\n";
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr);
    CloseHandle(h);
    return ok;
}

} // namespace

std::wstring app_data_dir() {
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir(exe);
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir.resize(slash);
    // Prefer a portable folder next to the exe; fall back to %APPDATA%\RootPilot.
    std::wstring probe = ensure_dir(dir + L"\\logs");
    DWORD attrs = GetFileAttributesW(probe.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) return dir;
    wchar_t appdata[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appdata))) {
        std::wstring ad = std::wstring(appdata) + L"\\RootPilot";
        ensure_dir(ad);
        return ad;
    }
    return dir;
}

std::wstring logs_dir() {
    return ensure_dir(app_data_dir() + L"\\logs");
}

void AuditLog::record(const std::string& actor, const std::string& event,
                      const std::string& details_json_object) {
    std::lock_guard<std::mutex> lock(mutex_);
    int day = today_yyyymmdd();
    std::wstring path = dir_ + L"\\audit-" + util::utf8_to_wide(date_string(day)) + L".jsonl";
    ensure_dir(dir_);

    json::Value rec(json::Object{});
    rec.set("ts", json::Value(iso_utc_now()));
    rec.set("actor", json::Value(actor));
    rec.set("event", json::Value(event));
    if (!details_json_object.empty()) {
        json::Value details;
        if (json::Value::parse(details_json_object, &details) && details.is_object()) {
            for (const auto& kv : details.as_object()) rec.set(kv.first, kv.second);
        }
    }
    append_line(path, rec.dump());
    current_path_ = path;
}

void FileLogSink::write(const LogLine& line) {
    std::lock_guard<std::mutex> lock(mutex_);
    ensure_dir(dir_);
    int day = today_yyyymmdd();
    if (day != current_day_ || current_path_.empty()) {
        current_path_ = dir_ + L"\\rootpilot-" + util::utf8_to_wide(date_string(day)) + L".log";
        current_day_ = day;
        prune_old_files(dir_, L"rootpilot", L".log", 7);
    }
    const char* tag = "I";
    switch (line.level) {
    case LogLevel::Warn: tag = "W"; break;
    case LogLevel::Error: tag = "E"; break;
    case LogLevel::Net: tag = "N"; break;
    case LogLevel::Tool: tag = "T"; break;
    default: tag = "I"; break;
    }
    append_line(current_path_, line.time + " [" + tag + "] " + line.text);
}
