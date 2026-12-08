// Client for OpenAI-compatible local servers: GET /v1/models, POST /v1/chat/completions.
#pragma once

#include <string>
#include <vector>

#include "json.h"

struct ToolCall {
    std::string id;
    std::string name;
    std::string arguments; // JSON object as a string (may be "{}")
};

struct ChatMessage {
    std::string role; // "system" | "user" | "assistant" | "tool"
    std::string content;
    std::vector<ToolCall> tool_calls; // assistant messages that invoke tools
    std::string tool_call_id;         // for role == "tool"

    // Optional attached screenshot (data URI payload, base64, no prefix) for vision models.
    bool has_image = false;
    std::string image_b64;
};

struct LlmConfig {
    std::string base_url = "http://127.0.0.1:8080";
    std::string api_key;
    std::string model;
    double temperature = 0.4;
    int max_tokens = 2048;
    int timeout_ms = 120000;
};

struct ChatResponse {
    bool ok = false;
    std::string content;
    std::vector<ToolCall> tool_calls;
    std::string finish_reason;
    std::string error;
    int http_status = 0; // HTTP code of the last response (0 when transport failed)
    // Token usage from the API "usage" object (-1 when the server omits it).
    int64_t prompt_tokens = -1;
    int64_t completion_tokens = -1;
};

class LlmClient {
public:
    explicit LlmClient(LlmConfig cfg) : cfg_(std::move(cfg)) {}

    const LlmConfig& config() const { return cfg_; }

    // Returns list of model ids from GET /v1/models.
    std::vector<std::string> list_models(std::string* err) const;

    ChatResponse chat(const std::vector<ChatMessage>& messages, const json::Value& tools_schema) const;

    // Models with weak native tool-calling may emit ```json {"tool": ..., "args": ...}```
    // blocks in plain text. This scans response text and converts such blocks into
    // synthetic tool calls. Idempotent: does nothing if tool_calls already present.
    static void extract_fallback_tool_calls(ChatResponse* resp);

private:
    std::string api_url(const char* path_v1) const; // base_url + /v1/... with de-dup
    std::vector<std::string> auth_headers() const;

    LlmConfig cfg_;
};
