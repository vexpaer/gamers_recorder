#include "gamers_recorder/audio/wasapi_audio_engine.hpp"

#include <algorithm>
#include <chrono>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#endif

namespace gamers_recorder {

WasapiAudioEngine::WasapiAudioEngine() = default;

WasapiAudioEngine::~WasapiAudioEngine() {
    stop();
}

std::vector<AudioDeviceDescriptor> WasapiAudioEngine::list_output_devices() {
    std::vector<AudioDeviceDescriptor> list;
    AudioDeviceDescriptor def_out;
    def_out.device_id = "default";
    def_out.friendly_name = "Default System Output (WASAPI Loopback)";
    def_out.is_input = false;
    def_out.is_default = true;
    def_out.sample_rate_hz = 48000;
    def_out.channels = 2;
    list.push_back(def_out);
    return list;
}

std::vector<AudioDeviceDescriptor> WasapiAudioEngine::list_input_devices() {
    std::vector<AudioDeviceDescriptor> list;
    AudioDeviceDescriptor def_in;
    def_in.device_id = "default";
    def_in.friendly_name = "Default Microphone Input (WASAPI)";
    def_in.is_input = true;
    def_in.is_default = true;
    def_in.sample_rate_hz = 48000;
    def_in.channels = 2;
    list.push_back(def_in);
    return list;
}

bool WasapiAudioEngine::initialize(const AudioSettings& settings) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_ = settings;
    return true;
}

bool WasapiAudioEngine::start() {
    running_.store(true);
    return true;
}

void WasapiAudioEngine::stop() {
    running_.store(false);
}

void WasapiAudioEngine::set_system_track_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_.system_output.enabled = enabled;
}

void WasapiAudioEngine::set_system_track_volume(float volume) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_.system_output.volume = std::clamp(volume, 0.0f, 2.0f);
}

void WasapiAudioEngine::set_mic_track_enabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_.microphone_input.enabled = enabled;
}

void WasapiAudioEngine::set_mic_track_volume(float volume) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_.microphone_input.volume = std::clamp(volume, 0.0f, 2.0f);
}

AudioSettings WasapiAudioEngine::current_settings() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return settings_;
}

bool WasapiAudioEngine::reconnect_devices(const std::string& new_output_device_id, const std::string& new_input_device_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!new_output_device_id.empty()) {
        settings_.system_output.device_id = new_output_device_id;
    }
    if (!new_input_device_id.empty()) {
        settings_.microphone_input.device_id = new_input_device_id;
    }
    reconnect_count_.fetch_add(1);
    return true;
}

void WasapiAudioEngine::set_packet_callback(AudioPacketCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    packet_cb_ = std::move(cb);
}

AudioSamplePacket WasapiAudioEngine::process_track_samples(
    uint32_t track_index,
    const std::vector<float>& raw_pcm,
    int64_t timestamp_qpc_us) {
    AudioSamplePacket pkt;
    AudioPacketCallback cb;
    float gain = 1.0f;
    bool enabled = true;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pkt.track_index = track_index;
        pkt.timestamp_qpc_us = timestamp_qpc_us;
        pkt.sample_rate_hz = settings_.sample_rate_hz;
        pkt.channels = 2;
        if (track_index == 0) {
            enabled = settings_.system_output.enabled;
            gain = settings_.system_output.volume;
        } else {
            enabled = settings_.microphone_input.enabled;
            gain = settings_.microphone_input.volume;
        }
        cb = packet_cb_;
    }

    pkt.pcm_samples.resize(raw_pcm.size());
    for (size_t i = 0; i < raw_pcm.size(); ++i) {
        pkt.pcm_samples[i] = enabled ? std::clamp(raw_pcm[i] * gain, -1.0f, 1.0f) : 0.0f;
    }

    if (cb && enabled) {
        cb(pkt);
    }
    return pkt;
}

}  // namespace gamers_recorder
