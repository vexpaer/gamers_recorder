#pragma once

#include "gamers_recorder/core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

struct sqlite3;

namespace gamers_recorder {

struct RecordingSessionRecord {
    int64_t id = 0;
    int64_t start_time_ms = 0;
    int64_t end_time_ms = 0;
    RecordingMode mode = RecordingMode::Background;
    std::string app_name;
    std::string exe_path;
    CaptureTargetType capture_target = CaptureTargetType::EntireMonitor;
    uint32_t width = 1920;
    uint32_t height = 1080;
    uint32_t fps = 60;
    VideoCodec codec = VideoCodec::H264;
    bool hdr = false;
    uint64_t total_bytes = 0;
    bool is_active = false;
    bool recovered = false;
    std::string thumbnail_path;
    uint32_t event_count = 0;
};

struct VideoSegmentRecord {
    int64_t id = 0;
    int64_t session_id = 0;
    uint32_t segment_index = 0;
    std::string file_path;
    int64_t start_time_ms = 0;
    int64_t end_time_ms = 0;
    uint32_t duration_ms = 2000;
    uint64_t size_bytes = 0;
    bool has_keyframe_start = true;
    int32_t protected_ref_count = 0;
    bool is_complete = true;
};

struct TimelineMarkerRecord {
    int64_t id = 0;
    int64_t session_id = 0;
    int64_t timestamp_ms = 0;
    MarkerType type = MarkerType::User;
    std::string name;
    std::string description;
    std::string icon;
    std::string color = "#3B82F6";
    std::string game_state;
    std::string game_mode;
    std::string metadata_json = "{}";
};

struct ClipRecord {
    int64_t id = 0;
    int64_t session_id = 0;
    std::string title;
    std::string notes;
    int64_t start_time_ms = 0;
    int64_t end_time_ms = 0;
    int64_t created_at_ms = 0;
    int64_t updated_at_ms = 0;
    std::string exported_mp4_path;
    std::string thumbnail_path;
    uint64_t size_bytes = 0;
};

struct ScreenshotRecord {
    int64_t id = 0;
    int64_t session_id = 0;
    int64_t timestamp_ms = 0;
    std::string file_path;
    ImageFormat format = ImageFormat::PNG;
    uint32_t width = 1920;
    uint32_t height = 1080;
    uint64_t size_bytes = 0;
    std::string app_name;
    CaptureTargetType capture_target = CaptureTargetType::EntireMonitor;
};

struct ShareRecord {
    int64_t id = 0;
    int64_t clip_id = 0;
    std::string share_type;  // "lan" or "cloud_link"
    std::string token;
    std::string url;
    std::string qr_payload;
    int64_t created_at_ms = 0;
    int64_t expires_at_ms = 0;
    bool revoked = false;
    bool allow_download = true;
    std::string target_device;
};

struct MediaQueryFilter {
    std::optional<int64_t> from_time_ms;
    std::optional<int64_t> to_time_ms;
    std::string app_name_query;
    std::optional<RecordingMode> mode;
    std::string marker_keyword;
    std::optional<MarkerType> marker_type;
};

struct CrashRecoveryReport {
    uint32_t recovered_sessions = 0;
    uint32_t valid_segments_kept = 0;
    uint32_t corrupt_segments_removed = 0;
};

class MediaDatabase {
public:
    MediaDatabase();
    ~MediaDatabase();

    MediaDatabase(const MediaDatabase&) = delete;
    MediaDatabase& operator=(const MediaDatabase&) = delete;

    bool open(const std::filesystem::path& db_path);
    void close();
    bool is_open() const;

    // Sessions (Section 9.1 & 12.4)
    int64_t create_session(const RecordingSessionRecord& session);
    bool finalize_session(int64_t session_id, int64_t end_time_ms, const std::string& thumbnail_path = "");
    std::optional<RecordingSessionRecord> get_session(int64_t session_id) const;
    std::vector<RecordingSessionRecord> query_sessions(const MediaQueryFilter& filter = {}) const;
    bool delete_session(int64_t session_id, bool delete_files_on_disk = true);

    // Segments (Section 12.3 & 12.4)
    int64_t add_segment(const VideoSegmentRecord& segment);
    bool mark_segment_complete(int64_t segment_id, int64_t end_time_ms, uint64_t size_bytes);
    std::vector<VideoSegmentRecord> get_segments_for_session(int64_t session_id) const;
    std::vector<VideoSegmentRecord> get_segments_in_range(int64_t session_id, int64_t start_ms, int64_t end_ms) const;
    std::vector<VideoSegmentRecord> get_evictable_background_segments() const;
    bool delete_segment(int64_t segment_id, bool delete_file_on_disk = true);
    uint64_t get_total_unprotected_background_bytes() const;
    int64_t get_unprotected_background_duration_ms() const;

    // Timeline Markers (Section 4.2)
    int64_t add_marker(const TimelineMarkerRecord& marker);
    bool update_marker(int64_t marker_id, const std::string& new_name, const std::string& new_description);
    bool delete_marker(int64_t marker_id);
    std::optional<TimelineMarkerRecord> get_marker(int64_t marker_id) const;
    std::vector<TimelineMarkerRecord> get_markers_for_session(int64_t session_id) const;
    std::vector<TimelineMarkerRecord> get_markers_in_range(int64_t session_id, int64_t start_ms, int64_t end_ms) const;

    // Clips (Section 7.2, 7.3, 9.2)
    int64_t create_clip(const ClipRecord& clip);
    bool update_clip_bounds(int64_t clip_id, int64_t new_start_ms, int64_t new_end_ms);
    bool update_clip_metadata(int64_t clip_id, const std::string& title, const std::string& notes);
    bool set_clip_export_path(int64_t clip_id, const std::string& mp4_path, uint64_t size_bytes);
    bool delete_clip(int64_t clip_id);
    std::optional<ClipRecord> get_clip(int64_t clip_id) const;
    std::vector<ClipRecord> query_clips(const std::string& search_query = "") const;
    std::vector<VideoSegmentRecord> get_segments_for_clip(int64_t clip_id) const;

    // Screenshots (Section 8 & 9.4)
    int64_t add_screenshot(const ScreenshotRecord& shot);
    bool delete_screenshot(int64_t screenshot_id, bool delete_file_on_disk = true);
    std::vector<ScreenshotRecord> query_screenshots(const std::string& app_filter = "") const;

    // Share Records (Section 10 & 12.4)
    int64_t add_share_record(const ShareRecord& record);
    bool revoke_share_by_token(const std::string& token);
    std::optional<ShareRecord> get_share_by_token(const std::string& token) const;
    std::vector<ShareRecord> get_shares_for_clip(int64_t clip_id) const;

    // Crash Recovery (Section 11.3 & 15)
    CrashRecoveryReport recover_unclosed_sessions();

private:
    bool exec_sql(const std::string& sql) const;
    void relink_clip_segments_locked(int64_t clip_id, int64_t session_id, int64_t start_ms, int64_t end_ms);
    void unlink_clip_segments_locked(int64_t clip_id);

    mutable std::mutex mutex_;
    sqlite3* db_ = nullptr;
};

}  // namespace gamers_recorder
