#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gamers_recorder {

inline constexpr const char* kAppVersion = "0.1.3";
inline constexpr const char* kAppName = "gamers_recorder";
inline constexpr const char* kIpcPipeName = R"(\\.\pipe\gamers_recorder_events)";

// Section 3.1: Recording Modes
enum class RecordingMode {
    Off = 0,
    Background = 1,
    Manual = 2
};

// Section 11.1: System Tray / Runtime Recording States
enum class RecordingState {
    Idle = 0,
    BackgroundRecording = 1,
    ManualRecording = 2,
    Paused = 3,
    Error = 4,
    LowDiskSpace = 5
};

// Section 3.2: Capture Targets
enum class CaptureTargetType {
    EntireMonitor = 0,
    SpecificMonitor = 1,
    MultiMonitorCombined = 2,
    SpecificWindow = 3,
    MouseSelectedWindow = 4,
    ScreenRegion = 5,
    ActiveWindowFollow = 6,
    FullscreenGame = 7
};

// Section 3.3: Resolution Presets
enum class ResolutionPreset {
    P720 = 0,
    P1080 = 1,
    P1440 = 2,
    P2160_4K = 3,
    Original = 4
};

// Section 3.3: Frame Rate Presets
enum class FrameRatePreset : uint32_t {
    FPS30 = 30,
    FPS60 = 60,
    FPS120 = 120
};

// Section 3.3: Video Codecs
enum class VideoCodec {
    H264 = 0,
    HEVC = 1,
    AV1 = 2
};

// Section 12.2: Hardware Encoder Backends
enum class HardwareEncoderBackend {
    Auto = 0,
    NVENC = 1,
    AMF = 2,
    OneVPL = 3,
    MediaFoundationHW = 4,
    SoftwareFallback = 5
};

// Section 3.3: Quality Presets
enum class QualityPreset {
    Low = 0,
    Medium = 1,
    High = 2,
    Custom = 3
};

// Section 3.3: Bitrate Control
enum class BitrateMode {
    Auto = 0,
    Manual = 1
};

// Section 8: Screenshot Formats
enum class ImageFormat {
    PNG = 0,
    JPEG = 1
};

// Section 4.2: Timeline Marker Types
enum class MarkerType {
    User = 0,
    AutoScreenshot = 1,
    AutoSessionStart = 2,
    AutoSessionEnd = 3,
    AutoAppSwitch = 4,
    AppSdkEvent = 5
};

// Section 5: Hotkey Actions
enum class HotkeyAction {
    ToggleManualRecording = 0,
    AddTimelineMarker = 1,
    SaveLast30Seconds = 2,
    SaveLast5Minutes = 3,
    ToggleFloatingHud = 4,
    TogglePauseResume = 5,
    TakeScreenshot = 6
};

// Section 16: Main UI Views
enum class MainViewTab {
    Library = 0,
    CaptureContent = 1,
    ClipEditor = 2,
    Settings = 3
};

// Secondary Settings Sub-Menu Categories
enum class SettingsSubTab {
    GeneralStorage = 0,
    VideoCapture = 1,
    Audio = 2,
    Overlay = 3,
    Shortcuts = 4,
    AppProfiles = 5
};

struct ScreenRect {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 1920;
    int32_t height = 1080;
};

struct CaptureTargetSpec {
    CaptureTargetType type = CaptureTargetType::EntireMonitor;
    int32_t monitor_index = 0;
    uint64_t window_handle = 0;
    std::string window_title;
    std::string exe_name;
    ScreenRect region{0, 0, 1920, 1080};
};

// Section 13: Audio Track Configuration
struct AudioTrackConfig {
    bool enabled = true;
    float volume = 1.0f;  // 0.0 to 2.0
    std::string device_id = "default";
    std::string device_name = "Default Device";
};

struct AudioSettings {
    AudioTrackConfig system_output{true, 1.0f, "default", "Default System Output"};
    AudioTrackConfig microphone_input{false, 1.0f, "default", "Default Microphone"};
    uint32_t bitrate_kbps = 160;
    uint32_t sample_rate_hz = 48000;
    bool game_audio_only = true;
    bool mic_force_mono = false;
    bool mic_auto_gain = true;
};

// Section 6: Floating HUD / Steam-Style Overlay Settings
struct FloatingHudSettings {
    float opacity = 0.94f;
    int32_t corner_radius_px = 14;
    bool always_on_top = true;
    int32_t pos_x = 60;
    int32_t pos_y = 60;
    bool expanded_mode = true;
    bool auto_hide = false;
    uint32_t auto_hide_seconds = 8;
    bool mouse_click_through = false;
    bool exclude_from_capture = true;
    bool full_screen_dim_overlay = true;
    float backdrop_dim_opacity = 0.72f;
    bool show_rec_corner_badge = true;
};

// Section 3.4: Per-Application Independent Configuration
struct AppProfile {
    std::string exe_name;  // e.g. "cs2.exe", "chrome.exe"
    std::string display_name;
    RecordingMode mode = RecordingMode::Background;
    uint32_t buffer_duration_sec = 1800;              // default 30 min
    uint64_t max_disk_bytes = 10ULL * 1024 * 1024 * 1024;  // default 10 GB
    QualityPreset quality = QualityPreset::High;
    ResolutionPreset resolution = ResolutionPreset::P1080;
    FrameRatePreset fps = FrameRatePreset::FPS60;
    uint32_t custom_bitrate_kbps = 20000;
    bool record_system_audio = true;
    bool record_microphone = false;
    CaptureTargetType capture_target = CaptureTargetType::SpecificWindow;
};

// String conversion helpers
std::string to_string(RecordingMode mode);
RecordingMode recording_mode_from_string(const std::string& str);

std::string to_string(RecordingState state);
std::string to_string(CaptureTargetType target);
CaptureTargetType capture_target_from_string(const std::string& str);

std::string to_string(ResolutionPreset res);
ResolutionPreset resolution_from_string(const std::string& str);
void resolution_dimensions(ResolutionPreset res, uint32_t src_w, uint32_t src_h, uint32_t& out_w, uint32_t& out_h);

std::string to_string(VideoCodec codec);
VideoCodec video_codec_from_string(const std::string& str);

std::string to_string(HardwareEncoderBackend backend);
HardwareEncoderBackend encoder_backend_from_string(const std::string& str);

std::string to_string(QualityPreset quality);
QualityPreset quality_from_string(const std::string& str);

std::string to_string(ImageFormat fmt);
ImageFormat image_format_from_string(const std::string& str);

std::string to_string(MarkerType type);
MarkerType marker_type_from_string(const std::string& str);

std::string to_string(HotkeyAction action);
HotkeyAction hotkey_action_from_string(const std::string& str);

int64_t current_unix_ms();

}  // namespace gamers_recorder
