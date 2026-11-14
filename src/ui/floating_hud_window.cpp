#include "gamers_recorder/ui/floating_hud_window.hpp"
#include "gamers_recorder/capture/video_capture.hpp"

#include <algorithm>
#include <cstdio>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#endif

namespace gamers_recorder {

#ifdef _WIN32
namespace {

std::wstring format_mm_ss_w(int64_t ms) {
    int64_t total_sec = std::max<int64_t>(0, ms / 1000);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%02lld:%02lld", static_cast<long long>(total_sec / 60), static_cast<long long>(total_sec % 60));
    return buf;
}

void fill_rect_solid(HDC hdc, int x, int y, int w, int h, COLORREF color) {
    RECT rc{x, y, x + w, y + h};
    HBRUSH br = CreateSolidBrush(color);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

void draw_rounded_box(HDC hdc, int x, int y, int w, int h, int radius, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ old_br = SelectObject(hdc, br);
    HGDIOBJ old_pen = SelectObject(hdc, pen);
    RoundRect(hdc, x, y, x + w, y + h, radius, radius);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    DeleteObject(pen);
}

void draw_white_projector_badge(HDC hdc, int x, int y, int size) {
    draw_rounded_box(hdc, x, y, size, size, size / 3, RGB(255, 255, 255), RGB(224, 228, 236));
    HFONT f = CreateFontW(-(size * 68 / 100), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Emoji");
    HGDIOBJ old = SelectObject(hdc, f);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(24, 24, 27));
    RECT rc{x, y, x + size, y + size};
    DrawTextW(hdc, L"📽️", -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, old);
    DeleteObject(f);
}

LRESULT CALLBACK BackdropWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<FloatingHudWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (self && hdc) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                self->on_paint_backdrop_hdc(
                    hdc,
                    std::max<int32_t>(1, static_cast<int32_t>(rc.right - rc.left)),
                    std::max<int32_t>(1, static_cast<int32_t>(rc.bottom - rc.top)));
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            if (self) {
                self->hide();
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (self && self->on_key_down(static_cast<uint32_t>(wParam))) {
                return 0;
            }
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

LRESULT CALLBACK RecBadgeWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<FloatingHudWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (self && hdc) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                int w = std::max<int>(1, rc.right - rc.left);
                int h = std::max<int>(1, rc.bottom - rc.top);
                HDC memDC = CreateCompatibleDC(hdc);
                HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
                self->on_paint_rec_badge_hdc(memDC, w, h);
                BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                SelectObject(memDC, oldBmp);
                DeleteObject(memBmp);
                DeleteDC(memDC);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

LRESULT CALLBACK FloatingHudWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<FloatingHudWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (self && hdc) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                int w = std::max<int>(1, rc.right - rc.left);
                int h = std::max<int>(1, rc.bottom - rc.top);
                HDC memDC = CreateCompatibleDC(hdc);
                HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ oldBmp = SelectObject(memDC, memBmp);
                self->on_paint_hdc(memDC, w, h);
                BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                SelectObject(memDC, oldBmp);
                DeleteObject(memBmp);
                DeleteDC(memDC);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR: {
            if (self && LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                int32_t kind = self->cursor_type_at(pt.x, pt.y);
                if (kind == 1) {
                    SetCursor(LoadCursorA(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                if (kind == 2) {
                    SetCursor(LoadCursorA(nullptr, IDC_SIZEALL));
                    return TRUE;
                }
                SetCursor(LoadCursorA(nullptr, IDC_ARROW));
                return TRUE;
            }
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            if (self && self->on_mouse_down(x, y)) {
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (self) {
                self->on_mouse_move(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), (wParam & MK_LBUTTON) != 0);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            ReleaseCapture();
            if (self) {
                self->on_mouse_up();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (self) {
                POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                int32_t delta = GET_WHEEL_DELTA_WPARAM(wParam);
                bool ctrl = (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) != 0;
                if (self->on_mouse_wheel(pt.x, pt.y, delta, ctrl)) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_KEYDOWN: {
            if (self && self->on_key_down(static_cast<uint32_t>(wParam))) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

void compute_overlay_window_geometry(int32_t& out_x, int32_t& out_y, int32_t& out_w, int32_t& out_h) {
    int scr_w = 1920;
    int scr_h = 1080;
#ifdef _WIN32
    scr_w = std::max<int32_t>(800, GetSystemMetrics(SM_CXSCREEN));
    scr_h = std::max<int32_t>(600, GetSystemMetrics(SM_CYSCREEN));
#endif
    out_w = std::min<int32_t>(1080, scr_w - 80);
    out_h = std::min<int32_t>(680, scr_h - 80);
    out_x = (scr_w - out_w) / 2;
    out_y = (scr_h - out_h) / 2;
}

}  // namespace
#endif

FloatingHudWindow::FloatingHudWindow(ConfigManager& config_mgr, TimelineController& timeline, ClipEditor& clip_editor)
    : config_mgr_(config_mgr), timeline_(timeline), clip_editor_(clip_editor) {}

FloatingHudWindow::~FloatingHudWindow() {
    destroy();
}

void FloatingHudWindow::rebuild_button_layout(int32_t width, int32_t height) {
    buttons_.clear();

    // Clean Top-Right Close Button (✕ only)
    buttons_.push_back({width - 54, 14, 34, 30, HudButtonAction::HideHud, L"✕", false, false});

    // Video Stage + Interactive Timeline Layout
    int32_t stage_top = 58;
    int32_t bottom_controls_h = 128;
    int32_t stage_h = std::max<int32_t>(180, height - stage_top - bottom_controls_h - 14);
    int32_t max_stage_w = width - 48;
    int32_t ideal_w = (stage_h * 16) / 9;
    int32_t stage_w = std::min<int32_t>(max_stage_w, ideal_w);
    int32_t stage_x = (width - stage_w) / 2;
    video_stage_rect_ = ScreenRect{stage_x, stage_top, stage_w, stage_h};

    int32_t tl_y = stage_top + stage_h + 14;
    timeline_bar_rect_ = ScreenRect{24, tl_y, width - 48, 46};

    // Icon-first Steam Overlay Transport & Quick Actions
    int32_t row_y = tl_y + 60;
    int32_t lx = 24;
    buttons_.push_back({lx, row_y, 38, 34, HudButtonAction::PrevEvent, L"⏮", false, false}); lx += 44;
    buttons_.push_back({lx, row_y, 38, 34, HudButtonAction::Rewind5s, L"⏪", false, false}); lx += 44;
    buttons_.push_back({lx, row_y, 46, 34, HudButtonAction::PlayPauseTimeline, timeline_.is_playing() ? L"⏸" : L"▶", true, false}); lx += 52;
    buttons_.push_back({lx, row_y, 38, 34, HudButtonAction::FastForward5s, L"⏩", false, false}); lx += 44;
    buttons_.push_back({lx, row_y, 38, 34, HudButtonAction::NextEvent, L"⏭", false, false});

    // Right-aligned concise icon actions
    int32_t rx = width - 24;
    auto push_right = [&](int32_t w, HudButtonAction act, const std::wstring& lbl, bool primary = false, bool danger = false) {
        rx -= w;
        buttons_.push_back({rx, row_y, w, 34, act, lbl, primary, danger});
        rx -= 8;
    };
    push_right(68, HudButtonAction::SaveClipDraft, L"✓ 保存", true, false);
    push_right(36, HudButtonAction::SetClipEnd, L"]");
    push_right(36, HudButtonAction::SetClipStart, L"[");
    push_right(38, HudButtonAction::BeginClipDraft, L"✂");
    push_right(62, HudButtonAction::SaveRecentClip, L"⚡30s", true, false);
    push_right(38, HudButtonAction::AddMarker, L"🔖");
    push_right(38, HudButtonAction::TakeScreenshot, L"📷");
    push_right(42, HudButtonAction::ToggleManualRecording,
               state_ == RecordingState::ManualRecording ? L"⏹" : L"●",
               false,
               state_ == RecordingState::ManualRecording);
}

bool FloatingHudWindow::create() {
    auto cfg = config_mgr_.get_config();
    excluded_from_capture_ = cfg.hud.exclude_from_capture;

    int32_t x = 0, y = 0, width = 1080, height = 680;
#ifdef _WIN32
    compute_overlay_window_geometry(x, y, width, height);
#endif
    rebuild_button_layout(width, height);

#ifdef _WIN32
    HINSTANCE hInst = GetModuleHandleA(nullptr);

    // 1. Register & Create Fullscreen Dimmed Backdrop Window
    WNDCLASSEXA wc_bg{};
    wc_bg.cbSize = sizeof(wc_bg);
    wc_bg.lpfnWndProc = BackdropWndProc;
    wc_bg.hInstance = hInst;
    wc_bg.lpszClassName = "GamersRecorderDimBackdropClass";
    wc_bg.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    RegisterClassExA(&wc_bg);

    int scr_w = std::max<int>(800, GetSystemMetrics(SM_CXSCREEN));
    int scr_h = std::max<int>(600, GetSystemMetrics(SM_CYSCREEN));
    HWND bg_hwnd = CreateWindowExA(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc_bg.lpszClassName,
        "Gamers Recorder Overlay Backdrop",
        WS_POPUP,
        0, 0, scr_w, scr_h,
        nullptr, nullptr, hInst, this);
    if (bg_hwnd) {
        backdrop_hwnd_ = reinterpret_cast<uint64_t>(bg_hwnd);
        BYTE bg_alpha = static_cast<BYTE>(std::clamp(cfg.hud.backdrop_dim_opacity, 0.15f, 0.92f) * 255.0f);
        SetLayeredWindowAttributes(bg_hwnd, 0, bg_alpha, LWA_ALPHA);
        if (cfg.hud.exclude_from_capture) {
            VideoCaptureEngine::exclude_window_from_capture(backdrop_hwnd_, true);
        }
    }

    // 2. Register & Create Overlay Window
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = FloatingHudWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = "GamersRecorderFloatingHudClass";
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    RegisterClassExA(&wc);

    HWND hwnd = CreateWindowExA(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName,
        "Gamers Recorder Overlay",
        WS_POPUP,
        x, y, width, height,
        nullptr, nullptr, hInst, this);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        BYTE alpha = static_cast<BYTE>(std::clamp(cfg.hud.opacity, 0.2f, 1.0f) * 255.0f);
        SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
        HRGN rgn = CreateRoundRectRgn(0, 0, width, height, 20, 20);
        SetWindowRgn(hwnd, rgn, TRUE);
        if (cfg.hud.exclude_from_capture) {
            VideoCaptureEngine::exclude_window_from_capture(hwnd_, true);
            excluded_from_capture_ = true;
        }
    }

    // 3. Register & Create Top-Right Click-Through Corner REC Pill
    WNDCLASSEXA wc_badge{};
    wc_badge.cbSize = sizeof(wc_badge);
    wc_badge.lpfnWndProc = RecBadgeWndProc;
    wc_badge.hInstance = hInst;
    wc_badge.lpszClassName = "GamersRecorderCornerRecBadgeClass";
    RegisterClassExA(&wc_badge);

    int badge_w = 148;
    int badge_h = 34;
    HWND badge_hwnd = CreateWindowExA(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        wc_badge.lpszClassName,
        "REC Status",
        WS_POPUP,
        scr_w - badge_w - 22, 20, badge_w, badge_h,
        nullptr, nullptr, hInst, this);
    if (badge_hwnd) {
        rec_badge_hwnd_ = reinterpret_cast<uint64_t>(badge_hwnd);
        SetLayeredWindowAttributes(badge_hwnd, 0, 232, LWA_ALPHA);
        HRGN rgn = CreateRoundRectRgn(0, 0, badge_w, badge_h, 34, 34);
        SetWindowRgn(badge_hwnd, rgn, TRUE);
        VideoCaptureEngine::exclude_window_from_capture(rec_badge_hwnd_, true);
    }
#endif
    return true;
}

void FloatingHudWindow::destroy() {
#ifdef _WIN32
    if (rec_badge_hwnd_ != 0) {
        DestroyWindow(reinterpret_cast<HWND>(rec_badge_hwnd_));
        rec_badge_hwnd_ = 0;
    }
    if (hwnd_ != 0) {
        DestroyWindow(reinterpret_cast<HWND>(hwnd_));
        hwnd_ = 0;
    }
    if (backdrop_hwnd_ != 0) {
        DestroyWindow(reinterpret_cast<HWND>(backdrop_hwnd_));
        backdrop_hwnd_ = 0;
    }
#endif
    visible_ = false;
}

void FloatingHudWindow::show() {
    visible_ = true;
    apply_window_styles();
#ifdef _WIN32
    if (backdrop_hwnd_ != 0) {
        int scr_w = std::max<int>(800, GetSystemMetrics(SM_CXSCREEN));
        int scr_h = std::max<int>(600, GetSystemMetrics(SM_CYSCREEN));
        SetWindowPos(reinterpret_cast<HWND>(backdrop_hwnd_), HWND_TOPMOST, 0, 0, scr_w, scr_h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(reinterpret_cast<HWND>(backdrop_hwnd_), nullptr, FALSE);
    }
    if (hwnd_ != 0) {
        SetWindowPos(reinterpret_cast<HWND>(hwnd_), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
        UpdateWindow(reinterpret_cast<HWND>(hwnd_));
    }
#endif
}

void FloatingHudWindow::hide() {
    visible_ = false;
    drag_mode_ = TimelineDragMode::None;
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_HIDE);
    }
    if (backdrop_hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(backdrop_hwnd_), SW_HIDE);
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

void FloatingHudWindow::set_opacity(float opacity) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.opacity = std::clamp(opacity, 0.2f, 1.0f);
    config_mgr_.update_config(cfg);
    apply_window_styles();
}

float FloatingHudWindow::opacity() const {
    return config_mgr_.get_config().hud.opacity;
}

void FloatingHudWindow::set_exclude_from_capture(bool exclude) {
    excluded_from_capture_ = exclude;
    auto cfg = config_mgr_.get_config();
    cfg.hud.exclude_from_capture = exclude;
    config_mgr_.update_config(cfg);
    if (hwnd_ != 0) {
        VideoCaptureEngine::exclude_window_from_capture(hwnd_, exclude);
    }
    if (backdrop_hwnd_ != 0) {
        VideoCaptureEngine::exclude_window_from_capture(backdrop_hwnd_, exclude);
    }
    if (rec_badge_hwnd_ != 0) {
        VideoCaptureEngine::exclude_window_from_capture(rec_badge_hwnd_, exclude);
    }
}

void FloatingHudWindow::apply_window_styles() {
    auto cfg = config_mgr_.get_config();
    int32_t x = 0, y = 0, width = 1080, height = 680;
#ifdef _WIN32
    compute_overlay_window_geometry(x, y, width, height);
#endif
    rebuild_button_layout(width, height);

#ifdef _WIN32
    if (backdrop_hwnd_ != 0) {
        HWND bhwnd = reinterpret_cast<HWND>(backdrop_hwnd_);
        BYTE bg_alpha = static_cast<BYTE>(std::clamp(cfg.hud.backdrop_dim_opacity, 0.15f, 0.92f) * 255.0f);
        SetLayeredWindowAttributes(bhwnd, 0, bg_alpha, LWA_ALPHA);
        if (visible_) {
            ShowWindow(bhwnd, SW_SHOWNOACTIVATE);
        }
    }

    if (hwnd_ != 0) {
        HWND hwnd = reinterpret_cast<HWND>(hwnd_);
        LONG_PTR ex = GetWindowLongPtrA(hwnd, GWL_EXSTYLE);
        ex &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrA(hwnd, GWL_EXSTYLE, ex);

        BYTE alpha = static_cast<BYTE>(std::clamp(cfg.hud.opacity, 0.2f, 1.0f) * 255.0f);
        SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
        HRGN rgn = CreateRoundRectRgn(0, 0, width, height, 20, 20);
        SetWindowRgn(hwnd, rgn, TRUE);
        if (visible_) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
#endif
    refresh_rec_badge_visibility();
}

void FloatingHudWindow::refresh_rec_badge_visibility() {
#ifdef _WIN32
    if (rec_badge_hwnd_ == 0) return;
    HWND badge = reinterpret_cast<HWND>(rec_badge_hwnd_);
    auto cfg = config_mgr_.get_config();
    RecordingState st;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        st = state_;
    }
    bool active = (st == RecordingState::ManualRecording || st == RecordingState::BackgroundRecording || st == RecordingState::Paused);
    if (cfg.hud.show_rec_corner_badge && active) {
        int scr_w = std::max<int>(800, GetSystemMetrics(SM_CXSCREEN));
        SetWindowPos(badge, HWND_TOPMOST, scr_w - 170, 20, 148, 34, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(badge, nullptr, FALSE);
    } else {
        ShowWindow(badge, SW_HIDE);
    }
#endif
}

void FloatingHudWindow::update_recording_metrics(RecordingState state, int64_t session_duration_ms, int64_t buffer_duration_ms) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = state;
        session_duration_ms_ = session_duration_ms;
        buffer_duration_ms_ = buffer_duration_ms;
        ++pulse_tick_;
    }
    refresh_rec_badge_visibility();
    if (visible_) {
        render_frame();
    }
}

void FloatingHudWindow::trigger_button(HudButtonAction action) {
    switch (action) {
        case HudButtonAction::PlayPauseTimeline:
            timeline_.toggle_play_pause();
            break;
        case HudButtonAction::Rewind5s:
            timeline_.rewind(5000);
            break;
        case HudButtonAction::FastForward5s:
            timeline_.fast_forward(5000);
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
            if (clip_editor_.draft_end_ms() <= clip_editor_.draft_start_ms()) {
                clip_editor_.begin_clip_at_playhead();
            }
            clip_editor_.save_draft_clip("高光剪辑", "");
            break;
        case HudButtonAction::HideHud:
            hide();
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
    render_frame();
}

void FloatingHudWindow::set_action_handler(ActionHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    action_handler_ = std::move(handler);
}

void FloatingHudWindow::get_visible_timeline_bounds(
    int64_t& out_vis_min, int64_t& out_vis_max, int64_t& out_total_min, int64_t& out_total_max) const {
    auto snap = timeline_.get_snapshot();
    out_total_min = snap.earliest_playable_ms;
    out_total_max = std::max<int64_t>(out_total_min + 2000, snap.latest_live_ms);
    int64_t total_span = std::max<int64_t>(2000, out_total_max - out_total_min);
    double zoom = std::clamp(timeline_zoom_, 1.0, 20.0);
    double max_start_norm = std::max(0.0, 1.0 - (1.0 / zoom));
    double start_norm = std::clamp(timeline_view_start_norm_, 0.0, max_start_norm);
    int64_t vis_span = std::max<int64_t>(1000, static_cast<int64_t>(static_cast<double>(total_span) / zoom));
    out_vis_min = out_total_min + static_cast<int64_t>(start_norm * static_cast<double>(total_span));
    out_vis_max = std::min(out_total_max, out_vis_min + vis_span);
    if (out_vis_max <= out_vis_min) {
        out_vis_max = out_vis_min + 1000;
    }
}

int64_t FloatingHudWindow::time_from_x(int32_t x) const {
    int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
    get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
    int64_t span = std::max<int64_t>(1, vis_max - vis_min);
    double ratio = std::clamp(
        static_cast<double>(x - timeline_bar_rect_.x) / static_cast<double>(std::max<int32_t>(1, timeline_bar_rect_.width)),
        0.0, 1.0);
    return vis_min + static_cast<int64_t>(ratio * static_cast<double>(span));
}

int32_t FloatingHudWindow::x_from_time(int64_t t_ms) const {
    int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
    get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
    int64_t span = std::max<int64_t>(1, vis_max - vis_min);
    double ratio = static_cast<double>(t_ms - vis_min) / static_cast<double>(span);
    return timeline_bar_rect_.x + static_cast<int32_t>(ratio * static_cast<double>(timeline_bar_rect_.width));
}

int32_t FloatingHudWindow::cursor_type_at(int32_t x, int32_t y) const {
    if (x < timeline_bar_rect_.x || x > timeline_bar_rect_.x + timeline_bar_rect_.width ||
        y < timeline_bar_rect_.y || y > timeline_bar_rect_.y + timeline_bar_rect_.height) {
        return 0;
    }
    int64_t cs = clip_editor_.draft_start_ms();
    int64_t ce = clip_editor_.draft_end_ms();
    if (ce > cs) {
        int32_t x1 = x_from_time(cs);
        int32_t x2 = x_from_time(ce);
        if (std::abs(x - x1) <= 7 || std::abs(x - x2) <= 7) return 1;
        if (x > x1 + 7 && x < x2 - 7) return 2;
    }
    return 0;
}

bool FloatingHudWindow::on_mouse_down(int32_t x, int32_t y) {
    for (const auto& btn : buttons_) {
        if (x >= btn.x && x <= btn.x + btn.w && y >= btn.y && y <= btn.y + btn.h) {
            trigger_button(btn.action);
            return true;
        }
    }

    if (x >= timeline_bar_rect_.x && x <= timeline_bar_rect_.x + timeline_bar_rect_.width &&
        y >= timeline_bar_rect_.y && y <= timeline_bar_rect_.y + timeline_bar_rect_.height) {
        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs) {
            int32_t x1 = x_from_time(cs);
            int32_t x2 = x_from_time(ce);
            if (std::abs(x - x1) <= 7) {
                drag_mode_ = TimelineDragMode::ResizeClipStart;
                drag_orig_clip_start_ms_ = cs;
                drag_orig_clip_end_ms_ = ce;
                return true;
            }
            if (std::abs(x - x2) <= 7) {
                drag_mode_ = TimelineDragMode::ResizeClipEnd;
                drag_orig_clip_start_ms_ = cs;
                drag_orig_clip_end_ms_ = ce;
                return true;
            }
            if (x > x1 + 7 && x < x2 - 7) {
                drag_mode_ = TimelineDragMode::MoveClipBar;
                drag_anchor_time_ms_ = time_from_x(x);
                drag_orig_clip_start_ms_ = cs;
                drag_orig_clip_end_ms_ = ce;
                return true;
            }
        }
        drag_mode_ = TimelineDragMode::ScrubPlayhead;
        timeline_.seek(time_from_x(x));
        return true;
    }

    if (x >= video_stage_rect_.x && x <= video_stage_rect_.x + video_stage_rect_.width &&
        y >= video_stage_rect_.y && y <= video_stage_rect_.y + video_stage_rect_.height) {
        timeline_.toggle_play_pause();
        return true;
    }
    return false;
}

void FloatingHudWindow::on_mouse_move(int32_t x, int32_t y, bool left_button_held) {
    hover_x_ = x;
    hover_y_ = y;
    if (!left_button_held || drag_mode_ == TimelineDragMode::None) {
        return;
    }

    int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
    get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
    int64_t t = time_from_x(x);

    switch (drag_mode_) {
        case TimelineDragMode::ScrubPlayhead:
            timeline_.seek(t);
            break;
        case TimelineDragMode::ResizeClipStart: {
            int64_t clamped_s = std::clamp<int64_t>(t, tot_min, drag_orig_clip_end_ms_ - 500);
            clip_editor_.set_clip_start(clamped_s);
            timeline_.seek(clamped_s);
            break;
        }
        case TimelineDragMode::ResizeClipEnd: {
            int64_t clamped_e = std::clamp<int64_t>(t, drag_orig_clip_start_ms_ + 500, tot_max);
            clip_editor_.set_clip_end(clamped_e);
            timeline_.seek(clamped_e);
            break;
        }
        case TimelineDragMode::MoveClipBar: {
            int64_t dur = std::max<int64_t>(500, drag_orig_clip_end_ms_ - drag_orig_clip_start_ms_);
            int64_t delta = t - drag_anchor_time_ms_;
            int64_t ns = std::clamp<int64_t>(drag_orig_clip_start_ms_ + delta, tot_min, std::max(tot_min, tot_max - dur));
            clip_editor_.set_clip_start(ns);
            clip_editor_.set_clip_end(ns + dur);
            timeline_.seek(ns);
            break;
        }
        default:
            break;
    }
}

void FloatingHudWindow::on_mouse_up() {
    drag_mode_ = TimelineDragMode::None;
}

bool FloatingHudWindow::on_mouse_wheel(int32_t x, int32_t y, int32_t delta, bool ctrl_held) {
    (void)y;
    if (ctrl_held) {
        double old_zoom = timeline_zoom_;
        double factor = (delta > 0) ? 1.25 : 0.8;
        timeline_zoom_ = std::clamp(timeline_zoom_ * factor, 1.0, 20.0);
        if (timeline_zoom_ <= 1.01) {
            timeline_zoom_ = 1.0;
            timeline_view_start_norm_ = 0.0;
        } else {
            double cursor_ratio = std::clamp(
                static_cast<double>(x - timeline_bar_rect_.x) / static_cast<double>(std::max<int32_t>(1, timeline_bar_rect_.width)),
                0.0, 1.0);
            double anchor_norm = timeline_view_start_norm_ + cursor_ratio / old_zoom;
            double max_start = std::max(0.0, 1.0 - 1.0 / timeline_zoom_);
            timeline_view_start_norm_ = std::clamp(anchor_norm - cursor_ratio / timeline_zoom_, 0.0, max_start);
        }
        return true;
    }
    if (timeline_zoom_ > 1.01) {
        double max_start = std::max(0.0, 1.0 - 1.0 / timeline_zoom_);
        double step = (delta > 0 ? -0.08 : 0.08) / timeline_zoom_;
        timeline_view_start_norm_ = std::clamp(timeline_view_start_norm_ + step, 0.0, max_start);
        return true;
    }
    return false;
}

bool FloatingHudWindow::on_key_down(uint32_t vk_code) {
#ifdef _WIN32
    if (vk_code == VK_ESCAPE) {
        hide();
        return true;
    }
    if (vk_code == VK_SPACE) {
        timeline_.toggle_play_pause();
        return true;
    }
#else
    (void)vk_code;
#endif
    return false;
}

void FloatingHudWindow::on_paint_backdrop_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    fill_rect_solid(hdc, 0, 0, width, height, RGB(5, 6, 10));
#else
    (void)hdc_ptr;
    (void)width;
    (void)height;
#endif
}

void FloatingHudWindow::on_paint_rec_badge_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    RecordingState st;
    int64_t sess_ms = 0;
    uint32_t tick = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        st = state_;
        sess_ms = session_duration_ms_;
        tick = pulse_tick_;
    }

    COLORREF bg = RGB(24, 16, 20);
    COLORREF border = RGB(255, 69, 58);
    COLORREF dot_col = RGB(255, 69, 58);
    std::wstring txt = L"REC  " + format_mm_ss_w(sess_ms);

    if (st == RecordingState::BackgroundRecording) {
        bg = RGB(14, 22, 18);
        border = RGB(48, 209, 88);
        dot_col = RGB(48, 209, 88);
        txt = L"后台  " + format_mm_ss_w(sess_ms);
    } else if (st == RecordingState::Paused) {
        bg = RGB(26, 20, 12);
        border = RGB(255, 159, 10);
        dot_col = RGB(255, 159, 10);
        txt = L"暂停  " + format_mm_ss_w(sess_ms);
    }

    draw_rounded_box(hdc, 0, 0, width - 1, height - 1, height, bg, border);
    bool pulse_bright = (tick % 4) < 2;
    COLORREF active_dot = pulse_bright ? dot_col : RGB(120, 40, 40);
    if (st == RecordingState::BackgroundRecording && !pulse_bright) active_dot = RGB(24, 110, 48);
    if (st == RecordingState::Paused) active_dot = dot_col;

    HBRUSH dbr = CreateSolidBrush(active_dot);
    HPEN dpen = CreatePen(PS_SOLID, 1, active_dot);
    HGDIOBJ obr = SelectObject(hdc, dbr);
    HGDIOBJ open = SelectObject(hdc, dpen);
    Ellipse(hdc, 13, 12, 23, 22);
    SelectObject(hdc, obr);
    SelectObject(hdc, open);
    DeleteObject(dbr);
    DeleteObject(dpen);

    HFONT f = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    HGDIOBJ of = SelectObject(hdc, f);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(250, 250, 252));
    RECT rc{30, 0, width - 10, height};
    DrawTextW(hdc, txt.c_str(), -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
    DeleteObject(f);
#else
    (void)hdc_ptr;
    (void)width;
    (void)height;
#endif
}

void FloatingHudWindow::on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    rebuild_button_layout(width, height);

    draw_rounded_box(hdc, 0, 0, width - 1, height - 1, 20, RGB(14, 14, 19), RGB(44, 44, 56));

    HFONT fontTitle = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontUi = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    HGDIOBJ old_font = SelectObject(hdc, fontUi);
    SetBkMode(hdc, TRANSPARENT);

    RecordingState st;
    int64_t sess_ms = 0, buf_ms = 0;
    uint32_t tick = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        st = state_;
        sess_ms = session_duration_ms_;
        buf_ms = buffer_duration_ms_;
        tick = pulse_tick_;
    }

    COLORREF dot_color = RGB(134, 134, 139);
    COLORREF badge_fill = RGB(24, 24, 32);
    COLORREF badge_border = RGB(48, 48, 60);
    std::wstring state_label = L"未录制";
    if (st == RecordingState::ManualRecording) {
        dot_color = (tick % 2 == 0) ? RGB(255, 59, 48) : RGB(200, 40, 32);
        badge_fill = RGB(56, 18, 22);
        badge_border = RGB(255, 69, 58);
        state_label = L"REC";
    } else if (st == RecordingState::BackgroundRecording) {
        dot_color = (tick % 2 == 0) ? RGB(48, 209, 88) : RGB(32, 160, 64);
        badge_fill = RGB(16, 44, 26);
        badge_border = RGB(48, 209, 88);
        state_label = L"后台录制";
    } else if (st == RecordingState::Paused) {
        dot_color = RGB(255, 159, 10);
        badge_fill = RGB(52, 34, 12);
        badge_border = RGB(255, 159, 10);
        state_label = L"已暂停";
    }

    // White-background 📽️ logo badge
    draw_white_projector_badge(hdc, 20, 14, 30);
    SelectObject(hdc, fontTitle);
    SetTextColor(hdc, RGB(245, 245, 247));
    RECT trc{60, 14, 210, 44};
    DrawTextW(hdc, L"Gamers Recorder", -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // High-contrast REC Status Pill
    draw_rounded_box(hdc, 218, 14, 204, 30, 15, badge_fill, badge_border);
    HBRUSH dbr = CreateSolidBrush(dot_color);
    HPEN dpen = CreatePen(PS_SOLID, 1, dot_color);
    SelectObject(hdc, dbr);
    SelectObject(hdc, dpen);
    Ellipse(hdc, 230, 24, 240, 34);
    DeleteObject(dbr);
    DeleteObject(dpen);

    wchar_t status_buf[128];
    std::swprintf(status_buf, 128, L"%ls  %ls  ·  %llds",
                  state_label.c_str(), format_mm_ss_w(sess_ms).c_str(), static_cast<long long>(buf_ms / 1000));
    SelectObject(hdc, fontUi);
    SetTextColor(hdc, RGB(245, 245, 247));
    RECT src{248, 14, 416, 44};
    DrawTextW(hdc, status_buf, -1, &src, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (timeline_zoom_ > 1.01) {
        wchar_t zbuf[32];
        std::swprintf(zbuf, 32, L"🔍 %.1fx", timeline_zoom_);
        draw_rounded_box(hdc, width - 140, 14, 76, 30, 15, RGB(24, 36, 56), RGB(10, 132, 255));
        SetTextColor(hdc, RGB(140, 200, 255));
        RECT zrc{width - 140, 14, width - 64, 44};
        DrawTextW(hdc, zbuf, -1, &zrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Centered 16:9 Live / Replay Video Stage
    draw_rounded_box(hdc, video_stage_rect_.x - 2, video_stage_rect_.y - 2,
                     video_stage_rect_.width + 4, video_stage_rect_.height + 4, 12, RGB(6, 6, 9), RGB(44, 44, 58));
    HDC hdcScreen = GetDC(nullptr);
    if (hdcScreen) {
        int scr_w = GetSystemMetrics(SM_CXSCREEN);
        int scr_h = GetSystemMetrics(SM_CYSCREEN);
        SetStretchBltMode(hdc, HALFTONE);
        StretchBlt(hdc, video_stage_rect_.x, video_stage_rect_.y, video_stage_rect_.width, video_stage_rect_.height,
                   hdcScreen, 0, 0, scr_w, scr_h, SRCCOPY);
        ReleaseDC(nullptr, hdcScreen);
    }

    // Video Stage Bottom-Right Timecode Pill
    auto snap = timeline_.get_snapshot();
    wchar_t tc_buf[64];
    std::swprintf(tc_buf, 64, L"%ls  ·  %.1fx", format_mm_ss_w(snap.playhead_ms).c_str(), snap.playback_rate);
    draw_rounded_box(hdc, video_stage_rect_.x + video_stage_rect_.width - 122,
                     video_stage_rect_.y + video_stage_rect_.height - 38, 110, 26, 13, RGB(14, 14, 20), RGB(52, 52, 66));
    SetTextColor(hdc, RGB(230, 230, 236));
    RECT tcrc{video_stage_rect_.x + video_stage_rect_.width - 122, video_stage_rect_.y + video_stage_rect_.height - 38,
              video_stage_rect_.x + video_stage_rect_.width - 12, video_stage_rect_.y + video_stage_rect_.height - 12};
    DrawTextW(hdc, tc_buf, -1, &tcrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Draw interactive zoomable Steam timeline scrubber
    draw_rounded_box(hdc, timeline_bar_rect_.x, timeline_bar_rect_.y,
                     timeline_bar_rect_.width, timeline_bar_rect_.height, 12, RGB(20, 20, 28), RGB(44, 44, 58));
    draw_rounded_box(hdc, timeline_bar_rect_.x + 8, timeline_bar_rect_.y + 15,
                     timeline_bar_rect_.width - 16, timeline_bar_rect_.height - 30, 6, RGB(24, 44, 78), RGB(38, 66, 114));

    int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
    get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
    int64_t vis_span = std::max<int64_t>(1, vis_max - vis_min);

    // Interactive Yellow Clip Selection Bar with Draggable Left & Right Handles
    int64_t cs = clip_editor_.draft_start_ms();
    int64_t ce = clip_editor_.draft_end_ms();
    if (ce > cs && ce >= vis_min && cs <= vis_max) {
        int32_t x1 = std::clamp<int32_t>(x_from_time(cs), timeline_bar_rect_.x + 4, timeline_bar_rect_.x + timeline_bar_rect_.width - 12);
        int32_t x2 = std::clamp<int32_t>(x_from_time(ce), timeline_bar_rect_.x + 12, timeline_bar_rect_.x + timeline_bar_rect_.width - 4);
        if (x2 > x1 + 6) {
            draw_rounded_box(hdc, x1, timeline_bar_rect_.y + 6, x2 - x1, timeline_bar_rect_.height - 12, 8,
                             RGB(122, 92, 14), RGB(255, 214, 10));
            // Crisp Yellow Left & Right Trim Handles
            draw_rounded_box(hdc, x1 - 3, timeline_bar_rect_.y + 4, 8, timeline_bar_rect_.height - 8, 4,
                             RGB(255, 214, 10), RGB(255, 232, 102));
            draw_rounded_box(hdc, x2 - 5, timeline_bar_rect_.y + 4, 8, timeline_bar_rect_.height - 8, 4,
                             RGB(255, 214, 10), RGB(255, 232, 102));
            if (x2 - x1 > 64) {
                wchar_t dbuf[32];
                std::swprintf(dbuf, 32, L"%.1fs", static_cast<double>(ce - cs) / 1000.0);
                SetTextColor(hdc, RGB(255, 240, 160));
                RECT drc{x1 + 6, timeline_bar_rect_.y + 6, x2 - 6, timeline_bar_rect_.y + timeline_bar_rect_.height - 6};
                DrawTextW(hdc, dbuf, -1, &drc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
    }

    for (const auto& m : snap.markers) {
        if (m.timestamp_ms < vis_min || m.timestamp_ms > vis_max) continue;
        int32_t mx = x_from_time(m.timestamp_ms);
        if (mx >= timeline_bar_rect_.x + 6 && mx <= timeline_bar_rect_.x + timeline_bar_rect_.width - 6) {
            COLORREF mc = (m.type == MarkerType::AppSdkEvent) ? RGB(255, 159, 10) : RGB(10, 132, 255);
            if (m.type == MarkerType::AutoScreenshot) mc = RGB(191, 90, 242);
            draw_rounded_box(hdc, mx - 3, timeline_bar_rect_.y + 8, 6, timeline_bar_rect_.height - 16, 4, mc, mc);
        }
    }

    if (snap.playhead_ms >= vis_min && snap.playhead_ms <= vis_max) {
        int32_t px = std::clamp<int32_t>(x_from_time(snap.playhead_ms), timeline_bar_rect_.x + 4, timeline_bar_rect_.x + timeline_bar_rect_.width - 6);
        draw_rounded_box(hdc, px - 2, timeline_bar_rect_.y + 2, 4, timeline_bar_rect_.height - 4, 2, RGB(255, 69, 58), RGB(255, 255, 255));
    }

    if (hover_x_ >= timeline_bar_rect_.x && hover_x_ <= timeline_bar_rect_.x + timeline_bar_rect_.width &&
        hover_y_ >= timeline_bar_rect_.y && hover_y_ <= timeline_bar_rect_.y + timeline_bar_rect_.height) {
        double h_ratio = static_cast<double>(hover_x_ - timeline_bar_rect_.x) / static_cast<double>(std::max<int32_t>(1, timeline_bar_rect_.width));
        int64_t h_ms = vis_min + static_cast<int64_t>(h_ratio * static_cast<double>(vis_span));
        int32_t tip_x = std::clamp<int32_t>(hover_x_ - 34, timeline_bar_rect_.x, timeline_bar_rect_.x + timeline_bar_rect_.width - 68);
        draw_rounded_box(hdc, tip_x, timeline_bar_rect_.y - 26, 68, 22, 10, RGB(28, 28, 38), RGB(62, 62, 78));
        SetTextColor(hdc, RGB(245, 245, 247));
        RECT hrc{tip_x, timeline_bar_rect_.y - 26, tip_x + 68, timeline_bar_rect_.y - 4};
        DrawTextW(hdc, format_mm_ss_w(h_ms).c_str(), -1, &hrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Draw action buttons with hover effect
    SelectObject(hdc, fontUi);
    for (const auto& btn : buttons_) {
        bool hovered = (hover_x_ >= btn.x && hover_x_ <= btn.x + btn.w && hover_y_ >= btn.y && hover_y_ <= btn.y + btn.h);
        COLORREF fill = hovered ? RGB(40, 40, 52) : RGB(26, 26, 35);
        COLORREF border = hovered ? RGB(66, 66, 82) : RGB(46, 46, 58);
        COLORREF fg = RGB(245, 245, 247);
        if (btn.primary) {
            fill = hovered ? RGB(38, 150, 255) : RGB(10, 132, 255);
            border = fill;
        } else if (btn.danger) {
            fill = hovered ? RGB(255, 69, 58) : RGB(190, 36, 32);
            border = RGB(255, 90, 82);
        }
        draw_rounded_box(hdc, btn.x, btn.y, btn.w, btn.h, 10, fill, border);
        RECT brc{btn.x, btn.y, btn.x + btn.w, btn.y + btn.h};
        SetTextColor(hdc, fg);
        DrawTextW(hdc, btn.label.c_str(), -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(hdc, old_font);
    DeleteObject(fontTitle);
    DeleteObject(fontUi);
#else
    (void)hdc_ptr;
    (void)width;
    (void)height;
#endif
}

void FloatingHudWindow::render_frame() {
#ifdef _WIN32
    if (hwnd_ == 0 || !visible_) return;
    InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
#endif
}

}  // namespace gamers_recorder
