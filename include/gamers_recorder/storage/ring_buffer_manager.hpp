#pragma once

#include "gamers_recorder/storage/media_database.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace gamers_recorder {

struct DiskUsageStats {
    uint64_t unprotected_background_bytes = 0;
    int64_t unprotected_background_duration_ms = 0;
    uint64_t volume_free_bytes = 0;
    uint64_t volume_capacity_bytes = 0;
    bool is_low_disk_space = false;
};

class RingBufferManager {
public:
    using LowDiskCallback = std::function<void(uint64_t free_bytes, uint64_t threshold_bytes)>;

    RingBufferManager(MediaDatabase& db, std::filesystem::path storage_root);

    void set_storage_root(std::filesystem::path storage_root);
    std::filesystem::path storage_root() const { return storage_root_; }
    void set_limits(uint32_t max_duration_sec, uint64_t max_cache_bytes, uint64_t low_disk_threshold_bytes);
    void set_low_disk_callback(LowDiskCallback cb);

    // Enforces circular buffer limits (both duration and byte size), returning number of evicted segments
    uint32_t enforce_limits();

    // Generates a segment file path for a session and 2-second segment index
    std::filesystem::path allocate_segment_path(int64_t session_id, uint32_t segment_index) const;

    DiskUsageStats get_disk_usage_stats() const;

private:
    MediaDatabase& db_;
    std::filesystem::path storage_root_;
    uint32_t max_duration_sec_ = 1800;
    uint64_t max_cache_bytes_ = 10ULL * 1024 * 1024 * 1024;
    uint64_t low_disk_threshold_bytes_ = 2ULL * 1024 * 1024 * 1024;
    LowDiskCallback low_disk_cb_;
};

}  // namespace gamers_recorder
