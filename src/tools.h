// Tool implementations exposed to the model. Every call is gated by Permissions.
#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "json.h"
#include "permissions.h"
#include "screenshot.h"

// Maps model-side coordinates (pixels in the last screenshot sent to the model)
// back to real screen pixels. Updated by take_screenshot.
class CoordMapper {
public:
    void update(double scale_x, double scale_y) {
        std::lock_guard<std::mutex> lock(mutex_);
        scale_x_ = scale_x;
        scale_y_ = scale_y;
        has_ = true;
    }
    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        has_ = false;
        scale_x_ = scale_y_ = 1.0;
    }
    // Converts in place; no-op when no screenshot has been taken yet.
    void to_screen(double& x, double& y) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (has_) {
            x *= scale_x_;
            y *= scale_y_;
        }
    }

private:
    mutable std::mutex mutex_;
    bool has_ = false;
    double scale_x_ = 1.0, scale_y_ = 1.0;
};

struct ToolOutcome {
    bool ok = false;
    std::string text; // returned to the model as the tool result content
    // For take_screenshot: PNG (base64) delivered to the UI preview and (optionally)
    // back to the model as an image message, instead of being embedded in text.
    bool has_image = false;
    std::string image_b64;
    Image image; // raw RGB for the UI preview texture
    uint64_t shot_id = 0;
};

// One saved frame in the screenshot history.
struct ShotEntry {
    uint64_t id = 0;
    std::string time; // "HH:MM:SS"
    Image img;
    std::string b64;
};

class ToolEnv {
public:
    CoordMapper coords;

    // Stores the latest screenshot and pushes it into the ring history.
    // Returns the assigned screenshot id.
    uint64_t store_screenshot(ScreenshotResult r);
    bool get_screenshot(ScreenshotResult* out);
    void get_history(std::vector<ShotEntry>& out) const;

private:
    static constexpr size_t kMaxHistory = 6;
    mutable std::mutex shot_mutex_;
    ScreenshotResult last_;
    std::deque<ShotEntry> history_;
    uint64_t next_shot_id_ = 1;
};

// JSON schema of tools currently allowed by permissions (sent as "tools" to the API).
json::Value tool_schemas_for(const Permissions& perms);

// Executes one tool call; always returns a ToolOutcome (ok=false carries the reason).
ToolOutcome execute_tool(const std::string& name, const json::Value& args, Permissions& perms,
                         ToolEnv& env);

// Tools that always require explicit user confirmation, even in auto mode
// (any modification of the file system).
bool tool_requires_confirmation(const std::string& name);
