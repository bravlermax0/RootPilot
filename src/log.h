// Thread-safe event log shared by UI, agent worker and tools.
#pragma once

#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "util.h"

enum class LogLevel { Info, Warn, Error, Net, Tool };

struct LogLine {
    LogLevel level = LogLevel::Info;
    std::string time;
    std::string text;
};

// Optional sink (e.g. daily log file). Implemented in audit.cpp.
class LogSink {
public:
    virtual ~LogSink() = default;
    virtual void write(const LogLine& line) = 0;
};

class EventLog {
public:
    void add(LogLevel level, const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex_);
        LogLine line{level, util::now_hms(), text};
        lines_.push_back(line);
        while (lines_.size() > kMaxLines) lines_.pop_front();
        for (auto& sink : sinks_) {
            if (sink) sink->write(line);
        }
    }
    void info(const std::string& t) { add(LogLevel::Info, t); }
    void warn(const std::string& t) { add(LogLevel::Warn, t); }
    void error(const std::string& t) { add(LogLevel::Error, t); }
    void net(const std::string& t) { add(LogLevel::Net, t); }
    void tool(const std::string& t) { add(LogLevel::Tool, t); }

    void add_sink(std::shared_ptr<LogSink> sink) {
        std::lock_guard<std::mutex> lock(mutex_);
        sinks_.push_back(std::move(sink));
    }

    void snapshot(std::vector<LogLine>& out) const {
        std::lock_guard<std::mutex> lock(mutex_);
        out.assign(lines_.begin(), lines_.end());
    }

private:
    static constexpr size_t kMaxLines = 600;
    mutable std::mutex mutex_;
    std::deque<LogLine> lines_;
    std::vector<std::shared_ptr<LogSink>> sinks_;
};
