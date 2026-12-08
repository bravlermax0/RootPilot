#include "gui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include "imgui.h"
#include "i18n.h"
#include "llm_client.h"
#include "util.h"
#include "version.h"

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
    case AgentState::Idle: return tr("Простой");
    case AgentState::Working: return tr("Работает");
    case AgentState::WaitingApproval: return tr("Ждёт подтверждения");
    case AgentState::WaitingContinue: return tr("Ждёт «Продолжить»");
    case AgentState::Finished: return tr("Завершено");
    case AgentState::Killed: return tr("АВАРИЙНЫЙ СТОП");
    }
    return "?";
}

std::string fmt_i(const char* pattern, int a) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), pattern, a);
    return buf;
}

std::string fmt_bool(const char* label, bool on) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), on ? tr("%s: включено") : tr("%s: выключено"), label);
    return buf;
}

std::string fmt_ms(long ms) {
    char buf[64];
    if (ms >= 1000)
        std::snprintf(buf, sizeof(buf), "%.1f s", ms / 1000.0);
    else
        std::snprintf(buf, sizeof(buf), "%ld ms", ms);
    return buf;
}

constexpr int kUiHistoryMax = 10;

} // namespace

Gui::Gui(Permissions& perms, EventLog& log, Agent& agent, AuditLog& audit, const AppConfig& cfg)
    : perms_(perms), log_(log), agent_(agent), audit_(audit), cfg_(cfg) {
    std::snprintf(url_buf_, sizeof(url_buf_), "%s", cfg_.base_url.c_str());
    std::snprintf(key_buf_, sizeof(key_buf_), "%s", cfg_.api_key.c_str());
    std::snprintf(model_buf_, sizeof(model_buf_), "%s", cfg_.model.c_str());
    temperature_ = (float)cfg_.temperature;
    max_tokens_ = cfg_.max_tokens;
    timeout_s_ = cfg_.timeout_s;
    std::snprintf(system_prompt_, sizeof(system_prompt_), "%s", cfg_.system_prompt.c_str());
    auto_mode_ = cfg_.auto_mode;
    max_steps_ = cfg_.max_steps;
    step_delay_ms_ = cfg_.step_delay_ms;
    shot_max_width_ = cfg_.screenshot_max_width;
    send_shot_ = cfg_.send_screenshot;
    lang_idx_ = cfg_.language;
    theme_idx_ = cfg_.theme;
    font_scale_ = cfg_.font_scale;
    price_prompt_ = cfg_.price_prompt;
    price_completion_ = cfg_.price_completion;
}

Gui::~Gui() {
    if (preview_srv_) preview_srv_->Release();
}

void Gui::set_device(ID3D11Device* device, ID3D11DeviceContext* context) {
    device_ = device;
    context_ = context;
}

AppConfig Gui::current_config() const {
    AppConfig cfg;
    cfg.base_url = url_buf_;
    cfg.api_key = key_buf_;
    cfg.model = model_buf_;
    cfg.temperature = temperature_;
    cfg.max_tokens = max_tokens_;
    cfg.timeout_s = timeout_s_;
    cfg.system_prompt = system_prompt_;
    cfg.max_steps = max_steps_;
    cfg.step_delay_ms = step_delay_ms_;
    cfg.auto_mode = auto_mode_;
    cfg.send_screenshot = send_shot_;
    cfg.screenshot_max_width = shot_max_width_;
    cfg.language = lang_idx_;
    cfg.theme = theme_idx_;
    cfg.font_scale = font_scale_;
    cfg.price_prompt = price_prompt_;
    cfg.price_completion = price_completion_;
    Permissions::Snapshot snap = perms_.snapshot();
    cfg.perm_master = snap.master;
    cfg.perm_screen = snap.flags[(int)Perm::Screen];
    cfg.perm_input = snap.flags[(int)Perm::Input];
    cfg.perm_files = snap.flags[(int)Perm::Files];
    cfg.perm_commands = snap.flags[(int)Perm::Commands];
    return cfg;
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
    s.price_prompt = price_prompt_;
    s.price_completion = price_completion_;
    agent_.set_settings(s);
}

void Gui::apply_appearance() {
    ImGuiIO& io = ImGui::GetIO();
    io.FontGlobalScale = font_scale_;
    if (theme_idx_ != applied_theme_) {
        ImGuiStyle& style = ImGui::GetStyle();
        if (theme_idx_ == 1) {
            ImGui::StyleColorsLight();
            style.Colors[ImGuiCol_WindowBg] = ImVec4(0.96f, 0.96f, 0.97f, 1.0f);
        } else {
            ImGui::StyleColorsDark();
            style.Colors[ImGuiCol_WindowBg] = ImVec4(0.09f, 0.10f, 0.12f, 1.0f);
        }
        style.FrameRounding = 3.0f;
        style.WindowRounding = 4.0f;
        style.GrabRounding = 3.0f;
        style.FramePadding = ImVec2(8, 4);
        applied_theme_ = theme_idx_;
    }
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
        if (!err.empty())
            log_.error(std::string(tr("Список моделей: ")) + err);
        else
            log_.net(tr("Список моделей обновлён"));
    }).detach();
}

bool Gui::create_preview_texture(const Image& img) {
    if (!device_ || img.w <= 0 || img.h <= 0) return false;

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

    if (preview_srv_) {
        preview_srv_->Release();
        preview_srv_ = nullptr;
    }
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
    return preview_srv_ != nullptr;
}

void Gui::update_preview_texture() {
    uint64_t v = agent_.preview_version();
    if (v != preview_version_seen_) {
        preview_version_seen_ = v;
        Image img;
        if (agent_.get_preview(&img)) {
            frames_.push_back(std::move(img));
            while (frames_.size() > (size_t)kUiHistoryMax) frames_.pop_front();
            frame_idx_ = (int)frames_.size() - 1;
        }
    }
    if (frame_idx_ >= 0 && frame_idx_ < (int)frames_.size()) {
        if (textured_frame_ != frame_idx_) {
            if (create_preview_texture(frames_[frame_idx_])) textured_frame_ = frame_idx_;
        }
    }
}

void Gui::draw() {
    apply_appearance();
    apply_settings();
    update_preview_texture();

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("RootPilot", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();

    draw_connection_panel();
    ImGui::Spacing();
    draw_permissions_panel();
    ImGui::Spacing();
    draw_run_panel();
    ImGui::Spacing();
    draw_settings_panel();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    float body_h = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - 8.0f;
    ImGui::BeginChild("body", ImVec2(0, body_h), false);
    float chat_w = ImGui::GetContentRegionAvail().x * 0.58f;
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
    if (!ImGui::CollapsingHeader(tr("1. Подключение к LLM (OpenAI-совместимый сервер)"),
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;

    ImGui::PushItemWidth(280);
    ImGui::InputText("##url", url_buf_, sizeof(url_buf_));
    ImGui::SameLine();
    ImGui::BeginDisabled(models_refreshing_);
    if (ImGui::Button(tr("Обновить модели"))) refresh_models_async();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr("URL сервера (например http://127.0.0.1:8080)"));

    {
        std::lock_guard<std::mutex> lk(models_mutex_);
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
    }

    ImGui::InputText(tr("API-ключ (не обязателен)"), key_buf_, sizeof(key_buf_),
                     ImGuiInputTextFlags_Password);
    ImGui::SameLine();
    ImGui::TextDisabled(tr("модель: %s"),
                        model_buf_[0] ? model_buf_ : tr("<не выбрана>"));
    ImGui::PopItemWidth();

    ImGui::SliderFloat("Temperature", &temperature_, 0.0f, 2.0f, "%.2f");
    ImGui::SliderInt("Max tokens", &max_tokens_, 128, 32768);
    ImGui::SliderInt(tr("Таймаут запроса, c"), &timeout_s_, 10, 600);
}

void Gui::draw_permissions_panel() {
    if (!ImGui::CollapsingHeader(tr("2. Доступы и защита"), ImGuiTreeNodeFlags_DefaultOpen)) return;

    Permissions::Snapshot snap = perms_.snapshot();
    if (snap.killed) {
        ImGui::TextColored(col_kill(), "%s",
                           tr("*** АВАРИЙНЫЙ СТОП АКТИВЕН — все действия заблокированы ***"));
        if (ImGui::Button(tr("Сбросить аварийный стоп"))) agent_.clear_kill_switch();
        ImGui::SameLine();
    }

    bool master = snap.master;
    if (ImGui::Checkbox(tr("ПОЛНЫЙ ДОСТУП (master switch)"), &master)) {
        perms_.set_master(master);
        {
            json::Value d(json::Object{});
            d.set("perm", json::Value("master"));
            d.set("on", json::Value(master));
            audit_.record("user", "permission_change", d.dump());
        }
        log_.info(tr(master ? "Мастер-переключатель включён" : "Мастер-переключатель выключен"));
    }

    struct Toggle { const char* label; Perm perm; };
    static const Toggle kToggles[] = {
        {"Экран (скриншоты, сетка)", Perm::Screen},
        {"Ввод (мышь, клавиатура)", Perm::Input},
        {"Файлы (чтение, запись, удаление)", Perm::Files},
        {"Команды (cmd/PowerShell)", Perm::Commands},
    };
    for (const auto& t : kToggles) {
        bool on = snap.flags[(int)t.perm];
        if (ImGui::Checkbox(tr(t.label), &on)) {
            perms_.set(t.perm, on);
            {
                json::Value d(json::Object{});
                d.set("perm", json::Value(t.label));
                d.set("on", json::Value(on));
                audit_.record("user", "permission_change", d.dump());
            }
            log_.info(fmt_bool(tr(t.label), on));
        }
    }

    auto preset = [&](const char* key, void (Permissions::*fn)(), LogLevel level,
                      const char* msg_key) {
        if (ImGui::Button(tr(key))) {
            (perms_.*fn)();
            {
                json::Value d(json::Object{});
                d.set("preset", json::Value(key));
                audit_.record("user", "permission_change", d.dump());
            }
            log_.add(level, tr(msg_key));
        }
    };
    preset("Пресет: только чтение и экран", &Permissions::apply_preset_readonly, LogLevel::Info,
           "Пресет «только чтение и экран»");
    ImGui::SameLine();
    preset("Пресет: полный доступ", &Permissions::apply_preset_full, LogLevel::Warn,
           "Пресет «полный доступ»: модель может управлять ПК");
    ImGui::SameLine();
    preset("Пресет: сброс", &Permissions::apply_preset_reset, LogLevel::Info,
           "Пресет «сброс»: все права сняты");
}

void Gui::draw_run_panel() {
    if (!ImGui::CollapsingHeader(tr("3. Режим работы агента"), ImGuiTreeNodeFlags_DefaultOpen))
        return;

    int mode = auto_mode_ ? 1 : 0;
    if (ImGui::RadioButton(tr("По шагам (подтверждение действий)"), &mode, 0)) auto_mode_ = false;
    ImGui::SameLine();
    if (ImGui::RadioButton(tr("Авто-цикл"), &mode, 1)) auto_mode_ = true;
    ImGui::SliderInt(tr("Лимит шагов"), &max_steps_, 1, 100);
    ImGui::SliderInt(tr("Задержка авто-цикла, мс"), &step_delay_ms_, 0, 10000);
    ImGui::SliderInt(tr("Ширина скриншота (пикс., 0 = как есть)"), &shot_max_width_, 0, 1920);
    ImGui::Checkbox(tr("Отправлять скриншоты модели (vision)"), &send_shot_);
    ImGui::Checkbox(tr("Показать/редактировать system prompt"), &show_system_prompt_);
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
    if (ImGui::Button(tr("АВАРИЙНЫЙ СТОП (Ctrl+Alt+S / Esc)"))) agent_.emergency_stop();
    ImGui::PopStyleColor(3);
    ImGui::SameLine();
    if (ImGui::Button(tr("Продолжить шаг"))) agent_.continue_step();
    ImGui::SameLine();
    if (ImGui::Button(tr("Очистить диалог"))) agent_.reset_conversation();
}

void Gui::draw_settings_panel() {
    if (!ImGui::CollapsingHeader(tr("4. Настройки"))) return;

    const auto& langs = language_list();
    int lang = lang_idx_ < (int)langs.size() ? lang_idx_ : 0;
    if (ImGui::Combo(tr("Язык интерфейса"), &lang,
                     [](void* data, int idx) {
                         return (*static_cast<const std::vector<std::pair<Lang, const char*>>*>(
                                     data))[idx]
                             .second;
                     },
                     (void*)&langs, (int)langs.size())) {
        lang_idx_ = lang;
        set_language((Lang)lang);
    }

    const char* themes[] = {tr("Тёмная"), tr("Светлая")};
    ImGui::Combo(tr("Тема"), &theme_idx_, themes, 2);
    ImGui::SliderFloat(tr("Масштаб шрифта"), &font_scale_, 0.7f, 2.0f, "%.2f");

    ImGui::InputDouble(tr("Цена, USD за 1M токенов (промпт)"), &price_prompt_, 0.1f, 1.0f, "%.3f");
    ImGui::InputDouble(tr("Цена, USD за 1M токенов (ответ)"), &price_completion_, 0.1f, 1.0f,
                       "%.3f");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr("Стоимость считается по ценам из настроек"));

    if (ImGui::Button(tr("Открыть папку логов"))) {
        ShellExecuteW(nullptr, L"open", logs_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Сохранить настройки"))) {
        AppConfig out = current_config();
        if (save_config(config_path(), out)) {
            save_status_ = tr("Настройки сохранены в config.json");
            save_status_is_error_ = false;
            audit_.record("user", "settings_saved", "");
        } else {
            save_status_ = tr("Не удалось сохранить настройки");
            save_status_is_error_ = true;
        }
    }
    if (!save_status_.empty())
        ImGui::TextColored(save_status_is_error_ ? col_err() : col_ok(), "%s",
                           save_status_.c_str());

    if (ImGui::CollapsingHeader(tr("О программе / Версия"))) {
        ImGui::Text("RootPilot v%s", ROOTPILOT_VERSION);
        ImGui::TextDisabled("%s: %s %s", tr("Сборка"), __DATE__, __TIME__);
        ImGui::TextDisabled("Win32 + DirectX 11 + Dear ImGui, OpenAI-compatible local LLM");
    }
}

void Gui::draw_chat() {
    ImGui::TextUnformatted(tr("Чат и журнал агента"));
    ImGui::Separator();

    agent_.get_chat(chat_cache_);
    float input_h = ImGui::GetFrameHeightWithSpacing() * 2.2f;
    float list_h = ImGui::GetContentRegionAvail().y - input_h;
    ImGui::BeginChild("chat_scroll", ImVec2(0, list_h), false, ImGuiWindowFlags_HorizontalScrollbar);
    for (const auto& e : chat_cache_) {
        switch (e.kind) {
        case ChatEntry::Kind::User:
            ImGui::PushStyleColor(ImGuiCol_Text, col_user());
            ImGui::TextWrapped(">> %s", e.text.c_str());
            ImGui::PopStyleColor();
            break;
        case ChatEntry::Kind::Assistant:
            ImGui::TextWrapped("%s", e.text.c_str());
            break;
        case ChatEntry::Kind::Info:
            ImGui::TextColored(col_text_muted(), "%s", e.text.c_str());
            break;
        case ChatEntry::Kind::Error:
            ImGui::TextColored(col_err(), "%s", e.text.c_str());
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
                ImGui::TextWrapped("%s", e.tool_result.c_str());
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
    if (ImGui::Button(tr("Отправить задачу агенту"))) {
        std::string task = util::trim(task_input_);
        if (!task.empty()) {
            if (agent_.submit_task(task)) task_input_[0] = '\0';
        }
    }
}

void Gui::draw_right_tabs() {
    if (ImGui::BeginTabBar("right_tabs")) {
        if (ImGui::BeginTabItem(tr("Скриншот"))) {
            if (!frames_.empty() && frame_idx_ >= 0 && frame_idx_ < (int)frames_.size()) {
                if (frames_.size() > 1) {
                    if (ImGui::Button("<<")) frame_idx_ = std::max(0, frame_idx_ - 1);
                    ImGui::SameLine();
                    ImGui::Text(tr("Кадр %d из %d"), frame_idx_ + 1, (int)frames_.size());
                    ImGui::SameLine();
                    if (ImGui::Button(">>"))
                        frame_idx_ = std::min((int)frames_.size() - 1, frame_idx_ + 1);
                    ImGui::SameLine();
                    if (ImGui::SmallButton(tr("Последний"))) frame_idx_ = (int)frames_.size() - 1;
                }
                if (preview_srv_ && preview_tex_w_ > 0) {
                    float avail_w = ImGui::GetContentRegionAvail().x;
                    float avail_h = ImGui::GetContentRegionAvail().y;
                    float scale = std::min(avail_w / preview_tex_w_, avail_h / preview_tex_h_);
                    ImVec2 size(preview_tex_w_ * scale, preview_tex_h_ * scale);
                    ImGui::Image((ImTextureID)(intptr_t)preview_srv_, size);
                }
                ImGui::TextDisabled("%s", tr("Новые скриншоты сохраняются автоматически (последние 10)"));
            } else {
                ImGui::TextDisabled("%s",
                                    tr("Скриншотов пока нет — модель вызовет take_screenshot"));
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr("Подтверждения"))) {
            agent_.get_pending(pending_cache_);
            if (pending_cache_.empty())
                ImGui::TextDisabled("%s", tr("Нет действий, ожидающих подтверждения"));
            for (const auto& p : pending_cache_) {
                ImGui::PushID((int)p.id);
                ImGui::TextColored(col_warn(), "%s", p.tool_name.c_str());
                ImGui::TextWrapped("%s", p.tool_args.c_str());
                if (ImGui::Button(tr("Разрешить"))) agent_.approve(p.id, true);
                ImGui::SameLine();
                if (ImGui::Button(tr("Отклонить"))) agent_.approve(p.id, false);
                ImGui::Separator();
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(tr("Журнал"))) {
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
        if (ImGui::BeginTabItem(tr("Статистика"))) {
            AgentStats st = agent_.stats();
            ImGui::Text("%s: %lld / %lld", tr("Всего токенов (промпт / ответ)"),
                        (long long)st.total_prompt_tokens, (long long)st.total_completion_tokens);
            ImGui::TextDisabled("%s: %lld / %lld", tr("Токены последнего запроса (промпт / ответ)"),
                                (long long)st.last_prompt_tokens,
                                (long long)st.last_completion_tokens);
            ImGui::Text("%s: $%.4f", tr("Оценка стоимости"), st.total_cost_usd);
            ImGui::Text("%s: %d", tr("Поворотов (запросов к модели)"), st.turns);
            ImGui::Separator();
            ImGui::Text("%s: %s", tr("Время LLM-запроса"), fmt_ms(st.last_llm_ms).c_str());
            ImGui::Text("%s: %s", tr("Время шага"), fmt_ms(st.last_step_ms).c_str());
            ImGui::Text("%s: %s", tr("Средний шаг"), fmt_ms(st.avg_step_ms).c_str());
            ImGui::Separator();
            ImGui::TextDisabled("%s: %.2f / %.2f USD/1M", tr("Цена, USD за 1M токенов (промпт)"),
                                price_prompt_, price_completion_);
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
    ImGui::TextColored(c, "%s", (std::string(tr("Статус: ")) + state_label(st)).c_str());
    ImGui::SameLine();
    ImGui::Text("%s", fmt_i(tr("Шагов: %d"), agent_.steps_done()).c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", tr("| Ctrl+Alt+S — аварийный стоп, Esc — при активном цикле"));
}
