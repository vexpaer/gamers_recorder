#include "gamers_recorder/ui/main_window.hpp"

#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace gamers_recorder {

MainWindow::MainWindow(
    ConfigManager& config_mgr,
    MediaDatabase& db,
    RingBufferManager& ring_buffer,
    TimelineController& timeline,
    ClipEditor& clip_editor,
    ShareManager& share_mgr)
    : config_mgr_(config_mgr),
      db_(db),
      ring_buffer_(ring_buffer),
      timeline_(timeline),
      clip_editor_(clip_editor),
      share_mgr_(share_mgr) {}

MainWindow::~MainWindow() {
    destroy();
}

bool MainWindow::create(bool start_minimized_to_tray) {
#ifdef _WIN32
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "GamersRecorderMainWindowClass";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExA(&wc);

    HWND hwnd = CreateWindowExA(
        0,
        wc.lpszClassName,
        "gamers_recorder - Global Instant Replay & Clip Studio",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1200,
        760,
        nullptr,
        nullptr,
        wc.hInstance,
        nullptr);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        if (!start_minimized_to_tray) {
            ShowWindow(hwnd, SW_SHOW);
            UpdateWindow(hwnd);
            visible_ = true;
            render();
        }
    }
#else
    visible_ = !start_minimized_to_tray;
#endif
    return true;
}

void MainWindow::destroy() {
#ifdef _WIN32
    if (hwnd_ != 0) {
        DestroyWindow(reinterpret_cast<HWND>(hwnd_));
        hwnd_ = 0;
    }
#endif
    visible_ = false;
}

bool MainWindow::handle_close_request() {
    if (config_mgr_.get_config().minimize_to_tray_on_close) {
        hide_to_tray();
        return true;  // Intercepted: remain resident in system tray
    }
    destroy();
    return false;
}

void MainWindow::show_and_Switch_tab(MainViewTab tab) {
    active_tab_ = tab;
    visible_ = true;
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_RESTORE);
        SetForegroundWindow(reinterpret_cast<HWND>(hwnd_));
    }
#endif
    render();
}

void MainWindow::hide_to_tray() {
    visible_ = false;
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_HIDE);
    }
#endif
}

void MainWindow::render() {
#ifdef _WIN32
    if (hwnd_ == 0 || !visible_) return;
    HWND hwnd = reinterpret_cast<HWND>(hwnd_);
    HDC hdc = GetDC(hwnd);
    if (!hdc) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(15, 23, 42));
    FillRect(hdc, &rc, bg);
    DeleteObject(bg);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(248, 250, 252));

    const char* nav = "[1. Library (Recordings / Clips / Screenshots)]   [2. Clip Editor & Timeline]   [3. Settings]";
    TextOutA(hdc, 24, 20, nav, static_cast<int>(std::strlen(nav)));

    auto sessions = db_.query_sessions();
    auto clips = db_.query_clips();
    auto shots = db_.query_screenshots();
    auto disk = ring_buffer_.get_disk_usage_stats();

    char summary[512];
    if (active_tab_ == MainViewTab::Library) {
        std::snprintf(
            summary,
            sizeof(summary),
            "Library View | Sessions: %zu | Saved Clips: %zu | Screenshots: %zu | Ring Buffer Used: %llu MB",
            sessions.size(),
            clips.size(),
            shots.size(),
            static_cast<unsigned long long>(disk.unprotected_background_bytes / (1024 * 1024)));
    } else if (active_tab_ == MainViewTab::ClipEditor) {
        auto snap = timeline_.get_snapshot();
        std::snprintf(
            summary,
            sizeof(summary),
            "Clip Editor View | Playhead: %lld ms | Draft Clip: [%lld ms - %lld ms] | Events: %zu",
            static_cast<long long>(snap.playhead_ms),
            static_cast<long long>(clip_editor_.draft_start_ms()),
            static_cast<long long>(clip_editor_.draft_end_ms()),
            snap.markers.size());
    } else {
        auto cfg = config_mgr_.get_config();
        std::snprintf(
            summary,
            sizeof(summary),
            "Settings View | Mode: %s | Video: %s %u FPS (%s) | Buffer: %u min / %llu GB | LAN Share Port: %u",
            to_string(cfg.recording_mode).c_str(),
            to_string(cfg.resolution).c_str(),
            static_cast<unsigned>(cfg.frame_rate),
            to_string(cfg.video_codec).c_str(),
            cfg.buffer_duration_sec / 60,
            static_cast<unsigned long long>(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)),
            static_cast<unsigned>(share_mgr_.lan_port()));
    }
    TextOutA(hdc, 24, 64, summary, static_cast<int>(std::strlen(summary)));
    ReleaseDC(hwnd, hdc);
#endif
}

}  // namespace gamers_recorder
