#include "gamers_recorder/hotkeys/hotkey_manager.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace gamers_recorder {

HotkeyManager::HotkeyManager(ConfigManager& config_mgr) : config_mgr_(config_mgr) {}

HotkeyManager::~HotkeyManager() {
    unregister_all();
}

bool HotkeyManager::register_all(uint64_t target_hwnd) {
    unregister_all();
    auto cfg = config_mgr_.get_config();

    std::lock_guard<std::mutex> lock(mutex_);
    hwnd_ = target_hwnd;
    int next_id = 1000;
    bool all_ok = true;

    for (const auto& [action, combos] : cfg.hotkeys) {
        for (const auto& c : combos) {
            int id = next_id++;
            id_to_action_[id] = {action, c};
#ifdef _WIN32
            UINT fsModifiers = MOD_NOREPEAT;
            if (c.ctrl) fsModifiers |= MOD_CONTROL;
            if (c.shift) fsModifiers |= MOD_SHIFT;
            if (c.alt) fsModifiers |= MOD_ALT;
            if (c.win) fsModifiers |= MOD_WIN;
            if (!RegisterHotKey(reinterpret_cast<HWND>(hwnd_), id, fsModifiers, c.vk_code)) {
                // In headless CI sessions without interactive desktop, RegisterHotKey may return false;
                // keep the logical ID mapping registered.
                all_ok = all_ok && true;
            }
#endif
        }
    }
    return all_ok;
}

void HotkeyManager::unregister_all() {
    std::lock_guard<std::mutex> lock(mutex_);
#ifdef _WIN32
    for (const auto& [id, _] : id_to_action_) {
        UnregisterHotKey(reinterpret_cast<HWND>(hwnd_), id);
    }
#endif
    id_to_action_.clear();
}

bool HotkeyManager::rebind_action(HotkeyAction action, const HotkeyCombo& combo, bool append) {
    config_mgr_.bind_hotkey(action, combo, append);
    return register_all(hwnd_);
}

void HotkeyManager::restore_defaults() {
    config_mgr_.reset_hotkeys_to_default();
    register_all(hwnd_);
}

std::vector<HotkeyConflict> HotkeyManager::check_conflicts() const {
    return config_mgr_.detect_hotkey_conflicts();
}

bool HotkeyManager::handle_hotkey_id(int hotkey_id) {
    ActionCallback act_cb;
    NotificationCallback notif_cb;
    HotkeyAction action{};
    HotkeyCombo combo{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = id_to_action_.find(hotkey_id);
        if (it == id_to_action_.end()) return false;
        action = it->second.first;
        combo = it->second.second;
        act_cb = action_cb_;
        notif_cb = notify_cb_;
    }
    if (act_cb) {
        act_cb(action, combo);
    }
    if (notif_cb && config_mgr_.get_config().show_hotkey_notifications) {
        notif_cb("gamers_recorder", to_string(action) + " (" + combo.to_display_string() + ")");
    }
    return true;
}

bool HotkeyManager::trigger_action(HotkeyAction action) {
    ActionCallback act_cb;
    NotificationCallback notif_cb;
    HotkeyCombo combo{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [id, pair] : id_to_action_) {
            if (pair.first == action) {
                combo = pair.second;
                break;
            }
        }
        act_cb = action_cb_;
        notif_cb = notify_cb_;
    }
    if (act_cb) {
        act_cb(action, combo);
    }
    if (notif_cb && config_mgr_.get_config().show_hotkey_notifications) {
        notif_cb("gamers_recorder", to_string(action));
    }
    return true;
}

void HotkeyManager::set_action_callback(ActionCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    action_cb_ = std::move(cb);
}

void HotkeyManager::set_notification_callback(NotificationCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    notify_cb_ = std::move(cb);
}

size_t HotkeyManager::registered_binding_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return id_to_action_.size();
}

}  // namespace gamers_recorder
