#pragma once

#include "gamers_recorder/storage/media_database.hpp"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace gamers_recorder {

struct TimeRange {
    int64_t start_ms = 0;
    int64_t end_ms = 0;
};

struct ClipSuggestion {
    int64_t session_id = 0;
    int64_t center_event_id = 0;
    int64_t start_time_ms = 0;
    int64_t end_time_ms = 0;
    std::string suggested_title;
    std::string suggested_notes;
};

struct TimelineSnapshot {
    int64_t session_id = 0;
    int64_t earliest_playable_ms = 0;
    int64_t latest_live_ms = 0;
    int64_t playhead_ms = 0;
    bool is_playing = false;
    double playback_rate = 1.0;
    bool highlight_only_mode = false;
    std::vector<TimeRange> playable_ranges;
    std::vector<int64_t> session_boundaries_ms;
    std::vector<TimelineMarkerRecord> markers;
    std::vector<ClipRecord> clips;
};

class TimelineController {
public:
    explicit TimelineController(MediaDatabase& db);

    void set_active_session(int64_t session_id, uint32_t fps = 60);
    int64_t active_session_id() const;

    // Section 4.1 & 7.1: Playback & Timeline Navigation
    void update_live_edge(int64_t live_timestamp_ms);
    void seek(int64_t target_ms);
    void play();
    void pause();
    void toggle_play_pause();
    void set_playback_rate(double rate);
    double playback_rate() const;
    void step_frames(int32_t frame_delta);
    void fast_forward(int64_t delta_ms = 5000);
    void rewind(int64_t delta_ms = 5000);
    int64_t playhead_ms() const;
    bool is_playing() const;

    // Section 4.2: Event Markers (User, Auto, App SDK)
    int64_t add_user_marker(int64_t timestamp_ms, const std::string& label, const std::string& note = "");
    int64_t add_auto_marker(int64_t timestamp_ms, MarkerType type, const std::string& name, const std::string& desc = "");
    int64_t add_sdk_event_marker(const TimelineMarkerRecord& sdk_marker);
    bool edit_marker(int64_t marker_id, const std::string& new_name, const std::string& new_desc);
    bool remove_marker(int64_t marker_id);

    // Section 4.3: Highlight Viewer
    void set_highlight_only_mode(bool enabled);
    bool highlight_only_mode() const;
    std::optional<TimelineMarkerRecord> jump_to_next_event();
    std::optional<TimelineMarkerRecord> jump_to_prev_event();
    std::vector<TimelineMarkerRecord> list_highlight_events() const;
    std::optional<ClipSuggestion> create_clip_suggestion_from_event(
        int64_t marker_id,
        uint32_t pre_pad_ms = 15000,
        uint32_t post_pad_ms = 15000) const;

    // Section 4.1: Build complete real-time Timeline state for HUD & Clip Editor
    TimelineSnapshot get_snapshot() const;

    // Find the video segment file covering a given timestamp for playback / hover thumbnail
    std::optional<VideoSegmentRecord> find_segment_at(int64_t timestamp_ms) const;

private:
    MediaDatabase& db_;
    mutable std::mutex mutex_;
    int64_t active_session_id_ = 0;
    uint32_t session_fps_ = 60;
    int64_t playhead_ms_ = 0;
    int64_t live_edge_ms_ = 0;
    bool is_playing_ = false;
    double playback_rate_ = 1.0;
    bool highlight_only_mode_ = false;
};

}  // namespace gamers_recorder
