#pragma once

#include "gamers_recorder/storage/media_database.hpp"
#include "gamers_recorder/timeline/timeline_controller.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gamers_recorder {

struct ScreenshotCaptureRequest {
    CaptureTargetType target_type = CaptureTargetType::EntireMonitor;
    int32_t monitor_index = 0;
    uint64_t window_handle = 0;
    ScreenRect region{0, 0, 1920, 1080};
    ImageFormat format = ImageFormat::PNG;
    std::string app_name = "Desktop";
    std::filesystem::path custom_save_dir;
};

class ScreenshotManager {
public:
    ScreenshotManager(MediaDatabase& db, TimelineController& timeline, std::filesystem::path default_dir);

    void set_default_directory(std::filesystem::path dir);
    std::filesystem::path default_directory() const { return default_dir_; }

    // Captures a screenshot (monitor, region, or window), writes PNG/JPEG to disk,
    // indexes in MediaDatabase, and adds an AutoScreenshot timeline marker.
    std::optional<ScreenshotRecord> capture_screenshot(const ScreenshotCaptureRequest& req);

    // Encodes RGBA8 pixel buffer into a valid PNG or JPEG binary stream
    static std::vector<uint8_t> encode_rgba_image(
        const uint8_t* rgba_pixels,
        uint32_t width,
        uint32_t height,
        ImageFormat format);

private:
    MediaDatabase& db_;
    TimelineController& timeline_;
    std::filesystem::path default_dir_;
};

}  // namespace gamers_recorder
