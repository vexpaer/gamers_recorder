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
                self->on_paint_backdrop_hdc(hdc, std::max<int>(1, rc.right - rc.left), std::max<int>(1, rc.bottom - rc.top));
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
            if (wParam == VK_ESCAPE && self) {
                self->hide();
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
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lParam);
            int y = GET_Y_LPARAM(lParam);
            if (self && self->on_mouse_down(x, y)) {
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (self && !self->is_full_screen_overlay()) {
                ReleaseCapture();
                SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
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
        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE && self) {
                self->hide();
                return 0;
            }
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_EXITSIZEMOVE: {
            if (self && !self->is_full_screen_overlay()) {
                RECT rc{};
                if (GetWindowRect(hwnd, &rc)) {
                    self->on_window_moved(rc.left, rc.top);
                }
            }
            return 0;
        }
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

void compute_overlay_window_geometry(bool steam_overlay, bool expanded, int32_t cfg_x, int32_t cfg_y,
                                     int32_t& out_x, int32_t& out_y, int32_t& out_w, int32_t& out_h) {
    if (steam_overlay) {
        int scr_w = 1920;
        int scr_h = 1080;
#ifdef _WIN32
        scr_w = std::max(800, GetSystemMetrics(SM_CXSCREEN));
        scr_h = std::max(600, GetSystemMetrics(SM_CYSCREEN));
#endif
        out_w = std::min<int32_t>(1040, scr_w - 80);
        out_h = std::min<int32_t>(660, scr_h - 80);
        out_x = (scr_w - out_w) / 2;
        out_y = (scr_h - out_h) / 2;
    } else {
        out_w = 748;
        out_h = expanded ? 148 : 54;
        out_x = cfg_x;
        out_y = cfg_y;
    }
}

}  // namespace
#endif

FloatingHudWindow::FloatingHudWindow(ConfigManager& config_mgr, TimelineController& timeline, ClipEditor& clip_editor)
    : config_mgr_(config_mgr), timeline_(timeline), clip_editor_(clip_editor) {}

FloatingHudWindow::~FloatingHudWindow() {
    destroy();
}

void FloatingHudWindow::rebuild_button_layout(int32_t width, int32_t height, bool steam_overlay, bool expanded) {
    buttons_.clear();
    if (steam_overlay) {
        // Header row buttons (top-right)
        int32_t hx = width - 296;
        buttons_.push_back({hx, 14, 92, 30, HudButtonAction::ToggleCompactExpanded, L"紧凑胶囊", false, false});
        hx += 98;
        buttons_.push_back({hx, 14, 92, 30, HudButtonAction::OpenClipEditorWindow, L"打开主界面", false, false});
        hx += 98;
        buttons_.push_back({hx, 14, 82, 30, HudButtonAction::HideHud, L"关闭 Esc", false, false});

        // Video stage + Timeline layout
        int32_t stage_top = 60;
        int32_t bottom_controls_h = 128;
        int32_t stage_h = std::max<int32_t>(180, height - stage_top - bottom_controls_h - 14);
        int32_t max_stage_w = width - 48;
        int32_t ideal_w = (stage_h * 16) / 9;
        int32_t stage_w = std::min(max_stage_w, ideal_w);
        int32_t stage_x = (width - stage_w) / 2;
        video_stage_rect_ = ScreenRect{stage_x, stage_top, stage_w, stage_h};

        int32_t tl_y = stage_top + stage_h + 14;
        timeline_bar_rect_ = ScreenRect{24, tl_y, width - 48, 44};

        // Bottom unified Steam-style transport & clip toolbar
        int32_t row_y = tl_y + 58;
        int32_t lx = 24;
        buttons_.push_back({lx, row_y, 72, 34, HudButtonAction::PrevEvent, L"⏮ 事件", false, false}); lx += 78;
        buttons_.push_back({lx, row_y, 62, 34, HudButtonAction::Rewind5s, L"⏪ 5s", false, false}); lx += 68;
        buttons_.push_back({lx, row_y, 82, 34, HudButtonAction::PlayPauseTimeline, timeline_.is_playing() ? L"⏸ 暂停" : L"▶ 播放", true, false}); lx += 88;
        buttons_.push_back({lx, row_y, 62, 34, HudButtonAction::FastForward5s, L"5s ⏩", false, false}); lx += 68;
        buttons_.push_back({lx, row_y, 72, 34, HudButtonAction::NextEvent, L"事件 ⏭", false, false});

        // Right-aligned recording & instant clip actions
        int32_t rx = width - 24;
        auto push_right = [&](int w, HudButtonAction act, const std::wstring& lbl, bool primary = false, bool danger = false) {
            rx -= w;
            buttons_.push_back({rx, row_y, w, 34, act, lbl, primary, danger});
            rx -= 8;
        };
        push_right(86, HudButtonAction::SaveClipDraft, L"保存片段", true, false);
        push_right(70, HudButtonAction::SetClipEnd, L"终点 ]");
        push_right(70, HudButtonAction::SetClipStart, L"[ 起点");
        push_right(76, HudButtonAction::BeginClipDraft, L"新建选区");
        push_right(80, HudButtonAction::SaveRecentClip, L"闪存 30s", true, false);
        push_right(60, HudButtonAction::AddMarker, L"打点");
        push_right(62, HudButtonAction::TakeScreenshot, L"截图");
        push_right(76, HudButtonAction::ToggleManualRecording,
                   state_ == RecordingState::ManualRecording ? L"⏹ 停止" : L"● 录制",
                   false,
                   state_ == RecordingState::ManualRecording);
        return;
    }

    // Compact / Expanded Capsule mode
    int32_t bx = 264;
    int32_t by = 11;
    int32_t bh = 32;
    buttons_.push_back({bx, by, 64, bh, HudButtonAction::AddMarker, L"打点"}); bx += 70;
    buttons_.push_back({bx, by, 82, bh, HudButtonAction::SaveRecentClip, L"闪存 30s", true, false}); bx += 88;
    buttons_.push_back({bx, by, 68, bh, HudButtonAction::TogglePauseResume, state_ == RecordingState::Paused ? L"继续" : L"暂停"}); bx += 74;
    buttons_.push_back({bx, by, 80, bh, HudButtonAction::ToggleCompactExpanded, expanded ? L"大屏模式" : L"展开"}); bx += 86;
    buttons_.push_back({bx, by, 70, bh, HudButtonAction::OpenClipEditorWindow, L"主界面"}); bx += 76;
    buttons_.push_back({bx, by, 32, bh, HudButtonAction::HideHud, L"✕"});

    if (expanded) {
        timeline_bar_rect_ = ScreenRect{18, 56, width - 36, 32};
        int32_t ex = 18;
        int32_t ey = 102;
        int32_t eh = 32;
        buttons_.push_back({ex, ey, 72, eh, HudButtonAction::PrevEvent, L"⏮ 事件"}); ex += 78;
        buttons_.push_back({ex, ey, 76, eh, HudButtonAction::PlayPauseTimeline, L"⏯ 播放", true, false}); ex += 82;
        buttons_.push_back({ex, ey, 72, eh, HudButtonAction::NextEvent, L"事件 ⏭"}); ex += 84;
        buttons_.push_back({ex, ey, 80, eh, HudButtonAction::BeginClipDraft, L"新建选区"}); ex += 86;
        buttons_.push_back({ex, ey, 74, eh, HudButtonAction::SetClipStart, L"[ 起点"}); ex += 80;
        buttons_.push_back({ex, ey, 74, eh, HudButtonAction::SetClipEnd, L"终点 ]"}); ex += 80;
        buttons_.push_back({ex, ey, 88, eh, HudButtonAction::SaveClipDraft, L"保存片段", true, false});
    }
}

bool FloatingHudWindow::create() {
    auto cfg = config_mgr_.get_config();
    excluded_from_capture_ = cfg.hud.exclude_from_capture;

    int32_t x = cfg.hud.pos_x, y = cfg.hud.pos_y, width = 1040, height = 660;
#ifdef _WIN32
    compute_overlay_window_geometry(cfg.hud.full_screen_dim_overlay, cfg.hud.expanded_mode, cfg.hud.pos_x, cfg.hud.pos_y, x, y, width, height);
#else
    if (!cfg.hud.full_screen_dim_overlay) {
        width = 748;
        height = cfg.hud.expanded_mode ? 148 : 54;
    }
#endif
    rebuild_button_layout(width, height, cfg.hud.full_screen_dim_overlay, cfg.hud.expanded_mode);

#ifdef _WIN32
    HINSTANCE hInst = GetModuleHandleA(nullptr);

    // 1. Register & Create Fullscreen Dimmed Backdrop Window
    WNDCLASSEXA wc_bg{};
    wc_bg.cbSize = sizeof(wc_bg);
    wc_bg.lpfnWndProc = BackdropWndProc;
    wc_bg.hInstance = hInst;
    wc_bg.lpszClassName = "GamersRecorderDimBackdropClass";
    wc_bg.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExA(&wc_bg);

    int scr_w = std::max(800, GetSystemMetrics(SM_CXSCREEN));
    int scr_h = std::max(600, GetSystemMetrics(SM_CYSCREEN));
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
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExA(&wc);

    DWORD ex_style = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (cfg.hud.mouse_click_through && !cfg.hud.full_screen_dim_overlay) {
        ex_style |= WS_EX_TRANSPARENT;
    }

    HWND hwnd = CreateWindowExA(
        ex_style,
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
    auto cfg = config_mgr_.get_config();
    if (cfg.hud.full_screen_dim_overlay && backdrop_hwnd_ != 0) {
        int scr_w = std::max(800, GetSystemMetrics(SM_CXSCREEN));
        int scr_h = std::max(600, GetSystemMetrics(SM_CYSCREEN));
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

void FloatingHudWindow::set_expanded_mode(bool expanded) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.expanded_mode = expanded;
    config_mgr_.update_config(cfg);
    apply_window_styles();
}

bool FloatingHudWindow::is_expanded_mode() const {
    return config_mgr_.get_config().hud.expanded_mode;
}

void FloatingHudWindow::set_full_screen_overlay(bool enabled) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.full_screen_dim_overlay = enabled;
    config_mgr_.update_config(cfg);
    config_mgr_.save();
    apply_window_styles();
}

bool FloatingHudWindow::is_full_screen_overlay() const {
    return config_mgr_.get_config().hud.full_screen_dim_overlay;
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

void FloatingHudWindow::on_window_moved(int32_t new_x, int32_t new_y) {
    auto cfg = config_mgr_.get_config();
    cfg.hud.pos_x = new_x;
    cfg.hud.pos_y = new_y;
    config_mgr_.update_config(cfg);
    config_mgr_.save();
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
    int32_t x = cfg.hud.pos_x, y = cfg.hud.pos_y, width = 1040, height = 660;
#ifdef _WIN32
    compute_overlay_window_geometry(cfg.hud.full_screen_dim_overlay, cfg.hud.expanded_mode, cfg.hud.pos_x, cfg.hud.pos_y, x, y, width, height);
#else
    if (!cfg.hud.full_screen_dim_overlay) {
        width = 748;
        height = cfg.hud.expanded_mode ? 148 : 54;
    }
#endif
    rebuild_button_layout(width, height, cfg.hud.full_screen_dim_overlay, cfg.hud.expanded_mode);

#ifdef _WIN32
    if (backdrop_hwnd_ != 0) {
        HWND bhwnd = reinterpret_cast<HWND>(backdrop_hwnd_);
        BYTE bg_alpha = static_cast<BYTE>(std::clamp(cfg.hud.backdrop_dim_opacity, 0.15f, 0.92f) * 255.0f);
        SetLayeredWindowAttributes(bhwnd, 0, bg_alpha, LWA_ALPHA);
        if (visible_) {
            ShowWindow(bhwnd, cfg.hud.full_screen_dim_overlay ? SW_SHOWNOACTIVATE : SW_HIDE);
        }
    }

    if (hwnd_ != 0) {
        HWND hwnd = reinterpret_cast<HWND>(hwnd_);
        LONG_PTR ex = GetWindowLongPtrA(hwnd, GWL_EXSTYLE);
        if (cfg.hud.mouse_click_through && !cfg.hud.full_screen_dim_overlay) {
            ex |= WS_EX_TRANSPARENT;
        } else {
            ex &= ~WS_EX_TRANSPARENT;
        }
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
        int scr_w = std::max(800, GetSystemMetrics(SM_CXSCREEN));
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
        case HudButtonAction::ToggleCompactExpanded:
            set_full_screen_overlay(!is_full_screen_overlay());
            break;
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

void FloatingHudWindow::seek_from_x(int32_t x) {
    auto snap = timeline_.get_snapshot();
    int64_t min_t = snap.earliest_playable_ms;
    int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
    int64_t span = std::max<int64_t>(1, max_t - min_t);
    double ratio = std::clamp(
        static_cast<double>(x - timeline_bar_rect_.x) / static_cast<double>(std::max(1, timeline_bar_rect_.width)),
        0.0,
        1.0);
    timeline_.seek(min_t + static_cast<int64_t>(ratio * span));
}

bool FloatingHudWindow::on_mouse_down(int32_t x, int32_t y) {
    for (const auto& btn : buttons_) {
        if (x >= btn.x && x <= btn.x + btn.w && y >= btn.y && y <= btn.y + btn.h) {
            trigger_button(btn.action);
            return true;
        }
    }
    auto cfg = config_mgr_.get_config();
    if (cfg.hud.full_screen_dim_overlay || cfg.hud.expanded_mode) {
        if (x >= timeline_bar_rect_.x && x <= timeline_bar_rect_.x + timeline_bar_rect_.width &&
            y >= timeline_bar_rect_.y && y <= timeline_bar_rect_.y + timeline_bar_rect_.height) {
            seek_from_x(x);
            scrubbing_ = true;
            return true;
        }
    }
    if (cfg.hud.full_screen_dim_overlay &&
        x >= video_stage_rect_.x && x <= video_stage_rect_.x + video_stage_rect_.width &&
        y >= video_stage_rect_.y && y <= video_stage_rect_.y + video_stage_rect_.height) {
        timeline_.toggle_play_pause();
        return true;
    }
    return false;
}

void FloatingHudWindow::on_mouse_move(int32_t x, int32_t y, bool left_button_held) {
    hover_x_ = x;
    hover_y_ = y;
    if (scrubbing_ && left_button_held) {
        seek_from_x(x);
    }
}

void FloatingHudWindow::on_mouse_up() {
    scrubbing_ = false;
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
    auto cfg = config_mgr_.get_config();
    bool steam_overlay = cfg.hud.full_screen_dim_overlay;
    rebuild_button_layout(width, height, steam_overlay, cfg.hud.expanded_mode);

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
        state_label = L"REC 录制中";
    } else if (st == RecordingState::BackgroundRecording) {
        dot_color = (tick % 2 == 0) ? RGB(48, 209, 88) : RGB(32, 160, 64);
        badge_fill = RGB(16, 44, 26);
        badge_border = RGB(48, 209, 88);
        state_label = L"后台录制中";
    } else if (st == RecordingState::Paused) {
        dot_color = RGB(255, 159, 10);
        badge_fill = RGB(52, 34, 12);
        badge_border = RGB(255, 159, 10);
        state_label = L"已暂停";
    }

    if (steam_overlay) {
        // White-background 📽️ logo badge
        draw_white_projector_badge(hdc, 20, 14, 30);
        SelectObject(hdc, fontTitle);
        SetTextColor(hdc, RGB(245, 245, 247));
        RECT trc{60, 14, 210, 44};
        DrawTextW(hdc, L"Gamers Recorder", -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        // High-contrast REC Status Pill
        draw_rounded_box(hdc, 218, 14, 228, 30, 15, badge_fill, badge_border);
        HBRUSH dbr = CreateSolidBrush(dot_color);
        HPEN dpen = CreatePen(PS_SOLID, 1, dot_color);
        SelectObject(hdc, dbr);
        SelectObject(hdc, dpen);
        Ellipse(hdc, 230, 24, 240, 34);
        DeleteObject(dbr);
        DeleteObject(dpen);

        wchar_t status_buf[128];
        std::swprintf(status_buf, 128, L"%ls  %ls  ·  缓存 %llds",
                      state_label.c_str(), format_mm_ss_w(sess_ms).c_str(), static_cast<long long>(buf_ms / 1000));
        SelectObject(hdc, fontUi);
        SetTextColor(hdc, RGB(245, 245, 247));
        RECT src{248, 14, 438, 44};
        DrawTextW(hdc, status_buf, -1, &src, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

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
    } else {
        // Compact capsule header
        draw_white_projector_badge(hdc, 14, 12, 28);
        draw_rounded_box(hdc, 50, 12, 204, 30, 15, badge_fill, badge_border);
        HBRUSH dbr = CreateSolidBrush(dot_color);
        HPEN dpen = CreatePen(PS_SOLID, 1, dot_color);
        SelectObject(hdc, dbr);
        SelectObject(hdc, dpen);
        Ellipse(hdc, 62, 22, 72, 32);
        DeleteObject(dbr);
        DeleteObject(dpen);

        wchar_t status_buf[128];
        std::swprintf(status_buf, 128, L"%ls %ls · %llds",
                      state_label.c_str(), format_mm_ss_w(sess_ms).c_str(), static_cast<long long>(buf_ms / 1000));
        SetTextColor(hdc, RGB(245, 245, 247));
        RECT src{78, 12, 248, 42};
        DrawTextW(hdc, status_buf, -1, &src, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // Draw interactive timeline scrubber
    if (steam_overlay || cfg.hud.expanded_mode) {
        auto snap = timeline_.get_snapshot();
        draw_rounded_box(hdc, timeline_bar_rect_.x, timeline_bar_rect_.y,
                         timeline_bar_rect_.width, timeline_bar_rect_.height, 12, RGB(20, 20, 28), RGB(44, 44, 58));
        draw_rounded_box(hdc, timeline_bar_rect_.x + 8, timeline_bar_rect_.y + 14,
                         timeline_bar_rect_.width - 16, timeline_bar_rect_.height - 28, 6, RGB(24, 44, 78), RGB(38, 66, 114));

        int64_t min_t = snap.earliest_playable_ms;
        int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
        int64_t span = std::max<int64_t>(1, max_t - min_t);

        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs && ce >= min_t) {
            int x1 = timeline_bar_rect_.x + static_cast<int>(((cs - min_t) * timeline_bar_rect_.width) / span);
            int x2 = timeline_bar_rect_.x + static_cast<int>(((ce - min_t) * timeline_bar_rect_.width) / span);
            x1 = std::clamp(x1, timeline_bar_rect_.x + 4, timeline_bar_rect_.x + timeline_bar_rect_.width - 4);
            x2 = std::clamp(x2, timeline_bar_rect_.x + 4, timeline_bar_rect_.x + timeline_bar_rect_.width - 4);
            draw_rounded_box(hdc, x1, timeline_bar_rect_.y + 6, std::max(8, x2 - x1), timeline_bar_rect_.height - 12, 8,
                             RGB(122, 92, 14), RGB(255, 214, 10));
        }

        for (const auto& m : snap.markers) {
            int mx = timeline_bar_rect_.x + static_cast<int>(((m.timestamp_ms - min_t) * timeline_bar_rect_.width) / span);
            if (mx >= timeline_bar_rect_.x + 6 && mx <= timeline_bar_rect_.x + timeline_bar_rect_.width - 6) {
                COLORREF mc = (m.type == MarkerType::AppSdkEvent) ? RGB(255, 159, 10) : RGB(10, 132, 255);
                if (m.type == MarkerType::AutoScreenshot) mc = RGB(191, 90, 242);
                draw_rounded_box(hdc, mx - 3, timeline_bar_rect_.y + 8, 6, timeline_bar_rect_.height - 16, 4, mc, mc);
            }
        }

        int px = timeline_bar_rect_.x + static_cast<int>(((snap.playhead_ms - min_t) * timeline_bar_rect_.width) / span);
        px = std::clamp(px, timeline_bar_rect_.x + 4, timeline_bar_rect_.x + timeline_bar_rect_.width - 6);
        draw_rounded_box(hdc, px - 2, timeline_bar_rect_.y + 2, 4, timeline_bar_rect_.height - 4, 2, RGB(255, 69, 58), RGB(255, 255, 255));

        if (hover_x_ >= timeline_bar_rect_.x && hover_x_ <= timeline_bar_rect_.x + timeline_bar_rect_.width &&
            hover_y_ >= timeline_bar_rect_.y && hover_y_ <= timeline_bar_rect_.y + timeline_bar_rect_.height) {
            double h_ratio = static_cast<double>(hover_x_ - timeline_bar_rect_.x) / static_cast<double>(std::max(1, timeline_bar_rect_.width));
            int64_t h_ms = min_t + static_cast<int64_t>(h_ratio * span);
            int tip_x = std::clamp(hover_x_ - 34, timeline_bar_rect_.x, timeline_bar_rect_.x + timeline_bar_rect_.width - 68);
            draw_rounded_box(hdc, tip_x, timeline_bar_rect_.y - 26, 68, 22, 10, RGB(28, 28, 38), RGB(62, 62, 78));
            SetTextColor(hdc, RGB(245, 245, 247));
            RECT hrc{tip_x, timeline_bar_rect_.y - 26, tip_x + 68, timeline_bar_rect_.y - 4};
            DrawTextW(hdc, format_mm_ss_w(h_ms).c_str(), -1, &hrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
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
