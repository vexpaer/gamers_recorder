#pragma once

#include "gamers_recorder/audio/wasapi_audio_engine.hpp"
#include "gamers_recorder/capture/video_capture.hpp"
#include "gamers_recorder/clip/clip_editor.hpp"
#include "gamers_recorder/core/config_manager.hpp"
#include "gamers_recorder/encoding/hardware_encoder.hpp"
#include "gamers_recorder/hotkeys/hotkey_manager.hpp"
#include "gamers_recorder/screenshot/screenshot_manager.hpp"
#include "gamers_recorder/sharing/share_manager.hpp"
#include "gamers_recorder/storage/media_database.hpp"
#include "gamers_recorder/storage/ring_buffer_manager.hpp"
#include "gamers_recorder/timeline/ipc_event_server.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"
#include "gamers_recorder/ui/floating_hud_window.hpp"
#include "gamers_recorder/ui/main_window.hpp"
#include "gamers_recorder/ui/tray_controller.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace gamers_recorder {

class RecorderOrchestrator {
public:
    explicit RecorderOrchestrator(const std::filesystem::path& workspace_dir);
    ~RecorderOrchestrator();

    bool initialize(bool start_minimized_to_tray = true);
    void shutdown();

    // Section 3.1: Recording Mode & Lifecycle Controls
    bool set_recording_mode(RecordingMode mode);
    bool start_background_recording(const std::string& app_name = "Windows Desktop", const std::string& exe_name = "explorer.exe");
    bool start_manual_recording(const std::string& app_name = "Windows Desktop", const std::string& exe_name = "explorer.exe");
    void stop_recording();
    void pause_recording();
    void resume_recording();
    void toggle_pause_resume();

    // Feed a capture tick (captures GPU frame + audio, writes to 2s segment, updates live timeline)
    bool pump_capture_tick(int64_t override_timestamp_ms = 0);

    // Section 3.4 & 4.2: Foreground application auto-matching & AutoAppSwitch marker
    void on_foreground_app_changed(const std::string& exe_name, const std::string& window_title);

    // Section 15: Lock screen pause/resume
    void on_session_lock_changed(bool locked);

    RecordingState state() const { return state_; }
    int64_t current_session_id() const { return current_session_id_; }
    CrashRecoveryReport last_recovery_report() const { return recovery_report_; }

    // Component accessors
    ConfigManager& config() { return config_; }
    MediaDatabase& db() { return db_; }
    RingBufferManager& ring_buffer() { return ring_buffer_; }
    VideoCaptureEngine& video_capture() { return video_capture_; }
    WasapiAudioEngine& audio_engine() { return audio_engine_; }
    SegmentedMediaWriter& media_writer() { return media_writer_; }
    TimelineController& timeline() { return timeline_; }
    ClipEditor& clip_editor() { return clip_editor_; }
    ScreenshotManager& screenshots() { return screenshots_; }
    HotkeyManager& hotkeys() { return hotkeys_; }
    IpcEventServer& ipc_server() { return ipc_server_; }
    ShareManager& shares() { return shares_; }
    FloatingHudWindow& hud() { return hud_; }
    MainWindow& main_window() { return main_window_; }
    TrayController& tray() { return tray_; }

    // Runs an end-to-end verification of all specification subsystems
    static bool run_self_test(const std::filesystem::path& temp_dir);

private:
    void wire_callbacks();
    void handle_hotkey_action(HotkeyAction action);
    void handle_tray_command(TrayMenuCommand cmd);

    std::filesystem::path workspace_dir_;
    ConfigManager config_;
    MediaDatabase db_;
    RingBufferManager ring_buffer_;
    VideoCaptureEngine video_capture_;
    WasapiAudioEngine audio_engine_;
    SegmentedMediaWriter media_writer_;
    TimelineController timeline_;
    ClipEditor clip_editor_;
    ScreenshotManager screenshots_;
    HotkeyManager hotkeys_;
    IpcEventServer ipc_server_;
    ShareManager shares_;
    FloatingHudWindow hud_;
    MainWindow main_window_;
    TrayController tray_;

    RecordingState state_ = RecordingState::Idle;
    RecordingState state_before_pause_ = RecordingState::BackgroundRecording;
    int64_t current_session_id_ = 0;
    std::string active_exe_name_ = "explorer.exe";
    CrashRecoveryReport recovery_report_{};
    bool initialized_ = false;
};

}  // namespace gamers_recorder
