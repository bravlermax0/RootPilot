// Tool implementations exposed to the model. Every call is gated by Permissions.
#pragma once

#include <mutex>
#include <string>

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
};

class ToolEnv {
public:
    CoordMapper coords;
    ScreenshotResult last_screenshot; // guarded by shot_mutex_

    void store_screenshot(ScreenshotResult r) {
        std::lock_guard<std::mutex> lock(shot_mutex_);
        last_screenshot = std::move(r);
        coords.update(last_screenshot.scale_x, last_screenshot.scale_y);
    }
    bool get_screenshot(ScreenshotResult* out) {
        std::lock_guard<std::mutex> lock(shot_mutex_);
        if (!last_screenshot.ok) return false;
        *out = last_screenshot;
        return true;
    }

private:
    std::mutex shot_mutex_;
};

// JSON schema of tools currently allowed by permissions (sent as "tools" to the API).
json::Value tool_schemas_for(const Permissions& perms);

// Executes one tool call; always returns a ToolOutcome (ok=false carries the reason).
ToolOutcome execute_tool(const std::string& name, const json::Value& args, Permissions& perms,
                         ToolEnv& env);
