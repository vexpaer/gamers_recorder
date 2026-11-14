#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <algorithm>
#include <cmath>

namespace gamers_recorder {

TimelineController::TimelineController(MediaDatabase& db) : db_(db) {}

void TimelineController::set_active_session(int64_t session_id, uint32_t fps) {
    std::lock_guard<std::mutex> lock(mutex_);
    active_session_id_ = session_id;
    session_fps_ = (fps > 0) ? fps : 60;
    auto segs = db_.get_segments_for_session(session_id);
    if (!segs.empty()) {
        playhead_ms_ = segs.front().start_time_ms;
        live_edge_ms_ = segs.back().end_time_ms;
    } else if (auto sess = db_.get_session(session_id); sess.has_value()) {
        playhead_ms_ = sess->start_time_ms;
        live_edge_ms_ = std::max(sess->start_time_ms, sess->end_time_ms);
    }
}

int64_t TimelineController::active_session_id() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_session_id_;
}

void TimelineController::update_live_edge(int64_t live_timestamp_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    live_edge_ms_ = std::max(live_edge_ms_, live_timestamp_ms);
    if (playhead_ms_ == 0) {
        playhead_ms_ = live_timestamp_ms;
    }
}

void TimelineController::seek(int64_t target_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto segs = db_.get_segments_for_session(active_session_id_);
    if (!segs.empty()) {
        int64_t min_t = segs.front().start_time_ms;
        int64_t max_t = std::max(live_edge_ms_, segs.back().end_time_ms);
        playhead_ms_ = std::clamp(target_ms, min_t, max_t);
    } else {
        playhead_ms_ = std::max<int64_t>(0, target_ms);
    }
}

void TimelineController::play() {
    std::lock_guard<std::mutex> lock(mutex_);
    is_playing_ = true;
}

void TimelineController::pause() {
    std::lock_guard<std::mutex> lock(mutex_);
    is_playing_ = false;
}

void TimelineController::toggle_play_pause() {
    std::lock_guard<std::mutex> lock(mutex_);
    is_playing_ = !is_playing_;
}

void TimelineController::set_playback_rate(double rate) {
    std::lock_guard<std::mutex> lock(mutex_);
    playback_rate_ = std::clamp(rate, 0.1, 8.0);
}

double TimelineController::playback_rate() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return playback_rate_;
}

void TimelineController::step_frames(int32_t frame_delta) {
    int64_t step_ms = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        is_playing_ = false;
        double frame_dur = 1000.0 / static_cast<double>(session_fps_ > 0 ? session_fps_ : 60);
        step_ms = playhead_ms_ + static_cast<int64_t>(std::llround(frame_dur * frame_delta));
    }
    seek(step_ms);
}

void TimelineController::fast_forward(int64_t delta_ms) {
    seek(playhead_ms() + delta_ms);
}

void TimelineController::rewind(int64_t delta_ms) {
    seek(playhead_ms() - delta_ms);
}

int64_t TimelineController::playhead_ms() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return playhead_ms_;
}

bool TimelineController::is_playing() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return is_playing_;
}

int64_t TimelineController::add_user_marker(int64_t timestamp_ms, const std::string& label, const std::string& note) {
    int64_t sess_id = active_session_id();
    if (sess_id <= 0) return 0;
    TimelineMarkerRecord m;
    m.session_id = sess_id;
    m.timestamp_ms = (timestamp_ms > 0) ? timestamp_ms : playhead_ms();
    m.type = MarkerType::User;
    m.name = label.empty() ? "User Bookmark" : label;
    m.description = note;
    m.icon = "bookmark";
    m.color = "#3B82F6";
    return db_.add_marker(m);
}

int64_t TimelineController::add_auto_marker(int64_t timestamp_ms, MarkerType type, const std::string& name, const std::string& desc) {
    int64_t sess_id = active_session_id();
    if (sess_id <= 0) return 0;
    TimelineMarkerRecord m;
    m.session_id = sess_id;
    m.timestamp_ms = (timestamp_ms > 0) ? timestamp_ms : current_unix_ms();
    m.type = type;
    m.name = name;
    m.description = desc;
    m.icon = (type == MarkerType::AutoScreenshot) ? "camera" : "bolt";
    m.color = (type == MarkerType::AutoScreenshot) ? "#10B981" : "#8B5CF6";
    return db_.add_marker(m);
}

int64_t TimelineController::add_sdk_event_marker(const TimelineMarkerRecord& sdk_marker) {
    TimelineMarkerRecord m = sdk_marker;
    if (m.session_id <= 0) {
        m.session_id = active_session_id();
    }
    if (m.session_id <= 0) return 0;
    if (m.timestamp_ms <= 0) {
        m.timestamp_ms = current_unix_ms();
    }
    m.type = MarkerType::AppSdkEvent;
    if (m.color.empty()) m.color = "#F59E0B";
    if (m.icon.empty()) m.icon = "trophy";
    return db_.add_marker(m);
}

bool TimelineController::edit_marker(int64_t marker_id, const std::string& new_name, const std::string& new_desc) {
    return db_.update_marker(marker_id, new_name, new_desc);
}

bool TimelineController::remove_marker(int64_t marker_id) {
    return db_.delete_marker(marker_id);
}

void TimelineController::set_highlight_only_mode(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    highlight_only_mode_ = enabled;
}

bool TimelineController::highlight_only_mode() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return highlight_only_mode_;
}

std::optional<TimelineMarkerRecord> TimelineController::jump_to_next_event() {
    int64_t sess_id = active_session_id();
    int64_t cur = playhead_ms();
    auto markers = db_.get_markers_for_session(sess_id);
    for (const auto& m : markers) {
        if (m.timestamp_ms > cur) {
            seek(m.timestamp_ms);
            return m;
        }
    }
    return std::nullopt;
}

std::optional<TimelineMarkerRecord> TimelineController::jump_to_prev_event() {
    int64_t sess_id = active_session_id();
    int64_t cur = playhead_ms();
    auto markers = db_.get_markers_for_session(sess_id);
    for (auto it = markers.rbegin(); it != markers.rend(); ++it) {
        if (it->timestamp_ms < cur) {
            seek(it->timestamp_ms);
            return *it;
        }
    }
    return std::nullopt;
}

std::vector<TimelineMarkerRecord> TimelineController::list_highlight_events() const {
    return db_.get_markers_for_session(active_session_id());
}

std::optional<ClipSuggestion> TimelineController::create_clip_suggestion_from_event(
    int64_t marker_id,
    uint32_t pre_pad_ms,
    uint32_t post_pad_ms) const {
    auto marker = db_.get_marker(marker_id);
    if (!marker.has_value()) return std::nullopt;

    auto segs = db_.get_segments_for_session(marker->session_id);
    int64_t min_t = segs.empty() ? (marker->timestamp_ms - pre_pad_ms) : segs.front().start_time_ms;
    int64_t max_t = segs.empty() ? (marker->timestamp_ms + post_pad_ms) : segs.back().end_time_ms;

    ClipSuggestion sug;
    sug.session_id = marker->session_id;
    sug.center_event_id = marker->id;
    sug.start_time_ms = std::max(min_t, marker->timestamp_ms - static_cast<int64_t>(pre_pad_ms));
    sug.end_time_ms = std::min(max_t, marker->timestamp_ms + static_cast<int64_t>(post_pad_ms));
    if (sug.end_time_ms <= sug.start_time_ms) {
        sug.end_time_ms = sug.start_time_ms + 2000;
    }
    sug.suggested_title = marker->name.empty() ? "Highlight Clip" : ("Highlight - " + marker->name);
    sug.suggested_notes = marker->description;
    return sug;
}

TimelineSnapshot TimelineController::get_snapshot() const {
    TimelineSnapshot snap;
    int64_t sess_id = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sess_id = active_session_id_;
        snap.session_id = sess_id;
        snap.playhead_ms = playhead_ms_;
        snap.latest_live_ms = live_edge_ms_;
        snap.is_playing = is_playing_;
        snap.playback_rate = playback_rate_;
        snap.highlight_only_mode = highlight_only_mode_;
    }

    auto segs = db_.get_segments_for_session(sess_id);
    if (!segs.empty()) {
        snap.earliest_playable_ms = segs.front().start_time_ms;
        snap.latest_live_ms = std::max(snap.latest_live_ms, segs.back().end_time_ms);

        // Merge contiguous segments into playable_ranges
        TimeRange cur_range{segs.front().start_time_ms, segs.front().end_time_ms};
        for (size_t i = 1; i < segs.size(); ++i) {
            if (segs[i].start_time_ms <= cur_range.end_ms + 500) {
                cur_range.end_ms = std::max(cur_range.end_ms, segs[i].end_time_ms);
            } else {
                snap.playable_ranges.push_back(cur_range);
                cur_range = TimeRange{segs[i].start_time_ms, segs[i].end_time_ms};
            }
        }
        snap.playable_ranges.push_back(cur_range);
    }

    auto all_sessions = db_.query_sessions();
    for (const auto& s : all_sessions) {
        snap.session_boundaries_ms.push_back(s.start_time_ms);
        if (s.end_time_ms > 0) {
            snap.session_boundaries_ms.push_back(s.end_time_ms);
        }
    }
    std::sort(snap.session_boundaries_ms.begin(), snap.session_boundaries_ms.end());

    snap.markers = db_.get_markers_for_session(sess_id);
    auto all_clips = db_.query_clips();
    for (const auto& c : all_clips) {
        if (c.session_id == sess_id) {
            snap.clips.push_back(c);
        }
    }

    return snap;
}

std::optional<VideoSegmentRecord> TimelineController::find_segment_at(int64_t timestamp_ms) const {
    int64_t sess_id = active_session_id();
    auto segs = db_.get_segments_for_session(sess_id);
    for (const auto& s : segs) {
        if (timestamp_ms >= s.start_time_ms && timestamp_ms <= s.end_time_ms) {
            return s;
        }
    }
    return std::nullopt;
}

}  // namespace gamers_recorder
