#pragma once

#include "gamers_recorder/clip/clip_editor.hpp"
#include "gamers_recorder/core/config_manager.hpp"
#include "gamers_recorder/screenshot/screenshot_manager.hpp"
#include "gamers_recorder/sharing/share_manager.hpp"
#include "gamers_recorder/storage/media_database.hpp"
#include "gamers_recorder/storage/ring_buffer_manager.hpp"
#include "gamers_recorder/timeline/ipc_event_server.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"
#include "gamers_recorder/ui/floating_hud_window.hpp"
#include "gamers_recorder/ui/tray_controller.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace gamers_recorder {

enum class UiControlId : uint32_t {
    TabLibrary = 100,
    TabCaptureContent = 101,
    TabClipEditor = 102,
    TabSettings = 103,

    // Sidebar Bottom Quick Actions
    QuickToggleManualRec = 110,
    QuickPauseResume = 111,
    QuickAddMarker = 112,
    QuickSave30s = 113,
    QuickTakeScreenshot = 114,

    // Capture Content (Video Previews & Audio Mixer)
    CapModeMonitor = 150,
    CapModeMultiMonitor = 151,
    CapModeActiveFollow = 152,
    CapModeFullscreenGame = 153,
    CapModeRegion = 154,
    CapRefreshSources = 155,
    CapSelectSourceBase = 160,
    CapToggleSystemMute = 180,
    CapToggleGameAudioOnly = 181,
    CapToggleMicMute = 182,

    // Library Filter & Actions
    LibFilterAll = 200,
    LibFilterSessions = 201,
    LibFilterClips = 202,
    LibFilterScreenshots = 203,
    LibOpenSessionBase = 210,
    LibQuickClipSessionBase = 220,
    LibEditClipBase = 230,
    LibExportClipBase = 240,
    LibShareClipBase = 250,
    LibCopyClipBase = 260,
    LibDeleteClipBase = 270,
    LibCopyShotBase = 280,
    LibDeleteShotBase = 290,

    // Clip Editor & Timeline Actions
    EdPrevEvent = 300,
    EdRewind5s = 301,
    EdStepBack = 302,
    EdPlayPause = 303,
    EdStepForward = 304,
    EdFastForward5s = 305,
    EdNextEvent = 306,
    EdSpeedDropdown = 307,
    EdSaveClipInstant = 308,
    EdMoreMenu = 309,
    EdEmitDemoSdkEvent = 310,
    EdBeginClipDraft = 311,
    EdSetClipStart = 312,
    EdSetClipEnd = 313,
    EdExportMp4 = 314,
    EdCopyVideoFile = 315,
    EdOpenShareModal = 316,
    EdCopyLanUrl = 320,
    EdCopyCloudUrl = 321,
    EdRevokeShare = 322,
    EdCloseShareModal = 323,

    // Settings Secondary Sub-Tabs
    SetSubGeneralStorage = 400,
    SetSubVideoCapture = 401,
    SetSubAudio = 402,
    SetSubOverlay = 403,
    SetSubShortcuts = 404,
    SetSubAppProfiles = 405,

    // Settings Dropdown Triggers & Buttons
    SetDropRecordingMode = 410,
    SetBrowseMediaDir = 411,
    SetOpenMediaDir = 412,
    SetBrowseScreenshotDir = 413,
    SetDropBufferDuration = 414,
    SetDropLowDiskThreshold = 416,
    SetDropScreenshotFormat = 417,
    SetToggleAutostart = 418,
    SetToggleMinimizeToTray = 419,
    SetTogglePauseOnLock = 420,
    SetCheckUpdates = 421,
    SetDownloadUpdate = 422,

    SetDropCaptureTarget = 430,
    SetDropResolution = 431,
    SetDropFrameRate = 432,
    SetDropVideoCodec = 433,
    SetDropEncoderBackend = 434,
    SetDropQualityBitrate = 435,
    SetToggleHdr = 436,
    SetToggleCursor = 437,
    SetToggleSoftwareFallback = 438,

    SetToggleSystemAudio = 440,
    SetDropGameAudioOnly = 441,
    SetDropSystemVolume = 442,
    SetToggleMicAudio = 443,
    SetDropMicVolume = 444,
    SetToggleMicMono = 445,
    SetToggleMicAutoGain = 446,
    SetDropAudioSampleRate = 447,
    SetDropAudioBitrate = 448,

    SetDropBackdropDim = 451,
    SetDropHudOpacity = 452,
    SetToggleRecCornerBadge = 453,
    SetToggleHotkeyNotif = 454,
    SetToggleExcludeCapture = 455,

    SetRebindHotkeyBase = 460,
    SetRestoreDefaultHotkeys = 469,

    SetAddExeProfilePicker = 470,
    SetAddSampleAppProfile = 471,
    SetCycleAppProfileModeBase = 475,
    SetDeleteAppProfileBase = 485,
    SetResetDefaults = 499
};

struct UiClickableButton {
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
    UiControlId id = UiControlId::TabLibrary;
    int64_t item_id = 0;
    std::wstring label;
    bool primary = false;
    bool danger = false;
    bool active = false;
    bool is_toggle = false;
    bool is_dropdown = false;
};

struct DropdownOption {
    int32_t value = 0;
    std::wstring label;
    bool selected = false;
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
};

struct CaptureSourceCard {
    bool is_monitor = false;
    bool is_multi_monitor = false;
    int32_t monitor_index = 0;
    uint64_t hwnd = 0;
    std::wstring title;
    std::string raw_title;
    std::string exe_name;
    ScreenRect bounds{};
    void* preview_bmp = nullptr;  // HBITMAP on Win32
    int32_t bmp_w = 0;
    int32_t bmp_h = 0;
};

class MainWindow {
public:
    struct HostCallbacks {
        std::function<RecordingState()> get_recording_state;
        std::function<void()> toggle_manual_recording;
        std::function<void()> toggle_pause_resume;
        std::function<void()> take_screenshot;
        std::function<void()> toggle_floating_hud;
        std::function<void()> on_timer_tick;
        std::function<void(int)> on_hotkey_id;
        std::function<void(bool)> on_session_lock;
        std::function<void()> on_apply_config;
        std::function<void()> on_request_exit;
    };

    MainWindow(
        ConfigManager& config_mgr,
        MediaDatabase& db,
        RingBufferManager& ring_buffer,
        TimelineController& timeline,
        ClipEditor& clip_editor,
        ShareManager& share_mgr);
    ~MainWindow();

    void set_auxiliary_controllers(
        ScreenshotManager* screenshots,
        IpcEventServer* ipc_server,
        FloatingHudWindow* hud,
        TrayController* tray);
    void set_host_callbacks(HostCallbacks callbacks);

    bool create(bool start_minimized_to_tray = false);
    void destroy();

    // Closing main window minimizes to system tray instead of exiting
    bool handle_close_request();
    void show_and_Switch_tab(MainViewTab tab);
    void hide_to_tray();

    bool is_visible() const { return visible_; }
    MainViewTab active_tab() const { return active_tab_; }
    SettingsSubTab active_settings_subtab() const { return settings_sub_tab_; }
    float ui_scale() const { return ui_scale_; }
    void set_ui_scale(float scale);
    uint64_t native_handle() const { return hwnd_; }

    void set_status_banner(const std::string& message);
    void render();

    // Win32 WndProc handlers
    void on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height);
    void on_mouse_down(int32_t x, int32_t y, bool right_button);
    void on_mouse_move(int32_t x, int32_t y, bool left_button_held);
    void on_mouse_up();
    bool on_mouse_wheel(int32_t x, int32_t y, int32_t delta, bool ctrl_held);
    bool on_key_down(uint32_t vk_code);
    int32_t cursor_type_at(int32_t phys_x, int32_t phys_y) const;
    void on_timer();
    void on_hotkey(int hotkey_id);
    void on_tray_notification(uint32_t lparam_msg);
    void on_session_change(uint32_t state_code);

private:
    enum class TimelineDragMode {
        None = 0,
        ScrubPlayhead = 1,
        MoveClipBar = 2,
        ResizeClipStart = 3,
        ResizeClipEnd = 4
    };

    void execute_control(UiControlId id, int64_t item_id, const UiClickableButton* anchor = nullptr);
    void open_dropdown(UiControlId owner_id, int64_t item_id, const UiClickableButton& anchor, std::vector<DropdownOption> options);
    void apply_dropdown_selection(UiControlId owner_id, int64_t item_id, int32_t value);
    void close_dropdown();

    // Timeline math helpers (zoomable + clip bar drag)
    void get_visible_timeline_bounds(int64_t& out_vis_min, int64_t& out_vis_max,
                                     int64_t& out_total_min, int64_t& out_total_max) const;
    int64_t time_from_x(int32_t logical_x) const;
    int32_t x_from_time(int64_t t_ms) const;

    // Capture Content live previews & OBS audio meter polling
    void refresh_capture_sources();
    void update_one_capture_thumbnail(size_t index);
    void clear_capture_sources();
    void poll_audio_levels();

    // GitHub Release native updater
    void trigger_update_check();
    void trigger_update_download();

    ConfigManager& config_mgr_;
    MediaDatabase& db_;
    RingBufferManager& ring_buffer_;
    TimelineController& timeline_;
    ClipEditor& clip_editor_;
    ShareManager& share_mgr_;

    ScreenshotManager* screenshots_ = nullptr;
    IpcEventServer* ipc_server_ = nullptr;
    FloatingHudWindow* hud_ = nullptr;
    TrayController* tray_ = nullptr;
    HostCallbacks callbacks_{};

    uint64_t hwnd_ = 0;
    bool visible_ = false;
    MainViewTab active_tab_ = MainViewTab::Library;
    SettingsSubTab settings_sub_tab_ = SettingsSubTab::GeneralStorage;
    int32_t library_filter_mode_ = 0;  // 0=All, 1=Sessions, 2=Clips, 3=Screenshots
    std::string status_banner_;
    float ui_scale_ = 1.0f;

    std::vector<UiClickableButton> buttons_;
    ScreenRect timeline_scrub_rect_{250, 500, 960, 52};
    TimelineDragMode timeline_drag_mode_ = TimelineDragMode::None;
    int64_t drag_anchor_time_ms_ = 0;
    int64_t drag_orig_clip_start_ms_ = 0;
    int64_t drag_orig_clip_end_ms_ = 0;
    double timeline_zoom_ = 1.0;
    double timeline_view_start_norm_ = 0.0;

    int32_t hover_x_ = -1;
    int32_t hover_y_ = -1;
    uint32_t pulse_tick_ = 0;

    // Capture Content state
    std::vector<CaptureSourceCard> capture_sources_;
    size_t next_thumb_refresh_idx_ = 0;
    ScreenRect sys_slider_rect_{0, 0, 0, 0};
    ScreenRect mic_slider_rect_{0, 0, 0, 0};
    int32_t dragging_audio_slider_ = 0;  // 0=none, 1=sys, 2=mic
    float sys_audio_peak_ = 0.0f;
    float sys_audio_peak_hold_ = 0.0f;
    float mic_audio_peak_ = 0.0f;
    float mic_audio_peak_hold_ = 0.0f;

    // Updater state
    std::shared_ptr<std::atomic<bool>> alive_flag_ = std::make_shared<std::atomic<bool>>(true);
    mutable std::mutex update_mutex_;
    bool update_checking_ = false;
    bool update_downloading_ = false;
    std::string update_status_text_ = "当前版本 v" + std::string(kAppVersion);
    std::string latest_release_tag_;
    std::string latest_download_url_;

    // Floating Popup Dropdown Menu state
    bool dropdown_open_ = false;
    UiControlId dropdown_owner_id_ = UiControlId::TabLibrary;
    int64_t dropdown_item_id_ = 0;
    ScreenRect dropdown_rect_{0, 0, 220, 120};
    std::vector<DropdownOption> dropdown_options_;

    // Interactive Hotkey Capture state
    std::optional<HotkeyAction> capturing_hotkey_;

    // Share QR modal state in Clip Editor
    bool share_modal_open_ = false;
    int64_t shared_clip_id_ = 0;
    ShareRecord active_lan_share_{};
    ShareRecord active_cloud_share_{};
    QrCodeMatrix active_qr_matrix_{};
};

}  // namespace gamers_recorder
