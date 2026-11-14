#pragma once

#include "gamers_recorder/audio/wasapi_audio_engine.hpp"
#include "gamers_recorder/capture/video_capture.hpp"
#include "gamers_recorder/storage/ring_buffer_manager.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace gamers_recorder {

struct HardwareEncoderCapability {
    HardwareEncoderBackend backend = HardwareEncoderBackend::MediaFoundationHW;
    std::string adapter_name;
    uint32_t vendor_id = 0;  // 0x10DE = NVIDIA, 0x1002 = AMD, 0x8086 = Intel
    bool supports_h264 = true;
    bool supports_hevc = true;
    bool supports_av1 = false;
    bool supports_hdr10 = true;
    uint32_t max_width = 3840;
    uint32_t max_height = 2160;
    uint32_t max_fps = 120;
};

struct EncoderSessionConfig {
    int64_t session_id = 0;
    HardwareEncoderBackend requested_backend = HardwareEncoderBackend::Auto;
    bool allow_software_fallback = false;  // Section 12.2: Default false!
    VideoCodec codec = VideoCodec::H264;
    uint32_t width = 1920;
    uint32_t height = 1080;
    uint32_t fps = 60;
    uint32_t video_bitrate_kbps = 20000;
    uint32_t audio_bitrate_kbps = 160;
    bool hdr10 = false;
    uint32_t segment_duration_ms = 2000;   // Section 12.3: 2-second keyframe segments
};

class SegmentedMediaWriter {
public:
    SegmentedMediaWriter(MediaDatabase& db, RingBufferManager& ring_buffer);
    ~SegmentedMediaWriter();

    // Section 12.2: Probe DXGI / Media Foundation hardware encoders (NVENC, AMF, oneVPL, MF HW)
    static std::vector<HardwareEncoderCapability> probe_hardware_encoders();
    static HardwareEncoderBackend resolve_backend(
        HardwareEncoderBackend requested,
        VideoCodec codec,
        bool allow_software_fallback,
        const std::vector<HardwareEncoderCapability>& available);

    bool start_session(const EncoderSessionConfig& config);
    void stop_session();
    bool is_active() const { return active_; }

    HardwareEncoderBackend active_backend() const { return active_backend_; }
    uint32_t current_segment_index() const { return current_segment_index_; }

    // Feeds a GPU video frame into the current 2-second segment; rotates segment on 2s boundary with IDR keyframe
    bool write_video_frame(const CapturedGpuFrame& frame);
    bool write_audio_packet(const AudioSamplePacket& packet);

private:
    bool open_next_segment_locked(int64_t start_time_ms);
    void finalize_current_segment_locked(int64_t end_time_ms);

    MediaDatabase& db_;
    RingBufferManager& ring_buffer_;
    mutable std::mutex mutex_;
    EncoderSessionConfig config_{};
    HardwareEncoderBackend active_backend_ = HardwareEncoderBackend::MediaFoundationHW;
    bool active_ = false;
    uint32_t current_segment_index_ = 0;
    int64_t current_segment_db_id_ = 0;
    int64_t current_segment_start_ms_ = 0;
    std::filesystem::path current_segment_path_;
    uint64_t current_segment_bytes_ = 0;
};

}  // namespace gamers_recorder
