#include "gamers_recorder/ui/main_window.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wtsapi32.h>
#endif

namespace gamers_recorder {

namespace {
constexpr uint32_t kWmTrayCallback = 0x8000 + 42;
constexpr uintptr_t kLiveTimerId = 101;
}  // namespace

#ifdef _WIN32
namespace {

std::wstring utf8_to_wide(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), len);
    return out;
}

std::string wide_to_utf8(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::optional<std::string> browse_folder_dialog(HWND owner, const wchar_t* title) {
    HRESULT hr_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* pfd = nullptr;
    std::optional<std::string> result;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pfd))) && pfd) {
        DWORD opts = 0;
        pfd->GetOptions(&opts);
        pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        if (title) pfd->SetTitle(title);
        if (SUCCEEDED(pfd->Show(owner))) {
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    result = wide_to_utf8(pszPath);
                    CoTaskMemFree(pszPath);
                }
                psi->Release();
            }
        }
        pfd->Release();
    }
    if (SUCCEEDED(hr_init)) CoUninitialize();
    return result;
}

std::optional<std::string> browse_exe_file_dialog(HWND owner) {
    wchar_t file_buf[MAX_PATH] = {0};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"应用程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"选择要独立配置的应用程序";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return std::nullopt;
}

std::wstring vk_to_key_name(uint32_t vk) {
    if (vk >= 'A' && vk <= 'Z') {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= '0' && vk <= '9') {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    switch (vk) {
        case VK_SPACE: return L"Space";
        case VK_RETURN: return L"Enter";
        case VK_TAB: return L"Tab";
        case VK_BACK: return L"Backspace";
        case VK_INSERT: return L"Insert";
        case VK_DELETE: return L"Delete";
        case VK_HOME: return L"Home";
        case VK_END: return L"End";
        case VK_PRIOR: return L"PageUp";
        case VK_NEXT: return L"PageDown";
        case VK_UP: return L"Up";
        case VK_DOWN: return L"Down";
        case VK_LEFT: return L"Left";
        case VK_RIGHT: return L"Right";
        case VK_OEM_3: return L"`";
        default: break;
    }
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t name[64] = {0};
    if (GetKeyNameTextW(static_cast<LONG>(scan << 16), name, 64) > 0) {
        return name;
    }
    return L"Key" + std::to_wstring(vk);
}

std::wstring format_mm_ss(int64_t ms) {
    int64_t total_sec = std::max<int64_t>(0, ms / 1000);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%02lld:%02lld", static_cast<long long>(total_sec / 60), static_cast<long long>(total_sec % 60));
    return buf;
}

std::wstring display_mode_w(RecordingMode m) {
    switch (m) {
        case RecordingMode::Off: return L"已关闭 (按需手动)";
        case RecordingMode::Background: return L"后台循环录制";
        case RecordingMode::Manual: return L"手动录制模式";
    }
    return L"已关闭";
}

std::wstring display_mode_short_w(RecordingMode m) {
    switch (m) {
        case RecordingMode::Off: return L"不录制";
        case RecordingMode::Background: return L"后台录制";
        case RecordingMode::Manual: return L"手动录制";
    }
    return L"不录制";
}

std::wstring display_target_w(CaptureTargetType t) {
    switch (t) {
        case CaptureTargetType::EntireMonitor: return L"整个显示器";
        case CaptureTargetType::SpecificMonitor: return L"指定显示器";
        case CaptureTargetType::MultiMonitorCombined: return L"多显示器组合";
        case CaptureTargetType::SpecificWindow: return L"指定应用程序窗口";
        case CaptureTargetType::MouseSelectedWindow: return L"鼠标选择窗口";
        case CaptureTargetType::ScreenRegion: return L"指定屏幕区域";
        case CaptureTargetType::ActiveWindowFollow: return L"当前活动窗口跟随";
        case CaptureTargetType::FullscreenGame: return L"全屏游戏独占";
    }
    return L"整个显示器";
}

std::wstring display_res_w(ResolutionPreset r) {
    switch (r) {
        case ResolutionPreset::P720: return L"720p";
        case ResolutionPreset::P1080: return L"1080p";
        case ResolutionPreset::P1440: return L"1440p";
        case ResolutionPreset::P2160_4K: return L"4K";
        case ResolutionPreset::Original: return L"原始分辨率";
    }
    return L"1080p";
}

std::wstring display_backend_w(HardwareEncoderBackend b) {
    switch (b) {
        case HardwareEncoderBackend::Auto: return L"自动检测硬件";
        case HardwareEncoderBackend::NVENC: return L"NVIDIA NVENC";
        case HardwareEncoderBackend::AMF: return L"AMD AMF";
        case HardwareEncoderBackend::OneVPL: return L"Intel oneVPL";
        case HardwareEncoderBackend::MediaFoundationHW: return L"MediaFoundation HW";
        case HardwareEncoderBackend::SoftwareFallback: return L"CPU 软件回退";
    }
    return L"自动检测硬件";
}

std::wstring display_quality_w(QualityPreset q, uint32_t kbps) {
    std::wstring qname = L"高";
    if (q == QualityPreset::Low) qname = L"低";
    else if (q == QualityPreset::Medium) qname = L"标准";
    else if (q == QualityPreset::Custom) qname = (kbps >= 45000 ? L"极致" : L"超清");
    return qname + L" · " + std::to_wstring(kbps / 1000) + L" Mbps";
}

std::wstring display_hotkey_action_w(HotkeyAction a) {
    switch (a) {
        case HotkeyAction::ToggleManualRecording: return L"开始 / 停止手动录制";
        case HotkeyAction::AddTimelineMarker: return L"添加时间轴标记";
        case HotkeyAction::SaveLast30Seconds: return L"保存最近 30 秒";
        case HotkeyAction::SaveLast5Minutes: return L"保存最近 5 分钟";
        case HotkeyAction::ToggleFloatingHud: return L"唤起 / 隐藏悬浮覆盖层";
        case HotkeyAction::TogglePauseResume: return L"暂停 / 恢复录制";
        case HotkeyAction::TakeScreenshot: return L"屏幕截图";
    }
    return L"快捷键";
}

void fill_solid_rect(HDC hdc, int x, int y, int w, int h, COLORREF color) {
    RECT rc{x, y, x + w, y + h};
    HBRUSH br = CreateSolidBrush(color);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

void draw_round_box(HDC hdc, int x, int y, int w, int h, int radius, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ old_br = SelectObject(hdc, br);
    HGDIOBJ old_pen = SelectObject(hdc, pen);
    RoundRect(hdc, x, y, x + w, y + h, radius, radius);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    DeleteObject(pen);
}

void draw_white_projector_badge(HDC hdc, int x, int y, int size) {
    draw_round_box(hdc, x, y, size, size, size / 3, RGB(255, 255, 255), RGB(224, 228, 236));
    HFONT f = CreateFontW(-(size * 68 / 100), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Emoji");
    HGDIOBJ old = SelectObject(hdc, f);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(24, 24, 27));
    RECT rc{x, y, x + size, y + size};
    DrawTextW(hdc, L"📽️", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, old);
    DeleteObject(f);
}

void draw_ios_switch(HDC hdc, int x, int y, int w, int h, bool on, bool hovered) {
    COLORREF track = on ? (hovered ? RGB(64, 224, 104) : RGB(48, 209, 88))
                        : (hovered ? RGB(58, 58, 70) : RGB(44, 44, 54));
    draw_round_box(hdc, x, y, w, h, h, track, track);
    int pad = 3;
    int thumb_d = h - pad * 2;
    int tx = on ? (x + w - pad - thumb_d) : (x + pad);
    int ty = y + pad;
    HBRUSH tbr = CreateSolidBrush(RGB(255, 255, 255));
    HPEN tpen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HGDIOBJ old_br = SelectObject(hdc, tbr);
    HGDIOBJ old_pen = SelectObject(hdc, tpen);
    Ellipse(hdc, tx, ty, tx + thumb_d, ty + thumb_d);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(tbr);
    DeleteObject(tpen);
}

void draw_text_w(HDC hdc, const std::wstring& text, int x, int y, int w, int h, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    RECT rc{x, y, x + w, y + h};
    SetTextColor(hdc, color);
    DrawTextW(hdc, text.c_str(), -1, &rc, flags | DT_NOPREFIX | DT_END_ELLIPSIS);
}

LRESULT CALLBACK MainWindowWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = 1120;
            mmi->ptMinTrackSize.y = 740;
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (self && hdc) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                int w = std::max<int>(1, rc.right - rc.left);
                int h = std::max<int>(1, rc.bottom - rc.top);
                HDC memDC = CreateCompatibleDC(hdc);
                HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
                self->on_paint_hdc(memDC, w, h);
                BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                SelectObject(memDC, oldBmp);
                DeleteObject(memBmp);
                DeleteDC(memDC);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            if (self) {
                SetCapture(hwnd);
                self->on_mouse_down(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), false);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_RBUTTONDOWN: {
            if (self) {
                self->on_mouse_down(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (self) {
                bool left_down = (wParam & MK_LBUTTON) != 0;
                self->on_mouse_move(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), left_down);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            ReleaseCapture();
            if (self) {
                self->on_mouse_up();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (self && self->on_key_down(static_cast<uint32_t>(wParam))) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_TIMER: {
            if (self && wParam == kLiveTimerId) {
                self->on_timer();
                if (self->is_visible()) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_HOTKEY: {
            if (self) {
                self->on_hotkey(static_cast<int>(wParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case kWmTrayCallback: {
            if (self) {
                self->on_tray_notification(static_cast<uint32_t>(lParam));
            }
            return 0;
        }
        case WM_WTSSESSION_CHANGE: {
            if (self) {
                self->on_session_change(static_cast<uint32_t>(wParam));
            }
            return 0;
        }
        case WM_CLOSE: {
            if (self && self->handle_close_request()) {
                return 0;
            }
            PostQuitMessage(0);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, kLiveTimerId);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

}  // namespace
#endif

MainWindow::MainWindow(
    ConfigManager& config_mgr,
    MediaDatabase& db,
    RingBufferManager& ring_buffer,
    TimelineController& timeline,
    ClipEditor& clip_editor,
    ShareManager& share_mgr)
    : config_mgr_(config_mgr),
      db_(db),
      ring_buffer_(ring_buffer),
      timeline_(timeline),
      clip_editor_(clip_editor),
      share_mgr_(share_mgr) {}

MainWindow::~MainWindow() {
    destroy();
}

void MainWindow::set_auxiliary_controllers(
    ScreenshotManager* screenshots,
    IpcEventServer* ipc_server,
    FloatingHudWindow* hud,
    TrayController* tray) {
    screenshots_ = screenshots;
    ipc_server_ = ipc_server;
    hud_ = hud;
    tray_ = tray;
}

void MainWindow::set_host_callbacks(HostCallbacks callbacks) {
    callbacks_ = std::move(callbacks);
}

void MainWindow::set_status_banner(const std::string& message) {
    status_banner_ = message;
    render();
}

bool MainWindow::create(bool start_minimized_to_tray) {
#ifdef _WIN32
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    HICON icon_big = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    HICON icon_small = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!icon_big) icon_big = LoadIconA(nullptr, IDI_APPLICATION);
    if (!icon_small) icon_small = icon_big;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWindowWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"GamersRecorderMainWindowClass";
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hIcon = icon_big;
    wc.hIconSm = icon_small;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        L"GamersRecorderMainWindowClass",
        L"Gamers Recorder",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1260,
        790,
        nullptr,
        nullptr,
        hInst,
        this);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_big));
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_small));

        BOOL use_dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &use_dark, sizeof(use_dark));
        DWORD corner_pref = 2 /*DWMWCP_ROUND*/;
        DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner_pref, sizeof(corner_pref));

        SetTimer(hwnd, kLiveTimerId, 200, nullptr);
        if (!start_minimized_to_tray) {
            ShowWindow(hwnd, SW_SHOW);
            UpdateWindow(hwnd);
            visible_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
#else
    visible_ = !start_minimized_to_tray;
#endif
    return true;
}

void MainWindow::destroy() {
#ifdef _WIN32
    if (hwnd_ != 0) {
        KillTimer(reinterpret_cast<HWND>(hwnd_), kLiveTimerId);
        DestroyWindow(reinterpret_cast<HWND>(hwnd_));
        hwnd_ = 0;
    }
#endif
    visible_ = false;
}

bool MainWindow::handle_close_request() {
    if (config_mgr_.get_config().minimize_to_tray_on_close) {
        hide_to_tray();
        if (tray_) {
            tray_->show_balloon_notification("Gamers Recorder", "已最小化到系统托盘。", false);
        }
        return true;
    }
    destroy();
    return false;
}

void MainWindow::show_and_Switch_tab(MainViewTab tab) {
    active_tab_ = tab;
    visible_ = true;
    close_dropdown();
    capturing_hotkey_.reset();
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_RESTORE);
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_SHOW);
        SetForegroundWindow(reinterpret_cast<HWND>(hwnd_));
        InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
    }
#endif
}

void MainWindow::hide_to_tray() {
    visible_ = false;
    close_dropdown();
    capturing_hotkey_.reset();
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_HIDE);
    }
#endif
}

void MainWindow::on_timer() {
    ++pulse_tick_;
    if (callbacks_.on_timer_tick) {
        callbacks_.on_timer_tick();
    }
    if (timeline_.is_playing()) {
        int64_t step = static_cast<int64_t>(200.0 * timeline_.playback_rate());
        timeline_.seek(timeline_.playhead_ms() + step);
    }
}

void MainWindow::on_hotkey(int hotkey_id) {
    if (callbacks_.on_hotkey_id) {
        callbacks_.on_hotkey_id(hotkey_id);
    }
}

void MainWindow::on_tray_notification(uint32_t lparam_msg) {
#ifdef _WIN32
    if (lparam_msg == WM_LBUTTONUP || lparam_msg == WM_LBUTTONDBLCLK) {
        show_and_Switch_tab(active_tab_);
    } else if (lparam_msg == WM_RBUTTONUP || lparam_msg == WM_CONTEXTMENU) {
        if (tray_) {
            POINT pt{};
            GetCursorPos(&pt);
            tray_->show_context_menu(pt.x, pt.y);
        }
    }
#else
    (void)lparam_msg;
#endif
}

void MainWindow::on_session_change(uint32_t state_code) {
#ifdef _WIN32
    if (state_code == WTS_SESSION_LOCK && callbacks_.on_session_lock) {
        callbacks_.on_session_lock(true);
    } else if (state_code == WTS_SESSION_UNLOCK && callbacks_.on_session_lock) {
        callbacks_.on_session_lock(false);
    }
#else
    (void)state_code;
#endif
}

void MainWindow::seek_timeline_from_x(int32_t x) {
    auto snap = timeline_.get_snapshot();
    int64_t min_t = snap.earliest_playable_ms;
    int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
    int64_t span = std::max<int64_t>(1, max_t - min_t);
    double ratio = std::clamp(
        static_cast<double>(x - timeline_scrub_rect_.x) / static_cast<double>(std::max(1, timeline_scrub_rect_.width)),
        0.0,
        1.0);
    timeline_.seek(min_t + static_cast<int64_t>(ratio * span));
}

void MainWindow::close_dropdown() {
    dropdown_open_ = false;
    dropdown_options_.clear();
}

void MainWindow::open_dropdown(UiControlId owner_id, int64_t item_id, const UiClickableButton& anchor, std::vector<DropdownOption> options) {
    if (dropdown_open_ && dropdown_owner_id_ == owner_id && dropdown_item_id_ == item_id) {
        close_dropdown();
        return;
    }
    dropdown_owner_id_ = owner_id;
    dropdown_item_id_ = item_id;
    int32_t row_h = 34;
    int32_t pad = 6;
    int32_t menu_w = std::max<int32_t>(anchor.w, 210);
    int32_t menu_h = static_cast<int32_t>(options.size()) * row_h + pad * 2;

    int32_t menu_x = anchor.x + anchor.w - menu_w;
    int32_t menu_y = anchor.y + anchor.h + 6;
#ifdef _WIN32
    if (hwnd_ != 0) {
        RECT crc{};
        GetClientRect(reinterpret_cast<HWND>(hwnd_), &crc);
        if (menu_y + menu_h > static_cast<int32_t>(crc.bottom) - 16) {
            menu_y = std::max<int32_t>(16, anchor.y - menu_h - 6);
        }
        menu_x = std::clamp<int32_t>(menu_x, 16, std::max<int32_t>(16, static_cast<int32_t>(crc.right) - menu_w - 16));
    }
#endif
    dropdown_rect_ = ScreenRect{menu_x, menu_y, menu_w, menu_h};
    for (size_t i = 0; i < options.size(); ++i) {
        options[i].x = menu_x + pad;
        options[i].y = menu_y + pad + static_cast<int32_t>(i) * row_h;
        options[i].w = menu_w - pad * 2;
        options[i].h = row_h;
    }
    dropdown_options_ = std::move(options);
    dropdown_open_ = true;
}

void MainWindow::apply_dropdown_selection(UiControlId owner_id, int64_t item_id, int32_t value) {
    auto cfg = config_mgr_.get_config();
    bool apply_host = false;

    switch (owner_id) {
        case UiControlId::EdSpeedDropdown:
            timeline_.set_playback_rate(static_cast<double>(value) / 100.0);
            break;
        case UiControlId::SetDropRecordingMode:
            cfg.recording_mode = static_cast<RecordingMode>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            apply_host = true;
            break;
        case UiControlId::SetDropBufferDuration:
            cfg.buffer_duration_sec = static_cast<uint32_t>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        case UiControlId::SetDropBufferSize:
            cfg.max_cache_bytes = static_cast<uint64_t>(value) * 1024ULL * 1024 * 1024;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        case UiControlId::SetDropLowDiskThreshold:
            cfg.low_disk_space_threshold_bytes = static_cast<uint64_t>(value) * 1024ULL * 1024 * 1024;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        case UiControlId::SetDropScreenshotFormat:
            cfg.screenshot_format = static_cast<ImageFormat>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropCaptureTarget:
            cfg.capture_target.type = static_cast<CaptureTargetType>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropResolution:
            cfg.resolution = static_cast<ResolutionPreset>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropFrameRate:
            cfg.frame_rate = static_cast<FrameRatePreset>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropVideoCodec:
            cfg.video_codec = static_cast<VideoCodec>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropEncoderBackend:
            cfg.encoder_backend = static_cast<HardwareEncoderBackend>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropQualityBitrate: {
            if (value == 8000) { cfg.quality = QualityPreset::Low; cfg.video_bitrate_kbps = 8000; }
            else if (value == 14000) { cfg.quality = QualityPreset::Medium; cfg.video_bitrate_kbps = 14000; }
            else if (value == 20000) { cfg.quality = QualityPreset::High; cfg.video_bitrate_kbps = 20000; }
            else if (value == 35000) { cfg.quality = QualityPreset::Custom; cfg.video_bitrate_kbps = 35000; }
            else { cfg.quality = QualityPreset::Custom; cfg.video_bitrate_kbps = 50000; }
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetDropGameAudioOnly:
            cfg.audio.game_audio_only = (value != 0);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropSystemVolume:
            cfg.audio.system_output.volume = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropMicVolume:
            cfg.audio.microphone_input.volume = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropAudioSampleRate:
            cfg.audio.sample_rate_hz = static_cast<uint32_t>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropAudioBitrate:
            cfg.audio.bitrate_kbps = static_cast<uint32_t>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropOverlayStyle:
            cfg.hud.full_screen_dim_overlay = (value != 0);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->set_full_screen_overlay(value != 0);
            break;
        case UiControlId::SetDropBackdropDim:
            cfg.hud.backdrop_dim_opacity = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_ && hud_->is_visible()) hud_->show();
            break;
        case UiControlId::SetDropHudOpacity:
            cfg.hud.opacity = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->set_opacity(cfg.hud.opacity);
            break;
        case UiControlId::SetCycleAppProfileModeBase: {
            int64_t idx = 0;
            for (auto& [key, prof] : cfg.app_profiles) {
                if (idx == item_id) {
                    prof.mode = static_cast<RecordingMode>(value);
                    config_mgr_.set_app_profile(prof);
                    config_mgr_.save();
                    break;
                }
                ++idx;
            }
            break;
        }
        default:
            break;
    }

    close_dropdown();
    if (apply_host && callbacks_.on_apply_config) {
        callbacks_.on_apply_config();
    }
    status_banner_ = "设置已更新";
}

bool MainWindow::on_key_down(uint32_t vk_code) {
#ifdef _WIN32
    if (capturing_hotkey_.has_value()) {
        if (vk_code == VK_ESCAPE) {
            capturing_hotkey_.reset();
            status_banner_ = "已取消快捷键修改";
            return true;
        }
        // Ignore lone modifier keys
        if (vk_code == VK_CONTROL || vk_code == VK_LCONTROL || vk_code == VK_RCONTROL ||
            vk_code == VK_SHIFT || vk_code == VK_LSHIFT || vk_code == VK_RSHIFT ||
            vk_code == VK_MENU || vk_code == VK_LMENU || vk_code == VK_RMENU ||
            vk_code == VK_LWIN || vk_code == VK_RWIN) {
            return true;
        }

        HotkeyCombo combo;
        combo.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        combo.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        combo.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        combo.win = false;
        combo.vk_code = vk_code;
        combo.key_name = wide_to_utf8(vk_to_key_name(vk_code));

        config_mgr_.bind_hotkey(*capturing_hotkey_, combo, false);
        config_mgr_.save();
        capturing_hotkey_.reset();
        if (callbacks_.on_apply_config) callbacks_.on_apply_config();

        auto conflicts = config_mgr_.detect_hotkey_conflicts();
        status_banner_ = conflicts.empty() ? ("已绑定 " + combo.to_display_string()) : "存在快捷键冲突";
        return true;
    }

    if (vk_code == VK_ESCAPE && dropdown_open_) {
        close_dropdown();
        return true;
    }
#else
    (void)vk_code;
#endif
    return false;
}

void MainWindow::on_mouse_down(int32_t x, int32_t y, bool right_button) {
    // Handle floating dropdown click first
    if (dropdown_open_) {
        if (!right_button &&
            x >= dropdown_rect_.x && x <= dropdown_rect_.x + dropdown_rect_.width &&
            y >= dropdown_rect_.y && y <= dropdown_rect_.y + dropdown_rect_.height) {
            for (const auto& opt : dropdown_options_) {
                if (x >= opt.x && x <= opt.x + opt.w && y >= opt.y && y <= opt.y + opt.h) {
                    apply_dropdown_selection(dropdown_owner_id_, dropdown_item_id_, opt.value);
                    return;
                }
            }
            return;
        }
        close_dropdown();
        return;
    }

    if (capturing_hotkey_.has_value()) {
        capturing_hotkey_.reset();
    }

    if (active_tab_ == MainViewTab::ClipEditor && !share_modal_open_ &&
        x >= timeline_scrub_rect_.x && x <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
        y >= timeline_scrub_rect_.y && y <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
        seek_timeline_from_x(x);
        if (right_button) {
            int64_t mid = timeline_.add_user_marker(timeline_.playhead_ms(), "时间轴标记", "");
            if (mid > 0) status_banner_ = "已添加标记";
        } else {
            scrubbing_timeline_ = true;
        }
        return;
    }

    if (right_button) return;

    for (const auto& btn : buttons_) {
        if (x >= btn.x && x <= btn.x + btn.w && y >= btn.y && y <= btn.y + btn.h) {
            execute_control(btn.id, btn.item_id, &btn);
            return;
        }
    }
}

void MainWindow::on_mouse_move(int32_t x, int32_t y, bool left_button_held) {
    hover_x_ = x;
    hover_y_ = y;
    if (scrubbing_timeline_ && left_button_held) {
        seek_timeline_from_x(x);
    }
}

void MainWindow::on_mouse_up() {
    scrubbing_timeline_ = false;
}

void MainWindow::execute_control(UiControlId id, int64_t item_id, const UiClickableButton* anchor) {
    auto cfg = config_mgr_.get_config();
    auto ensure_anchor = [&]() -> UiClickableButton {
        return anchor ? *anchor : UiClickableButton{500, 200, 180, 32, id, item_id, L""};
    };

    switch (id) {
        case UiControlId::TabLibrary:
            active_tab_ = MainViewTab::Library;
            share_modal_open_ = false;
            break;
        case UiControlId::TabClipEditor:
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::TabSettings:
            active_tab_ = MainViewTab::Settings;
            share_modal_open_ = false;
            break;

        // Top Actions
        case UiControlId::TopToggleManualRec:
            if (callbacks_.toggle_manual_recording) callbacks_.toggle_manual_recording();
            break;
        case UiControlId::TopPauseResume:
            if (callbacks_.toggle_pause_resume) callbacks_.toggle_pause_resume();
            break;
        case UiControlId::TopAddMarker: {
            int64_t mid = timeline_.add_user_marker(0, "高光标记", "");
            status_banner_ = (mid > 0) ? "已添加标记" : "";
            break;
        }
        case UiControlId::TopSave30s: {
            int64_t cid = clip_editor_.save_recent_seconds(30, "高光片段");
            if (cid > 0) status_banner_ = "已保存最近 30 秒";
            break;
        }
        case UiControlId::TopTakeScreenshot:
            if (callbacks_.take_screenshot) callbacks_.take_screenshot();
            status_banner_ = "已保存截图";
            break;
        case UiControlId::TopToggleHud:
            if (callbacks_.toggle_floating_hud) callbacks_.toggle_floating_hud();
            break;

        // Library controls
        case UiControlId::LibFilterAll: library_filter_mode_ = 0; break;
        case UiControlId::LibFilterSessions: library_filter_mode_ = 1; break;
        case UiControlId::LibFilterClips: library_filter_mode_ = 2; break;
        case UiControlId::LibFilterScreenshots: library_filter_mode_ = 3; break;
        case UiControlId::LibCleanupCache:
            ring_buffer_.enforce_limits();
            status_banner_ = "缓存已整理";
            break;
        case UiControlId::LibOpenFolder:
        case UiControlId::SetOpenMediaDir: {
            auto dir = cfg.media_library_dir;
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
#ifdef _WIN32
            ShellExecuteW(nullptr, L"open", utf8_to_wide(dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
            break;
        }
        case UiControlId::LibOpenSessionBase:
            timeline_.set_active_session(item_id);
            clip_editor_.begin_clip_at_playhead();
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::LibQuickClipSessionBase: {
            timeline_.set_active_session(item_id);
            int64_t cid = clip_editor_.save_recent_seconds(30, "高光片段");
            if (cid > 0) status_banner_ = "已保存 30 秒片段";
            break;
        }
        case UiControlId::LibEditClipBase:
            clip_editor_.open_saved_clip(item_id);
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::LibExportClipBase: {
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(cfg.media_library_dir) / "exports" /
                               ("clip_" + std::to_string(item_id) + ".mp4");
            opts.keep_original_quality = true;
            auto res = clip_editor_.export_clip_to_mp4(item_id, opts);
            if (res.success) {
                status_banner_ = "已导出 MP4";
#ifdef _WIN32
                std::wstring param = L"/select,\"" + utf8_to_wide(res.output_path.string()) + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
#endif
            }
            break;
        }
        case UiControlId::LibShareClipBase:
            shared_clip_id_ = item_id;
            active_lan_share_ = share_mgr_.create_lan_share(item_id);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(item_id, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::LibCopyClipBase: {
            auto c = db_.get_clip(item_id);
            if (c.has_value()) {
                std::string path = c->exported_mp4_path.empty()
                                       ? (cfg.media_library_dir + "/exports/clip_" + std::to_string(item_id) + ".mp4")
                                       : c->exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(path);
                status_banner_ = "已复制到剪贴板";
            }
            break;
        }
        case UiControlId::LibDeleteClipBase:
            clip_editor_.delete_clip(item_id);
            status_banner_ = "已删除片段";
            break;
        case UiControlId::LibCopyShotBase: {
            for (const auto& s : db_.query_screenshots()) {
                if (s.id == item_id) {
                    clip_editor_.copy_screenshot_to_clipboard(s.file_path);
                    status_banner_ = "已复制截图";
                    break;
                }
            }
            break;
        }
        case UiControlId::LibDeleteShotBase:
            db_.delete_screenshot(item_id, true);
            status_banner_ = "已删除截图";
            break;

        // Clip Editor controls
        case UiControlId::EdPrevEvent: {
            auto ev = timeline_.jump_to_prev_event();
            if (ev.has_value()) status_banner_ = ev->name;
            break;
        }
        case UiControlId::EdRewind5s:
            timeline_.rewind(5000);
            break;
        case UiControlId::EdStepBack:
            timeline_.step_frames(-1);
            break;
        case UiControlId::EdPlayPause:
            timeline_.toggle_play_pause();
            break;
        case UiControlId::EdStepForward:
            timeline_.step_frames(1);
            break;
        case UiControlId::EdFastForward5s:
            timeline_.fast_forward(5000);
            break;
        case UiControlId::EdNextEvent: {
            auto ev = timeline_.jump_to_next_event();
            if (ev.has_value()) status_banner_ = ev->name;
            break;
        }
        case UiControlId::EdSpeedDropdown: {
            int cur = static_cast<int>(timeline_.playback_rate() * 100.0 + 0.5);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"0.5x 慢放", cur == 50},
                {100, L"1.0x 原速", cur == 100},
                {150, L"1.5x 倍速", cur == 150},
                {200, L"2.0x 倍速", cur == 200},
                {400, L"4.0x 快进", cur == 400}
            });
            break;
        }
        case UiControlId::EdEmitDemoSdkEvent:
            if (ipc_server_) {
                ipc_server_->process_incoming_json_payload(
                    R"json({"name":"五杀高光","description":"SDK 事件","icon":"trophy","color":"#FFD60A","game_state":"InGame","game_mode":"Ranked"})json");
                status_banner_ = "已记录高光事件";
            }
            break;
        case UiControlId::EdBeginClipDraft:
            clip_editor_.begin_clip_at_playhead();
            break;
        case UiControlId::EdSetClipStart:
            clip_editor_.set_clip_start(timeline_.playhead_ms());
            break;
        case UiControlId::EdSetClipEnd:
            clip_editor_.set_clip_end(timeline_.playhead_ms());
            break;
        case UiControlId::EdSaveClipInstant: {
            if (clip_editor_.draft_end_ms() <= clip_editor_.draft_start_ms()) {
                clip_editor_.begin_clip_at_playhead();
            }
            int64_t cid = clip_editor_.save_draft_clip("高光片段 " + std::to_string(current_unix_ms() % 1000), "");
            if (cid > 0) status_banner_ = "已保存片段";
            break;
        }
        case UiControlId::EdExportMp4: {
            auto clips = db_.query_clips();
            int64_t target_cid = clips.empty() ? clip_editor_.save_recent_seconds(30, "高光片段") : clips.front().id;
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(cfg.media_library_dir) / "exports" /
                               ("clip_" + std::to_string(target_cid) + ".mp4");
            opts.keep_original_quality = true;
            auto res = clip_editor_.export_clip_to_mp4(target_cid, opts);
            if (res.success) {
                status_banner_ = "已导出 MP4";
#ifdef _WIN32
                std::wstring param = L"/select,\"" + utf8_to_wide(res.output_path.string()) + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
#endif
            }
            break;
        }
        case UiControlId::EdCopyVideoFile: {
            auto clips = db_.query_clips();
            if (!clips.empty()) {
                std::string p = clips.front().exported_mp4_path.empty()
                                    ? (cfg.media_library_dir + "/exports/clip_" + std::to_string(clips.front().id) + ".mp4")
                                    : clips.front().exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(p);
                status_banner_ = "已复制视频文件";
            }
            break;
        }
        case UiControlId::EdOpenShareModal: {
            auto clips = db_.query_clips();
            int64_t target_cid = clips.empty() ? clip_editor_.save_recent_seconds(30, "高光片段") : clips.front().id;
            shared_clip_id_ = target_cid;
            active_lan_share_ = share_mgr_.create_lan_share(target_cid);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(target_cid, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            break;
        }
        case UiControlId::EdCopyLanUrl:
            clip_editor_.copy_share_link_to_clipboard(active_lan_share_.url);
            status_banner_ = "已复制局域网链接";
            break;
        case UiControlId::EdCopyCloudUrl:
            clip_editor_.copy_share_link_to_clipboard(active_cloud_share_.url);
            status_banner_ = "已复制云端链接";
            break;
        case UiControlId::EdRevokeShare:
            share_mgr_.revoke_share(active_cloud_share_.token);
            active_cloud_share_.revoked = true;
            status_banner_ = "链接已撤销";
            break;
        case UiControlId::EdCloseShareModal:
            share_modal_open_ = false;
            break;

        // Settings Sub-Tabs
        case UiControlId::SetSubGeneralStorage: settings_sub_tab_ = SettingsSubTab::GeneralStorage; break;
        case UiControlId::SetSubVideoCapture: settings_sub_tab_ = SettingsSubTab::VideoCapture; break;
        case UiControlId::SetSubAudio: settings_sub_tab_ = SettingsSubTab::Audio; break;
        case UiControlId::SetSubOverlay: settings_sub_tab_ = SettingsSubTab::Overlay; break;
        case UiControlId::SetSubShortcuts: settings_sub_tab_ = SettingsSubTab::Shortcuts; break;
        case UiControlId::SetSubAppProfiles: settings_sub_tab_ = SettingsSubTab::AppProfiles; break;

        // General & Storage
        case UiControlId::SetDropRecordingMode:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(RecordingMode::Off), L"已关闭 (按需手动)", cfg.recording_mode == RecordingMode::Off},
                {static_cast<int32_t>(RecordingMode::Background), L"后台循环录制", cfg.recording_mode == RecordingMode::Background},
                {static_cast<int32_t>(RecordingMode::Manual), L"手动录制模式", cfg.recording_mode == RecordingMode::Manual}
            });
            break;
        case UiControlId::SetBrowseMediaDir: {
#ifdef _WIN32
            if (auto chosen = browse_folder_dialog(reinterpret_cast<HWND>(hwnd_), L"选择录像与循环缓存保存目录")) {
                cfg.media_library_dir = *chosen;
                std::error_code ec;
                std::filesystem::create_directories(cfg.media_library_dir, ec);
                config_mgr_.update_config(cfg);
                config_mgr_.save();
                ring_buffer_.set_storage_root(cfg.media_library_dir);
                if (callbacks_.on_apply_config) callbacks_.on_apply_config();
                status_banner_ = "已更新缓存目录";
            }
#endif
            break;
        }
        case UiControlId::SetBrowseScreenshotDir: {
#ifdef _WIN32
            if (auto chosen = browse_folder_dialog(reinterpret_cast<HWND>(hwnd_), L"选择截图保存目录")) {
                cfg.screenshot_dir = *chosen;
                std::error_code ec;
                std::filesystem::create_directories(cfg.screenshot_dir, ec);
                config_mgr_.update_config(cfg);
                config_mgr_.save();
                if (screenshots_) screenshots_->set_default_directory(cfg.screenshot_dir);
                if (callbacks_.on_apply_config) callbacks_.on_apply_config();
                status_banner_ = "已更新截图目录";
            }
#endif
            break;
        }
        case UiControlId::SetDropBufferDuration:
            open_dropdown(id, 0, ensure_anchor(), {
                {300, L"5 分钟", cfg.buffer_duration_sec == 300},
                {900, L"15 分钟", cfg.buffer_duration_sec == 900},
                {1800, L"30 分钟", cfg.buffer_duration_sec == 1800},
                {3600, L"60 分钟", cfg.buffer_duration_sec == 3600},
                {7200, L"120 分钟", cfg.buffer_duration_sec == 7200}
            });
            break;
        case UiControlId::SetDropBufferSize: {
            int cur_gb = static_cast<int>(cfg.max_cache_bytes / (1024ULL * 1024 * 1024));
            open_dropdown(id, 0, ensure_anchor(), {
                {5, L"5 GB", cur_gb == 5},
                {10, L"10 GB", cur_gb == 10},
                {25, L"25 GB", cur_gb == 25},
                {50, L"50 GB", cur_gb == 50},
                {100, L"100 GB", cur_gb == 100}
            });
            break;
        }
        case UiControlId::SetDropLowDiskThreshold: {
            int cur_gb = static_cast<int>(cfg.low_disk_space_threshold_bytes / (1024ULL * 1024 * 1024));
            open_dropdown(id, 0, ensure_anchor(), {
                {1, L"1 GB", cur_gb == 1},
                {2, L"2 GB", cur_gb == 2},
                {5, L"5 GB", cur_gb == 5},
                {10, L"10 GB", cur_gb == 10}
            });
            break;
        }
        case UiControlId::SetDropScreenshotFormat:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(ImageFormat::PNG), L"PNG 无损", cfg.screenshot_format == ImageFormat::PNG},
                {static_cast<int32_t>(ImageFormat::JPEG), L"JPEG 高画质", cfg.screenshot_format == ImageFormat::JPEG}
            });
            break;
        case UiControlId::SetToggleAutostart:
            cfg.start_with_windows = !cfg.start_with_windows;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            TrayController::set_windows_autostart(cfg.start_with_windows);
            break;
        case UiControlId::SetToggleMinimizeToTray:
            cfg.minimize_to_tray_on_close = !cfg.minimize_to_tray_on_close;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetTogglePauseOnLock:
            cfg.pause_on_lock_screen = !cfg.pause_on_lock_screen;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;

        // Video & Capture
        case UiControlId::SetDropCaptureTarget:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(CaptureTargetType::EntireMonitor), L"整个显示器", cfg.capture_target.type == CaptureTargetType::EntireMonitor},
                {static_cast<int32_t>(CaptureTargetType::SpecificMonitor), L"指定显示器", cfg.capture_target.type == CaptureTargetType::SpecificMonitor},
                {static_cast<int32_t>(CaptureTargetType::MultiMonitorCombined), L"多显示器组合", cfg.capture_target.type == CaptureTargetType::MultiMonitorCombined},
                {static_cast<int32_t>(CaptureTargetType::SpecificWindow), L"指定应用程序窗口", cfg.capture_target.type == CaptureTargetType::SpecificWindow},
                {static_cast<int32_t>(CaptureTargetType::MouseSelectedWindow), L"鼠标选择窗口", cfg.capture_target.type == CaptureTargetType::MouseSelectedWindow},
                {static_cast<int32_t>(CaptureTargetType::ScreenRegion), L"指定屏幕区域", cfg.capture_target.type == CaptureTargetType::ScreenRegion},
                {static_cast<int32_t>(CaptureTargetType::ActiveWindowFollow), L"当前活动窗口跟随", cfg.capture_target.type == CaptureTargetType::ActiveWindowFollow},
                {static_cast<int32_t>(CaptureTargetType::FullscreenGame), L"全屏游戏独占", cfg.capture_target.type == CaptureTargetType::FullscreenGame}
            });
            break;
        case UiControlId::SetDropResolution:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(ResolutionPreset::P720), L"720p (1280×720)", cfg.resolution == ResolutionPreset::P720},
                {static_cast<int32_t>(ResolutionPreset::P1080), L"1080p (1920×1080)", cfg.resolution == ResolutionPreset::P1080},
                {static_cast<int32_t>(ResolutionPreset::P1440), L"1440p (2560×1440)", cfg.resolution == ResolutionPreset::P1440},
                {static_cast<int32_t>(ResolutionPreset::P2160_4K), L"4K (3840×2160)", cfg.resolution == ResolutionPreset::P2160_4K},
                {static_cast<int32_t>(ResolutionPreset::Original), L"原始分辨率", cfg.resolution == ResolutionPreset::Original}
            });
            break;
        case UiControlId::SetDropFrameRate:
            open_dropdown(id, 0, ensure_anchor(), {
                {30, L"30 FPS", cfg.frame_rate == FrameRatePreset::FPS30},
                {60, L"60 FPS", cfg.frame_rate == FrameRatePreset::FPS60},
                {120, L"120 FPS", cfg.frame_rate == FrameRatePreset::FPS120}
            });
            break;
        case UiControlId::SetDropVideoCodec:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(VideoCodec::H264), L"H.264 (AVC)", cfg.video_codec == VideoCodec::H264},
                {static_cast<int32_t>(VideoCodec::HEVC), L"H.265 (HEVC)", cfg.video_codec == VideoCodec::HEVC},
                {static_cast<int32_t>(VideoCodec::AV1), L"AV1 (硬件)", cfg.video_codec == VideoCodec::AV1}
            });
            break;
        case UiControlId::SetDropEncoderBackend:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(HardwareEncoderBackend::Auto), L"自动检测硬件", cfg.encoder_backend == HardwareEncoderBackend::Auto},
                {static_cast<int32_t>(HardwareEncoderBackend::NVENC), L"NVIDIA NVENC", cfg.encoder_backend == HardwareEncoderBackend::NVENC},
                {static_cast<int32_t>(HardwareEncoderBackend::AMF), L"AMD AMF", cfg.encoder_backend == HardwareEncoderBackend::AMF},
                {static_cast<int32_t>(HardwareEncoderBackend::OneVPL), L"Intel oneVPL", cfg.encoder_backend == HardwareEncoderBackend::OneVPL},
                {static_cast<int32_t>(HardwareEncoderBackend::MediaFoundationHW), L"MediaFoundation HW", cfg.encoder_backend == HardwareEncoderBackend::MediaFoundationHW}
            });
            break;
        case UiControlId::SetDropQualityBitrate:
            open_dropdown(id, 0, ensure_anchor(), {
                {8000, L"低 · 8 Mbps", cfg.video_bitrate_kbps == 8000},
                {14000, L"标准 · 14 Mbps", cfg.video_bitrate_kbps == 14000},
                {20000, L"高 · 20 Mbps", cfg.video_bitrate_kbps == 20000},
                {35000, L"超清 · 35 Mbps", cfg.video_bitrate_kbps == 35000},
                {50000, L"极致 · 50 Mbps", cfg.video_bitrate_kbps >= 50000}
            });
            break;
        case UiControlId::SetToggleHdr:
            cfg.hdr_enabled = !cfg.hdr_enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleCursor:
            cfg.capture_cursor = !cfg.capture_cursor;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleSoftwareFallback:
            cfg.allow_software_fallback = !cfg.allow_software_fallback;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;

        // Audio
        case UiControlId::SetToggleSystemAudio:
            cfg.audio.system_output.enabled = !cfg.audio.system_output.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropGameAudioOnly:
            open_dropdown(id, 0, ensure_anchor(), {
                {1, L"仅录制游戏音频", cfg.audio.game_audio_only},
                {0, L"全部系统音频", !cfg.audio.game_audio_only}
            });
            break;
        case UiControlId::SetDropSystemVolume: {
            int cur = static_cast<int>(cfg.audio.system_output.volume * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"50%", cur == 50},
                {80, L"80%", cur == 80},
                {100, L"100%", cur == 100},
                {125, L"125%", cur == 125},
                {150, L"150%", cur == 150}
            });
            break;
        }
        case UiControlId::SetToggleMicAudio:
            cfg.audio.microphone_input.enabled = !cfg.audio.microphone_input.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropMicVolume: {
            int cur = static_cast<int>(cfg.audio.microphone_input.volume * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"50%", cur == 50},
                {80, L"80%", cur == 80},
                {100, L"100%", cur == 100},
                {125, L"125%", cur == 125},
                {150, L"150%", cur == 150}
            });
            break;
        }
        case UiControlId::SetToggleMicMono:
            cfg.audio.mic_force_mono = !cfg.audio.mic_force_mono;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleMicAutoGain:
            cfg.audio.mic_auto_gain = !cfg.audio.mic_auto_gain;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropAudioSampleRate:
            open_dropdown(id, 0, ensure_anchor(), {
                {44100, L"44.1 kHz", cfg.audio.sample_rate_hz == 44100},
                {48000, L"48 kHz", cfg.audio.sample_rate_hz == 48000}
            });
            break;
        case UiControlId::SetDropAudioBitrate:
            open_dropdown(id, 0, ensure_anchor(), {
                {128, L"128 kbps", cfg.audio.bitrate_kbps == 128},
                {160, L"160 kbps", cfg.audio.bitrate_kbps == 160},
                {192, L"192 kbps", cfg.audio.bitrate_kbps == 192},
                {256, L"256 kbps", cfg.audio.bitrate_kbps == 256},
                {320, L"320 kbps", cfg.audio.bitrate_kbps == 320}
            });
            break;

        // Overlay & Notifications
        case UiControlId::SetDropOverlayStyle:
            open_dropdown(id, 0, ensure_anchor(), {
                {1, L"Steam 全屏暗化覆盖层", cfg.hud.full_screen_dim_overlay},
                {0, L"紧凑悬浮胶囊", !cfg.hud.full_screen_dim_overlay}
            });
            break;
        case UiControlId::SetDropBackdropDim: {
            int cur = static_cast<int>(cfg.hud.backdrop_dim_opacity * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"50% 轻度暗化", cur == 50},
                {65, L"65% 标准暗化", cur == 65},
                {72, L"72% Steam 默认", cur == 72},
                {85, L"85% 深度暗化", cur == 85}
            });
            break;
        }
        case UiControlId::SetDropHudOpacity: {
            int cur = static_cast<int>(cfg.hud.opacity * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {72, L"72%", cur == 72},
                {85, L"85%", cur == 85},
                {94, L"94%", cur == 94},
                {100, L"100% 不透明", cur == 100}
            });
            break;
        }
        case UiControlId::SetToggleRecCornerBadge:
            cfg.hud.show_rec_corner_badge = !cfg.hud.show_rec_corner_badge;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->refresh_rec_badge_visibility();
            break;
        case UiControlId::SetToggleHotkeyNotif:
            cfg.show_hotkey_notifications = !cfg.show_hotkey_notifications;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleExcludeCapture:
            cfg.hud.exclude_from_capture = !cfg.hud.exclude_from_capture;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->set_exclude_from_capture(cfg.hud.exclude_from_capture);
            break;
        case UiControlId::SetToggleHudClickThrough:
            if (hud_) hud_->set_mouse_click_through(!hud_->is_mouse_click_through());
            config_mgr_.save();
            break;

        // Shortcuts
        case UiControlId::SetRebindHotkeyBase:
            capturing_hotkey_ = static_cast<HotkeyAction>(item_id);
            status_banner_ = "请按下新组合键 (Esc 取消)";
            break;
        case UiControlId::SetRestoreDefaultHotkeys:
            config_mgr_.reset_hotkeys_to_default();
            config_mgr_.save();
            capturing_hotkey_.reset();
            if (callbacks_.on_apply_config) callbacks_.on_apply_config();
            status_banner_ = "已恢复默认快捷键";
            break;

        // App Profiles
        case UiControlId::SetAddExeProfilePicker: {
#ifdef _WIN32
            if (auto exe_path = browse_exe_file_dialog(reinterpret_cast<HWND>(hwnd_))) {
                std::filesystem::path p(*exe_path);
                AppProfile prof;
                prof.exe_name = p.filename().string();
                prof.display_name = p.stem().string();
                prof.mode = RecordingMode::Background;
                config_mgr_.set_app_profile(prof);
                config_mgr_.save();
                status_banner_ = "已添加应用: " + prof.exe_name;
            }
#endif
            break;
        }
        case UiControlId::SetAddSampleAppProfile: {
            AppProfile cs2;
            cs2.exe_name = "cs2.exe";
            cs2.display_name = "Counter-Strike 2";
            cs2.mode = RecordingMode::Background;
            cs2.fps = FrameRatePreset::FPS120;
            cs2.custom_bitrate_kbps = 35000;
            config_mgr_.set_app_profile(cs2);

            AppProfile keepass;
            keepass.exe_name = "keepass.exe";
            keepass.display_name = "KeePass";
            keepass.mode = RecordingMode::Off;
            config_mgr_.set_app_profile(keepass);
            config_mgr_.save();
            status_banner_ = "已添加示例应用规则";
            break;
        }
        case UiControlId::SetCycleAppProfileModeBase: {
            int64_t idx = 0;
            for (const auto& [key, prof] : cfg.app_profiles) {
                if (idx == item_id) {
                    open_dropdown(id, item_id, ensure_anchor(), {
                        {static_cast<int32_t>(RecordingMode::Off), L"不录制 (隐私排除)", prof.mode == RecordingMode::Off},
                        {static_cast<int32_t>(RecordingMode::Background), L"后台循环录制", prof.mode == RecordingMode::Background},
                        {static_cast<int32_t>(RecordingMode::Manual), L"仅手动录制", prof.mode == RecordingMode::Manual}
                    });
                    break;
                }
                ++idx;
            }
            break;
        }
        case UiControlId::SetDeleteAppProfileBase: {
            int64_t idx = 0;
            for (const auto& [key, prof] : cfg.app_profiles) {
                if (idx == item_id) {
                    config_mgr_.remove_app_profile(key);
                    config_mgr_.save();
                    status_banner_ = "已删除应用规则";
                    break;
                }
                ++idx;
            }
            break;
        }
        case UiControlId::SetResetDefaults: {
            GlobalConfig def;
            def.hotkeys = ConfigManager::default_hotkeys();
            def.media_library_dir = cfg.media_library_dir;
            def.screenshot_dir = cfg.screenshot_dir;
            config_mgr_.update_config(def);
            config_mgr_.save();
            if (callbacks_.on_apply_config) callbacks_.on_apply_config();
            status_banner_ = "已恢复默认设置";
            break;
        }
        default:
            break;
    }
}

void MainWindow::on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    buttons_.clear();

    // Apple Pro Dark Canvas (#09090B)
    fill_solid_rect(hdc, 0, 0, width, height, RGB(9, 9, 11));

    HFONT fontHero = CreateFontW(-22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontBrand = CreateFontW(-16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontSub = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    HFONT fontBody = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    SetBkMode(hdc, TRANSPARENT);

    auto add_btn = [&](int32_t x, int32_t y, int32_t w, int32_t h, UiControlId id, int64_t item_id, const std::wstring& label,
                       bool primary = false, bool danger = false, bool active = false, bool is_toggle = false, bool is_dropdown = false) {
        buttons_.push_back({x, y, w, h, id, item_id, label, primary, danger, active, is_toggle, is_dropdown});
    };

    // =========================================================================
    // 1. Left macOS-Style Sidebar (0..226)
    // =========================================================================
    constexpr int32_t kSidebarW = 226;
    fill_solid_rect(hdc, 0, 0, kSidebarW, height, RGB(14, 14, 18));
    fill_solid_rect(hdc, kSidebarW - 1, 0, 1, height, RGB(28, 28, 36));

    // White-background 📽️ Brand Badge + Title
    draw_white_projector_badge(hdc, 20, 18, 32);
    SelectObject(hdc, fontBrand);
    draw_text_w(hdc, L"Gamers Recorder", 60, 20, 152, 28, RGB(245, 245, 247));

    // Sidebar Navigation Pills
    add_btn(16, 74, kSidebarW - 32, 38, UiControlId::TabLibrary, 0, L"媒体库", false, false, active_tab_ == MainViewTab::Library);
    add_btn(16, 118, kSidebarW - 32, 38, UiControlId::TabClipEditor, 0, L"回放与剪辑", false, false, active_tab_ == MainViewTab::ClipEditor);
    add_btn(16, 162, kSidebarW - 32, 38, UiControlId::TabSettings, 0, L"偏好设置", false, false, active_tab_ == MainViewTab::Settings);

    // Sidebar Bottom Live Status & Storage Card
    RecordingState rec_state = callbacks_.get_recording_state ? callbacks_.get_recording_state() : RecordingState::Idle;
    auto disk_stats = ring_buffer_.get_disk_usage_stats();
    auto cfg = config_mgr_.get_config();
    auto tl_snap = timeline_.get_snapshot();
    int64_t active_rec_ms = (rec_state == RecordingState::ManualRecording || rec_state == RecordingState::BackgroundRecording)
                                ? std::max<int64_t>(0, tl_snap.latest_live_ms - tl_snap.earliest_playable_ms)
                                : disk_stats.unprotected_background_duration_ms;

    int32_t card_y = height - 166;
    COLORREF card_border = RGB(34, 34, 44);
    COLORREF dot_col = RGB(134, 134, 139);
    std::wstring st_name = L"未在录制";
    if (rec_state == RecordingState::ManualRecording) {
        dot_col = (pulse_tick_ % 3 == 0) ? RGB(180, 32, 28) : RGB(255, 69, 58);
        card_border = RGB(255, 69, 58);
        st_name = L"REC 录制中";
    } else if (rec_state == RecordingState::BackgroundRecording) {
        dot_col = (pulse_tick_ % 3 == 0) ? RGB(28, 140, 56) : RGB(48, 209, 88);
        card_border = RGB(48, 209, 88);
        st_name = L"后台录制中";
    } else if (rec_state == RecordingState::Paused) {
        dot_col = RGB(255, 159, 10);
        card_border = RGB(255, 159, 10);
        st_name = L"已暂停";
    }
    draw_round_box(hdc, 16, card_y, kSidebarW - 32, 150, 14, RGB(20, 20, 26), card_border);

    HBRUSH dbr = CreateSolidBrush(dot_col);
    HPEN dpen = CreatePen(PS_SOLID, 1, dot_col);
    SelectObject(hdc, dbr);
    SelectObject(hdc, dpen);
    Ellipse(hdc, 30, card_y + 20, 40, card_y + 30);
    DeleteObject(dbr);
    DeleteObject(dpen);

    SelectObject(hdc, fontSub);
    draw_text_w(hdc, st_name, 48, card_y + 13, 96, 24, RGB(245, 245, 247));
    SelectObject(hdc, fontBody);
    draw_text_w(hdc, format_mm_ss(active_rec_ms), 144, card_y + 13, 52, 24, RGB(180, 180, 188), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    int32_t bar_x = 30, bar_y = card_y + 50, bar_w = kSidebarW - 60;
    draw_round_box(hdc, bar_x, bar_y, bar_w, 6, 6, RGB(34, 34, 44), RGB(34, 34, 44));
    double used_ratio = cfg.max_cache_bytes > 0
                            ? std::clamp(static_cast<double>(disk_stats.unprotected_background_bytes) / static_cast<double>(cfg.max_cache_bytes), 0.04, 1.0)
                            : 0.04;
    int32_t fill_w = std::max<int32_t>(6, static_cast<int32_t>(bar_w * used_ratio));
    draw_round_box(hdc, bar_x, bar_y, fill_w, 6, 6, RGB(10, 132, 255), RGB(10, 132, 255));

    wchar_t store_txt[64];
    std::swprintf(
        store_txt,
        64,
        L"%.1f MB / %llu GB",
        static_cast<double>(disk_stats.unprotected_background_bytes) / (1024.0 * 1024.0),
        static_cast<unsigned long long>(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)));
    draw_text_w(hdc, store_txt, 30, card_y + 64, bar_w, 20, RGB(134, 134, 139));

    add_btn(28, card_y + 98, 80, 32, UiControlId::LibOpenFolder, 0, L"打开目录");
    add_btn(116, card_y + 98, 80, 32, UiControlId::LibCleanupCache, 0, L"整理缓存");

    // =========================================================================
    // 2. Top Action Header Bar (kSidebarW .. width, 0..68)
    // =========================================================================
    int32_t content_x = kSidebarW + 28;
    int32_t content_w = width - content_x - 28;

    SelectObject(hdc, fontHero);
    std::wstring page_title = (active_tab_ == MainViewTab::Library)
                                  ? L"媒体库"
                                  : (active_tab_ == MainViewTab::ClipEditor ? L"回放与剪辑" : L"偏好设置");
    draw_text_w(hdc, page_title, content_x, 20, 140, 32, RGB(245, 245, 247));

    // Prominent Header Recording Indicator Pill (Visible on all pages when active)
    if (rec_state != RecordingState::Idle) {
        int32_t pill_x = content_x + 124;
        COLORREF pbg = RGB(56, 18, 22);
        COLORREF pbd = RGB(255, 69, 58);
        std::wstring ptxt = L"● REC  " + format_mm_ss(active_rec_ms);
        if (rec_state == RecordingState::BackgroundRecording) {
            pbg = RGB(16, 44, 26);
            pbd = RGB(48, 209, 88);
            ptxt = L"● 后台录制  " + format_mm_ss(active_rec_ms);
        } else if (rec_state == RecordingState::Paused) {
            pbg = RGB(52, 34, 12);
            pbd = RGB(255, 159, 10);
            ptxt = L"⏸ 已暂停";
        }
        draw_round_box(hdc, pill_x, 22, 138, 28, 14, pbg, pbd);
        SelectObject(hdc, fontSub);
        draw_text_w(hdc, ptxt, pill_x, 22, 138, 28, RGB(250, 250, 252), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Segmented Filter Pills in Library
    if (active_tab_ == MainViewTab::Library) {
        int32_t fx = content_x + (rec_state != RecordingState::Idle ? 276 : 114);
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterAll, 0, L"全部", false, false, library_filter_mode_ == 0); fx += 64;
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterSessions, 0, L"会话", false, false, library_filter_mode_ == 1); fx += 64;
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterClips, 0, L"片段", false, false, library_filter_mode_ == 2); fx += 64;
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterScreenshots, 0, L"截图", false, false, library_filter_mode_ == 3);
    }

    // Minimal Toast Pill (if present)
    if (!status_banner_.empty()) {
        SelectObject(hdc, fontBody);
        draw_text_w(hdc, utf8_to_wide(status_banner_), width - 640, 20, 120, 32, RGB(10, 132, 255), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    // Top-Right Action Capsules
    int32_t rx = width - 504;
    add_btn(rx, 20, 74, 32, UiControlId::TopToggleHud, 0, L"覆盖层", false, false, hud_ && hud_->is_visible()); rx += 82;
    add_btn(rx, 20, 86, 32, UiControlId::TopToggleManualRec, 0, rec_state == RecordingState::ManualRecording ? L"⏹ 停止" : L"● 开始录制", false, rec_state == RecordingState::ManualRecording); rx += 94;
    add_btn(rx, 20, 62, 32, UiControlId::TopPauseResume, 0, rec_state == RecordingState::Paused ? L"继续" : L"暂停"); rx += 70;
    add_btn(rx, 20, 62, 32, UiControlId::TopAddMarker, 0, L"打点"); rx += 70;
    add_btn(rx, 20, 82, 32, UiControlId::TopSave30s, 0, L"闪存 30s", true); rx += 90;
    add_btn(rx, 20, 62, 32, UiControlId::TopTakeScreenshot, 0, L"截图");

    fill_solid_rect(hdc, content_x, 68, content_w, 1, RGB(24, 24, 30));

    // =========================================================================
    // 3. Main View Body (y = 86 .. height - 24)
    // =========================================================================
    if (active_tab_ == MainViewTab::Library) {
        int32_t cur_y = 88;

        // A. Sessions
        if (library_filter_mode_ == 0 || library_filter_mode_ == 1) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"录制会话", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto sessions = db_.query_sessions();
            if (sessions.empty()) {
                draw_round_box(hdc, content_x, cur_y, content_w, 52, 12, RGB(16, 16, 20), RGB(28, 28, 36));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无录制会话", content_x, cur_y, content_w, 52, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                cur_y += 62;
            } else {
                size_t max_sess = std::min<size_t>(sessions.size(), 3);
                for (size_t i = 0; i < max_sess; ++i) {
                    const auto& s = sessions[i];
                    draw_round_box(hdc, content_x, cur_y, content_w, 54, 12, RGB(18, 18, 23), RGB(32, 32, 40));

                    COLORREF sc = s.is_active ? RGB(48, 209, 88) : RGB(10, 132, 255);
                    draw_round_box(hdc, content_x + 16, cur_y + 18, 6, 18, 4, sc, sc);

                    SelectObject(hdc, fontSub);
                    std::wstring title = utf8_to_wide(s.app_name.empty() ? "Desktop" : s.app_name);
                    draw_text_w(hdc, title, content_x + 34, cur_y + 8, 280, 20, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    int64_t dur_s = (s.end_time_ms > s.start_time_ms) ? ((s.end_time_ms - s.start_time_ms) / 1000) : 0;
                    wchar_t meta[256];
                    std::swprintf(
                        meta, 256,
                        L"%ux%u · %u FPS · %ls · %ls · %lld 秒 · %llu KB",
                        s.width, s.height, s.fps,
                        utf8_to_wide(to_string(s.codec)).c_str(),
                        display_mode_short_w(s.mode).c_str(),
                        static_cast<long long>(dur_s),
                        static_cast<unsigned long long>(s.total_bytes / 1024));
                    draw_text_w(hdc, meta, content_x + 34, cur_y + 28, content_w - 240, 18, RGB(134, 134, 139));

                    add_btn(content_x + content_w - 172, cur_y + 11, 74, 32, UiControlId::LibOpenSessionBase, s.id, L"回放", true);
                    add_btn(content_x + content_w - 90, cur_y + 11, 76, 32, UiControlId::LibQuickClipSessionBase, s.id, L"存 30s");
                    cur_y += 62;
                }
            }
            cur_y += 10;
        }

        // B. Saved Clips
        if (library_filter_mode_ == 0 || library_filter_mode_ == 2) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"剪辑片段", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto clips = db_.query_clips();
            if (clips.empty()) {
                draw_round_box(hdc, content_x, cur_y, content_w, 52, 12, RGB(16, 16, 20), RGB(28, 28, 36));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无剪辑片段", content_x, cur_y, content_w, 52, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                cur_y += 62;
            } else {
                size_t max_clips = std::min<size_t>(clips.size(), 4);
                for (size_t i = 0; i < max_clips; ++i) {
                    const auto& c = clips[i];
                    draw_round_box(hdc, content_x, cur_y, content_w, 54, 12, RGB(18, 18, 23), RGB(32, 32, 40));
                    draw_round_box(hdc, content_x + 16, cur_y + 18, 6, 18, 4, RGB(255, 159, 10), RGB(255, 159, 10));

                    SelectObject(hdc, fontSub);
                    draw_text_w(hdc, utf8_to_wide(c.title), content_x + 34, cur_y + 8, 280, 20, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    int64_t cdur_s = (c.end_time_ms - c.start_time_ms) / 1000;
                    wchar_t cmeta[256];
                    std::swprintf(
                        cmeta, 256,
                        L"%lld 秒 · 会话 #%lld%ls",
                        static_cast<long long>(cdur_s),
                        static_cast<long long>(c.session_id),
                        c.exported_mp4_path.empty() ? L"" : L" · MP4 已导出");
                    draw_text_w(hdc, cmeta, content_x + 34, cur_y + 28, content_w - 400, 18, RGB(134, 134, 139));

                    int32_t bx = content_x + content_w - 356;
                    add_btn(bx, cur_y + 11, 62, 32, UiControlId::LibEditClipBase, c.id, L"编辑"); bx += 70;
                    add_btn(bx, cur_y + 11, 68, 32, UiControlId::LibExportClipBase, c.id, L"导出", true); bx += 76;
                    add_btn(bx, cur_y + 11, 62, 32, UiControlId::LibShareClipBase, c.id, L"分享"); bx += 70;
                    add_btn(bx, cur_y + 11, 62, 32, UiControlId::LibCopyClipBase, c.id, L"复制"); bx += 70;
                    add_btn(bx, cur_y + 11, 56, 32, UiControlId::LibDeleteClipBase, c.id, L"删除", false, true);
                    cur_y += 62;
                }
            }
            cur_y += 10;
        }

        // C. Screenshots
        if (library_filter_mode_ == 0 || library_filter_mode_ == 3) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"屏幕截图", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto shots = db_.query_screenshots();
            if (shots.empty()) {
                draw_round_box(hdc, content_x, cur_y, content_w, 52, 12, RGB(16, 16, 20), RGB(28, 28, 36));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无屏幕截图", content_x, cur_y, content_w, 52, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                size_t max_shots = std::min<size_t>(shots.size(), 3);
                for (size_t i = 0; i < max_shots; ++i) {
                    const auto& s = shots[i];
                    draw_round_box(hdc, content_x, cur_y, content_w, 50, 12, RGB(18, 18, 23), RGB(32, 32, 40));
                    draw_round_box(hdc, content_x + 16, cur_y + 16, 6, 18, 4, RGB(191, 90, 242), RGB(191, 90, 242));

                    SelectObject(hdc, fontSub);
                    std::wstring fname = std::filesystem::path(s.file_path).filename().wstring();
                    draw_text_w(hdc, fname.empty() ? L"截图" : fname, content_x + 34, cur_y + 7, 320, 20, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    wchar_t smeta[128];
                    std::swprintf(smeta, 128, L"%ux%u · %ls · %llu KB", s.width, s.height, utf8_to_wide(to_string(s.format)).c_str(), static_cast<unsigned long long>(s.size_bytes / 1024));
                    draw_text_w(hdc, smeta, content_x + 34, cur_y + 26, 360, 18, RGB(134, 134, 139));

                    add_btn(content_x + content_w - 142, cur_y + 9, 64, 32, UiControlId::LibCopyShotBase, s.id, L"复制");
                    add_btn(content_x + content_w - 70, cur_y + 9, 56, 32, UiControlId::LibDeleteShotBase, s.id, L"删除", false, true);
                    cur_y += 58;
                }
            }
        }
    } else if (active_tab_ == MainViewTab::ClipEditor) {
        auto snap = timeline_.get_snapshot();

        int32_t stage_x = content_x;
        int32_t stage_y = 86;
        int32_t stage_w = content_w;
        int32_t stage_h = height - 290;
        draw_round_box(hdc, stage_x, stage_y, stage_w, stage_h, 16, RGB(15, 15, 20), RGB(30, 30, 38));

        int32_t vid_h = stage_h - 32;
        int32_t vid_w = std::min<int32_t>(stage_w - 48, (vid_h * 16) / 9);
        int32_t vid_x = stage_x + (stage_w - vid_w) / 2;
        int32_t vid_y = stage_y + 16;

        draw_round_box(hdc, vid_x - 2, vid_y - 2, vid_w + 4, vid_h + 4, 8, RGB(8, 8, 10), RGB(40, 40, 50));
        HDC hdcScreen = GetDC(nullptr);
        if (hdcScreen) {
            int scr_w = GetSystemMetrics(SM_CXSCREEN);
            int scr_h = GetSystemMetrics(SM_CYSCREEN);
            SetStretchBltMode(hdc, HALFTONE);
            StretchBlt(hdc, vid_x, vid_y, vid_w, vid_h, hdcScreen, 0, 0, scr_w, scr_h, SRCCOPY);
            ReleaseDC(nullptr, hdcScreen);
        }

        draw_round_box(hdc, stage_x + 20, stage_y + 20, 96, 28, 14, RGB(18, 18, 24), RGB(42, 42, 54));
        draw_white_projector_badge(hdc, stage_x + 25, stage_y + 24, 20);
        SelectObject(hdc, fontSub);
        draw_text_w(hdc, L"LIVE", stage_x + 50, stage_y + 20, 56, 28, RGB(245, 245, 247));

        wchar_t tc_buf[64];
        std::swprintf(tc_buf, 64, L"%ls  ·  %.1fx", format_mm_ss(snap.playhead_ms).c_str(), snap.playback_rate);
        draw_round_box(hdc, stage_x + stage_w - 134, stage_y + stage_h - 46, 114, 28, 14, RGB(18, 18, 24), RGB(42, 42, 54));
        SelectObject(hdc, fontBody);
        draw_text_w(hdc, tc_buf, stage_x + stage_w - 134, stage_y + stage_h - 46, 114, 28, RGB(212, 212, 216), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (share_modal_open_) {
            int32_t mw = 480, mh = 250;
            int32_t mx = stage_x + (stage_w - mw) / 2;
            int32_t my = stage_y + (stage_h - mh) / 2;
            draw_round_box(hdc, mx, my, mw, mh, 18, RGB(22, 22, 28), RGB(52, 52, 66));

            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"分享片段", mx + 24, my + 18, 160, 24, RGB(245, 245, 247));
            add_btn(mx + mw - 74, my + 16, 54, 28, UiControlId::EdCloseShareModal, 0, L"完成");

            int32_t qr_size = 150;
            int32_t qr_x = mx + 24;
            int32_t qr_y = my + 60;
            draw_round_box(hdc, qr_x - 8, qr_y - 8, qr_size + 16, qr_size + 16, 12, RGB(255, 255, 255), RGB(255, 255, 255));
            uint32_t dim = active_qr_matrix_.dimension > 0 ? active_qr_matrix_.dimension : 25;
            int32_t cell = qr_size / static_cast<int32_t>(dim);
            for (uint32_t r = 0; r < dim; ++r) {
                for (uint32_t c = 0; c < dim; ++c) {
                    if (r * dim + c < active_qr_matrix_.modules.size() && active_qr_matrix_.modules[r * dim + c]) {
                        fill_solid_rect(hdc, qr_x + static_cast<int>(c) * cell, qr_y + static_cast<int>(r) * cell, cell, cell, RGB(0, 0, 0));
                    }
                }
            }

            int32_t sx = qr_x + qr_size + 26;
            int32_t sw = mw - (qr_size + 74);
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(active_lan_share_.url), sx, my + 62, sw, 20, RGB(245, 245, 247));
            draw_text_w(hdc, utf8_to_wide(active_cloud_share_.url + (active_cloud_share_.revoked ? " (已撤销)" : "")), sx, my + 88, sw, 20, RGB(134, 134, 139));

            add_btn(sx, my + 126, 124, 34, UiControlId::EdCopyLanUrl, 0, L"复制局域网链接", true);
            add_btn(sx + 132, my + 126, 124, 34, UiControlId::EdCopyCloudUrl, 0, L"复制云端链接");
            add_btn(sx, my + 170, 100, 32, UiControlId::EdRevokeShare, 0, L"撤销分享", false, true);
        }

        int32_t tl_y = stage_y + stage_h + 22;
        timeline_scrub_rect_ = ScreenRect{content_x, tl_y, content_w, 48};
        draw_round_box(hdc, timeline_scrub_rect_.x, timeline_scrub_rect_.y, timeline_scrub_rect_.width, timeline_scrub_rect_.height, 14, RGB(18, 18, 24), RGB(34, 34, 44));
        draw_round_box(hdc, timeline_scrub_rect_.x + 8, timeline_scrub_rect_.y + 16, timeline_scrub_rect_.width - 16, 16, 8, RGB(26, 42, 74), RGB(36, 58, 102));

        int64_t min_t = snap.earliest_playable_ms;
        int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
        int64_t span = std::max<int64_t>(1, max_t - min_t);

        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs) {
            int x1 = timeline_scrub_rect_.x + static_cast<int>(((cs - min_t) * timeline_scrub_rect_.width) / span);
            int x2 = timeline_scrub_rect_.x + static_cast<int>(((ce - min_t) * timeline_scrub_rect_.width) / span);
            x1 = std::clamp(x1, timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 4);
            x2 = std::clamp(x2, timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 4);
            draw_round_box(hdc, x1, timeline_scrub_rect_.y + 6, std::max(8, x2 - x1), timeline_scrub_rect_.height - 12, 8, RGB(92, 68, 12), RGB(255, 214, 10));
        }

        for (const auto& m : snap.markers) {
            int mx = timeline_scrub_rect_.x + static_cast<int>(((m.timestamp_ms - min_t) * timeline_scrub_rect_.width) / span);
            if (mx >= timeline_scrub_rect_.x + 6 && mx <= timeline_scrub_rect_.x + timeline_scrub_rect_.width - 6) {
                COLORREF mc = (m.type == MarkerType::AppSdkEvent) ? RGB(255, 159, 10) : RGB(10, 132, 255);
                draw_round_box(hdc, mx - 3, timeline_scrub_rect_.y + 10, 6, timeline_scrub_rect_.height - 20, 4, mc, mc);
            }
        }

        int px = timeline_scrub_rect_.x + static_cast<int>(((snap.playhead_ms - min_t) * timeline_scrub_rect_.width) / span);
        px = std::clamp(px, timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 6);
        draw_round_box(hdc, px - 1, timeline_scrub_rect_.y + 2, 3, timeline_scrub_rect_.height - 4, 2, RGB(255, 69, 58), RGB(255, 69, 58));

        if (hover_x_ >= timeline_scrub_rect_.x && hover_x_ <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
            hover_y_ >= timeline_scrub_rect_.y && hover_y_ <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
            double h_ratio = static_cast<double>(hover_x_ - timeline_scrub_rect_.x) / static_cast<double>(std::max(1, timeline_scrub_rect_.width));
            int64_t h_ms = min_t + static_cast<int64_t>(h_ratio * span);
            int tip_x = std::clamp(hover_x_ - 36, content_x, width - 100);
            draw_round_box(hdc, tip_x, timeline_scrub_rect_.y - 28, 72, 22, 10, RGB(28, 28, 36), RGB(48, 48, 60));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, format_mm_ss(h_ms), tip_x, timeline_scrub_rect_.y - 28, 72, 22, RGB(245, 245, 247), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        int32_t row1_y = tl_y + 66;
        int32_t cx = content_x + (content_w - 766) / 2;
        add_btn(cx, row1_y, 76, 34, UiControlId::EdPrevEvent, 0, L"⏮ 事件"); cx += 84;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdRewind5s, 0, L"⏪ 5s"); cx += 76;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdStepBack, 0, L"◀ 1帧"); cx += 76;
        add_btn(cx, row1_y, 88, 34, UiControlId::EdPlayPause, 0, snap.is_playing ? L"⏸ 暂停" : L"▶ 播放", true); cx += 96;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdStepForward, 0, L"1帧 ▶"); cx += 76;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdFastForward5s, 0, L"5s ⏩"); cx += 76;
        add_btn(cx, row1_y, 76, 34, UiControlId::EdNextEvent, 0, L"事件 ⏭"); cx += 84;
        wchar_t spd_lbl[32];
        std::swprintf(spd_lbl, 32, L"%.1fx", snap.playback_rate);
        add_btn(cx, row1_y, 76, 34, UiControlId::EdSpeedDropdown, 0, spd_lbl, false, false, false, false, true); cx += 84;
        add_btn(cx, row1_y, 84, 34, UiControlId::EdEmitDemoSdkEvent, 0, L"模拟高光");

        int32_t row2_y = row1_y + 46;
        int32_t ex = content_x + (content_w - 742) / 2;
        add_btn(ex, row2_y, 92, 36, UiControlId::EdBeginClipDraft, 0, L"新建选区"); ex += 100;
        add_btn(ex, row2_y, 84, 36, UiControlId::EdSetClipStart, 0, L"[ 设起点"); ex += 92;
        add_btn(ex, row2_y, 84, 36, UiControlId::EdSetClipEnd, 0, L"设终点 ]"); ex += 92;
        add_btn(ex, row2_y, 104, 36, UiControlId::EdSaveClipInstant, 0, L"保存片段", true); ex += 112;
        add_btn(ex, row2_y, 104, 36, UiControlId::EdExportMp4, 0, L"导出 MP4", true); ex += 112;
        add_btn(ex, row2_y, 96, 36, UiControlId::EdCopyVideoFile, 0, L"复制视频"); ex += 104;
        add_btn(ex, row2_y, 96, 36, UiControlId::EdOpenShareModal, 0, L"扫码分享");
    } else {
        // =====================================================================
        // Apple System Settings: Secondary Sub-Menus + Floating Dropdown Controls
        // =====================================================================
        int32_t sub_y = 84;
        int32_t sx = content_x;
        add_btn(sx, sub_y, 114, 34, UiControlId::SetSubGeneralStorage, 0, L"常规与存储", false, false, settings_sub_tab_ == SettingsSubTab::GeneralStorage); sx += 122;
        add_btn(sx, sub_y, 114, 34, UiControlId::SetSubVideoCapture, 0, L"视频与画质", false, false, settings_sub_tab_ == SettingsSubTab::VideoCapture); sx += 122;
        add_btn(sx, sub_y, 84, 34, UiControlId::SetSubAudio, 0, L"音频", false, false, settings_sub_tab_ == SettingsSubTab::Audio); sx += 92;
        add_btn(sx, sub_y, 122, 34, UiControlId::SetSubOverlay, 0, L"悬浮窗与提示", false, false, settings_sub_tab_ == SettingsSubTab::Overlay); sx += 130;
        add_btn(sx, sub_y, 96, 34, UiControlId::SetSubShortcuts, 0, L"快捷键", false, false, settings_sub_tab_ == SettingsSubTab::Shortcuts); sx += 104;
        add_btn(sx, sub_y, 122, 34, UiControlId::SetSubAppProfiles, 0, L"应用独立规则", false, false, settings_sub_tab_ == SettingsSubTab::AppProfiles);

        add_btn(content_x + content_w - 104, sub_y, 104, 34, UiControlId::SetResetDefaults, 0, L"恢复默认", false, true);

        int32_t panel_y = 134;
        int32_t panel_h = height - panel_y - 24;
        int32_t row_h = 52;

        auto draw_row_toggle = [&](int32_t x, int32_t y, int32_t w, const std::wstring& label, UiControlId id, bool on, bool divider = true) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, label, x + 22, y, w - 110, row_h, RGB(245, 245, 247));
            add_btn(x + w - 68, y + 14, 46, 24, id, 0, L"", false, false, on, true);
            if (divider) fill_solid_rect(hdc, x + 22, y + row_h - 1, w - 44, 1, RGB(28, 28, 36));
        };

        auto draw_row_dropdown = [&](int32_t x, int32_t y, int32_t w, const std::wstring& label, UiControlId id, const std::wstring& val_text, bool divider = true) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, label, x + 22, y, w - 260, row_h, RGB(245, 245, 247));
            add_btn(x + w - 222, y + 10, 200, 32, id, 0, val_text, false, false, false, false, true);
            if (divider) fill_solid_rect(hdc, x + 22, y + row_h - 1, w - 44, 1, RGB(28, 28, 36));
        };

        if (settings_sub_tab_ == SettingsSubTab::GeneralStorage) {
            int32_t card1_h = 52 * 5;
            draw_round_box(hdc, content_x, panel_y, content_w, card1_h, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            int32_t ry = panel_y;
            draw_row_dropdown(content_x, ry, content_w, L"默认录制模式", UiControlId::SetDropRecordingMode, display_mode_w(cfg.recording_mode)); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"后台循环缓存时长", UiControlId::SetDropBufferDuration, std::to_wstring(cfg.buffer_duration_sec / 60) + L" 分钟"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"循环缓存磁盘上限", UiControlId::SetDropBufferSize, std::to_wstring(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)) + L" GB"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"低磁盘空间提醒阈值", UiControlId::SetDropLowDiskThreshold, std::to_wstring(cfg.low_disk_space_threshold_bytes / (1024ULL * 1024 * 1024)) + L" GB"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"截图保存格式", UiControlId::SetDropScreenshotFormat, cfg.screenshot_format == ImageFormat::PNG ? L"PNG 无损" : L"JPEG 高画质", false);

            int32_t card2_y = panel_y + card1_h + 16;
            draw_round_box(hdc, content_x, card2_y, content_w, 108, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"录像与缓存目录", content_x + 22, card2_y, 160, 54, RGB(245, 245, 247));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(cfg.media_library_dir), content_x + 186, card2_y, content_w - 384, 54, RGB(150, 150, 160));
            add_btn(content_x + content_w - 186, card2_y + 11, 80, 32, UiControlId::SetBrowseMediaDir, 0, L"更改...", true);
            add_btn(content_x + content_w - 98, card2_y + 11, 76, 32, UiControlId::SetOpenMediaDir, 0, L"打开");
            fill_solid_rect(hdc, content_x + 22, card2_y + 53, content_w - 44, 1, RGB(28, 28, 36));

            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"截图保存目录", content_x + 22, card2_y + 54, 160, 54, RGB(245, 245, 247));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(cfg.screenshot_dir), content_x + 186, card2_y + 54, content_w - 300, 54, RGB(150, 150, 160));
            add_btn(content_x + content_w - 104, card2_y + 65, 82, 32, UiControlId::SetBrowseScreenshotDir, 0, L"更改...", true);

            int32_t card3_y = card2_y + 124;
            draw_round_box(hdc, content_x, card3_y, content_w, 52 * 3, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            draw_row_toggle(content_x, card3_y, content_w, L"开机自动启动并静默常驻托盘", UiControlId::SetToggleAutostart, cfg.start_with_windows);
            draw_row_toggle(content_x, card3_y + 52, content_w, L"关闭主窗口时最小化到系统托盘", UiControlId::SetToggleMinimizeToTray, cfg.minimize_to_tray_on_close);
            draw_row_toggle(content_x, card3_y + 104, content_w, L"锁屏或屏保时自动暂停录制", UiControlId::SetTogglePauseOnLock, cfg.pause_on_lock_screen, false);
        } else if (settings_sub_tab_ == SettingsSubTab::VideoCapture) {
            int32_t col_gap = 20;
            int32_t col_w = (content_w - col_gap) / 2;
            draw_round_box(hdc, content_x, panel_y, col_w, 52 * 6, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            draw_round_box(hdc, content_x + col_w + col_gap, panel_y, col_w, 52 * 3, 14, RGB(18, 18, 23), RGB(32, 32, 40));

            int32_t y1 = panel_y;
            draw_row_dropdown(content_x, y1, col_w, L"捕获目标", UiControlId::SetDropCaptureTarget, display_target_w(cfg.capture_target.type)); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"输出分辨率", UiControlId::SetDropResolution, display_res_w(cfg.resolution)); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"目标帧率", UiControlId::SetDropFrameRate, std::to_wstring(static_cast<uint32_t>(cfg.frame_rate)) + L" FPS"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"视频编码器", UiControlId::SetDropVideoCodec, utf8_to_wide(to_string(cfg.video_codec))); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"GPU 硬件后端", UiControlId::SetDropEncoderBackend, display_backend_w(cfg.encoder_backend)); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"画质与目标码率", UiControlId::SetDropQualityBitrate, display_quality_w(cfg.quality, cfg.video_bitrate_kbps), false);

            int32_t col2_x = content_x + col_w + col_gap;
            int32_t y2 = panel_y;
            draw_row_toggle(col2_x, y2, col_w, L"HDR10 高动态范围捕获", UiControlId::SetToggleHdr, cfg.hdr_enabled); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"录制时显示鼠标指针", UiControlId::SetToggleCursor, cfg.capture_cursor); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"硬件不可用时允许 CPU 回退", UiControlId::SetToggleSoftwareFallback, cfg.allow_software_fallback, false);
        } else if (settings_sub_tab_ == SettingsSubTab::Audio) {
            int32_t col_gap = 20;
            int32_t col_w = (content_w - col_gap) / 2;
            draw_round_box(hdc, content_x, panel_y, col_w, 52 * 5, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            draw_round_box(hdc, content_x + col_w + col_gap, panel_y, col_w, 52 * 4, 14, RGB(18, 18, 23), RGB(32, 32, 40));

            int32_t y1 = panel_y;
            draw_row_toggle(content_x, y1, col_w, L"录制系统声音", UiControlId::SetToggleSystemAudio, cfg.audio.system_output.enabled); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"系统音范围", UiControlId::SetDropGameAudioOnly, cfg.audio.game_audio_only ? L"仅录制游戏音频" : L"全部系统音频"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"系统音音量", UiControlId::SetDropSystemVolume, std::to_wstring(static_cast<int>(cfg.audio.system_output.volume * 100.0f + 0.5f)) + L"%"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"音频采样率", UiControlId::SetDropAudioSampleRate, cfg.audio.sample_rate_hz == 44100 ? L"44.1 kHz" : L"48 kHz"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"AAC 音频码率", UiControlId::SetDropAudioBitrate, std::to_wstring(cfg.audio.bitrate_kbps) + L" kbps", false);

            int32_t col2_x = content_x + col_w + col_gap;
            int32_t y2 = panel_y;
            draw_row_toggle(col2_x, y2, col_w, L"录制麦克风输入", UiControlId::SetToggleMicAudio, cfg.audio.microphone_input.enabled); y2 += row_h;
            draw_row_dropdown(col2_x, y2, col_w, L"麦克风增益音量", UiControlId::SetDropMicVolume, std::to_wstring(static_cast<int>(cfg.audio.microphone_input.volume * 100.0f + 0.5f)) + L"%"); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"麦克风强制单声道", UiControlId::SetToggleMicMono, cfg.audio.mic_force_mono); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"麦克风自动增益控制", UiControlId::SetToggleMicAutoGain, cfg.audio.mic_auto_gain, false);
        } else if (settings_sub_tab_ == SettingsSubTab::Overlay) {
            draw_round_box(hdc, content_x, panel_y, content_w, 52 * 7, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            int32_t ry = panel_y;
            draw_row_dropdown(content_x, ry, content_w, L"覆盖层呈现模式", UiControlId::SetDropOverlayStyle, cfg.hud.full_screen_dim_overlay ? L"Steam 全屏暗化覆盖层" : L"紧凑悬浮胶囊"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"背景暗化强度", UiControlId::SetDropBackdropDim, std::to_wstring(static_cast<int>(cfg.hud.backdrop_dim_opacity * 100.0f + 0.5f)) + L"%"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"覆盖层面板不透明度", UiControlId::SetDropHudOpacity, std::to_wstring(static_cast<int>(cfg.hud.opacity * 100.0f + 0.5f)) + L"%"); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"录制时屏幕右上角显示 REC 状态标", UiControlId::SetToggleRecCornerBadge, cfg.hud.show_rec_corner_badge); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"快捷键触发后显示轻提示通知", UiControlId::SetToggleHotkeyNotif, cfg.show_hotkey_notifications); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"从录制视频画面中排除悬浮面板自身", UiControlId::SetToggleExcludeCapture, cfg.hud.exclude_from_capture); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"紧凑悬浮胶囊鼠标穿透模式", UiControlId::SetToggleHudClickThrough, cfg.hud.mouse_click_through, false);
        } else if (settings_sub_tab_ == SettingsSubTab::Shortcuts) {
            int32_t list_h = 52 * 7;
            draw_round_box(hdc, content_x, panel_y, content_w, list_h, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            const HotkeyAction actions[7] = {
                HotkeyAction::ToggleManualRecording,
                HotkeyAction::AddTimelineMarker,
                HotkeyAction::SaveLast30Seconds,
                HotkeyAction::SaveLast5Minutes,
                HotkeyAction::ToggleFloatingHud,
                HotkeyAction::TogglePauseResume,
                HotkeyAction::TakeScreenshot
            };
            int32_t ry = panel_y;
            for (int i = 0; i < 7; ++i) {
                HotkeyAction act = actions[i];
                SelectObject(hdc, fontSub);
                draw_text_w(hdc, display_hotkey_action_w(act), content_x + 22, ry, content_w - 360, row_h, RGB(245, 245, 247));

                bool is_capturing = capturing_hotkey_.has_value() && (*capturing_hotkey_ == act);
                std::wstring combo_txt = L"未设置";
                auto it = cfg.hotkeys.find(act);
                if (it != cfg.hotkeys.end() && !it->second.empty()) {
                    combo_txt = utf8_to_wide(it->second.front().to_display_string());
                }
                if (is_capturing) {
                    combo_txt = L"请按下新组合键...";
                }

                draw_round_box(hdc, content_x + content_w - 318, ry + 10, 190, 32, 10,
                               is_capturing ? RGB(20, 48, 86) : RGB(24, 24, 32),
                               is_capturing ? RGB(10, 132, 255) : RGB(44, 44, 56));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, combo_txt, content_x + content_w - 318, ry + 10, 190, 32,
                            is_capturing ? RGB(100, 185, 255) : RGB(230, 230, 236), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

                add_btn(content_x + content_w - 116, ry + 10, 94, 32, UiControlId::SetRebindHotkeyBase,
                        static_cast<int64_t>(act), is_capturing ? L"等待按键..." : L"修改按键", is_capturing);

                if (i < 6) fill_solid_rect(hdc, content_x + 22, ry + row_h - 1, content_w - 44, 1, RGB(28, 28, 36));
                ry += row_h;
            }

            int32_t bot_y = panel_y + list_h + 16;
            auto conflicts = config_mgr_.detect_hotkey_conflicts();
            if (!conflicts.empty()) {
                draw_round_box(hdc, content_x, bot_y, content_w - 170, 40, 10, RGB(58, 20, 22), RGB(255, 69, 58));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"检测到快捷键冲突：" + utf8_to_wide(conflicts.front().combo.to_display_string()),
                            content_x + 16, bot_y, content_w - 200, 40, RGB(255, 120, 114));
            }
            add_btn(content_x + content_w - 150, bot_y + 2, 150, 36, UiControlId::SetRestoreDefaultHotkeys, 0, L"恢复默认快捷键");
        } else if (settings_sub_tab_ == SettingsSubTab::AppProfiles) {
            add_btn(content_x, panel_y, 168, 36, UiControlId::SetAddExeProfilePicker, 0, L"+ 选择应用程序 (.exe)", true);
            add_btn(content_x + 180, panel_y, 140, 36, UiControlId::SetAddSampleAppProfile, 0, L"添加预设示例");

            int32_t list_y = panel_y + 50;
            int32_t avail_h = std::max<int32_t>(120, panel_h - 56);
            draw_round_box(hdc, content_x, list_y, content_w, avail_h, 14, RGB(18, 18, 23), RGB(32, 32, 40));

            if (cfg.app_profiles.empty()) {
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无应用独立规则", content_x, list_y, content_w, avail_h, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                int32_t ry = list_y;
                int64_t idx = 0;
                for (const auto& [key, prof] : cfg.app_profiles) {
                    if (ry + row_h > list_y + avail_h) break;
                    SelectObject(hdc, fontSub);
                    std::wstring app_lbl = utf8_to_wide(prof.display_name.empty() ? prof.exe_name : (prof.display_name + "  (" + prof.exe_name + ")"));
                    draw_text_w(hdc, app_lbl, content_x + 22, ry, content_w - 420, row_h, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    wchar_t pmeta[64];
                    std::swprintf(pmeta, 64, L"%u FPS · %u Mbps", static_cast<uint32_t>(prof.fps), prof.custom_bitrate_kbps / 1000);
                    draw_text_w(hdc, pmeta, content_x + content_w - 410, ry, 130, row_h, RGB(134, 134, 139), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

                    add_btn(content_x + content_w - 264, ry + 10, 168, 32, UiControlId::SetCycleAppProfileModeBase, idx,
                            display_mode_short_w(prof.mode), false, false, false, false, true);
                    add_btn(content_x + content_w - 84, ry + 10, 62, 32, UiControlId::SetDeleteAppProfileBase, idx, L"删除", false, true);

                    fill_solid_rect(hdc, content_x + 22, ry + row_h - 1, content_w - 44, 1, RGB(28, 28, 36));
                    ry += row_h;
                    ++idx;
                }
            }
        }
    }

    // =========================================================================
    // 4. Render All Interactive Buttons, Dropdown Triggers & iOS Switches
    // =========================================================================
    SelectObject(hdc, fontSub);
    for (const auto& btn : buttons_) {
        bool hovered = (!dropdown_open_) && (hover_x_ >= btn.x && hover_x_ <= btn.x + btn.w && hover_y_ >= btn.y && hover_y_ <= btn.y + btn.h);
        if (btn.is_toggle) {
            draw_ios_switch(hdc, btn.x, btn.y, btn.w, btn.h, btn.active, hovered);
            continue;
        }

        COLORREF bg = RGB(26, 26, 34);
        COLORREF border = RGB(40, 40, 52);
        COLORREF fg = RGB(245, 245, 247);

        if (btn.primary) {
            bg = hovered ? RGB(40, 150, 255) : RGB(10, 132, 255);
            border = bg;
            fg = RGB(255, 255, 255);
        } else if (btn.danger) {
            bg = hovered ? RGB(255, 69, 58) : RGB(68, 22, 24);
            border = hovered ? RGB(255, 69, 58) : RGB(110, 34, 38);
            fg = hovered ? RGB(255, 255, 255) : RGB(255, 110, 102);
        } else if (btn.active) {
            bg = RGB(34, 34, 46);
            border = RGB(62, 62, 82);
            fg = RGB(255, 255, 255);
        } else if (hovered) {
            bg = RGB(36, 36, 46);
            border = RGB(54, 54, 68);
        }

        draw_round_box(hdc, btn.x, btn.y, btn.w, btn.h, 10, bg, border);
        if (btn.is_dropdown) {
            draw_text_w(hdc, btn.label, btn.x + 12, btn.y, btn.w - 30, btn.h, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            draw_text_w(hdc, L"▾", btn.x + btn.w - 22, btn.y, 16, btn.h, RGB(160, 160, 170), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            draw_text_w(hdc, btn.label, btn.x, btn.y, btn.w, btn.h, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // =========================================================================
    // 5. Render Floating Apple-Style Popup Dropdown Menu (On Top!)
    // =========================================================================
    if (dropdown_open_) {
        draw_round_box(hdc, dropdown_rect_.x, dropdown_rect_.y, dropdown_rect_.width, dropdown_rect_.height, 12, RGB(26, 26, 34), RGB(66, 66, 84));
        SelectObject(hdc, fontBody);
        for (const auto& opt : dropdown_options_) {
            bool opt_hover = (hover_x_ >= opt.x && hover_x_ <= opt.x + opt.w && hover_y_ >= opt.y && hover_y_ <= opt.y + opt.h);
            if (opt_hover) {
                draw_round_box(hdc, opt.x, opt.y, opt.w, opt.h, 8, RGB(10, 132, 255), RGB(10, 132, 255));
            }
            if (opt.selected) {
                draw_text_w(hdc, L"✓", opt.x + 6, opt.y, 18, opt.h, opt_hover ? RGB(255, 255, 255) : RGB(10, 132, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            draw_text_w(hdc, opt.label, opt.x + 26, opt.y, opt.w - 32, opt.h, RGB(245, 245, 247), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    DeleteObject(fontHero);
    DeleteObject(fontBrand);
    DeleteObject(fontSub);
    DeleteObject(fontBody);
#else
    (void)hdc_ptr;
    (void)width;
    (void)height;
#endif
}

void MainWindow::render() {
#ifdef _WIN32
    if (hwnd_ != 0 && visible_) {
        InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
    }
#endif
}

}  // namespace gamers_recorder
