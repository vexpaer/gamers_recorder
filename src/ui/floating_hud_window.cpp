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

std::wstring utf8_to_wide(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), len);
    return out;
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
                int w = rc.right - rc.left;
                int h = rc.bottom - rc.top;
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
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            // Allow dragging the floating HUD by clicking empty space
            ReleaseCapture();
            SendMessageA(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        case WM_EXITSIZEMOVE: {
            if (self) {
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

}  // namespace
#endif

FloatingHudWindow::FloatingHudWindow(ConfigManager& config_mgr, TimelineController& timeline, ClipEditor& clip_editor)
    : config_mgr_(config_mgr), timeline_(timeline), clip_editor_(clip_editor) {}

FloatingHudWindow::~FloatingHudWindow() {
    destroy();
}

void FloatingHudWindow::rebuild_button_layout(int32_t width, int32_t /*height*/, bool expanded) {
    buttons_.clear();
    // Top row action buttons (Compact & Expanded)
    int32_t bx = 280;
    int32_t by = 12;
    int32_t bh = 32;
    buttons_.push_back({bx, by, 78, bh, HudButtonAction::AddMarker, L"🔖 打点"});
    bx += 86;
    buttons_.push_back({bx, by, 96, bh, HudButtonAction::SaveRecentClip, L"⚡ 保存30秒"});
    bx += 104;
    buttons_.push_back({bx, by, 82, bh, HudButtonAction::TogglePauseResume, L"⏸ 暂停/继续"});
    bx += 90;
    buttons_.push_back({bx, by, 96, bh, HudButtonAction::ToggleCompactExpanded, expanded ? L"▲ 收起时间轴" : L"▼ 展开时间轴"});
    bx += 104;
    buttons_.push_back({bx, by, 78, bh, HudButtonAction::OpenClipEditorWindow, L"🎬 主界面"});
    bx += 86;
    buttons_.push_back({bx, by, 36, bh, HudButtonAction::HideHud, L"✕"});

    if (expanded) {
        timeline_bar_rect_ = ScreenRect{20, 62, width - 40, 38};
        int32_t ex = 20;
        int32_t ey = 114;
        int32_t eh = 34;
        buttons_.push_back({ex, ey, 96, eh, HudButtonAction::PrevEvent, L"⏮ 上一事件"});
        ex += 104;
        buttons_.push_back({ex, ey, 96, eh, HudButtonAction::PlayPauseTimeline, L"⏯ 播放/暂停"});
        ex += 104;
        buttons_.push_back({ex, ey, 96, eh, HudButtonAction::NextEvent, L"下一事件 ⏭"});
        ex += 116;
        buttons_.push_back({ex, ey, 92, eh, HudButtonAction::BeginClipDraft, L"✂ 新建剪辑"});
        ex += 100;
        buttons_.push_back({ex, ey, 92, eh, HudButtonAction::SetClipStart, L"[ 设为起点"});
        ex += 100;
        buttons_.push_back({ex, ey, 92, eh, HudButtonAction::SetClipEnd, L"] 设为终点"});
        ex += 100;
        buttons_.push_back({ex, ey, 110, eh, HudButtonAction::SaveClipDraft, L"💾 保存片段"});
    }
}

bool FloatingHudWindow::create() {
    auto cfg = config_mgr_.get_config();
    excluded_from_capture_ = cfg.hud.exclude_from_capture;
    int width = cfg.hud.expanded_mode ? 840 : 840;
    int height = cfg.hud.expanded_mode ? 164 : 56;
    rebuild_button_layout(width, height, cfg.hud.expanded_mode);

#ifdef _WIN32
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = FloatingHudWndProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "GamersRecorderFloatingHudClass";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExA(&wc);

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
        this);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        BYTE alpha = static_cast<BYTE>(std::clamp(cfg.hud.opacity, 0.2f, 1.0f) * 255.0f);
        SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);

        HRGN rgn = CreateRoundRectRgn(0, 0, width, height, cfg.hud.corner_radius_px * 2, cfg.hud.corner_radius_px * 2);
        SetWindowRgn(hwnd, rgn, TRUE);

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
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_SHOWNOACTIVATE);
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
}

void FloatingHudWindow::apply_window_styles() {
    auto cfg = config_mgr_.get_config();
    int width = 840;
    int height = cfg.hud.expanded_mode ? 164 : 56;
    rebuild_button_layout(width, height, cfg.hud.expanded_mode);

#ifdef _WIN32
    if (hwnd_ == 0) return;
    HWND hwnd = reinterpret_cast<HWND>(hwnd_);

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
        InvalidateRect(hwnd, nullptr, FALSE);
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
}

void FloatingHudWindow::set_action_handler(ActionHandler handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    action_handler_ = std::move(handler);
}

bool FloatingHudWindow::on_mouse_down(int32_t x, int32_t y) {
    for (const auto& btn : buttons_) {
        if (x >= btn.x && x <= btn.x + btn.w && y >= btn.y && y <= btn.y + btn.h) {
            trigger_button(btn.action);
            return true;
        }
    }
    if (is_expanded_mode()) {
        if (x >= timeline_bar_rect_.x && x <= timeline_bar_rect_.x + timeline_bar_rect_.width &&
            y >= timeline_bar_rect_.y && y <= timeline_bar_rect_.y + timeline_bar_rect_.height) {
            auto snap = timeline_.get_snapshot();
            int64_t span = std::max<int64_t>(1000, snap.latest_live_ms - snap.earliest_playable_ms);
            double ratio = static_cast<double>(x - timeline_bar_rect_.x) / static_cast<double>(std::max(1, timeline_bar_rect_.width));
            int64_t target_ms = snap.earliest_playable_ms + static_cast<int64_t>(ratio * span);
            timeline_.seek(target_ms);
            return true;
        }
    }
    return false;
}

void FloatingHudWindow::on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    RECT rc{0, 0, width, height};
    HBRUSH bg_brush = CreateSolidBrush(RGB(15, 23, 42));  // #0F172A
    FillRect(hdc, &rc, bg_brush);
    DeleteObject(bg_brush);

    // Subtle border
    HPEN border_pen = CreatePen(PS_SOLID, 1, RGB(51, 65, 85));
    HGDIOBJ old_pen = SelectObject(hdc, border_pen);
    HGDIOBJ old_brush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    RoundRect(hdc, 0, 0, width - 1, height - 1, 20, 20);

    HFONT hFont = CreateFontW(
        -14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    HGDIOBJ old_font = SelectObject(hdc, hFont);
    SetBkMode(hdc, TRANSPARENT);

    RecordingState st;
    int64_t sess_ms = 0, buf_ms = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        st = state_;
        sess_ms = session_duration_ms_;
        buf_ms = buffer_duration_ms_;
    }

    // Status indicator dot
    COLORREF dot_color = RGB(16, 185, 129);  // Emerald green for background recording
    std::wstring state_label = L"后台录制中";
    if (st == RecordingState::ManualRecording) {
        dot_color = RGB(239, 68, 68);
        state_label = L"手动录制中";
    } else if (st == RecordingState::Paused) {
        dot_color = RGB(245, 158, 11);
        state_label = L"已暂停";
    } else if (st == RecordingState::Idle) {
        dot_color = RGB(148, 163, 184);
        state_label = L"未录制";
    }
    HBRUSH dot_brush = CreateSolidBrush(dot_color);
    SelectObject(hdc, dot_brush);
    Ellipse(hdc, 16, 20, 28, 32);
    DeleteObject(dot_brush);

    wchar_t status_buf[256];
    std::swprintf(
        status_buf,
        sizeof(status_buf) / sizeof(wchar_t),
        L"%ls  |  时长 %02lld:%02lld  |  缓存 %llds",
        state_label.c_str(),
        static_cast<long long>((sess_ms / 1000) / 60),
        static_cast<long long>((sess_ms / 1000) % 60),
        static_cast<long long>(buf_ms / 1000));
    SetTextColor(hdc, RGB(248, 250, 252));
    RECT status_rc{36, 12, 275, 44};
    DrawTextW(hdc, status_buf, -1, &status_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Draw buttons
    for (const auto& btn : buttons_) {
        RECT brc{btn.x, btn.y, btn.x + btn.w, btn.y + btn.h};
        HBRUSH bbrush = CreateSolidBrush(
            btn.action == HudButtonAction::SaveClipDraft || btn.action == HudButtonAction::SaveRecentClip
                ? RGB(37, 99, 235)
                : RGB(30, 41, 59));
        FillRect(hdc, &brc, bbrush);
        DeleteObject(bbrush);
        SetTextColor(hdc, RGB(241, 245, 249));
        DrawTextW(hdc, btn.label.c_str(), -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Expanded timeline bar
    if (is_expanded_mode()) {
        auto snap = timeline_.get_snapshot();
        RECT trc{
            timeline_bar_rect_.x,
            timeline_bar_rect_.y,
            timeline_bar_rect_.x + timeline_bar_rect_.width,
            timeline_bar_rect_.y + timeline_bar_rect_.height};
        HBRUSH tbg = CreateSolidBrush(RGB(30, 41, 59));
        FillRect(hdc, &trc, tbg);
        DeleteObject(tbg);

        int64_t min_t = snap.earliest_playable_ms;
        int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
        int64_t span = std::max<int64_t>(1, max_t - min_t);

        // Draw clip selection range if active
        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs && cs >= min_t) {
            int x1 = trc.left + static_cast<int>(((cs - min_t) * (trc.right - trc.left)) / span);
            int x2 = trc.left + static_cast<int>(((ce - min_t) * (trc.right - trc.left)) / span);
            RECT crc{std::clamp<LONG>(x1, trc.left, trc.right), trc.top + 2, std::clamp<LONG>(x2, trc.left, trc.right), trc.bottom - 2};
            HBRUSH cbrush = CreateSolidBrush(RGB(180, 130, 20));
            FillRect(hdc, &crc, cbrush);
            DeleteObject(cbrush);
        }

        // Draw event markers on timeline
        for (const auto& m : snap.markers) {
            int mx = trc.left + static_cast<int>(((m.timestamp_ms - min_t) * (trc.right - trc.left)) / span);
            if (mx >= trc.left && mx <= trc.right) {
                RECT mrc{mx - 3, trc.top + 4, mx + 3, trc.bottom - 4};
                HBRUSH mbrush = CreateSolidBrush(m.type == MarkerType::AppSdkEvent ? RGB(245, 158, 11) : RGB(59, 130, 246));
                FillRect(hdc, &mrc, mbrush);
                DeleteObject(mbrush);
            }
        }

        // Draw playhead line
        int px = trc.left + static_cast<int>(((snap.playhead_ms - min_t) * (trc.right - trc.left)) / span);
        px = std::clamp<int>(px, trc.left, trc.right - 2);
        RECT prc{px - 1, trc.top, px + 2, trc.bottom};
        HBRUSH pbrush = CreateSolidBrush(RGB(239, 68, 68));
        FillRect(hdc, &prc, pbrush);
        DeleteObject(pbrush);
    }

    SelectObject(hdc, old_font);
    DeleteObject(hFont);
    SelectObject(hdc, old_brush);
    SelectObject(hdc, old_pen);
    DeleteObject(border_pen);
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
