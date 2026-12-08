#include "tools.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <thread>

#include "log.h"
#include "util.h"

extern EventLog g_log;

namespace {

json::Value make_tool_schema(const std::string& name, const std::string& description,
                             const std::string& params_json) {
    json::Value v(json::Object{});
    v.set("type", json::Value("function"));
    json::Value fn(json::Object{});
    fn.set("name", json::Value(name));
    fn.set("description", json::Value(description));
    json::Value params;
    std::string perr;
    if (!json::Value::parse(params_json, &params, &perr)) params = json::Value(json::Object{});
    fn.set("parameters", std::move(params));
    v.set("function", std::move(fn));
    return v;
}

std::string arg_string(const json::Value& args, const char* key, const std::string& def = "") {
    const json::Value* v = args.find(key);
    return v && v->is_string() ? v->as_string() : def;
}

double arg_number(const json::Value& args, const char* key, double def = 0.0) {
    const json::Value* v = args.find(key);
    return v && v->is_number() ? v->as_number() : def;
}

bool arg_bool(const json::Value& args, const char* key, bool def = false) {
    const json::Value* v = args.find(key);
    return v && v->is_bool() ? v->as_bool() : def;
}

// ---------------- screen ----------------

ToolOutcome tool_take_screenshot(const json::Value& args, ToolEnv& env) {
    ScreenshotRequest req;
    req.monitor_idx = (int)arg_number(args, "monitor_idx", 0);
    req.draw_grid = arg_bool(args, "draw_grid", true);
    ToolOutcome out;
    ScreenshotResult r = capture_screen(req);
    if (!r.ok) {
        out.text = "ERROR: " + r.error;
        return out;
    }
    int w = r.img.w, h = r.img.h;
    ScreenshotResult copy;
    copy.ok = true;
    copy.scale_x = r.scale_x;
    copy.scale_y = r.scale_y;
    copy.full_w = r.full_w;
    copy.full_h = r.full_h;
    copy.img = r.img;
    env.store_screenshot(std::move(copy));
    out.ok = true;
    out.has_image = true;
    out.image_b64 = std::move(r.png_b64);
    out.image = std::move(r.img);
    out.text = "screenshot captured: monitor_idx=" + std::to_string(req.monitor_idx) +
               ", size " + std::to_string(w) + "x" + std::to_string(h) +
               " px. These are SCREENSHOT coordinates: use them directly in mouse tools when a "
               "screenshot has been taken (the app maps them to real screen pixels). A 100 px "
               "coordinate grid is" +
               std::string(req.draw_grid ? " drawn." : " not drawn.");
    return out;
}

// ---------------- input ----------------

void send_mouse(DWORD flags, DWORD data, LONG x, LONG y) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flags;
    in.mi.mouseData = data;
    in.mi.dx = x;
    in.mi.dy = y;
    SendInput(1, &in, sizeof(INPUT));
}

void absolute_move(int screen_x, int screen_y) {
    int vw = GetSystemMetrics(SM_CXSCREEN);
    int vh = GetSystemMetrics(SM_CYSCREEN);
    LONG nx = (LONG)((double)screen_x * 65535.0 / (std::max)(vw - 1, 1));
    LONG ny = (LONG)((double)screen_y * 65535.0 / (std::max)(vh - 1, 1));
    send_mouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE, 0, nx, ny);
}

ToolOutcome tool_mouse_move(const json::Value& args, ToolEnv& env) {
    double x = arg_number(args, "x", -1), y = arg_number(args, "y", -1);
    env.coords.to_screen(x, y);
    if (x < 0 || y < 0) return {false, "ERROR: missing or negative x/y"};
    absolute_move((int)std::lround(x), (int)std::lround(y));
    return {true, "mouse moved to " + std::to_string((int)std::lround(x)) + "," +
                      std::to_string((int)std::lround(y)) + " (screen px)"};
}

ToolOutcome tool_mouse_click(const json::Value& args, ToolEnv& env) {
    double x = arg_number(args, "x", -1), y = arg_number(args, "y", -1);
    env.coords.to_screen(x, y);
    if (x < 0 || y < 0) return {false, "ERROR: missing or negative x/y"};
    std::string button = arg_string(args, "button", "left");
    bool dbl = arg_bool(args, "double_click", false);

    DWORD down, up;
    if (button == "right") { down = MOUSEEVENTF_RIGHTDOWN; up = MOUSEEVENTF_RIGHTUP; }
    else if (button == "middle") { down = MOUSEEVENTF_MIDDLEDOWN; up = MOUSEEVENTF_MIDDLEUP; }
    else { down = MOUSEEVENTF_LEFTDOWN; up = MOUSEEVENTF_LEFTUP; button = "left"; }

    int sx = (int)std::lround(x), sy = (int)std::lround(y);
    absolute_move(sx, sy);
    Sleep(15);
    int times = dbl ? 2 : 1;
    for (int i = 0; i < times; ++i) {
        send_mouse(down, 0, 0, 0);
        Sleep(15);
        send_mouse(up, 0, 0, 0);
        if (i + 1 < times) Sleep(60);
    }
    return {true, "clicked " + (dbl ? std::string("double ") : std::string("")) + button +
                      " at " + std::to_string(sx) + "," + std::to_string(sy) + " (screen px)"};
}

ToolOutcome tool_mouse_scroll(const json::Value& args, ToolEnv& env) {
    double x = arg_number(args, "x", -1), y = arg_number(args, "y", -1);
    double d = arg_number(args, "wheel_delta", 120);
    if (x >= 0 && y >= 0) {
        env.coords.to_screen(x, y);
        absolute_move((int)std::lround(x), (int)std::lround(y));
        Sleep(15);
    }
    send_mouse(MOUSEEVENTF_WHEEL, (DWORD)(int)std::lround(d), 0, 0);
    return {true, "scrolled wheel_delta=" + std::to_string((int)std::lround(d))};
}

WORD vk_for_name(const std::string& name) {
    std::string n;
    for (char c : name) n.push_back((char)toupper((unsigned char)c));
    if (n == "CTRL" || n == "CONTROL") return VK_CONTROL;
    if (n == "ALT") return VK_MENU;
    if (n == "SHIFT") return VK_SHIFT;
    if (n == "WIN") return VK_LWIN;
    if (n == "ESC" || n == "ESCAPE") return VK_ESCAPE;
    if (n == "ENTER" || n == "RETURN") return VK_RETURN;
    if (n == "TAB") return VK_TAB;
    if (n == "SPACE") return VK_SPACE;
    if (n == "BACKSPACE" || n == "BACK") return VK_BACK;
    if (n == "DELETE" || n == "DEL") return VK_DELETE;
    if (n == "INSERT" || n == "INS") return VK_INSERT;
    if (n == "HOME") return VK_HOME;
    if (n == "END") return VK_END;
    if (n == "PAGEUP") return VK_PRIOR;
    if (n == "PAGEDOWN") return VK_NEXT;
    if (n == "UP") return VK_UP;
    if (n == "DOWN") return VK_DOWN;
    if (n == "LEFT") return VK_LEFT;
    if (n == "RIGHT") return VK_RIGHT;
    if (n == "PRINTSCREEN") return VK_SNAPSHOT;
    if (n == "CAPSLOCK") return VK_CAPITAL;
    if (n.size() == 2 && n[0] == 'F' && n[1] >= '1' && n[1] <= '9')
        return (WORD)(VK_F1 + (n[1] - '1'));
    if (n == "F10") return VK_F10;
    if (n == "F11") return VK_F11;
    if (n == "F12") return VK_F12;
    if (n.size() == 1) {
        char c = n[0];
        if (c >= 'A' && c <= 'Z') return (WORD)c;
        if (c >= '0' && c <= '9') return (WORD)c;
    }
    return 0;
}

void send_key(WORD vk, bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(INPUT));
}

ToolOutcome tool_press_keys(const json::Value& args) {
    std::string keys = arg_string(args, "keys");
    if (keys.empty()) return {false, "ERROR: empty 'keys'"};
    std::vector<WORD> modifiers, sequence;
    size_t start = 0;
    while (start <= keys.size()) {
        size_t plus = keys.find('+', start);
        std::string token = util::trim(keys.substr(start, plus == std::string::npos ? std::string::npos : plus - start));
        if (!token.empty()) {
            WORD vk = vk_for_name(token);
            if (vk == 0) return {false, "ERROR: unknown key name '" + token + "'"};
            if (plus == std::string::npos) sequence.push_back(vk);
            else modifiers.push_back(vk);
        }
        if (plus == std::string::npos) break;
        start = plus + 1;
    }
    if (sequence.empty()) return {false, "ERROR: no non-modifier key in '" + keys + "'"};
    for (WORD vk : modifiers) send_key(vk, true);
    Sleep(10);
    for (WORD vk : sequence) {
        send_key(vk, true);
        Sleep(10);
        send_key(vk, false);
        Sleep(10);
    }
    for (auto it = modifiers.rbegin(); it != modifiers.rend(); ++it) send_key(*it, false);
    return {true, "pressed keys: " + keys};
}

ToolOutcome tool_type_text(const json::Value& args) {
    std::string text = arg_string(args, "text");
    if (text.empty()) return {false, "ERROR: empty 'text'"};
    std::wstring wide = util::utf8_to_wide(text);
    std::vector<INPUT> batch;
    batch.reserve(wide.size() * 2);
    for (wchar_t wc : wide) {
        INPUT dn{}, up{};
        dn.type = INPUT_KEYBOARD;
        dn.ki.wScan = (WORD)wc;
        dn.ki.dwFlags = KEYEVENTF_UNICODE;
        up = dn;
        up.ki.dwFlags |= KEYEVENTF_KEYUP;
        batch.push_back(dn);
        batch.push_back(up);
    }
    // SendInput has a per-call limit; send in chunks.
    const size_t chunk = 512;
    for (size_t i = 0; i < batch.size(); i += chunk) {
        size_t n = std::min(chunk, batch.size() - i);
        SendInput((UINT)n, &batch[i], sizeof(INPUT));
        Sleep(5);
    }
    return {true, "typed " + std::to_string(wide.size()) + " characters"};
}

// ---------------- files ----------------

std::wstring path_from_args(const json::Value& args, const char* key = "path") {
    return util::utf8_to_wide(arg_string(args, key));
}

ToolOutcome tool_list_dir(const json::Value& args) {
    std::wstring path = path_from_args(args);
    if (path.empty()) return {false, "ERROR: empty 'path'"};
    if (path.back() != L'\\' && path.back() != L'/') path.push_back(L'\\');
    std::wstring mask = path + L"*";

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(mask.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        return {false, "ERROR: cannot list '" + arg_string(args, "path") +
                           "' (Win32 error " + std::to_string(err) + ")"};
    }
    std::string out;
    int count = 0;
    const int kMax = 2000;
    do {
        if (++count > kMax) {
            out += "... (truncated, more than " + std::to_string(kMax) + " entries)\n";
            break;
        }
        std::string name = util::wide_to_utf8(fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            out += "[DIR]  " + name + "\n";
        } else {
            ULONGLONG size = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            out += "[FILE] " + name + "  (" + std::to_string(size) + " bytes)\n";
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (count <= kMax && out.empty()) out = "(directory is empty)\n";
    return {true, out};
}

ToolOutcome tool_read_file(const json::Value& args) {
    std::string path_utf8 = arg_string(args, "path");
    std::wstring path = util::utf8_to_wide(path_utf8);
    if (path.empty()) return {false, "ERROR: empty 'path'"};

    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return {false, "ERROR: cannot open '" + path_utf8 + "' (Win32 error " +
                           std::to_string(GetLastError()) + ")"};
    LARGE_INTEGER size{};
    std::string err;
    std::string content;
    if (!GetFileSizeEx(h, &size)) {
        err = "GetFileSizeEx failed";
    } else if (size.QuadPart > 512 * 1024) {
        err = "file is too large to read fully (" + std::to_string(size.QuadPart) +
              " bytes); limit is 512 KB";
    } else {
        content.resize((size_t)size.QuadPart);
        DWORD read = 0;
        if (!ReadFile(h, &content[0], (DWORD)content.size(), &read, nullptr)) {
            err = "ReadFile failed (Win32 error " + std::to_string(GetLastError()) + ")";
        } else {
            content.resize(read);
        }
    }
    CloseHandle(h);
    if (!err.empty()) return {false, "ERROR: " + err};

    // Detect binary content and refuse to return garbage.
    if (content.find('\0') != std::string::npos)
        return {false, "ERROR: file looks binary (" + std::to_string(content.size()) +
                           " bytes with NUL bytes); text tools cannot display it"};

    ToolOutcome out;
    out.ok = true;
    out.text = "file content (" + std::to_string(content.size()) + " bytes):\n" + content;
    return out;
}

ToolOutcome tool_write_file(const json::Value& args) {
    std::string path_utf8 = arg_string(args, "path");
    std::wstring path = util::utf8_to_wide(path_utf8);
    std::string content = arg_string(args, "content");
    bool append = arg_bool(args, "append", false);
    if (path.empty()) return {false, "ERROR: empty 'path'"};

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return {false, "ERROR: cannot open for writing '" + path_utf8 + "' (Win32 error " +
                           std::to_string(GetLastError()) + ")"};
    bool ok = true;
    std::string err;
    if (append) {
        LARGE_INTEGER zero{};
        SetFilePointerEx(h, zero, nullptr, FILE_END);
    }
    if (!content.empty()) {
        DWORD written = 0;
        if (!WriteFile(h, content.data(), (DWORD)content.size(), &written, nullptr) ||
            written != content.size()) {
            ok = false;
            err = "WriteFile failed (Win32 error " + std::to_string(GetLastError()) + ")";
        }
    }
    CloseHandle(h);
    if (!ok) return {false, "ERROR: " + err};
    return {true, std::string(append ? "appended " : "wrote ") + std::to_string(content.size()) +
                      " bytes to '" + path_utf8 + "'"};
}

ToolOutcome tool_delete_path(const json::Value& args) {
    std::string path_utf8 = arg_string(args, "path");
    std::wstring path = util::utf8_to_wide(path_utf8);
    if (path.empty()) return {false, "ERROR: empty 'path'"};
    // Must be double-null terminated for SHFileOperation.
    std::wstring from = path;
    from.push_back(L'\0');
    from.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.hwnd = nullptr;
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    int rc = SHFileOperationW(&op);
    if (rc != 0 || op.fAnyOperationsAborted)
        return {false, "ERROR: cannot delete '" + path_utf8 + "' (code " + std::to_string(rc) + ")"};
    return {true, "deleted '" + path_utf8 + "'"};
}

// ---------------- commands ----------------

ToolOutcome tool_run_command(const json::Value& args) {
    std::string command = arg_string(args, "command");
    std::string cwd_utf8 = arg_string(args, "cwd");
    int timeout_ms = (int)arg_number(args, "timeout_ms", 30000);
    if (timeout_ms <= 0 || timeout_ms > 600000) timeout_ms = 30000;
    if (util::trim(command).empty()) return {false, "ERROR: empty 'command'"};

    std::wstring cmdline = L"cmd.exe /d /s /c \"" + util::utf8_to_wide(command) + L"\"";
    std::wstring cwd = cwd_utf8.empty() ? std::wstring() : util::utf8_to_wide(cwd_utf8);

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr;
    if (!CreatePipe(&out_r, &out_w, &sa, 0) || !CreatePipe(&err_r, &err_w, &sa, 0))
        return {false, "ERROR: CreatePipe failed (Win32 error " + std::to_string(GetLastError()) + ")"};
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out_w;
    si.hStdError = err_w;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> buf(cmdline.begin(), cmdline.end());
    buf.push_back(L'\0');
    BOOL created = CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW, nullptr,
                                  cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    CloseHandle(out_w);
    CloseHandle(err_w);
    if (!created) {
        CloseHandle(out_r);
        CloseHandle(err_r);
        return {false, "ERROR: CreateProcess failed (Win32 error " + std::to_string(GetLastError()) + ")"};
    }

    std::string stdout_buf, stderr_buf;
    std::atomic<bool> readers_stop{false};
    auto reader = [&](HANDLE h, std::string* dst) {
        char chunk[8192];
        DWORD n = 0;
        while (ReadFile(h, chunk, sizeof(chunk), &n, nullptr)) {
            if (n == 0) break;
            dst->append(chunk, n);
        }
        (void)readers_stop;
    };
    std::thread t_out(reader, out_r, &stdout_buf);
    std::thread t_err(reader, err_r, &stderr_buf);

    DWORD wait = WaitForSingleObject(pi.hProcess, (DWORD)timeout_ms);
    bool timed_out = (wait == WAIT_TIMEOUT);
    if (timed_out) TerminateProcess(pi.hProcess, (UINT)-1);
    WaitForSingleObject(pi.hProcess, 5000);
    t_out.join();
    t_err.join();

    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(out_r);
    CloseHandle(err_r);

    // Console output is usually in the OEM code page; keep valid UTF-8 as is.
    auto decode = [](const std::string& raw) -> std::string {
        if (raw.empty()) return {};
        int wide_n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), (int)raw.size(),
                                         nullptr, 0);
        if (wide_n > 0) return raw;
        return util::convert_to_utf8(raw, CP_OEMCP);
    };

    std::string text;
    if (timed_out) text += "TIMEOUT after " + std::to_string(timeout_ms) + " ms, process killed\n";
    text += "exit_code: " + std::to_string((int)exit_code) + "\n";
    text += "--- stdout ---\n" + decode(stdout_buf) + "\n";
    text += "--- stderr ---\n" + decode(stderr_buf);
    ToolOutcome out;
    out.ok = !timed_out;
    out.text = text;
    return out;
}

} // namespace

json::Value tool_schemas_for(const Permissions& perms) {
    json::Value arr(json::Array{});
    if (perms.allow(Perm::Screen)) {
        arr.push_back(make_tool_schema(
            "take_screenshot",
            "Capture the screen. Coordinates for mouse tools are given in pixels of the last "
            "screenshot returned by this tool.",
            R"({"type":"object","properties":{"monitor_idx":{"type":"integer","description":"monitor index, -1 = whole virtual desktop","default":0},"draw_grid":{"type":"boolean","description":"draw 100px coordinate grid","default":true}},"required":[]})"));
    }
    if (perms.allow(Perm::Input)) {
        arr.push_back(make_tool_schema(
            "mouse_move",
            "Move the mouse cursor. x/y are in pixels of the LAST screenshot (or screen pixels if no screenshot was taken).",
            R"({"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"}},"required":["x","y"]})"));
        arr.push_back(make_tool_schema(
            "mouse_click",
            "Click at x/y (last screenshot pixels). button: left|right|middle.",
            R"({"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"},"button":{"type":"string","enum":["left","right","middle"],"default":"left"},"double_click":{"type":"boolean","default":false}},"required":["x","y"]})"));
        arr.push_back(make_tool_schema(
            "mouse_scroll",
            "Scroll mouse wheel at optional x/y. wheel_delta: positive = up, negative = down (120 = one notch).",
            R"({"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"},"wheel_delta":{"type":"number","default":120}},"required":["wheel_delta"]})"));
        arr.push_back(make_tool_schema(
            "type_text",
            "Type unicode text into the currently focused window.",
            R"({"type":"object","properties":{"text":{"type":"string"}},"required":["text"]})"));
        arr.push_back(make_tool_schema(
            "press_keys",
            "Press a key or combination, e.g. \"ENTER\", \"CTRL+C\", \"CTRL+SHIFT+ESC\", \"WIN+r\", \"ALT+F4\".",
            R"({"type":"object","properties":{"keys":{"type":"string","description":"key names separated by +"}},"required":["keys"]})"));
    }
    if (perms.allow(Perm::Files)) {
        arr.push_back(make_tool_schema(
            "list_dir", "List directory entries.", R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})"));
        arr.push_back(make_tool_schema(
            "read_file", "Read a text file (max 512 KB; binary files are rejected).",
            R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})"));
        arr.push_back(make_tool_schema(
            "write_file", "Create/overwrite or append to a text file.",
            R"({"type":"object","properties":{"path":{"type":"string"},"content":{"type":"string"},"append":{"type":"boolean","default":false}},"required":["path","content"]})"));
        arr.push_back(make_tool_schema(
            "delete_path",
            "Delete a file or directory tree. Requires Full access (master switch).",
            R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})"));
    }
    if (perms.allow(Perm::Commands)) {
        arr.push_back(make_tool_schema(
            "run_command",
            "Run a shell command via cmd.exe, capture stdout/stderr and exit code.",
            R"({"type":"object","properties":{"command":{"type":"string"},"cwd":{"type":"string"},"timeout_ms":{"type":"number","default":30000}},"required":["command"]})"));
    }
    return arr;
}

ToolOutcome execute_tool(const std::string& name, const json::Value& args, Permissions& perms,
                         ToolEnv& env) {
    struct Gate {
        std::string tool;
        Perm perm;
        bool master_required = false;
    };
    static const Gate kGates[] = {
        {"take_screenshot", Perm::Screen, false},
        {"mouse_move", Perm::Input, false},
        {"mouse_click", Perm::Input, false},
        {"mouse_scroll", Perm::Input, false},
        {"type_text", Perm::Input, false},
        {"press_keys", Perm::Input, false},
        {"list_dir", Perm::Files, false},
        {"read_file", Perm::Files, false},
        {"write_file", Perm::Files, false},
        {"delete_path", Perm::Files, true},
        {"run_command", Perm::Commands, false},
    };
    for (const auto& gate : kGates) {
        if (gate.tool != name) continue;
        if (perms.killed())
            return {false, "denied: EMERGENCY STOP is active, all actions are blocked"};
        if (!perms.allow(gate.perm))
            return {false, "denied: " + denied_reason(perms, gate.perm)};
        if (gate.master_required && !perms.master())
            return {false, "denied: '" + name + "' requires the master switch ('Full access') to be ON"};
        break;
    }

    if (name == "take_screenshot") return tool_take_screenshot(args, env);
    if (name == "mouse_move") return tool_mouse_move(args, env);
    if (name == "mouse_click") return tool_mouse_click(args, env);
    if (name == "mouse_scroll") return tool_mouse_scroll(args, env);
    if (name == "type_text") return tool_type_text(args);
    if (name == "press_keys") return tool_press_keys(args);
    if (name == "list_dir") return tool_list_dir(args);
    if (name == "read_file") return tool_read_file(args);
    if (name == "write_file") return tool_write_file(args);
    if (name == "delete_path") return tool_delete_path(args);
    if (name == "run_command") return tool_run_command(args);

    // Tool exists in schema space but was compiled out because its permission is off.
    return {false, "denied: unknown tool '" + name + "' or its permission is disabled by the user"};
}
