// Screen capture via GDI, downscaling, coordinate grid overlay and PNG encoding.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb; // 3 bytes per pixel, top-down
};

struct ScreenshotRequest {
    int monitor_idx = 0;    // -1 = all monitors as one virtual desktop
    bool draw_grid = true;  // 100px coordinate grid over the final (scaled) image
    int max_width = 1280;   // downscale so width <= max_width (0 = keep original)
};

struct ScreenshotResult {
    bool ok = false;
    std::string error;
    Image img;              // final (scaled) image sent to the model / shown in UI
    int full_w = 0, full_h = 0; // captured region size in real screen pixels
    double scale_x = 1.0, scale_y = 1.0; // real = screenshot_coord * scale_x/y
    std::string png_b64;    // base64 PNG of `img`
};

ScreenshotResult capture_screen(const ScreenshotRequest& req);

// Encode RGB image to PNG (deflate "stored" blocks — no zlib dependency), then base64.
std::string encode_png_b64(const Image& img);
