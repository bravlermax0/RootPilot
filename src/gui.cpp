#include "gui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "imgui.h"
#include "llm_client.h"
#include "util.h"

namespace {

ImVec4 col_text_muted() { return ImVec4(0.62f, 0.62f, 0.66f, 1.0f); }
ImVec4 col_ok() { return ImVec4(0.45f, 0.85f, 0.50f, 1.0f); }
ImVec4 col_err() { return ImVec4(0.92f, 0.45f, 0.42f, 1.0f); }
ImVec4 col_warn() { return ImVec4(0.95f, 0.75f, 0.35f, 1.0f); }
ImVec4 col_user() { return ImVec4(0.55f, 0.75f, 1.00f, 1.0f); }
ImVec4 col_accent() { return ImVec4(0.65f, 0.85f, 1.00f, 1.0f); }
ImVec4 col_kill() { return ImVec4(0.95f, 0.25f, 0.22f, 1.0f); }

const char* state_label(AgentState s) {
    switch (s) {
    case AgentState::Idle: return u8"Простой";
    case AgentState::Working: return u8"Работает";
    case AgentState::WaitingApproval: return u8"Ждёт подтверждения";
    case AgentState::WaitingContinue: return u8"Ждёт «Продолжить»";
    case AgentState::Finished: return u8"Завершено";
    case AgentState::Killed: return u8"АВАРИЙНЫЙ СТОП";
    }
    return "?";
}

} // namespace

Gui::Gui(Permissions& perms, EventLog& log, Agent& agent)
    : perms_(perms), log_(log), agent_(agent) {
    std::snprintf(url_buf_, sizeof(url_buf_), "http://127.0.0.1:8080");
    std::snprintf(key_buf_, sizeof(key_buf_), "");
    std::snprintf(model_buf_, sizeof(model_buf_), "");
    std::snprintf(system_prompt_, sizeof(system_prompt_), "%s", "");
}

Gui::~Gui() {
    if (preview_srv_) preview_srv_->Release();
}

void Gui::set_device(ID3D11Device* device, ID3D11DeviceContext* context) {
    device_ = device;
    context_ = context;
}

void Gui::apply_settings() {
    AgentSettings s;
    s.llm.base_url = url_buf_;
    s.llm.api_key = key_buf_;
    s.llm.model = model_buf_;
    s.llm.temperature = temperature_;
    s.llm.max_tokens = max_tokens_;
    s.llm.timeout_ms = timeout_s_ * 1000;
    s.system_prompt = system_prompt_;
    s.max_steps = max_steps_;
    s.step_delay_ms = step_delay_ms_;
    s.auto_mode = auto_mode_;
    s.send_screenshot_to_model = send_shot_;
    s.screenshot_max_width = shot_max_width_;
    agent_.set_settings(s);
}

void Gui::refresh_models_async() {
    if (models_refreshing_) return;
    models_refreshing_ = true;
    {
        std::lock_guard<std::mutex> lk(models_mutex_);
        models_error_.clear();
    }
    LlmClient client = LlmClient([&] {
        AgentSettings s = agent_.settings();
        s.llm.base_url = url_buf_;
        s.llm.api_key = key_buf_;
        s.llm.timeout_ms = timeout_s_ * 1000;
        return s.llm;
    }());
    std::thread([this, client] {
        std::string err;
        std::vector<std::string> models = client.list_models(&err);
        {
            std::lock_guard<std::mutex> lk(models_mutex_);
            models_ = std::move(models);
            models_error_ = err;
        }
        models_refreshing_ = false;
        if (!err.empty()) log_.error("Список моделей: " + err);
        else log_.net("Список моделей обновлён");
    }).detach();
}

void Gui::update_preview_texture() {
    uint64_t v = agent_.preview_version();
    if (v == preview_version_seen_ || !device_) return;
    Image img;
    if (!agent_.get_preview(&img)) return;
    preview_version_seen_ = v;

    // RGB -> RGBA (D3D11 needs 4-byte-aligned formats).
    std::vector<uint8_t> rgba((size_t)img.w * img.h * 4);
    for (int y = 0; y < img.h; ++y) {
        const uint8_t* src = &img.rgb[(size_t)y * img.w * 3];
        uint8_t* dst = &rgba[(size_t)y * img.w * 4];
        for (int x = 0; x < img.w; ++x) {
            dst[x * 4 + 0] = src[x * 3 + 0];
            dst[x * 4 + 1] = src[x * 3 + 1];
            dst[x * 4 + 2] = src[x * 3 + 2];
            dst[x * 4 + 3] = 255;
        }
    }

    if (preview_srv_) { preview_srv_->Release(); preview_srv_ = nullptr; }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = img.w;
    desc.Height = img.h;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba.data();
    init.SysMemPitch = img.w * 4;
    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(device_->CreateTexture2D(&desc, &init, &tex))) {
        device_->CreateShaderResourceView(tex, nullptr, &preview_srv_);
        tex->Release();
        preview_tex_w_ = img.w;
        preview_tex_h_ = img.h;
    }
}

void Gui::draw() {
    apply_settings();
    update_preview_texture();

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("LLM PC Agent", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();

    draw_connection_panel();
    ImGui::Spacing();
    draw_permissions_panel();
    ImGui::Spacing();
    draw_run_panel();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    float body_h = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - 8.0f;
    ImGui::BeginChild("body", ImVec2(0, body_h), false);
    float chat_w = ImGui::GetContentRegionAvail().x * 0.60f;
    ImGui::BeginChild("chat_panel", ImVec2(chat_w, 0), true);
    draw_chat();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("right_panel", ImVec2(0, 0), true);
    draw_right_tabs();
    ImGui::EndChild();
    ImGui::EndChild();

    draw_status_bar();
    ImGui::End();
}

void Gui::draw_connection_panel() {
    if (!ImGui::CollapsingHeader(u8"1. Подключение к LLM (OpenAI-совместимый сервер)",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;

    ImGui::PushItemWidth(280);
    ImGui::InputText("##url", url_buf_, sizeof(url_buf_));
    ImGui::SameLine();
    ImGui::BeginDisabled(models_refreshing_);
    if (ImGui::Button(u8"Обновить модели")) refresh_models_async();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled(u8"URL сервера (например http://127.0.0.1:8080)");

    {
        std::lock_guard<std::mutex> lk(models_mutex_);
        ImGui::PushItemWidth(280);
        std::string current = model_buf_;
        if (ImGui::BeginCombo("##models", model_buf_)) {
            for (const auto& m : models_) {
                bool selected = current == m;
                if (ImGui::Selectable(m.c_str(), selected))
                    std::snprintf(model_buf_, sizeof(model_buf_), "%s", m.c_str());
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (!models_error_.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(col_err(), "%s", models_error_.c_str());
        }
        ImGui::PopItemWidth();
    }

    ImGui::InputText(u8"API-ключ (не обязателен)", key_buf_, sizeof(key_buf_),
                     ImGuiInputTextFlags_Password);
    ImGui::SameLine();
    ImGui::TextDisabled(u8"модель: %s", model_buf_[0] ? model_buf_ : u8"<не выбрана>");
    ImGui::PopItemWidth();

    ImGui::SliderFloat(u8"Temperature", &temperature_, 0.0f, 2.0f, "%.2f");
    ImGui::SliderInt(u8"Max tokens", &max_tokens_, 128, 32768);
    ImGui::SliderInt(u8"Таймаут запроса, c", &timeout_s_, 10, 600);
}

void Gui::draw_permissions_panel() {
    if (!ImGui::CollapsingHeader(u8"2. Доступы и защита", ImGuiTreeNodeFlags_DefaultOpen)) return;

    Permissions::Snapshot snap = perms_.snapshot();
    if (snap.killed) {
        ImGui::TextColored(col_kill(), u8"*** АВАРИЙНЫЙ СТОП АКТИВЕН — все действия заблокированы ***");
        if (ImGui::Button(u8"Сбросить аварийный стоп")) agent_.clear_kill_switch();
        ImGui::SameLine();
    }

    bool master = snap.master;
    if (ImGui::Checkbox(u8"ПОЛНЫЙ ДОСТУП (master switch)", &master)) {
        perms_.set_master(master);
        log_.info(master ? "Master switch включён" : "Master switch выключен");
    }

    struct Toggle { const char* label; Perm perm; };
    static const Toggle kToggles[] = {
        {u8"Экран (скриншоты, сетка)", Perm::Screen},
        {u8"Ввод (мышь, клавиатура)", Perm::Input},
        {u8"Файлы (чтение, запись, удаление)", Perm::Files},
        {u8"Команды (cmd/PowerShell)", Perm::Commands},
    };
    for (const auto& t : kToggles) {
        bool on = snap.flags[(int)t.perm];
        if (ImGui::Checkbox(t.label, &on)) {
            perms_.set(t.perm, on);
            log_.info(std::string(t.label) + ": " + (on ? "вкл" : "выкл"));
        }
    }

    if (ImGui::Button(u8"Пресет: только чтение и экран")) {
        perms_.apply_preset_readonly();
        log_.info(u8"Пресет «только чтение и экран»");
    }
    ImGui::SameLine();
    if (ImGui::Button(u8"Пресет: полный доступ")) {
        perms_.apply_preset_full();
        log_.warn(u8"Пресет «полный доступ»: модель может управлять ПК");
    }
    ImGui::SameLine();
    if (ImGui::Button(u8"Пресет: сброс")) {
        perms_.apply_preset_reset();
        log_.info(u8"Пресет «сброс»: все права сняты");
    }
}

void Gui::draw_run_panel() {
    if (!ImGui::CollapsingHeader(u8"3. Режим работы агента", ImGuiTreeNodeFlags_DefaultOpen)) return;

    int mode = auto_mode_ ? 1 : 0;
    if (ImGui::RadioButton(u8"По шагам (подтверждение действий)", &mode, 0)) auto_mode_ = false;
    ImGui::SameLine();
    if (ImGui::RadioButton(u8"Авто-цикл", &mode, 1)) auto_mode_ = true;
    ImGui::SliderInt(u8"Лимит шагов", &max_steps_, 1, 100);
    ImGui::SliderInt(u8"Задержка авто-цикла, мс", &step_delay_ms_, 0, 10000);
    ImGui::SliderInt(u8"Ширина скриншота (пикс., 0 = как есть)", &shot_max_width_, 0, 1920);
    ImGui::Checkbox(u8"Отправлять скриншоты модели (vision)", &send_shot_);
    ImGui::Checkbox(u8"Показать/редактировать system prompt", &show_system_prompt_);
    if (show_system_prompt_) {
        if (system_prompt_[0] == '\0') {
            AgentSettings s = agent_.settings();
            std::snprintf(system_prompt_, sizeof(system_prompt_), "%s", s.system_prompt.c_str());
        }
        ImGui::InputTextMultiline("##sysprompt", system_prompt_, sizeof(system_prompt_),
                                  ImVec2(-1, 120));
    }

    ImGui::Spacing();
    ImVec4 btn = perms_.killed() ? col_kill() : ImVec4(0.75f, 0.15f, 0.12f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, btn);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, btn);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, btn);
    if (ImGui::Button(u8"АВАРИЙНЫЙ СТОП (Ctrl+Alt+S / Esc)")) agent_.emergency_stop();
    ImGui::PopStyleColor(3);
    ImGui::SameLine();
    if (ImGui::Button(u8"Продолжить шаг")) agent_.continue_step();
    ImGui::SameLine();
    if (ImGui::Button(u8"Очистить диалог")) agent_.reset_conversation();
}

void Gui::draw_chat() {
    ImGui::TextUnformatted(u8"Чат и журнал агента");
    ImGui::Separator();

    agent_.get_chat(chat_cache_);
    float input_h = ImGui::GetFrameHeightWithSpacing() * 2.2f;
    float list_h = ImGui::GetContentRegionAvail().y - input_h;
    ImGui::BeginChild("chat_scroll", ImVec2(0, list_h), false, ImGuiWindowFlags_HorizontalScrollbar);
    for (const auto& e : chat_cache_) {
        switch (e.kind) {
        case ChatEntry::Kind::User:
            ImGui::PushStyleColor(ImGuiCol_Text, col_user());
            ImGui::TextWrapped(u8">> %s", e.text.c_str());
            ImGui::PopStyleColor();
            break;
        case ChatEntry::Kind::Assistant:
            ImGui::TextWrapped(u8"%s", e.text.c_str());
            break;
        case ChatEntry::Kind::Info:
            ImGui::TextColored(col_text_muted(), u8"%s", e.text.c_str());
            break;
        case ChatEntry::Kind::Error:
            ImGui::TextColored(col_err(), u8"%s", e.text.c_str());
            break;
        case ChatEntry::Kind::ToolCall: {
            std::string title = std::string(e.pending ? "[?] " : (e.tool_ok ? "[OK] " : "[ERR] ")) +
                                e.tool_name + "(" + e.tool_args + ")";
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  e.pending ? col_warn() : (e.tool_ok ? col_ok() : col_err()));
            bool open = ImGui::CollapsingHeader(title.c_str());
            ImGui::PopStyleColor();
            if (open && !e.tool_result.empty()) {
                ImGui::Indent();
                ImGui::PushStyleColor(ImGuiCol_Text, e.tool_ok ? col_text_muted() : col_err());
                ImGui::TextWrapped(u8"%s", e.tool_result.c_str());
                ImGui::PopStyleColor();
                ImGui::Unindent();
            }
            break;
        }
        }
        ImGui::Spacing();
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) scroll_chat_to_bottom_ = true;
    if (scroll_chat_to_bottom_) {
        ImGui::SetScrollHereY(1.0f);
        scroll_chat_to_bottom_ = false;
    }
    ImGui::EndChild();

    ImGui::InputTextMultiline("##task", task_input_, sizeof(task_input_), ImVec2(-1, 64));
    if (ImGui::Button(u8"Отправить задачу агенту")) {
        std::string task = util::trim(task_input_);
        if (!task.empty()) {
            if (agent_.submit_task(task)) task_input_[0] = '\0';
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled(u8"Ctrl+Enter в будущем; сейчас — кнопка");
}

void Gui::draw_right_tabs() {
    if (ImGui::BeginTabBar("right_tabs")) {
        if (ImGui::BeginTabItem(u8"Скриншот")) {
            if (preview_srv_ && preview_tex_w_ > 0) {
                float avail_w = ImGui::GetContentRegionAvail().x;
                float avail_h = ImGui::GetContentRegionAvail().y;
                float scale = std::min(avail_w / preview_tex_w_, avail_h / preview_tex_h_);
                ImVec2 size(preview_tex_w_ * scale, preview_tex_h_ * scale);
                ImGui::Image((ImTextureID)(intptr_t)preview_srv_, size);
            } else {
                ImGui::TextDisabled(u8"Скриншотов пока нет — модель вызовет take_screenshot");
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(u8"Подтверждения")) {
            agent_.get_pending(pending_cache_);
            if (pending_cache_.empty()) ImGui::TextDisabled(u8"Нет действий, ожидающих подтверждения");
            for (const auto& p : pending_cache_) {
                ImGui::PushID((int)p.id);
                ImGui::TextColored(col_warn(), u8"%s", p.tool_name.c_str());
                ImGui::TextWrapped(u8"%s", p.tool_args.c_str());
                if (ImGui::Button(u8"Разрешить")) agent_.approve(p.id, true);
                ImGui::SameLine();
                if (ImGui::Button(u8"Отклонить")) agent_.approve(p.id, false);
                ImGui::Separator();
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(u8"Журнал")) {
            log_.snapshot(log_cache_);
            ImGui::BeginChild("log_scroll", ImVec2(0, 0), false);
            for (const auto& l : log_cache_) {
                ImVec4 c = col_text_muted();
                const char* tag = "i";
                switch (l.level) {
                case LogLevel::Info: c = ImVec4(0.8f, 0.8f, 0.85f, 1); tag = "i"; break;
                case LogLevel::Warn: c = col_warn(); tag = "w"; break;
                case LogLevel::Error: c = col_err(); tag = "e"; break;
                case LogLevel::Net: c = col_accent(); tag = "net"; break;
                case LogLevel::Tool: c = col_ok(); tag = "tool"; break;
                }
                ImGui::TextColored(c, "%s  [%s] %s", l.time.c_str(), tag, l.text.c_str());
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void Gui::draw_status_bar() {
    AgentState st = agent_.state();
    ImVec4 c = st == AgentState::Killed ? col_kill()
               : (st == AgentState::Working || st == AgentState::WaitingApproval ||
                  st == AgentState::WaitingContinue)
                   ? col_warn()
                   : col_ok();
    ImGui::TextColored(c, u8"Статус: %s", state_label(st));
    ImGui::SameLine();
    ImGui::Text(u8"| шагов: %d", agent_.steps_done());
    ImGui::SameLine();
    ImGui::TextDisabled(u8"| Ctrl+Alt+S — аварийный стоп, Esc — при активном цикле");
}
