#include "llm_client.h"

#include "http_winhttp.h"
#include "util.h"

namespace {

json::Value build_message_json(const ChatMessage& m) {
    json::Value v(json::Object{});
    v.set("role", json::Value(m.role));
    if (m.role == "tool") {
        v.set("content", json::Value(m.content));
        if (!m.tool_call_id.empty()) v.set("tool_call_id", json::Value(m.tool_call_id));
        return v;
    }
    if (m.has_image && (m.role == "user")) {
        // Multimodal content parts (llama.cpp server / OpenAI vision format).
        json::Value parts(json::Array{});
        json::Value text(json::Object{});
        text.set("type", json::Value("text"));
        text.set("text", json::Value(m.content));
        parts.push_back(std::move(text));
        json::Value img(json::Object{});
        img.set("type", json::Value("image_url"));
        json::Value url_obj(json::Object{});
        url_obj.set("url", json::Value("data:image/png;base64," + m.image_b64));
        img.set("image_url", std::move(url_obj));
        parts.push_back(std::move(img));
        v.set("content", std::move(parts));
    } else {
        v.set("content", json::Value(m.content));
    }
    if (m.role == "assistant" && !m.tool_calls.empty()) {
        json::Value calls(json::Array{});
        for (const auto& c : m.tool_calls) {
            json::Value call(json::Object{});
            call.set("id", json::Value(c.id));
            call.set("type", json::Value("function"));
            json::Value fn(json::Object{});
            fn.set("name", json::Value(c.name));
            fn.set("arguments", json::Value(c.arguments.empty() ? "{}" : c.arguments));
            call.set("function", std::move(fn));
            calls.push_back(std::move(call));
        }
        v.set("tool_calls", std::move(calls));
    }
    return v;
}

// Extracts "arguments" that can be either a JSON string or a JSON object.
std::string arguments_to_string(const json::Value& fn) {
    const json::Value* args = fn.find("arguments");
    if (!args) return "{}";
    if (args->is_string()) {
        std::string s = util::trim(args->as_string());
        return s.empty() ? "{}" : s;
    }
    if (args->is_object() || args->is_array()) return args->dump();
    return "{}";
}

void parse_tool_calls(const json::Value& message, ChatResponse* out) {
    const json::Value* calls = message.find("tool_calls");
    if (!calls || !calls->is_array()) return;
    int idx = 0;
    for (const auto& c : calls->as_array()) {
        ToolCall tc;
        const json::Value* idv = c.find("id");
        if (idv && idv->is_string()) tc.id = idv->as_string();
        if (tc.id.empty()) tc.id = "call_" + std::to_string(idx);
        const json::Value* fn = c.find("function");
        if (fn && fn->is_object()) {
            const json::Value* name = fn->find("name");
            if (name && name->is_string()) tc.name = name->as_string();
            tc.arguments = arguments_to_string(*fn);
        }
        if (!tc.name.empty()) out->tool_calls.push_back(std::move(tc));
        ++idx;
    }
}

// Collects balanced top-level {...} substrings (string-aware) starting at each '{'.
std::vector<std::string> balanced_objects(const std::string& text) {
    std::vector<std::string> out;
    int depth = 0;
    bool in_str = false, esc = false;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; if (depth == 0) continue; }
        else if (c == '{') {
            if (depth == 0) start = i;
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
                if (depth == 0) out.push_back(text.substr(start, i - start + 1));
            }
        }
    }
    return out;
}

// True when a parsed object looks like a tool invocation.
bool looks_like_tool_call(const json::Value& v, std::string* name, const json::Value** args) {
    if (!v.is_object()) return false;
    const json::Value* n = v.find("tool");
    if (!n || !n->is_string()) n = v.find("name");
    if (!n || !n->is_string()) return false;
    *name = n->as_string();
    const json::Value* a = v.find("args");
    if (!a) a = v.find("arguments");
    if (!a) a = v.find("parameters");
    *args = a && a->is_object() ? a : nullptr;
    return true;
}

} // namespace

std::string LlmClient::api_url(const char* path_v1) const {
    std::string base = util::trim(cfg_.base_url);
    while (!base.empty() && (base.back() == '/' || base.back() == ' ')) base.pop_back();
    if (base.empty()) base = "http://127.0.0.1:8080";
    if (util::ends_with(base, "/v1")) return base + (path_v1 + 3); // skip "/v1" prefix of path
    return base + path_v1;
}

std::vector<std::string> LlmClient::auth_headers() const {
    std::vector<std::string> h;
    if (!cfg_.api_key.empty())
        h.push_back("Authorization: Bearer " + cfg_.api_key);
    return h;
}

std::vector<std::string> LlmClient::list_models(std::string* err) const {
    std::vector<std::string> models;
    HttpResult r = http_request(api_url("/v1/models"), "GET", "", auth_headers(), cfg_.timeout_ms);
    if (!r.ok) {
        if (err) *err = r.error.empty() ? "request failed" : r.error;
        return models;
    }
    json::Value v;
    std::string perr;
    if (!json::Value::parse(r.body, &v, &perr)) {
        if (err) *err = "bad JSON from /v1/models: " + perr;
        return models;
    }
    const json::Value* data = v.find("data");
    if (!data) data = v.find("models");
    if (data && data->is_array()) {
        for (const auto& m : data->as_array()) {
            const json::Value* id = m.find("id");
            if (!id) id = m.find("name");
            if (id && id->is_string() && !id->as_string().empty())
                models.push_back(id->as_string());
        }
    } else if (err) {
        *err = "unexpected /v1/models response format";
    }
    return models;
}

ChatResponse LlmClient::chat(const std::vector<ChatMessage>& messages, const json::Value& tools_schema) const {
    ChatResponse out;

    json::Value body(json::Object{});
    body.set("model", json::Value(cfg_.model));
    json::Value msgs(json::Array{});
    for (const auto& m : messages) msgs.push_back(build_message_json(m));
    body.set("messages", std::move(msgs));
    body.set("temperature", json::Value(cfg_.temperature));
    body.set("max_tokens", json::Value((int64_t)cfg_.max_tokens));
    body.set("stream", json::Value(false));
    if (tools_schema.is_array() && !tools_schema.as_array().empty()) {
        body.set("tools", tools_schema);
        body.set("tool_choice", json::Value("auto"));
    }

    HttpResult r = http_request(api_url("/v1/chat/completions"), "POST", body.dump(), auth_headers(),
                                cfg_.timeout_ms);
    out.http_status = (int)r.status;
    if (!r.ok) {
        out.error = r.error;
        json::Value v;
        if (json::Value::parse(r.body, &v) && v.is_object()) {
            const json::Value* e = v.find("error");
            if (e && e->is_object()) {
                const json::Value* msg = e->find("message");
                if (msg && msg->is_string()) out.error += " — " + msg->as_string();
            }
        }
        return out;
    }

    json::Value v;
    std::string perr;
    if (!json::Value::parse(r.body, &v, &perr)) {
        out.error = "bad JSON in chat response: " + perr;
        return out;
    }
    const json::Value* choices = v.find("choices");
    if (!choices || !choices->is_array() || choices->as_array().empty()) {
        out.error = "no 'choices' in chat response";
        return out;
    }
    const json::Value& choice = choices->as_array()[0];
    const json::Value* message = choice.find("message");
    if (!message || !message->is_object()) {
        out.error = "no 'message' in chat response choice";
        return out;
    }
    const json::Value* fr = choice.find("finish_reason");
    if (fr && fr->is_string()) out.finish_reason = fr->as_string();

    const json::Value* content = message->find("content");
    if (content) {
        if (content->is_string()) {
            out.content = content->as_string();
        } else if (content->is_array()) {
            // Some servers return content as an array of parts.
            for (const auto& part : content->as_array()) {
                const json::Value* t = part.find("text");
                if (t && t->is_string()) out.content += t->as_string();
            }
        }
    }
    const json::Value* usage = v.find("usage");
    if (usage && usage->is_object()) {
        const json::Value* pt = usage->find("prompt_tokens");
        const json::Value* ct = usage->find("completion_tokens");
        if (pt && pt->is_number()) out.prompt_tokens = pt->as_int();
        if (ct && ct->is_number()) out.completion_tokens = ct->as_int();
    }
    parse_tool_calls(*message, &out);
    extract_fallback_tool_calls(&out);
    out.ok = true;
    return out;
}

void LlmClient::extract_fallback_tool_calls(ChatResponse* resp) {
    if (!resp || !resp->tool_calls.empty() || resp->content.empty()) return;

    struct Candidate {
        std::string json_text;
    };
    std::vector<std::string> candidates;

    // 1) fenced ```json ... ``` / ``` ... ``` blocks
    size_t pos = 0;
    while (true) {
        size_t fence = resp->content.find("```", pos);
        if (fence == std::string::npos) break;
        size_t line_end = resp->content.find('\n', fence);
        size_t body_start = (line_end == std::string::npos) ? fence + 3 : line_end + 1;
        size_t close = resp->content.find("```", body_start);
        if (close == std::string::npos) {
            candidates.push_back(resp->content.substr(body_start));
            break;
        }
        candidates.push_back(resp->content.substr(body_start, close - body_start));
        pos = close + 3;
    }
    // 2) any balanced {...} in the text
    for (auto& obj : balanced_objects(resp->content)) candidates.push_back(std::move(obj));

    int idx = 0;
    std::vector<std::pair<std::string, std::string>> seen; // (name, args) dedupe:
    // the same call may appear both as a fenced block and as a bare balanced object.
    auto push_call = [&](const std::string& name, const json::Value* args) {
        std::string arg_str = args ? args->dump() : "{}";
        for (const auto& s : seen)
            if (s.first == name && s.second == arg_str) return;
        seen.push_back({name, arg_str});
        ToolCall tc;
        tc.id = "fb_" + std::to_string(idx++);
        tc.name = name;
        tc.arguments = std::move(arg_str);
        resp->tool_calls.push_back(std::move(tc));
    };
    for (const auto& cand : candidates) {
        std::string trimmed = util::trim(cand);
        if (trimmed.empty()) continue;
        json::Value v;
        if (!json::Value::parse(trimmed, &v)) continue;
        std::string name;
        const json::Value* args = nullptr;
        if (looks_like_tool_call(v, &name, &args)) {
            push_call(name, args);
        } else if (v.is_object()) {
            const json::Value* list = v.find("tools");
            if (!list) list = v.find("calls");
            if (list && list->is_array()) {
                for (const auto& item : list->as_array()) {
                    if (looks_like_tool_call(item, &name, &args)) push_call(name, args);
                }
            }
        }
    }
}
