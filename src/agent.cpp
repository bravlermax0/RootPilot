#include "agent.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#include "util.h"

static const char* kDefaultSystemPrompt =
    "You are a computer-use agent running on the user's Windows PC. You control the PC strictly "
    "through the provided tools and only within the permissions the user has granted.\n"
    "Rules:\n"
    "- To see the screen, call take_screenshot first. Coordinates for mouse tools are pixels in "
    "the LAST screenshot (the app maps them to real screen coordinates).\n"
    "- Prefer small, reversible steps and verify results with screenshots.\n"
    "- Before destructive actions (delete_path, writing files, running commands), briefly explain "
    "what you are doing.\n"
    "- When the task is complete, reply with a short final summary and stop calling tools.\n"
    "If your runtime does not support native tool calling, emit tool calls as a fenced JSON block:\n"
    "```json\n{\"tool\": \"tool_name\", \"args\": {\"param\": \"value\"}}\n```\n"
    "You may emit several such blocks in one message.";

Agent::Agent(Permissions& perms, EventLog& log, ToolEnv& env) : perms_(perms), log_(log), env_(env) {
    settings_.system_prompt = kDefaultSystemPrompt;
}

Agent::~Agent() {
    stop_worker_.store(true);
    {
        std::lock_guard<std::mutex> lk(work_mutex_);
        work_cv_.notify_all();
    }
    approval_cv_.notify_all();
    continue_cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void Agent::start() {
    worker_ = std::thread([this] { worker_loop(); });
}

void Agent::set_settings(const AgentSettings& s) {
    std::lock_guard<std::mutex> lk(settings_mutex_);
    settings_ = s;
}

AgentSettings Agent::settings() const {
    std::lock_guard<std::mutex> lk(settings_mutex_);
    return settings_;
}

void Agent::set_state(AgentState s) { state_.store(s); }

void Agent::add_chat(ChatEntry e) {
    std::lock_guard<std::mutex> lk(conv_mutex_);
    chat_.push_back(std::move(e));
}

void Agent::get_chat(std::vector<ChatEntry>& out) const {
    std::lock_guard<std::mutex> lk(conv_mutex_);
    out = chat_;
}

void Agent::get_pending(std::vector<PendingApproval>& out) const {
    std::lock_guard<std::mutex> lk(approval_mutex_);
    out.clear();
    for (const auto& kv : approvals_)
        if (kv.second.status == 0) out.push_back(kv.second.info);
}

bool Agent::get_preview(Image* out) const {
    std::lock_guard<std::mutex> lk(preview_mutex_);
    if (preview_.w == 0) return false;
    *out = preview_;
    return true;
}

bool Agent::submit_task(const std::string& text) {
    if (perms_.killed()) {
        log_.error("Аварийный стоп активен — сбросьте его перед новой задачей");
        return false;
    }
    if (busy()) {
        log_.warn("Агент уже выполняет задачу");
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(approval_mutex_);
        approvals_.clear();
    }
    {
        std::lock_guard<std::mutex> lk(continue_mutex_);
        continue_requested_ = false;
    }
    std::lock_guard<std::mutex> lk(work_mutex_);
    pending_task_ = text;
    has_task_ = true;
    work_cv_.notify_one();
    return true;
}

void Agent::continue_step() {
    std::lock_guard<std::mutex> lk(continue_mutex_);
    continue_requested_ = true;
    continue_cv_.notify_all();
}

void Agent::emergency_stop() {
    perms_.set_killed(true);
    {
        std::lock_guard<std::mutex> lk(approval_mutex_);
        for (auto& kv : approvals_)
            if (kv.second.status == 0) kv.second.status = 2; // deny all pending
        approval_cv_.notify_all();
    }
    {
        std::lock_guard<std::mutex> lk(continue_mutex_);
        continue_cv_.notify_all();
    }
    set_state(AgentState::Killed);
    log_.error("АВАРИЙНЫЙ СТОП: авто-цикл прерван, действия заблокированы");
}

void Agent::clear_kill_switch() {
    perms_.set_killed(false);
    set_state(AgentState::Idle);
    log_.info("Аварийный стоп сброшен");
}

void Agent::approve(uint64_t id, bool allow) {
    std::lock_guard<std::mutex> lk(approval_mutex_);
    auto it = approvals_.find(id);
    if (it != approvals_.end()) {
        it->second.status = allow ? 1 : 2;
        approval_cv_.notify_all();
    }
}

void Agent::reset_conversation() {
    std::lock_guard<std::mutex> lk(conv_mutex_);
    chat_.clear();
    history_.clear();
    env_.coords.clear();
    log_.info("Диалог агента очищен");
}

bool Agent::esc_pressed() const { return (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0; }

void Agent::wait_for_continue(const std::string& why) {
    set_state(AgentState::WaitingContinue);
    log_.info("Пошаговый режим: ожидание подтверждения (" + why + ")");
    for (;;) {
        if (perms_.killed()) return;
        if (esc_pressed()) { emergency_stop(); return; }
        std::unique_lock<std::mutex> lk(continue_mutex_);
        if (continue_requested_) {
            continue_requested_ = false;
            return;
        }
        continue_cv_.wait_for(lk, std::chrono::milliseconds(120));
    }
}

void Agent::worker_loop() {
    for (;;) {
        std::string task;
        {
            std::unique_lock<std::mutex> lk(work_mutex_);
            work_cv_.wait(lk, [&] { return stop_worker_.load() || has_task_; });
            if (stop_worker_.load()) return;
            task = std::move(pending_task_);
            has_task_ = false;
        }
        run_task(task);
    }
}

void Agent::run_task(const std::string& task) {
    if (perms_.killed()) {
        set_state(AgentState::Killed);
        return;
    }
    set_state(AgentState::Working);
    steps_.store(0);

    AgentSettings cfg;
    {
        std::lock_guard<std::mutex> lk(settings_mutex_);
        cfg = settings_;
    }
    if (cfg.llm.model.empty()) {
        add_chat({ChatEntry::Kind::Error, "Модель не выбрана — укажите модель в панели подключения"});
        set_state(AgentState::Finished);
        return;
    }

    add_chat({ChatEntry::Kind::User, task, "", "", ""});
    {
        std::lock_guard<std::mutex> lk(conv_mutex_);
        history_.push_back({"user", task, {}, "", false, ""});
    }
    log_.net("Запрос к " + cfg.llm.base_url + " [" + cfg.llm.model + "]");

    int steps = 0;
    bool first_turn = true;
    for (;;) {
        if (perms_.killed()) break;
        if (esc_pressed()) { emergency_stop(); break; }

        if (!cfg.auto_mode && !first_turn) wait_for_continue("следующий шаг");
        if (perms_.killed()) break;
        first_turn = false;

        // Build request: system prompt + conversation history.
        std::vector<ChatMessage> messages;
        {
            std::lock_guard<std::mutex> lk(conv_mutex_);
            messages.push_back({"system", cfg.system_prompt, {}, "", false, ""});
            messages.insert(messages.end(), history_.begin(), history_.end());
        }
        json::Value tools_schema = tool_schemas_for(perms_);

        LlmClient client(cfg.llm);
        ChatResponse resp = client.chat(messages, tools_schema);
        if (perms_.killed()) break;
        if (!resp.ok) {
            add_chat({ChatEntry::Kind::Error, "Ошибка LLM: " + resp.error});
            log_.error("Ошибка LLM: " + resp.error);
            break;
        }

        ChatEntry assistant;
        assistant.kind = ChatEntry::Kind::Assistant;
        assistant.text = resp.content;
        add_chat(assistant);
        {
            std::lock_guard<std::mutex> lk(conv_mutex_);
            history_.push_back({"assistant", resp.content, resp.tool_calls, "", false, ""});
        }

        if (resp.tool_calls.empty()) {
            log_.info("Модель завершила задачу (без вызовов инструментов)");
            break;
        }
        if (steps >= cfg.max_steps) {
            add_chat({ChatEntry::Kind::Info,
                      "Достигнут лимит шагов (" + std::to_string(cfg.max_steps) + "). Цикл остановлен."});
            log_.warn("Достигнут лимит шагов");
            break;
        }

        for (const auto& call : resp.tool_calls) {
            if (perms_.killed()) break;
            if (esc_pressed()) { emergency_stop(); break; }

            // Prepare the chat card.
            uint64_t approval_id = 0;
            ChatEntry card;
            card.kind = ChatEntry::Kind::ToolCall;
            card.tool_name = call.name;
            card.tool_args = call.arguments;

            int status = 1; // approved by default in auto mode
            if (!cfg.auto_mode) {
                std::lock_guard<std::mutex> lk(approval_mutex_);
                approval_id = next_approval_id_++;
                approvals_[approval_id] = {{approval_id, call.name, call.arguments}, 0};
                card.pending = true;
                card.approval_id = approval_id;
            }
            add_chat(card);
            if (!cfg.auto_mode) {
                set_state(AgentState::WaitingApproval);
                log_.tool("Ожидание подтверждения: " + call.name);
                // Wait until the user resolves this approval (or kill-switch fires).
                for (;;) {
                    if (perms_.killed()) break;
                    if (esc_pressed()) { emergency_stop(); break; }
                    {
                        std::lock_guard<std::mutex> lk(approval_mutex_);
                        auto it = approvals_.find(approval_id);
                        if (it == approvals_.end() || it->second.status != 0) {
                            status = it == approvals_.end() ? 2 : it->second.status;
                            break;
                        }
                    }
                    std::unique_lock<std::mutex> lk(approval_mutex_);
                    approval_cv_.wait_for(lk, std::chrono::milliseconds(120));
                }
                if (perms_.killed()) break;
                set_state(AgentState::Working);
            }

            ToolOutcome outcome;
            if (!cfg.auto_mode && status == 2) {
                outcome.ok = false;
                outcome.text = "denied: the user rejected this action in step mode";
                log_.tool("Отклонено пользователем: " + call.name);
            } else {
                json::Value args;
                std::string perr;
                if (!json::Value::parse(call.arguments, &args, &perr) || !args.is_object()) {
                    outcome.ok = false;
                    outcome.text = "ERROR: tool arguments are not a valid JSON object: " +
                                   (perr.empty() ? call.arguments : perr);
                } else {
                    log_.tool("Вызов инструмента: " + call.name);
                    outcome = execute_tool(call.name, args, perms_, env_);
                    if (!outcome.ok) log_.warn("Инструмент " + call.name + ": " + outcome.text);
                }
            }

            // Update the chat card with the result.
            {
                std::lock_guard<std::mutex> lk(conv_mutex_);
                for (auto it = chat_.rbegin(); it != chat_.rend(); ++it) {
                    if (it->kind == ChatEntry::Kind::ToolCall && it->pending &&
                        (approval_id == 0 || it->approval_id == approval_id) &&
                        it->tool_name == call.name) {
                        it->pending = false;
                        it->tool_ok = outcome.ok;
                        it->tool_result = outcome.text;
                        break;
                    }
                }
            }

            if (outcome.has_image) {
                {
                    std::lock_guard<std::mutex> lk(preview_mutex_);
                    preview_ = outcome.image;
                    ++preview_version_;
                }
                if (cfg.send_screenshot_to_model) {
                    std::lock_guard<std::mutex> lk(conv_mutex_);
                    ChatMessage img_msg;
                    img_msg.role = "user";
                    img_msg.content = "Latest screenshot (tool result).";
                    img_msg.has_image = true;
                    img_msg.image_b64 = outcome.image_b64;
                    history_.push_back(std::move(img_msg));
                }
            }

            {
                std::lock_guard<std::mutex> lk(conv_mutex_);
                ChatMessage tr;
                tr.role = "tool";
                tr.content = (outcome.ok ? "" : "[DENIED/ERROR] ") + outcome.text.substr(0, 16000);
                tr.tool_call_id = call.id;
                history_.push_back(std::move(tr));
            }
        }
        if (perms_.killed()) break;

        ++steps;
        steps_.store(steps);
        if (!cfg.auto_mode) {
            // Step mode: user confirms the next model turn via continue_step().
        } else {
            // Auto mode: pacing delay, interruptible.
            int delay = std::max(0, cfg.step_delay_ms);
            for (int waited = 0; waited < delay; waited += 100) {
                if (perms_.killed()) break;
                if (esc_pressed()) { emergency_stop(); break; }
                Sleep(100);
            }
        }
    }

    set_state(perms_.killed() ? AgentState::Killed : AgentState::Finished);
    log_.info(perms_.killed() ? "Цикл агента прерван аварийным стопом" : "Цикл агента завершён");
}
