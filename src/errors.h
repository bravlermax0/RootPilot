// Human-readable LLM error messages + retry classification.
#pragma once

#include <string>

struct ChatResponse;

// Maps transport/HTTP/API failures to a human-friendly (localized) message.
std::string friendly_llm_error(const ChatResponse& r);

// True for transient failures worth retrying (network, timeout, 5xx, 429).
bool is_retryable_llm_error(const ChatResponse& r);
