// Persistent application settings (config.json next to the exe or in %APPDATA%\RootPilot).
#pragma once

#include <string>

struct AppConfig {
    // connection
    std::string base_url = "http://127.0.0.1:8080";
    std::string api_key;
    std::string model;
    double temperature = 0.4;
    int max_tokens = 2048;
    int timeout_s = 120;
    // agent run
    std::string system_prompt; // empty -> built-in default
    int max_steps = 15;
    int step_delay_ms = 1000;
    bool auto_mode = false;
    bool send_screenshot = false;
    int screenshot_max_width = 1280;
    // appearance / localization
    int language = 0; // 0 = system, 1 = Russian, 2 = English
    int theme = 0;    // 0 = dark, 1 = light
    float font_scale = 1.0f;
    // statistics pricing (USD per 1M tokens; 0 for local models)
    double price_prompt = 0.0;
    double price_completion = 0.0;
    // permissions (restored on start; kill-switch is always off at start)
    bool perm_master = false;
    bool perm_screen = false;
    bool perm_input = false;
    bool perm_files = false;
    bool perm_commands = false;
};

std::wstring config_path();
bool load_config(const std::wstring& path, AppConfig* out);
bool save_config(const std::wstring& path, const AppConfig& cfg);
