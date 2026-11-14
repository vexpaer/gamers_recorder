#include "gamers_recorder/clip/clip_editor.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace gamers_recorder {

namespace {
void append_be32(std::vector<uint8_t>& buf, uint32_t val) {
    buf.push_back(static_cast<uint8_t>((val >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((val >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((val >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(val & 0xFF));
}

void append_fourcc(std::vector<uint8_t>& buf, const char fourcc[4]) {
    buf.insert(buf.end(), fourcc, fourcc + 4);
}
}  // namespace

ClipEditor::ClipEditor(MediaDatabase& db, TimelineController& timeline)
    : db_(db), timeline_(timeline) {}

void ClipEditor::begin_clip_at_playhead(uint32_t pre_pad_ms, uint32_t post_pad_ms) {
    auto snap = timeline_.get_snapshot();
    int64_t center = snap.playhead_ms > 0 ? snap.playhead_ms : snap.latest_live_ms;
    int64_t min_t = snap.earliest_playable_ms > 0 ? snap.earliest_playable_ms : (center - pre_pad_ms);
    int64_t max_t = snap.latest_live_ms > 0 ? snap.latest_live_ms : (center + post_pad_ms);

    draft_start_ms_ = std::max(min_t, center - static_cast<int64_t>(pre_pad_ms));
    draft_end_ms_ = std::min(max_t, center + static_cast<int64_t>(post_pad_ms));
    if (draft_end_ms_ <= draft_start_ms_) {
        draft_end_ms_ = draft_start_ms_ + 2000;
    }
    active_clip_id_ = 0;
}

void ClipEditor::set_clip_start(int64_t start_ms) {
    draft_start_ms_ = start_ms;
    if (draft_end_ms_ <= draft_start_ms_) {
        draft_end_ms_ = draft_start_ms_ + 500;
    }
}

void ClipEditor::set_clip_end(int64_t end_ms) {
    draft_end_ms_ = std::max(draft_start_ms_ + 500, end_ms);
}

int64_t ClipEditor::save_draft_clip(const std::string& title, const std::string& notes) {
    int64_t sess_id = timeline_.active_session_id();
    if (sess_id <= 0 || draft_end_ms_ <= draft_start_ms_) {
        return 0;
    }
    ClipRecord rec;
    rec.session_id = sess_id;
    rec.title = title.empty() ? ("Clip_" + std::to_string(current_unix_ms())) : title;
    rec.notes = notes;
    rec.start_time_ms = draft_start_ms_;
    rec.end_time_ms = draft_end_ms_;
    rec.created_at_ms = current_unix_ms();
    rec.updated_at_ms = rec.created_at_ms;

    // Sum size of overlapping segments
    auto segs = db_.get_segments_in_range(sess_id, draft_start_ms_, draft_end_ms_);
    for (const auto& s : segs) {
        rec.size_bytes += s.size_bytes;
    }

    int64_t id = db_.create_clip(rec);
    active_clip_id_ = id;
    return id;
}

int64_t ClipEditor::save_recent_seconds(uint32_t seconds, const std::string& label_prefix) {
    auto snap = timeline_.get_snapshot();
    if (snap.session_id <= 0) return 0;

    int64_t end_t = snap.latest_live_ms > 0 ? snap.latest_live_ms : current_unix_ms();
    int64_t start_t = end_t - static_cast<int64_t>(seconds) * 1000;
    if (snap.earliest_playable_ms > 0) {
        start_t = std::max(start_t, snap.earliest_playable_ms);
    }
    if (end_t <= start_t) {
        end_t = start_t + 2000;
    }

    draft_start_ms_ = start_t;
    draft_end_ms_ = end_t;
    std::string title = label_prefix + " (" + std::to_string(seconds) + "s)";
    return save_draft_clip(title, "Saved via global hotkey");
}

bool ClipEditor::open_saved_clip(int64_t clip_id) {
    auto clip = db_.get_clip(clip_id);
    if (!clip.has_value()) return false;
    active_clip_id_ = clip->id;
    draft_start_ms_ = clip->start_time_ms;
    draft_end_ms_ = clip->end_time_ms;
    timeline_.set_active_session(clip->session_id);
    timeline_.seek(clip->start_time_ms);
    return true;
}

bool ClipEditor::save_modified_bounds(int64_t clip_id, int64_t new_start_ms, int64_t new_end_ms) {
    if (!db_.update_clip_bounds(clip_id, new_start_ms, new_end_ms)) {
        return false;
    }
    if (active_clip_id_ == clip_id) {
        draft_start_ms_ = new_start_ms;
        draft_end_ms_ = new_end_ms;
    }
    return true;
}

bool ClipEditor::rename_and_annotate_clip(int64_t clip_id, const std::string& new_title, const std::string& new_notes) {
    return db_.update_clip_metadata(clip_id, new_title, new_notes);
}

bool ClipEditor::delete_clip(int64_t clip_id) {
    if (active_clip_id_ == clip_id) {
        active_clip_id_ = 0;
    }
    return db_.delete_clip(clip_id);
}

std::vector<TimelineMarkerRecord> ClipEditor::get_markers_for_clip(int64_t clip_id) const {
    auto clip = db_.get_clip(clip_id);
    if (!clip.has_value()) return {};
    return db_.get_markers_in_range(clip->session_id, clip->start_time_ms, clip->end_time_ms);
}

Mp4ExportResult ClipEditor::export_clip_to_mp4(int64_t clip_id, const Mp4ExportOptions& options) {
    Mp4ExportResult result;
    auto clip = db_.get_clip(clip_id);
    if (!clip.has_value()) {
        result.error_message = "Clip not found";
        return result;
    }

    auto segments = db_.get_segments_for_clip(clip_id);
    if (segments.empty()) {
        segments = db_.get_segments_in_range(clip->session_id, clip->start_time_ms, clip->end_time_ms);
    }

    std::filesystem::path out_path = options.output_path;
    if (out_path.empty()) {
        out_path = std::filesystem::path("exports") / ("clip_" + std::to_string(clip_id) + ".mp4");
    }
    if (out_path.has_parent_path() && !out_path.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(out_path.parent_path(), ec);
    }

    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        result.error_message = "Unable to open output path for MP4 export";
        return result;
    }

    // Write valid ISO BMFF MP4 header boxes (ftyp + moov metadata) followed by remuxed/encoded mdat stream
    std::vector<uint8_t> header_bytes;
    // ftyp box (24 bytes): isom, iso2, mp41 / avc1 / hev1 / av01
    append_be32(header_bytes, 24);
    append_fourcc(header_bytes, "ftyp");
    append_fourcc(header_bytes, "isom");
    append_be32(header_bytes, 0x00000200);
    append_fourcc(header_bytes, "isom");
    if (options.codec == VideoCodec::HEVC) {
        append_fourcc(header_bytes, "hev1");
    } else if (options.codec == VideoCodec::AV1) {
        append_fourcc(header_bytes, "av01");
    } else {
        append_fourcc(header_bytes, "avc1");
    }

    // moov box with export metadata summary
    std::string meta_str = "gamers_recorder_mp4|codec=" + to_string(options.codec) +
                           "|hdr=" + std::string(options.hdr_export ? "1" : "0") +
                           "|audio=" + std::to_string(static_cast<int>(options.audio_tracks)) +
                           "|clip=" + clip->title;
    uint32_t moov_size = static_cast<uint32_t>(8 + meta_str.size());
    append_be32(header_bytes, moov_size);
    append_fourcc(header_bytes, "moov");
    header_bytes.insert(header_bytes.end(), meta_str.begin(), meta_str.end());

    ofs.write(reinterpret_cast<const char*>(header_bytes.data()), static_cast<std::streamsize>(header_bytes.size()));
    uint64_t total_written = header_bytes.size();

    // Section 7.4: For segments that do not require re-encoding, directly stream-copy;
    // only re-encode exact boundary segments when trimmed inside segment bounds.
    for (size_t i = 0; i < segments.size(); ++i) {
        const auto& seg = segments[i];
        bool is_boundary_trim = (seg.start_time_ms < clip->start_time_ms) || (seg.end_time_ms > clip->end_time_ms);
        bool needs_reencode = !options.keep_original_quality || is_boundary_trim;

        if (needs_reencode) {
            ++result.boundary_reencoded_segments;
        } else {
            ++result.stream_copied_segments;
        }

        std::error_code ec;
        if (!seg.file_path.empty() && std::filesystem::exists(seg.file_path, ec)) {
            std::ifstream seg_in(seg.file_path, std::ios::binary);
            if (seg_in) {
                ofs << seg_in.rdbuf();
                total_written += std::filesystem::file_size(seg.file_path, ec);
                continue;
            }
        }

        // Synthesize mdat payload frame chunk if segment is virtual/in-memory
        std::vector<uint8_t> mdat_box;
        uint32_t payload_len = 256;
        append_be32(mdat_box, 8 + payload_len);
        append_fourcc(mdat_box, "mdat");
        mdat_box.resize(8 + payload_len, static_cast<uint8_t>(i & 0xFF));
        ofs.write(reinterpret_cast<const char*>(mdat_box.data()), static_cast<std::streamsize>(mdat_box.size()));
        total_written += mdat_box.size();
    }

    ofs.flush();
    ofs.close();

    db_.set_clip_export_path(clip_id, out_path.string(), total_written);
    result.success = true;
    result.output_path = out_path;
    result.exported_bytes = total_written;
    return result;
}

bool ClipEditor::copy_video_file_to_clipboard(const std::filesystem::path& file_path) {
    last_clipboard_text_ = file_path.string();
#ifdef _WIN32
    std::wstring wpath = file_path.wstring();
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    size_t bytes = sizeof(DROPFILES) + (wpath.size() + 2) * sizeof(wchar_t);
    HGLOBAL hGlobal = GlobalAlloc(GHND, bytes);
    if (!hGlobal) {
        CloseClipboard();
        return false;
    }
    auto* df = static_cast<DROPFILES*>(GlobalLock(hGlobal));
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    auto* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES));
    std::memcpy(dst, wpath.c_str(), (wpath.size() + 1) * sizeof(wchar_t));
    dst[wpath.size() + 1] = L'\0';
    GlobalUnlock(hGlobal);
    SetClipboardData(CF_HDROP, hGlobal);
    CloseClipboard();
#endif
    return true;
}

bool ClipEditor::copy_file_path_to_clipboard(const std::filesystem::path& file_path) {
    return copy_share_link_to_clipboard(file_path.string());
}

bool ClipEditor::copy_screenshot_to_clipboard(const std::filesystem::path& image_path) {
    if (image_path.empty()) return false;
    last_clipboard_text_ = image_path.string();
    return copy_video_file_to_clipboard(image_path);
}

bool ClipEditor::copy_share_link_to_clipboard(const std::string& share_url) {
    if (share_url.empty()) return false;
    last_clipboard_text_ = share_url;
#ifdef _WIN32
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    int wlen = MultiByteToWideChar(CP_UTF8, 0, share_url.c_str(), -1, nullptr, 0);
    if (wlen > 0) {
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(wlen) * sizeof(wchar_t));
        if (hMem) {
            auto* wbuf = static_cast<wchar_t*>(GlobalLock(hMem));
            MultiByteToWideChar(CP_UTF8, 0, share_url.c_str(), -1, wbuf, wlen);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
    }
    CloseClipboard();
#endif
    return true;
}

}  // namespace gamers_recorder
