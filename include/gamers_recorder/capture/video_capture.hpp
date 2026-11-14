#pragma once

#include "gamers_recorder/core/types.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace gamers_recorder {

enum class CaptureBackendKind {
    WindowsGraphicsCapture = 0,
    DxgiDesktopDuplication = 1
};

struct MonitorDescriptor {
    int32_t index = 0;
    std::string device_name;
    ScreenRect bounds{0, 0, 1920, 1080};
    bool is_primary = false;
    bool supports_hdr = false;
};

struct WindowDescriptor {
    uint64_t hwnd = 0;
    std::string title;
    std::string exe_name;
    ScreenRect bounds{0, 0, 1920, 1080};
    bool is_fullscreen = false;
};

struct CapturedGpuFrame {
    uint64_t frame_number = 0;
    int64_t timestamp_qpc_us = 0;
    int64_t unix_time_ms = 0;
    uint32_t width = 1920;
    uint32_t height = 1080;
    bool is_hdr_10bit = false;
    bool cursor_visible = true;
    void* d3d11_texture_ptr = nullptr;  // ID3D11Texture2D* kept in GPU VRAM
};

class VideoCaptureEngine {
public:
    using FrameCallback = std::function<void(const CapturedGpuFrame&)>;
    using AppSwitchCallback = std::function<void(const WindowDescriptor& new_active_window)>;

    VideoCaptureEngine();
    ~VideoCaptureEngine();

    // Section 12.1: Automatically selects WGC or DXGI Desktop Duplication based on target
    static CaptureBackendKind select_optimal_backend(CaptureTargetType target_type);

    bool initialize(const CaptureTargetSpec& target, bool hdr_enabled, bool capture_cursor);
    bool switch_target(const CaptureTargetSpec& new_target);
    void stop();
    bool is_capturing() const { return capturing_.load(); }

    CaptureBackendKind active_backend() const { return backend_kind_; }
    CaptureTargetSpec current_target() const;
    ScreenRect current_capture_dimensions() const;

    // Section 3.2: Dynamic window movement & resize adaptation
    void adapt_to_window_geometry(int32_t new_x, int32_t new_y, int32_t new_width, int32_t new_height);

    // Section 6.4 & 15: Exclude Floating HUD window from being recorded (WDA_EXCLUDEFROMCAPTURE)
    static bool exclude_window_from_capture(uint64_t hwnd, bool exclude = true);

    // Enumerate monitors and capturable desktop windows
    static std::vector<MonitorDescriptor> enumerate_monitors();
    static std::vector<WindowDescriptor> enumerate_windows();
    static WindowDescriptor get_foreground_window_info();
    static WindowDescriptor get_window_at_cursor();

    void set_frame_callback(FrameCallback cb);
    void set_app_switch_callback(AppSwitchCallback cb);

    // Triggers a frame capture tick (driven by capture loop or test harness)
    CapturedGpuFrame capture_next_frame();

private:
    mutable std::mutex mutex_;
    std::atomic<bool> capturing_{false};
    CaptureBackendKind backend_kind_ = CaptureBackendKind::DxgiDesktopDuplication;
    CaptureTargetSpec target_{};
    ScreenRect active_dimensions_{0, 0, 1920, 1080};
    bool hdr_enabled_ = false;
    bool capture_cursor_ = true;
    uint64_t frame_counter_ = 0;
    std::string last_foreground_exe_;
    FrameCallback frame_cb_;
    AppSwitchCallback app_switch_cb_;
    void* d3d11_device_ = nullptr;
    void* d3d11_context_ = nullptr;
};

}  // namespace gamers_recorder
