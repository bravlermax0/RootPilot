// Dear ImGui UI rendered on top of Win32 + DirectX 11 (see main.cpp for the host).
#pragma once

#include <d3d11.h>

#include <mutex>
#include <string>
#include <vector>

#include "agent.h"
#include "log.h"
#include "permissions.h"
#include "tools.h"

class Gui {
public:
    Gui(Permissions& perms, EventLog& log, Agent& agent);
    ~Gui();

    void set_device(ID3D11Device* device, ID3D11DeviceContext* context);
    void draw();

private:
    void draw_connection_panel();
    void draw_permissions_panel();
    void draw_run_panel();
    void draw_chat();
    void draw_right_tabs();
    void draw_status_bar();
    void apply_settings();
    void refresh_models_async();
    void update_preview_texture();

    Permissions& perms_;
    EventLog& log_;
    Agent& agent_;

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    ID3D11ShaderResourceView* preview_srv_ = nullptr;
    int preview_tex_w_ = 0, preview_tex_h_ = 0;
    uint64_t preview_version_seen_ = 0;

    // connection widgets
    char url_buf_[256];
    char key_buf_[128];
    char model_buf_[128];
    float temperature_ = 0.4f;
    int max_tokens_ = 2048;
    int timeout_s_ = 120;

    std::mutex models_mutex_;
    std::vector<std::string> models_;
    std::string models_error_;
    bool models_refreshing_ = false;

    // run config
    bool auto_mode_ = false;
    int max_steps_ = 15;
    int step_delay_ms_ = 1000;
    int shot_max_width_ = 1280;
    bool send_shot_ = false;
    char system_prompt_[8192];
    bool show_system_prompt_ = false;

    char task_input_[4096] = "";
    bool scroll_chat_to_bottom_ = false;

    std::vector<ChatEntry> chat_cache_;
    std::vector<PendingApproval> pending_cache_;
    std::vector<LogLine> log_cache_;
};
