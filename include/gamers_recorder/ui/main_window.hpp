#pragma once

#include "gamers_recorder/clip/clip_editor.hpp"
#include "gamers_recorder/core/config_manager.hpp"
#include "gamers_recorder/sharing/share_manager.hpp"
#include "gamers_recorder/storage/media_database.hpp"
#include "gamers_recorder/storage/ring_buffer_manager.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <cstdint>
#include <string>

namespace gamers_recorder {

class MainWindow {
public:
    MainWindow(
        ConfigManager& config_mgr,
        MediaDatabase& db,
        RingBufferManager& ring_buffer,
        TimelineController& timeline,
        ClipEditor& clip_editor,
        ShareManager& share_mgr);
    ~MainWindow();

    bool create(bool start_minimized_to_tray = false);
    void destroy();

    // Section 2 & 11.3: Closing main window minimizes to system tray instead of exiting
    bool handle_close_request();
    void show_and_Switch_tab(MainViewTab tab);
    void hide_to_tray();

    bool is_visible() const { return visible_; }
    MainViewTab active_tab() const { return active_tab_; }
    uint64_t native_handle() const { return hwnd_; }

    void render();

private:
    ConfigManager& config_mgr_;
    MediaDatabase& db_;
    RingBufferManager& ring_buffer_;
    TimelineController& timeline_;
    ClipEditor& clip_editor_;
    ShareManager& share_mgr_;

    uint64_t hwnd_ = 0;
    bool visible_ = false;
    MainViewTab active_tab_ = MainViewTab::Library;
};

}  // namespace gamers_recorder
