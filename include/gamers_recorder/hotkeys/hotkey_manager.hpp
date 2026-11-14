#pragma once

#include "gamers_recorder/core/config_manager.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace gamers_recorder {

class HotkeyManager {
public:
    using ActionCallback = std::function<void(HotkeyAction action, const HotkeyCombo& combo)>;
    using NotificationCallback = std::function<void(const std::string& title, const std::string& message)>;

    explicit HotkeyManager(ConfigManager& config_mgr);
    ~HotkeyManager();

    // Section 5 & 12: Register global hotkeys with Win32 RegisterHotKey
    bool register_all(uint64_t target_hwnd = 0);
    void unregister_all();

    bool rebind_action(HotkeyAction action, const HotkeyCombo& combo, bool append = false);
    void restore_defaults();
    std::vector<HotkeyConflict> check_conflicts() const;

    // Dispatches a Win32 WM_HOTKEY id or simulated hotkey trigger
    bool handle_hotkey_id(int hotkey_id);
    bool trigger_action(HotkeyAction action);

    void set_action_callback(ActionCallback cb);
    void set_notification_callback(NotificationCallback cb);

    size_t registered_binding_count() const;

private:
    ConfigManager& config_mgr_;
    mutable std::mutex mutex_;
    uint64_t hwnd_ = 0;
    std::map<int, std::pair<HotkeyAction, HotkeyCombo>> id_to_action_;
    ActionCallback action_cb_;
    NotificationCallback notify_cb_;
};

}  // namespace gamers_recorder
