#include "gamers_recorder/ui/main_window.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wtsapi32.h>
#endif

namespace gamers_recorder {

namespace {
constexpr uint32_t kWmTrayCallback = 0x8000 + 42;
constexpr uintptr_t kLiveTimerId = 101;
}  // namespace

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

std::wstring format_mm_ss(int64_t ms) {
    int64_t total_sec = std::max<int64_t>(0, ms / 1000);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%02lld:%02lld", static_cast<long long>(total_sec / 60), static_cast<long long>(total_sec % 60));
    return buf;
}

std::wstring display_mode_w(RecordingMode m) {
    switch (m) {
        case RecordingMode::Background: return L"后台循环";
        case RecordingMode::Manual: return L"手动录制";
        case RecordingMode::Off: return L"已关闭";
    }
    return L"后台循环";
}

std::wstring display_target_w(CaptureTargetType t) {
    switch (t) {
        case CaptureTargetType::EntireMonitor: return L"整个显示器";
        case CaptureTargetType::SpecificMonitor: return L"指定显示器";
        case CaptureTargetType::MultiMonitorCombined: return L"多显示器";
        case CaptureTargetType::SpecificWindow: return L"指定窗口";
        case CaptureTargetType::MouseSelectedWindow: return L"鼠标选窗";
        case CaptureTargetType::ScreenRegion: return L"屏幕区域";
        case CaptureTargetType::ActiveWindowFollow: return L"活动窗口";
        case CaptureTargetType::FullscreenGame: return L"全屏游戏";
    }
    return L"整个显示器";
}

std::wstring display_res_w(ResolutionPreset r) {
    switch (r) {
        case ResolutionPreset::P720: return L"720p";
        case ResolutionPreset::P1080: return L"1080p";
        case ResolutionPreset::P1440: return L"1440p";
        case ResolutionPreset::P2160_4K: return L"4K";
        case ResolutionPreset::Original: return L"原始分辨率";
    }
    return L"1080p";
}

std::wstring display_quality_w(QualityPreset q, uint32_t kbps) {
    std::wstring qname = L"高";
    if (q == QualityPreset::Low) qname = L"低";
    else if (q == QualityPreset::Medium) qname = L"标准";
    else if (q == QualityPreset::Custom) qname = L"超清";
    return qname + L" · " + std::to_wstring(kbps / 1000) + L" Mbps";
}

void fill_solid_rect(HDC hdc, int x, int y, int w, int h, COLORREF color) {
    RECT rc{x, y, x + w, y + h};
    HBRUSH br = CreateSolidBrush(color);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

void draw_round_box(HDC hdc, int x, int y, int w, int h, int radius, COLORREF fill, COLORREF border) {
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

void draw_ios_switch(HDC hdc, int x, int y, int w, int h, bool on, bool hovered) {
    COLORREF track = on ? (hovered ? RGB(64, 224, 104) : RGB(48, 209, 88))
                        : (hovered ? RGB(58, 58, 70) : RGB(44, 44, 54));
    draw_round_box(hdc, x, y, w, h, h, track, track);
    int pad = 3;
    int thumb_d = h - pad * 2;
    int tx = on ? (x + w - pad - thumb_d) : (x + pad);
    int ty = y + pad;
    HBRUSH tbr = CreateSolidBrush(RGB(255, 255, 255));
    HPEN tpen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    HGDIOBJ old_br = SelectObject(hdc, tbr);
    HGDIOBJ old_pen = SelectObject(hdc, tpen);
    Ellipse(hdc, tx, ty, tx + thumb_d, ty + thumb_d);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(tbr);
    DeleteObject(tpen);
}

void draw_text_w(HDC hdc, const std::wstring& text, int x, int y, int w, int h, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    RECT rc{x, y, x + w, y + h};
    SetTextColor(hdc, color);
    DrawTextW(hdc, text.c_str(), -1, &rc, flags | DT_NOPREFIX | DT_END_ELLIPSIS);
}

LRESULT CALLBACK MainWindowWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = 1100;
            mmi->ptMinTrackSize.y = 720;
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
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
            if (self) {
                SetCapture(hwnd);
                self->on_mouse_down(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), false);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_RBUTTONDOWN: {
            if (self) {
                self->on_mouse_down(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (self) {
                bool left_down = (wParam & MK_LBUTTON) != 0;
                self->on_mouse_move(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), left_down);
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
        case WM_TIMER: {
            if (self && wParam == kLiveTimerId) {
                self->on_timer();
                if (self->is_visible()) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_HOTKEY: {
            if (self) {
                self->on_hotkey(static_cast<int>(wParam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case kWmTrayCallback: {
            if (self) {
                self->on_tray_notification(static_cast<uint32_t>(lParam));
            }
            return 0;
        }
        case WM_WTSSESSION_CHANGE: {
            if (self) {
                self->on_session_change(static_cast<uint32_t>(wParam));
            }
            return 0;
        }
        case WM_CLOSE: {
            if (self && self->handle_close_request()) {
                return 0;
            }
            PostQuitMessage(0);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, kLiveTimerId);
            return 0;
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

}  // namespace
#endif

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

void MainWindow::set_auxiliary_controllers(
    ScreenshotManager* screenshots,
    IpcEventServer* ipc_server,
    FloatingHudWindow* hud,
    TrayController* tray) {
    screenshots_ = screenshots;
    ipc_server_ = ipc_server;
    hud_ = hud;
    tray_ = tray;
}

void MainWindow::set_host_callbacks(HostCallbacks callbacks) {
    callbacks_ = std::move(callbacks);
}

void MainWindow::set_status_banner(const std::string& message) {
    status_banner_ = message;
    render();
}

bool MainWindow::create(bool start_minimized_to_tray) {
#ifdef _WIN32
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWindowWndProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "GamersRecorderMainWindowClass";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExA(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        L"GamersRecorderMainWindowClass",
        L"📽️ Gamers Recorder",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1240,
        780,
        nullptr,
        nullptr,
        wc.hInstance,
        this);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        // Enable Windows 10/11 Immersive Dark Title Bar and Native Rounded Corners
        BOOL use_dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &use_dark, sizeof(use_dark));
        DWORD corner_pref = 2 /*DWMWCP_ROUND*/;
        DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner_pref, sizeof(corner_pref));

        SetTimer(hwnd, kLiveTimerId, 200, nullptr);
        if (!start_minimized_to_tray) {
            ShowWindow(hwnd, SW_SHOW);
            UpdateWindow(hwnd);
            visible_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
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
        KillTimer(reinterpret_cast<HWND>(hwnd_), kLiveTimerId);
        DestroyWindow(reinterpret_cast<HWND>(hwnd_));
        hwnd_ = 0;
    }
#endif
    visible_ = false;
}

bool MainWindow::handle_close_request() {
    if (config_mgr_.get_config().minimize_to_tray_on_close) {
        hide_to_tray();
        if (tray_) {
            tray_->show_balloon_notification("Gamers Recorder", "已最小化到系统托盘，后台即时回放持续运行中。", false);
        }
        return true;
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
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_SHOW);
        SetForegroundWindow(reinterpret_cast<HWND>(hwnd_));
        InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
    }
#endif
}

void MainWindow::hide_to_tray() {
    visible_ = false;
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_HIDE);
    }
#endif
}

void MainWindow::on_timer() {
    if (callbacks_.on_timer_tick) {
        callbacks_.on_timer_tick();
    }
    if (timeline_.is_playing()) {
        int64_t step = static_cast<int64_t>(200.0 * timeline_.playback_rate());
        timeline_.seek(timeline_.playhead_ms() + step);
    }
}

void MainWindow::on_hotkey(int hotkey_id) {
    if (callbacks_.on_hotkey_id) {
        callbacks_.on_hotkey_id(hotkey_id);
    }
}

void MainWindow::on_tray_notification(uint32_t lparam_msg) {
#ifdef _WIN32
    if (lparam_msg == WM_LBUTTONUP || lparam_msg == WM_LBUTTONDBLCLK) {
        show_and_Switch_tab(active_tab_);
    } else if (lparam_msg == WM_RBUTTONUP || lparam_msg == WM_CONTEXTMENU) {
        if (tray_) {
            POINT pt{};
            GetCursorPos(&pt);
            tray_->show_context_menu(pt.x, pt.y);
        }
    }
#else
    (void)lparam_msg;
#endif
}

void MainWindow::on_session_change(uint32_t state_code) {
#ifdef _WIN32
    if (state_code == WTS_SESSION_LOCK && callbacks_.on_session_lock) {
        callbacks_.on_session_lock(true);
    } else if (state_code == WTS_SESSION_UNLOCK && callbacks_.on_session_lock) {
        callbacks_.on_session_lock(false);
    }
#else
    (void)state_code;
#endif
}

void MainWindow::seek_timeline_from_x(int32_t x) {
    auto snap = timeline_.get_snapshot();
    int64_t min_t = snap.earliest_playable_ms;
    int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
    int64_t span = std::max<int64_t>(1, max_t - min_t);
    double ratio = std::clamp(
        static_cast<double>(x - timeline_scrub_rect_.x) / static_cast<double>(std::max(1, timeline_scrub_rect_.width)),
        0.0,
        1.0);
    timeline_.seek(min_t + static_cast<int64_t>(ratio * span));
}

void MainWindow::on_mouse_down(int32_t x, int32_t y, bool right_button) {
    if (active_tab_ == MainViewTab::ClipEditor && !share_modal_open_ &&
        x >= timeline_scrub_rect_.x && x <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
        y >= timeline_scrub_rect_.y && y <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
        seek_timeline_from_x(x);
        if (right_button) {
            int64_t mid = timeline_.add_user_marker(timeline_.playhead_ms(), "时间轴标记", "");
            if (mid > 0) {
                status_banner_ = "已添加标记";
            }
        } else {
            scrubbing_timeline_ = true;
        }
        return;
    }

    if (right_button) return;

    for (const auto& btn : buttons_) {
        if (x >= btn.x && x <= btn.x + btn.w && y >= btn.y && y <= btn.y + btn.h) {
            execute_control(btn.id, btn.item_id);
            return;
        }
    }
}

void MainWindow::on_mouse_move(int32_t x, int32_t y, bool left_button_held) {
    hover_x_ = x;
    hover_y_ = y;
    if (scrubbing_timeline_ && left_button_held) {
        seek_timeline_from_x(x);
    }
}

void MainWindow::on_mouse_up() {
    scrubbing_timeline_ = false;
}

void MainWindow::execute_control(UiControlId id, int64_t item_id) {
    switch (id) {
        case UiControlId::TabLibrary:
            active_tab_ = MainViewTab::Library;
            share_modal_open_ = false;
            break;
        case UiControlId::TabClipEditor:
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::TabSettings:
            active_tab_ = MainViewTab::Settings;
            share_modal_open_ = false;
            break;

        // Top Actions
        case UiControlId::TopToggleManualRec:
            if (callbacks_.toggle_manual_recording) callbacks_.toggle_manual_recording();
            status_banner_ = "已切换录制状态";
            break;
        case UiControlId::TopPauseResume:
            if (callbacks_.toggle_pause_resume) callbacks_.toggle_pause_resume();
            status_banner_ = "已切换暂停状态";
            break;
        case UiControlId::TopAddMarker: {
            int64_t mid = timeline_.add_user_marker(0, "高光标记", "");
            status_banner_ = (mid > 0) ? "已添加标记" : "";
            break;
        }
        case UiControlId::TopSave30s: {
            int64_t cid = clip_editor_.save_recent_seconds(30, "高光片段");
            if (cid > 0) status_banner_ = "已保存最近 30 秒";
            break;
        }
        case UiControlId::TopTakeScreenshot:
            if (callbacks_.take_screenshot) callbacks_.take_screenshot();
            status_banner_ = "已保存截图";
            break;
        case UiControlId::TopToggleHud:
            if (callbacks_.toggle_floating_hud) callbacks_.toggle_floating_hud();
            break;

        // Library controls
        case UiControlId::LibFilterAll: library_filter_mode_ = 0; break;
        case UiControlId::LibFilterSessions: library_filter_mode_ = 1; break;
        case UiControlId::LibFilterClips: library_filter_mode_ = 2; break;
        case UiControlId::LibFilterScreenshots: library_filter_mode_ = 3; break;
        case UiControlId::LibCleanupCache: {
            ring_buffer_.enforce_limits();
            status_banner_ = "缓存已整理";
            break;
        }
        case UiControlId::LibOpenFolder: {
            auto dir = config_mgr_.get_config().media_library_dir;
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
#ifdef _WIN32
            ShellExecuteW(nullptr, L"open", utf8_to_wide(dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
            break;
        }
        case UiControlId::LibOpenSessionBase: {
            timeline_.set_active_session(item_id);
            clip_editor_.begin_clip_at_playhead();
            active_tab_ = MainViewTab::ClipEditor;
            break;
        }
        case UiControlId::LibQuickClipSessionBase: {
            timeline_.set_active_session(item_id);
            int64_t cid = clip_editor_.save_recent_seconds(30, "高光片段");
            if (cid > 0) status_banner_ = "已保存 30 秒片段";
            break;
        }
        case UiControlId::LibEditClipBase: {
            clip_editor_.open_saved_clip(item_id);
            active_tab_ = MainViewTab::ClipEditor;
            break;
        }
        case UiControlId::LibExportClipBase: {
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(config_mgr_.get_config().media_library_dir) / "exports" /
                               ("clip_" + std::to_string(item_id) + ".mp4");
            opts.keep_original_quality = true;
            auto res = clip_editor_.export_clip_to_mp4(item_id, opts);
            if (res.success) {
                status_banner_ = "已导出 MP4";
#ifdef _WIN32
                std::wstring param = L"/select,\"" + utf8_to_wide(res.output_path.string()) + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
#endif
            }
            break;
        }
        case UiControlId::LibShareClipBase: {
            shared_clip_id_ = item_id;
            active_lan_share_ = share_mgr_.create_lan_share(item_id);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(item_id, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            active_tab_ = MainViewTab::ClipEditor;
            break;
        }
        case UiControlId::LibCopyClipBase: {
            auto c = db_.get_clip(item_id);
            if (c.has_value()) {
                std::string path = c->exported_mp4_path.empty()
                                       ? (config_mgr_.get_config().media_library_dir + "/exports/clip_" + std::to_string(item_id) + ".mp4")
                                       : c->exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(path);
                status_banner_ = "已复制到剪贴板";
            }
            break;
        }
        case UiControlId::LibDeleteClipBase: {
            clip_editor_.delete_clip(item_id);
            status_banner_ = "已删除片段";
            break;
        }
        case UiControlId::LibCopyShotBase: {
            auto shots = db_.query_screenshots();
            for (const auto& s : shots) {
                if (s.id == item_id) {
                    clip_editor_.copy_screenshot_to_clipboard(s.file_path);
                    status_banner_ = "已复制截图";
                    break;
                }
            }
            break;
        }
        case UiControlId::LibDeleteShotBase: {
            db_.delete_screenshot(item_id, true);
            status_banner_ = "已删除截图";
            break;
        }

        // Clip Editor controls
        case UiControlId::EdPrevEvent: {
            auto ev = timeline_.jump_to_prev_event();
            if (ev.has_value()) status_banner_ = ev->name;
            break;
        }
        case UiControlId::EdRewind5s:
            timeline_.rewind(5000);
            break;
        case UiControlId::EdStepBack:
            timeline_.step_frames(-1);
            break;
        case UiControlId::EdPlayPause:
            timeline_.toggle_play_pause();
            break;
        case UiControlId::EdStepForward:
            timeline_.step_frames(1);
            break;
        case UiControlId::EdFastForward5s:
            timeline_.fast_forward(5000);
            break;
        case UiControlId::EdNextEvent: {
            auto ev = timeline_.jump_to_next_event();
            if (ev.has_value()) status_banner_ = ev->name;
            break;
        }
        case UiControlId::EdCycleSpeed: {
            double r = timeline_.playback_rate();
            double next_r = (r < 0.9) ? 1.0 : (r < 1.4 ? 1.5 : (r < 1.9 ? 2.0 : (r < 3.5 ? 4.0 : 0.5)));
            timeline_.set_playback_rate(next_r);
            break;
        }
        case UiControlId::EdEmitDemoSdkEvent: {
            if (ipc_server_) {
                ipc_server_->process_incoming_json_payload(
                    R"json({"name":"五杀高光","description":"SDK 事件","icon":"trophy","color":"#FFD60A","game_state":"InGame","game_mode":"Ranked"})json");
                status_banner_ = "已记录高光事件";
            }
            break;
        }
        case UiControlId::EdBeginClipDraft:
            clip_editor_.begin_clip_at_playhead();
            break;
        case UiControlId::EdSetClipStart:
            clip_editor_.set_clip_start(timeline_.playhead_ms());
            break;
        case UiControlId::EdSetClipEnd:
            clip_editor_.set_clip_end(timeline_.playhead_ms());
            break;
        case UiControlId::EdSaveClipInstant: {
            if (clip_editor_.draft_end_ms() <= clip_editor_.draft_start_ms()) {
                clip_editor_.begin_clip_at_playhead();
            }
            int64_t cid = clip_editor_.save_draft_clip("高光片段 " + std::to_string(current_unix_ms() % 1000), "");
            if (cid > 0) status_banner_ = "已保存片段";
            break;
        }
        case UiControlId::EdExportMp4: {
            auto clips = db_.query_clips();
            int64_t target_cid = clips.empty() ? clip_editor_.save_recent_seconds(30, "高光片段") : clips.front().id;
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(config_mgr_.get_config().media_library_dir) / "exports" /
                               ("clip_" + std::to_string(target_cid) + ".mp4");
            opts.keep_original_quality = true;
            auto res = clip_editor_.export_clip_to_mp4(target_cid, opts);
            if (res.success) {
                status_banner_ = "已导出 MP4";
#ifdef _WIN32
                std::wstring param = L"/select,\"" + utf8_to_wide(res.output_path.string()) + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
#endif
            }
            break;
        }
        case UiControlId::EdCopyVideoFile: {
            auto clips = db_.query_clips();
            if (!clips.empty()) {
                std::string p = clips.front().exported_mp4_path.empty()
                                    ? (config_mgr_.get_config().media_library_dir + "/exports/clip_" + std::to_string(clips.front().id) + ".mp4")
                                    : clips.front().exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(p);
                status_banner_ = "已复制视频文件";
            }
            break;
        }
        case UiControlId::EdOpenShareModal: {
            auto clips = db_.query_clips();
            int64_t target_cid = clips.empty() ? clip_editor_.save_recent_seconds(30, "高光片段") : clips.front().id;
            shared_clip_id_ = target_cid;
            active_lan_share_ = share_mgr_.create_lan_share(target_cid);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(target_cid, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            break;
        }
        case UiControlId::EdCopyLanUrl:
            clip_editor_.copy_share_link_to_clipboard(active_lan_share_.url);
            status_banner_ = "已复制局域网链接";
            break;
        case UiControlId::EdCopyCloudUrl:
            clip_editor_.copy_share_link_to_clipboard(active_cloud_share_.url);
            status_banner_ = "已复制云端链接";
            break;
        case UiControlId::EdRevokeShare:
            share_mgr_.revoke_share(active_cloud_share_.token);
            active_cloud_share_.revoked = true;
            status_banner_ = "链接已撤销";
            break;
        case UiControlId::EdCloseShareModal:
            share_modal_open_ = false;
            break;

        // Settings interactive controls
        case UiControlId::SetCycleRecordingMode: {
            auto cfg = config_mgr_.get_config();
            if (cfg.recording_mode == RecordingMode::Background) cfg.recording_mode = RecordingMode::Manual;
            else if (cfg.recording_mode == RecordingMode::Manual) cfg.recording_mode = RecordingMode::Off;
            else cfg.recording_mode = RecordingMode::Background;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (callbacks_.on_apply_config) callbacks_.on_apply_config();
            break;
        }
        case UiControlId::SetCycleCaptureTarget: {
            auto cfg = config_mgr_.get_config();
            int next = (static_cast<int>(cfg.capture_target.type) + 1) % 8;
            cfg.capture_target.type = static_cast<CaptureTargetType>(next);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetCycleResolution: {
            auto cfg = config_mgr_.get_config();
            int next = (static_cast<int>(cfg.resolution) + 1) % 5;
            cfg.resolution = static_cast<ResolutionPreset>(next);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetCycleFrameRate: {
            auto cfg = config_mgr_.get_config();
            if (cfg.frame_rate == FrameRatePreset::FPS60) cfg.frame_rate = FrameRatePreset::FPS120;
            else if (cfg.frame_rate == FrameRatePreset::FPS120) cfg.frame_rate = FrameRatePreset::FPS30;
            else cfg.frame_rate = FrameRatePreset::FPS60;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetCycleVideoCodec: {
            auto cfg = config_mgr_.get_config();
            int next = (static_cast<int>(cfg.video_codec) + 1) % 3;
            cfg.video_codec = static_cast<VideoCodec>(next);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetCycleQualityBitrate: {
            auto cfg = config_mgr_.get_config();
            if (cfg.quality == QualityPreset::High) { cfg.quality = QualityPreset::Custom; cfg.video_bitrate_kbps = 35000; }
            else if (cfg.quality == QualityPreset::Custom) { cfg.quality = QualityPreset::Low; cfg.video_bitrate_kbps = 8000; }
            else if (cfg.quality == QualityPreset::Low) { cfg.quality = QualityPreset::Medium; cfg.video_bitrate_kbps = 14000; }
            else { cfg.quality = QualityPreset::High; cfg.video_bitrate_kbps = 20000; }
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetToggleHdr: {
            auto cfg = config_mgr_.get_config();
            cfg.hdr_enabled = !cfg.hdr_enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetToggleCursor: {
            auto cfg = config_mgr_.get_config();
            cfg.capture_cursor = !cfg.capture_cursor;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetCycleBufferDuration: {
            auto cfg = config_mgr_.get_config();
            if (cfg.buffer_duration_sec == 1800) cfg.buffer_duration_sec = 3600;
            else if (cfg.buffer_duration_sec == 3600) cfg.buffer_duration_sec = 900;
            else cfg.buffer_duration_sec = 1800;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        }
        case UiControlId::SetCycleBufferSize: {
            auto cfg = config_mgr_.get_config();
            uint64_t gb = cfg.max_cache_bytes / (1024ULL * 1024 * 1024);
            uint64_t next_gb = (gb == 10) ? 25 : (gb == 25 ? 5 : 10);
            cfg.max_cache_bytes = next_gb * 1024ULL * 1024 * 1024;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        }
        case UiControlId::SetToggleSystemAudio: {
            auto cfg = config_mgr_.get_config();
            cfg.audio.system_output.enabled = !cfg.audio.system_output.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetToggleMicAudio: {
            auto cfg = config_mgr_.get_config();
            cfg.audio.microphone_input.enabled = !cfg.audio.microphone_input.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetToggleHudExpanded: {
            if (hud_) {
                hud_->set_expanded_mode(!hud_->is_expanded_mode());
            }
            break;
        }
        case UiControlId::SetCycleHudOpacity: {
            if (hud_) {
                float cur = hud_->opacity();
                float next = (cur > 0.85f) ? 0.72f : (cur < 0.78f ? 0.95f : 0.88f);
                hud_->set_opacity(next);
            }
            break;
        }
        case UiControlId::SetToggleHudClickThrough: {
            if (hud_) {
                hud_->set_mouse_click_through(!hud_->is_mouse_click_through());
            }
            break;
        }
        case UiControlId::SetToggleAutostart: {
            auto cfg = config_mgr_.get_config();
            cfg.start_with_windows = !cfg.start_with_windows;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            TrayController::set_windows_autostart(cfg.start_with_windows);
            break;
        }
        case UiControlId::SetToggleMinimizeToTray: {
            auto cfg = config_mgr_.get_config();
            cfg.minimize_to_tray_on_close = !cfg.minimize_to_tray_on_close;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetTogglePauseOnLock: {
            auto cfg = config_mgr_.get_config();
            cfg.pause_on_lock_screen = !cfg.pause_on_lock_screen;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetAddSampleAppProfile: {
            AppProfile cs2;
            cs2.exe_name = "cs2.exe";
            cs2.display_name = "Counter-Strike 2";
            cs2.mode = RecordingMode::Background;
            cs2.fps = FrameRatePreset::FPS120;
            cs2.custom_bitrate_kbps = 35000;
            config_mgr_.set_app_profile(cs2);

            AppProfile keepass;
            keepass.exe_name = "keepass.exe";
            keepass.display_name = "KeePass";
            keepass.mode = RecordingMode::Off;
            config_mgr_.set_app_profile(keepass);
            config_mgr_.save();
            status_banner_ = "已添加应用规则";
            break;
        }
        case UiControlId::SetResetDefaults: {
            GlobalConfig def;
            def.hotkeys = ConfigManager::default_hotkeys();
            def.media_library_dir = config_mgr_.get_config().media_library_dir;
            def.screenshot_dir = config_mgr_.get_config().screenshot_dir;
            config_mgr_.update_config(def);
            config_mgr_.save();
            status_banner_ = "已恢复默认";
            break;
        }
    }
}

void MainWindow::on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    buttons_.clear();

    // Apple Pro Dark Canvas (#09090B)
    fill_solid_rect(hdc, 0, 0, width, height, RGB(9, 9, 11));

    HFONT fontHero = CreateFontW(-22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontBrand = CreateFontW(-17, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontSub = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    HFONT fontBody = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    SetBkMode(hdc, TRANSPARENT);

    auto add_btn = [&](int32_t x, int32_t y, int32_t w, int32_t h, UiControlId id, int64_t item_id, const std::wstring& label, bool primary = false, bool danger = false, bool active = false, bool is_toggle = false) {
        buttons_.push_back({x, y, w, h, id, item_id, label, primary, danger, active, is_toggle});
    };

    // =========================================================================
    // 1. Left macOS-Style Sidebar (0..220)
    // =========================================================================
    constexpr int32_t kSidebarW = 220;
    fill_solid_rect(hdc, 0, 0, kSidebarW, height, RGB(14, 14, 18));
    fill_solid_rect(hdc, kSidebarW - 1, 0, 1, height, RGB(28, 28, 36));

    // Brand Logo Header
    SelectObject(hdc, fontBrand);
    draw_text_w(hdc, L"📽️  Gamers Recorder", 22, 24, 180, 28, RGB(245, 245, 247));

    // Sidebar Navigation Pills
    add_btn(16, 72, kSidebarW - 32, 38, UiControlId::TabLibrary, 0, L"媒体库", false, false, active_tab_ == MainViewTab::Library);
    add_btn(16, 116, kSidebarW - 32, 38, UiControlId::TabClipEditor, 0, L"回放与剪辑", false, false, active_tab_ == MainViewTab::ClipEditor);
    add_btn(16, 160, kSidebarW - 32, 38, UiControlId::TabSettings, 0, L"偏好设置", false, false, active_tab_ == MainViewTab::Settings);

    // Sidebar Bottom Live Status & Storage Card
    RecordingState rec_state = callbacks_.get_recording_state ? callbacks_.get_recording_state() : RecordingState::BackgroundRecording;
    auto disk_stats = ring_buffer_.get_disk_usage_stats();
    auto cfg = config_mgr_.get_config();

    int32_t card_y = height - 158;
    draw_round_box(hdc, 16, card_y, kSidebarW - 32, 142, 14, RGB(20, 20, 26), RGB(34, 34, 44));

    COLORREF dot_col = RGB(48, 209, 88);
    std::wstring st_name = L"后台录制";
    if (rec_state == RecordingState::ManualRecording) {
        dot_col = RGB(255, 69, 58);
        st_name = L"手动录制";
    } else if (rec_state == RecordingState::Paused) {
        dot_col = RGB(255, 159, 10);
        st_name = L"已暂停";
    } else if (rec_state == RecordingState::Idle) {
        dot_col = RGB(134, 134, 139);
        st_name = L"待机";
    }

    HBRUSH dbr = CreateSolidBrush(dot_col);
    HPEN dpen = CreatePen(PS_SOLID, 1, dot_col);
    SelectObject(hdc, dbr);
    SelectObject(hdc, dpen);
    Ellipse(hdc, 30, card_y + 19, 40, card_y + 29);
    DeleteObject(dbr);
    DeleteObject(dpen);

    SelectObject(hdc, fontSub);
    draw_text_w(hdc, st_name, 48, card_y + 12, 90, 24, RGB(245, 245, 247));
    SelectObject(hdc, fontBody);
    draw_text_w(hdc, format_mm_ss(disk_stats.unprotected_background_duration_ms), 130, card_y + 12, 60, 24, RGB(134, 134, 139), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Thin Apple-style storage progress bar
    int32_t bar_x = 30, bar_y = card_y + 48, bar_w = kSidebarW - 60;
    draw_round_box(hdc, bar_x, bar_y, bar_w, 6, 6, RGB(34, 34, 44), RGB(34, 34, 44));
    double used_ratio = cfg.max_cache_bytes > 0
                            ? std::clamp(static_cast<double>(disk_stats.unprotected_background_bytes) / static_cast<double>(cfg.max_cache_bytes), 0.04, 1.0)
                            : 0.04;
    int32_t fill_w = std::max<int32_t>(6, static_cast<int32_t>(bar_w * used_ratio));
    draw_round_box(hdc, bar_x, bar_y, fill_w, 6, 6, RGB(10, 132, 255), RGB(10, 132, 255));

    wchar_t store_txt[64];
    std::swprintf(
        store_txt,
        64,
        L"%.1f MB / %llu GB",
        static_cast<double>(disk_stats.unprotected_background_bytes) / (1024.0 * 1024.0),
        static_cast<unsigned long long>(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)));
    draw_text_w(hdc, store_txt, 30, card_y + 62, bar_w, 20, RGB(134, 134, 139));

    add_btn(28, card_y + 94, 78, 32, UiControlId::LibOpenFolder, 0, L"打开目录");
    add_btn(114, card_y + 94, 78, 32, UiControlId::LibCleanupCache, 0, L"整理缓存");

    // =========================================================================
    // 2. Top Action Header Bar (kSidebarW .. width, 0..68)
    // =========================================================================
    int32_t content_x = kSidebarW + 28;
    int32_t content_w = width - content_x - 28;

    SelectObject(hdc, fontHero);
    std::wstring page_title = (active_tab_ == MainViewTab::Library)
                                  ? L"媒体库"
                                  : (active_tab_ == MainViewTab::ClipEditor ? L"回放与剪辑" : L"偏好设置");
    draw_text_w(hdc, page_title, content_x, 20, 160, 32, RGB(245, 245, 247));

    // Segmented Filter Pills in Library
    if (active_tab_ == MainViewTab::Library) {
        int32_t fx = content_x + 110;
        add_btn(fx, 20, 64, 32, UiControlId::LibFilterAll, 0, L"全部", false, false, library_filter_mode_ == 0); fx += 70;
        add_btn(fx, 20, 64, 32, UiControlId::LibFilterSessions, 0, L"会话", false, false, library_filter_mode_ == 1); fx += 70;
        add_btn(fx, 20, 64, 32, UiControlId::LibFilterClips, 0, L"片段", false, false, library_filter_mode_ == 2); fx += 70;
        add_btn(fx, 20, 64, 32, UiControlId::LibFilterScreenshots, 0, L"截图", false, false, library_filter_mode_ == 3);
    }

    // Minimal Toast Pill (if present)
    if (!status_banner_.empty()) {
        SelectObject(hdc, fontBody);
        draw_text_w(hdc, utf8_to_wide(status_banner_), width - 580, 20, 150, 32, RGB(10, 132, 255), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    // Top-Right Action Capsules
    int32_t rx = width - 418;
    add_btn(rx, 20, 76, 32, UiControlId::TopToggleManualRec, 0, rec_state == RecordingState::ManualRecording ? L"⏹ 停止" : L"● 录制", false, rec_state == RecordingState::ManualRecording); rx += 84;
    add_btn(rx, 20, 62, 32, UiControlId::TopPauseResume, 0, rec_state == RecordingState::Paused ? L"继续" : L"暂停"); rx += 70;
    add_btn(rx, 20, 62, 32, UiControlId::TopAddMarker, 0, L"打点"); rx += 70;
    add_btn(rx, 20, 82, 32, UiControlId::TopSave30s, 0, L"闪存 30s", true); rx += 90;
    add_btn(rx, 20, 62, 32, UiControlId::TopTakeScreenshot, 0, L"截图"); rx += 70;
    add_btn(rx - 446 - 78, 20, 70, 32, UiControlId::TopToggleHud, 0, L"悬浮窗", false, false, hud_ && hud_->is_visible());

    // Subtle header divider
    fill_solid_rect(hdc, content_x, 68, content_w, 1, RGB(24, 24, 30));

    // =========================================================================
    // 3. Main View Body (y = 86 .. height - 24)
    // =========================================================================
    if (active_tab_ == MainViewTab::Library) {
        int32_t cur_y = 88;

        // A. Sessions
        if (library_filter_mode_ == 0 || library_filter_mode_ == 1) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"录制会话", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto sessions = db_.query_sessions();
            size_t max_sess = std::min<size_t>(sessions.size(), 3);
            for (size_t i = 0; i < max_sess; ++i) {
                const auto& s = sessions[i];
                draw_round_box(hdc, content_x, cur_y, content_w, 54, 12, RGB(18, 18, 23), RGB(32, 32, 40));

                // Status dot
                COLORREF sc = s.is_active ? RGB(48, 209, 88) : RGB(10, 132, 255);
                draw_round_box(hdc, content_x + 16, cur_y + 18, 6, 18, 4, sc, sc);

                SelectObject(hdc, fontSub);
                std::wstring title = utf8_to_wide(s.app_name.empty() ? "Desktop" : s.app_name);
                draw_text_w(hdc, title, content_x + 34, cur_y + 8, 280, 20, RGB(245, 245, 247));

                SelectObject(hdc, fontBody);
                int64_t dur_s = (s.end_time_ms > s.start_time_ms) ? ((s.end_time_ms - s.start_time_ms) / 1000) : 0;
                wchar_t meta[256];
                std::swprintf(
                    meta,
                    256,
                    L"%ux%u · %u FPS · %ls · %ls · %lld 秒 · %llu KB",
                    s.width,
                    s.height,
                    s.fps,
                    utf8_to_wide(to_string(s.codec)).c_str(),
                    display_mode_w(s.mode).c_str(),
                    static_cast<long long>(dur_s),
                    static_cast<unsigned long long>(s.total_bytes / 1024));
                draw_text_w(hdc, meta, content_x + 34, cur_y + 28, content_w - 240, 18, RGB(134, 134, 139));

                add_btn(content_x + content_w - 172, cur_y + 11, 74, 32, UiControlId::LibOpenSessionBase, s.id, L"回放", true);
                add_btn(content_x + content_w - 90, cur_y + 11, 76, 32, UiControlId::LibQuickClipSessionBase, s.id, L"存 30s");
                cur_y += 62;
            }
            cur_y += 10;
        }

        // B. Saved Clips
        if (library_filter_mode_ == 0 || library_filter_mode_ == 2) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"剪辑片段", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto clips = db_.query_clips();
            if (clips.empty()) {
                draw_round_box(hdc, content_x, cur_y, content_w, 52, 12, RGB(16, 16, 20), RGB(28, 28, 36));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无剪辑片段", content_x, cur_y, content_w, 52, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                cur_y += 62;
            } else {
                size_t max_clips = std::min<size_t>(clips.size(), 4);
                for (size_t i = 0; i < max_clips; ++i) {
                    const auto& c = clips[i];
                    draw_round_box(hdc, content_x, cur_y, content_w, 54, 12, RGB(18, 18, 23), RGB(32, 32, 40));
                    draw_round_box(hdc, content_x + 16, cur_y + 18, 6, 18, 4, RGB(255, 159, 10), RGB(255, 159, 10));

                    SelectObject(hdc, fontSub);
                    draw_text_w(hdc, utf8_to_wide(c.title), content_x + 34, cur_y + 8, 280, 20, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    int64_t cdur_s = (c.end_time_ms - c.start_time_ms) / 1000;
                    wchar_t cmeta[256];
                    std::swprintf(
                        cmeta,
                        256,
                        L"%lld 秒 · 会话 #%lld%ls",
                        static_cast<long long>(cdur_s),
                        static_cast<long long>(c.session_id),
                        c.exported_mp4_path.empty() ? L"" : L" · MP4 已导出");
                    draw_text_w(hdc, cmeta, content_x + 34, cur_y + 28, content_w - 400, 18, RGB(134, 134, 139));

                    int32_t bx = content_x + content_w - 356;
                    add_btn(bx, cur_y + 11, 62, 32, UiControlId::LibEditClipBase, c.id, L"编辑"); bx += 70;
                    add_btn(bx, cur_y + 11, 68, 32, UiControlId::LibExportClipBase, c.id, L"导出", true); bx += 76;
                    add_btn(bx, cur_y + 11, 62, 32, UiControlId::LibShareClipBase, c.id, L"分享"); bx += 70;
                    add_btn(bx, cur_y + 11, 62, 32, UiControlId::LibCopyClipBase, c.id, L"复制"); bx += 70;
                    add_btn(bx, cur_y + 11, 56, 32, UiControlId::LibDeleteClipBase, c.id, L"删除", false, true);
                    cur_y += 62;
                }
            }
            cur_y += 10;
        }

        // C. Screenshots
        if (library_filter_mode_ == 0 || library_filter_mode_ == 3) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"屏幕截图", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto shots = db_.query_screenshots();
            if (shots.empty()) {
                draw_round_box(hdc, content_x, cur_y, content_w, 52, 12, RGB(16, 16, 20), RGB(28, 28, 36));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无屏幕截图", content_x, cur_y, content_w, 52, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                size_t max_shots = std::min<size_t>(shots.size(), 3);
                for (size_t i = 0; i < max_shots; ++i) {
                    const auto& s = shots[i];
                    draw_round_box(hdc, content_x, cur_y, content_w, 50, 12, RGB(18, 18, 23), RGB(32, 32, 40));
                    draw_round_box(hdc, content_x + 16, cur_y + 16, 6, 18, 4, RGB(191, 90, 242), RGB(191, 90, 242));

                    SelectObject(hdc, fontSub);
                    std::wstring fname = std::filesystem::path(s.file_path).filename().wstring();
                    draw_text_w(hdc, fname.empty() ? L"截图" : fname, content_x + 34, cur_y + 7, 320, 20, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    wchar_t smeta[128];
                    std::swprintf(smeta, 128, L"%ux%u · %ls · %llu KB", s.width, s.height, utf8_to_wide(to_string(s.format)).c_str(), static_cast<unsigned long long>(s.size_bytes / 1024));
                    draw_text_w(hdc, smeta, content_x + 34, cur_y + 26, 360, 18, RGB(134, 134, 139));

                    add_btn(content_x + content_w - 142, cur_y + 9, 64, 32, UiControlId::LibCopyShotBase, s.id, L"复制");
                    add_btn(content_x + content_w - 70, cur_y + 9, 56, 32, UiControlId::LibDeleteShotBase, s.id, L"删除", false, true);
                    cur_y += 58;
                }
            }
        }
    } else if (active_tab_ == MainViewTab::ClipEditor) {
        auto snap = timeline_.get_snapshot();

        // Cinema Stage Card
        int32_t stage_x = content_x;
        int32_t stage_y = 86;
        int32_t stage_w = content_w;
        int32_t stage_h = height - 290;
        draw_round_box(hdc, stage_x, stage_y, stage_w, stage_h, 16, RGB(15, 15, 20), RGB(30, 30, 38));

        // 16:9 Live Preview Canvas inside Stage
        int32_t vid_h = stage_h - 32;
        int32_t vid_w = std::min<int32_t>(stage_w - 48, (vid_h * 16) / 9);
        int32_t vid_x = stage_x + (stage_w - vid_w) / 2;
        int32_t vid_y = stage_y + 16;

        draw_round_box(hdc, vid_x - 2, vid_y - 2, vid_w + 4, vid_h + 4, 8, RGB(8, 8, 10), RGB(40, 40, 50));
        HDC hdcScreen = GetDC(nullptr);
        if (hdcScreen) {
            int scr_w = GetSystemMetrics(SM_CXSCREEN);
            int scr_h = GetSystemMetrics(SM_CYSCREEN);
            SetStretchBltMode(hdc, HALFTONE);
            StretchBlt(hdc, vid_x, vid_y, vid_w, vid_h, hdcScreen, 0, 0, scr_w, scr_h, SRCCOPY);
            ReleaseDC(nullptr, hdcScreen);
        }

        // Minimal Stage Overlay Badges
        draw_round_box(hdc, stage_x + 20, stage_y + 20, 82, 28, 14, RGB(18, 18, 24), RGB(42, 42, 54));
        SelectObject(hdc, fontSub);
        draw_text_w(hdc, L"📽️ LIVE", stage_x + 20, stage_y + 20, 82, 28, RGB(245, 245, 247), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        wchar_t tc_buf[64];
        std::swprintf(
            tc_buf,
            64,
            L"%ls  ·  %.1fx",
            format_mm_ss(snap.playhead_ms).c_str(),
            snap.playback_rate);
        draw_round_box(hdc, stage_x + stage_w - 134, stage_y + stage_h - 46, 114, 28, 14, RGB(18, 18, 24), RGB(42, 42, 54));
        SelectObject(hdc, fontBody);
        draw_text_w(hdc, tc_buf, stage_x + stage_w - 134, stage_y + stage_h - 46, 114, 28, RGB(212, 212, 216), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Floating Apple Share Sheet Modal over Stage (if open)
        if (share_modal_open_) {
            int32_t mw = 480, mh = 250;
            int32_t mx = stage_x + (stage_w - mw) / 2;
            int32_t my = stage_y + (stage_h - mh) / 2;
            draw_round_box(hdc, mx, my, mw, mh, 18, RGB(22, 22, 28), RGB(52, 52, 66));

            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"分享片段", mx + 24, my + 18, 160, 24, RGB(245, 245, 247));
            add_btn(mx + mw - 74, my + 16, 54, 28, UiControlId::EdCloseShareModal, 0, L"完成");

            // Crisp QR Code
            int32_t qr_size = 150;
            int32_t qr_x = mx + 24;
            int32_t qr_y = my + 60;
            draw_round_box(hdc, qr_x - 8, qr_y - 8, qr_size + 16, qr_size + 16, 12, RGB(255, 255, 255), RGB(255, 255, 255));
            uint32_t dim = active_qr_matrix_.dimension > 0 ? active_qr_matrix_.dimension : 25;
            int32_t cell = qr_size / static_cast<int32_t>(dim);
            for (uint32_t r = 0; r < dim; ++r) {
                for (uint32_t c = 0; c < dim; ++c) {
                    if (r * dim + c < active_qr_matrix_.modules.size() && active_qr_matrix_.modules[r * dim + c]) {
                        fill_solid_rect(hdc, qr_x + static_cast<int>(c) * cell, qr_y + static_cast<int>(r) * cell, cell, cell, RGB(0, 0, 0));
                    }
                }
            }

            int32_t sx = qr_x + qr_size + 26;
            int32_t sw = mw - (qr_size + 74);
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(active_lan_share_.url), sx, my + 62, sw, 20, RGB(245, 245, 247));
            draw_text_w(hdc, utf8_to_wide(active_cloud_share_.url + (active_cloud_share_.revoked ? " (已撤销)" : "")), sx, my + 88, sw, 20, RGB(134, 134, 139));

            add_btn(sx, my + 126, 124, 34, UiControlId::EdCopyLanUrl, 0, L"复制局域网链接", true);
            add_btn(sx + 132, my + 126, 124, 34, UiControlId::EdCopyCloudUrl, 0, L"复制云端链接");
            add_btn(sx, my + 170, 100, 32, UiControlId::EdRevokeShare, 0, L"撤销分享", false, true);
        }

        // Apple Final Cut Style Timeline Scrubber
        int32_t tl_y = stage_y + stage_h + 22;
        timeline_scrub_rect_ = ScreenRect{content_x, tl_y, content_w, 48};
        draw_round_box(hdc, timeline_scrub_rect_.x, timeline_scrub_rect_.y, timeline_scrub_rect_.width, timeline_scrub_rect_.height, 14, RGB(18, 18, 24), RGB(34, 34, 44));

        // Inner buffered track
        draw_round_box(hdc, timeline_scrub_rect_.x + 8, timeline_scrub_rect_.y + 16, timeline_scrub_rect_.width - 16, 16, 8, RGB(26, 42, 74), RGB(36, 58, 102));

        int64_t min_t = snap.earliest_playable_ms;
        int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
        int64_t span = std::max<int64_t>(1, max_t - min_t);

        // Golden Trim Range Box
        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs) {
            int x1 = timeline_scrub_rect_.x + static_cast<int>(((cs - min_t) * timeline_scrub_rect_.width) / span);
            int x2 = timeline_scrub_rect_.x + static_cast<int>(((ce - min_t) * timeline_scrub_rect_.width) / span);
            x1 = std::clamp(x1, timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 4);
            x2 = std::clamp(x2, timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 4);
            draw_round_box(hdc, x1, timeline_scrub_rect_.y + 6, std::max(8, x2 - x1), timeline_scrub_rect_.height - 12, 8, RGB(92, 68, 12), RGB(255, 214, 10));
        }

        // Event Marker Dots
        for (const auto& m : snap.markers) {
            int mx = timeline_scrub_rect_.x + static_cast<int>(((m.timestamp_ms - min_t) * timeline_scrub_rect_.width) / span);
            if (mx >= timeline_scrub_rect_.x + 6 && mx <= timeline_scrub_rect_.x + timeline_scrub_rect_.width - 6) {
                COLORREF mc = (m.type == MarkerType::AppSdkEvent) ? RGB(255, 159, 10) : RGB(10, 132, 255);
                draw_round_box(hdc, mx - 3, timeline_scrub_rect_.y + 10, 6, timeline_scrub_rect_.height - 20, 4, mc, mc);
            }
        }

        // Playhead Needle
        int px = timeline_scrub_rect_.x + static_cast<int>(((snap.playhead_ms - min_t) * timeline_scrub_rect_.width) / span);
        px = std::clamp(px, timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 6);
        draw_round_box(hdc, px - 1, timeline_scrub_rect_.y + 2, 3, timeline_scrub_rect_.height - 4, 2, RGB(255, 69, 58), RGB(255, 69, 58));

        // Hover Time Pill
        if (hover_x_ >= timeline_scrub_rect_.x && hover_x_ <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
            hover_y_ >= timeline_scrub_rect_.y && hover_y_ <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
            double h_ratio = static_cast<double>(hover_x_ - timeline_scrub_rect_.x) / static_cast<double>(std::max(1, timeline_scrub_rect_.width));
            int64_t h_ms = min_t + static_cast<int64_t>(h_ratio * span);
            int tip_x = std::clamp(hover_x_ - 36, content_x, width - 100);
            draw_round_box(hdc, tip_x, timeline_scrub_rect_.y - 28, 72, 22, 10, RGB(28, 28, 36), RGB(48, 48, 60));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, format_mm_ss(h_ms), tip_x, timeline_scrub_rect_.y - 28, 72, 22, RGB(245, 245, 247), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // Centered Transport & Clip Action Pills
        int32_t row1_y = tl_y + 66;
        int32_t cx = content_x + (content_w - 758) / 2;
        add_btn(cx, row1_y, 76, 34, UiControlId::EdPrevEvent, 0, L"⏮ 事件"); cx += 84;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdRewind5s, 0, L"⏪ 5s"); cx += 76;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdStepBack, 0, L"◀ 1帧"); cx += 76;
        add_btn(cx, row1_y, 88, 34, UiControlId::EdPlayPause, 0, snap.is_playing ? L"⏸ 暂停" : L"▶ 播放", true); cx += 96;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdStepForward, 0, L"1帧 ▶"); cx += 76;
        add_btn(cx, row1_y, 68, 34, UiControlId::EdFastForward5s, 0, L"5s ⏩"); cx += 76;
        add_btn(cx, row1_y, 76, 34, UiControlId::EdNextEvent, 0, L"事件 ⏭"); cx += 84;
        wchar_t spd_lbl[32];
        std::swprintf(spd_lbl, 32, L"%.1fx", snap.playback_rate);
        add_btn(cx, row1_y, 68, 34, UiControlId::EdCycleSpeed, 0, spd_lbl); cx += 76;
        add_btn(cx, row1_y, 84, 34, UiControlId::EdEmitDemoSdkEvent, 0, L"模拟高光");

        int32_t row2_y = row1_y + 46;
        int32_t ex = content_x + (content_w - 742) / 2;
        add_btn(ex, row2_y, 92, 36, UiControlId::EdBeginClipDraft, 0, L"新建选区"); ex += 100;
        add_btn(ex, row2_y, 84, 36, UiControlId::EdSetClipStart, 0, L"[ 设起点"); ex += 92;
        add_btn(ex, row2_y, 84, 36, UiControlId::EdSetClipEnd, 0, L"设终点 ]"); ex += 92;
        add_btn(ex, row2_y, 104, 36, UiControlId::EdSaveClipInstant, 0, L"保存片段", true); ex += 112;
        add_btn(ex, row2_y, 104, 36, UiControlId::EdExportMp4, 0, L"导出 MP4", true); ex += 112;
        add_btn(ex, row2_y, 96, 36, UiControlId::EdCopyVideoFile, 0, L"复制视频"); ex += 104;
        add_btn(ex, row2_y, 96, 36, UiControlId::EdOpenShareModal, 0, L"扫码分享");
    } else {
        // =====================================================================
        // Apple System Settings Minimalist Two-Column Layout (Zero sub-labels)
        // =====================================================================
        int32_t col_gap = 24;
        int32_t col_w = (content_w - col_gap) / 2;
        int32_t col1_x = content_x;
        int32_t col2_x = content_x + col_w + col_gap;

        // Group Containers
        draw_round_box(hdc, col1_x, 88, col_w, 468, 14, RGB(18, 18, 23), RGB(32, 32, 40));
        draw_round_box(hdc, col2_x, 88, col_w, 468, 14, RGB(18, 18, 23), RGB(32, 32, 40));

        auto draw_row = [&](int32_t x, int32_t y, const std::wstring& label, UiControlId id, const std::wstring& val_text, bool is_toggle, bool toggle_on, bool draw_divider = true) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, label, x + 20, y, col_w - 190, 52, RGB(245, 245, 247));
            if (is_toggle) {
                add_btn(x + col_w - 66, y + 14, 46, 24, id, 0, L"", false, false, toggle_on, true);
            } else {
                add_btn(x + col_w - 164, y + 10, 144, 32, id, 0, val_text);
            }
            if (draw_divider) {
                fill_solid_rect(hdc, x + 20, y + 51, col_w - 40, 1, RGB(28, 28, 36));
            }
        };

        int32_t y1 = 88;
        draw_row(col1_x, y1, L"录制模式", UiControlId::SetCycleRecordingMode, display_mode_w(cfg.recording_mode), false, false); y1 += 52;
        draw_row(col1_x, y1, L"捕获目标", UiControlId::SetCycleCaptureTarget, display_target_w(cfg.capture_target.type), false, false); y1 += 52;
        draw_row(col1_x, y1, L"分辨率", UiControlId::SetCycleResolution, display_res_w(cfg.resolution), false, false); y1 += 52;
        draw_row(col1_x, y1, L"帧率", UiControlId::SetCycleFrameRate, std::to_wstring(static_cast<uint32_t>(cfg.frame_rate)) + L" FPS", false, false); y1 += 52;
        draw_row(col1_x, y1, L"编码格式", UiControlId::SetCycleVideoCodec, utf8_to_wide(to_string(cfg.video_codec)), false, false); y1 += 52;
        draw_row(col1_x, y1, L"画质与码率", UiControlId::SetCycleQualityBitrate, display_quality_w(cfg.quality, cfg.video_bitrate_kbps), false, false); y1 += 52;
        draw_row(col1_x, y1, L"HDR", UiControlId::SetToggleHdr, L"", true, cfg.hdr_enabled); y1 += 52;
        draw_row(col1_x, y1, L"显示鼠标指针", UiControlId::SetToggleCursor, L"", true, cfg.capture_cursor); y1 += 52;
        draw_row(col1_x, y1, L"循环缓存时长", UiControlId::SetCycleBufferDuration, std::to_wstring(cfg.buffer_duration_sec / 60) + L" 分钟", false, false, false);

        int32_t y2 = 88;
        draw_row(col2_x, y2, L"循环缓存上限", UiControlId::SetCycleBufferSize, std::to_wstring(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)) + L" GB", false, false); y2 += 52;
        draw_row(col2_x, y2, L"系统声音", UiControlId::SetToggleSystemAudio, L"", true, cfg.audio.system_output.enabled); y2 += 52;
        draw_row(col2_x, y2, L"麦克风", UiControlId::SetToggleMicAudio, L"", true, cfg.audio.microphone_input.enabled); y2 += 52;
        draw_row(col2_x, y2, L"悬浮窗展开时间轴", UiControlId::SetToggleHudExpanded, L"", true, cfg.hud.expanded_mode); y2 += 52;
        draw_row(col2_x, y2, L"悬浮窗透明度", UiControlId::SetCycleHudOpacity, std::to_wstring(static_cast<int>(cfg.hud.opacity * 100)) + L"%", false, false); y2 += 52;
        draw_row(col2_x, y2, L"悬浮窗鼠标穿透", UiControlId::SetToggleHudClickThrough, L"", true, cfg.hud.mouse_click_through); y2 += 52;
        draw_row(col2_x, y2, L"开机自动启动", UiControlId::SetToggleAutostart, L"", true, cfg.start_with_windows); y2 += 52;
        draw_row(col2_x, y2, L"关闭时最小化到托盘", UiControlId::SetToggleMinimizeToTray, L"", true, cfg.minimize_to_tray_on_close); y2 += 52;
        draw_row(col2_x, y2, L"锁屏自动暂停", UiControlId::SetTogglePauseOnLock, L"", true, cfg.pause_on_lock_screen, false);

        // Bottom Shortcuts & App Rules Card
        int32_t bot_y = 576;
        draw_round_box(hdc, content_x, bot_y, content_w, 64, 14, RGB(18, 18, 23), RGB(32, 32, 40));
        SelectObject(hdc, fontBody);
        draw_text_w(
            hdc,
            L"录制 Ctrl+F11   ·   打点 Ctrl+F12   ·   闪存30s Ctrl+Shift+F11   ·   闪存5m Ctrl+Shift+F12   ·   悬浮窗 Ctrl+Shift+Space   ·   截图 Ctrl+Shift+S",
            content_x + 20,
            bot_y,
            content_w - 280,
            64,
            RGB(134, 134, 139));

        std::wstring rule_lbl = L"应用规则 (" + std::to_wstring(cfg.app_profiles.size()) + L")";
        add_btn(content_x + content_w - 236, bot_y + 16, 114, 32, UiControlId::SetAddSampleAppProfile, 0, rule_lbl);
        add_btn(content_x + content_w - 112, bot_y + 16, 94, 32, UiControlId::SetResetDefaults, 0, L"恢复默认", false, true);
    }

    // =========================================================================
    // 4. Render All Interactive Buttons & iOS Toggle Switches
    // =========================================================================
    SelectObject(hdc, fontSub);
    for (const auto& btn : buttons_) {
        bool hovered = (hover_x_ >= btn.x && hover_x_ <= btn.x + btn.w && hover_y_ >= btn.y && hover_y_ <= btn.y + btn.h);
        if (btn.is_toggle) {
            draw_ios_switch(hdc, btn.x, btn.y, btn.w, btn.h, btn.active, hovered);
            continue;
        }

        COLORREF bg = RGB(26, 26, 34);
        COLORREF border = RGB(40, 40, 52);
        COLORREF fg = RGB(245, 245, 247);

        if (btn.primary) {
            bg = hovered ? RGB(40, 150, 255) : RGB(10, 132, 255);
            border = bg;
            fg = RGB(255, 255, 255);
        } else if (btn.danger) {
            bg = hovered ? RGB(255, 69, 58) : RGB(68, 22, 24);
            border = hovered ? RGB(255, 69, 58) : RGB(110, 34, 38);
            fg = hovered ? RGB(255, 255, 255) : RGB(255, 110, 102);
        } else if (btn.active) {
            bg = RGB(34, 34, 46);
            border = RGB(62, 62, 82);
            fg = RGB(255, 255, 255);
        } else if (hovered) {
            bg = RGB(36, 36, 46);
            border = RGB(54, 54, 68);
        }

        draw_round_box(hdc, btn.x, btn.y, btn.w, btn.h, 10, bg, border);
        draw_text_w(hdc, btn.label, btn.x, btn.y, btn.w, btn.h, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    DeleteObject(fontHero);
    DeleteObject(fontBrand);
    DeleteObject(fontSub);
    DeleteObject(fontBody);
#else
    (void)hdc_ptr;
    (void)width;
    (void)height;
#endif
}

void MainWindow::render() {
#ifdef _WIN32
    if (hwnd_ == 0 || !visible_) return;
    InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
#endif
}

}  // namespace gamers_recorder
