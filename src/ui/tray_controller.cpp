#include "gamers_recorder/ui/tray_controller.hpp"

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
        NOTIFYICONDATAA nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = reinterpret_cast<HWND>(owner_hwnd);
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = kWmTrayCallback;
        nid.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
        std::strncpy(nid.szTip, tooltip_text().c_str(), sizeof(nid.szTip) - 1);
        Shell_NotifyIconA(NIM_ADD, &nid);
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
        NOTIFYICONDATAA nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = reinterpret_cast<HWND>(owner_hwnd_);
        nid.uID = kTrayIconId;
        Shell_NotifyIconA(NIM_DELETE, &nid);
    }
#endif
    initialized_ = false;
}

void TrayController::update_state(RecordingState state, const std::string& status_detail) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_ = state;
    std::string state_label;
    switch (state) {
        case RecordingState::Idle: state_label = "Idle (Recording Off)"; break;
        case RecordingState::BackgroundRecording: state_label = "Background Recording Active"; break;
        case RecordingState::ManualRecording: state_label = "Manual Recording Active"; break;
        case RecordingState::Paused: state_label = "Recording Paused"; break;
        case RecordingState::Error: state_label = "Error"; break;
        case RecordingState::LowDiskSpace: state_label = "Warning: Low Disk Space"; break;
    }
    tooltip_ = "gamers_recorder - " + state_label;
    if (!status_detail.empty()) {
        tooltip_ += " (" + status_detail + ")";
    }

#ifdef _WIN32
    if (initialized_ && owner_hwnd_ != 0) {
        NOTIFYICONDATAA nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = reinterpret_cast<HWND>(owner_hwnd_);
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_TIP | NIF_ICON;
        nid.hIcon = (state == RecordingState::Error || state == RecordingState::LowDiskSpace)
                        ? LoadIcon(nullptr, IDI_WARNING)
                        : LoadIcon(nullptr, IDI_APPLICATION);
        std::strncpy(nid.szTip, tooltip_.c_str(), sizeof(nid.szTip) - 1);
        Shell_NotifyIconA(NIM_MODIFY, &nid);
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
        {TrayMenuCommand::OpenReplay, "Open Replay", true},
        {TrayMenuCommand::ToggleFloatingHud, "Show / Hide Floating HUD (Ctrl+Shift+Space)", true},
        {TrayMenuCommand::ToggleRecording, is_rec ? "Stop Recording (Ctrl+F11)" : "Start Recording (Ctrl+F11)", true},
        {TrayMenuCommand::TogglePauseResume, is_paused ? "Resume Recording (Ctrl+Shift+F10)" : "Pause Recording (Ctrl+Shift+F10)", is_rec || is_paused},
        {TrayMenuCommand::SaveRecentClip, "Save Recent Clip (Ctrl+Shift+F11)", true},
        {TrayMenuCommand::AddMarker, "Add Timeline Marker (Ctrl+F12)", true},
        {TrayMenuCommand::TakeScreenshot, "Take Screenshot (Ctrl+Shift+S)", true},
        {TrayMenuCommand::OpenRecordingsManager, "Open Recordings & Screenshots Manager", true},
        {TrayMenuCommand::OpenSettings, "Settings", true},
        {TrayMenuCommand::ExitApp, "Exit gamers_recorder", true}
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
            AppendMenuA(hMenu, MF_SEPARATOR, 0, nullptr);
        }
        UINT flags = MF_STRING | (item.enabled ? MF_ENABLED : MF_GRAYED);
        AppendMenuA(hMenu, flags, static_cast<UINT_PTR>(item.command), item.label.c_str());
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
    NOTIFYICONDATAA nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = reinterpret_cast<HWND>(owner_hwnd_);
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = is_warning ? NIIF_WARNING : NIIF_INFO;
    std::strncpy(nid.szInfoTitle, title.c_str(), sizeof(nid.szInfoTitle) - 1);
    std::strncpy(nid.szInfo, body.c_str(), sizeof(nid.szInfo) - 1);
    return Shell_NotifyIconA(NIM_MODIFY, &nid) != FALSE;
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
