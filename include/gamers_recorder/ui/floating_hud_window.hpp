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
    ToggleCompactExpanded = 3,
    PlayPauseTimeline = 4,
    PrevEvent = 5,
    NextEvent = 6,
    BeginClipDraft = 7,
    SetClipStart = 8,
    SetClipEnd = 9,
    SaveClipDraft = 10,
    OpenClipEditorWindow = 11,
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

    // Section 6 & 14.1: Instant show/hide (<200 ms) without stealing foreground focus
    void show();
    void hide();
    void toggle_visibility();
    bool is_visible() const { return visible_; }

    // Section 6.1, 6.2, 6.3: Compact vs Expanded / Steam Overlay mode, opacity, position, click-through
    void set_expanded_mode(bool expanded);
    bool is_expanded_mode() const;
    void set_full_screen_overlay(bool enabled);
    bool is_full_screen_overlay() const;
    void set_opacity(float opacity);
    float opacity() const;
    void set_position(int32_t x, int32_t y);
    void set_mouse_click_through(bool enabled);
    bool is_mouse_click_through() const;

    // Section 6.4: Ensure WDA_EXCLUDEFROMCAPTURE is active so HUD is never recorded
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
    void on_window_moved(int32_t new_x, int32_t new_y);

private:
    void apply_window_styles();
    void rebuild_button_layout(int32_t width, int32_t height, bool steam_overlay, bool expanded);
    void seek_from_x(int32_t x);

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
    bool scrubbing_ = false;
    int32_t hover_x_ = -1;
    int32_t hover_y_ = -1;
    std::vector<HudButtonRect> buttons_;
    ScreenRect video_stage_rect_{24, 62, 992, 430};
    ScreenRect timeline_bar_rect_{24, 506, 992, 44};
    ActionHandler action_handler_;
};

}  // namespace gamers_recorder
