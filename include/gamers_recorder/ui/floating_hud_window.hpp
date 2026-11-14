#pragma once

#include "gamers_recorder/clip/clip_editor.hpp"
#include "gamers_recorder/core/config_manager.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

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
    OpenClipEditorWindow = 11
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

    // Section 6.1, 6.2, 6.3: Compact vs Expanded mode, opacity, position, click-through
    void set_expanded_mode(bool expanded);
    bool is_expanded_mode() const;
    void set_opacity(float opacity);
    float opacity() const;
    void set_position(int32_t x, int32_t y);
    void set_mouse_click_through(bool enabled);
    bool is_mouse_click_through() const;

    // Section 6.4: Ensure WDA_EXCLUDEFROMCAPTURE is active so HUD is never recorded
    bool is_excluded_from_capture() const { return excluded_from_capture_; }

    void update_recording_metrics(RecordingState state, int64_t session_duration_ms, int64_t buffer_duration_ms);
    void trigger_button(HudButtonAction action);
    void set_action_handler(ActionHandler handler);

    uint64_t native_handle() const { return hwnd_; }
    void render_frame();

private:
    void apply_window_styles();

    ConfigManager& config_mgr_;
    TimelineController& timeline_;
    ClipEditor& clip_editor_;
    mutable std::mutex mutex_;
    uint64_t hwnd_ = 0;
    bool visible_ = false;
    bool excluded_from_capture_ = true;
    RecordingState state_ = RecordingState::BackgroundRecording;
    int64_t session_duration_ms_ = 0;
    int64_t buffer_duration_ms_ = 0;
    ActionHandler action_handler_;
};

}  // namespace gamers_recorder
