// Agent loop: worker thread that talks to the LLM, executes approved tools and
// publishes thread-safe state for the UI.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audit.h"
#include "llm_client.h"
#include "log.h"
#include "permissions.h"
#include "screenshot.h"
#include "tools.h"

struct AgentSettings {
    LlmConfig llm;
    std::string system_prompt;
    int max_steps = 15;
    int step_delay_ms = 1000;
    bool auto_mode = false;
    bool send_screenshot_to_model = false;
    int screenshot_max_width = 1280;
    // pricing for statistics (USD per 1M tokens; 0 for local models)
    double price_prompt = 0.0;
    double price_completion = 0.0;
};

enum class AgentState { Idle, Working, WaitingApproval, WaitingContinue, Finished, Killed };

struct ChatEntry {
    enum class Kind { User, Assistant, ToolCall, Info, Error };
    Kind kind = Kind::Info;
    std::string text;
    std::string tool_name;
    std::string tool_args;
    std::string tool_result;
    bool tool_ok = true;
    bool pending = false;      // ToolCall awaiting user approval
    uint64_t approval_id = 0;
};

struct PendingApproval {
    uint64_t id = 0;
    std::string tool_name;
    std::string tool_args;
};

struct AgentStats {
    int64_t total_prompt_tokens = 0;
    int64_t total_completion_tokens = 0;
    int64_t last_prompt_tokens = -1;
    int64_t last_completion_tokens = -1;
    double total_cost_usd = 0.0;
    int turns = 0;
    long last_llm_ms = 0;
    long last_step_ms = 0;
    long avg_step_ms = 0;
};

class Agent {
public:
    Agent(Permissions& perms, EventLog& log, ToolEnv& env, AuditLog& audit);
    ~Agent();

    void start();

    void set_settings(const AgentSettings& s);
    AgentSettings settings() const;

    // Submits a new user task. Fails (returns false) while the worker is busy.
    bool submit_task(const std::string& text);
    // In step mode: allows the next model turn after approvals are resolved.
    void continue_step();

    void emergency_stop();
    void clear_kill_switch();
    void approve(uint64_t id, bool allow);
    void reset_conversation();

    void get_chat(std::vector<ChatEntry>& out) const;
    void get_pending(std::vector<PendingApproval>& out) const;
    // Copies the latest screenshot frame; returns false when none exists yet.
    bool get_preview(Image* out) const;
    uint64_t preview_version() const {
        std::lock_guard<std::mutex> lk(preview_mutex_);
        return preview_version_;
    }
    AgentStats stats() const;
    AgentState state() const { return state_.load(); }
    int steps_done() const { return steps_.load(); }
    bool busy() const {
        AgentState s = state_.load();
        return s == AgentState::Working || s == AgentState::WaitingApproval ||
               s == AgentState::WaitingContinue;
    }

private:
    void worker_loop();
    void run_task(const std::string& task);
    ChatResponse chat_with_retry(const LlmClient& client, const std::vector<ChatMessage>& messages,
                                 const json::Value& tools_schema, const AgentSettings& cfg);
    void set_state(AgentState s);
    void add_chat(ChatEntry e);
    void wait_for_continue(const std::string& why);
    bool esc_pressed() const;
    void audit(const std::string& actor, const std::string& event, const std::string& details);

    Permissions& perms_;
    EventLog& log_;
    ToolEnv& env_;
    AuditLog& audit_;

    mutable std::mutex settings_mutex_;
    AgentSettings settings_;

    std::thread worker_;
    std::atomic<bool> stop_worker_{false};

    std::mutex work_mutex_;
    std::condition_variable work_cv_;
    bool has_task_ = false;
    std::string pending_task_;

    std::atomic<AgentState> state_{AgentState::Idle};
    std::atomic<int> steps_{0};

    mutable std::mutex conv_mutex_;
    std::vector<ChatEntry> chat_;
    std::vector<ChatMessage> history_;
    uint64_t next_approval_id_ = 1;

    mutable std::mutex approval_mutex_;
    std::condition_variable approval_cv_;
    struct Approval {
        PendingApproval info;
        int status; // 0 pending, 1 approved, 2 denied
    };
    std::map<uint64_t, Approval> approvals_;

    std::mutex continue_mutex_;
    std::condition_variable continue_cv_;
    bool continue_requested_ = false;

    mutable std::mutex preview_mutex_;
    Image preview_;
    uint64_t preview_version_ = 0;

    mutable std::mutex stats_mutex_;
    AgentStats stats_;
};
