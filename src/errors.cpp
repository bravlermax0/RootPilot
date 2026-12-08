#include "errors.h"

#include <cctype>
#include <cstdio>

#include "i18n.h"
#include "llm_client.h"
#include "util.h"

std::string friendly_llm_error(const ChatResponse& r) {
    const std::string& err = r.error;
    std::string low = err;
    for (auto& c : low) c = (char)tolower((unsigned char)c);

    // Transport-level failures.
    if (low.find("timeout") != std::string::npos || low.find("timed out") != std::string::npos)
        return tr("Сервер не отвечает (таймаут). Проверьте, запущен ли LLM-сервер и доступен ли URL.");
    if (low.find("connect") != std::string::npos &&
        (low.find("refused") != std::string::npos || low.find("failed") != std::string::npos ||
         low.find("cannot") != std::string::npos || low.find("unable") != std::string::npos))
        return tr("Не удалось подключиться к серверу. Проверьте URL и что сервер запущен.");

    // HTTP status codes.
    if (r.http_status == 404)
        return tr("Эндпоинт не найден (404). Проверьте URL — укажите корень сервера, без /v1 (добавляется автоматически).");
    if (r.http_status == 401 || r.http_status == 403)
        return tr("Доступ запрещён (401/403). Проверьте API-ключ.");
    if (r.http_status == 429)
        return tr("Превышен лимит запросов (429). Подождите и повторите.");

    // API-level errors hidden in the body.
    if (low.find("model") != std::string::npos &&
        (low.find("not found") != std::string::npos || low.find("does not exist") != std::string::npos ||
         low.find("unknown") != std::string::npos))
        return tr("Модель не найдена на сервере. Нажмите «Обновить модели» и выберите существующую.");
    if (low.find("context length") != std::string::npos ||
        low.find("context window") != std::string::npos ||
        (low.find("token") != std::string::npos && low.find("exceed") != std::string::npos))
        return tr("Превышен размер контекста. Уменьшите Max tokens, ширину скриншота или очистите диалог.");

    if (low.find("bad json") != std::string::npos || low.find("invalid json") != std::string::npos ||
        low.find("no 'choices'") != std::string::npos)
        return tr("Некорректный ответ сервера (не JSON). Возможно, это не OpenAI-совместимый API.");

    char buf[512];
    if (r.http_status != 0)
        std::snprintf(buf, sizeof(buf), tr("Сервер вернул ошибку %d: %s"), (int)r.http_status,
                      err.c_str());
    else
        std::snprintf(buf, sizeof(buf), "%s", err.c_str());
    return buf;
}

bool is_retryable_llm_error(const ChatResponse& r) {
    if (r.http_status == 429) return true;
    if (r.http_status >= 500) return true;
    std::string low = r.error;
    for (auto& c : low) c = (char)tolower((unsigned char)c);
    if (low.find("timeout") != std::string::npos || low.find("timed out") != std::string::npos)
        return true;
    if (low.find("connect") != std::string::npos)
        return true;
    return false;
}
