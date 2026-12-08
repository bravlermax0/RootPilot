// Host application: Win32 window + DirectX 11 + Dear ImGui + global hotkey.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <shellapi.h>
#include <tchar.h>

#include <memory>
#include <string>

#include "backends/imgui_impl_dx11.h"
#include "backends/imgui_impl_win32.h"
#include "imgui.h"

#include "agent.h"
#include "audit.h"
#include "config.h"
#include "gui.h"
#include "i18n.h"
#include "log.h"
#include "tools.h"
#include "util.h"
#include "version.h"

#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)-4)
#endif

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace {

constexpr int kHotkeyEmergencyStop = 1; // Ctrl+Alt+S

HWND g_hwnd = nullptr;
Agent* g_agent = nullptr;

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;

LRESULT WINAPI wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) return 1;
    switch (msg) {
    case WM_HOTKEY:
        if (wparam == kHotkeyEmergencyStop && g_agent) g_agent->emergency_stop();
        return 0;
    case WM_SIZE:
        if (g_device && wparam != SIZE_MINIMIZED) {
            if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
            g_swap->ResizeBuffers(0, (UINT)LOWORD(lparam), (UINT)HIWORD(lparam), DXGI_FORMAT_UNKNOWN, 0);
            ID3D11Texture2D* back = nullptr;
            if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
                g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
                back->Release();
            }
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wparam & 0xfff0) == SC_KEYMENU) return 0; // disable Alt menu
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

bool create_d3d(HWND hwnd, std::string* err) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT flags = 0;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                               nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap,
                                               &g_device, &fl, &g_context);
    if (FAILED(hr)) {
        // Some environments (RDP, VMs without GPU) need the WARP software rasterizer.
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, nullptr, 0,
                                           D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &fl,
                                           &g_context);
    }
    if (FAILED(hr)) {
        *err = "D3D11CreateDeviceAndSwapChain failed: 0x" + std::to_string((unsigned long)hr);
        return false;
    }
    ID3D11Texture2D* back = nullptr;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) || !back) {
        *err = "failed to get back buffer";
        return false;
    }
    HRESULT rrv = g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
    if (FAILED(rrv)) {
        *err = "CreateRenderTargetView failed";
        return false;
    }
    return true;
}

void set_dpi_aware() {
    // Runtime-resolved to stay compatible with older SDKs.
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using Fn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto fn = (Fn)GetProcAddress(user32, "SetProcessDpiAwarenessContext")) {
            if (fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return;
        }
    }
    SetProcessDPIAware();
}

void setup_imgui_style_and_font() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.FrameRounding = 3.0f;
    style.WindowRounding = 4.0f;
    style.GrabRounding = 3.0f;
    style.FramePadding = ImVec2(8, 4);

    ImGuiIO& io = ImGui::GetIO();
    // Cyrillic-capable font from the system; fall back to the built-in font.
    const wchar_t* candidates[] = {L"C:\\Windows\\Fonts\\segoeui.ttf", L"C:\\Windows\\Fonts\\arial.ttf",
                                   L"C:\\Windows\\Fonts\\tahoma.ttf"};
    bool loaded = false;
    for (auto path : candidates) {
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            std::string file = util::wide_to_utf8(path);
            loaded = io.Fonts->AddFontFromFileTTF(file.c_str(), 16.0f, nullptr,
                                                  io.Fonts->GetGlyphRangesCyrillic()) != nullptr;
            if (loaded) break;
        }
    }
    (void)loaded; // built-in ProggyClean is an acceptable last resort (no Cyrillic)
}

} // namespace

int WINAPI WinMain(HINSTANCE hinstance, HINSTANCE, LPSTR, int show_cmd) {
    (void)hinstance;
    set_dpi_aware();

    AppConfig cfg;
    load_config(config_path(), &cfg);
    set_language((Lang)cfg.language);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"RootPilotWndClass";
    RegisterClassExW(&wc);

    std::wstring title = std::wstring(L"RootPilot v") + util::utf8_to_wide(ROOTPILOT_VERSION) +
                         L" — управление ПК через локальную LLM";
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                             CW_USEDEFAULT, 1360, 860, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_hwnd) return 1;

    std::string d3d_err;
    if (!create_d3d(g_hwnd, &d3d_err)) {
        MessageBoxW(g_hwnd, util::utf8_to_wide(d3d_err).c_str(), L"Ошибка инициализации DirectX 11", MB_ICONERROR);
        return 1;
    }
    ShowWindow(g_hwnd, show_cmd);
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    setup_imgui_style_and_font();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    Permissions perms;
    EventLog log;
    ToolEnv env;
    AuditLog audit(logs_dir());
    log.add_sink(std::make_shared<FileLogSink>(logs_dir()));

    perms.set_master(cfg.perm_master);
    perms.set(Perm::Screen, cfg.perm_screen);
    perms.set(Perm::Input, cfg.perm_input);
    perms.set(Perm::Files, cfg.perm_files);
    perms.set(Perm::Commands, cfg.perm_commands);

    Agent agent(perms, log, env, audit);
    g_agent = &agent;
    agent.start();

    Gui gui(perms, log, agent, audit, cfg);
    gui.set_device(g_device, g_context);

    RegisterHotKey(g_hwnd, kHotkeyEmergencyStop, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
    audit.record("app", "app_start", "");
    log.info("Готово. Горячая клавиша аварийного стопа: Ctrl+Alt+S");

    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        gui.draw();
        ImGui::Render();

        const float clear[4] = {0.06f, 0.07f, 0.09f, 1.0f};
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_context->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    save_config(config_path(), gui.current_config());
    audit.record("app", "app_stop", "");

    UnregisterHotKey(g_hwnd, kHotkeyEmergencyStop);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (g_rtv) g_rtv->Release();
    if (g_swap) g_swap->Release();
    if (g_context) g_context->Release();
    if (g_device) g_device->Release();
    DestroyWindow(g_hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
