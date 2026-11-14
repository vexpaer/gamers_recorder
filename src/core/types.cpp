#include "gamers_recorder/core/types.hpp"

#include <chrono>

namespace gamers_recorder {

std::string to_string(RecordingMode mode) {
    switch (mode) {
        case RecordingMode::Off: return "Off";
        case RecordingMode::Background: return "Background";
        case RecordingMode::Manual: return "Manual";
    }
    return "Background";
}

RecordingMode recording_mode_from_string(const std::string& str) {
    if (str == "Off" || str == "off") return RecordingMode::Off;
    if (str == "Manual" || str == "manual") return RecordingMode::Manual;
    return RecordingMode::Background;
}

std::string to_string(RecordingState state) {
    switch (state) {
        case RecordingState::Idle: return "Idle";
        case RecordingState::BackgroundRecording: return "BackgroundRecording";
        case RecordingState::ManualRecording: return "ManualRecording";
        case RecordingState::Paused: return "Paused";
        case RecordingState::Error: return "Error";
        case RecordingState::LowDiskSpace: return "LowDiskSpace";
    }
    return "Idle";
}

std::string to_string(CaptureTargetType target) {
    switch (target) {
        case CaptureTargetType::EntireMonitor: return "EntireMonitor";
        case CaptureTargetType::SpecificMonitor: return "SpecificMonitor";
        case CaptureTargetType::MultiMonitorCombined: return "MultiMonitorCombined";
        case CaptureTargetType::SpecificWindow: return "SpecificWindow";
        case CaptureTargetType::MouseSelectedWindow: return "MouseSelectedWindow";
        case CaptureTargetType::ScreenRegion: return "ScreenRegion";
        case CaptureTargetType::ActiveWindowFollow: return "ActiveWindowFollow";
        case CaptureTargetType::FullscreenGame: return "FullscreenGame";
    }
    return "EntireMonitor";
}

CaptureTargetType capture_target_from_string(const std::string& str) {
    if (str == "SpecificMonitor") return CaptureTargetType::SpecificMonitor;
    if (str == "MultiMonitorCombined") return CaptureTargetType::MultiMonitorCombined;
    if (str == "SpecificWindow") return CaptureTargetType::SpecificWindow;
    if (str == "MouseSelectedWindow") return CaptureTargetType::MouseSelectedWindow;
    if (str == "ScreenRegion") return CaptureTargetType::ScreenRegion;
    if (str == "ActiveWindowFollow") return CaptureTargetType::ActiveWindowFollow;
    if (str == "FullscreenGame") return CaptureTargetType::FullscreenGame;
    return CaptureTargetType::EntireMonitor;
}

std::string to_string(ResolutionPreset res) {
    switch (res) {
        case ResolutionPreset::P720: return "720p";
        case ResolutionPreset::P1080: return "1080p";
        case ResolutionPreset::P1440: return "1440p";
        case ResolutionPreset::P2160_4K: return "4K";
        case ResolutionPreset::Original: return "Original";
    }
    return "1080p";
}

ResolutionPreset resolution_from_string(const std::string& str) {
    if (str == "720p") return ResolutionPreset::P720;
    if (str == "1440p") return ResolutionPreset::P1440;
    if (str == "4K" || str == "2160p") return ResolutionPreset::P2160_4K;
    if (str == "Original") return ResolutionPreset::Original;
    return ResolutionPreset::P1080;
}

void resolution_dimensions(ResolutionPreset res, uint32_t src_w, uint32_t src_h, uint32_t& out_w, uint32_t& out_h) {
    switch (res) {
        case ResolutionPreset::P720:
            out_w = 1280;
            out_h = 720;
            break;
        case ResolutionPreset::P1080:
            out_w = 1920;
            out_h = 1080;
            break;
        case ResolutionPreset::P1440:
            out_w = 2560;
            out_h = 1440;
            break;
        case ResolutionPreset::P2160_4K:
            out_w = 3840;
            out_h = 2160;
            break;
        case ResolutionPreset::Original:
            out_w = src_w > 0 ? src_w : 1920;
            out_h = src_h > 0 ? src_h : 1080;
            break;
    }
}

std::string to_string(VideoCodec codec) {
    switch (codec) {
        case VideoCodec::H264: return "H.264";
        case VideoCodec::HEVC: return "HEVC";
        case VideoCodec::AV1: return "AV1";
    }
    return "H.264";
}

VideoCodec video_codec_from_string(const std::string& str) {
    if (str == "HEVC" || str == "H.265") return VideoCodec::HEVC;
    if (str == "AV1") return VideoCodec::AV1;
    return VideoCodec::H264;
}

std::string to_string(HardwareEncoderBackend backend) {
    switch (backend) {
        case HardwareEncoderBackend::Auto: return "Auto";
        case HardwareEncoderBackend::NVENC: return "NVENC";
        case HardwareEncoderBackend::AMF: return "AMF";
        case HardwareEncoderBackend::OneVPL: return "OneVPL";
        case HardwareEncoderBackend::MediaFoundationHW: return "MediaFoundationHW";
        case HardwareEncoderBackend::SoftwareFallback: return "SoftwareFallback";
    }
    return "Auto";
}

HardwareEncoderBackend encoder_backend_from_string(const std::string& str) {
    if (str == "NVENC") return HardwareEncoderBackend::NVENC;
    if (str == "AMF") return HardwareEncoderBackend::AMF;
    if (str == "OneVPL") return HardwareEncoderBackend::OneVPL;
    if (str == "MediaFoundationHW") return HardwareEncoderBackend::MediaFoundationHW;
    if (str == "SoftwareFallback") return HardwareEncoderBackend::SoftwareFallback;
    return HardwareEncoderBackend::Auto;
}

std::string to_string(QualityPreset quality) {
    switch (quality) {
        case QualityPreset::Low: return "Low";
        case QualityPreset::Medium: return "Medium";
        case QualityPreset::High: return "High";
        case QualityPreset::Custom: return "Custom";
    }
    return "High";
}

QualityPreset quality_from_string(const std::string& str) {
    if (str == "Low") return QualityPreset::Low;
    if (str == "Medium") return QualityPreset::Medium;
    if (str == "Custom") return QualityPreset::Custom;
    return QualityPreset::High;
}

std::string to_string(ImageFormat fmt) {
    switch (fmt) {
        case ImageFormat::PNG: return "PNG";
        case ImageFormat::JPEG: return "JPEG";
    }
    return "PNG";
}

ImageFormat image_format_from_string(const std::string& str) {
    if (str == "JPEG" || str == "JPG" || str == "jpg") return ImageFormat::JPEG;
    return ImageFormat::PNG;
}

std::string to_string(MarkerType type) {
    switch (type) {
        case MarkerType::User: return "User";
        case MarkerType::AutoScreenshot: return "AutoScreenshot";
        case MarkerType::AutoSessionStart: return "AutoSessionStart";
        case MarkerType::AutoSessionEnd: return "AutoSessionEnd";
        case MarkerType::AutoAppSwitch: return "AutoAppSwitch";
        case MarkerType::AppSdkEvent: return "AppSdkEvent";
    }
    return "User";
}

MarkerType marker_type_from_string(const std::string& str) {
    if (str == "AutoScreenshot") return MarkerType::AutoScreenshot;
    if (str == "AutoSessionStart") return MarkerType::AutoSessionStart;
    if (str == "AutoSessionEnd") return MarkerType::AutoSessionEnd;
    if (str == "AutoAppSwitch") return MarkerType::AutoAppSwitch;
    if (str == "AppSdkEvent") return MarkerType::AppSdkEvent;
    return MarkerType::User;
}

std::string to_string(HotkeyAction action) {
    switch (action) {
        case HotkeyAction::ToggleManualRecording: return "ToggleManualRecording";
        case HotkeyAction::AddTimelineMarker: return "AddTimelineMarker";
        case HotkeyAction::SaveLast30Seconds: return "SaveLast30Seconds";
        case HotkeyAction::SaveLast5Minutes: return "SaveLast5Minutes";
        case HotkeyAction::ToggleFloatingHud: return "ToggleFloatingHud";
        case HotkeyAction::TogglePauseResume: return "TogglePauseResume";
        case HotkeyAction::TakeScreenshot: return "TakeScreenshot";
    }
    return "ToggleManualRecording";
}

HotkeyAction hotkey_action_from_string(const std::string& str) {
    if (str == "AddTimelineMarker") return HotkeyAction::AddTimelineMarker;
    if (str == "SaveLast30Seconds") return HotkeyAction::SaveLast30Seconds;
    if (str == "SaveLast5Minutes") return HotkeyAction::SaveLast5Minutes;
    if (str == "ToggleFloatingHud") return HotkeyAction::ToggleFloatingHud;
    if (str == "TogglePauseResume") return HotkeyAction::TogglePauseResume;
    if (str == "TakeScreenshot") return HotkeyAction::TakeScreenshot;
    return HotkeyAction::ToggleManualRecording;
}

int64_t current_unix_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

}  // namespace gamers_recorder
