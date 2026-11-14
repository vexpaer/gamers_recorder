#pragma once

#include "gamers_recorder/clip/clip_editor.hpp"
#include "gamers_recorder/core/config_manager.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace gamers_recorder {

enum class HudButtonAction {
    AddMarker = 0,
    SaveRecentClip = 1,
    TogglePauseResume = 2,
    PlayPauseTimeline = 4,
    PrevEvent = 5,
    NextEvent = 6,
    BeginClipDraft = 7,
    SetClipStart = 8,
    SetClipEnd = 9,
    SaveClipDraft = 10,
    HideHud = 12,
    Rewind5s = 13,
    FastForward5s = 14,
    TakeScreenshot = 15,
    ToggleManualRecording = 16
};

struct HudButtonRect {
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
    HudButtonAction action = HudButtonAction::AddMarker;
    std::wstring label;
    bool primary = false;
    bool danger = false;
};

class FloatingHudWindow {
public:
    using ActionHandler = std::function<void(HudButtonAction action)>;

    FloatingHudWindow(ConfigManager& config_mgr, TimelineController& timeline, ClipEditor& clip_editor);
    ~FloatingHudWindow();

    bool create();
    void destroy();

    // Instant show/hide (<200 ms) without stealing foreground focus
    void show();
    void hide();
    void toggle_visibility();
    bool is_visible() const { return visible_; }

    // Always Steam-style full-screen dimmed overlay
    bool is_full_screen_overlay() const { return true; }
    void set_opacity(float opacity);
    float opacity() const;

    // Ensure WDA_EXCLUDEFROMCAPTURE is active so HUD is never recorded
    void set_exclude_from_capture(bool exclude);
    bool is_excluded_from_capture() const { return excluded_from_capture_; }

    void update_recording_metrics(RecordingState state, int64_t session_duration_ms, int64_t buffer_duration_ms);
    void refresh_rec_badge_visibility();
    void trigger_button(HudButtonAction action);
    void set_action_handler(ActionHandler handler);

    uint64_t native_handle() const { return hwnd_; }
    void render_frame();

    // Win32 event handlers called from WndProc
    void on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height);
    void on_paint_backdrop_hdc(void* hdc_ptr, int32_t width, int32_t height);
    void on_paint_rec_badge_hdc(void* hdc_ptr, int32_t width, int32_t height);
    bool on_mouse_down(int32_t x, int32_t y);
    void on_mouse_move(int32_t x, int32_t y, bool left_button_held);
    void on_mouse_up();
    bool on_mouse_wheel(int32_t x, int32_t y, int32_t delta, bool ctrl_held);
    bool on_key_down(uint32_t vk_code);
    int32_t cursor_type_at(int32_t x, int32_t y) const;  // 0=arrow, 1=sizewe, 2=sizeall

private:
    enum class TimelineDragMode {
        None = 0,
        ScrubPlayhead = 1,
        MoveClipBar = 2,
        ResizeClipStart = 3,
        ResizeClipEnd = 4
    };

    void apply_window_styles();
    void rebuild_button_layout(int32_t width, int32_t height);
    void get_visible_timeline_bounds(int64_t& out_vis_min, int64_t& out_vis_max,
                                     int64_t& out_total_min, int64_t& out_total_max) const;
    int64_t time_from_x(int32_t x) const;
    int32_t x_from_time(int64_t t_ms) const;

    ConfigManager& config_mgr_;
    TimelineController& timeline_;
    ClipEditor& clip_editor_;
    mutable std::mutex mutex_;
    uint64_t hwnd_ = 0;
    uint64_t backdrop_hwnd_ = 0;
    uint64_t rec_badge_hwnd_ = 0;
    bool visible_ = false;
    bool excluded_from_capture_ = true;
    RecordingState state_ = RecordingState::Idle;
    int64_t session_duration_ms_ = 0;
    int64_t buffer_duration_ms_ = 0;
    uint32_t pulse_tick_ = 0;

    TimelineDragMode drag_mode_ = TimelineDragMode::None;
    int64_t drag_anchor_time_ms_ = 0;
    int64_t drag_orig_clip_start_ms_ = 0;
    int64_t drag_orig_clip_end_ms_ = 0;

    double timeline_zoom_ = 1.0;
    double timeline_view_start_norm_ = 0.0;

    int32_t hover_x_ = -1;
    int32_t hover_y_ = -1;
    std::vector<HudButtonRect> buttons_;
    ScreenRect video_stage_rect_{24, 62, 992, 430};
    ScreenRect timeline_bar_rect_{24, 506, 992, 46};
    ActionHandler action_handler_;
};

}  // namespace gamers_recorder
