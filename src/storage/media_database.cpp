#include "gamers_recorder/storage/media_database.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <system_error>

namespace gamers_recorder {

namespace {
std::string safe_col_text(sqlite3_stmt* stmt, int col) {
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    return txt ? reinterpret_cast<const char*>(txt) : "";
}
}  // namespace

MediaDatabase::MediaDatabase() = default;

MediaDatabase::~MediaDatabase() {
    close();
}

bool MediaDatabase::open(const std::filesystem::path& db_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
    if (db_path.has_parent_path() && !db_path.parent_path().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(db_path.parent_path(), ec);
    }
    if (sqlite3_open(db_path.string().c_str(), &db_) != SQLITE_OK) {
        db_ = nullptr;
        return false;
    }

    const char* schema_sql = R"SQL(
        PRAGMA journal_mode = WAL;
        PRAGMA synchronous = NORMAL;
        PRAGMA foreign_keys = ON;

        CREATE TABLE IF NOT EXISTS recording_sessions (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            start_time_ms INTEGER NOT NULL,
            end_time_ms INTEGER NOT NULL DEFAULT 0,
            mode TEXT NOT NULL,
            app_name TEXT NOT NULL DEFAULT '',
            exe_path TEXT NOT NULL DEFAULT '',
            capture_target TEXT NOT NULL DEFAULT 'EntireMonitor',
            width INTEGER NOT NULL DEFAULT 1920,
            height INTEGER NOT NULL DEFAULT 1080,
            fps INTEGER NOT NULL DEFAULT 60,
            codec TEXT NOT NULL DEFAULT 'H.264',
            hdr INTEGER NOT NULL DEFAULT 0,
            total_bytes INTEGER NOT NULL DEFAULT 0,
            is_active INTEGER NOT NULL DEFAULT 1,
            recovered INTEGER NOT NULL DEFAULT 0,
            thumbnail_path TEXT NOT NULL DEFAULT ''
        );

        CREATE TABLE IF NOT EXISTS video_segments (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id INTEGER NOT NULL,
            segment_index INTEGER NOT NULL,
            file_path TEXT NOT NULL,
            start_time_ms INTEGER NOT NULL,
            end_time_ms INTEGER NOT NULL,
            duration_ms INTEGER NOT NULL,
            size_bytes INTEGER NOT NULL DEFAULT 0,
            has_keyframe_start INTEGER NOT NULL DEFAULT 1,
            protected_ref_count INTEGER NOT NULL DEFAULT 0,
            is_complete INTEGER NOT NULL DEFAULT 1,
            FOREIGN KEY(session_id) REFERENCES recording_sessions(id) ON DELETE CASCADE
        );

        CREATE INDEX IF NOT EXISTS idx_segments_session_time
            ON video_segments(session_id, start_time_ms, end_time_ms);

        CREATE TABLE IF NOT EXISTS timeline_markers (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id INTEGER NOT NULL,
            timestamp_ms INTEGER NOT NULL,
            type TEXT NOT NULL,
            name TEXT NOT NULL,
            description TEXT NOT NULL DEFAULT '',
            icon TEXT NOT NULL DEFAULT '',
            color TEXT NOT NULL DEFAULT '#3B82F6',
            game_state TEXT NOT NULL DEFAULT '',
            game_mode TEXT NOT NULL DEFAULT '',
            metadata_json TEXT NOT NULL DEFAULT '{}',
            FOREIGN KEY(session_id) REFERENCES recording_sessions(id) ON DELETE CASCADE
        );

        CREATE INDEX IF NOT EXISTS idx_markers_session_time
            ON timeline_markers(session_id, timestamp_ms);

        CREATE TABLE IF NOT EXISTS clips (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id INTEGER NOT NULL,
            title TEXT NOT NULL,
            notes TEXT NOT NULL DEFAULT '',
            start_time_ms INTEGER NOT NULL,
            end_time_ms INTEGER NOT NULL,
            created_at_ms INTEGER NOT NULL,
            updated_at_ms INTEGER NOT NULL,
            exported_mp4_path TEXT NOT NULL DEFAULT '',
            thumbnail_path TEXT NOT NULL DEFAULT '',
            size_bytes INTEGER NOT NULL DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS clip_segment_links (
            clip_id INTEGER NOT NULL,
            segment_id INTEGER NOT NULL,
            PRIMARY KEY(clip_id, segment_id)
        );

        CREATE TABLE IF NOT EXISTS screenshots (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            session_id INTEGER NOT NULL DEFAULT 0,
            timestamp_ms INTEGER NOT NULL,
            file_path TEXT NOT NULL,
            format TEXT NOT NULL DEFAULT 'PNG',
            width INTEGER NOT NULL DEFAULT 1920,
            height INTEGER NOT NULL DEFAULT 1080,
            size_bytes INTEGER NOT NULL DEFAULT 0,
            app_name TEXT NOT NULL DEFAULT '',
            capture_target TEXT NOT NULL DEFAULT 'EntireMonitor'
        );

        CREATE TABLE IF NOT EXISTS share_records (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            clip_id INTEGER NOT NULL,
            share_type TEXT NOT NULL,
            token TEXT NOT NULL UNIQUE,
            url TEXT NOT NULL,
            qr_payload TEXT NOT NULL,
            created_at_ms INTEGER NOT NULL,
            expires_at_ms INTEGER NOT NULL,
            revoked INTEGER NOT NULL DEFAULT 0,
            allow_download INTEGER NOT NULL DEFAULT 1,
            target_device TEXT NOT NULL DEFAULT ''
        );
    )SQL";

    return exec_sql(schema_sql);
}

void MediaDatabase::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool MediaDatabase::is_open() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return db_ != nullptr;
}

bool MediaDatabase::exec_sql(const std::string& sql) const {
    if (!db_) return false;
    char* err_msg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err_msg);
    if (err_msg) {
        sqlite3_free(err_msg);
    }
    return rc == SQLITE_OK;
}

int64_t MediaDatabase::create_session(const RecordingSessionRecord& session) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        INSERT INTO recording_sessions
        (start_time_ms, end_time_ms, mode, app_name, exe_path, capture_target, width, height, fps, codec, hdr, total_bytes, is_active, recovered, thumbnail_path)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, session.start_time_ms);
    sqlite3_bind_int64(stmt, 2, session.end_time_ms);
    std::string mode_s = to_string(session.mode);
    sqlite3_bind_text(stmt, 3, mode_s.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, session.app_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, session.exe_path.c_str(), -1, SQLITE_TRANSIENT);
    std::string target_s = to_string(session.capture_target);
    sqlite3_bind_text(stmt, 6, target_s.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 7, static_cast<int>(session.width));
    sqlite3_bind_int(stmt, 8, static_cast<int>(session.height));
    sqlite3_bind_int(stmt, 9, static_cast<int>(session.fps));
    std::string codec_s = to_string(session.codec);
    sqlite3_bind_text(stmt, 10, codec_s.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 11, session.hdr ? 1 : 0);
    sqlite3_bind_int64(stmt, 12, static_cast<sqlite3_int64>(session.total_bytes));
    sqlite3_bind_int(stmt, 13, session.is_active ? 1 : 0);
    sqlite3_bind_int(stmt, 14, session.recovered ? 1 : 0);
    sqlite3_bind_text(stmt, 15, session.thumbnail_path.c_str(), -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return 0;
    return sqlite3_last_insert_rowid(db_);
}

bool MediaDatabase::finalize_session(int64_t session_id, int64_t end_time_ms, const std::string& thumbnail_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    const char* sql = R"SQL(
        UPDATE recording_sessions
        SET end_time_ms = ?,
            is_active = 0,
            thumbnail_path = CASE WHEN ? != '' THEN ? ELSE thumbnail_path END,
            total_bytes = COALESCE((SELECT SUM(size_bytes) FROM video_segments WHERE session_id = ?), 0)
        WHERE id = ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(stmt, 1, end_time_ms);
    sqlite3_bind_text(stmt, 2, thumbnail_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, thumbnail_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, session_id);
    sqlite3_bind_int64(stmt, 5, session_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

std::optional<RecordingSessionRecord> MediaDatabase::get_session(int64_t session_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return std::nullopt;
    const char* sql = R"SQL(
        SELECT s.id, s.start_time_ms, s.end_time_ms, s.mode, s.app_name, s.exe_path,
               s.capture_target, s.width, s.height, s.fps, s.codec, s.hdr, s.total_bytes,
               s.is_active, s.recovered, s.thumbnail_path,
               (SELECT COUNT(*) FROM timeline_markers m WHERE m.session_id = s.id)
        FROM recording_sessions s
        WHERE s.id = ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_int64(stmt, 1, session_id);
    std::optional<RecordingSessionRecord> result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        RecordingSessionRecord rec;
        rec.id = sqlite3_column_int64(stmt, 0);
        rec.start_time_ms = sqlite3_column_int64(stmt, 1);
        rec.end_time_ms = sqlite3_column_int64(stmt, 2);
        rec.mode = recording_mode_from_string(safe_col_text(stmt, 3));
        rec.app_name = safe_col_text(stmt, 4);
        rec.exe_path = safe_col_text(stmt, 5);
        rec.capture_target = capture_target_from_string(safe_col_text(stmt, 6));
        rec.width = static_cast<uint32_t>(sqlite3_column_int(stmt, 7));
        rec.height = static_cast<uint32_t>(sqlite3_column_int(stmt, 8));
        rec.fps = static_cast<uint32_t>(sqlite3_column_int(stmt, 9));
        rec.codec = video_codec_from_string(safe_col_text(stmt, 10));
        rec.hdr = sqlite3_column_int(stmt, 11) != 0;
        rec.total_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 12));
        rec.is_active = sqlite3_column_int(stmt, 13) != 0;
        rec.recovered = sqlite3_column_int(stmt, 14) != 0;
        rec.thumbnail_path = safe_col_text(stmt, 15);
        rec.event_count = static_cast<uint32_t>(sqlite3_column_int(stmt, 16));
        result = rec;
    }
    sqlite3_finalize(stmt);
    return result;
}

std::vector<RecordingSessionRecord> MediaDatabase::query_sessions(const MediaQueryFilter& filter) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<RecordingSessionRecord> out;
    if (!db_) return out;

    std::string sql = R"SQL(
        SELECT s.id, s.start_time_ms, s.end_time_ms, s.mode, s.app_name, s.exe_path,
               s.capture_target, s.width, s.height, s.fps, s.codec, s.hdr, s.total_bytes,
               s.is_active, s.recovered, s.thumbnail_path,
               (SELECT COUNT(*) FROM timeline_markers m WHERE m.session_id = s.id)
        FROM recording_sessions s
        WHERE 1=1
    )SQL";

    if (filter.from_time_ms.has_value()) {
        sql += " AND s.start_time_ms >= " + std::to_string(*filter.from_time_ms);
    }
    if (filter.to_time_ms.has_value()) {
        sql += " AND s.start_time_ms <= " + std::to_string(*filter.to_time_ms);
    }
    if (filter.mode.has_value()) {
        sql += " AND s.mode = '" + to_string(*filter.mode) + "'";
    }
    sql += " ORDER BY s.start_time_ms DESC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        RecordingSessionRecord rec;
        rec.id = sqlite3_column_int64(stmt, 0);
        rec.start_time_ms = sqlite3_column_int64(stmt, 1);
        rec.end_time_ms = sqlite3_column_int64(stmt, 2);
        rec.mode = recording_mode_from_string(safe_col_text(stmt, 3));
        rec.app_name = safe_col_text(stmt, 4);
        rec.exe_path = safe_col_text(stmt, 5);
        rec.capture_target = capture_target_from_string(safe_col_text(stmt, 6));
        rec.width = static_cast<uint32_t>(sqlite3_column_int(stmt, 7));
        rec.height = static_cast<uint32_t>(sqlite3_column_int(stmt, 8));
        rec.fps = static_cast<uint32_t>(sqlite3_column_int(stmt, 9));
        rec.codec = video_codec_from_string(safe_col_text(stmt, 10));
        rec.hdr = sqlite3_column_int(stmt, 11) != 0;
        rec.total_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 12));
        rec.is_active = sqlite3_column_int(stmt, 13) != 0;
        rec.recovered = sqlite3_column_int(stmt, 14) != 0;
        rec.thumbnail_path = safe_col_text(stmt, 15);
        rec.event_count = static_cast<uint32_t>(sqlite3_column_int(stmt, 16));

        if (!filter.app_name_query.empty()) {
            if (rec.app_name.find(filter.app_name_query) == std::string::npos &&
                rec.exe_path.find(filter.app_name_query) == std::string::npos) {
                continue;
            }
        }
        out.push_back(std::move(rec));
    }
    sqlite3_finalize(stmt);

    // Filter by marker keyword or marker type if specified
    if (!filter.marker_keyword.empty() || filter.marker_type.has_value()) {
        std::vector<RecordingSessionRecord> filtered;
        for (const auto& s : out) {
            const char* msql = "SELECT name, description, type FROM timeline_markers WHERE session_id = ?;";
            sqlite3_stmt* mstmt = nullptr;
            bool match = false;
            if (sqlite3_prepare_v2(db_, msql, -1, &mstmt, nullptr) == SQLITE_OK) {
                sqlite3_bind_int64(mstmt, 1, s.id);
                while (sqlite3_step(mstmt) == SQLITE_ROW) {
                    std::string mname = safe_col_text(mstmt, 0);
                    std::string mdesc = safe_col_text(mstmt, 1);
                    MarkerType mtype = marker_type_from_string(safe_col_text(mstmt, 2));
                    bool kw_ok = filter.marker_keyword.empty() ||
                                 mname.find(filter.marker_keyword) != std::string::npos ||
                                 mdesc.find(filter.marker_keyword) != std::string::npos;
                    bool type_ok = !filter.marker_type.has_value() || (*filter.marker_type == mtype);
                    if (kw_ok && type_ok) {
                        match = true;
                        break;
                    }
                }
                sqlite3_finalize(mstmt);
            }
            if (match) filtered.push_back(s);
        }
        return filtered;
    }

    return out;
}

bool MediaDatabase::delete_session(int64_t session_id, bool delete_files_on_disk) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    if (delete_files_on_disk) {
        const char* seg_sql = "SELECT file_path FROM video_segments WHERE session_id = ? AND protected_ref_count = 0;";
        sqlite3_stmt* sstmt = nullptr;
        if (sqlite3_prepare_v2(db_, seg_sql, -1, &sstmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(sstmt, 1, session_id);
            while (sqlite3_step(sstmt) == SQLITE_ROW) {
                std::string path = safe_col_text(sstmt, 0);
                if (!path.empty()) {
                    std::error_code ec;
                    std::filesystem::remove(path, ec);
                }
            }
            sqlite3_finalize(sstmt);
        }
    }

    const char* del_sql = "DELETE FROM recording_sessions WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, del_sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(stmt, 1, session_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

int64_t MediaDatabase::add_segment(const VideoSegmentRecord& segment) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        INSERT INTO video_segments
        (session_id, segment_index, file_path, start_time_ms, end_time_ms, duration_ms, size_bytes, has_keyframe_start, protected_ref_count, is_complete)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, segment.session_id);
    sqlite3_bind_int(stmt, 2, static_cast<int>(segment.segment_index));
    sqlite3_bind_text(stmt, 3, segment.file_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, segment.start_time_ms);
    sqlite3_bind_int64(stmt, 5, segment.end_time_ms);
    sqlite3_bind_int(stmt, 6, static_cast<int>(segment.duration_ms));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(segment.size_bytes));
    sqlite3_bind_int(stmt, 8, segment.has_keyframe_start ? 1 : 0);
    sqlite3_bind_int(stmt, 9, segment.protected_ref_count);
    sqlite3_bind_int(stmt, 10, segment.is_complete ? 1 : 0);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return 0;
    int64_t row_id = sqlite3_last_insert_rowid(db_);

    // Update session total_bytes and end_time_ms
    const char* upd = R"SQL(
        UPDATE recording_sessions
        SET total_bytes = total_bytes + ?,
            end_time_ms = MAX(end_time_ms, ?)
        WHERE id = ?;
    )SQL";
    sqlite3_stmt* ustmt = nullptr;
    if (sqlite3_prepare_v2(db_, upd, -1, &ustmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(ustmt, 1, static_cast<sqlite3_int64>(segment.size_bytes));
        sqlite3_bind_int64(ustmt, 2, segment.end_time_ms);
        sqlite3_bind_int64(ustmt, 3, segment.session_id);
        sqlite3_step(ustmt);
        sqlite3_finalize(ustmt);
    }
    return row_id;
}

bool MediaDatabase::mark_segment_complete(int64_t segment_id, int64_t end_time_ms, uint64_t size_bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    const char* sql = R"SQL(
        UPDATE video_segments
        SET end_time_ms = ?,
            duration_ms = MAX(0, ? - start_time_ms),
            size_bytes = ?,
            is_complete = 1
        WHERE id = ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(stmt, 1, end_time_ms);
    sqlite3_bind_int64(stmt, 2, end_time_ms);
    sqlite3_bind_int64(stmt, 3, static_cast<sqlite3_int64>(size_bytes));
    sqlite3_bind_int64(stmt, 4, segment_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

std::vector<VideoSegmentRecord> MediaDatabase::get_segments_for_session(int64_t session_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<VideoSegmentRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, session_id, segment_index, file_path, start_time_ms, end_time_ms,
               duration_ms, size_bytes, has_keyframe_start, protected_ref_count, is_complete
        FROM video_segments
        WHERE session_id = ?
        ORDER BY segment_index ASC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(stmt, 1, session_id);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        VideoSegmentRecord seg;
        seg.id = sqlite3_column_int64(stmt, 0);
        seg.session_id = sqlite3_column_int64(stmt, 1);
        seg.segment_index = static_cast<uint32_t>(sqlite3_column_int(stmt, 2));
        seg.file_path = safe_col_text(stmt, 3);
        seg.start_time_ms = sqlite3_column_int64(stmt, 4);
        seg.end_time_ms = sqlite3_column_int64(stmt, 5);
        seg.duration_ms = static_cast<uint32_t>(sqlite3_column_int(stmt, 6));
        seg.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 7));
        seg.has_keyframe_start = sqlite3_column_int(stmt, 8) != 0;
        seg.protected_ref_count = sqlite3_column_int(stmt, 9);
        seg.is_complete = sqlite3_column_int(stmt, 10) != 0;
        out.push_back(std::move(seg));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<VideoSegmentRecord> MediaDatabase::get_segments_in_range(int64_t session_id, int64_t start_ms, int64_t end_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<VideoSegmentRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, session_id, segment_index, file_path, start_time_ms, end_time_ms,
               duration_ms, size_bytes, has_keyframe_start, protected_ref_count, is_complete
        FROM video_segments
        WHERE session_id = ? AND end_time_ms > ? AND start_time_ms < ?
        ORDER BY start_time_ms ASC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(stmt, 1, session_id);
    sqlite3_bind_int64(stmt, 2, start_ms);
    sqlite3_bind_int64(stmt, 3, end_ms);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        VideoSegmentRecord seg;
        seg.id = sqlite3_column_int64(stmt, 0);
        seg.session_id = sqlite3_column_int64(stmt, 1);
        seg.segment_index = static_cast<uint32_t>(sqlite3_column_int(stmt, 2));
        seg.file_path = safe_col_text(stmt, 3);
        seg.start_time_ms = sqlite3_column_int64(stmt, 4);
        seg.end_time_ms = sqlite3_column_int64(stmt, 5);
        seg.duration_ms = static_cast<uint32_t>(sqlite3_column_int(stmt, 6));
        seg.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 7));
        seg.has_keyframe_start = sqlite3_column_int(stmt, 8) != 0;
        seg.protected_ref_count = sqlite3_column_int(stmt, 9);
        seg.is_complete = sqlite3_column_int(stmt, 10) != 0;
        out.push_back(std::move(seg));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<VideoSegmentRecord> MediaDatabase::get_evictable_background_segments() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<VideoSegmentRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT v.id, v.session_id, v.segment_index, v.file_path, v.start_time_ms, v.end_time_ms,
               v.duration_ms, v.size_bytes, v.has_keyframe_start, v.protected_ref_count, v.is_complete
        FROM video_segments v
        JOIN recording_sessions s ON s.id = v.session_id
        WHERE s.mode = 'Background' AND v.protected_ref_count <= 0 AND v.is_complete = 1
        ORDER BY v.start_time_ms ASC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        VideoSegmentRecord seg;
        seg.id = sqlite3_column_int64(stmt, 0);
        seg.session_id = sqlite3_column_int64(stmt, 1);
        seg.segment_index = static_cast<uint32_t>(sqlite3_column_int(stmt, 2));
        seg.file_path = safe_col_text(stmt, 3);
        seg.start_time_ms = sqlite3_column_int64(stmt, 4);
        seg.end_time_ms = sqlite3_column_int64(stmt, 5);
        seg.duration_ms = static_cast<uint32_t>(sqlite3_column_int(stmt, 6));
        seg.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 7));
        seg.has_keyframe_start = sqlite3_column_int(stmt, 8) != 0;
        seg.protected_ref_count = sqlite3_column_int(stmt, 9);
        seg.is_complete = sqlite3_column_int(stmt, 10) != 0;
        out.push_back(std::move(seg));
    }
    sqlite3_finalize(stmt);
    return out;
}

bool MediaDatabase::delete_segment(int64_t segment_id, bool delete_file_on_disk) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    std::string path;
    int32_t ref_count = 0;
    int64_t session_id = 0;
    uint64_t sz = 0;

    const char* qsql = "SELECT file_path, protected_ref_count, session_id, size_bytes FROM video_segments WHERE id = ?;";
    sqlite3_stmt* qstmt = nullptr;
    if (sqlite3_prepare_v2(db_, qsql, -1, &qstmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(qstmt, 1, segment_id);
    if (sqlite3_step(qstmt) == SQLITE_ROW) {
        path = safe_col_text(qstmt, 0);
        ref_count = sqlite3_column_int(qstmt, 1);
        session_id = sqlite3_column_int64(qstmt, 2);
        sz = static_cast<uint64_t>(sqlite3_column_int64(qstmt, 3));
    } else {
        sqlite3_finalize(qstmt);
        return false;
    }
    sqlite3_finalize(qstmt);

    // Section 3.1 & 15: Protected clips must never be evicted
    if (ref_count > 0) {
        return false;
    }

    if (delete_file_on_disk && !path.empty()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    const char* dsql = "DELETE FROM video_segments WHERE id = ?;";
    sqlite3_stmt* dstmt = nullptr;
    if (sqlite3_prepare_v2(db_, dsql, -1, &dstmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(dstmt, 1, segment_id);
    int rc = sqlite3_step(dstmt);
    sqlite3_finalize(dstmt);

    if (rc == SQLITE_DONE && session_id > 0) {
        const char* usql = "UPDATE recording_sessions SET total_bytes = MAX(0, total_bytes - ?) WHERE id = ?;";
        sqlite3_stmt* ustmt = nullptr;
        if (sqlite3_prepare_v2(db_, usql, -1, &ustmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(ustmt, 1, static_cast<sqlite3_int64>(sz));
            sqlite3_bind_int64(ustmt, 2, session_id);
            sqlite3_step(ustmt);
            sqlite3_finalize(ustmt);
        }
    }

    return rc == SQLITE_DONE;
}

uint64_t MediaDatabase::get_total_unprotected_background_bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        SELECT COALESCE(SUM(v.size_bytes), 0)
        FROM video_segments v
        JOIN recording_sessions s ON s.id = v.session_id
        WHERE s.mode = 'Background' AND v.protected_ref_count <= 0;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    uint64_t total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        total = static_cast<uint64_t>(sqlite3_column_int64(stmt, 0));
    }
    sqlite3_finalize(stmt);
    return total;
}

int64_t MediaDatabase::get_unprotected_background_duration_ms() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        SELECT COALESCE(SUM(v.duration_ms), 0)
        FROM video_segments v
        JOIN recording_sessions s ON s.id = v.session_id
        WHERE s.mode = 'Background' AND v.protected_ref_count <= 0;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    int64_t total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        total = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return total;
}

int64_t MediaDatabase::add_marker(const TimelineMarkerRecord& marker) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        INSERT INTO timeline_markers
        (session_id, timestamp_ms, type, name, description, icon, color, game_state, game_mode, metadata_json)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, marker.session_id);
    sqlite3_bind_int64(stmt, 2, marker.timestamp_ms);
    std::string type_s = to_string(marker.type);
    sqlite3_bind_text(stmt, 3, type_s.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, marker.name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, marker.description.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 6, marker.icon.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, marker.color.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, marker.game_state.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, marker.game_mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 10, marker.metadata_json.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return 0;
    return sqlite3_last_insert_rowid(db_);
}

bool MediaDatabase::update_marker(int64_t marker_id, const std::string& new_name, const std::string& new_description) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    const char* sql = "UPDATE timeline_markers SET name = ?, description = ? WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, new_name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, new_description.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, marker_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool MediaDatabase::delete_marker(int64_t marker_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    const char* sql = "DELETE FROM timeline_markers WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(stmt, 1, marker_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

std::optional<TimelineMarkerRecord> MediaDatabase::get_marker(int64_t marker_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return std::nullopt;
    const char* sql = R"SQL(
        SELECT id, session_id, timestamp_ms, type, name, description, icon, color, game_state, game_mode, metadata_json
        FROM timeline_markers WHERE id = ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_int64(stmt, 1, marker_id);
    std::optional<TimelineMarkerRecord> res;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        TimelineMarkerRecord m;
        m.id = sqlite3_column_int64(stmt, 0);
        m.session_id = sqlite3_column_int64(stmt, 1);
        m.timestamp_ms = sqlite3_column_int64(stmt, 2);
        m.type = marker_type_from_string(safe_col_text(stmt, 3));
        m.name = safe_col_text(stmt, 4);
        m.description = safe_col_text(stmt, 5);
        m.icon = safe_col_text(stmt, 6);
        m.color = safe_col_text(stmt, 7);
        m.game_state = safe_col_text(stmt, 8);
        m.game_mode = safe_col_text(stmt, 9);
        m.metadata_json = safe_col_text(stmt, 10);
        res = m;
    }
    sqlite3_finalize(stmt);
    return res;
}

std::vector<TimelineMarkerRecord> MediaDatabase::get_markers_for_session(int64_t session_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TimelineMarkerRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, session_id, timestamp_ms, type, name, description, icon, color, game_state, game_mode, metadata_json
        FROM timeline_markers
        WHERE session_id = ?
        ORDER BY timestamp_ms ASC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(stmt, 1, session_id);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        TimelineMarkerRecord m;
        m.id = sqlite3_column_int64(stmt, 0);
        m.session_id = sqlite3_column_int64(stmt, 1);
        m.timestamp_ms = sqlite3_column_int64(stmt, 2);
        m.type = marker_type_from_string(safe_col_text(stmt, 3));
        m.name = safe_col_text(stmt, 4);
        m.description = safe_col_text(stmt, 5);
        m.icon = safe_col_text(stmt, 6);
        m.color = safe_col_text(stmt, 7);
        m.game_state = safe_col_text(stmt, 8);
        m.game_mode = safe_col_text(stmt, 9);
        m.metadata_json = safe_col_text(stmt, 10);
        out.push_back(std::move(m));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<TimelineMarkerRecord> MediaDatabase::get_markers_in_range(int64_t session_id, int64_t start_ms, int64_t end_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TimelineMarkerRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, session_id, timestamp_ms, type, name, description, icon, color, game_state, game_mode, metadata_json
        FROM timeline_markers
        WHERE session_id = ? AND timestamp_ms >= ? AND timestamp_ms <= ?
        ORDER BY timestamp_ms ASC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(stmt, 1, session_id);
    sqlite3_bind_int64(stmt, 2, start_ms);
    sqlite3_bind_int64(stmt, 3, end_ms);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        TimelineMarkerRecord m;
        m.id = sqlite3_column_int64(stmt, 0);
        m.session_id = sqlite3_column_int64(stmt, 1);
        m.timestamp_ms = sqlite3_column_int64(stmt, 2);
        m.type = marker_type_from_string(safe_col_text(stmt, 3));
        m.name = safe_col_text(stmt, 4);
        m.description = safe_col_text(stmt, 5);
        m.icon = safe_col_text(stmt, 6);
        m.color = safe_col_text(stmt, 7);
        m.game_state = safe_col_text(stmt, 8);
        m.game_mode = safe_col_text(stmt, 9);
        m.metadata_json = safe_col_text(stmt, 10);
        out.push_back(std::move(m));
    }
    sqlite3_finalize(stmt);
    return out;
}

void MediaDatabase::relink_clip_segments_locked(int64_t clip_id, int64_t session_id, int64_t start_ms, int64_t end_ms) {
    unlink_clip_segments_locked(clip_id);
    const char* qsql = R"SQL(
        SELECT id FROM video_segments
        WHERE session_id = ? AND end_time_ms > ? AND start_time_ms < ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, qsql, -1, &stmt, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(stmt, 1, session_id);
    sqlite3_bind_int64(stmt, 2, start_ms);
    sqlite3_bind_int64(stmt, 3, end_ms);
    std::vector<int64_t> seg_ids;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        seg_ids.push_back(sqlite3_column_int64(stmt, 0));
    }
    sqlite3_finalize(stmt);

    for (int64_t seg_id : seg_ids) {
        sqlite3_stmt* lstmt = nullptr;
        if (sqlite3_prepare_v2(db_, "INSERT OR IGNORE INTO clip_segment_links (clip_id, segment_id) VALUES (?, ?);", -1, &lstmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(lstmt, 1, clip_id);
            sqlite3_bind_int64(lstmt, 2, seg_id);
            if (sqlite3_step(lstmt) == SQLITE_DONE && sqlite3_changes(db_) > 0) {
                sqlite3_stmt* ustmt = nullptr;
                if (sqlite3_prepare_v2(db_, "UPDATE video_segments SET protected_ref_count = protected_ref_count + 1 WHERE id = ?;", -1, &ustmt, nullptr) == SQLITE_OK) {
                    sqlite3_bind_int64(ustmt, 1, seg_id);
                    sqlite3_step(ustmt);
                    sqlite3_finalize(ustmt);
                }
            }
            sqlite3_finalize(lstmt);
        }
    }
}

void MediaDatabase::unlink_clip_segments_locked(int64_t clip_id) {
    const char* qsql = "SELECT segment_id FROM clip_segment_links WHERE clip_id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, qsql, -1, &stmt, nullptr) != SQLITE_OK) return;
    sqlite3_bind_int64(stmt, 1, clip_id);
    std::vector<int64_t> seg_ids;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        seg_ids.push_back(sqlite3_column_int64(stmt, 0));
    }
    sqlite3_finalize(stmt);

    for (int64_t seg_id : seg_ids) {
        sqlite3_stmt* ustmt = nullptr;
        if (sqlite3_prepare_v2(db_, "UPDATE video_segments SET protected_ref_count = MAX(0, protected_ref_count - 1) WHERE id = ?;", -1, &ustmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(ustmt, 1, seg_id);
            sqlite3_step(ustmt);
            sqlite3_finalize(ustmt);
        }
    }

    sqlite3_stmt* dstmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM clip_segment_links WHERE clip_id = ?;", -1, &dstmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(dstmt, 1, clip_id);
        sqlite3_step(dstmt);
        sqlite3_finalize(dstmt);
    }
}

int64_t MediaDatabase::create_clip(const ClipRecord& clip) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    int64_t now = clip.created_at_ms > 0 ? clip.created_at_ms : current_unix_ms();
    const char* sql = R"SQL(
        INSERT INTO clips
        (session_id, title, notes, start_time_ms, end_time_ms, created_at_ms, updated_at_ms, exported_mp4_path, thumbnail_path, size_bytes)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, clip.session_id);
    sqlite3_bind_text(stmt, 2, clip.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, clip.notes.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, clip.start_time_ms);
    sqlite3_bind_int64(stmt, 5, clip.end_time_ms);
    sqlite3_bind_int64(stmt, 6, now);
    sqlite3_bind_int64(stmt, 7, now);
    sqlite3_bind_text(stmt, 8, clip.exported_mp4_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, clip.thumbnail_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 10, static_cast<sqlite3_int64>(clip.size_bytes));
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return 0;

    int64_t clip_id = sqlite3_last_insert_rowid(db_);
    relink_clip_segments_locked(clip_id, clip.session_id, clip.start_time_ms, clip.end_time_ms);
    return clip_id;
}

bool MediaDatabase::update_clip_bounds(int64_t clip_id, int64_t new_start_ms, int64_t new_end_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_ || new_end_ms <= new_start_ms) return false;

    int64_t session_id = 0;
    sqlite3_stmt* qstmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT session_id FROM clips WHERE id = ?;", -1, &qstmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(qstmt, 1, clip_id);
    if (sqlite3_step(qstmt) == SQLITE_ROW) {
        session_id = sqlite3_column_int64(qstmt, 0);
    } else {
        sqlite3_finalize(qstmt);
        return false;
    }
    sqlite3_finalize(qstmt);

    const char* usql = "UPDATE clips SET start_time_ms = ?, end_time_ms = ?, updated_at_ms = ? WHERE id = ?;";
    sqlite3_stmt* ustmt = nullptr;
    if (sqlite3_prepare_v2(db_, usql, -1, &ustmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(ustmt, 1, new_start_ms);
    sqlite3_bind_int64(ustmt, 2, new_end_ms);
    sqlite3_bind_int64(ustmt, 3, current_unix_ms());
    sqlite3_bind_int64(ustmt, 4, clip_id);
    int rc = sqlite3_step(ustmt);
    sqlite3_finalize(ustmt);
    if (rc != SQLITE_DONE) return false;

    relink_clip_segments_locked(clip_id, session_id, new_start_ms, new_end_ms);
    return true;
}

bool MediaDatabase::update_clip_metadata(int64_t clip_id, const std::string& title, const std::string& notes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    const char* sql = "UPDATE clips SET title = ?, notes = ?, updated_at_ms = ? WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, notes.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, current_unix_ms());
    sqlite3_bind_int64(stmt, 4, clip_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool MediaDatabase::set_clip_export_path(int64_t clip_id, const std::string& mp4_path, uint64_t size_bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    const char* sql = "UPDATE clips SET exported_mp4_path = ?, size_bytes = ?, updated_at_ms = ? WHERE id = ?;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, mp4_path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, static_cast<sqlite3_int64>(size_bytes));
    sqlite3_bind_int64(stmt, 3, current_unix_ms());
    sqlite3_bind_int64(stmt, 4, clip_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool MediaDatabase::delete_clip(int64_t clip_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    unlink_clip_segments_locked(clip_id);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM clips WHERE id = ?;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(stmt, 1, clip_id);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

std::optional<ClipRecord> MediaDatabase::get_clip(int64_t clip_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return std::nullopt;
    const char* sql = R"SQL(
        SELECT id, session_id, title, notes, start_time_ms, end_time_ms,
               created_at_ms, updated_at_ms, exported_mp4_path, thumbnail_path, size_bytes
        FROM clips WHERE id = ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_int64(stmt, 1, clip_id);
    std::optional<ClipRecord> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        ClipRecord c;
        c.id = sqlite3_column_int64(stmt, 0);
        c.session_id = sqlite3_column_int64(stmt, 1);
        c.title = safe_col_text(stmt, 2);
        c.notes = safe_col_text(stmt, 3);
        c.start_time_ms = sqlite3_column_int64(stmt, 4);
        c.end_time_ms = sqlite3_column_int64(stmt, 5);
        c.created_at_ms = sqlite3_column_int64(stmt, 6);
        c.updated_at_ms = sqlite3_column_int64(stmt, 7);
        c.exported_mp4_path = safe_col_text(stmt, 8);
        c.thumbnail_path = safe_col_text(stmt, 9);
        c.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 10));
        out = c;
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<ClipRecord> MediaDatabase::query_clips(const std::string& search_query) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ClipRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, session_id, title, notes, start_time_ms, end_time_ms,
               created_at_ms, updated_at_ms, exported_mp4_path, thumbnail_path, size_bytes
        FROM clips
        ORDER BY created_at_ms DESC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ClipRecord c;
        c.id = sqlite3_column_int64(stmt, 0);
        c.session_id = sqlite3_column_int64(stmt, 1);
        c.title = safe_col_text(stmt, 2);
        c.notes = safe_col_text(stmt, 3);
        c.start_time_ms = sqlite3_column_int64(stmt, 4);
        c.end_time_ms = sqlite3_column_int64(stmt, 5);
        c.created_at_ms = sqlite3_column_int64(stmt, 6);
        c.updated_at_ms = sqlite3_column_int64(stmt, 7);
        c.exported_mp4_path = safe_col_text(stmt, 8);
        c.thumbnail_path = safe_col_text(stmt, 9);
        c.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 10));
        if (!search_query.empty()) {
            if (c.title.find(search_query) == std::string::npos &&
                c.notes.find(search_query) == std::string::npos) {
                continue;
            }
        }
        out.push_back(std::move(c));
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<VideoSegmentRecord> MediaDatabase::get_segments_for_clip(int64_t clip_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<VideoSegmentRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT v.id, v.session_id, v.segment_index, v.file_path, v.start_time_ms, v.end_time_ms,
               v.duration_ms, v.size_bytes, v.has_keyframe_start, v.protected_ref_count, v.is_complete
        FROM video_segments v
        JOIN clip_segment_links l ON l.segment_id = v.id
        WHERE l.clip_id = ?
        ORDER BY v.start_time_ms ASC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(stmt, 1, clip_id);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        VideoSegmentRecord seg;
        seg.id = sqlite3_column_int64(stmt, 0);
        seg.session_id = sqlite3_column_int64(stmt, 1);
        seg.segment_index = static_cast<uint32_t>(sqlite3_column_int(stmt, 2));
        seg.file_path = safe_col_text(stmt, 3);
        seg.start_time_ms = sqlite3_column_int64(stmt, 4);
        seg.end_time_ms = sqlite3_column_int64(stmt, 5);
        seg.duration_ms = static_cast<uint32_t>(sqlite3_column_int(stmt, 6));
        seg.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 7));
        seg.has_keyframe_start = sqlite3_column_int(stmt, 8) != 0;
        seg.protected_ref_count = sqlite3_column_int(stmt, 9);
        seg.is_complete = sqlite3_column_int(stmt, 10) != 0;
        out.push_back(std::move(seg));
    }
    sqlite3_finalize(stmt);
    return out;
}

int64_t MediaDatabase::add_screenshot(const ScreenshotRecord& shot) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        INSERT INTO screenshots
        (session_id, timestamp_ms, file_path, format, width, height, size_bytes, app_name, capture_target)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, shot.session_id);
    sqlite3_bind_int64(stmt, 2, shot.timestamp_ms);
    sqlite3_bind_text(stmt, 3, shot.file_path.c_str(), -1, SQLITE_TRANSIENT);
    std::string fmt_s = to_string(shot.format);
    sqlite3_bind_text(stmt, 4, fmt_s.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 5, static_cast<int>(shot.width));
    sqlite3_bind_int(stmt, 6, static_cast<int>(shot.height));
    sqlite3_bind_int64(stmt, 7, static_cast<sqlite3_int64>(shot.size_bytes));
    sqlite3_bind_text(stmt, 8, shot.app_name.c_str(), -1, SQLITE_TRANSIENT);
    std::string target_s = to_string(shot.capture_target);
    sqlite3_bind_text(stmt, 9, target_s.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return 0;
    return sqlite3_last_insert_rowid(db_);
}

bool MediaDatabase::delete_screenshot(int64_t screenshot_id, bool delete_file_on_disk) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    if (delete_file_on_disk) {
        sqlite3_stmt* qstmt = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT file_path FROM screenshots WHERE id = ?;", -1, &qstmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(qstmt, 1, screenshot_id);
            if (sqlite3_step(qstmt) == SQLITE_ROW) {
                std::string p = safe_col_text(qstmt, 0);
                if (!p.empty()) {
                    std::error_code ec;
                    std::filesystem::remove(p, ec);
                }
            }
            sqlite3_finalize(qstmt);
        }
    }
    sqlite3_stmt* dstmt = nullptr;
    if (sqlite3_prepare_v2(db_, "DELETE FROM screenshots WHERE id = ?;", -1, &dstmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int64(dstmt, 1, screenshot_id);
    int rc = sqlite3_step(dstmt);
    sqlite3_finalize(dstmt);
    return rc == SQLITE_DONE;
}

std::vector<ScreenshotRecord> MediaDatabase::query_screenshots(const std::string& app_filter) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ScreenshotRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, session_id, timestamp_ms, file_path, format, width, height, size_bytes, app_name, capture_target
        FROM screenshots
        ORDER BY timestamp_ms DESC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ScreenshotRecord s;
        s.id = sqlite3_column_int64(stmt, 0);
        s.session_id = sqlite3_column_int64(stmt, 1);
        s.timestamp_ms = sqlite3_column_int64(stmt, 2);
        s.file_path = safe_col_text(stmt, 3);
        s.format = image_format_from_string(safe_col_text(stmt, 4));
        s.width = static_cast<uint32_t>(sqlite3_column_int(stmt, 5));
        s.height = static_cast<uint32_t>(sqlite3_column_int(stmt, 6));
        s.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt, 7));
        s.app_name = safe_col_text(stmt, 8);
        s.capture_target = capture_target_from_string(safe_col_text(stmt, 9));
        if (!app_filter.empty() && s.app_name.find(app_filter) == std::string::npos) {
            continue;
        }
        out.push_back(std::move(s));
    }
    sqlite3_finalize(stmt);
    return out;
}

int64_t MediaDatabase::add_share_record(const ShareRecord& record) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    const char* sql = R"SQL(
        INSERT INTO share_records
        (clip_id, share_type, token, url, qr_payload, created_at_ms, expires_at_ms, revoked, allow_download, target_device)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return 0;
    sqlite3_bind_int64(stmt, 1, record.clip_id);
    sqlite3_bind_text(stmt, 2, record.share_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, record.token.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, record.url.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 5, record.qr_payload.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 6, record.created_at_ms);
    sqlite3_bind_int64(stmt, 7, record.expires_at_ms);
    sqlite3_bind_int(stmt, 8, record.revoked ? 1 : 0);
    sqlite3_bind_int(stmt, 9, record.allow_download ? 1 : 0);
    sqlite3_bind_text(stmt, 10, record.target_device.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) return 0;
    return sqlite3_last_insert_rowid(db_);
}

bool MediaDatabase::revoke_share_by_token(const std::string& token) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "UPDATE share_records SET revoked = 1 WHERE token = ?;", -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(stmt, 1, token.c_str(), -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    int changes = sqlite3_changes(db_);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE && changes > 0;
}

std::optional<ShareRecord> MediaDatabase::get_share_by_token(const std::string& token) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return std::nullopt;
    const char* sql = R"SQL(
        SELECT id, clip_id, share_type, token, url, qr_payload, created_at_ms, expires_at_ms, revoked, allow_download, target_device
        FROM share_records WHERE token = ?;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return std::nullopt;
    sqlite3_bind_text(stmt, 1, token.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<ShareRecord> out;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        ShareRecord r;
        r.id = sqlite3_column_int64(stmt, 0);
        r.clip_id = sqlite3_column_int64(stmt, 1);
        r.share_type = safe_col_text(stmt, 2);
        r.token = safe_col_text(stmt, 3);
        r.url = safe_col_text(stmt, 4);
        r.qr_payload = safe_col_text(stmt, 5);
        r.created_at_ms = sqlite3_column_int64(stmt, 6);
        r.expires_at_ms = sqlite3_column_int64(stmt, 7);
        r.revoked = sqlite3_column_int(stmt, 8) != 0;
        r.allow_download = sqlite3_column_int(stmt, 9) != 0;
        r.target_device = safe_col_text(stmt, 10);
        out = r;
    }
    sqlite3_finalize(stmt);
    return out;
}

std::vector<ShareRecord> MediaDatabase::get_shares_for_clip(int64_t clip_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ShareRecord> out;
    if (!db_) return out;
    const char* sql = R"SQL(
        SELECT id, clip_id, share_type, token, url, qr_payload, created_at_ms, expires_at_ms, revoked, allow_download, target_device
        FROM share_records WHERE clip_id = ? ORDER BY created_at_ms DESC;
    )SQL";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int64(stmt, 1, clip_id);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ShareRecord r;
        r.id = sqlite3_column_int64(stmt, 0);
        r.clip_id = sqlite3_column_int64(stmt, 1);
        r.share_type = safe_col_text(stmt, 2);
        r.token = safe_col_text(stmt, 3);
        r.url = safe_col_text(stmt, 4);
        r.qr_payload = safe_col_text(stmt, 5);
        r.created_at_ms = sqlite3_column_int64(stmt, 6);
        r.expires_at_ms = sqlite3_column_int64(stmt, 7);
        r.revoked = sqlite3_column_int(stmt, 8) != 0;
        r.allow_download = sqlite3_column_int(stmt, 9) != 0;
        r.target_device = safe_col_text(stmt, 10);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(stmt);
    return out;
}

CrashRecoveryReport MediaDatabase::recover_unclosed_sessions() {
    std::lock_guard<std::mutex> lock(mutex_);
    CrashRecoveryReport report;
    if (!db_) return report;

    std::vector<std::pair<int64_t, int64_t>> active_sessions;
    sqlite3_stmt* sstmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, start_time_ms FROM recording_sessions WHERE is_active = 1;", -1, &sstmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(sstmt) == SQLITE_ROW) {
            active_sessions.emplace_back(sqlite3_column_int64(sstmt, 0), sqlite3_column_int64(sstmt, 1));
        }
        sqlite3_finalize(sstmt);
    }

    for (const auto& [sess_id, start_ms] : active_sessions) {
        int64_t max_end_ms = start_ms;
        uint64_t valid_bytes = 0;
        std::vector<int64_t> bad_seg_ids;

        sqlite3_stmt* seg_stmt = nullptr;
        if (sqlite3_prepare_v2(db_, "SELECT id, file_path, end_time_ms, size_bytes, is_complete FROM video_segments WHERE session_id = ?;", -1, &seg_stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(seg_stmt, 1, sess_id);
            while (sqlite3_step(seg_stmt) == SQLITE_ROW) {
                int64_t seg_id = sqlite3_column_int64(seg_stmt, 0);
                std::string path = safe_col_text(seg_stmt, 1);
                int64_t end_ms = sqlite3_column_int64(seg_stmt, 2);
                uint64_t sz = static_cast<uint64_t>(sqlite3_column_int64(seg_stmt, 3));
                bool complete = sqlite3_column_int(seg_stmt, 4) != 0;

                std::error_code ec;
                bool exists = !path.empty() && std::filesystem::exists(path, ec);
                uint64_t disk_size = exists ? std::filesystem::file_size(path, ec) : 0;

                if (complete && (sz > 0 || disk_size > 0)) {
                    max_end_ms = std::max(max_end_ms, end_ms);
                    valid_bytes += (disk_size > 0 ? disk_size : sz);
                    ++report.valid_segments_kept;
                } else {
                    bad_seg_ids.push_back(seg_id);
                    if (exists) {
                        std::filesystem::remove(path, ec);
                    }
                    ++report.corrupt_segments_removed;
                }
            }
            sqlite3_finalize(seg_stmt);
        }

        for (int64_t bad_id : bad_seg_ids) {
            sqlite3_stmt* dstmt = nullptr;
            if (sqlite3_prepare_v2(db_, "DELETE FROM video_segments WHERE id = ?;", -1, &dstmt, nullptr) == SQLITE_OK) {
                sqlite3_bind_int64(dstmt, 1, bad_id);
                sqlite3_step(dstmt);
                sqlite3_finalize(dstmt);
            }
        }

        sqlite3_stmt* ustmt = nullptr;
        if (sqlite3_prepare_v2(db_, "UPDATE recording_sessions SET is_active = 0, recovered = 1, end_time_ms = ?, total_bytes = ? WHERE id = ?;", -1, &ustmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(ustmt, 1, max_end_ms);
            sqlite3_bind_int64(ustmt, 2, static_cast<sqlite3_int64>(valid_bytes));
            sqlite3_bind_int64(ustmt, 3, sess_id);
            sqlite3_step(ustmt);
            sqlite3_finalize(ustmt);
        }
        ++report.recovered_sessions;
    }

    return report;
}

}  // namespace gamers_recorder
