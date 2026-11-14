#include "gamers_recorder/app/recorder_orchestrator.hpp"
#include "gamers_recorder/sdk/gamers_recorder_sdk.h"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

using namespace gamers_recorder;

namespace {

#define GR_ASSERT(cond)                                                                      \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "[FAIL] Assertion failed at " << __FILE__ << ":" << __LINE__ << ": " \
                      << #cond << "\n";                                                      \
            return false;                                                                    \
        }                                                                                    \
    } while (0)

bool test_config_and_app_profiles(const std::filesystem::path& tmp_dir) {
    auto cfg_path = tmp_dir / "config_test.json";
    ConfigManager mgr(cfg_path);
    GlobalConfig def = mgr.get_config();

    // Section 14.3 Default values verification (Off by default on startup)
    GR_ASSERT(def.recording_mode == RecordingMode::Off);
    GR_ASSERT(def.buffer_duration_sec == 1800);  // 30 minutes
    GR_ASSERT(def.max_cache_bytes == 10ULL * 1024 * 1024 * 1024);  // 10 GB
    GR_ASSERT(def.resolution == ResolutionPreset::P1080);
    GR_ASSERT(def.frame_rate == FrameRatePreset::FPS60);
    GR_ASSERT(def.video_codec == VideoCodec::H264);
    GR_ASSERT(def.video_bitrate_kbps == 20000);
    GR_ASSERT(def.audio.bitrate_kbps == 160);
    GR_ASSERT(def.allow_software_fallback == false);  // Section 12.2
    GR_ASSERT(def.share_link_expiry_hours == 48);     // Section 10
    GR_ASSERT(def.hud.full_screen_dim_overlay == true);

    // Section 3.4 Per-application profile
    AppProfile cs2;
    cs2.exe_name = "C:\\Program Files\\Steam\\cs2.exe";
    cs2.display_name = "Counter-Strike 2";
    cs2.mode = RecordingMode::Background;
    cs2.fps = FrameRatePreset::FPS120;
    cs2.custom_bitrate_kbps = 35000;
    mgr.set_app_profile(cs2);

    AppProfile bank_app;
    bank_app.exe_name = "keepass.exe";
    bank_app.display_name = "KeePass Password Safe";
    bank_app.mode = RecordingMode::Off;  // Do Not Record
    mgr.set_app_profile(bank_app);

    GR_ASSERT(mgr.save());

    ConfigManager loaded(cfg_path);
    GR_ASSERT(loaded.load());

    auto resolved_cs2 = loaded.resolve_effective_profile("CS2.EXE");
    GR_ASSERT(resolved_cs2.fps == FrameRatePreset::FPS120);
    GR_ASSERT(resolved_cs2.custom_bitrate_kbps == 35000);

    auto resolved_bank = loaded.resolve_effective_profile("keepass.exe");
    GR_ASSERT(resolved_bank.mode == RecordingMode::Off);

    auto resolved_unknown = loaded.resolve_effective_profile("notepad.exe");
    GR_ASSERT(resolved_unknown.mode == RecordingMode::Off);
    GR_ASSERT(resolved_unknown.fps == FrameRatePreset::FPS60);

    std::cout << "[PASS] test_config_and_app_profiles\n";
    return true;
}

bool test_hotkeys_and_conflicts(const std::filesystem::path& tmp_dir) {
    ConfigManager cfg(tmp_dir / "hk_config.json");
    HotkeyManager hk(cfg);
    GR_ASSERT(hk.register_all(0));
    GR_ASSERT(hk.registered_binding_count() == 7);
    GR_ASSERT(hk.check_conflicts().empty());

    // Bind a second shortcut to SaveLast30Seconds (multi-hotkey support per Section 5)
    HotkeyCombo extra{true, false, true, false, 0x52, "R"};  // Ctrl + Alt + R
    hk.rebind_action(HotkeyAction::SaveLast30Seconds, extra, true);
    GR_ASSERT(hk.registered_binding_count() == 8);
    GR_ASSERT(hk.check_conflicts().empty());

    // Introduce a conflict by binding Ctrl + F12 (already AddTimelineMarker) to TakeScreenshot
    HotkeyCombo conflict_combo{true, false, false, false, 0x7B, "F12"};
    hk.rebind_action(HotkeyAction::TakeScreenshot, conflict_combo, false);
    auto conflicts = hk.check_conflicts();
    GR_ASSERT(!conflicts.empty());

    // Restore defaults clears conflicts
    hk.restore_defaults();
    GR_ASSERT(hk.check_conflicts().empty());
    GR_ASSERT(hk.registered_binding_count() == 7);

    std::cout << "[PASS] test_hotkeys_and_conflicts\n";
    return true;
}

bool test_ring_buffer_and_clip_protection(const std::filesystem::path& tmp_dir) {
    MediaDatabase db;
    GR_ASSERT(db.open(tmp_dir / "ring_test.sqlite3"));
    RingBufferManager ring(db, tmp_dir / "ring_media");

    // Set max duration to 6 seconds (3 segments of 2s each)
    ring.set_limits(6, 10ULL * 1024 * 1024, 1024);

    RecordingSessionRecord sess;
    sess.start_time_ms = 10000;
    sess.mode = RecordingMode::Background;
    sess.app_name = "Apex Legends";
    sess.is_active = true;
    int64_t sess_id = db.create_session(sess);
    GR_ASSERT(sess_id > 0);

    // Add 5 segments of 2000ms each: [10000-12000], [12000-14000], [14000-16000], [16000-18000], [18000-20000]
    for (uint32_t i = 0; i < 5; ++i) {
        VideoSegmentRecord seg;
        seg.session_id = sess_id;
        seg.segment_index = i;
        seg.file_path = ring.allocate_segment_path(sess_id, i).string();
        seg.start_time_ms = 10000 + i * 2000;
        seg.end_time_ms = seg.start_time_ms + 2000;
        seg.duration_ms = 2000;
        seg.size_bytes = 4096;
        seg.is_complete = true;
        GR_ASSERT(db.add_segment(seg) > 0);
    }

    // Protect segment 0 and 1 ([10000-14000]) by creating a saved Clip!
    ClipRecord clip;
    clip.session_id = sess_id;
    clip.title = "Protected Opening Clip";
    clip.start_time_ms = 10500;
    clip.end_time_ms = 13500;
    int64_t clip_id = db.create_clip(clip);
    GR_ASSERT(clip_id > 0);

    // Now unprotected segments are seg 2, 3, 4 (total 6 seconds = 6000ms). Add seg 5 ([20000-22000]) -> 8s unprotected!
    VideoSegmentRecord seg5;
    seg5.session_id = sess_id;
    seg5.segment_index = 5;
    seg5.file_path = ring.allocate_segment_path(sess_id, 5).string();
    seg5.start_time_ms = 20000;
    seg5.end_time_ms = 22000;
    seg5.duration_ms = 2000;
    seg5.size_bytes = 4096;
    seg5.is_complete = true;
    GR_ASSERT(db.add_segment(seg5) > 0);

    uint32_t evicted = ring.enforce_limits();
    GR_ASSERT(evicted == 1);  // Only seg 2 (the oldest UNPROTECTED segment) should be evicted!

    auto remaining = db.get_segments_for_session(sess_id);
    GR_ASSERT(remaining.size() == 5);
    // Verify protected segments 0 and 1 are still present!
    GR_ASSERT(remaining[0].segment_index == 0 && remaining[0].protected_ref_count == 1);
    GR_ASSERT(remaining[1].segment_index == 1 && remaining[1].protected_ref_count == 1);
    GR_ASSERT(remaining[2].segment_index == 3);  // segment 2 was evicted!

    // Delete the clip and verify segments 0 and 1 become unprotected and evictable
    GR_ASSERT(db.delete_clip(clip_id));
    uint32_t evicted_after = ring.enforce_limits();
    GR_ASSERT(evicted_after == 2);

    std::cout << "[PASS] test_ring_buffer_and_clip_protection\n";
    return true;
}

bool test_timeline_highlight_viewer_and_sdk_ipc(const std::filesystem::path& tmp_dir) {
    MediaDatabase db;
    GR_ASSERT(db.open(tmp_dir / "timeline_test.sqlite3"));
    TimelineController timeline(db);
    IpcEventServer ipc(timeline);

    RecordingSessionRecord sess;
    sess.start_time_ms = 100000;
    sess.mode = RecordingMode::Background;
    sess.fps = 60;
    int64_t sess_id = db.create_session(sess);
    for (uint32_t i = 0; i < 10; ++i) {
        VideoSegmentRecord seg;
        seg.session_id = sess_id;
        seg.segment_index = i;
        seg.start_time_ms = 100000 + i * 2000;
        seg.end_time_ms = seg.start_time_ms + 2000;
        seg.duration_ms = 2000;
        seg.size_bytes = 1024;
        db.add_segment(seg);
    }

    timeline.set_active_session(sess_id, 60);
    timeline.seek(100000);

    // User marker at 104000
    int64_t m_user = timeline.add_user_marker(104000, "Nice Snipe", "Headshot at mid");
    GR_ASSERT(m_user > 0);

    // SDK event marker at 112000 using C SDK formatter
    GamersRecorderSdkEvent sdk_ev{};
    sdk_ev.name = "Dragon Slain";
    sdk_ev.description = "Elder Dragon Objective";
    sdk_ev.icon = "dragon";
    sdk_ev.color = "#EF4444";
    sdk_ev.game_state = "InGame";
    sdk_ev.game_mode = "Ranked 5v5";
    sdk_ev.metadata_json = R"({"level":16,"team":"Blue"})";
    sdk_ev.timestamp_ms = 112000;

    char json_buf[2048];
    int len = gamers_recorder_sdk_format_event_json(&sdk_ev, json_buf, sizeof(json_buf));
    GR_ASSERT(len > 0);
    int64_t m_sdk = ipc.process_incoming_json_payload(std::string(json_buf, static_cast<size_t>(len)));
    GR_ASSERT(m_sdk > 0);

    // Highlight Viewer navigation (Section 4.3)
    auto next1 = timeline.jump_to_next_event();
    GR_ASSERT(next1.has_value() && next1->id == m_user);
    GR_ASSERT(timeline.playhead_ms() == 104000);

    auto next2 = timeline.jump_to_next_event();
    GR_ASSERT(next2.has_value() && next2->id == m_sdk);
    GR_ASSERT(timeline.playhead_ms() == 112000);

    auto prev1 = timeline.jump_to_prev_event();
    GR_ASSERT(prev1.has_value() && prev1->id == m_user);
    GR_ASSERT(timeline.playhead_ms() == 104000);

    // Clip suggestion from event
    auto suggestion = timeline.create_clip_suggestion_from_event(m_sdk, 4000, 4000);
    GR_ASSERT(suggestion.has_value());
    GR_ASSERT(suggestion->start_time_ms == 108000);
    GR_ASSERT(suggestion->end_time_ms == 116000);

    // Frame stepping
    timeline.step_frames(1);
    GR_ASSERT(timeline.playhead_ms() > 104000);

    std::cout << "[PASS] test_timeline_highlight_viewer_and_sdk_ipc\n";
    return true;
}

bool test_clip_editor_and_sharing(const std::filesystem::path& tmp_dir) {
    MediaDatabase db;
    GR_ASSERT(db.open(tmp_dir / "clip_share_test.sqlite3"));
    TimelineController timeline(db);
    ClipEditor editor(db, timeline);
    ShareManager shares(db, 47891);

    RecordingSessionRecord sess;
    sess.start_time_ms = 50000;
    sess.mode = RecordingMode::Background;
    int64_t sess_id = db.create_session(sess);
    for (uint32_t i = 0; i < 6; ++i) {
        VideoSegmentRecord seg;
        seg.session_id = sess_id;
        seg.segment_index = i;
        seg.start_time_ms = 50000 + i * 2000;
        seg.end_time_ms = seg.start_time_ms + 2000;
        seg.duration_ms = 2000;
        seg.size_bytes = 2048;
        db.add_segment(seg);
    }
    timeline.set_active_session(sess_id, 60);
    timeline.update_live_edge(62000);
    timeline.add_user_marker(55000, "Mid Clip Event");

    editor.begin_clip_at_playhead(2000, 4000);
    editor.set_clip_start(52000);
    editor.set_clip_end(58000);
    int64_t clip_id = editor.save_draft_clip("Epic Highlight", "Initial note");
    GR_ASSERT(clip_id > 0);

    // Markers inside clip are preserved
    auto clip_markers = editor.get_markers_for_clip(clip_id);
    GR_ASSERT(clip_markers.size() == 1 && clip_markers[0].name == "Mid Clip Event");

    // Non-destructive re-edit of clip boundaries
    GR_ASSERT(editor.open_saved_clip(clip_id));
    GR_ASSERT(editor.save_modified_bounds(clip_id, 50000, 60000));
    GR_ASSERT(editor.rename_and_annotate_clip(clip_id, "Updated Title", "Updated notes"));

    // Export MP4 with stream copy
    Mp4ExportOptions opts;
    opts.output_path = tmp_dir / "out_clip.mp4";
    opts.keep_original_quality = true;
    auto exp = editor.export_clip_to_mp4(clip_id, opts);
    GR_ASSERT(exp.success);
    GR_ASSERT(exp.stream_copied_segments == 5);
    GR_ASSERT(exp.boundary_reencoded_segments == 0);
    GR_ASSERT(std::filesystem::exists(opts.output_path));

    // LAN Share & QR Code & 48h Ephemeral Link
    auto lan = shares.create_lan_share(clip_id);
    GR_ASSERT(shares.is_share_token_valid(lan.token));
    std::string html = shares.render_lan_download_html(lan.token);
    GR_ASSERT(html.find("Updated Title") != std::string::npos);
    GR_ASSERT(html.find("<svg") != std::string::npos);

    auto cloud = shares.create_temporary_cloud_link(clip_id, 48, true);
    GR_ASSERT(cloud.expires_at_ms - cloud.created_at_ms == 48LL * 3600 * 1000);
    GR_ASSERT(shares.is_share_token_valid(cloud.token));
    // Verify expired after 49 hours
    GR_ASSERT(!shares.is_share_token_valid(cloud.token, cloud.created_at_ms + 49LL * 3600 * 1000));
    // Verify early revocation
    GR_ASSERT(shares.revoke_share(cloud.token));
    GR_ASSERT(!shares.is_share_token_valid(cloud.token));

    std::cout << "[PASS] test_clip_editor_and_sharing\n";
    return true;
}

bool test_hardware_encoder_and_crash_recovery(const std::filesystem::path& tmp_dir) {
    // Hardware encoder policy (Section 12.2)
    HardwareEncoderCapability intel_cap;
    intel_cap.backend = HardwareEncoderBackend::OneVPL;
    intel_cap.supports_h264 = true;
    intel_cap.supports_hevc = true;
    intel_cap.supports_av1 = false;

    // Requesting AV1 when hardware doesn't support AV1 and software fallback is false must refuse CPU fallback
    auto resolved_no_sw = SegmentedMediaWriter::resolve_backend(
        HardwareEncoderBackend::Auto, VideoCodec::AV1, false, {intel_cap});
    GR_ASSERT(resolved_no_sw == HardwareEncoderBackend::Auto);

    // When user explicitly enables software fallback, SoftwareFallback is allowed
    auto resolved_with_sw = SegmentedMediaWriter::resolve_backend(
        HardwareEncoderBackend::Auto, VideoCodec::AV1, true, {intel_cap});
    GR_ASSERT(resolved_with_sw == HardwareEncoderBackend::SoftwareFallback);

    // Crash recovery (Section 11.3 & 15)
    MediaDatabase db;
    GR_ASSERT(db.open(tmp_dir / "crash_test.sqlite3"));
    RecordingSessionRecord crashed_sess;
    crashed_sess.start_time_ms = 200000;
    crashed_sess.is_active = true;  // Simulates abnormal exit
    int64_t sid = db.create_session(crashed_sess);

    VideoSegmentRecord good_seg;
    good_seg.session_id = sid;
    good_seg.segment_index = 0;
    good_seg.start_time_ms = 200000;
    good_seg.end_time_ms = 202000;
    good_seg.duration_ms = 2000;
    good_seg.size_bytes = 8192;
    good_seg.is_complete = true;
    db.add_segment(good_seg);

    VideoSegmentRecord corrupt_seg;
    corrupt_seg.session_id = sid;
    corrupt_seg.segment_index = 1;
    corrupt_seg.start_time_ms = 202000;
    corrupt_seg.end_time_ms = 204000;
    corrupt_seg.duration_ms = 2000;
    corrupt_seg.size_bytes = 0;
    corrupt_seg.is_complete = false;
    db.add_segment(corrupt_seg);

    auto report = db.recover_unclosed_sessions();
    GR_ASSERT(report.recovered_sessions == 1);
    GR_ASSERT(report.valid_segments_kept == 1);
    GR_ASSERT(report.corrupt_segments_removed == 1);

    auto recovered = db.get_session(sid);
    GR_ASSERT(recovered.has_value());
    GR_ASSERT(!recovered->is_active && recovered->recovered);
    GR_ASSERT(recovered->end_time_ms == 202000);

    std::cout << "[PASS] test_hardware_encoder_and_crash_recovery\n";
    return true;
}

bool test_ui_tray_screenshots_and_search(const std::filesystem::path& tmp_dir) {
    RecorderOrchestrator app(tmp_dir / "ui_search_test");
    GR_ASSERT(app.initialize(true));
    GR_ASSERT(!app.main_window().is_visible());  // Started minimized to tray
    GR_ASSERT(app.state() == RecordingState::Idle);  // Does NOT auto-record on startup
    GR_ASSERT(app.set_recording_mode(RecordingMode::Background));
    GR_ASSERT(app.state() == RecordingState::BackgroundRecording);

    // Floating HUD Steam Overlay & capture exclusion (Section 6)
    GR_ASSERT(app.hud().is_excluded_from_capture());
    GR_ASSERT(app.hud().is_full_screen_overlay());
    app.hud().show();
    GR_ASSERT(app.hud().is_visible());
    app.hud().set_opacity(0.75f);
    GR_ASSERT(app.hud().opacity() > 0.74f && app.hud().opacity() < 0.76f);

    // Storage root switching support
    app.ring_buffer().set_storage_root(tmp_dir / "custom_media");
    GR_ASSERT(app.ring_buffer().storage_root() == (tmp_dir / "custom_media"));

    // MainWindow tab switching, UI scale, & close-to-tray behavior
    app.main_window().set_ui_scale(1.2f);
    GR_ASSERT(app.main_window().ui_scale() > 1.19f && app.main_window().ui_scale() < 1.21f);
    app.main_window().show_and_Switch_tab(MainViewTab::CaptureContent);
    GR_ASSERT(app.main_window().is_visible());
    GR_ASSERT(app.main_window().active_tab() == MainViewTab::CaptureContent);
    app.main_window().show_and_Switch_tab(MainViewTab::ClipEditor);
    GR_ASSERT(app.main_window().active_tab() == MainViewTab::ClipEditor);
    GR_ASSERT(app.main_window().handle_close_request());  // Returns true = minimized to tray
    GR_ASSERT(!app.main_window().is_visible());

    // TrayController menu & lock screen pause/resume (Section 11 & 15)
    auto menu_items = app.tray().build_context_menu_items();
    GR_ASSERT(menu_items.size() == 10);
    app.on_session_lock_changed(true);
    GR_ASSERT(app.state() == RecordingState::Paused);
    app.on_session_lock_changed(false);
    GR_ASSERT(app.state() == RecordingState::BackgroundRecording);

    // Foreground app switch auto-marker & Do-Not-Record app auto-stop (Section 3.4, 4.2, 15)
    AppProfile blocked;
    blocked.exe_name = "private_vault.exe";
    blocked.mode = RecordingMode::Off;
    app.config().set_app_profile(blocked);

    app.on_foreground_app_changed("eldenring.exe", "ELDEN RING");
    auto markers = app.timeline().list_highlight_events();
    bool found_switch_marker = false;
    for (const auto& m : markers) {
        if (m.type == MarkerType::AutoAppSwitch) found_switch_marker = true;
    }
    GR_ASSERT(found_switch_marker);

    // Search & filter sessions by marker keyword and app name (Section 9.3)
    MediaQueryFilter filter;
    filter.marker_type = MarkerType::AutoAppSwitch;
    auto matched_sessions = app.db().query_sessions(filter);
    GR_ASSERT(!matched_sessions.empty());

    // Switching to blocked app stops recording immediately
    app.on_foreground_app_changed("private_vault.exe", "Private Vault");
    GR_ASSERT(app.state() == RecordingState::Idle);

    app.shutdown();
    std::cout << "[PASS] test_ui_tray_screenshots_and_search\n";
    return true;
}

bool test_full_orchestrator_end_to_end(const std::filesystem::path& tmp_dir) {
    GR_ASSERT(RecorderOrchestrator::run_self_test(tmp_dir / "orchestrator_e2e"));
    std::cout << "[PASS] test_full_orchestrator_end_to_end\n";
    return true;
}

}  // namespace

int main() {
    auto test_root = std::filesystem::temp_directory_path() / "gamers_recorder_unit_tests";
    std::error_code ec;
    std::filesystem::remove_all(test_root, ec);
    std::filesystem::create_directories(test_root, ec);

    bool ok = true;
    ok = ok && test_config_and_app_profiles(test_root);
    ok = ok && test_hotkeys_and_conflicts(test_root);
    ok = ok && test_ring_buffer_and_clip_protection(test_root);
    ok = ok && test_timeline_highlight_viewer_and_sdk_ipc(test_root);
    ok = ok && test_clip_editor_and_sharing(test_root);
    ok = ok && test_hardware_encoder_and_crash_recovery(test_root);
    ok = ok && test_ui_tray_screenshots_and_search(test_root);
    ok = ok && test_full_orchestrator_end_to_end(test_root);

    std::filesystem::remove_all(test_root, ec);
    if (ok) {
        std::cout << "\nAll gamers_recorder v" << kAppVersion << " unit & integration tests PASSED!\n";
        return 0;
    }
    return 1;
}
