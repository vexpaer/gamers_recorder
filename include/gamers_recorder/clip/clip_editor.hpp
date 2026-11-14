#pragma once

#include "gamers_recorder/storage/media_database.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gamers_recorder {

enum class ExportAudioTrackSelection {
    BothTracks = 0,
    SystemOnly = 1,
    MicrophoneOnly = 2,
    Muted = 3
};

struct Mp4ExportOptions {
    std::filesystem::path output_path;
    VideoCodec codec = VideoCodec::H264;
    ResolutionPreset resolution = ResolutionPreset::Original;
    uint32_t custom_width = 0;
    uint32_t custom_height = 0;
    uint32_t fps = 60;
    uint32_t bitrate_kbps = 20000;
    QualityPreset quality = QualityPreset::High;
    ExportAudioTrackSelection audio_tracks = ExportAudioTrackSelection::BothTracks;
    bool keep_original_quality = true;  // Direct stream copy for interior segments
    bool hdr_export = false;
};

struct Mp4ExportResult {
    bool success = false;
    std::filesystem::path output_path;
    uint64_t exported_bytes = 0;
    uint32_t stream_copied_segments = 0;
    uint32_t boundary_reencoded_segments = 0;
    std::string error_message;
};

class ClipEditor {
public:
    ClipEditor(MediaDatabase& db, TimelineController& timeline);

    // Section 7.2: Interactive Clip Draft Creation & Boundary Adjustment
    void begin_clip_at_playhead(uint32_t pre_pad_ms = 15000, uint32_t post_pad_ms = 15000);
    void set_clip_start(int64_t start_ms);
    void set_clip_end(int64_t end_ms);
    int64_t draft_start_ms() const { return draft_start_ms_; }
    int64_t draft_end_ms() const { return draft_end_ms_; }

    // Section 7.2 & 14.1: Instant Non-Destructive Save (no re-encoding wait)
    int64_t save_draft_clip(const std::string& title = "", const std::string& notes = "");
    int64_t save_recent_seconds(uint32_t seconds, const std::string& label_prefix = "Instant Replay");

    // Section 7.3: Re-open and Non-Destructively Modify Existing Saved Clip
    bool open_saved_clip(int64_t clip_id);
    bool save_modified_bounds(int64_t clip_id, int64_t new_start_ms, int64_t new_end_ms);
    bool rename_and_annotate_clip(int64_t clip_id, const std::string& new_title, const std::string& new_notes);
    bool delete_clip(int64_t clip_id);

    // Retrieve timeline markers preserved inside a saved clip's time range
    std::vector<TimelineMarkerRecord> get_markers_for_clip(int64_t clip_id) const;

    // Section 7.4: Smart MP4 Exporter (stream-copies interior segments, re-encodes only exact cut boundaries)
    Mp4ExportResult export_clip_to_mp4(int64_t clip_id, const Mp4ExportOptions& options);

    // Section 7.5: Clipboard Operations
    bool copy_video_file_to_clipboard(const std::filesystem::path& file_path);
    bool copy_file_path_to_clipboard(const std::filesystem::path& file_path);
    bool copy_screenshot_to_clipboard(const std::filesystem::path& image_path);
    bool copy_share_link_to_clipboard(const std::string& share_url);
    std::string last_clipboard_text() const { return last_clipboard_text_; }

private:
    MediaDatabase& db_;
    TimelineController& timeline_;
    int64_t active_clip_id_ = 0;
    int64_t draft_start_ms_ = 0;
    int64_t draft_end_ms_ = 0;
    std::string last_clipboard_text_;
};

}  // namespace gamers_recorder
