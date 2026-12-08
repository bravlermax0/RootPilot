// Audit log (append-only JSONL: who/what/when) and daily log-file sink with rotation.
#pragma once

#include <memory>
#include <mutex>
#include <string>

#include "log.h"

// Directory with logs/, audit/ and config.json. Portable: <exe_dir> when writable,
// otherwise %APPDATA%\RootPilot.
std::wstring app_data_dir();
std::wstring logs_dir();  // app_data_dir + "\\logs"

// Appends JSONL audit records to logs\audit-YYYYMMDD.jsonl (rotation: keep 30 days).
class AuditLog {
public:
    explicit AuditLog(std::wstring dir) : dir_(std::move(dir)) {}

    // One JSON line per event. `actor` is "user", "model" or "app".
    void record(const std::string& actor, const std::string& event,
                const std::string& details_json_object);

private:
    std::wstring dir_;
    std::mutex mutex_;
    std::wstring current_path_;
};

// Daily event-log file: logs\rootpilot-YYYYMMDD.log; deletes files older than 7 days.
class FileLogSink : public LogSink {
public:
    explicit FileLogSink(std::wstring dir) : dir_(std::move(dir)) {}
    void write(const LogLine& line) override;

private:
    std::wstring dir_;
    std::mutex mutex_;
    std::wstring current_path_;
    int current_day_ = -1;
};
