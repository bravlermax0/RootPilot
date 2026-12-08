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
#include <cstdio>
#include <cstring>

#include "errors.h"
#include "i18n.h"
#include "util.h"

static const char* kDefaultSystemPrompt =
    "You are a computer-use agent running on the user's Windows PC. You control the PC strictly "
    "through the provided tools and only within the permissions the user has granted.\n"
    "Rules:\n"
    "- To see the screen, call take_screenshot first. Coordinates for mouse tools and "
    "wait_for_pixel are pixels in the LAST screenshot (the app maps them to real screen "
    "coordinates).\n"
    "- Use wait_for_window / wait_for_pixel instead of blind retries after launching apps or "
    "clicking buttons.\n"
    "- Use clipboard_write + CTRL+V for long text instead of type_text.\n"
    "- Prefer small, reversible steps and verify results with screenshots. You may receive the "
    "previous screen state together with the new one for before/after comparison.\n"
    "- File modifications (write_file, delete_path) always require explicit user approval.\n"
    "- When the task is complete, reply with a short final summary and stop calling tools.\n"
    "If your runtime does not support native tool calling, emit tool calls as a fenced JSON block:\n"
    "```json\n{\"tool\": \"tool_name\", \"args\": {\"param\": \"value\"}}\n```\n"
    "You may emit several such blocks in one message.";

namespace {

// Interruptible sleep: returns false early when the kill-switch fires.
bool sleep_interruptible(Permissions& perms, int ms) {
    for (int waited = 0; waited < ms; waited += 100) {
        if (perms.killed()) return false;
        Sleep(100);
    }
    return !perms.killed();
}

std::string fmt(const char* pattern, const std::string& a) {
    char buf[512];
    std::snprintf(buf, sizeof(buf), pattern, a.c_str());
    return buf;
}

std::string fmt(const char* pattern, int a) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), pattern, a);
    return buf;
}

} // namespace

Agent::Agent(Permissions& perms, EventLog& log, ToolEnv& env, AuditLog& audit)
    : perms_(perms), log_(log), env_(env), audit_(audit) {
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

AgentStats Agent::stats() const {
    std::lock_guard<std::mutex> lk(stats_mutex_);
    return stats_;
}

void Agent::audit(const std::string& actor, const std::string& event, const std::string& details) {
    audit_.record(actor, event, details);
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
        log_.error(tr("Аварийный стоп активен — сбросьте его перед новой задачей"));
        return false;
    }
    if (busy()) {
        log_.warn(tr("Агент уже выполняет задачу"));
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
    {
        json::Value d(json::Object{});
        d.set("task", json::Value(text.substr(0, 300)));
        audit("user", "task_submitted", d.dump());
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
    audit("user", "emergency_stop", "");
    log_.error(tr("АВАРИЙНЫЙ СТОП: авто-цикл прерван, действия заблокированы"));
}

void Agent::clear_kill_switch() {
    perms_.set_killed(false);
    set_state(AgentState::Idle);
    audit("user", "emergency_stop_reset", "");
    log_.info(tr("Аварийный стоп сброшен"));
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
    audit("user", "chat_cleared", "");
    log_.info(tr("Диалог агента очищен"));
}

bool Agent::esc_pressed() const { return (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0; }

void Agent::wait_for_continue(const std::string& why) {
    set_state(AgentState::WaitingContinue);
    log_.info(fmt(tr("Пошаговый режим: ожидание подтверждения (%s)"), why));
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

ChatResponse Agent::chat_with_retry(const LlmClient& client, const std::vector<ChatMessage>& messages,
                                    const json::Value& tools_schema, const AgentSettings& cfg) {
    (void)cfg;
    constexpr int kMaxAttempts = 3;
    ChatResponse resp;
    for (int attempt = 1; attempt <= kMaxAttempts; ++attempt) {
        if (perms_.killed()) return resp;
        auto t0 = std::chrono::steady_clock::now();
        resp = client.chat(messages, tools_schema);
        long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now() - t0)
                      .count();
        {
            std::lock_guard<std::mutex> lk(stats_mutex_);
            stats_.last_llm_ms = ms;
        }
        if (resp.ok || !is_retryable_llm_error(resp) || attempt == kMaxAttempts) return resp;
        int backoff_s = 1 << (attempt - 1); // 1s, 2s
        char retry_buf[256];
        std::snprintf(retry_buf, sizeof(retry_buf), tr("Повтор запроса %d/%d через %d с..."), attempt,
                      kMaxAttempts, backoff_s);
        log_.warn(retry_buf);
        if (!sleep_interruptible(perms_, backoff_s * 1000)) return resp;
    }
    return resp;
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
        add_chat({ChatEntry::Kind::Error, tr("Модель не выбрана — укажите модель в панели подключения")});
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
    auto task_t0 = std::chrono::steady_clock::now();
    for (;;) {
        if (perms_.killed()) break;
        if (esc_pressed()) { emergency_stop(); break; }

        if (!cfg.auto_mode && !first_turn) wait_for_continue("next step");
        if (perms_.killed()) break;
        first_turn = false;
        auto step_t0 = std::chrono::steady_clock::now();

        // Build request: system prompt + conversation history.
        std::vector<ChatMessage> messages;
        {
            std::lock_guard<std::mutex> lk(conv_mutex_);
            messages.push_back({"system", cfg.system_prompt, {}, "", false, ""});
            messages.insert(messages.end(), history_.begin(), history_.end());
        }
        json::Value tools_schema = tool_schemas_for(perms_);

        LlmClient client(cfg.llm);
        ChatResponse resp = chat_with_retry(client, messages, tools_schema, cfg);
        if (perms_.killed()) break;

        // Statistics: tokens + cost + timing for this turn.
        {
            std::lock_guard<std::mutex> lk(stats_mutex_);
            if (resp.prompt_tokens >= 0) {
                stats_.last_prompt_tokens = resp.prompt_tokens;
                stats_.total_prompt_tokens += resp.prompt_tokens;
            }
            if (resp.completion_tokens >= 0) {
                stats_.last_completion_tokens = resp.completion_tokens;
                stats_.total_completion_tokens += resp.completion_tokens;
            }
            stats_.total_cost_usd +=
                (std::max<int64_t>(0, resp.prompt_tokens) * cfg.price_prompt +
                 std::max<int64_t>(0, resp.completion_tokens) * cfg.price_completion) /
                1e6;
            ++stats_.turns;
        }

        if (!resp.ok) {
            std::string msg = std::string(tr("Ошибка LLM: ")) + friendly_llm_error(resp);
            add_chat({ChatEntry::Kind::Error, msg});
            log_.error("LLM: " + resp.error);
            audit("app", "llm_error", [&] {
                json::Value d(json::Object{});
                d.set("error", json::Value(resp.error.substr(0, 300)));
                return d.dump();
            }());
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
            add_chat({ChatEntry::Kind::Info, fmt(tr("Достигнут лимит шагов (%d). Цикл остановлен."), cfg.max_steps)});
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

            // Step mode: confirm everything. Auto mode: still confirm file modifications.
            bool need_confirm = !cfg.auto_mode || tool_requires_confirmation(call.name);
            int status = need_confirm ? 0 : 1;

            add_chat(card);
            if (need_confirm) {
                std::lock_guard<std::mutex> lk(approval_mutex_);
                approval_id = next_approval_id_++;
                approvals_[approval_id] = {{approval_id, call.name, call.arguments}, 0};
                card.pending = true;
                card.approval_id = approval_id;
            }
            if (need_confirm) {
                set_state(AgentState::WaitingApproval);
                log_.tool(fmt(tr("Ожидание подтверждения: %s"), call.name));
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
            if (need_confirm && status == 2) {
                outcome.ok = false;
                outcome.text = "denied: the user rejected this action";
                audit("user", "tool_denied", [&] {
                    json::Value d(json::Object{});
                    d.set("tool", json::Value(call.name));
                    return d.dump();
                }());
                log_.tool(fmt(tr("Отклонено пользователем: %s"), call.name));
            } else {
                json::Value args;
                std::string perr;
                if (!json::Value::parse(call.arguments, &args, &perr) || !args.is_object()) {
                    outcome.ok = false;
                    outcome.text = "ERROR: tool arguments are not a valid JSON object: " +
                                   (perr.empty() ? call.arguments : perr);
                } else {
                    log_.tool(fmt(tr("Вызов инструмента: %s"), call.name));
                    outcome = execute_tool(call.name, args, perms_, env_);
                    if (!outcome.ok)
                        log_.warn(call.name + ": " + outcome.text.substr(0, 120));
                }
            }

            audit("model", outcome.ok ? "tool_exec" : "tool_failed", [&] {
                json::Value d(json::Object{});
                d.set("tool", json::Value(call.name));
                d.set("ok", json::Value(outcome.ok));
                d.set("args", json::Value(call.arguments.substr(0, 300)));
                return d.dump();
            }());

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
                    // Attach the new screenshot and the previous one (before/after).
                    std::vector<ShotEntry> hist;
                    env_.get_history(hist);
                    std::lock_guard<std::mutex> lk(conv_mutex_);
                    if (hist.size() >= 2) {
                        ChatMessage prev;
                        prev.role = "user";
                        prev.content = "Previous screen state (before the last action).";
                        prev.has_image = true;
                        prev.image_b64 = hist[hist.size() - 2].b64;
                        history_.push_back(std::move(prev));
                    }
                    ChatMessage cur;
                    cur.role = "user";
                    cur.content = "Latest screenshot (tool result).";
                    cur.has_image = true;
                    cur.image_b64 = outcome.image_b64;
                    history_.push_back(std::move(cur));
                }
            }

            {
                std::lock_guard<std::mutex> lk(conv_mutex_);
                ChatMessage tr_msg;
                tr_msg.role = "tool";
                tr_msg.content = (outcome.ok ? "" : "[DENIED/ERROR] ") + outcome.text.substr(0, 16000);
                tr_msg.tool_call_id = call.id;
                history_.push_back(std::move(tr_msg));
            }
        }
        if (perms_.killed()) break;

        ++steps;
        steps_.store(steps);
        {
            long step_ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - step_t0)
                               .count();
            std::lock_guard<std::mutex> lk(stats_mutex_);
            stats_.last_step_ms = step_ms;
            stats_.avg_step_ms = stats_.avg_step_ms == 0
                                     ? step_ms
                                     : (stats_.avg_step_ms * 3 + step_ms) / 4; // EMA
        }
        if (cfg.auto_mode) {
            // Auto mode: pacing delay, interruptible.
            if (!sleep_interruptible(perms_, std::max(0, cfg.step_delay_ms))) break;
        } else {
            (void)task_t0;
        }
    }

    set_state(perms_.killed() ? AgentState::Killed : AgentState::Finished);
    audit("app", perms_.killed() ? "task_aborted" : "task_finished", "");
    log_.info(perms_.killed() ? tr("Цикл агента прерван аварийным стопом")
                              : tr("Цикл агента завершён"));
}
