#include "gamers_recorder/app/recorder_orchestrator.hpp"

#include <iostream>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace gamers_recorder {

RecorderOrchestrator::RecorderOrchestrator(const std::filesystem::path& workspace_dir)
    : workspace_dir_(workspace_dir),
      config_(workspace_dir / "config.json"),
      db_(),
      ring_buffer_(db_, workspace_dir / "media"),
      video_capture_(),
      audio_engine_(),
      media_writer_(db_, ring_buffer_),
      timeline_(db_),
      clip_editor_(db_, timeline_),
      screenshots_(db_, timeline_, workspace_dir / "media" / "screenshots"),
      hotkeys_(config_),
      ipc_server_(timeline_),
      shares_(db_, 47890),
      hud_(config_, timeline_, clip_editor_),
      main_window_(config_, db_, ring_buffer_, timeline_, clip_editor_, shares_),
      tray_() {}

RecorderOrchestrator::~RecorderOrchestrator() {
    shutdown();
}

bool RecorderOrchestrator::initialize(bool start_minimized_to_tray) {
    if (initialized_) return true;
    std::error_code ec;
    std::filesystem::create_directories(workspace_dir_ / "media", ec);

    if (!config_.load()) {
        auto cfg = config_.get_config();
        cfg.media_library_dir = (workspace_dir_ / "media").string();
        cfg.screenshot_dir = (workspace_dir_ / "media" / "screenshots").string();
        config_.update_config(cfg);
        config_.save();
    }

    if (!db_.open(workspace_dir_ / "media" / "media_index.sqlite3")) {
        return false;
    }

    // Section 11.3 & 15: Recover any unclosed sessions from previous abnormal exit
    recovery_report_ = db_.recover_unclosed_sessions();

    auto cfg = config_.get_config();
    ring_buffer_.set_storage_root(cfg.media_library_dir);
    ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
    screenshots_.set_default_directory(cfg.screenshot_dir);

    wire_callbacks();

    hud_.create();
    main_window_.create(start_minimized_to_tray);
    tray_.initialize(main_window_.native_handle(), RecordingState::Idle);
    hotkeys_.register_all(main_window_.native_handle());
    ipc_server_.start();
    shares_.start_lan_server();

    if (cfg.start_with_windows) {
        TrayController::set_windows_autostart(true);
    }

    initialized_ = true;

    // Section 3.1: Only start background recording automatically if explicitly enabled by user
    if (cfg.recording_mode == RecordingMode::Background) {
        start_background_recording("Windows Desktop", "explorer.exe");
        pump_capture_tick();
        clip_editor_.begin_clip_at_playhead();
    } else {
        state_ = RecordingState::Idle;
        tray_.update_state(state_, "就绪 (未录制)");
        hud_.update_recording_metrics(state_, 0, 0);
    }

    main_window_.render();
    return true;
}

void RecorderOrchestrator::shutdown() {
    if (!initialized_) return;
    stop_recording();
    ipc_server_.stop();
    shares_.stop_lan_server();
    hotkeys_.unregister_all();
    hud_.destroy();
    main_window_.destroy();
    tray_.shutdown();
    db_.close();
    config_.save();
    initialized_ = false;
}

void RecorderOrchestrator::wire_callbacks() {
    main_window_.set_auxiliary_controllers(&screenshots_, &ipc_server_, &hud_, &tray_);

    MainWindow::HostCallbacks host_cbs;
    host_cbs.get_recording_state = [this]() { return state_; };
    host_cbs.toggle_manual_recording = [this]() { handle_hotkey_action(HotkeyAction::ToggleManualRecording); };
    host_cbs.toggle_pause_resume = [this]() { toggle_pause_resume(); };
    host_cbs.take_screenshot = [this]() { handle_hotkey_action(HotkeyAction::TakeScreenshot); };
    host_cbs.toggle_floating_hud = [this]() { hud_.toggle_visibility(); };
    host_cbs.on_timer_tick = [this]() {
        if (state_ == RecordingState::BackgroundRecording || state_ == RecordingState::ManualRecording) {
            pump_capture_tick();
        }
        auto snap = timeline_.get_snapshot();
        int64_t sess_dur = std::max<int64_t>(0, snap.latest_live_ms - snap.earliest_playable_ms);
        int64_t buf_dur = db_.get_unprotected_background_duration_ms();
        hud_.update_recording_metrics(state_, sess_dur, buf_dur);
    };
    host_cbs.on_hotkey_id = [this](int id) { hotkeys_.handle_hotkey_id(id); };
    host_cbs.on_session_lock = [this](bool locked) { on_session_lock_changed(locked); };
    host_cbs.on_apply_config = [this]() {
        auto cur = config_.get_config();
        ring_buffer_.set_storage_root(cur.media_library_dir);
        ring_buffer_.set_limits(cur.buffer_duration_sec, cur.max_cache_bytes, cur.low_disk_space_threshold_bytes);
        screenshots_.set_default_directory(cur.screenshot_dir);
        hotkeys_.register_all(main_window_.native_handle());
        hud_.refresh_rec_badge_visibility();
        if (cur.recording_mode == RecordingMode::Off && state_ != RecordingState::Idle) {
            set_recording_mode(RecordingMode::Off);
        } else if (cur.recording_mode == RecordingMode::Background && state_ != RecordingState::BackgroundRecording) {
            set_recording_mode(RecordingMode::Background);
        } else if (cur.recording_mode == RecordingMode::Manual && state_ == RecordingState::BackgroundRecording) {
            stop_recording();
        }
    };
    host_cbs.on_request_exit = [this]() {
        shutdown();
#ifdef _WIN32
        PostQuitMessage(0);
#endif
    };
    main_window_.set_host_callbacks(std::move(host_cbs));

    ring_buffer_.set_low_disk_callback([this](uint64_t free_bytes, uint64_t /*threshold*/) {
        state_ = RecordingState::LowDiskSpace;
        tray_.update_state(RecordingState::LowDiskSpace, "Free: " + std::to_string(free_bytes / (1024 * 1024)) + " MB");
        tray_.show_balloon_notification("Low Disk Space Warning", "Disk space is running low. Old unprotected buffer segments are being cleaned.", true);
    });

    hotkeys_.set_action_callback([this](HotkeyAction act, const HotkeyCombo&) {
        handle_hotkey_action(act);
    });

    hotkeys_.set_notification_callback([this](const std::string& title, const std::string& msg) {
        tray_.show_balloon_notification(title, msg, false);
    });

    tray_.set_command_callback([this](TrayMenuCommand cmd) {
        handle_tray_command(cmd);
    });

    tray_.set_session_lock_callback([this](bool locked) {
        on_session_lock_changed(locked);
    });

    hud_.set_action_handler([this](HudButtonAction act) {
        switch (act) {
            case HudButtonAction::AddMarker:
                timeline_.add_user_marker(0, "HUD Marker");
                main_window_.set_status_banner("已通过覆盖层添加时间轴标记");
                break;
            case HudButtonAction::SaveRecentClip:
                clip_editor_.save_recent_seconds(30, "HUD Quick Clip");
                main_window_.set_status_banner("已通过覆盖层保存最近 30 秒片段");
                break;
            case HudButtonAction::TogglePauseResume:
                toggle_pause_resume();
                break;
            case HudButtonAction::TakeScreenshot:
                handle_hotkey_action(HotkeyAction::TakeScreenshot);
                break;
            case HudButtonAction::ToggleManualRecording:
                handle_hotkey_action(HotkeyAction::ToggleManualRecording);
                break;
            case HudButtonAction::OpenClipEditorWindow:
                hud_.hide();
                main_window_.show_and_Switch_tab(MainViewTab::ClipEditor);
                break;
            default:
                break;
        }
    });
}

bool RecorderOrchestrator::set_recording_mode(RecordingMode mode) {
    auto cfg = config_.get_config();
    cfg.recording_mode = mode;
    config_.update_config(cfg);
    config_.save();

    if (mode == RecordingMode::Off) {
        stop_recording();
        return true;
    }
    if (mode == RecordingMode::Background) {
        return start_background_recording();
    }
    return true;
}

bool RecorderOrchestrator::start_background_recording(const std::string& app_name, const std::string& exe_name) {
    stop_recording();
    auto cfg = config_.get_config();
    AppProfile prof = config_.resolve_effective_profile(exe_name);
    if (prof.mode == RecordingMode::Off) {
        state_ = RecordingState::Idle;
        tray_.update_state(state_, "Paused for excluded app: " + exe_name);
        return false;
    }

    ring_buffer_.set_limits(prof.buffer_duration_sec, prof.max_disk_bytes, cfg.low_disk_space_threshold_bytes);

    uint32_t out_w = 1920, out_h = 1080;
    resolution_dimensions(prof.resolution, cfg.capture_target.region.width, cfg.capture_target.region.height, out_w, out_h);

    int64_t now = current_unix_ms();
    RecordingSessionRecord sess;
    sess.start_time_ms = now;
    sess.mode = RecordingMode::Background;
    sess.app_name = app_name;
    sess.exe_path = exe_name;
    sess.capture_target = cfg.capture_target.type;
    sess.width = out_w;
    sess.height = out_h;
    sess.fps = static_cast<uint32_t>(prof.fps);
    sess.codec = cfg.video_codec;
    sess.hdr = cfg.hdr_enabled;
    sess.is_active = true;

    current_session_id_ = db_.create_session(sess);
    if (current_session_id_ <= 0) {
        state_ = RecordingState::Error;
        tray_.update_state(state_, "Failed to create session");
        return false;
    }

    timeline_.set_active_session(current_session_id_, sess.fps);
    timeline_.add_auto_marker(now, MarkerType::AutoSessionStart, "Background Recording Started", app_name);

    video_capture_.initialize(cfg.capture_target, cfg.hdr_enabled, cfg.capture_cursor);
    audio_engine_.initialize(cfg.audio);
    audio_engine_.start();

    EncoderSessionConfig enc_cfg;
    enc_cfg.session_id = current_session_id_;
    enc_cfg.requested_backend = cfg.encoder_backend;
    enc_cfg.allow_software_fallback = cfg.allow_software_fallback;
    enc_cfg.codec = cfg.video_codec;
    enc_cfg.width = out_w;
    enc_cfg.height = out_h;
    enc_cfg.fps = sess.fps;
    enc_cfg.video_bitrate_kbps = prof.custom_bitrate_kbps;
    enc_cfg.audio_bitrate_kbps = cfg.audio.bitrate_kbps;
    enc_cfg.hdr10 = cfg.hdr_enabled;
    enc_cfg.segment_duration_ms = cfg.segment_duration_ms;

    if (!media_writer_.start_session(enc_cfg)) {
        state_ = RecordingState::Error;
        tray_.update_state(state_, "Hardware encoder unavailable");
        return false;
    }

    active_exe_name_ = exe_name;
    state_ = RecordingState::BackgroundRecording;
    tray_.update_state(state_, app_name);
    hud_.update_recording_metrics(state_, 0, db_.get_unprotected_background_duration_ms());
    return true;
}

bool RecorderOrchestrator::start_manual_recording(const std::string& app_name, const std::string& exe_name) {
    stop_recording();
    auto cfg = config_.get_config();
    uint32_t out_w = 1920, out_h = 1080;
    resolution_dimensions(cfg.resolution, cfg.capture_target.region.width, cfg.capture_target.region.height, out_w, out_h);

    int64_t now = current_unix_ms();
    RecordingSessionRecord sess;
    sess.start_time_ms = now;
    sess.mode = RecordingMode::Manual;
    sess.app_name = app_name;
    sess.exe_path = exe_name;
    sess.capture_target = cfg.capture_target.type;
    sess.width = out_w;
    sess.height = out_h;
    sess.fps = static_cast<uint32_t>(cfg.frame_rate);
    sess.codec = cfg.video_codec;
    sess.hdr = cfg.hdr_enabled;
    sess.is_active = true;

    current_session_id_ = db_.create_session(sess);
    if (current_session_id_ <= 0) return false;

    timeline_.set_active_session(current_session_id_, sess.fps);
    timeline_.add_auto_marker(now, MarkerType::AutoSessionStart, "Manual Recording Started", app_name);

    video_capture_.initialize(cfg.capture_target, cfg.hdr_enabled, cfg.capture_cursor);
    audio_engine_.initialize(cfg.audio);
    audio_engine_.start();

    EncoderSessionConfig enc_cfg;
    enc_cfg.session_id = current_session_id_;
    enc_cfg.requested_backend = cfg.encoder_backend;
    enc_cfg.allow_software_fallback = cfg.allow_software_fallback;
    enc_cfg.codec = cfg.video_codec;
    enc_cfg.width = out_w;
    enc_cfg.height = out_h;
    enc_cfg.fps = sess.fps;
    enc_cfg.video_bitrate_kbps = cfg.video_bitrate_kbps;
    enc_cfg.audio_bitrate_kbps = cfg.audio.bitrate_kbps;
    enc_cfg.hdr10 = cfg.hdr_enabled;
    enc_cfg.segment_duration_ms = cfg.segment_duration_ms;

    if (!media_writer_.start_session(enc_cfg)) {
        state_ = RecordingState::Error;
        return false;
    }

    active_exe_name_ = exe_name;
    state_ = RecordingState::ManualRecording;
    tray_.update_state(state_, app_name);
    hud_.update_recording_metrics(state_, 0, db_.get_unprotected_background_duration_ms());
    return true;
}

void RecorderOrchestrator::stop_recording() {
    if (current_session_id_ > 0) {
        int64_t end_t = std::max(current_unix_ms(), timeline_.get_snapshot().latest_live_ms);
        timeline_.add_auto_marker(end_t, MarkerType::AutoSessionEnd, "Recording Stopped");
        media_writer_.stop_session();
        audio_engine_.stop();
        video_capture_.stop();
        db_.finalize_session(current_session_id_, end_t);
        current_session_id_ = 0;
    }
    state_ = RecordingState::Idle;
    tray_.update_state(state_);
    hud_.update_recording_metrics(state_, 0, db_.get_unprotected_background_duration_ms());
}

void RecorderOrchestrator::pause_recording() {
    if (state_ == RecordingState::BackgroundRecording || state_ == RecordingState::ManualRecording) {
        state_before_pause_ = state_;
        state_ = RecordingState::Paused;
        tray_.update_state(state_);
        hud_.update_recording_metrics(state_, 0, db_.get_unprotected_background_duration_ms());
    }
}

void RecorderOrchestrator::resume_recording() {
    if (state_ == RecordingState::Paused) {
        state_ = state_before_pause_;
        tray_.update_state(state_);
        hud_.update_recording_metrics(state_, 0, db_.get_unprotected_background_duration_ms());
    }
}

void RecorderOrchestrator::toggle_pause_resume() {
    if (state_ == RecordingState::Paused) {
        resume_recording();
    } else {
        pause_recording();
    }
}

bool RecorderOrchestrator::pump_capture_tick(int64_t override_timestamp_ms) {
    if (state_ != RecordingState::BackgroundRecording && state_ != RecordingState::ManualRecording) {
        return false;
    }
    CapturedGpuFrame frame = video_capture_.capture_next_frame();
    if (override_timestamp_ms > 0) {
        frame.unix_time_ms = override_timestamp_ms;
    }
    if (!media_writer_.write_video_frame(frame)) {
        return false;
    }
    timeline_.update_live_edge(frame.unix_time_ms);
    return true;
}

void RecorderOrchestrator::on_foreground_app_changed(const std::string& exe_name, const std::string& window_title) {
    if (exe_name == active_exe_name_) return;
    active_exe_name_ = exe_name;

    AppProfile prof = config_.resolve_effective_profile(exe_name);
    if (prof.mode == RecordingMode::Off) {
        stop_recording();
        tray_.update_state(RecordingState::Idle, "Not recording " + exe_name);
        return;
    }

    if (current_session_id_ > 0) {
        timeline_.add_auto_marker(
            current_unix_ms(),
            MarkerType::AutoAppSwitch,
            "Switched to " + (prof.display_name.empty() ? exe_name : prof.display_name),
            window_title);
        ring_buffer_.set_limits(
            prof.buffer_duration_sec,
            prof.max_disk_bytes,
            config_.get_config().low_disk_space_threshold_bytes);
    } else if (prof.mode == RecordingMode::Background) {
        start_background_recording(window_title.empty() ? exe_name : window_title, exe_name);
    }
}

void RecorderOrchestrator::on_session_lock_changed(bool locked) {
    if (!config_.get_config().pause_on_lock_screen) return;
    if (locked) {
        pause_recording();
    } else {
        resume_recording();
    }
}

void RecorderOrchestrator::handle_hotkey_action(HotkeyAction action) {
    switch (action) {
        case HotkeyAction::ToggleManualRecording:
            if (state_ == RecordingState::ManualRecording) {
                stop_recording();
                if (config_.get_config().recording_mode == RecordingMode::Background) {
                    start_background_recording();
                }
            } else {
                start_manual_recording();
            }
            break;
        case HotkeyAction::AddTimelineMarker:
            timeline_.add_user_marker(0, "Hotkey Marker", "Added via Ctrl+F12");
            break;
        case HotkeyAction::SaveLast30Seconds:
            clip_editor_.save_recent_seconds(30, "Instant 30s Replay");
            break;
        case HotkeyAction::SaveLast5Minutes:
            clip_editor_.save_recent_seconds(300, "Instant 5m Replay");
            break;
        case HotkeyAction::ToggleFloatingHud:
            hud_.toggle_visibility();
            break;
        case HotkeyAction::TogglePauseResume:
            toggle_pause_resume();
            break;
        case HotkeyAction::TakeScreenshot: {
            ScreenshotCaptureRequest req;
            req.format = config_.get_config().screenshot_format;
            req.app_name = active_exe_name_;
            screenshots_.capture_screenshot(req);
            break;
        }
    }
    main_window_.render();
    hud_.render_frame();
}

void RecorderOrchestrator::handle_tray_command(TrayMenuCommand cmd) {
    switch (cmd) {
        case TrayMenuCommand::OpenReplay:
            main_window_.show_and_Switch_tab(MainViewTab::ClipEditor);
            break;
        case TrayMenuCommand::ToggleFloatingHud:
            hud_.toggle_visibility();
            break;
        case TrayMenuCommand::ToggleRecording:
            handle_hotkey_action(HotkeyAction::ToggleManualRecording);
            break;
        case TrayMenuCommand::TogglePauseResume:
            toggle_pause_resume();
            break;
        case TrayMenuCommand::SaveRecentClip:
            handle_hotkey_action(HotkeyAction::SaveLast30Seconds);
            break;
        case TrayMenuCommand::AddMarker:
            handle_hotkey_action(HotkeyAction::AddTimelineMarker);
            break;
        case TrayMenuCommand::TakeScreenshot:
            handle_hotkey_action(HotkeyAction::TakeScreenshot);
            break;
        case TrayMenuCommand::OpenRecordingsManager:
            main_window_.show_and_Switch_tab(MainViewTab::Library);
            break;
        case TrayMenuCommand::OpenSettings:
            main_window_.show_and_Switch_tab(MainViewTab::Settings);
            break;
        case TrayMenuCommand::ExitApp:
            shutdown();
#ifdef _WIN32
            PostQuitMessage(0);
#endif
            break;
    }
}

bool RecorderOrchestrator::run_self_test(const std::filesystem::path& temp_dir) {
    std::error_code ec;
    std::filesystem::remove_all(temp_dir, ec);
    std::filesystem::create_directories(temp_dir, ec);

    {
        RecorderOrchestrator app(temp_dir);
        if (!app.initialize(true)) return false;
        if (app.state() != RecordingState::Idle) return false;
        if (!app.set_recording_mode(RecordingMode::Background)) return false;
        if (app.state() != RecordingState::BackgroundRecording) return false;

        int64_t t0 = 1700000000000LL;
        for (int i = 0; i < 6; ++i) {
            app.pump_capture_tick(t0 + i * 1000);
        }

        // User marker + SDK marker + Screenshot marker
        int64_t m1 = app.timeline().add_user_marker(t0 + 1500, "Clutch Round", "1v3 win");
        int64_t m2 = app.ipc_server().process_incoming_json_payload(
            R"({"name":"Boss Defeated","description":"Stage 1","icon":"trophy","color":"#FFD700","game_state":"InGame","game_mode":"Ranked"})");
        if (m1 <= 0 || m2 <= 0) return false;

        ScreenshotCaptureRequest sreq;
        sreq.format = ImageFormat::PNG;
        auto shot = app.screenshots().capture_screenshot(sreq);
        if (!shot.has_value()) return false;

        // Save 30s clip and export MP4
        int64_t clip_id = app.clip_editor().save_recent_seconds(30, "SelfTestClip");
        if (clip_id <= 0) return false;

        Mp4ExportOptions exp_opts;
        exp_opts.output_path = temp_dir / "exported_clip.mp4";
        auto exp_res = app.clip_editor().export_clip_to_mp4(clip_id, exp_opts);
        if (!exp_res.success || exp_res.exported_bytes == 0) return false;

        // Share via LAN & 48h ephemeral cloud link
        auto lan_share = app.shares().create_lan_share(clip_id);
        auto cloud_share = app.shares().create_temporary_cloud_link(clip_id, 48, true);
        if (lan_share.id <= 0 || cloud_share.id <= 0) return false;

        app.shutdown();
    }

    std::filesystem::remove_all(temp_dir, ec);
    return true;
}

}  // namespace gamers_recorder
