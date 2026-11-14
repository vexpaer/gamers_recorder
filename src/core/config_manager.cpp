#include "gamers_recorder/core/config_manager.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace gamers_recorder {

namespace {
// Standard Win32 VK codes used for default hotkeys
constexpr uint32_t kVkSpace = 0x20;
constexpr uint32_t kVkS = 0x53;
constexpr uint32_t kVkF10 = 0x79;
constexpr uint32_t kVkF11 = 0x7A;
constexpr uint32_t kVkF12 = 0x7B;
}  // namespace

std::string HotkeyCombo::to_display_string() const {
    std::string out;
    if (ctrl) out += "Ctrl + ";
    if (shift) out += "Shift + ";
    if (alt) out += "Alt + ";
    if (win) out += "Win + ";
    out += key_name.empty() ? ("VK_" + std::to_string(vk_code)) : key_name;
    return out;
}

bool HotkeyCombo::operator==(const HotkeyCombo& other) const {
    return ctrl == other.ctrl &&
           shift == other.shift &&
           alt == other.alt &&
           win == other.win &&
           vk_code == other.vk_code &&
           key_name == other.key_name;
}

ConfigManager::ConfigManager() : ConfigManager("config.json") {}

ConfigManager::ConfigManager(std::filesystem::path config_path)
    : config_path_(std::move(config_path)) {
    config_.hotkeys = default_hotkeys();
}

std::map<HotkeyAction, std::vector<HotkeyCombo>> ConfigManager::default_hotkeys() {
    std::map<HotkeyAction, std::vector<HotkeyCombo>> defaults;
    // Section 5 Table:
    // Start / Stop manual recording: Ctrl + F11
    defaults[HotkeyAction::ToggleManualRecording] = {
        HotkeyCombo{true, false, false, false, kVkF11, "F11"}
    };
    // Add timeline marker: Ctrl + F12
    defaults[HotkeyAction::AddTimelineMarker] = {
        HotkeyCombo{true, false, false, false, kVkF12, "F12"}
    };
    // Save last 30 seconds: Ctrl + Shift + F11
    defaults[HotkeyAction::SaveLast30Seconds] = {
        HotkeyCombo{true, true, false, false, kVkF11, "F11"}
    };
    // Save last 5 minutes: Ctrl + Shift + F12
    defaults[HotkeyAction::SaveLast5Minutes] = {
        HotkeyCombo{true, true, false, false, kVkF12, "F12"}
    };
    // Show / Hide floating HUD: Ctrl + Shift + Space
    defaults[HotkeyAction::ToggleFloatingHud] = {
        HotkeyCombo{true, true, false, false, kVkSpace, "Space"}
    };
    // Pause / Resume recording: Ctrl + Shift + F10
    defaults[HotkeyAction::TogglePauseResume] = {
        HotkeyCombo{true, true, false, false, kVkF10, "F10"}
    };
    // Screenshot: Ctrl + Shift + S
    defaults[HotkeyAction::TakeScreenshot] = {
        HotkeyCombo{true, true, false, false, kVkS, "S"}
    };
    return defaults;
}

bool ConfigManager::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!std::filesystem::exists(config_path_)) {
        return false;
    }
    std::ifstream ifs(config_path_, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    try {
        JsonValue root = JsonValue::parse(oss.str());
        config_ = from_json(root);
        return true;
    } catch (...) {
        return false;
    }
}

bool ConfigManager::save() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (config_path_.has_parent_path() && !config_path_.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(config_path_.parent_path(), ec);
    }
    std::ofstream ofs(config_path_, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    JsonValue root = to_json(config_);
    ofs << root.dump(2) << "\n";
    return ofs.good();
}

GlobalConfig ConfigManager::get_config() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}

void ConfigManager::update_config(const GlobalConfig& cfg) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = cfg;
}

void ConfigManager::reset_hotkeys_to_default() {
    std::lock_guard<std::mutex> lock(mutex_);
    config_.hotkeys = default_hotkeys();
}

void ConfigManager::bind_hotkey(HotkeyAction action, const HotkeyCombo& combo, bool append) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& list = config_.hotkeys[action];
    if (!append) {
        list.clear();
    }
    if (std::find(list.begin(), list.end(), combo) == list.end()) {
        list.push_back(combo);
    }
}

std::vector<HotkeyConflict> ConfigManager::detect_hotkey_conflicts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<HotkeyConflict> conflicts;
    std::vector<std::pair<HotkeyAction, HotkeyCombo>> all_bindings;
    for (const auto& [action, combos] : config_.hotkeys) {
        for (const auto& c : combos) {
            all_bindings.emplace_back(action, c);
        }
    }
    for (size_t i = 0; i < all_bindings.size(); ++i) {
        for (size_t j = i + 1; j < all_bindings.size(); ++j) {
            if (all_bindings[i].first != all_bindings[j].first &&
                all_bindings[i].second == all_bindings[j].second) {
                conflicts.push_back(HotkeyConflict{
                    all_bindings[i].second,
                    all_bindings[i].first,
                    all_bindings[j].first
                });
            }
        }
    }
    return conflicts;
}

std::string ConfigManager::normalize_exe_name(const std::string& exe_name) {
    std::string out = exe_name;
    auto slash = out.find_last_of("/\\");
    if (slash != std::string::npos) {
        out = out.substr(slash + 1);
    }
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

void ConfigManager::set_app_profile(const AppProfile& profile) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = normalize_exe_name(profile.exe_name);
    AppProfile normalized = profile;
    normalized.exe_name = key;
    config_.app_profiles[key] = normalized;
}

void ConfigManager::remove_app_profile(const std::string& exe_name) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_.app_profiles.erase(normalize_exe_name(exe_name));
}

std::optional<AppProfile> ConfigManager::get_app_profile(const std::string& exe_name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = normalize_exe_name(exe_name);
    auto it = config_.app_profiles.find(key);
    if (it != config_.app_profiles.end()) {
        return it->second;
    }
    return std::nullopt;
}

AppProfile ConfigManager::resolve_effective_profile(const std::string& active_exe_name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string key = normalize_exe_name(active_exe_name);
    auto it = config_.app_profiles.find(key);
    if (it != config_.app_profiles.end()) {
        return it->second;
    }
    AppProfile fallback;
    fallback.exe_name = key;
    fallback.display_name = active_exe_name;
    fallback.mode = config_.recording_mode;
    fallback.buffer_duration_sec = config_.buffer_duration_sec;
    fallback.max_disk_bytes = config_.max_cache_bytes;
    fallback.quality = config_.quality;
    fallback.resolution = config_.resolution;
    fallback.fps = config_.frame_rate;
    fallback.custom_bitrate_kbps = config_.video_bitrate_kbps;
    fallback.record_system_audio = config_.audio.system_output.enabled;
    fallback.record_microphone = config_.audio.microphone_input.enabled;
    fallback.capture_target = config_.capture_target.type;
    return fallback;
}

JsonValue ConfigManager::to_json(const GlobalConfig& cfg) {
    JsonValue root = JsonValue::make_object();
    root["recording_mode"] = to_string(cfg.recording_mode);
    root["buffer_duration_sec"] = cfg.buffer_duration_sec;
    root["max_cache_bytes"] = cfg.max_cache_bytes;
    root["manual_max_disk_bytes"] = cfg.manual_max_disk_bytes;
    root["low_disk_space_threshold_bytes"] = cfg.low_disk_space_threshold_bytes;
    root["segment_duration_ms"] = cfg.segment_duration_ms;

    JsonValue target = JsonValue::make_object();
    target["type"] = to_string(cfg.capture_target.type);
    target["monitor_index"] = cfg.capture_target.monitor_index;
    target["window_handle"] = cfg.capture_target.window_handle;
    target["window_title"] = cfg.capture_target.window_title;
    target["exe_name"] = cfg.capture_target.exe_name;
    target["region_x"] = cfg.capture_target.region.x;
    target["region_y"] = cfg.capture_target.region.y;
    target["region_width"] = cfg.capture_target.region.width;
    target["region_height"] = cfg.capture_target.region.height;
    root["capture_target"] = target;

    root["resolution"] = to_string(cfg.resolution);
    root["frame_rate"] = static_cast<uint32_t>(cfg.frame_rate);
    root["video_codec"] = to_string(cfg.video_codec);
    root["encoder_backend"] = to_string(cfg.encoder_backend);
    root["allow_software_fallback"] = cfg.allow_software_fallback;
    root["quality"] = to_string(cfg.quality);
    root["bitrate_mode"] = (cfg.bitrate_mode == BitrateMode::Manual) ? "Manual" : "Auto";
    root["video_bitrate_kbps"] = cfg.video_bitrate_kbps;
    root["hdr_enabled"] = cfg.hdr_enabled;
    root["capture_cursor"] = cfg.capture_cursor;

    JsonValue audio = JsonValue::make_object();
    audio["system_enabled"] = cfg.audio.system_output.enabled;
    audio["system_volume"] = static_cast<double>(cfg.audio.system_output.volume);
    audio["system_device_id"] = cfg.audio.system_output.device_id;
    audio["system_device_name"] = cfg.audio.system_output.device_name;
    audio["mic_enabled"] = cfg.audio.microphone_input.enabled;
    audio["mic_volume"] = static_cast<double>(cfg.audio.microphone_input.volume);
    audio["mic_device_id"] = cfg.audio.microphone_input.device_id;
    audio["mic_device_name"] = cfg.audio.microphone_input.device_name;
    audio["bitrate_kbps"] = cfg.audio.bitrate_kbps;
    audio["sample_rate_hz"] = cfg.audio.sample_rate_hz;
    audio["game_audio_only"] = cfg.audio.game_audio_only;
    audio["mic_force_mono"] = cfg.audio.mic_force_mono;
    audio["mic_auto_gain"] = cfg.audio.mic_auto_gain;
    root["audio"] = audio;

    JsonValue hud = JsonValue::make_object();
    hud["opacity"] = static_cast<double>(cfg.hud.opacity);
    hud["corner_radius_px"] = cfg.hud.corner_radius_px;
    hud["always_on_top"] = cfg.hud.always_on_top;
    hud["pos_x"] = cfg.hud.pos_x;
    hud["pos_y"] = cfg.hud.pos_y;
    hud["expanded_mode"] = cfg.hud.expanded_mode;
    hud["auto_hide"] = cfg.hud.auto_hide;
    hud["auto_hide_seconds"] = cfg.hud.auto_hide_seconds;
    hud["mouse_click_through"] = cfg.hud.mouse_click_through;
    hud["exclude_from_capture"] = cfg.hud.exclude_from_capture;
    hud["full_screen_dim_overlay"] = cfg.hud.full_screen_dim_overlay;
    hud["backdrop_dim_opacity"] = static_cast<double>(cfg.hud.backdrop_dim_opacity);
    hud["show_rec_corner_badge"] = cfg.hud.show_rec_corner_badge;
    root["hud"] = hud;

    root["clip_suggest_pre_ms"] = cfg.clip_suggest_pre_ms;
    root["clip_suggest_post_ms"] = cfg.clip_suggest_post_ms;
    root["media_library_dir"] = cfg.media_library_dir;
    root["screenshot_dir"] = cfg.screenshot_dir;
    root["screenshot_format"] = to_string(cfg.screenshot_format);
    root["auto_cleanup_enabled"] = cfg.auto_cleanup_enabled;
    root["lan_share_port"] = static_cast<uint32_t>(cfg.lan_share_port);
    root["cloud_share_endpoint"] = cfg.cloud_share_endpoint;
    root["share_link_expiry_hours"] = cfg.share_link_expiry_hours;
    root["start_with_windows"] = cfg.start_with_windows;
    root["minimize_to_tray_on_close"] = cfg.minimize_to_tray_on_close;
    root["pause_on_lock_screen"] = cfg.pause_on_lock_screen;
    root["show_hotkey_notifications"] = cfg.show_hotkey_notifications;
    root["ui_scale"] = static_cast<double>(cfg.ui_scale);

    JsonValue hotkeys_obj = JsonValue::make_object();
    for (const auto& [action, combos] : cfg.hotkeys) {
        JsonValue arr = JsonValue::make_array();
        for (const auto& c : combos) {
            JsonValue item = JsonValue::make_object();
            item["ctrl"] = c.ctrl;
            item["shift"] = c.shift;
            item["alt"] = c.alt;
            item["win"] = c.win;
            item["vk_code"] = c.vk_code;
            item["key_name"] = c.key_name;
            arr.push_back(item);
        }
        hotkeys_obj[to_string(action)] = arr;
    }
    root["hotkeys"] = hotkeys_obj;

    JsonValue profiles_obj = JsonValue::make_object();
    for (const auto& [exe, p] : cfg.app_profiles) {
        JsonValue item = JsonValue::make_object();
        item["exe_name"] = p.exe_name;
        item["display_name"] = p.display_name;
        item["mode"] = to_string(p.mode);
        item["buffer_duration_sec"] = p.buffer_duration_sec;
        item["max_disk_bytes"] = p.max_disk_bytes;
        item["quality"] = to_string(p.quality);
        item["resolution"] = to_string(p.resolution);
        item["fps"] = static_cast<uint32_t>(p.fps);
        item["custom_bitrate_kbps"] = p.custom_bitrate_kbps;
        item["record_system_audio"] = p.record_system_audio;
        item["record_microphone"] = p.record_microphone;
        item["capture_target"] = to_string(p.capture_target);
        profiles_obj[exe] = item;
    }
    root["app_profiles"] = profiles_obj;

    return root;
}

GlobalConfig ConfigManager::from_json(const JsonValue& root) {
    GlobalConfig cfg;
    cfg.hotkeys = default_hotkeys();
    if (!root.is_object()) return cfg;

    cfg.recording_mode = recording_mode_from_string(root["recording_mode"].as_string("Off"));
    cfg.buffer_duration_sec = static_cast<uint32_t>(root["buffer_duration_sec"].as_uint64(1800));
    cfg.max_cache_bytes = root["max_cache_bytes"].as_uint64(10ULL * 1024 * 1024 * 1024);
    cfg.manual_max_disk_bytes = root["manual_max_disk_bytes"].as_uint64(50ULL * 1024 * 1024 * 1024);
    cfg.low_disk_space_threshold_bytes = root["low_disk_space_threshold_bytes"].as_uint64(2ULL * 1024 * 1024 * 1024);
    cfg.segment_duration_ms = static_cast<uint32_t>(root["segment_duration_ms"].as_uint64(2000));

    if (root.contains("capture_target")) {
        const auto& t = root["capture_target"];
        cfg.capture_target.type = capture_target_from_string(t["type"].as_string("EntireMonitor"));
        cfg.capture_target.monitor_index = static_cast<int32_t>(t["monitor_index"].as_int64(0));
        cfg.capture_target.window_handle = t["window_handle"].as_uint64(0);
        cfg.capture_target.window_title = t["window_title"].as_string();
        cfg.capture_target.exe_name = t["exe_name"].as_string();
        cfg.capture_target.region.x = static_cast<int32_t>(t["region_x"].as_int64(0));
        cfg.capture_target.region.y = static_cast<int32_t>(t["region_y"].as_int64(0));
        cfg.capture_target.region.width = static_cast<int32_t>(t["region_width"].as_int64(1920));
        cfg.capture_target.region.height = static_cast<int32_t>(t["region_height"].as_int64(1080));
    }

    cfg.resolution = resolution_from_string(root["resolution"].as_string("1080p"));
    uint32_t fps_val = static_cast<uint32_t>(root["frame_rate"].as_uint64(60));
    if (fps_val == 30) cfg.frame_rate = FrameRatePreset::FPS30;
    else if (fps_val == 120) cfg.frame_rate = FrameRatePreset::FPS120;
    else cfg.frame_rate = FrameRatePreset::FPS60;

    cfg.video_codec = video_codec_from_string(root["video_codec"].as_string("H.264"));
    cfg.encoder_backend = encoder_backend_from_string(root["encoder_backend"].as_string("Auto"));
    cfg.allow_software_fallback = root["allow_software_fallback"].as_bool(false);
    cfg.quality = quality_from_string(root["quality"].as_string("High"));
    cfg.bitrate_mode = (root["bitrate_mode"].as_string("Auto") == "Manual") ? BitrateMode::Manual : BitrateMode::Auto;
    cfg.video_bitrate_kbps = static_cast<uint32_t>(root["video_bitrate_kbps"].as_uint64(20000));
    cfg.hdr_enabled = root["hdr_enabled"].as_bool(false);
    cfg.capture_cursor = root["capture_cursor"].as_bool(true);

    if (root.contains("audio")) {
        const auto& a = root["audio"];
        cfg.audio.system_output.enabled = a["system_enabled"].as_bool(true);
        cfg.audio.system_output.volume = static_cast<float>(a["system_volume"].as_double(1.0));
        cfg.audio.system_output.device_id = a["system_device_id"].as_string("default");
        cfg.audio.system_output.device_name = a["system_device_name"].as_string("Default System Output");
        cfg.audio.microphone_input.enabled = a["mic_enabled"].as_bool(false);
        cfg.audio.microphone_input.volume = static_cast<float>(a["mic_volume"].as_double(1.0));
        cfg.audio.microphone_input.device_id = a["mic_device_id"].as_string("default");
        cfg.audio.microphone_input.device_name = a["mic_device_name"].as_string("Default Microphone");
        cfg.audio.bitrate_kbps = static_cast<uint32_t>(a["bitrate_kbps"].as_uint64(160));
        cfg.audio.sample_rate_hz = static_cast<uint32_t>(a["sample_rate_hz"].as_uint64(48000));
        cfg.audio.game_audio_only = a["game_audio_only"].as_bool(true);
        cfg.audio.mic_force_mono = a["mic_force_mono"].as_bool(false);
        cfg.audio.mic_auto_gain = a["mic_auto_gain"].as_bool(true);
    }

    if (root.contains("hud")) {
        const auto& h = root["hud"];
        cfg.hud.opacity = static_cast<float>(h["opacity"].as_double(0.94));
        cfg.hud.corner_radius_px = static_cast<int32_t>(h["corner_radius_px"].as_int64(14));
        cfg.hud.always_on_top = h["always_on_top"].as_bool(true);
        cfg.hud.pos_x = static_cast<int32_t>(h["pos_x"].as_int64(60));
        cfg.hud.pos_y = static_cast<int32_t>(h["pos_y"].as_int64(60));
        cfg.hud.expanded_mode = true;
        cfg.hud.auto_hide = h["auto_hide"].as_bool(false);
        cfg.hud.auto_hide_seconds = static_cast<uint32_t>(h["auto_hide_seconds"].as_uint64(8));
        cfg.hud.mouse_click_through = false;
        cfg.hud.exclude_from_capture = h["exclude_from_capture"].as_bool(true);
        cfg.hud.full_screen_dim_overlay = true;
        cfg.hud.backdrop_dim_opacity = static_cast<float>(h["backdrop_dim_opacity"].as_double(0.72));
        cfg.hud.show_rec_corner_badge = h["show_rec_corner_badge"].as_bool(true);
    }

    cfg.clip_suggest_pre_ms = static_cast<uint32_t>(root["clip_suggest_pre_ms"].as_uint64(15000));
    cfg.clip_suggest_post_ms = static_cast<uint32_t>(root["clip_suggest_post_ms"].as_uint64(15000));
    cfg.media_library_dir = root["media_library_dir"].as_string("./gamers_recorder_media");
    cfg.screenshot_dir = root["screenshot_dir"].as_string("./gamers_recorder_media/screenshots");
    cfg.screenshot_format = image_format_from_string(root["screenshot_format"].as_string("PNG"));
    cfg.auto_cleanup_enabled = root["auto_cleanup_enabled"].as_bool(true);
    cfg.lan_share_port = static_cast<uint16_t>(root["lan_share_port"].as_uint64(47890));
    cfg.cloud_share_endpoint = root["cloud_share_endpoint"].as_string("https://share.gamers-recorder.local/api/v1/upload");
    cfg.share_link_expiry_hours = static_cast<uint32_t>(root["share_link_expiry_hours"].as_uint64(48));
    cfg.start_with_windows = root["start_with_windows"].as_bool(true);
    cfg.minimize_to_tray_on_close = root["minimize_to_tray_on_close"].as_bool(true);
    cfg.pause_on_lock_screen = root["pause_on_lock_screen"].as_bool(true);
    cfg.show_hotkey_notifications = root["show_hotkey_notifications"].as_bool(true);
    cfg.ui_scale = std::clamp(static_cast<float>(root["ui_scale"].as_double(1.0)), 0.75f, 1.60f);

    if (root.contains("hotkeys") && root["hotkeys"].is_object()) {
        cfg.hotkeys.clear();
        for (const auto& [action_str, arr] : root["hotkeys"].as_object()) {
            HotkeyAction act = hotkey_action_from_string(action_str);
            std::vector<HotkeyCombo> combos;
            for (const auto& item : arr.as_array()) {
                HotkeyCombo c;
                c.ctrl = item["ctrl"].as_bool(false);
                c.shift = item["shift"].as_bool(false);
                c.alt = item["alt"].as_bool(false);
                c.win = item["win"].as_bool(false);
                c.vk_code = static_cast<uint32_t>(item["vk_code"].as_uint64(0));
                c.key_name = item["key_name"].as_string();
                combos.push_back(c);
            }
            cfg.hotkeys[act] = std::move(combos);
        }
    }

    if (root.contains("app_profiles") && root["app_profiles"].is_object()) {
        for (const auto& [exe, item] : root["app_profiles"].as_object()) {
            AppProfile p;
            p.exe_name = item["exe_name"].as_string(exe);
            p.display_name = item["display_name"].as_string(exe);
            p.mode = recording_mode_from_string(item["mode"].as_string("Background"));
            p.buffer_duration_sec = static_cast<uint32_t>(item["buffer_duration_sec"].as_uint64(1800));
            p.max_disk_bytes = item["max_disk_bytes"].as_uint64(10ULL * 1024 * 1024 * 1024);
            p.quality = quality_from_string(item["quality"].as_string("High"));
            p.resolution = resolution_from_string(item["resolution"].as_string("1080p"));
            uint32_t p_fps = static_cast<uint32_t>(item["fps"].as_uint64(60));
            p.fps = (p_fps == 30) ? FrameRatePreset::FPS30 : (p_fps == 120 ? FrameRatePreset::FPS120 : FrameRatePreset::FPS60);
            p.custom_bitrate_kbps = static_cast<uint32_t>(item["custom_bitrate_kbps"].as_uint64(20000));
            p.record_system_audio = item["record_system_audio"].as_bool(true);
            p.record_microphone = item["record_microphone"].as_bool(false);
            p.capture_target = capture_target_from_string(item["capture_target"].as_string("SpecificWindow"));
            cfg.app_profiles[exe] = p;
        }
    }

    return cfg;
}

}  // namespace gamers_recorder
