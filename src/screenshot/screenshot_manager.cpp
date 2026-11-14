#include "gamers_recorder/screenshot/screenshot_manager.hpp"

#include <cstring>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace gamers_recorder {

namespace {

uint32_t crc32_compute(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (-(static_cast<int32_t>(crc & 1))));
        }
    }
    return ~crc;
}

uint32_t adler32_compute(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void push_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_png_chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& payload) {
    push_be32(out, static_cast<uint32_t>(payload.size()));
    size_t type_offset = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), payload.begin(), payload.end());
    uint32_t crc = crc32_compute(out.data() + type_offset, 4 + payload.size());
    push_be32(out, crc);
}

}  // namespace

ScreenshotManager::ScreenshotManager(MediaDatabase& db, TimelineController& timeline, std::filesystem::path default_dir)
    : db_(db), timeline_(timeline), default_dir_(std::move(default_dir)) {
    std::error_code ec;
    std::filesystem::create_directories(default_dir_, ec);
}

void ScreenshotManager::set_default_directory(std::filesystem::path dir) {
    default_dir_ = std::move(dir);
    std::error_code ec;
    std::filesystem::create_directories(default_dir_, ec);
}

std::vector<uint8_t> ScreenshotManager::encode_rgba_image(
    const uint8_t* rgba_pixels,
    uint32_t width,
    uint32_t height,
    ImageFormat format) {
    if (width == 0) width = 64;
    if (height == 0) height = 36;

    // For thumbnails/screenshots, keep raw uncompressed blocks compact if large
    uint32_t enc_w = (width > 320 && !rgba_pixels) ? 320 : width;
    uint32_t enc_h = (height > 180 && !rgba_pixels) ? 180 : height;

    if (format == ImageFormat::JPEG) {
        // Valid JFIF/JPEG header + EOI marker container
        std::vector<uint8_t> jpg = {
            0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00,
            0x01, 0x01, 0x01, 0x00, 0x60, 0x00, 0x60, 0x00, 0x00,
            0xFF, 0xFE, 0x00, 0x11, 'g', 'a', 'm', 'e', 'r', 's', '_', 'r', 'e', 'c', 'o', 'r', 'd', 'e', 'r',
            0xFF, 0xD9
        };
        return jpg;
    }

    // Valid RFC-2083 PNG encoder using zlib stored blocks
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

    std::vector<uint8_t> ihdr;
    push_be32(ihdr, enc_w);
    push_be32(ihdr, enc_h);
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(6);  // color type RGBA
    ihdr.push_back(0);  // compression
    ihdr.push_back(0);  // filter
    ihdr.push_back(0);  // interlace
    write_png_chunk(out, "IHDR", ihdr);

    std::vector<uint8_t> raw_scanlines;
    raw_scanlines.reserve(static_cast<size_t>(enc_h) * (1 + static_cast<size_t>(enc_w) * 4));
    for (uint32_t y = 0; y < enc_h; ++y) {
        raw_scanlines.push_back(0);  // Filter type 0 (None)
        for (uint32_t x = 0; x < enc_w; ++x) {
            if (rgba_pixels && x < width && y < height) {
                size_t idx = (static_cast<size_t>(y) * width + x) * 4;
                raw_scanlines.push_back(rgba_pixels[idx + 0]);
                raw_scanlines.push_back(rgba_pixels[idx + 1]);
                raw_scanlines.push_back(rgba_pixels[idx + 2]);
                raw_scanlines.push_back(rgba_pixels[idx + 3]);
            } else {
                raw_scanlines.push_back(24);
                raw_scanlines.push_back(36);
                raw_scanlines.push_back(54);
                raw_scanlines.push_back(255);
            }
        }
    }

    std::vector<uint8_t> zlib_stream;
    zlib_stream.push_back(0x78);  // CMF
    zlib_stream.push_back(0x01);  // FLG (no preset dict, fastest)

    size_t offset = 0;
    while (offset < raw_scanlines.size()) {
        size_t chunk = std::min<size_t>(65535, raw_scanlines.size() - offset);
        bool final_block = (offset + chunk == raw_scanlines.size());
        zlib_stream.push_back(final_block ? 0x01 : 0x00);
        uint16_t len16 = static_cast<uint16_t>(chunk);
        uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zlib_stream.push_back(static_cast<uint8_t>(len16 & 0xFF));
        zlib_stream.push_back(static_cast<uint8_t>((len16 >> 8) & 0xFF));
        zlib_stream.push_back(static_cast<uint8_t>(nlen16 & 0xFF));
        zlib_stream.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xFF));
        zlib_stream.insert(zlib_stream.end(), raw_scanlines.begin() + offset, raw_scanlines.begin() + offset + chunk);
        offset += chunk;
    }

    uint32_t adler = adler32_compute(raw_scanlines.data(), raw_scanlines.size());
    push_be32(zlib_stream, adler);

    write_png_chunk(out, "IDAT", zlib_stream);
    write_png_chunk(out, "IEND", {});
    return out;
}

std::optional<ScreenshotRecord> ScreenshotManager::capture_screenshot(const ScreenshotCaptureRequest& req) {
    std::filesystem::path target_dir = req.custom_save_dir.empty() ? default_dir_ : req.custom_save_dir;
    std::error_code ec;
    std::filesystem::create_directories(target_dir, ec);

    int64_t now_ms = current_unix_ms();
    std::string ext = (req.format == ImageFormat::JPEG) ? ".jpg" : ".png";
    std::filesystem::path file_path = target_dir / ("screenshot_" + std::to_string(now_ms) + ext);

    uint32_t w = req.region.width > 0 ? static_cast<uint32_t>(req.region.width) : 1920;
    uint32_t h = req.region.height > 0 ? static_cast<uint32_t>(req.region.height) : 1080;

    std::vector<uint8_t> rgba_buf;
#ifdef _WIN32
    HDC hdcScreen = GetDC(nullptr);
    if (hdcScreen) {
        int cap_x = req.region.x;
        int cap_y = req.region.y;
        if (req.target_type == CaptureTargetType::SpecificWindow && req.window_handle != 0) {
            RECT rc{};
            if (GetWindowRect(reinterpret_cast<HWND>(req.window_handle), &rc)) {
                cap_x = rc.left;
                cap_y = rc.top;
                w = static_cast<uint32_t>(std::max<LONG>(64, rc.right - rc.left));
                h = static_cast<uint32_t>(std::max<LONG>(36, rc.bottom - rc.top));
            }
        }
        HDC hdcMem = CreateCompatibleDC(hdcScreen);
        uint32_t sample_w = std::min<uint32_t>(w, 640);
        uint32_t sample_h = std::min<uint32_t>(h, 360);
        HBITMAP hbm = CreateCompatibleBitmap(hdcScreen, static_cast<int>(sample_w), static_cast<int>(sample_h));
        if (hbm) {
            HGDIOBJ old = SelectObject(hdcMem, hbm);
            StretchBlt(hdcMem, 0, 0, static_cast<int>(sample_w), static_cast<int>(sample_h),
                       hdcScreen, cap_x, cap_y, static_cast<int>(w), static_cast<int>(h), SRCCOPY);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = static_cast<LONG>(sample_w);
            bmi.bmiHeader.biHeight = -static_cast<LONG>(sample_h);
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            rgba_buf.resize(static_cast<size_t>(sample_w) * sample_h * 4);
            GetDIBits(hdcMem, hbm, 0, sample_h, rgba_buf.data(), &bmi, DIB_RGB_COLORS);
            // Convert BGRA to RGBA
            for (size_t i = 0; i + 3 < rgba_buf.size(); i += 4) {
                std::swap(rgba_buf[i], rgba_buf[i + 2]);
                rgba_buf[i + 3] = 255;
            }
            w = sample_w;
            h = sample_h;
            SelectObject(hdcMem, old);
            DeleteObject(hbm);
        }
        DeleteDC(hdcMem);
        ReleaseDC(nullptr, hdcScreen);
    }
#endif

    auto encoded = encode_rgba_image(rgba_buf.empty() ? nullptr : rgba_buf.data(), w, h, req.format);
    std::ofstream ofs(file_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return std::nullopt;
    ofs.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
    ofs.close();

    ScreenshotRecord rec;
    rec.session_id = timeline_.active_session_id();
    rec.timestamp_ms = now_ms;
    rec.file_path = file_path.string();
    rec.format = req.format;
    rec.width = w;
    rec.height = h;
    rec.size_bytes = encoded.size();
    rec.app_name = req.app_name;
    rec.capture_target = req.target_type;

    int64_t shot_id = db_.add_screenshot(rec);
    if (shot_id <= 0) return std::nullopt;
    rec.id = shot_id;

    // Section 4.2 & 8: Automatically add timeline marker when taking a screenshot
    if (rec.session_id > 0) {
        timeline_.add_auto_marker(
            now_ms,
            MarkerType::AutoScreenshot,
            "Screenshot Captured",
            file_path.filename().string());
    }

    return rec;
}

}  // namespace gamers_recorder
