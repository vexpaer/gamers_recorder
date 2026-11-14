#pragma once

#include "gamers_recorder/sdk/gamers_recorder_sdk.h"
#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace gamers_recorder {

class IpcEventServer {
public:
    using EventCallback = std::function<void(const TimelineMarkerRecord&)>;

    explicit IpcEventServer(TimelineController& timeline, std::string pipe_name = kIpcPipeName);
    ~IpcEventServer();

    bool start();
    void stop();
    bool is_running() const { return running_.load(); }

    void set_event_callback(EventCallback cb);

    // Parses and dispatches a JSON event payload from a game/application (via Named Pipe or direct call)
    int64_t process_incoming_json_payload(const std::string& json_payload);

private:
    void server_loop();

    TimelineController& timeline_;
    std::string pipe_name_;
    std::atomic<bool> running_{false};
    std::thread worker_thread_;
    EventCallback callback_;
};

}  // namespace gamers_recorder
