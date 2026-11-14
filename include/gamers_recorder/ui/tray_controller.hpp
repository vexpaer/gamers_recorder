#pragma once

#include "gamers_recorder/core/types.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace gamers_recorder {

// Section 11.2: System Tray Right-Click Menu Commands
enum class TrayMenuCommand : uint32_t {
    OpenReplay = 2001,
    ToggleFloatingHud = 2002,
    ToggleRecording = 2003,
    TogglePauseResume = 2004,
    SaveRecentClip = 2005,
    AddMarker = 2006,
    TakeScreenshot = 2007,
    OpenRecordingsManager = 2008,
    OpenSettings = 2009,
    ExitApp = 2010
};

struct TrayMenuItem {
    TrayMenuCommand command;
    std::string label;
    bool enabled = true;
};

class TrayController {
public:
    using CommandCallback = std::function<void(TrayMenuCommand cmd)>;
    using SessionLockCallback = std::function<void(bool is_locked)>;

    TrayController();
    ~TrayController();

    bool initialize(uint64_t owner_hwnd, RecordingState initial_state = RecordingState::BackgroundRecording);
    void shutdown();

    // Section 11.1: Update tray icon & tooltip based on recording state
    void update_state(RecordingState state, const std::string& status_detail = "");
    RecordingState state() const;
    std::string tooltip_text() const;

    // Section 11.2: Build and dispatch context menu items
    std::vector<TrayMenuItem> build_context_menu_items() const;
    void show_context_menu(int32_t screen_x, int32_t screen_y);
    void dispatch_command(TrayMenuCommand cmd);

    // Section 11.3: System notifications for important events & fullscreen hotkey fallback
    bool show_balloon_notification(const std::string& title, const std::string& body, bool is_warning = false);

    // Section 2 & 11.3: Windows Startup registration (HKCU Run, no admin privileges required)
    static bool set_windows_autostart(bool enabled, const std::string& exe_path = "");
    static bool is_windows_autostart_enabled();

    void set_command_callback(CommandCallback cb);
    void set_session_lock_callback(SessionLockCallback cb);
    void notify_session_lock_state(bool locked);

private:
    mutable std::mutex mutex_;
    uint64_t owner_hwnd_ = 0;
    bool initialized_ = false;
    RecordingState state_ = RecordingState::Idle;
    std::string tooltip_;
    CommandCallback command_cb_;
    SessionLockCallback lock_cb_;
};

}  // namespace gamers_recorder
