#include "overlay_window.hpp"
#include "icon_cache.hpp"
#include "mod_meta.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace LoggingTracker
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        constexpr wchar_t kOverlayClassName[] = L"LoggingTrackerOverlayClass";

        void* DefaultImGuiAlloc(size_t sz, void*)
        {
            return std::malloc(sz);
        }

        void DefaultImGuiFree(void* ptr, void*)
        {
            std::free(ptr);
        }

        struct OverlayWndState
        {
            std::atomic<bool> click_through{true};
            std::atomic<bool> hide_requested{false};
            ImGuiContext* imgui_ctx{nullptr};
        };

        struct FindGameWindowCtx
        {
            DWORD pid{0};
            HWND overlay_hwnd{nullptr};
            HWND result{nullptr};
        };

        BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lparam)
        {
            auto* ctx = reinterpret_cast<FindGameWindowCtx*>(lparam);
            if (!hwnd || hwnd == ctx->overlay_hwnd || !IsWindowVisible(hwnd))
            {
                return TRUE;
            }
            DWORD win_pid = 0;
            GetWindowThreadProcessId(hwnd, &win_pid);
            if (win_pid != ctx->pid)
            {
                return TRUE;
            }
            wchar_t title[256]{};
            GetWindowTextW(hwnd, title, 256);
            const std::wstring wtitle(title);
            if (wtitle.empty() || wtitle.find(L"UE4SS") != std::wstring::npos)
            {
                return TRUE;
            }
            RECT rc{};
            if (GetClientRect(hwnd, &rc) && (rc.right - rc.left) >= 640 && (rc.bottom - rc.top) >= 360)
            {
                ctx->result = hwnd;
                return FALSE;
            }
            return TRUE;
        }

        HWND FindGameWindow(HWND overlay_hwnd)
        {
            FindGameWindowCtx ctx;
            ctx.pid = GetCurrentProcessId();
            ctx.overlay_hwnd = overlay_hwnd;
            EnumWindows(EnumGameWindowProc, reinterpret_cast<LPARAM>(&ctx));
            return ctx.result;
        }

        LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
        {
            auto* state = reinterpret_cast<OverlayWndState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (state && state->click_through.load(std::memory_order_acquire))
            {
                if (msg == WM_NCHITTEST)
                {
                    return HTTRANSPARENT;
                }
                if (msg == WM_MOUSEACTIVATE)
                {
                    return MA_NOACTIVATE;
                }
            }
            if (state && state->imgui_ctx)
            {
                ImGui::SetCurrentContext(state->imgui_ctx);
                if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam))
                {
                    return 1;
                }
            }
            switch (msg)
            {
                case WM_CLOSE:
                    if (state)
                    {
                        state->hide_requested.store(true, std::memory_order_release);
                    }
                    return 0;
                case WM_DESTROY:
                    PostQuitMessage(0);
                    return 0;
                default:
                    return DefWindowProcW(hwnd, msg, wparam, lparam);
            }
        }

        int GetCurrentHotkeyMods()
        {
            int mods = 0;
            if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) mods |= HotkeyBinding::kModCtrl;
            if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) mods |= HotkeyBinding::kModAlt;
            if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) mods |= HotkeyBinding::kModShift;
            return mods;
        }

        bool IsHotkeyDown(const HotkeyBinding& binding)
        {
            if ((GetAsyncKeyState(binding.vk) & 0x8000) == 0)
            {
                return false;
            }
            return GetCurrentHotkeyMods() == (binding.mods & HotkeyBinding::kModMask);
        }

        struct D3D11State
        {
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> context;
            ComPtr<IDXGISwapChain1> swap_chain;
            ComPtr<ID3D11RenderTargetView> rtv;
            ComPtr<IDCompositionDevice> dcomp_device;
            ComPtr<IDCompositionTarget> dcomp_target;
            ComPtr<IDCompositionVisual> dcomp_visual;
            int width{0};
            int height{0};

            void CreateRenderTarget()
            {
                ComPtr<ID3D11Texture2D> back_buffer;
                if (swap_chain && SUCCEEDED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer)
                {
                    device->CreateRenderTargetView(back_buffer.Get(), nullptr, &rtv);
                }
            }

            void ReleaseRenderTarget()
            {
                rtv.Reset();
            }

            bool Init(HWND hwnd, int w, int h)
            {
                D3D_FEATURE_LEVEL feature_level{};
                const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
                if (FAILED(D3D11CreateDevice(
                        nullptr,
                        D3D_DRIVER_TYPE_HARDWARE,
                        nullptr,
                        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                        levels,
                        2,
                        D3D11_SDK_VERSION,
                        &device,
                        &feature_level,
                        &context)))
                {
                    return false;
                }

                ComPtr<IDXGIDevice> dxgi_device;
                ComPtr<IDXGIAdapter> dxgi_adapter;
                ComPtr<IDXGIFactory2> dxgi_factory;
                if (FAILED(device.As(&dxgi_device)) ||
                    FAILED(dxgi_device->GetAdapter(&dxgi_adapter)) ||
                    FAILED(dxgi_adapter->GetParent(IID_PPV_ARGS(&dxgi_factory))))
                {
                    return false;
                }

                DXGI_SWAP_CHAIN_DESC1 sd{};
                sd.Width = static_cast<UINT>(w);
                sd.Height = static_cast<UINT>(h);
                sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                sd.BufferCount = 2;
                sd.SampleDesc.Count = 1;
                sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
                sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

                if (FAILED(dxgi_factory->CreateSwapChainForComposition(device.Get(), &sd, nullptr, &swap_chain)))
                {
                    return false;
                }

                if (FAILED(DCompositionCreateDevice(dxgi_device.Get(), IID_PPV_ARGS(&dcomp_device))) ||
                    FAILED(dcomp_device->CreateTargetForHwnd(hwnd, TRUE, &dcomp_target)) ||
                    FAILED(dcomp_device->CreateVisual(&dcomp_visual)) ||
                    FAILED(dcomp_visual->SetContent(swap_chain.Get())) ||
                    FAILED(dcomp_target->SetRoot(dcomp_visual.Get())) ||
                    FAILED(dcomp_device->Commit()))
                {
                    return false;
                }

                width = w;
                height = h;
                CreateRenderTarget();
                return rtv != nullptr;
            }

            bool Resize(int w, int h)
            {
                if (w <= 0 || h <= 0)
                {
                    return false;
                }
                if (w == width && h == height)
                {
                    return rtv != nullptr;
                }
                ReleaseRenderTarget();
                if (context)
                {
                    context->OMSetRenderTargets(0, nullptr, nullptr);
                    context->Flush();
                }
                if (SUCCEEDED(swap_chain->ResizeBuffers(0, static_cast<UINT>(w), static_cast<UINT>(h), DXGI_FORMAT_UNKNOWN, 0)))
                {
                    width = w;
                    height = h;
                    CreateRenderTarget();
                    if (dcomp_device)
                    {
                        dcomp_device->Commit();
                    }
                    return rtv != nullptr;
                }
                return false;
            }

            void Shutdown()
            {
                rtv.Reset();
                dcomp_visual.Reset();
                dcomp_target.Reset();
                dcomp_device.Reset();
                swap_chain.Reset();
                context.Reset();
                device.Reset();
            }
        };

        void ApplyClickThrough(HWND hwnd, OverlayWndState& state, bool click_through)
        {
            state.click_through.store(click_through, std::memory_order_release);
            LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if (click_through)
            {
                ex |= (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            }
            else
            {
                ex &= ~(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
            }
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
            SetWindowPos(
                hwnd,
                nullptr,
                0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }

        void FocusWindowCrossThread(HWND target_hwnd, HWND peer_hwnd)
        {
            if (!target_hwnd)
            {
                return;
            }
            const DWORD cur_tid = GetCurrentThreadId();
            const HWND fg = GetForegroundWindow();
            const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
            const DWORD target_tid = GetWindowThreadProcessId(target_hwnd, nullptr);
            const DWORD peer_tid = peer_hwnd ? GetWindowThreadProcessId(peer_hwnd, nullptr) : 0;

            bool attached_fg = false;
            bool attached_target = false;
            bool attached_peer = false;
            if (fg_tid != 0 && fg_tid != cur_tid)
            {
                attached_fg = (AttachThreadInput(cur_tid, fg_tid, TRUE) != 0);
            }
            if (target_tid != 0 && target_tid != cur_tid && target_tid != fg_tid)
            {
                attached_target = (AttachThreadInput(cur_tid, target_tid, TRUE) != 0);
            }
            if (peer_tid != 0 && peer_tid != cur_tid && peer_tid != fg_tid && peer_tid != target_tid)
            {
                attached_peer = (AttachThreadInput(cur_tid, peer_tid, TRUE) != 0);
            }

            BringWindowToTop(target_hwnd);
            SetForegroundWindow(target_hwnd);
            SetActiveWindow(target_hwnd);
            SetFocus(target_hwnd);

            if (attached_peer)
            {
                AttachThreadInput(cur_tid, peer_tid, FALSE);
            }
            if (attached_target)
            {
                AttachThreadInput(cur_tid, target_tid, FALSE);
            }
            if (attached_fg)
            {
                AttachThreadInput(cur_tid, fg_tid, FALSE);
            }
        }
    } // namespace

    OverlayWindow::OverlayWindow(const MetricStore& store,
                                 const std::atomic<bool>& bridge_active,
                                 BaseAliasStore& aliases,
                                 std::filesystem::path logs_dir,
                                 std::filesystem::path icons_dir)
        : m_store(store),
          m_bridge_active(bridge_active),
          m_aliases(aliases),
          m_logs_dir(std::move(logs_dir)),
          m_icons_dir(std::move(icons_dir))
    {
    }

    OverlayWindow::~OverlayWindow()
    {
        Stop();
    }

    void OverlayWindow::Start()
    {
        if (m_running.exchange(true))
        {
            return;
        }
        m_thread = std::thread(&OverlayWindow::ThreadMain, this);
    }

    void OverlayWindow::Stop()
    {
        m_running.store(false);
        if (m_thread.joinable())
        {
            m_thread.join();
        }
    }

    void OverlayWindow::SetSourceLabel(std::string label)
    {
        std::lock_guard<std::mutex> lock(m_source_label_mutex);
        m_source_label = std::move(label);
    }

    std::string OverlayWindow::GetSourceLabel() const
    {
        std::lock_guard<std::mutex> lock(m_source_label_mutex);
        return m_source_label;
    }

    void OverlayWindow::ThreadMain()
    {
        // Lock the overlay thread to Per-Monitor DPI Aware v2 BEFORE creating the overlay HWND.
        // Prevents a startup race where UE4SS creates the overlay window before Unreal Engine
        // enables process DPI awareness, which otherwise causes Windows DWM to magnify the overlay 1.5x-2x.
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
        {
            using SetThreadDpiCtxFn = DPI_AWARENESS_CONTEXT(WINAPI*)(DPI_AWARENESS_CONTEXT);
            auto set_dpi_ctx = reinterpret_cast<SetThreadDpiCtxFn>(
                GetProcAddress(user32, "SetThreadDpiAwarenessContext"));
            if (set_dpi_ctx)
            {
                if (!set_dpi_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
                {
                    set_dpi_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
                }
            }
        }

        const HINSTANCE hinst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = OverlayWndProc;
        wc.hInstance = hinst;
        wc.lpszClassName = kOverlayClassName;
        RegisterClassExW(&wc);

        HWND hwnd = CreateWindowExW(
            WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
            kOverlayClassName,
            L"LoggingTracker Overlay",
            WS_POPUP,
            0, 0, 1280, 720,
            nullptr, nullptr, hinst, nullptr);
        if (!hwnd)
        {
            UnregisterClassW(kOverlayClassName, hinst);
            return;
        }

        OverlayWndState wnd_state;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&wnd_state));

        D3D11State d3d;
        if (!d3d.Init(hwnd, 1280, 720))
        {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
            UnregisterClassW(kOverlayClassName, hinst);
            return;
        }

        // Dedicated ImGui context owned exclusively by the overlay thread
        ImGui::SetAllocatorFunctions(&DefaultImGuiAlloc, &DefaultImGuiFree, nullptr);
        ImGuiContext* imgui_ctx = ImGui::CreateContext();
        ImGui::SetCurrentContext(imgui_ctx);
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

        // Load Windows Korean font if available (resolve Windows directory dynamically)
        std::filesystem::path font_dir = "C:\\Windows\\Fonts";
        wchar_t win_dir_buf[MAX_PATH]{};
        const UINT win_dir_len = GetWindowsDirectoryW(win_dir_buf, MAX_PATH);
        if (win_dir_len > 0 && win_dir_len < MAX_PATH)
        {
            font_dir = std::filesystem::path(win_dir_buf) / L"Fonts";
        }
        const std::filesystem::path ko_font_path = font_dir / L"malgun.ttf";
        std::error_code font_ec;
        if (std::filesystem::exists(ko_font_path, font_ec) && !font_ec)
        {
            const std::string font_utf8 = ko_font_path.string();
            io.Fonts->AddFontFromFileTTF(font_utf8.c_str(), 16.0f, nullptr, io.Fonts->GetGlyphRangesKorean());
        }

        DashboardUI::ApplyOverlayTheme();
        ImGui_ImplWin32_Init(hwnd);
        ImGui_ImplDX11_Init(d3d.device.Get(), d3d.context.Get());
        wnd_state.imgui_ctx = imgui_ctx;

        DashboardUI ui(m_logs_dir, m_aliases);
        IconCache icons(d3d.device.Get(), m_icons_dir);
        OverlayMode mode = OverlayMode::Hidden;
        bool prev_toggle_down = false;
        bool prev_esc_down = false;
        const HotkeyBinding fallback_hotkey{HotkeyBinding::kFallbackVk, HotkeyBinding::kFallbackMods};
        HWND game_hwnd = nullptr;
        bool is_topmost = true;
        bool is_click_through = true;
        bool is_window_shown = false;
        int last_x = 0;
        int last_y = 0;
        int last_w = 0;
        int last_h = 0;
        float current_ui_scale = 1.0f;
        bool hud_layout_reset = true;
        bool dash_layout_reset = true;

        auto hide_overlay_to_game = [&]() {
            mode = OverlayMode::Hidden;
            if (game_hwnd)
            {
                FocusWindowCrossThread(game_hwnd, hwnd);
            }
            ApplyClickThrough(hwnd, wnd_state, true);
            is_click_through = true;
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            is_topmost = false;
            if (d3d.rtv && d3d.context && d3d.swap_chain)
            {
                const float clear_col[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                ID3D11RenderTargetView* rtv_ptr = d3d.rtv.Get();
                d3d.context->OMSetRenderTargets(1, &rtv_ptr, nullptr);
                d3d.context->ClearRenderTargetView(rtv_ptr, clear_col);
                d3d.swap_chain->Present(0, 0);
            }
            if (is_window_shown)
            {
                ShowWindow(hwnd, SW_HIDE);
                is_window_shown = false;
            }
            SetCursor(nullptr);
            if (game_hwnd)
            {
                PostMessageW(
                    game_hwnd,
                    WM_SETCURSOR,
                    reinterpret_cast<WPARAM>(game_hwnd),
                    MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
            }
        };

        while (m_running.load())
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                if (msg.message == WM_QUIT)
                {
                    m_running.store(false);
                }
            }
            if (!m_running.load())
            {
                break;
            }

            if (!game_hwnd || !IsWindow(game_hwnd))
            {
                game_hwnd = FindGameWindow(hwnd);
            }

            const HWND fg = GetForegroundWindow();
            const bool game_or_overlay_focused = (game_hwnd != nullptr) && (fg == game_hwnd || fg == hwnd);

            if (wnd_state.hide_requested.exchange(false, std::memory_order_acq_rel))
            {
                if (mode == OverlayMode::FirstTimeSetup)
                {
                    ui.CompleteFirstTimeSetup();
                }
                hide_overlay_to_game();
            }

            if (ui.ConsumeHotkeyJustCaptured())
            {
                prev_toggle_down = true;
            }

            // One-time in-game hotkey setup popup after entering a world (bridge_active == true)
            if (mode == OverlayMode::Hidden &&
                ui.NeedsFirstTimeSetup() &&
                m_bridge_active.load(std::memory_order_acquire) &&
                game_or_overlay_focused &&
                game_hwnd &&
                !IsIconic(game_hwnd))
            {
                mode = OverlayMode::FirstTimeSetup;
                ApplyClickThrough(hwnd, wnd_state, false);
                is_click_through = false;
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                is_topmost = true;
            }

            // Edge-triggered hotkey toggle (custom hotkey or always-active Alt+Shift+I fallback):
            // Hidden -> MiniHud -> FullDashboard -> Hidden
            const HotkeyBinding primary_hotkey = ui.GetToggleHotkey();
            const bool ignore_primary_for_text =
                (mode == OverlayMode::FullDashboard) && io.WantTextInput && (primary_hotkey.mods == 0);
            const bool primary_down =
                game_or_overlay_focused && !ignore_primary_for_text && IsHotkeyDown(primary_hotkey);
            const bool fallback_down = game_or_overlay_focused && IsHotkeyDown(fallback_hotkey);
            const bool toggle_down = primary_down || fallback_down;
            const bool esc_down = game_or_overlay_focused && ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0);

            // Allow closing FirstTimeSetup via Esc or toggle hotkey even if the game retains focus/cursor lock
            if (mode == OverlayMode::FirstTimeSetup &&
                !ui.IsCapturingHotkey() &&
                ((toggle_down && !prev_toggle_down) || (esc_down && !prev_esc_down)))
            {
                ui.CompleteFirstTimeSetup();
                hide_overlay_to_game();
            }
            else if (!ui.IsCapturingHotkey() && mode != OverlayMode::FirstTimeSetup && toggle_down && !prev_toggle_down)
            {
                if (mode == OverlayMode::Hidden)
                {
                    mode = OverlayMode::MiniHud;
                    ApplyClickThrough(hwnd, wnd_state, true);
                    is_click_through = true;
                    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    is_topmost = true;
                }
                else if (mode == OverlayMode::MiniHud)
                {
                    mode = OverlayMode::FullDashboard;
                    ApplyClickThrough(hwnd, wnd_state, false);
                    is_click_through = false;
                    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    is_topmost = true;
                    ShowWindow(hwnd, SW_SHOW);
                    is_window_shown = true;
                    FocusWindowCrossThread(hwnd, game_hwnd);
                }
                else
                {
                    hide_overlay_to_game();
                }
            }
            prev_toggle_down = toggle_down;
            prev_esc_down = esc_down;

            if (mode == OverlayMode::Hidden || !game_hwnd || IsIconic(game_hwnd))
            {
                if (is_window_shown)
                {
                    ShowWindow(hwnd, SW_HIDE);
                    is_window_shown = false;
                }
                if (is_topmost)
                {
                    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    is_topmost = false;
                }
                if (!is_click_through)
                {
                    ApplyClickThrough(hwnd, wnd_state, true);
                    is_click_through = true;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }

            // Yield Z-order and input when another app (e.g. Snipping Tool / Alt+Tab) has focus
            const bool want_topmost = game_or_overlay_focused;
            if (want_topmost != is_topmost)
            {
                SetWindowPos(
                    hwnd,
                    want_topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                    0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                is_topmost = want_topmost;
            }

            const bool want_click_through = (mode == OverlayMode::MiniHud) || !game_or_overlay_focused;
            if (want_click_through != is_click_through)
            {
                ApplyClickThrough(hwnd, wnd_state, want_click_through);
                is_click_through = want_click_through;
            }

            // Sync overlay bounds to game client rect only when moved/resized (never steal Z-order)
            RECT client_rc{};
            POINT origin{0, 0};
            if (GetClientRect(game_hwnd, &client_rc) && ClientToScreen(game_hwnd, &origin))
            {
                const int w = client_rc.right - client_rc.left;
                const int h = client_rc.bottom - client_rc.top;
                if (w > 100 && h > 100 &&
                    (origin.x != last_x || origin.y != last_y || w != last_w || h != last_h))
                {
                    SetWindowPos(hwnd, nullptr, origin.x, origin.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
                    last_x = origin.x;
                    last_y = origin.y;
                    if (d3d.Resize(w, h))
                    {
                        const bool size_changed = (w != last_w || h != last_h);
                        last_w = w;
                        last_h = h;
                        if (size_changed)
                        {
                            const float target_scale = std::clamp(static_cast<float>(h) / 1080.0f, 0.80f, 2.25f);
                            if (std::abs(target_scale - current_ui_scale) > 0.01f)
                            {
                                ImGui::SetCurrentContext(imgui_ctx);
                                DashboardUI::ApplyOverlayTheme(target_scale);
                                current_ui_scale = target_scale;
                            }
                            hud_layout_reset = true;
                            dash_layout_reset = true;
                        }
                    }
                }
            }

            if (!d3d.rtv)
            {
                d3d.CreateRenderTarget();
                if (!d3d.rtv)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    continue;
                }
            }

            bool close_requested = false;
            ImGui::SetCurrentContext(imgui_ctx);
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            if (mode == OverlayMode::MiniHud)
            {
                const ImGuiCond hud_cond = hud_layout_reset ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
                ImGui::SetNextWindowPos(ImVec2(18.0f * current_ui_scale, 80.0f * current_ui_scale), hud_cond);
                hud_layout_reset = false;
                const ImGuiWindowFlags hud_flags =
                    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                    ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                    ImGuiWindowFlags_NoInputs;
                if (ImGui::Begin("##LoggingTrackerMiniHud", nullptr, hud_flags))
                {
                    ui.RenderMiniHud(m_store, m_bridge_active.load(std::memory_order_acquire), &icons, current_ui_scale);
                }
                ImGui::End();
            }
            else if (mode == OverlayMode::FullDashboard)
            {
                const float init_w = std::min(static_cast<float>(d3d.width) * 0.84f, static_cast<float>(d3d.height) * 1.48f);
                const float init_h = static_cast<float>(d3d.height) * 0.74f;
                const ImGuiCond dash_cond = dash_layout_reset ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
                ImGui::SetNextWindowSize(ImVec2(init_w, init_h), dash_cond);
                ImGui::SetNextWindowPos(
                    ImVec2((static_cast<float>(d3d.width) - init_w) * 0.5f,
                           (static_cast<float>(d3d.height) - init_h) * 0.5f),
                    dash_cond);
                dash_layout_reset = false;

                bool open = true;
                const std::string dash_title =
                    std::string(Meta::kModName) + " [" + ui.GetToggleHotkeyLabel() + ": Hide]###LoggingTrackerDashboard";
                if (ImGui::Begin(dash_title.c_str(), &open))
                {
                    const std::string src_label = GetSourceLabel();
                    ui.Render(m_store,
                              m_bridge_active.load(std::memory_order_acquire),
                              &icons,
                              current_ui_scale,
                              src_label.empty() ? nullptr : src_label.c_str());
                }
                ImGui::End();

                if (!open)
                {
                    close_requested = true;
                }
            }
            else if (mode == OverlayMode::FirstTimeSetup)
            {
                if (!ui.RenderFirstTimeSetup(current_ui_scale))
                {
                    close_requested = true;
                }
            }

            ImGui::Render();
            const float clear_col[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            ID3D11RenderTargetView* rtv_ptr = d3d.rtv.Get();
            d3d.context->OMSetRenderTargets(1, &rtv_ptr, nullptr);
            d3d.context->ClearRenderTargetView(rtv_ptr, clear_col);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            const HRESULT present_hr = d3d.swap_chain->Present(1, 0);
            icons.FlushPendingClear();

            if (present_hr == DXGI_ERROR_DEVICE_REMOVED || present_hr == DXGI_ERROR_DEVICE_RESET)
            {
                m_running.store(false);
                break;
            }

            // Perform Win32 window state changes outside the ImGui frame to avoid re-entrant WndProc IO mutations
            if (close_requested)
            {
                hide_overlay_to_game();
                continue;
            }

            // Reveal the overlay only after the current mode has been rendered and presented,
            // preventing a 1-frame flash of the previous mode's stale swapchain buffer.
            if (!is_window_shown)
            {
                const bool activate_overlay = (mode != OverlayMode::MiniHud) && game_or_overlay_focused;
                ShowWindow(hwnd, activate_overlay ? SW_SHOW : SW_SHOWNOACTIVATE);
                is_window_shown = true;
                if (activate_overlay)
                {
                    FocusWindowCrossThread(hwnd, game_hwnd);
                }
                else if (game_hwnd && GetForegroundWindow() == hwnd)
                {
                    SetForegroundWindow(game_hwnd);
                }
            }

            if (present_hr == DXGI_STATUS_OCCLUDED || FAILED(present_hr) || mode == OverlayMode::MiniHud)
            {
                // Throttle on occlusion/error or in click-through Mini HUD (15-20 FPS)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }

        icons.Clear();
        wnd_state.imgui_ctx = nullptr;
        ImGui::SetCurrentContext(imgui_ctx);
        ui.DestroyImPlotContext();
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(imgui_ctx);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        d3d.Shutdown();
        DestroyWindow(hwnd);
        UnregisterClassW(kOverlayClassName, hinst);
    }
} // namespace LoggingTracker
