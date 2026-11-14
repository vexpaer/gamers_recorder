#include "gamers_recorder/ui/floating_hud_window.hpp"
#include "gamers_recorder/capture/video_capture.hpp"

#include <algorithm>
#include <cstdio>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwmapi.h>
#endif

namespace gamers_recorder {

FloatingHudWindow::FloatingHudWindow(ConfigManager& config_mgr, TimelineController& timeline, ClipEditor& clip_editor)
    : config_mgr_(config_mgr), timeline_(timeline), clip_editor_(clip_editor) {}

FloatingHudWindow::~FloatingHudWindow() {
    destroy();
}

bool FloatingHudWindow::create() {
    auto cfg = config_mgr_.get_config();
    excluded_from_capture_ = cfg.hud.exclude_from_capture;

#ifdef _WIN32
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "GamersRecorderFloatingHudClass";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExA(&wc);

    int width = cfg.hud.expanded_mode ? 780 : 460;
    int height = cfg.hud.expanded_mode ? 190 : 56;
    DWORD ex_style = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (cfg.hud.mouse_click_through) {
        ex_style |= WS_EX_TRANSPARENT;
    }

    HWND hwnd = CreateWindowExA(
        ex_style,
        wc.lpszClassName,
        "gamers_recorder HUD",
        WS_POPUP,
        cfg.hud.pos_x,
        cfg.hud.pos_y,
        width,
        height,
        nullptr,
        nullptr,
        wc.hInstance,
        nullptr);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        BYTE alpha = static_cast<BYTE>(std::clamp(cfg.hud.opacity, 0.2f, 1.0f) * 255.0f);
        SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);

        // Rounded corners on Windows 11 DWM + HRGN fallback on Windows 10 22H2
        HRGN rgn = CreateRoundRectRgn(0, 0, width, height, cfg.hud.corner_radius_px * 2, cfg.hud.corner_radius_px * 2);
        SetWindowRgn(hwnd, rgn, TRUE);

        // Section 6.4 & 15: Exclude Floating HUD from screen/window capture!
        if (cfg.hud.exclude_from_capture) {
            VideoCaptureEngine::exclude_window_from_capture(hwnd_, true);
            excluded_from_capture_ = true;
        }
    }
#endif
    return true;
}

void FloatingHudWindow::destroy() {
#ifdef _WIN32
    if (hwnd_ != 0) {
        DestroyWindow(reinterpret_cast<HWND>(hwnd_));
        hwnd_ = 0;
    }
#endif
    visible_ = false;
}

void FloatingHudWindow::show() {
    visible_ = true;
#ifdef _WIN32
    if (hwnd_ != 0) {
        // SW_SHOWNOACTIVATE ensures we never steal focus from the active game!
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_SHOWNOACTIVATE);
        render_frame();
    }
#endif
}

void FloatingHudWindow::hide() {
    visible_ = false;
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_HIDE);
    }
#endif
}

void FloatingHudWindow::toggle_visibility() {
    if (visible_) {
        hide();
    } else {
        show();
    }
}

void FloatingHudWindow::set_expanded_mode(bool expanded) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.expanded_mode = expanded;
    config_mgr_.update_config(cfg);
    apply_window_styles();
}

bool FloatingHudWindow::is_expanded_mode() const {
    return config_mgr_.get_config().hud.expanded_mode;
}

void FloatingHudWindow::set_opacity(float opacity) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.opacity = std::clamp(opacity, 0.2f, 1.0f);
    config_mgr_.update_config(cfg);
    apply_window_styles();
}

float FloatingHudWindow::opacity() const {
    return config_mgr_.get_config().hud.opacity;
}

void FloatingHudWindow::set_position(int32_t x, int32_t y) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.pos_x = x;
    cfg.hud.pos_y = y;
    config_mgr_.update_config(cfg);
    config_mgr_.save();
    apply_window_styles();
}

void FloatingHudWindow::set_mouse_click_through(bool enabled) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.mouse_click_through = enabled;
    config_mgr_.update_config(cfg);
    apply_window_styles();
}

bool FloatingHudWindow::is_mouse_click_through() const {
    return config_mgr_.get_config().hud.mouse_click_through;
}

void FloatingHudWindow::apply_window_styles() {
#ifdef _WIN32
    if (hwnd_ == 0) return;
    auto cfg = config_mgr_.get_config();
    HWND hwnd = reinterpret_cast<HWND>(hwnd_);
    int width = cfg.hud.expanded_mode ? 780 : 460;
    int height = cfg.hud.expanded_mode ? 190 : 56;

    LONG_PTR ex = GetWindowLongPtrA(hwnd, GWL_EXSTYLE);
    if (cfg.hud.mouse_click_through) {
        ex |= WS_EX_TRANSPARENT;
    } else {
        ex &= ~WS_EX_TRANSPARENT;
    }
    SetWindowLongPtrA(hwnd, GWL_EXSTYLE, ex);

    BYTE alpha = static_cast<BYTE>(std::clamp(cfg.hud.opacity, 0.2f, 1.0f) * 255.0f);
    SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
    SetWindowPos(hwnd, HWND_TOPMOST, cfg.hud.pos_x, cfg.hud.pos_y, width, height, SWP_NOACTIVATE);
    HRGN rgn = CreateRoundRectRgn(0, 0, width, height, cfg.hud.corner_radius_px * 2, cfg.hud.corner_radius_px * 2);
    SetWindowRgn(hwnd, rgn, TRUE);
    if (visible_) {
        render_frame();
    }
#endif
}

void FloatingHudWindow::update_recording_metrics(RecordingState state, int64_t session_duration_ms, int64_t buffer_duration_ms) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = state;
        session_duration_ms_ = session_duration_ms;
        buffer_duration_ms_ = buffer_duration_ms;
    }
    if (visible_) {
        render_frame();
    }
}

void FloatingHudWindow::trigger_button(HudButtonAction action) {
    switch (action) {
        case HudButtonAction::ToggleCompactExpanded:
            set_expanded_mode(!is_expanded_mode());
            break;
        case HudButtonAction::PlayPauseTimeline:
            timeline_.toggle_play_pause();
            break;
        case HudButtonAction::PrevEvent:
            timeline_.jump_to_prev_event();
            break;
        case HudButtonAction::NextEvent:
            timeline_.jump_to_next_event();
            break;
        case HudButtonAction::BeginClipDraft:
            clip_editor_.begin_clip_at_playhead();
            break;
        case HudButtonAction::SetClipStart:
            clip_editor_.set_clip_start(timeline_.playhead_ms());
            break;
        case HudButtonAction::SetClipEnd:
            clip_editor_.set_clip_end(timeline_.playhead_ms());
            break;
        case HudButtonAction::SaveClipDraft:
            clip_editor_.save_draft_clip("HUD Clip", "Saved from Floating HUD");
            break;
        default:
            break;
    }
    ActionHandler cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = action_handler_;
    }
    if (cb) {
        cb(action);
    }
}

void FloatingHudWindow::set_action_handler(ActionHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    action_handler_ = std::move(handler);
}

void FloatingHudWindow::render_frame() {
#ifdef _WIN32
    if (hwnd_ == 0 || !visible_) return;
    HWND hwnd = reinterpret_cast<HWND>(hwnd_);
    HDC hdc = GetDC(hwnd);
    if (!hdc) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    HBRUSH bg_brush = CreateSolidBrush(RGB(15, 23, 42));  // Deep slate #0F172A
    FillRect(hdc, &rc, bg_brush);
    DeleteObject(bg_brush);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(248, 250, 252));

    char header_line[256];
    std::snprintf(
        header_line,
        sizeof(header_line),
        "● %s | Session: %llds | Buffer: %llds | [Marker] [Save 30s] [Pause]",
        to_string(state_).c_str(),
        static_cast<long long>(session_duration_ms_ / 1000),
        static_cast<long long>(buffer_duration_ms_ / 1000));
    TextOutA(hdc, 16, 16, header_line, static_cast<int>(std::strlen(header_line)));

    if (is_expanded_mode()) {
        auto snap = timeline_.get_snapshot();
        RECT bar_rc{16, 60, rc.right - 16, 96};
        HBRUSH bar_brush = CreateSolidBrush(RGB(30, 41, 59));
        FillRect(hdc, &bar_rc, bar_brush);
        DeleteObject(bar_brush);

        char timeline_line[256];
        std::snprintf(
            timeline_line,
            sizeof(timeline_line),
            "Timeline Playhead: %lld ms | Events: %zu | Clips: %zu | [< Prev] [Play/Pause] [Next >] [Set Start] [Set End] [Save Clip]",
            static_cast<long long>(snap.playhead_ms),
            snap.markers.size(),
            snap.clips.size());
        TextOutA(hdc, 16, 115, timeline_line, static_cast<int>(std::strlen(timeline_line)));
    }

    ReleaseDC(hwnd, hdc);
#endif
}

}  // namespace gamers_recorder
