#include "i18n.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <mutex>
#include <unordered_map>

namespace {

Lang g_choice = Lang::System;
Lang g_active = Lang::Russian;
std::mutex g_mutex;

// English translations of Russian UI source strings. Missing keys fall back to Russian.
const std::unordered_map<std::string, const char*> kEn = {
    // panels
    {"1. Подключение к LLM (OpenAI-совместимый сервер)", "1. LLM connection (OpenAI-compatible server)"},
    {"URL сервера (например http://127.0.0.1:8080)", "Server URL (e.g. http://127.0.0.1:8080)"},
    {"Обновить модели", "Refresh models"},
    {"API-ключ (не обязателен)", "API key (optional)"},
    {"модель: %s", "model: %s"},
    {"<не выбрана>", "<none>"},
    {"Таймаут запроса, c", "Request timeout, s"},
    {"2. Доступы и защита", "2. Access & safety"},
    {"*** АВАРИЙНЫЙ СТОП АКТИВЕН — все действия заблокированы ***",
     "*** EMERGENCY STOP ACTIVE — all actions are blocked ***"},
    {"Сбросить аварийный стоп", "Reset emergency stop"},
    {"ПОЛНЫЙ ДОСТУП (master switch)", "FULL ACCESS (master switch)"},
    {"Экран (скриншоты, сетка)", "Screen (screenshots, grid)"},
    {"Ввод (мышь, клавиатура)", "Input (mouse, keyboard)"},
    {"Файлы (чтение, запись, удаление)", "Files (read, write, delete)"},
    {"Команды (cmd/PowerShell)", "Commands (cmd/PowerShell)"},
    {"Пресет: только чтение и экран", "Preset: read-only + screen"},
    {"Пресет: полный доступ", "Preset: full access"},
    {"Пресет: сброс", "Preset: reset"},
    {"3. Режим работы агента", "3. Agent run mode"},
    {"По шагам (подтверждение действий)", "Step-by-step (confirm each action)"},
    {"Авто-цикл", "Auto-loop"},
    {"Лимит шагов", "Step limit"},
    {"Задержка авто-цикла, мс", "Auto-loop delay, ms"},
    {"Ширина скриншота (пикс., 0 = как есть)", "Screenshot width (px, 0 = native)"},
    {"Отправлять скриншоты модели (vision)", "Send screenshots to the model (vision)"},
    {"Показать/редактировать system prompt", "Show/edit system prompt"},
    {"АВАРИЙНЫЙ СТОП (Ctrl+Alt+S / Esc)", "EMERGENCY STOP (Ctrl+Alt+S / Esc)"},
    {"Продолжить шаг", "Continue step"},
    {"Очистить диалог", "Clear chat"},
    {"Чат и журнал агента", "Agent chat"},
    {"Отправить задачу агенту", "Send task to agent"},
    {"Скриншот", "Screenshot"},
    {"Скриншотов пока нет — модель вызовет take_screenshot",
     "No screenshots yet — the model will call take_screenshot"},
    {"Подтверждения", "Approvals"},
    {"Нет действий, ожидающих подтверждения", "No actions awaiting approval"},
    {"Разрешить", "Allow"},
    {"Отклонить", "Deny"},
    {"Журнал", "Log"},
    {"Статус: %s", "Status: %s"},
    {"4. Настройки", "4. Settings"},
    {"Язык интерфейса", "Interface language"},
    {"Системный", "System"},
    {"Русский", "Russian"},
    {"Тема", "Theme"},
    {"Тёмная", "Dark"},
    {"Светлая", "Light"},
    {"Масштаб шрифта", "Font scale"},
    {"Цена, USD за 1M токенов (промпт)", "Price, USD per 1M tokens (prompt)"},
    {"Цена, USD за 1M токенов (ответ)", "Price, USD per 1M tokens (completion)"},
    {"Открыть папку логов", "Open logs folder"},
    {"Сохранить настройки", "Save settings"},
    {"Настройки сохранены в config.json", "Settings saved to config.json"},
    {"О программе", "About"},
    {"О программе / Версия", "About / Version"},
    {"Сборка", "Build"},
    {"Статистика", "Statistics"},
    {"Всего токенов (промпт / ответ)", "Total tokens (prompt / completion)"},
    {"Оценка стоимости", "Estimated cost"},
    {"Последний шаг", "Last step"},
    {"Время LLM-запроса", "LLM request time"},
    {"Время шага", "Step time"},
    {"Шагов: %d", "Steps: %d"},
    {"| шагов: %d", "| steps: %d"},
    {"| Ctrl+Alt+S — аварийный стоп, Esc — при активном цикле",
     "| Ctrl+Alt+S — emergency stop, Esc — during an active loop"},
    {"Новые скриншоты сохраняются автоматически (последние %d)",
     "New screenshots are kept automatically (last %d)"},
    {"Новые скриншоты сохраняются автоматически (последние 10)",
     "New screenshots are kept automatically (last 10)"},
    {"Список моделей: ", "Model list: "},
    {"Стоимость считается по ценам из настроек", "Cost is estimated using prices from Settings"},
    {"Не удалось сохранить настройки", "Failed to save settings"},
    {"Последний", "Latest"},
    {"Кадр %d из %d", "Frame %d of %d"},
    {"Токены последнего запроса (промпт / ответ)", "Last request tokens (prompt / completion)"},
    {"Поворотов (запросов к модели)", "Turns (model requests)"},
    {"Средний шаг", "Avg step"},
    {"статус сохранения настроек", "settings save status"},

    // states
    {"Простой", "Idle"},
    {"Работает", "Working"},
    {"Ждёт подтверждения", "Waiting for approval"},
    {"Ждёт «Продолжить»", "Waiting for 'Continue'"},
    {"Завершено", "Finished"},
    {"АВАРИЙНЫЙ СТОП", "EMERGENCY STOP"},

    // agent / run messages
    {"Модель не выбрана — укажите модель в панели подключения",
     "No model selected — pick one in the connection panel"},
    {"Ошибка LLM: ", "LLM error: "},
    {"Достигнут лимит шагов (%d). Цикл остановлен.", "Step limit (%d) reached. Loop stopped."},
    {"Пошаговый режим: ожидание подтверждения (%s)", "Step mode: waiting for approval (%s)"},
    {"Ожидание подтверждения: ", "Waiting for approval: "},
    {"Отклонено пользователем: ", "Rejected by user: "},
    {"Вызов инструмента: ", "Tool call: "},
    {"Инструмент %s: %s", "Tool %s: %s"},
    {"АВАРИЙНЫЙ СТОП: авто-цикл прерван, действия заблокированы",
     "EMERGENCY STOP: auto-loop interrupted, actions are blocked"},
    {"Аварийный стоп сброшен", "Emergency stop reset"},
    {"Диалог агента очищен", "Agent chat cleared"},
    {"Цикл агента прерван аварийным стопом", "Agent loop interrupted by emergency stop"},
    {"Цикл агента завершён", "Agent loop finished"},
    {"Готово. Горячая клавиша аварийного стопа: Ctrl+Alt+S",
     "Ready. Emergency stop hotkey: Ctrl+Alt+S"},
    {"Повтор запроса %d/%d через %d с...", "Retrying request %d/%d in %d s..."},
    {"Мастер-переключатель включён", "Master switch ON"},
    {"Мастер-переключатель выключен", "Master switch OFF"},
    {"%s: включено", "%s: on"},
    {"%s: выключено", "%s: off"},
    {"Пресет «только чтение и экран»", "Preset 'read-only + screen'"},
    {"Пресет «полный доступ»: модель может управлять ПК", "Preset 'full access': the model can control the PC"},
    {"Пресет «сброс»: все права сняты", "Preset 'reset': all permissions revoked"},
    {"Аварийный стоп активен — сбросьте его перед новой задачей",
     "Emergency stop is active — reset it before a new task"},
    {"Агент уже выполняет задачу", "Agent is already running a task"},
    {"Список моделей обновлён", "Model list refreshed"},
    {"Список моделей: %s", "Model list: %s"},
    {"Задача: изменение файлов требует подтверждения", "Task: file changes require user approval"},

    // friendly error messages
    {"Сервер не отвечает (таймаут). Проверьте, запущен ли LLM-сервер и доступен ли URL.",
     "The server is not responding (timeout). Check that the LLM server is running and the URL is reachable."},
    {"Не удалось подключиться к серверу. Проверьте URL и что сервер запущен.",
     "Could not connect to the server. Check the URL and that the server is running."},
    {"Сервер вернул ошибку %d: %s", "Server returned error %d: %s"},
    {"Эндпоинт не найден (404). Проверьте URL — укажите корень сервера, без /v1 (добавляется автоматически).",
     "Endpoint not found (404). Check the URL — specify the server root without /v1 (added automatically)."},
    {"Доступ запрещён (401/403). Проверьте API-ключ.",
     "Access denied (401/403). Check the API key."},
    {"Превышен лимит запросов (429). Подождите и повторите.",
     "Rate limit exceeded (429). Wait a moment and retry."},
    {"Модель не найдена на сервере. Нажмите «Обновить модели» и выберите существующую.",
     "Model not found on the server. Click 'Refresh models' and pick an existing one."},
    {"Превышен размер контекста. Уменьшите Max tokens, ширину скриншота или очистите диалог.",
     "Context size exceeded. Reduce Max tokens, screenshot width, or clear the chat."},
    {"Некорректный ответ сервера (не JSON). Возможно, это не OpenAI-совместимый API.",
     "Invalid server response (not JSON). This may not be an OpenAI-compatible API."},
};

} // namespace

void set_language(Lang lang) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_choice = lang;
    if (lang == Lang::System) {
        LANGID id = GetUserDefaultUILanguage();
        WORD primary = PRIMARYLANGID(id);
        g_active = (primary == LANG_RUSSIAN) ? Lang::Russian : Lang::English;
    } else {
        g_active = lang;
    }
}

Lang language_choice() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_choice;
}

Lang active_language() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_active;
}

const char* tr(const char* ru_key) {
    Lang active;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        active = g_active;
    }
    if (active != Lang::English) return ru_key;
    auto it = kEn.find(ru_key);
    return it == kEn.end() ? ru_key : it->second;
}

const std::vector<std::pair<Lang, const char*>>& language_list() {
    static std::vector<std::pair<Lang, const char*>> list;
    static Lang cached_for = Lang::System;
    static bool init = false;
    Lang cur = active_language();
    if (!init || cached_for != cur) {
        list = {{Lang::System, tr("Системный")}, {Lang::Russian, tr("Русский")}, {Lang::English, "English"}};
        cached_for = cur;
        init = true;
    }
    return list;
}
