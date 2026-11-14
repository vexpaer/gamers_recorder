#include "gamers_recorder/storage/ring_buffer_manager.hpp"

#include <cstdio>
#include <system_error>

namespace gamers_recorder {

RingBufferManager::RingBufferManager(MediaDatabase& db, std::filesystem::path storage_root)
    : db_(db), storage_root_(std::move(storage_root)) {
    std::error_code ec;
    std::filesystem::create_directories(storage_root_ / "segments", ec);
}

void RingBufferManager::set_storage_root(std::filesystem::path storage_root) {
    storage_root_ = std::move(storage_root);
    std::error_code ec;
    std::filesystem::create_directories(storage_root_ / "segments", ec);
}

void RingBufferManager::set_limits(uint32_t max_duration_sec, uint64_t max_cache_bytes, uint64_t low_disk_threshold_bytes) {
    max_duration_sec_ = max_duration_sec;
    max_cache_bytes_ = max_cache_bytes;
    low_disk_threshold_bytes_ = low_disk_threshold_bytes;
}

void RingBufferManager::set_low_disk_callback(LowDiskCallback cb) {
    low_disk_cb_ = std::move(cb);
}

std::filesystem::path RingBufferManager::allocate_segment_path(int64_t session_id, uint32_t segment_index) const {
    std::filesystem::path sess_dir = storage_root_ / "segments" / ("session_" + std::to_string(session_id));
    std::error_code ec;
    std::filesystem::create_directories(sess_dir, ec);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "seg_%06u.mp4", segment_index);
    return sess_dir / buf;
}

uint32_t RingBufferManager::enforce_limits() {
    uint32_t evicted_count = 0;
    const int64_t max_duration_ms = static_cast<int64_t>(max_duration_sec_) * 1000;

    uint64_t total_bytes = db_.get_total_unprotected_background_bytes();
    int64_t total_duration_ms = db_.get_unprotected_background_duration_ms();

    DiskUsageStats stats = get_disk_usage_stats();
    if (stats.is_low_disk_space && low_disk_cb_) {
        low_disk_cb_(stats.volume_free_bytes, low_disk_threshold_bytes_);
    }

    if (total_bytes <= max_cache_bytes_ && total_duration_ms <= max_duration_ms && !stats.is_low_disk_space) {
        return 0;
    }

    auto candidates = db_.get_evictable_background_segments();
    for (const auto& seg : candidates) {
        bool over_bytes = total_bytes > max_cache_bytes_;
        bool over_duration = total_duration_ms > max_duration_ms;
        bool low_disk = stats.is_low_disk_space && !candidates.empty();

        if (!over_bytes && !over_duration && !low_disk) {
            break;
        }

        if (db_.delete_segment(seg.id, true)) {
            total_bytes = (total_bytes > seg.size_bytes) ? (total_bytes - seg.size_bytes) : 0;
            total_duration_ms = (total_duration_ms > seg.duration_ms) ? (total_duration_ms - seg.duration_ms) : 0;
            ++evicted_count;
            if (low_disk) {
                stats = get_disk_usage_stats();
            }
        }
    }

    return evicted_count;
}

DiskUsageStats RingBufferManager::get_disk_usage_stats() const {
    DiskUsageStats out;
    out.unprotected_background_bytes = db_.get_total_unprotected_background_bytes();
    out.unprotected_background_duration_ms = db_.get_unprotected_background_duration_ms();

    std::error_code ec;
    auto sp = std::filesystem::space(storage_root_, ec);
    if (!ec) {
        out.volume_free_bytes = sp.available;
        out.volume_capacity_bytes = sp.capacity;
        out.is_low_disk_space = (sp.available < low_disk_threshold_bytes_);
    }
    return out;
}

}  // namespace gamers_recorder
