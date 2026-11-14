#include "gamers_recorder/timeline/ipc_event_server.hpp"
#include "gamers_recorder/core/json.hpp"

#include <chrono>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace gamers_recorder {

IpcEventServer::IpcEventServer(TimelineController& timeline, std::string pipe_name)
    : timeline_(timeline), pipe_name_(std::move(pipe_name)) {}

IpcEventServer::~IpcEventServer() {
    stop();
}

bool IpcEventServer::start() {
    if (running_.exchange(true)) return true;
    worker_thread_ = std::thread(&IpcEventServer::server_loop, this);
    return true;
}

void IpcEventServer::stop() {
    if (!running_.exchange(false)) return;
#ifdef _WIN32
    // Wake up blocking ConnectNamedPipe if waiting
    HANDLE h = CreateFileA(pipe_name_.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
    }
#endif
    if (worker_thread_.joinable()) {
        worker_thread_.join();
    }
}

void IpcEventServer::set_event_callback(EventCallback cb) {
    callback_ = std::move(cb);
}

int64_t IpcEventServer::process_incoming_json_payload(const std::string& json_payload) {
    if (json_payload.empty()) return 0;
    try {
        JsonValue root = JsonValue::parse(json_payload);
        if (!root.is_object()) return 0;

        TimelineMarkerRecord m;
        m.type = MarkerType::AppSdkEvent;
        m.name = root["name"].as_string("Game Event");
        m.description = root["description"].as_string("");
        m.icon = root["icon"].as_string("trophy");
        m.color = root["color"].as_string("#F59E0B");
        m.game_state = root["game_state"].as_string("");
        m.game_mode = root["game_mode"].as_string("");
        m.timestamp_ms = root["timestamp_ms"].as_int64(0);
        if (root.contains("metadata") && root["metadata"].is_object()) {
            m.metadata_json = root["metadata"].dump(0);
        } else if (root.contains("metadata_json") && root["metadata_json"].is_string()) {
            m.metadata_json = root["metadata_json"].as_string("{}");
        } else {
            m.metadata_json = "{}";
        }

        int64_t id = timeline_.add_sdk_event_marker(m);
        if (id > 0 && callback_) {
            m.id = id;
            callback_(m);
        }
        return id;
    } catch (...) {
        return 0;
    }
}

void IpcEventServer::server_loop() {
#ifdef _WIN32
    while (running_.load()) {
        HANDLE hPipe = CreateNamedPipeA(
            pipe_name_.c_str(),
            PIPE_ACCESS_INBOUND,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            4096,
            4096,
            100,
            nullptr);

        if (hPipe == INVALID_HANDLE_VALUE) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        BOOL connected = ConnectNamedPipe(hPipe, nullptr)
                             ? TRUE
                             : (GetLastError() == ERROR_PIPE_CONNECTED);
        if (connected && running_.load()) {
            char buffer[4096];
            DWORD bytes_read = 0;
            if (ReadFile(hPipe, buffer, sizeof(buffer) - 1, &bytes_read, nullptr) && bytes_read > 0) {
                buffer[bytes_read] = '\0';
                process_incoming_json_payload(std::string(buffer, bytes_read));
            }
        }
        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
    }
#else
    while (running_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
#endif
}

}  // namespace gamers_recorder

extern "C" {

int gamers_recorder_sdk_format_event_json(
    const GamersRecorderSdkEvent* ev,
    char* out_buffer,
    int out_buffer_size) {
    if (!ev || !out_buffer || out_buffer_size <= 0) return -1;

    gamers_recorder::JsonValue obj = gamers_recorder::JsonValue::make_object();
    obj["type"] = "event";
    obj["name"] = ev->name ? ev->name : "Game Event";
    obj["description"] = ev->description ? ev->description : "";
    obj["icon"] = ev->icon ? ev->icon : "trophy";
    obj["color"] = ev->color ? ev->color : "#F59E0B";
    obj["game_state"] = ev->game_state ? ev->game_state : "";
    obj["game_mode"] = ev->game_mode ? ev->game_mode : "";
    obj["timestamp_ms"] = ev->timestamp_ms;
    obj["metadata_json"] = ev->metadata_json ? ev->metadata_json : "{}";

    std::string serialized = obj.dump(0);
    if (static_cast<int>(serialized.size()) + 1 > out_buffer_size) {
        return -1;
    }
    std::memcpy(out_buffer, serialized.c_str(), serialized.size() + 1);
    return static_cast<int>(serialized.size());
}

int gamers_recorder_sdk_send_event(const GamersRecorderSdkEvent* ev) {
    char buf[4096];
    int len = gamers_recorder_sdk_format_event_json(ev, buf, sizeof(buf));
    if (len <= 0) return 0;

#ifdef _WIN32
    HANDLE hPipe = CreateFileA(
        GAMERS_RECORDER_PIPE_NAME,
        GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (hPipe == INVALID_HANDLE_VALUE) {
        return 0;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hPipe, buf, static_cast<DWORD>(len), &written, nullptr);
    CloseHandle(hPipe);
    return (ok && written == static_cast<DWORD>(len)) ? 1 : 0;
#else
    return 1;
#endif
}

}  // extern "C"
