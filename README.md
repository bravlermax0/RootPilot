# RootPilot

Нативное desktop-приложение для Windows (C++17, Dear ImGui поверх Win32 + DirectX 11), которое
подключается к **локальному LLM-серверу** с OpenAI-совместимым API (`GET /v1/models`,
`POST /v1/chat/completions`) и по кнопкам/тумблерам выдаёт модели **права управления ПК**:
скриншоты, мышь/клавиатура, файлы, shell-команды.

Без тяжёлых внешних фреймворков: из стороннего кода используется только Dear ImGui
(vendored в `third_party/imgui`), всё остальное — WinAPI/WinHTTP/GDI + стандартная библиотека.
JSON-парсер, PNG-энкодер и base64 реализованы в проекте (см. `src/json.*`, `src/screenshot.cpp`).

---

## Возможности

### Доступы и защита
- **Master switch «Полный доступ»** + отдельные тумблеры: **Экран** (захват монитора/всего стола,
  уменьшение разрешения, координатная сетка 100 px), **Ввод** (курсор, клики ЛКМ/ПКМ/двойной,
  скролл, текст, комбинации клавиш через `SendInput`), **Файлы** (list/read/write/delete),
  **Команды** (cmd, stdout/stderr, код возврата, таймаут, `TerminateProcess` по таймауту).
- Пресеты: «только чтение и экран», «полный доступ», «сброс».
- **Аварийный стоп**: красная кнопка, глобальная горячая клавиша **Ctrl+Alt+S**
  (`RegisterHotKey`), клавиша **Esc** во время активного цикла. Атомарный kill-switch
  мгновенно блокирует все инструменты и прерывает авто-цикл.
- Режимы: **По шагам** (подтверждение каждого вызова инструмента кнопками
  «Разрешить/Отклонить» + кнопка «Продолжить шаг» для следующего хода модели) и
  **Авто-цикл** (лимит шагов + задержка между ходами).
- `delete_path` дополнительно требует включённый master switch.

### LLM и tool calling
- HTTP-клиент на **WinHTTP** (таймауты, HTTPS с игнором самоподписанных сертификатов,
  опциональный Bearer-ключ).
- Разбор `GET /v1/models` (форматы `data[].id` и `models[].name`).
- `POST /v1/chat/completions`: история сообщений, `tools`/`tool_choice=auto`, temperature,
  max_tokens, парсинг **стандартных `tool_calls`**.
- **Fallback-парсер** для моделей со слабым tool calling: блоки ```json …``` и любые
  сбалансированные `{"tool": …, "args": …}` в тексте ответа превращаются в вызовы инструментов
  (также поддерживается `{"tools": [...]}`).
- Отправка скриншота модели как `image_url` data-URI (для vision-моделей, включается галкой).
- Если тумблер выключен — инструмент **не входит в схему** и при попытке вызова возвращается
  явный отказ с причиной (master off / домен off / kill-switch).

### Инструменты модели
`take_screenshot(monitor_idx, draw_grid)`, `mouse_move(x,y)`, `mouse_click(x,y,button,double_click)`,
`mouse_scroll(x,y,wheel_delta)`, `type_text(text)`, `press_keys(keys)`, `list_dir(path)`,
`read_file(path)`, `write_file(path,content,append)`, `delete_path(path)`,
`run_command(command,cwd,timeout_ms)`.

Координаты мыши модель задаёт в пикселях **последнего скриншота** — приложение маппит их в
реальные экранные координаты (учитывается уменьшение разрешения). До первого скриншота
координаты считаются экранными.

### Потоки
UI не блокируется: HTTP-запросы, снятие скриншотов, выполнение инструментов и весь цикл агента
живут в отдельном worker-потоке; обмен с UI — через мьютексы и condition variables
(чат, журнал, превью скриншота, очередь подтверждений).

---

## Сборка

### Вариант 1: MSVC (cl.exe) через CMake
```bat
git clone <this repo> && cd RootPilot
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
build\Release\RootPilot.exe
```

Требуемые библиотеки линкуются автоматически (см. `CMakeLists.txt`):
`user32.lib gdi32.lib shell32.lib winhttp.lib d3d11.lib dxgi.lib d3dcompiler.lib`.

Для компиляции напрямую cl.exe:
```bat
cmake -S . -B build-msvc && cmake --build build-msvc --config Release
```
или (после `vcvarsall.bat x64`) однофайловая сборка — см. раздел «Единый файл».

### Вариант 2: MinGW-w64 / llvm-mingw
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/RootPilot.exe
```

### Режимы сборки
| Ключ CMake | Эффект |
|---|---|
| `-DAGENT_SPLIT_MODULES=ON` | Модульная сборка: `module_imgui`, `module_core` (LLM/инструменты/агент), `module_ui` (GUI+WinMain) как статические библиотеки + exe |
| `-DAGENT_UNITY_BUILD=ON` | Все .cpp приложения компилируются как **одна трансляционная единица** (unity/jumbo build) |
| `python tools/amalgamate.py` | Генерирует `build/single/RootPilot_single.cpp` — весь код приложения (без ImGui) в одном файле |

### Единый файл (amalgamation)
```bash
python tools/amalgamate.py
# MSVC (из x64 Native Tools Command Prompt):
cl /std:c++17 /utf-8 /EHsc /O2 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
   build\single\RootPilot_single.cpp ^
   third_party\imgui\imgui.cpp third_party\imgui\imgui_draw.cpp ^
   third_party\imgui\imgui_tables.cpp third_party\imgui\imgui_widgets.cpp ^
   third_party\imgui\backends\imgui_impl_win32.cpp third_party\imgui\backends\imgui_impl_dx11.cpp ^
   /I src /I third_party\imgui /I third_party\imgui\backends ^
   /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib winhttp.lib ^
         d3d11.lib dxgi.lib d3dcompiler.lib
```

---

## Запуск

1. Поднимите локальный OpenAI-совместимый сервер, например:
   - llama.cpp: `llama-server -m model.gguf --port 8080`
   - LM Studio (Developer → Start Server, порт по умолчанию 1234)
   - Ollama: `OLLAMA_ORIGINS=* ollama serve` (OpenAI-совместимый API на 11434)
2. Запустите `RootPilot.exe`.
3. В панели **«1. Подключение»** введите URL (например `http://127.0.0.1:8080`),
   нажмите **«Обновить модели»** и выберите модель.
4. В панели **«2. Доступы»** включите «Полный доступ» и нужные тумблеры
   (или пресет «только чтение и экран» для безопасного старта).
5. В панели **«3. Режим»** выберите «По шагам» (рекомендуется) или «Авто-цикл»,
   задайте лимит шагов и задержку.
6. В поле чата слева опишите задачу и нажмите «Отправить задачу агенту».
7. Действия модели появятся карточками в чате; в пошаговом режиме каждое действие
   нужно подтвердить во вкладке «Подтверждения» справа.

**Аварийный стоп:** кнопка, `Ctrl+Alt+S` (глобально) или `Esc` во время цикла.
Сброс — кнопка «Сбросить аварийный стоп».

## Заметки по безопасности
- По умолчанию **все права выключены** — модель может только отвечать текстом.
- Инструмент `delete_path` требует master switch; `run_command` выполняется через
  `cmd.exe /d /s /c` с таймаутом и принудительным завершением.
- Скриншот уменьшается до настраиваемой ширины (по умолчанию 1280 px) — это снижает
  размер запроса и «размывает» мелкие данные на экране.
- Приложение делает себя DPI-aware, чтобы координаты захвата и ввода совпадали.

## Структура проекта
```
CMakeLists.txt         — два режима сборки (модули / единый exe, unity-опция)
src/main.cpp           — окно Win32, D3D11, ImGui-хост, RegisterHotKey
src/gui.*              — панели интерфейса (подключение, доступы, чат, превью, журнал)
src/agent.*            — worker-поток, цикл агента, подтверждения, kill-switch
src/llm_client.*       — /v1/models, /v1/chat/completions, tool_calls + fallback-парсер
src/http_winhttp.*     — HTTP-клиент на WinHTTP
src/tools.*            — реализация инструментов и их JSON-схемы, права
src/screenshot.*       — захват GDI, downscale, сетка, PNG+base64
src/json.*             — минимальный JSON-парсер/сериализатор
src/permissions.h      — master switch, тумблеры, kill-switch
src/log.h, src/util.*  — журнал событий, UTF-8/UTF-16, base64
third_party/imgui      — Dear ImGui v1.91.8 (+ бэкенды win32/dx11)
tools/amalgamate.py    — сборка всего кода в один .cpp
```

## Что нового в v1.0.0
- **Менеджер ошибок**: понятные локализованные сообщения для типовых сбоев (сервер не
  отвечает, нет соединения, 404/401/403, 429, модель не найдена, переполнение контекста,
  некорректный JSON) + **автоматические ретраи с backoff** (до 3 попыток, пауза 1/2 с,
  прерывается аварийным стопом) — см. `src/errors.*`.
- **Файловый лог с ротацией**: `logs/rootpilot-YYYYMMDD.log` (хранятся последние 7 дней) —
  всё, что видно во вкладке «Журнал», пишется и на диск.
- **Audit-дневник (append-only JSONL)**: `logs/audit-YYYYMMDD.jsonl` (30 дней) — кто/что/когда:
  запуск/остановка приложения, смена разрешений, задачи, вызовы инструментов, отказы,
  аварийный стоп, ошибки LLM, сохранение настроек.
- **Новые инструменты**:
  * `clipboard_read` / `clipboard_write` — надёжная альтернатива «печатанию» длинного текста
    (system prompt рекомендует связку `clipboard_write` + `press_keys("CTRL+V")`);
  * `wait_for_pixel(x, y, color, timeout_ms, tolerance)` и `wait_for_window(title, timeout_ms)` —
    убирают глупые ошибки авто-цикла (ожидание окна/пикселя вместо слепых ретраев);
  * `list_windows`, `focus_window(title)`, `resize_window(title, w, h)` — агент больше не «вслепую».
- **История скриншотов**: последние 6 кадров хранятся в памяти агента; вместе с новым кадром
  модели отправляется и предыдущий («было/стало»). В UI вкладка «Скриншот» показывает стек
  последних 10 кадров с навигацией `<<` / `>>`.
- **Подтверждение изменений файлов**: `write_file` и `delete_path` **всегда** требуют явного
  подтверждения пользователя, даже в авто-режиме (`tool_requires_confirmation`).
- **Мультиязычность (RU/EN)**: по умолчанию берётся язык системы (`GetUserDefaultUILanguage`),
  переключается в настройках. Добавить язык = один словарь в `src/i18n.cpp`.
- **Тёмная/светлая тема и масштаб шрифта** (0.7–2.0) в панели «4. Настройки».
- **Статистика**: токены промпт/ответ (всего и последний запрос), оценка стоимости по
  настраиваемым ценам за 1M токенов, число запросов, время LLM-запроса, время шага и среднее
  время шага.
- **Сохранение настроек**: `config.json` (рядом с exe, иначе `%APPDATA%\RootPilot`) —
  подключение, режимы, язык, тема, масштаб шрифта, цены, разрешения (kill-switch всегда
  выключен при старте). Кнопка «Сохранить настройки» + автосохранение при выходе.
- **Версия в UI**: `#define ROOTPILOT_VERSION "1.0.0"` (`src/version.h`), версия в заголовке
  окна и в панели «О программе / Версия».
- **Кнопка «Открыть папку логов»** в настройках.

## Структура проекта (v1.0.0, дополнение)
```
src/version.h          — ROOTPILOT_VERSION
src/errors.*           — дружелюбные сообщения об ошибках LLM + классификация ретраев
src/i18n.*             — локализация (RU-ключи -> EN-словарь, автоопределение языка системы)
src/audit.*            — JSONL-аудит, файловый лог с ротацией, app_data_dir/logs_dir
src/config.*           — конфигурация config.json (load/save)
```

## Сборка (дополнение: один файл)
Сгенерированный однофайловый исходник собирается так (MinGW/llvm-mingw, для MSVC см. шапку):
```
x86_64-w64-mingw32-clang++ -std=c++17 -O2 -DUNICODE -D_UNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN ^
  -Isrc -Ithird_party/imgui -Ithird_party/imgui/backends ^
  build/single/RootPilot_single.cpp third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp ^
  third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp ^
  third_party/imgui/backends/imgui_impl_win32.cpp third_party/imgui/backends/imgui_impl_dx11.cpp ^
  -o RootPilot.exe -luser32 -lgdi32 -lshell32 -lwinhttp -ld3d11 -ldxgi -ld3dcompiler -ldwmapi
```
(Для MSVC добавьте `/utf-8 /EHsc /SUBSYSTEM:WINDOWS` и библиотеки `*.lib`.)
