#include "gamers_recorder/ui/tray_controller.hpp"

#include <cmath>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>
#endif

namespace gamers_recorder {

namespace {
constexpr uint32_t kTrayIconId = 1;
constexpr uint32_t kWmTrayCallback = 0x8000 + 42;  // WM_APP + 42

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), len);
    return out;
}

// Renders a crisp 32x32 white-background projector squircle icon (📽️) with a live status badge dot
HICON create_projector_app_icon(RecordingState state, bool include_status_dot) {
    constexpr int kSize = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize;  // Top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hColor = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!hColor || !bits) {
        return LoadIcon(nullptr, IDI_APPLICATION);
    }

    auto* px = static_cast<uint32_t*>(bits);
    auto make_argb = [](uint8_t a, uint8_t r, uint8_t g, uint8_t b) -> uint32_t {
        return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
               (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
    };

    // Status dot color
    uint8_t dot_r = 48, dot_g = 209, dot_b = 88;  // Apple green (Background)
    if (state == RecordingState::ManualRecording) {
        dot_r = 255; dot_g = 59; dot_b = 48;     // Vivid Apple red
    } else if (state == RecordingState::Paused) {
        dot_r = 255; dot_g = 159; dot_b = 10;    // Apple amber
    } else if (state == RecordingState::Idle) {
        dot_r = 142; dot_g = 142; dot_b = 147;   // Apple gray
    } else if (state == RecordingState::Error || state == RecordingState::LowDiskSpace) {
        dot_r = 255; dot_g = 214; dot_b = 10;
    }

    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            uint32_t color = 0x00000000;

            // Pure White Apple Rounded Squircle (1..30) — stands out cleanly against black taskbar
            if (x >= 1 && x <= 30 && y >= 1 && y <= 30) {
                int cx = (x < 7) ? 7 : (x > 24 ? 24 : x);
                int cy = (y < 7) ? 7 : (y > 24 ? 24 : y);
                int dist2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (dist2 <= 36) {
                    color = make_argb(255, 255, 255, 255);
                    if (dist2 >= 28) {
                        color = make_argb(255, 220, 224, 232);
                    }
                }
            }

            // Two film reels on top of projector (📽️) in dark graphite (#18181B)
            int d_reel1 = (x - 10) * (x - 10) + (y - 10) * (y - 10);
            int d_reel2 = (x - 19) * (x - 19) + (y - 10) * (y - 10);
            if ((d_reel1 <= 16 && d_reel1 >= 3) || (d_reel2 <= 16 && d_reel2 >= 3)) {
                color = make_argb(255, 24, 24, 27);
            }

            // Projector body (6..21, 14..23)
            if (x >= 6 && x <= 21 && y >= 14 && y <= 23) {
                color = make_argb(255, 24, 24, 27);
                // Red REC indicator LED on projector body
                if ((x - 11) * (x - 11) + (y - 18) * (y - 18) <= 3) {
                    color = make_argb(255, 255, 59, 48);
                }
            }

            // Projector lens cone (22..26, 15..22) in Apple Blue (#0A84FF)
            if (x >= 22 && x <= 26 && y >= 15 && y <= 22) {
                color = make_argb(255, 10, 132, 255);
            }

            // Live status badge dot at bottom-right (center 25, 25)
            if (include_status_dot) {
                int d_dot = (x - 25) * (x - 25) + (y - 25) * (y - 25);
                if (d_dot <= 25) {
                    color = make_argb(255, dot_r, dot_g, dot_b);
                } else if (d_dot <= 36) {
                    color = make_argb(255, 255, 255, 255);
                }
            }

            px[y * kSize + x] = color;
        }
    }

    HBITMAP hMask = CreateBitmap(kSize, kSize, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);
    DeleteObject(hMask);
    DeleteObject(hColor);
    return hIcon ? hIcon : LoadIcon(nullptr, IDI_APPLICATION);
}
#endif

}  // namespace

TrayController::TrayController() = default;

TrayController::~TrayController() {
    shutdown();
}

bool TrayController::initialize(uint64_t owner_hwnd, RecordingState initial_state) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        owner_hwnd_ = owner_hwnd;
        initialized_ = true;
    }
    update_state(initial_state);

#ifdef _WIN32
    if (owner_hwnd != 0) {
        HICON app_icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        if (!app_icon) app_icon = create_projector_app_icon(initial_state, false);
        SendMessageW(reinterpret_cast<HWND>(owner_hwnd), WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(app_icon));
        SendMessageW(reinterpret_cast<HWND>(owner_hwnd), WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(app_icon));

        HICON tray_icon = create_projector_app_icon(initial_state, true);
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = reinterpret_cast<HWND>(owner_hwnd);
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = kWmTrayCallback;
        nid.hIcon = tray_icon;
        std::wstring wtip = utf8_to_wide(tooltip_text());
        std::wcsncpy(nid.szTip, wtip.c_str(), sizeof(nid.szTip) / sizeof(wchar_t) - 1);
        Shell_NotifyIconW(NIM_ADD, &nid);
        DestroyIcon(tray_icon);
        WTSRegisterSessionNotification(reinterpret_cast<HWND>(owner_hwnd), NOTIFY_FOR_THIS_SESSION);
    }
#endif
    return true;
}

void TrayController::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_) return;
#ifdef _WIN32
    if (owner_hwnd_ != 0) {
        WTSUnRegisterSessionNotification(reinterpret_cast<HWND>(owner_hwnd_));
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = reinterpret_cast<HWND>(owner_hwnd_);
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
    }
#endif
    initialized_ = false;
}

void TrayController::update_state(RecordingState state, const std::string& status_detail) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = state;
    std::string state_label;
    switch (state) {
        case RecordingState::Idle: state_label = "未录制"; break;
        case RecordingState::BackgroundRecording: state_label = "后台录制中"; break;
        case RecordingState::ManualRecording: state_label = "手动录制中 (REC)"; break;
        case RecordingState::Paused: state_label = "已暂停"; break;
        case RecordingState::Error: state_label = "异常"; break;
        case RecordingState::LowDiskSpace: state_label = "磁盘空间不足"; break;
    }
    tooltip_ = "📽️ Gamers Recorder · " + state_label;
    if (!status_detail.empty()) {
        tooltip_ += " (" + status_detail + ")";
    }

#ifdef _WIN32
    if (initialized_ && owner_hwnd_ != 0) {
        HICON tray_icon = create_projector_app_icon(state, true);
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = reinterpret_cast<HWND>(owner_hwnd_);
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_TIP | NIF_ICON;
        nid.hIcon = tray_icon;
        std::wstring wtip = utf8_to_wide(tooltip_);
        std::wcsncpy(nid.szTip, wtip.c_str(), sizeof(nid.szTip) / sizeof(wchar_t) - 1);
        Shell_NotifyIconW(NIM_MODIFY, &nid);
        DestroyIcon(tray_icon);
    }
#endif
}

RecordingState TrayController::state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

std::string TrayController::tooltip_text() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return tooltip_;
}

std::vector<TrayMenuItem> TrayController::build_context_menu_items() const {
    std::lock_guard<std::mutex> lock(mutex_);
    bool is_rec = (state_ == RecordingState::BackgroundRecording || state_ == RecordingState::ManualRecording);
    bool is_paused = (state_ == RecordingState::Paused);
    return {
        {TrayMenuCommand::OpenReplay, "打开回放与剪辑", true},
        {TrayMenuCommand::ToggleFloatingHud, "悬浮控制面板\tCtrl+Shift+Space", true},
        {TrayMenuCommand::ToggleRecording, is_rec ? "停止手动录制\tCtrl+F11" : "开始手动录制\tCtrl+F11", true},
        {TrayMenuCommand::TogglePauseResume, is_paused ? "恢复录制\tCtrl+Shift+F10" : "暂停录制\tCtrl+Shift+F10", is_rec || is_paused},
        {TrayMenuCommand::SaveRecentClip, "保存最近 30 秒\tCtrl+Shift+F11", true},
        {TrayMenuCommand::AddMarker, "添加时间轴标记\tCtrl+F12", true},
        {TrayMenuCommand::TakeScreenshot, "屏幕截图\tCtrl+Shift+S", true},
        {TrayMenuCommand::OpenRecordingsManager, "媒体库", true},
        {TrayMenuCommand::OpenSettings, "偏好设置", true},
        {TrayMenuCommand::ExitApp, "退出 Gamers Recorder", true}
    };
}

void TrayController::show_context_menu(int32_t screen_x, int32_t screen_y) {
#ifdef _WIN32
    if (owner_hwnd_ == 0) return;
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;
    auto items = build_context_menu_items();
    for (const auto& item : items) {
        if (item.command == TrayMenuCommand::OpenRecordingsManager || item.command == TrayMenuCommand::ExitApp) {
            AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        }
        UINT flags = MF_STRING | (item.enabled ? MF_ENABLED : MF_GRAYED);
        std::wstring wlabel = utf8_to_wide(item.label);
        AppendMenuW(hMenu, flags, static_cast<UINT_PTR>(item.command), wlabel.c_str());
    }
    SetForegroundWindow(reinterpret_cast<HWND>(owner_hwnd_));
    UINT selected = TrackPopupMenu(
        hMenu, TPM_RETURNCMD | TPM_NONOTIFY, screen_x, screen_y, 0, reinterpret_cast<HWND>(owner_hwnd_), nullptr);
    DestroyMenu(hMenu);
    if (selected != 0) {
        dispatch_command(static_cast<TrayMenuCommand>(selected));
    }
#else
    (void)screen_x;
    (void)screen_y;
#endif
}

void TrayController::dispatch_command(TrayMenuCommand cmd) {
    CommandCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = command_cb_;
    }
    if (cb) {
        cb(cmd);
    }
}

bool TrayController::show_balloon_notification(const std::string& title, const std::string& body, bool is_warning) {
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_ || owner_hwnd_ == 0) return true;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = reinterpret_cast<HWND>(owner_hwnd_);
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = is_warning ? NIIF_WARNING : NIIF_INFO;
    std::wstring wtitle = utf8_to_wide(title);
    std::wstring wbody = utf8_to_wide(body);
    std::wcsncpy(nid.szInfoTitle, wtitle.c_str(), sizeof(nid.szInfoTitle) / sizeof(wchar_t) - 1);
    std::wcsncpy(nid.szInfo, wbody.c_str(), sizeof(nid.szInfo) / sizeof(wchar_t) - 1);
    return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE;
#else
    (void)title;
    (void)body;
    (void)is_warning;
    return true;
#endif
}

bool TrayController::set_windows_autostart(bool enabled, const std::string& exe_path) {
#ifdef _WIN32
    HKEY hKey = nullptr;
    const char* run_subkey = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    if (RegOpenKeyExA(HKEY_CURRENT_USER, run_subkey, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enabled) {
        char path_buf[MAX_PATH] = {0};
        std::string cmd = exe_path;
        if (cmd.empty()) {
            GetModuleFileNameA(nullptr, path_buf, MAX_PATH);
            cmd = std::string("\"") + path_buf + "\" --minimized";
        }
        ok = (RegSetValueExA(hKey, kAppName, 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(cmd.c_str()),
                             static_cast<DWORD>(cmd.size() + 1)) == ERROR_SUCCESS);
    } else {
        LSTATUS st = RegDeleteValueA(hKey, kAppName);
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
#else
    (void)enabled;
    (void)exe_path;
    return true;
#endif
}

bool TrayController::is_windows_autostart_enabled() {
#ifdef _WIN32
    HKEY hKey = nullptr;
    const char* run_subkey = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    if (RegOpenKeyExA(HKEY_CURRENT_USER, run_subkey, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    char buf[MAX_PATH] = {0};
    DWORD sz = sizeof(buf);
    bool exists = (RegQueryValueExA(hKey, kAppName, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
#else
    return true;
#endif
}

void TrayController::set_command_callback(CommandCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    command_cb_ = std::move(cb);
}

void TrayController::set_session_lock_callback(SessionLockCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    lock_cb_ = std::move(cb);
}

void TrayController::notify_session_lock_state(bool locked) {
    SessionLockCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = lock_cb_;
    }
    if (cb) {
        cb(locked);
    }
}

}  // namespace gamers_recorder
