#pragma once

#include "gamers_recorder/core/json.hpp"
#include "gamers_recorder/core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace gamers_recorder {

struct HotkeyCombo {
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    bool win = false;
    uint32_t vk_code = 0;       // Win32 Virtual-Key code
    std::string key_name;       // e.g. "F11", "Space", "S"

    std::string to_display_string() const;
    bool operator==(const HotkeyCombo& other) const;
};

struct HotkeyConflict {
    HotkeyCombo combo;
    HotkeyAction first_action;
    HotkeyAction second_action;
};

struct GlobalConfig {
    // Section 3.1 & 14.3: Recording Mode & Buffer Limits (Off by default on first launch)
    RecordingMode recording_mode = RecordingMode::Off;
    uint32_t buffer_duration_sec = 1800;                     // 30 minutes
    uint64_t max_cache_bytes = 10ULL * 1024 * 1024 * 1024;   // 10 GB
    uint64_t manual_max_disk_bytes = 50ULL * 1024 * 1024 * 1024; // 50 GB limit for manual
    uint64_t low_disk_space_threshold_bytes = 2ULL * 1024 * 1024 * 1024; // 2 GB warning
    uint32_t segment_duration_ms = 2000;                     // 2-second segments (Section 12.3)

    // Section 3.2 & 3.3: Capture & Video Settings
    CaptureTargetSpec capture_target{};
    ResolutionPreset resolution = ResolutionPreset::P1080;
    FrameRatePreset frame_rate = FrameRatePreset::FPS60;
    VideoCodec video_codec = VideoCodec::H264;
    HardwareEncoderBackend encoder_backend = HardwareEncoderBackend::Auto;
    bool allow_software_fallback = false;                    // Section 12.2: false by default
    QualityPreset quality = QualityPreset::High;
    BitrateMode bitrate_mode = BitrateMode::Auto;
    uint32_t video_bitrate_kbps = 20000;                     // ~20 Mbps default (Section 14.3)
    bool hdr_enabled = false;
    bool capture_cursor = true;

    // Section 13: Audio Settings
    AudioSettings audio{};

    // Section 6: Floating HUD Settings
    FloatingHudSettings hud{};

    // Section 7.2: Clip Editor Defaults
    uint32_t clip_suggest_pre_ms = 15000;
    uint32_t clip_suggest_post_ms = 15000;

    // Section 8 & 9.4: Storage & Screenshot Settings
    std::string media_library_dir = "./gamers_recorder_media";
    std::string screenshot_dir = "./gamers_recorder_media/screenshots";
    ImageFormat screenshot_format = ImageFormat::PNG;
    bool auto_cleanup_enabled = true;

    // Section 10: Sharing Settings
    uint16_t lan_share_port = 47890;
    std::string cloud_share_endpoint = "https://share.gamers-recorder.local/api/v1/upload";
    uint32_t share_link_expiry_hours = 48;                   // Default 48 hours

    // Section 11 & 15: System & Privacy Behavior & UI Scale
    bool start_with_windows = true;
    bool minimize_to_tray_on_close = true;
    bool pause_on_lock_screen = true;
    bool show_hotkey_notifications = true;
    float ui_scale = 1.0f;

    // Section 5: Global Hotkeys (supports multiple bindings per action)
    std::map<HotkeyAction, std::vector<HotkeyCombo>> hotkeys;

    // Section 3.4 & 15: Application-specific settings
    std::map<std::string, AppProfile> app_profiles;
};

class ConfigManager {
public:
    ConfigManager();
    explicit ConfigManager(std::filesystem::path config_path);

    bool load();
    bool save() const;

    GlobalConfig get_config() const;
    void update_config(const GlobalConfig& cfg);

    // Hotkey helpers (Section 5)
    static std::map<HotkeyAction, std::vector<HotkeyCombo>> default_hotkeys();
    void reset_hotkeys_to_default();
    void bind_hotkey(HotkeyAction action, const HotkeyCombo& combo, bool append = false);
    std::vector<HotkeyConflict> detect_hotkey_conflicts() const;

    // Application profile helpers (Section 3.4)
    void set_app_profile(const AppProfile& profile);
    void remove_app_profile(const std::string& exe_name);
    std::optional<AppProfile> get_app_profile(const std::string& exe_name) const;
    AppProfile resolve_effective_profile(const std::string& active_exe_name) const;

    std::filesystem::path config_path() const { return config_path_; }

    static JsonValue to_json(const GlobalConfig& cfg);
    static GlobalConfig from_json(const JsonValue& root);

private:
    static std::string normalize_exe_name(const std::string& exe_name);

    mutable std::mutex mutex_;
    std::filesystem::path config_path_;
    GlobalConfig config_;
};

}  // namespace gamers_recorder
