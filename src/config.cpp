#include "config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "audit.h"
#include "json.h"

std::wstring config_path() {
    return app_data_dir() + L"\\config.json";
}

bool load_config(const std::wstring& path, AppConfig* out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string raw;
    char chunk[8192];
    DWORD n = 0;
    while (ReadFile(h, chunk, sizeof(chunk), &n, nullptr) && n > 0) raw.append(chunk, n);
    CloseHandle(h);

    json::Value v;
    if (!json::Value::parse(raw, &v) || !v.is_object()) return false;
    auto get_str = [&](const char* k, std::string* dst) {
        const json::Value* x = v.find(k);
        if (x && x->is_string()) *dst = x->as_string();
    };
    auto get_flt = [&](const char* k, auto* dst) {
        const json::Value* x = v.find(k);
        if (x && x->is_number()) *dst = x->as_number();
    };
    auto get_int = [&](const char* k, int* dst) {
        const json::Value* x = v.find(k);
        if (x && x->is_number()) *dst = (int)x->as_int();
    };
    auto get_bool = [&](const char* k, bool* dst) {
        const json::Value* x = v.find(k);
        if (x && x->is_bool()) *dst = x->as_bool();
    };

    get_str("base_url", &out->base_url);
    get_str("api_key", &out->api_key);
    get_str("model", &out->model);
    get_flt("temperature", &out->temperature);
    get_int("max_tokens", &out->max_tokens);
    get_int("timeout_s", &out->timeout_s);
    get_str("system_prompt", &out->system_prompt);
    get_int("max_steps", &out->max_steps);
    get_int("step_delay_ms", &out->step_delay_ms);
    get_bool("auto_mode", &out->auto_mode);
    get_bool("send_screenshot", &out->send_screenshot);
    get_int("screenshot_max_width", &out->screenshot_max_width);
    get_int("language", &out->language);
    get_int("theme", &out->theme);
    get_flt("font_scale", &out->font_scale);
    get_flt("price_prompt", &out->price_prompt);
    get_flt("price_completion", &out->price_completion);
    get_bool("perm_master", &out->perm_master);
    get_bool("perm_screen", &out->perm_screen);
    get_bool("perm_input", &out->perm_input);
    get_bool("perm_files", &out->perm_files);
    get_bool("perm_commands", &out->perm_commands);
    return true;
}

bool save_config(const std::wstring& path, const AppConfig& cfg) {
    json::Value v(json::Object{});
    v.set("version", json::Value("1.0.0"));
    v.set("base_url", json::Value(cfg.base_url));
    v.set("api_key", json::Value(cfg.api_key));
    v.set("model", json::Value(cfg.model));
    v.set("temperature", json::Value(cfg.temperature));
    v.set("max_tokens", json::Value((int64_t)cfg.max_tokens));
    v.set("timeout_s", json::Value(cfg.timeout_s));
    v.set("system_prompt", json::Value(cfg.system_prompt));
    v.set("max_steps", json::Value(cfg.max_steps));
    v.set("step_delay_ms", json::Value(cfg.step_delay_ms));
    v.set("auto_mode", json::Value(cfg.auto_mode));
    v.set("send_screenshot", json::Value(cfg.send_screenshot));
    v.set("screenshot_max_width", json::Value(cfg.screenshot_max_width));
    v.set("language", json::Value(cfg.language));
    v.set("theme", json::Value(cfg.theme));
    v.set("font_scale", json::Value((double)cfg.font_scale));
    v.set("price_prompt", json::Value(cfg.price_prompt));
    v.set("price_completion", json::Value(cfg.price_completion));
    v.set("perm_master", json::Value(cfg.perm_master));
    v.set("perm_screen", json::Value(cfg.perm_screen));
    v.set("perm_input", json::Value(cfg.perm_input));
    v.set("perm_files", json::Value(cfg.perm_files));
    v.set("perm_commands", json::Value(cfg.perm_commands));

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string data = v.dump(2);
    DWORD written = 0;
    BOOL ok = WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr);
    CloseHandle(h);
    return ok;
}
