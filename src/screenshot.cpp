#include "screenshot.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cmath>

#include "util.h"

namespace {

BOOL CALLBACK monitor_enum_proc(HMONITOR, HDC, LPRECT rect, LPARAM lparam) {
    reinterpret_cast<std::vector<RECT>*>(lparam)->push_back(*rect);
    return TRUE;
}

// ---------------- PNG encoding (no zlib: stored deflate blocks) ----------------

struct Crc32 {
    uint32_t table[256];
    Crc32() {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[n] = c;
        }
    }
    uint32_t update(uint32_t crc, const uint8_t* data, size_t len) const {
        crc ^= 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i)
            crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
        return crc ^ 0xFFFFFFFFu;
    }
};

void put_u32be(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back((v >> 24) & 0xFF);
    out.push_back((v >> 16) & 0xFF);
    out.push_back((v >> 8) & 0xFF);
    out.push_back(v & 0xFF);
}

void png_chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data,
               const Crc32& crc) {
    put_u32be(out, (uint32_t)data.size());
    size_t type_at = out.size();
    for (int i = 0; i < 4; ++i) out.push_back((uint8_t)type[i]);
    out.insert(out.end(), data.begin(), data.end());
    uint32_t c = crc.update(0, &out[type_at], 4 + data.size());
    put_u32be(out, c);
}

uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

// ---------------- image scaling + grid ----------------

Image box_scale(const Image& src, int dst_w, int dst_h) {
    Image dst;
    dst.w = dst_w;
    dst.h = dst_h;
    dst.rgb.assign((size_t)dst_w * dst_h * 3, 0);
    for (int y = 0; y < dst_h; ++y) {
        int sy0 = (int)((int64_t)y * src.h / dst_h);
        int sy1 = (int)((int64_t)(y + 1) * src.h / dst_h);
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < dst_w; ++x) {
            int sx0 = (int)((int64_t)x * src.w / dst_w);
            int sx1 = (int)((int64_t)(x + 1) * src.w / dst_w);
            if (sx1 <= sx0) sx1 = sx0 + 1;
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row = &src.rgb[((size_t)sy * src.w) * 3];
                for (int sx = sx0; sx < sx1; ++sx) {
                    const uint8_t* px = row + (size_t)sx * 3;
                    r += px[0]; g += px[1]; b += px[2];
                    ++cnt;
                }
            }
            uint8_t* d = &dst.rgb[((size_t)y * dst_w + x) * 3];
            d[0] = (uint8_t)(r / cnt);
            d[1] = (uint8_t)(g / cnt);
            d[2] = (uint8_t)(b / cnt);
        }
    }
    return dst;
}

void draw_grid(Image* img, int step) {
    auto blend = [&](int x, int y, uint8_t amount) {
        uint8_t* p = &img->rgb[((size_t)y * img->w + x) * 3];
        p[0] = (uint8_t)(p[0] * (255 - amount) / 255);
        p[1] = (uint8_t)(p[1] * (255 - amount) / 255);
        p[2] = (uint8_t)(p[2] * (255 - amount) / 255);
    };
    for (int x = 0; x < img->w; x += step)
        for (int y = 0; y < img->h; ++y) blend(x, y, 70);
    for (int y = 0; y < img->h; y += step)
        for (int x = 0; x < img->w; ++x) blend(x, y, 70);
}

} // namespace

ScreenshotResult capture_screen(const ScreenshotRequest& req) {
    ScreenshotResult res;
    struct Ctx {
        std::vector<RECT> monitors;
    } ctx;
    EnumDisplayMonitors(nullptr, nullptr, monitor_enum_proc, (LPARAM)&ctx);

    RECT region{};
    if (req.monitor_idx < 0 || ctx.monitors.empty()) {
        // Virtual desktop across all monitors (or none enumerated -> primary fallback).
        region.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        region.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        region.right = region.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        region.bottom = region.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    } else if (req.monitor_idx < (int)ctx.monitors.size()) {
        region = ctx.monitors[req.monitor_idx];
    } else {
        // Out of range: fall back to the first monitor.
        region = ctx.monitors[0];
    }

    int full_w = region.right - region.left;
    int full_h = region.bottom - region.top;
    res.full_w = full_w;
    res.full_h = full_h;
    if (full_w <= 0 || full_h <= 0) {
        res.error = "invalid monitor geometry";
        return res;
    }

    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HBITMAP bmp = nullptr, old_bmp = nullptr;
    uint8_t* bits = nullptr;

    do {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = full_w;
        bmi.bmiHeader.biHeight = -full_h; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
        if (!bmp || !bits) {
            res.error = "CreateDIBSection failed";
            break;
        }
        old_bmp = (HBITMAP)SelectObject(mem_dc, bmp);
        if (!BitBlt(mem_dc, 0, 0, full_w, full_h, screen_dc, region.left, region.top,
                    SRCCOPY | CAPTUREBLT)) {
            res.error = "BitBlt failed (screen capture is blocked?)";
            break;
        }

        Image full;
        full.w = full_w;
        full.h = full_h;
        full.rgb.resize((size_t)full_w * full_h * 3);
        for (int y = 0; y < full_h; ++y) {
            const uint8_t* src = bits + (size_t)y * full_w * 4;
            uint8_t* dst = &full.rgb[(size_t)y * full_w * 3];
            for (int x = 0; x < full_w; ++x) {
                dst[x * 3 + 0] = src[x * 4 + 2]; // BGRX -> RGB
                dst[x * 3 + 1] = src[x * 4 + 1];
                dst[x * 3 + 2] = src[x * 4 + 0];
            }
        }

        Image final_img = std::move(full);
        if (req.max_width > 0 && final_img.w > req.max_width) {
            int dst_w = req.max_width;
            int dst_h = (int)std::llround((double)final_img.h * dst_w / final_img.w);
            if (dst_h < 1) dst_h = 1;
            res.scale_x = (double)final_img.w / dst_w;
            res.scale_y = (double)final_img.h / dst_h;
            final_img = box_scale(final_img, dst_w, dst_h);
        } else {
            res.scale_x = 1.0;
            res.scale_y = 1.0;
        }
        if (req.draw_grid) draw_grid(&final_img, 100);
        res.img = std::move(final_img);
        res.png_b64 = encode_png_b64(res.img);
        res.ok = true;
    } while (false);

    if (old_bmp) SelectObject(mem_dc, old_bmp);
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);
    return res;
}

std::string encode_png_b64(const Image& img) {
    static const Crc32 crc;
    std::vector<uint8_t> png;
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    png.insert(png.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr(13);
    put_u32be(ihdr, (uint32_t)img.w);
    put_u32be(ihdr, (uint32_t)img.h);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // color type: truecolor RGB
    png_chunk(png, "IHDR", ihdr, crc);

    // Raw scanlines with filter byte 0.
    size_t stride = (size_t)img.w * 3;
    std::vector<uint8_t> raw;
    raw.reserve((stride + 1) * img.h);
    for (int y = 0; y < img.h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), &img.rgb[(size_t)y * stride], &img.rgb[(size_t)y * stride + stride]);
    }

    // zlib stream: 0x78 0x01 header + stored deflate blocks + adler32.
    std::vector<uint8_t> z;
    z.push_back(0x78);
    z.push_back(0x01);
    size_t off = 0;
    while (off < raw.size()) {
        size_t n = raw.size() - off;
        if (n > 65535) n = 65535;
        bool last = (off + n == raw.size());
        z.push_back(last ? 1 : 0);
        z.push_back((uint8_t)(n & 0xFF));
        z.push_back((uint8_t)(n >> 8));
        z.push_back((uint8_t)(~n & 0xFF));
        z.push_back((uint8_t)((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
        off += n;
    }
    uint32_t ad = adler32(raw.data(), raw.size());
    put_u32be(z, ad);
    png_chunk(png, "IDAT", z, crc);
    png_chunk(png, "IEND", {}, crc);
    return util::base64_encode(png.data(), png.size());
}
