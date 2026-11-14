#pragma once

#include "gamers_recorder/core/types.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace gamers_recorder {

struct AudioDeviceDescriptor {
    std::string device_id;
    std::string friendly_name;
    bool is_input = false;  // false = output (loopback), true = microphone input
    bool is_default = false;
    uint32_t sample_rate_hz = 48000;
    uint16_t channels = 2;
};

struct AudioSamplePacket {
    uint32_t track_index = 0;  // 0 = System Output Loopback, 1 = Microphone Input
    int64_t timestamp_qpc_us = 0;
    uint32_t sample_rate_hz = 48000;
    uint16_t channels = 2;
    std::vector<float> pcm_samples;
};

class WasapiAudioEngine {
public:
    using AudioPacketCallback = std::function<void(const AudioSamplePacket&)>;

    WasapiAudioEngine();
    ~WasapiAudioEngine();

    // Section 13: Enumerate output (loopback) and input (microphone) audio endpoints
    static std::vector<AudioDeviceDescriptor> list_output_devices();
    static std::vector<AudioDeviceDescriptor> list_input_devices();

    bool initialize(const AudioSettings& settings);
    bool start();
    void stop();
    bool is_running() const { return running_.load(); }

    // Section 13: Independent track enable/disable and volume scaling
    void set_system_track_enabled(bool enabled);
    void set_system_track_volume(float volume);
    void set_mic_track_enabled(bool enabled);
    void set_mic_track_volume(float volume);
    AudioSettings current_settings() const;

    // Section 13: Automatic device switch / hot-plug reconnection
    bool reconnect_devices(const std::string& new_output_device_id = "", const std::string& new_input_device_id = "");
    uint32_t reconnect_count() const { return reconnect_count_.load(); }

    void set_packet_callback(AudioPacketCallback cb);

    // Processes and scales a raw PCM buffer for track 0 (System) or track 1 (Mic) with QPC timestamp sync
    AudioSamplePacket process_track_samples(uint32_t track_index, const std::vector<float>& raw_pcm, int64_t timestamp_qpc_us);

private:
    mutable std::mutex mutex_;
    AudioSettings settings_{};
    std::atomic<bool> running_{false};
    std::atomic<uint32_t> reconnect_count_{0};
    AudioPacketCallback packet_cb_;
};

}  // namespace gamers_recorder
