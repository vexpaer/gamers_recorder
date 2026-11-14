#include "gamers_recorder/ui/main_window.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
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

void fill_solid_rect(HDC hdc, int x, int y, int w, int h, COLORREF color) {
    RECT rc{x, y, x + w, y + h};
    HBRUSH br = CreateSolidBrush(color);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

void draw_text_w(HDC hdc, const std::wstring& text, int x, int y, int w, int h, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    RECT rc{x, y, x + w, y + h};
    SetTextColor(hdc, color);
    DrawTextW(hdc, text.c_str(), -1, &rc, flags | DT_NOPREFIX);
}

LRESULT CALLBACK MainWindowWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcA(hwnd, msg, wParam, lParam);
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
                return 0;  // Minimized to tray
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

    HWND hwnd = CreateWindowExA(
        0,
        wc.lpszClassName,
        "gamers_recorder v0.1.0 - Windows 全局即时回放与轻量剪辑中心",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1260,
        820,
        nullptr,
        nullptr,
        wc.hInstance,
        this);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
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
            tray_->show_balloon_notification(
                "gamers_recorder 已最小化到托盘",
                "后台即时回放仍在继续运行。按 Ctrl+Shift+Space 可唤起半透明悬浮面板，右键托盘图标可退出程序。",
                false);
        }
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
    if (active_tab_ == MainViewTab::ClipEditor &&
        x >= timeline_scrub_rect_.x && x <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
        y >= timeline_scrub_rect_.y && y <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
        seek_timeline_from_x(x);
        if (right_button) {
            // Section 4.2: Right-click timeline to add user marker
            int64_t mid = timeline_.add_user_marker(timeline_.playhead_ms(), "时间轴右键标记", "通过右键点击时间轴添加");
            if (mid > 0) {
                status_banner_ = "✓ 已在时间轴位置 " + std::to_string(timeline_.playhead_ms()) + " ms 添加用户标记";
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
            break;
        case UiControlId::TabClipEditor:
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::TabSettings:
            active_tab_ = MainViewTab::Settings;
            break;

        // Top Toolbar
        case UiControlId::TopToggleManualRec:
            if (callbacks_.toggle_manual_recording) callbacks_.toggle_manual_recording();
            status_banner_ = "✓ 已切换手动/后台录制状态 (Ctrl+F11)";
            break;
        case UiControlId::TopPauseResume:
            if (callbacks_.toggle_pause_resume) callbacks_.toggle_pause_resume();
            status_banner_ = "✓ 已切换暂停/恢复录制状态 (Ctrl+Shift+F10)";
            break;
        case UiControlId::TopAddMarker: {
            int64_t mid = timeline_.add_user_marker(0, "手动打点标记", "通过顶部工具栏添加");
            status_banner_ = (mid > 0) ? "✓ 已在当前进度添加时间轴标记 (Ctrl+F12)" : "⚠ 当前无活动录制会话";
            break;
        }
        case UiControlId::TopSave30s: {
            int64_t cid = clip_editor_.save_recent_seconds(30, "即时回放 30s");
            status_banner_ = (cid > 0)
                                 ? ("✓ 已立即保存最近 30 秒片段 (ID #" + std::to_string(cid) + "，受保护免覆盖)")
                                 : "⚠ 保存片段失败";
            break;
        }
        case UiControlId::TopTakeScreenshot:
            if (callbacks_.take_screenshot) callbacks_.take_screenshot();
            status_banner_ = "✓ 已截取屏幕并自动入库、添加时间轴标记 (Ctrl+Shift+S)";
            break;
        case UiControlId::TopToggleHud:
            if (callbacks_.toggle_floating_hud) callbacks_.toggle_floating_hud();
            status_banner_ = "✓ 已切换半透明悬浮面板显示状态 (Ctrl+Shift+Space)";
            break;

        // Library controls
        case UiControlId::LibFilterAll: library_filter_mode_ = 0; break;
        case UiControlId::LibFilterSessions: library_filter_mode_ = 1; break;
        case UiControlId::LibFilterClips: library_filter_mode_ = 2; break;
        case UiControlId::LibFilterScreenshots: library_filter_mode_ = 3; break;
        case UiControlId::LibCleanupCache: {
            uint32_t ev = ring_buffer_.enforce_limits();
            status_banner_ = "✓ 环形缓存检查完成，已清理超限未保护分段: " + std::to_string(ev) + " 个";
            break;
        }
        case UiControlId::LibOpenSessionBase: {
            timeline_.set_active_session(item_id);
            clip_editor_.begin_clip_at_playhead();
            active_tab_ = MainViewTab::ClipEditor;
            status_banner_ = "✓ 已在剪辑器中加载会话 #" + std::to_string(item_id);
            break;
        }
        case UiControlId::LibQuickClipSessionBase: {
            timeline_.set_active_session(item_id);
            int64_t cid = clip_editor_.save_recent_seconds(30, "会话 #" + std::to_string(item_id) + " 片段");
            status_banner_ = "✓ 已从会话 #" + std::to_string(item_id) + " 创建受保护片段 #" + std::to_string(cid);
            break;
        }
        case UiControlId::LibEditClipBase: {
            clip_editor_.open_saved_clip(item_id);
            active_tab_ = MainViewTab::ClipEditor;
            status_banner_ = "✓ 已打开片段 #" + std::to_string(item_id) + "，可非破坏性调整起止边界";
            break;
        }
        case UiControlId::LibExportClipBase: {
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(config_mgr_.get_config().media_library_dir) / "exports" /
                               ("clip_" + std::to_string(item_id) + ".mp4");
            opts.keep_original_quality = true;
            auto res = clip_editor_.export_clip_to_mp4(item_id, opts);
            status_banner_ = res.success
                                 ? ("✓ MP4 导出成功: " + res.output_path.string() + " (" + std::to_string(res.exported_bytes) + " 字节)")
                                 : ("⚠ 导出失败: " + res.error_message);
            break;
        }
        case UiControlId::LibShareClipBase: {
            shared_clip_id_ = item_id;
            active_lan_share_ = share_mgr_.create_lan_share(item_id);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(item_id, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            active_tab_ = MainViewTab::ClipEditor;
            status_banner_ = "✓ 已为片段 #" + std::to_string(item_id) + " 生成局域网扫码下载与 48 小时临时分享链接";
            break;
        }
        case UiControlId::LibCopyClipBase: {
            auto c = db_.get_clip(item_id);
            if (c.has_value()) {
                std::string path = c->exported_mp4_path.empty()
                                       ? (config_mgr_.get_config().media_library_dir + "/exports/clip_" + std::to_string(item_id) + ".mp4")
                                       : c->exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(path);
                status_banner_ = "✓ 已复制片段文件到系统剪贴板: " + path;
            }
            break;
        }
        case UiControlId::LibDeleteClipBase: {
            clip_editor_.delete_clip(item_id);
            status_banner_ = "✓ 已删除片段 #" + std::to_string(item_id) + " 并释放对应分段保护引用";
            break;
        }
        case UiControlId::LibCopyShotBase: {
            auto shots = db_.query_screenshots();
            for (const auto& s : shots) {
                if (s.id == item_id) {
                    clip_editor_.copy_screenshot_to_clipboard(s.file_path);
                    status_banner_ = "✓ 已复制截图到系统剪贴板: " + s.file_path;
                    break;
                }
            }
            break;
        }
        case UiControlId::LibDeleteShotBase: {
            db_.delete_screenshot(item_id, true);
            status_banner_ = "✓ 已删除截图 #" + std::to_string(item_id);
            break;
        }

        // Clip Editor controls
        case UiControlId::EdPrevEvent: {
            auto ev = timeline_.jump_to_prev_event();
            status_banner_ = ev.has_value() ? ("✓ 已跳转到上一事件: " + ev->name) : "ℹ 前方无更早事件标记";
            break;
        }
        case UiControlId::EdRewind5s:
            timeline_.rewind(5000);
            break;
        case UiControlId::EdStepBack:
            timeline_.step_frames(-1);
            status_banner_ = "✓ 逐帧后退 1 帧 (当前: " + std::to_string(timeline_.playhead_ms()) + " ms)";
            break;
        case UiControlId::EdPlayPause:
            timeline_.toggle_play_pause();
            status_banner_ = timeline_.is_playing() ? "▶ 正在回放时间轴" : "⏸ 已暂停时间轴回放";
            break;
        case UiControlId::EdStepForward:
            timeline_.step_frames(1);
            status_banner_ = "✓ 逐帧前进 1 帧 (当前: " + std::to_string(timeline_.playhead_ms()) + " ms)";
            break;
        case UiControlId::EdFastForward5s:
            timeline_.fast_forward(5000);
            break;
        case UiControlId::EdNextEvent: {
            auto ev = timeline_.jump_to_next_event();
            status_banner_ = ev.has_value() ? ("✓ 已跳转到下一事件: " + ev->name) : "ℹ 后方无更多事件标记";
            break;
        }
        case UiControlId::EdCycleSpeed: {
            double r = timeline_.playback_rate();
            double next_r = (r < 0.9) ? 1.0 : (r < 1.4 ? 1.5 : (r < 1.9 ? 2.0 : (r < 3.5 ? 4.0 : 0.5)));
            timeline_.set_playback_rate(next_r);
            char buf[64];
            std::snprintf(buf, sizeof(buf), "✓ 回放倍速已切换为 %.1fx", next_r);
            status_banner_ = buf;
            break;
        }
        case UiControlId::EdEmitDemoSdkEvent: {
            if (ipc_server_) {
                ipc_server_->process_incoming_json_payload(
                    R"json({"name":"五杀高光 (Pentakill)","description":"SDK 实时推送游戏事件","icon":"trophy","color":"#F59E0B","game_state":"InGame","game_mode":"Ranked"})json");
                status_banner_ = "✓ 已通过本地 Named Pipe SDK 接口写入游戏高光事件标记";
            }
            break;
        }
        case UiControlId::EdBeginClipDraft:
            clip_editor_.begin_clip_at_playhead();
            status_banner_ = "✓ 已在当前播放头前后创建剪辑选区，可调整起止边界";
            break;
        case UiControlId::EdSetClipStart:
            clip_editor_.set_clip_start(timeline_.playhead_ms());
            status_banner_ = "✓ 已将片段起点设为 " + std::to_string(clip_editor_.draft_start_ms()) + " ms";
            break;
        case UiControlId::EdSetClipEnd:
            clip_editor_.set_clip_end(timeline_.playhead_ms());
            status_banner_ = "✓ 已将片段终点设为 " + std::to_string(clip_editor_.draft_end_ms()) + " ms";
            break;
        case UiControlId::EdSaveClipInstant: {
            if (clip_editor_.draft_end_ms() <= clip_editor_.draft_start_ms()) {
                clip_editor_.begin_clip_at_playhead();
            }
            int64_t cid = clip_editor_.save_draft_clip("高光剪辑_" + std::to_string(current_unix_ms() % 10000), "剪辑器保存");
            status_banner_ = (cid > 0)
                                 ? ("✓ 片段 #" + std::to_string(cid) + " 元数据已瞬时保存，底层分段已锁定保护")
                                 : "⚠ 保存片段失败";
            break;
        }
        case UiControlId::EdExportMp4: {
            auto clips = db_.query_clips();
            int64_t target_cid = clips.empty() ? clip_editor_.save_recent_seconds(30, "导出片段") : clips.front().id;
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(config_mgr_.get_config().media_library_dir) / "exports" /
                               ("clip_" + std::to_string(target_cid) + ".mp4");
            opts.keep_original_quality = true;
            auto res = clip_editor_.export_clip_to_mp4(target_cid, opts);
            status_banner_ = res.success
                                 ? ("✓ 已流式导出 MP4: " + res.output_path.string() + " (直接复用分段: " + std::to_string(res.stream_copied_segments) + ")")
                                 : "⚠ MP4 导出失败";
            break;
        }
        case UiControlId::EdCopyVideoFile: {
            auto clips = db_.query_clips();
            if (!clips.empty()) {
                std::string p = clips.front().exported_mp4_path.empty()
                                    ? (config_mgr_.get_config().media_library_dir + "/exports/clip_" + std::to_string(clips.front().id) + ".mp4")
                                    : clips.front().exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(p);
                status_banner_ = "✓ 已复制视频文件到剪贴板: " + p;
            }
            break;
        }
        case UiControlId::EdOpenShareModal: {
            auto clips = db_.query_clips();
            int64_t target_cid = clips.empty() ? clip_editor_.save_recent_seconds(30, "分享片段") : clips.front().id;
            shared_clip_id_ = target_cid;
            active_lan_share_ = share_mgr_.create_lan_share(target_cid);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(target_cid, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            status_banner_ = "✓ 已打开局域网扫码配对与 48 小时临时链接分享面板";
            break;
        }
        case UiControlId::EdCopyLanUrl:
            clip_editor_.copy_share_link_to_clipboard(active_lan_share_.url);
            status_banner_ = "✓ 已复制局域网手机下载链接: " + active_lan_share_.url;
            break;
        case UiControlId::EdCopyCloudUrl:
            clip_editor_.copy_share_link_to_clipboard(active_cloud_share_.url);
            status_banner_ = "✓ 已复制 48 小时临时分享链接: " + active_cloud_share_.url;
            break;
        case UiControlId::EdRevokeShare:
            share_mgr_.revoke_share(active_cloud_share_.token);
            active_cloud_share_.revoked = true;
            status_banner_ = "✓ 已提前撤销临时分享链接 (Token: " + active_cloud_share_.token + ")";
            break;
        case UiControlId::EdCloseShareModal:
            share_modal_open_ = false;
            break;

        // Settings interactive toggles
        case UiControlId::SetCycleRecordingMode: {
            auto cfg = config_mgr_.get_config();
            if (cfg.recording_mode == RecordingMode::Background) cfg.recording_mode = RecordingMode::Manual;
            else if (cfg.recording_mode == RecordingMode::Manual) cfg.recording_mode = RecordingMode::Off;
            else cfg.recording_mode = RecordingMode::Background;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (callbacks_.on_apply_config) callbacks_.on_apply_config();
            status_banner_ = "✓ 录制模式已切换为: " + to_string(cfg.recording_mode);
            break;
        }
        case UiControlId::SetCycleCaptureTarget: {
            auto cfg = config_mgr_.get_config();
            int next = (static_cast<int>(cfg.capture_target.type) + 1) % 8;
            cfg.capture_target.type = static_cast<CaptureTargetType>(next);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "✓ 捕获目标模式已切换为: " + to_string(cfg.capture_target.type);
            break;
        }
        case UiControlId::SetCycleResolution: {
            auto cfg = config_mgr_.get_config();
            int next = (static_cast<int>(cfg.resolution) + 1) % 5;
            cfg.resolution = static_cast<ResolutionPreset>(next);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "✓ 录制分辨率已切换为: " + to_string(cfg.resolution);
            break;
        }
        case UiControlId::SetCycleFrameRate: {
            auto cfg = config_mgr_.get_config();
            if (cfg.frame_rate == FrameRatePreset::FPS60) cfg.frame_rate = FrameRatePreset::FPS120;
            else if (cfg.frame_rate == FrameRatePreset::FPS120) cfg.frame_rate = FrameRatePreset::FPS30;
            else cfg.frame_rate = FrameRatePreset::FPS60;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "✓ 录制帧率已切换为: " + std::to_string(static_cast<uint32_t>(cfg.frame_rate)) + " FPS";
            break;
        }
        case UiControlId::SetCycleVideoCodec: {
            auto cfg = config_mgr_.get_config();
            int next = (static_cast<int>(cfg.video_codec) + 1) % 3;
            cfg.video_codec = static_cast<VideoCodec>(next);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "✓ 视频硬件编码格式已切换为: " + to_string(cfg.video_codec);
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
            status_banner_ = "✓ 画质与码率已切换为: " + to_string(cfg.quality) + " (" + std::to_string(cfg.video_bitrate_kbps / 1000) + " Mbps)";
            break;
        }
        case UiControlId::SetToggleHdr: {
            auto cfg = config_mgr_.get_config();
            cfg.hdr_enabled = !cfg.hdr_enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = std::string("✓ HDR 捕获与导出已") + (cfg.hdr_enabled ? "开启" : "关闭");
            break;
        }
        case UiControlId::SetToggleCursor: {
            auto cfg = config_mgr_.get_config();
            cfg.capture_cursor = !cfg.capture_cursor;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = std::string("✓ 鼠标指针录制已设为: ") + (cfg.capture_cursor ? "显示" : "隐藏");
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
            status_banner_ = "✓ 后台循环缓存时长上限已设为: " + std::to_string(cfg.buffer_duration_sec / 60) + " 分钟";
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
            status_banner_ = "✓ 后台循环缓存磁盘上限已设为: " + std::to_string(next_gb) + " GB";
            break;
        }
        case UiControlId::SetToggleSystemAudio: {
            auto cfg = config_mgr_.get_config();
            cfg.audio.system_output.enabled = !cfg.audio.system_output.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = std::string("✓ 系统输出音频 (WASAPI Loopback) 已") + (cfg.audio.system_output.enabled ? "启用" : "关闭");
            break;
        }
        case UiControlId::SetToggleMicAudio: {
            auto cfg = config_mgr_.get_config();
            cfg.audio.microphone_input.enabled = !cfg.audio.microphone_input.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = std::string("✓ 麦克风独立音轨 (WASAPI Input) 已") + (cfg.audio.microphone_input.enabled ? "启用" : "关闭");
            break;
        }
        case UiControlId::SetToggleHudExpanded: {
            if (hud_) {
                hud_->set_expanded_mode(!hud_->is_expanded_mode());
                status_banner_ = std::string("✓ 悬浮面板默认模式已设为: ") + (hud_->is_expanded_mode() ? "展开完整时间轴" : "紧凑状态栏");
            }
            break;
        }
        case UiControlId::SetCycleHudOpacity: {
            if (hud_) {
                float cur = hud_->opacity();
                float next = (cur > 0.85f) ? 0.72f : (cur < 0.78f ? 0.95f : 0.88f);
                hud_->set_opacity(next);
                status_banner_ = "✓ 悬浮面板透明度已设为: " + std::to_string(static_cast<int>(next * 100)) + "%";
            }
            break;
        }
        case UiControlId::SetToggleHudClickThrough: {
            if (hud_) {
                hud_->set_mouse_click_through(!hud_->is_mouse_click_through());
                status_banner_ = std::string("✓ 悬浮面板鼠标穿透模式已") + (hud_->is_mouse_click_through() ? "开启" : "关闭");
            }
            break;
        }
        case UiControlId::SetToggleAutostart: {
            auto cfg = config_mgr_.get_config();
            cfg.start_with_windows = !cfg.start_with_windows;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            TrayController::set_windows_autostart(cfg.start_with_windows);
            status_banner_ = std::string("✓ 开机自动启动已") + (cfg.start_with_windows ? "开启" : "关闭");
            break;
        }
        case UiControlId::SetToggleMinimizeToTray: {
            auto cfg = config_mgr_.get_config();
            cfg.minimize_to_tray_on_close = !cfg.minimize_to_tray_on_close;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = std::string("✓ 关闭主窗口时最小化到托盘已") + (cfg.minimize_to_tray_on_close ? "开启" : "关闭");
            break;
        }
        case UiControlId::SetTogglePauseOnLock: {
            auto cfg = config_mgr_.get_config();
            cfg.pause_on_lock_screen = !cfg.pause_on_lock_screen;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = std::string("✓ Windows 锁屏时自动暂停录制已") + (cfg.pause_on_lock_screen ? "开启" : "关闭");
            break;
        }
        case UiControlId::SetAddSampleAppProfile: {
            AppProfile cs2;
            cs2.exe_name = "cs2.exe";
            cs2.display_name = "Counter-Strike 2 (高帧率配置)";
            cs2.mode = RecordingMode::Background;
            cs2.fps = FrameRatePreset::FPS120;
            cs2.custom_bitrate_kbps = 35000;
            config_mgr_.set_app_profile(cs2);

            AppProfile keepass;
            keepass.exe_name = "keepass.exe";
            keepass.display_name = "KeePass 密码管理器 (隐私不录制)";
            keepass.mode = RecordingMode::Off;
            config_mgr_.set_app_profile(keepass);
            config_mgr_.save();
            status_banner_ = "✓ 已添加应用独立配置示例: cs2.exe (120FPS 后台录制) & keepass.exe (隐私不录制)";
            break;
        }
        case UiControlId::SetResetDefaults: {
            GlobalConfig def;
            def.hotkeys = ConfigManager::default_hotkeys();
            def.media_library_dir = config_mgr_.get_config().media_library_dir;
            def.screenshot_dir = config_mgr_.get_config().screenshot_dir;
            config_mgr_.update_config(def);
            config_mgr_.save();
            status_banner_ = "✓ 已恢复全部默认录制参数与默认全局快捷键";
            break;
        }
    }
}

void MainWindow::on_paint_hdc(void* hdc_ptr, int32_t width, int32_t height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    buttons_.clear();

    // Background #0B1120
    fill_solid_rect(hdc, 0, 0, width, height, RGB(11, 17, 32));

    HFONT fontTitle = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    HFONT fontSub = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    HFONT fontBody = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    SetBkMode(hdc, TRANSPARENT);

    // 1. Top Header Bar (0..64)
    fill_solid_rect(hdc, 0, 0, width, 64, RGB(15, 23, 42));
    fill_solid_rect(hdc, 0, 63, width, 1, RGB(30, 41, 59));

    SelectObject(hdc, fontTitle);
    draw_text_w(hdc, L"🎮 gamers_recorder  v0.1.0", 20, 8, 340, 28, RGB(248, 250, 252));
    SelectObject(hdc, fontBody);
    draw_text_w(hdc, L"Windows 原生全局即时回放 · 2秒分段环形缓存 · 硬件编码", 22, 36, 380, 20, RGB(148, 163, 184));

    // Recording state indicator pill
    RecordingState rec_state = callbacks_.get_recording_state ? callbacks_.get_recording_state() : RecordingState::BackgroundRecording;
    auto disk_stats = ring_buffer_.get_disk_usage_stats();
    COLORREF badge_bg = RGB(6, 78, 59);
    COLORREF badge_fg = RGB(110, 231, 183);
    std::wstring state_str = L"● 后台循环录制中";
    if (rec_state == RecordingState::ManualRecording) {
        badge_bg = RGB(127, 29, 29);
        badge_fg = RGB(252, 165, 165);
        state_str = L"● 手动录制中 (永久保存)";
    } else if (rec_state == RecordingState::Paused) {
        badge_bg = RGB(120, 53, 15);
        badge_fg = RGB(253, 230, 138);
        state_str = L"⏸ 录制已暂停";
    } else if (rec_state == RecordingState::Idle) {
        badge_bg = RGB(30, 41, 59);
        badge_fg = RGB(148, 163, 184);
        state_str = L"○ 未录制";
    }
    fill_solid_rect(hdc, 370, 14, 240, 36, badge_bg);
    SelectObject(hdc, fontSub);
    wchar_t badge_text[128];
    std::swprintf(badge_text, 128, L"%ls | 缓存 %lld s", state_str.c_str(), static_cast<long long>(disk_stats.unprotected_background_duration_ms / 1000));
    draw_text_w(hdc, badge_text, 378, 14, 224, 36, badge_fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Top Quick Action Buttons
    auto add_btn = [&](int32_t x, int32_t y, int32_t w, int32_t h, UiControlId id, int64_t item_id, const std::wstring& label, bool primary = false, bool danger = false, bool active = false) {
        buttons_.push_back({x, y, w, h, id, item_id, label, primary, danger, active});
    };

    int32_t tx = 625;
    add_btn(tx, 14, 102, 36, UiControlId::TopToggleManualRec, 0, rec_state == RecordingState::ManualRecording ? L"⏹ 停止手动录制" : L"🔴 手动录制", rec_state == RecordingState::ManualRecording, rec_state == RecordingState::ManualRecording);
    tx += 110;
    add_btn(tx, 14, 86, 36, UiControlId::TopPauseResume, 0, rec_state == RecordingState::Paused ? L"▶ 恢复录制" : L"⏸ 暂停录制");
    tx += 94;
    add_btn(tx, 14, 86, 36, UiControlId::TopAddMarker, 0, L"🔖 打点标记");
    tx += 94;
    add_btn(tx, 14, 102, 36, UiControlId::TopSave30s, 0, L"⚡ 保存最近30秒", true);
    tx += 110;
    add_btn(tx, 14, 74, 36, UiControlId::TopTakeScreenshot, 0, L"📷 截图");
    tx += 82;
    add_btn(tx, 14, 106, 36, UiControlId::TopToggleHud, 0, (hud_ && hud_->is_visible()) ? L"🪟 隐藏悬浮窗" : L"🪟 唤起悬浮窗", false, false, hud_ && hud_->is_visible());

    // 2. Sub-Header Navigation Bar (64..112)
    fill_solid_rect(hdc, 0, 64, width, 48, RGB(17, 24, 39));
    fill_solid_rect(hdc, 0, 111, width, 1, RGB(30, 41, 59));

    add_btn(20, 70, 190, 36, UiControlId::TabLibrary, 0, L"📁 1. 录像与截图管理器", false, false, active_tab_ == MainViewTab::Library);
    add_btn(220, 70, 210, 36, UiControlId::TabClipEditor, 0, L"🎬 2. 时间轴与剪辑器 (Replay)", false, false, active_tab_ == MainViewTab::ClipEditor);
    add_btn(440, 70, 190, 36, UiControlId::TabSettings, 0, L"⚙️ 3. 录制与快捷键设置", false, false, active_tab_ == MainViewTab::Settings);

    // Status Toast Banner
    SelectObject(hdc, fontBody);
    draw_text_w(hdc, utf8_to_wide(status_banner_), 650, 70, width - 670, 36, RGB(56, 189, 248), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // 3. Main Content Area (120..height-36)
    if (active_tab_ == MainViewTab::Library) {
        // Filter bar & Disk Space card
        add_btn(20, 126, 95, 32, UiControlId::LibFilterAll, 0, L"全部媒体", false, false, library_filter_mode_ == 0);
        add_btn(123, 126, 115, 32, UiControlId::LibFilterSessions, 0, L"录制会话", false, false, library_filter_mode_ == 1);
        add_btn(246, 126, 125, 32, UiControlId::LibFilterClips, 0, L"已保存片段 (Clips)", false, false, library_filter_mode_ == 2);
        add_btn(379, 126, 95, 32, UiControlId::LibFilterScreenshots, 0, L"截图库", false, false, library_filter_mode_ == 3);
        add_btn(486, 126, 150, 32, UiControlId::LibCleanupCache, 0, L"🧹 清理超限未保护缓存");

        auto cfg = config_mgr_.get_config();
        wchar_t disk_info[256];
        std::swprintf(
            disk_info,
            256,
            L"💾 环形缓存占用: %.2f MB / %llu GB 上限  |  磁盘可用空间: %.1f GB  |  保存路径: %ls",
            static_cast<double>(disk_stats.unprotected_background_bytes) / (1024.0 * 1024.0),
            static_cast<unsigned long long>(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)),
            static_cast<double>(disk_stats.volume_free_bytes) / (1024.0 * 1024.0 * 1024.0),
            utf8_to_wide(cfg.media_library_dir).c_str());
        draw_text_w(hdc, disk_info, 650, 126, width - 670, 32, RGB(148, 163, 184), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        int32_t cur_y = 172;

        // Section A: Recording Sessions
        if (library_filter_mode_ == 0 || library_filter_mode_ == 1) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"📹 录制会话列表 (Recording Sessions — 按时间倒序，2秒关键帧分段存储)", 20, cur_y, 700, 24, RGB(226, 232, 240));
            cur_y += 30;

            auto sessions = db_.query_sessions();
            size_t max_sess = std::min<size_t>(sessions.size(), 4);
            for (size_t i = 0; i < max_sess; ++i) {
                const auto& s = sessions[i];
                fill_solid_rect(hdc, 20, cur_y, width - 40, 48, RGB(15, 23, 42));
                fill_solid_rect(hdc, 20, cur_y, 4, 48, s.is_active ? RGB(16, 185, 129) : RGB(59, 130, 246));

                SelectObject(hdc, fontBody);
                wchar_t row_txt[512];
                int64_t dur_s = (s.end_time_ms > s.start_time_ms) ? ((s.end_time_ms - s.start_time_ms) / 1000) : 0;
                std::swprintf(
                    row_txt,
                    512,
                    L"会话 #%lld  |  应用: %ls (%ls)  |  模式: %ls  |  规格: %ux%u @ %uFPS (%ls)  |  时长: %lld 秒  |  大小: %llu KB  |  事件标记: %u 个 %ls",
                    static_cast<long long>(s.id),
                    utf8_to_wide(s.app_name).c_str(),
                    utf8_to_wide(to_string(s.capture_target)).c_str(),
                    utf8_to_wide(to_string(s.mode)).c_str(),
                    s.width,
                    s.height,
                    s.fps,
                    utf8_to_wide(to_string(s.codec)).c_str(),
                    static_cast<long long>(dur_s),
                    static_cast<unsigned long long>(s.total_bytes / 1024),
                    s.event_count,
                    s.is_active ? L"[● 当前正在录制]" : (s.recovered ? L"[✓ 崩溃已恢复]" : L""));
                draw_text_w(hdc, row_txt, 36, cur_y, width - 340, 48, RGB(241, 245, 249));

                add_btn(width - 280, cur_y + 8, 120, 32, UiControlId::LibOpenSessionBase, s.id, L"▶ 回放与剪辑", true);
                add_btn(width - 150, cur_y + 8, 120, 32, UiControlId::LibQuickClipSessionBase, s.id, L"✂ 存30秒片段");
                cur_y += 54;
            }
            cur_y += 10;
        }

        // Section B: Saved Clips
        if (library_filter_mode_ == 0 || library_filter_mode_ == 2) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"🎞️ 已保存剪辑片段 (Saved Clips — 永久保护，不受环形缓存覆盖影响)", 20, cur_y, 700, 24, RGB(226, 232, 240));
            cur_y += 30;

            auto clips = db_.query_clips();
            if (clips.empty()) {
                fill_solid_rect(hdc, 20, cur_y, width - 40, 44, RGB(15, 23, 42));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无已保存片段。点击上方 [⚡ 保存最近30秒] 或按 Ctrl+Shift+F11 即可立即截取并保护精彩回放片段！", 36, cur_y, width - 80, 44, RGB(148, 163, 184));
                cur_y += 52;
            } else {
                size_t max_clips = std::min<size_t>(clips.size(), 5);
                for (size_t i = 0; i < max_clips; ++i) {
                    const auto& c = clips[i];
                    fill_solid_rect(hdc, 20, cur_y, width - 40, 48, RGB(15, 23, 42));
                    fill_solid_rect(hdc, 20, cur_y, 4, 48, RGB(245, 158, 11));

                    SelectObject(hdc, fontBody);
                    wchar_t clip_txt[512];
                    int64_t cdur_s = (c.end_time_ms - c.start_time_ms) / 1000;
                    std::swprintf(
                        clip_txt,
                        512,
                        L"片段 #%lld  《%ls》  |  所属会话 #%lld  |  时长: %lld 秒  |  备注: %ls  |  %ls",
                        static_cast<long long>(c.id),
                        utf8_to_wide(c.title).c_str(),
                        static_cast<long long>(c.session_id),
                        static_cast<long long>(cdur_s),
                        utf8_to_wide(c.notes).c_str(),
                        c.exported_mp4_path.empty() ? L"[原生无损分段保护]" : utf8_to_wide("已导出: " + c.exported_mp4_path).c_str());
                    draw_text_w(hdc, clip_txt, 36, cur_y, width - 520, 48, RGB(241, 245, 249));

                    int32_t bx = width - 480;
                    add_btn(bx, cur_y + 8, 86, 32, UiControlId::LibEditClipBase, c.id, L"✏️ 编辑");
                    bx += 92;
                    add_btn(bx, cur_y + 8, 96, 32, UiControlId::LibExportClipBase, c.id, L"📤 导出MP4", true);
                    bx += 102;
                    add_btn(bx, cur_y + 8, 96, 32, UiControlId::LibShareClipBase, c.id, L"📱 扫码分享");
                    bx += 102;
                    add_btn(bx, cur_y + 8, 86, 32, UiControlId::LibCopyClipBase, c.id, L"📋 复制");
                    bx += 92;
                    add_btn(bx, cur_y + 8, 66, 32, UiControlId::LibDeleteClipBase, c.id, L"🗑 删除", false, true);
                    cur_y += 54;
                }
            }
            cur_y += 10;
        }

        // Section C: Screenshots
        if (library_filter_mode_ == 0 || library_filter_mode_ == 3) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"📷 截图库 (Screenshots — 自动打点时间轴标记)", 20, cur_y, 700, 24, RGB(226, 232, 240));
            cur_y += 30;

            auto shots = db_.query_screenshots();
            if (shots.empty()) {
                fill_solid_rect(hdc, 20, cur_y, width - 40, 44, RGB(15, 23, 42));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无截图。点击顶部 [📷 截图] 或按 Ctrl+Shift+S 即可截取屏幕并自动在时间轴打点！", 36, cur_y, width - 80, 44, RGB(148, 163, 184));
            } else {
                size_t max_shots = std::min<size_t>(shots.size(), 3);
                for (size_t i = 0; i < max_shots; ++i) {
                    const auto& s = shots[i];
                    fill_solid_rect(hdc, 20, cur_y, width - 40, 44, RGB(15, 23, 42));
                    fill_solid_rect(hdc, 20, cur_y, 4, 44, RGB(16, 185, 129));

                    SelectObject(hdc, fontBody);
                    wchar_t shot_txt[512];
                    std::swprintf(
                        shot_txt,
                        512,
                        L"截图 #%lld  |  格式: %ls (%ux%u, %llu 字节)  |  关联会话 #%lld  |  文件: %ls",
                        static_cast<long long>(s.id),
                        utf8_to_wide(to_string(s.format)).c_str(),
                        s.width,
                        s.height,
                        static_cast<unsigned long long>(s.size_bytes),
                        static_cast<long long>(s.session_id),
                        utf8_to_wide(s.file_path).c_str());
                    draw_text_w(hdc, shot_txt, 36, cur_y, width - 260, 44, RGB(241, 245, 249));

                    add_btn(width - 210, cur_y + 6, 105, 32, UiControlId::LibCopyShotBase, s.id, L"📋 复制截图");
                    add_btn(width - 96, cur_y + 6, 66, 32, UiControlId::LibDeleteShotBase, s.id, L"🗑 删除", false, true);
                    cur_y += 50;
                }
            }
        }
    } else if (active_tab_ == MainViewTab::ClipEditor) {
        auto snap = timeline_.get_snapshot();

        // Video Preview Viewport (20, 124, width-40, 290)
        int32_t vp_x = 20, vp_y = 124, vp_w = width - 40, vp_h = 285;
        fill_solid_rect(hdc, vp_x, vp_y, vp_w, vp_h, RGB(15, 23, 42));

        // Draw live desktop preview inside center of viewport (vp_x + 220 .. vp_x + vp_w - 220)
        int32_t mon_w = 440, mon_h = 230;
        int32_t mon_x = vp_x + 24, mon_y = vp_y + 42;
        fill_solid_rect(hdc, mon_x - 2, mon_y - 2, mon_w + 4, mon_h + 4, RGB(51, 65, 85));
        HDC hdcScreen = GetDC(nullptr);
        if (hdcScreen) {
            int scr_w = GetSystemMetrics(SM_CXSCREEN);
            int scr_h = GetSystemMetrics(SM_CYSCREEN);
            SetStretchBltMode(hdc, HALFTONE);
            StretchBlt(hdc, mon_x, mon_y, mon_w, mon_h, hdcScreen, 0, 0, scr_w, scr_h, SRCCOPY);
            ReleaseDC(nullptr, hdcScreen);
        }

        SelectObject(hdc, fontSub);
        draw_text_w(hdc, L"📺 实时画面与回放预览视口 (D3D11 GPU 零拷贝纹理管线)", vp_x + 24, vp_y + 12, 460, 24, RGB(248, 250, 252));

        // Right side of viewport: Session & Event Inspector OR Share QR Modal
        int32_t info_x = mon_x + mon_w + 28;
        int32_t info_w = vp_w - (mon_w + 64);

        if (share_modal_open_) {
            fill_solid_rect(hdc, info_x, vp_y + 12, info_w, vp_h - 24, RGB(23, 37, 84));
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"📱 局域网设备配对 & 48小时临时分享链接", info_x + 16, vp_y + 20, info_w - 120, 24, RGB(248, 250, 252));
            add_btn(info_x + info_w - 92, vp_y + 18, 76, 28, UiControlId::EdCloseShareModal, 0, L"✕ 关闭");

            // Render 25x25 QR Code directly on screen!
            int32_t qr_size = 150;
            int32_t qr_x = info_x + 16;
            int32_t qr_y = vp_y + 54;
            fill_solid_rect(hdc, qr_x - 6, qr_y - 6, qr_size + 12, qr_size + 12, RGB(255, 255, 255));
            uint32_t dim = active_qr_matrix_.dimension > 0 ? active_qr_matrix_.dimension : 25;
            int32_t cell = qr_size / static_cast<int32_t>(dim);
            for (uint32_t r = 0; r < dim; ++r) {
                for (uint32_t c = 0; c < dim; ++c) {
                    if (r * dim + c < active_qr_matrix_.modules.size() && active_qr_matrix_.modules[r * dim + c]) {
                        fill_solid_rect(hdc, qr_x + static_cast<int>(c) * cell, qr_y + static_cast<int>(r) * cell, cell, cell, RGB(0, 0, 0));
                    }
                }
            }

            SelectObject(hdc, fontBody);
            int32_t sx = qr_x + qr_size + 20;
            int32_t sw = info_w - (qr_size + 48);
            draw_text_w(hdc, L"• 手机扫码或同一局域网浏览器访问即可直接下载 MP4：", sx, vp_y + 52, sw, 20, RGB(191, 219, 254));
            draw_text_w(hdc, utf8_to_wide(active_lan_share_.url), sx, vp_y + 74, sw, 20, RGB(255, 255, 255));
            draw_text_w(hdc, L"• 临时云端分享链接 (默认 48 小时后自动过期)：", sx, vp_y + 102, sw, 20, RGB(191, 219, 254));
            draw_text_w(hdc, utf8_to_wide(active_cloud_share_.url + (active_cloud_share_.revoked ? " [已撤销]" : "")), sx, vp_y + 124, sw, 20, RGB(253, 224, 71));

            add_btn(sx, vp_y + 158, 136, 32, UiControlId::EdCopyLanUrl, 0, L"📋 复制局域网链接", true);
            add_btn(sx + 144, vp_y + 158, 136, 32, UiControlId::EdCopyCloudUrl, 0, L"📋 复制48h云端链接", true);
            add_btn(sx + 288, vp_y + 158, 126, 32, UiControlId::EdRevokeShare, 0, L"🚫 提前撤销分享", false, true);
        } else {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"📊 当前时间轴状态 & Highlight Viewer 事件列表", info_x, vp_y + 12, info_w, 24, RGB(226, 232, 240));

            SelectObject(hdc, fontBody);
            wchar_t stat_line[512];
            std::swprintf(
                stat_line,
                512,
                L"当前会话: #%lld  |  播放头位置: %lld ms  |  倍速: %.1fx  |  选定剪辑区间: [%lld ms ~ %lld ms] (时长 %lld 秒)",
                static_cast<long long>(snap.session_id),
                static_cast<long long>(snap.playhead_ms),
                snap.playback_rate,
                static_cast<long long>(clip_editor_.draft_start_ms()),
                static_cast<long long>(clip_editor_.draft_end_ms()),
                static_cast<long long>(std::max<int64_t>(0, clip_editor_.draft_end_ms() - clip_editor_.draft_start_ms()) / 1000));
            draw_text_w(hdc, stat_line, info_x, vp_y + 42, info_w, 24, RGB(56, 189, 248));

            draw_text_w(hdc, L"💡 提示: 左键点击/拖动下方时间轴可任意定位回放，右键点击时间轴可在对应时间点直接添加用户标记。", info_x, vp_y + 68, info_w, 22, RGB(148, 163, 184));

            // List markers
            int32_t my = vp_y + 100;
            size_t max_m = std::min<size_t>(snap.markers.size(), 5);
            for (size_t i = 0; i < max_m; ++i) {
                const auto& m = snap.markers[snap.markers.size() - 1 - i];
                fill_solid_rect(hdc, info_x, my, info_w - 16, 30, RGB(30, 41, 59));
                wchar_t m_txt[256];
                std::swprintf(
                    m_txt,
                    256,
                    L"🔖 [%ls]  %lld ms  —  %ls  (%ls)",
                    utf8_to_wide(to_string(m.type)).c_str(),
                    static_cast<long long>(m.timestamp_ms),
                    utf8_to_wide(m.name).c_str(),
                    utf8_to_wide(m.description).c_str());
                draw_text_w(hdc, m_txt, info_x + 10, my, info_w - 30, 30, RGB(241, 245, 249));
                my += 34;
            }
        }

        // Interactive Timeline Scrubber Area (y = 424..510)
        timeline_scrub_rect_ = ScreenRect{20, 444, width - 40, 64};
        SelectObject(hdc, fontSub);
        draw_text_w(hdc, L"⏱️ 实时录像时间轴 (左键点击/拖拽定位播放头 · 右键点击添加标记 · 黄色区间为当前剪辑选区)", 20, 418, width - 40, 22, RGB(226, 232, 240));

        fill_solid_rect(hdc, timeline_scrub_rect_.x, timeline_scrub_rect_.y, timeline_scrub_rect_.width, timeline_scrub_rect_.height, RGB(15, 23, 42));
        // Playable history bar
        fill_solid_rect(hdc, timeline_scrub_rect_.x + 2, timeline_scrub_rect_.y + 18, timeline_scrub_rect_.width - 4, 28, RGB(30, 58, 138));

        int64_t min_t = snap.earliest_playable_ms;
        int64_t max_t = std::max(min_t + 2000, snap.latest_live_ms);
        int64_t span = std::max<int64_t>(1, max_t - min_t);

        // Draft clip selection box on timeline
        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs) {
            int x1 = timeline_scrub_rect_.x + static_cast<int>(((cs - min_t) * timeline_scrub_rect_.width) / span);
            int x2 = timeline_scrub_rect_.x + static_cast<int>(((ce - min_t) * timeline_scrub_rect_.width) / span);
            x1 = std::clamp(x1, timeline_scrub_rect_.x, timeline_scrub_rect_.x + timeline_scrub_rect_.width);
            x2 = std::clamp(x2, timeline_scrub_rect_.x, timeline_scrub_rect_.x + timeline_scrub_rect_.width);
            fill_solid_rect(hdc, x1, timeline_scrub_rect_.y + 8, std::max(4, x2 - x1), timeline_scrub_rect_.height - 16, RGB(180, 130, 18));
            // Left & right handles
            fill_solid_rect(hdc, x1, timeline_scrub_rect_.y + 4, 5, timeline_scrub_rect_.height - 8, RGB(250, 204, 21));
            fill_solid_rect(hdc, std::max(x1, x2 - 5), timeline_scrub_rect_.y + 4, 5, timeline_scrub_rect_.height - 8, RGB(250, 204, 21));
        }

        // Markers on timeline
        for (const auto& m : snap.markers) {
            int mx = timeline_scrub_rect_.x + static_cast<int>(((m.timestamp_ms - min_t) * timeline_scrub_rect_.width) / span);
            if (mx >= timeline_scrub_rect_.x && mx <= timeline_scrub_rect_.x + timeline_scrub_rect_.width) {
                COLORREF mc = RGB(59, 130, 246);
                if (m.type == MarkerType::AppSdkEvent) mc = RGB(245, 158, 11);
                else if (m.type == MarkerType::AutoScreenshot) mc = RGB(16, 185, 129);
                fill_solid_rect(hdc, mx - 3, timeline_scrub_rect_.y + 6, 6, timeline_scrub_rect_.height - 12, mc);
            }
        }

        // Playhead cursor
        int px = timeline_scrub_rect_.x + static_cast<int>(((snap.playhead_ms - min_t) * timeline_scrub_rect_.width) / span);
        px = std::clamp(px, timeline_scrub_rect_.x, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 3);
        fill_solid_rect(hdc, px - 1, timeline_scrub_rect_.y, 3, timeline_scrub_rect_.height, RGB(239, 68, 68));

        // Hover preview timecode tooltip (Section 4.1)
        if (hover_x_ >= timeline_scrub_rect_.x && hover_x_ <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
            hover_y_ >= timeline_scrub_rect_.y && hover_y_ <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
            double h_ratio = static_cast<double>(hover_x_ - timeline_scrub_rect_.x) / static_cast<double>(std::max(1, timeline_scrub_rect_.width));
            int64_t h_ms = min_t + static_cast<int64_t>(h_ratio * span);
            wchar_t h_buf[64];
            std::swprintf(h_buf, 64, L"悬停预览: %lld ms", static_cast<long long>(h_ms));
            int tip_x = std::clamp(hover_x_ - 65, 20, width - 160);
            fill_solid_rect(hdc, tip_x, timeline_scrub_rect_.y - 26, 135, 22, RGB(30, 41, 59));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, h_buf, tip_x, timeline_scrub_rect_.y - 26, 135, 22, RGB(253, 224, 71), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // Row 1: Transport & Highlight Viewer Controls (y = 524)
        int32_t cx = 20, cy = 524;
        add_btn(cx, cy, 110, 36, UiControlId::EdPrevEvent, 0, L"⏮ 上一高光事件"); cx += 118;
        add_btn(cx, cy, 88, 36, UiControlId::EdRewind5s, 0, L"⏪ 快退 5s"); cx += 96;
        add_btn(cx, cy, 88, 36, UiControlId::EdStepBack, 0, L"◀ 逐帧 -1"); cx += 96;
        add_btn(cx, cy, 118, 36, UiControlId::EdPlayPause, 0, snap.is_playing ? L"⏸ 暂停回放" : L"▶ 播放回放", true); cx += 126;
        add_btn(cx, cy, 88, 36, UiControlId::EdStepForward, 0, L"逐帧 +1 ▶"); cx += 96;
        add_btn(cx, cy, 88, 36, UiControlId::EdFastForward5s, 0, L"快进 5s ⏩"); cx += 96;
        add_btn(cx, cy, 110, 36, UiControlId::EdNextEvent, 0, L"下一高光事件 ⏭"); cx += 118;
        wchar_t spd_lbl[32];
        std::swprintf(spd_lbl, 32, L"⏩ 倍速: %.1fx", snap.playback_rate);
        add_btn(cx, cy, 108, 36, UiControlId::EdCycleSpeed, 0, spd_lbl); cx += 116;
        add_btn(cx, cy, 195, 36, UiControlId::EdEmitDemoSdkEvent, 0, L"🤖 模拟游戏发送 SDK 事件");

        // Row 2: Clip Editing, Export & Share Controls (y = 576)
        int32_t ex = 20, ey = 576;
        add_btn(ex, ey, 146, 38, UiControlId::EdBeginClipDraft, 0, L"✂ 新建剪辑建议 (Clip)"); ex += 154;
        add_btn(ex, ey, 140, 38, UiControlId::EdSetClipStart, 0, L"[ 设为起点 (Start Clip)"); ex += 148;
        add_btn(ex, ey, 140, 38, UiControlId::EdSetClipEnd, 0, L"] 设为终点 (End Clip)"); ex += 148;
        add_btn(ex, ey, 165, 38, UiControlId::EdSaveClipInstant, 0, L"💾 保存片段 (免重编码)", true); ex += 173;
        add_btn(ex, ey, 145, 38, UiControlId::EdExportMp4, 0, L"🎬 导出本地 MP4", true); ex += 153;
        add_btn(ex, ey, 145, 38, UiControlId::EdCopyVideoFile, 0, L"📋 复制视频到剪贴板"); ex += 153;
        add_btn(ex, ey, 155, 38, UiControlId::EdOpenShareModal, 0, L"📱 局域网/48h链接分享");
    } else {
        // Settings View (Two-column interactive configuration cards)
        auto cfg = config_mgr_.get_config();
        int32_t col1_x = 20;
        int32_t col2_x = width / 2 + 10;
        int32_t col_w = width / 2 - 30;

        auto draw_setting_row = [&](int32_t x, int32_t y, const std::wstring& title, const std::wstring& desc, UiControlId btn_id, const std::wstring& btn_text, bool active_val = false) {
            fill_solid_rect(hdc, x, y, col_w, 50, RGB(15, 23, 42));
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, title, x + 14, y + 6, col_w - 210, 20, RGB(241, 245, 249));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, desc, x + 14, y + 26, col_w - 210, 18, RGB(148, 163, 184));
            add_btn(x + col_w - 190, y + 9, 176, 32, btn_id, 0, btn_text, false, false, active_val);
        };

        int32_t y1 = 126;
        draw_setting_row(col1_x, y1, L"1. 录制模式 (Recording Mode)", L"支持后台循环录制、手动快捷键录制或关闭录制释放资源", UiControlId::SetCycleRecordingMode, utf8_to_wide("当前: " + to_string(cfg.recording_mode) + " (点击切换)"), cfg.recording_mode == RecordingMode::Background); y1 += 56;
        draw_setting_row(col1_x, y1, L"2. 录制捕获目标 (Capture Target)", L"全屏桌面 / 指定显示器 / 指定窗口 / 鼠标选窗 / 活动窗口跟随", UiControlId::SetCycleCaptureTarget, utf8_to_wide(to_string(cfg.capture_target.type) + " (切换)")); y1 += 56;
        draw_setting_row(col1_x, y1, L"3. 视频分辨率 (Resolution)", L"支持 720p / 1080p / 1440p / 4K / 原始分辨率", UiControlId::SetCycleResolution, utf8_to_wide("当前: " + to_string(cfg.resolution) + " (切换)")); y1 += 56;
        draw_setting_row(col1_x, y1, L"4. 视频帧率 (Frame Rate)", L"支持 30 / 60 / 120 FPS 高帧率硬件采集", UiControlId::SetCycleFrameRate, utf8_to_wide("当前: " + std::to_string(static_cast<uint32_t>(cfg.frame_rate)) + " FPS (切换)")); y1 += 56;
        draw_setting_row(col1_x, y1, L"5. 硬件编码格式 (Hardware Codec)", L"NVENC / AMD AMF / Intel oneVPL (默认禁止软件编码)", UiControlId::SetCycleVideoCodec, utf8_to_wide("当前: " + to_string(cfg.video_codec) + " (切换)")); y1 += 56;
        draw_setting_row(col1_x, y1, L"6. 视频画质与码率 (Quality & Bitrate)", L"低 / 中 / 高 (20 Mbps) / 自定义码率", UiControlId::SetCycleQualityBitrate, utf8_to_wide(to_string(cfg.quality) + " " + std::to_string(cfg.video_bitrate_kbps / 1000) + "Mbps")); y1 += 56;
        draw_setting_row(col1_x, y1, L"7. HDR10 捕获与导出", L"高动态范围 D3D11 纹理捕获与 MP4 封装", UiControlId::SetToggleHdr, cfg.hdr_enabled ? L"HDR: 已开启 (点击关闭)" : L"HDR: 已关闭 (点击开启)", cfg.hdr_enabled); y1 += 56;
        draw_setting_row(col1_x, y1, L"8. 鼠标指针录制", L"在录像与截图中显示或隐藏鼠标光标", UiControlId::SetToggleCursor, cfg.capture_cursor ? L"指针: 显示 (点击隐藏)" : L"指针: 隐藏 (点击显示)", cfg.capture_cursor); y1 += 56;
        draw_setting_row(col1_x, y1, L"9. 环形缓存时长限制", L"超出时长自动循环覆盖最旧的未保护分段", UiControlId::SetCycleBufferDuration, utf8_to_wide("上限: " + std::to_string(cfg.buffer_duration_sec / 60) + " 分钟 (切换)")); y1 += 56;

        int32_t y2 = 126;
        draw_setting_row(col2_x, y2, L"10. 环形缓存磁盘空间上限", L"时间长度与磁盘空间双重限制，保护已保存 Clip", UiControlId::SetCycleBufferSize, utf8_to_wide("上限: " + std::to_string(cfg.max_cache_bytes / (1024ULL * 1024 * 1024)) + " GB (切换)")); y2 += 56;
        draw_setting_row(col2_x, y2, L"11. 系统输出音频 (WASAPI Loopback)", L"默认录制桌面与游戏声音，独立音轨同步", UiControlId::SetToggleSystemAudio, cfg.audio.system_output.enabled ? L"系统音轨: 开启 (100%)" : L"系统音轨: 关闭", cfg.audio.system_output.enabled); y2 += 56;
        draw_setting_row(col2_x, y2, L"12. 麦克风输入音轨 (WASAPI Mic)", L"与系统音频分离保存为独立音轨，支持按需导出", UiControlId::SetToggleMicAudio, cfg.audio.microphone_input.enabled ? L"麦克风: 开启 (100%)" : L"麦克风: 关闭", cfg.audio.microphone_input.enabled); y2 += 56;
        draw_setting_row(col2_x, y2, L"13. 悬浮面板默认布局", L"紧凑状态条或展开完整视频时间轴 (WDA_EXCLUDEFROMCAPTURE)", UiControlId::SetToggleHudExpanded, cfg.hud.expanded_mode ? L"当前: 展开时间轴模式" : L"当前: 紧凑模式", cfg.hud.expanded_mode); y2 += 56;
        draw_setting_row(col2_x, y2, L"14. 悬浮面板透明度与鼠标穿透", L"半透明圆角深色置顶面板，支持鼠标点击穿透", UiControlId::SetCycleHudOpacity, utf8_to_wide("透明度: " + std::to_string(static_cast<int>(cfg.hud.opacity * 100)) + "% (切换)")); y2 += 56;
        draw_setting_row(col2_x, y2, L"15. 悬浮面板鼠标穿透模式", L"开启后鼠标操作直接穿透至下层全屏游戏", UiControlId::SetToggleHudClickThrough, cfg.hud.mouse_click_through ? L"穿透: 已开启" : L"穿透: 已关闭", cfg.hud.mouse_click_through); y2 += 56;
        draw_setting_row(col2_x, y2, L"16. 开机自动启动 & 最小化到托盘", L"写入当前用户 HKCU Run 注册表，无需管理员权限", UiControlId::SetToggleAutostart, cfg.start_with_windows ? L"开机自启: 已开启" : L"开机自启: 已关闭", cfg.start_with_windows); y2 += 56;
        draw_setting_row(col2_x, y2, L"17. 锁屏时自动暂停录制 (隐私保护)", L"监听 Windows 会话锁屏事件自动暂停采集", UiControlId::SetTogglePauseOnLock, cfg.pause_on_lock_screen ? L"锁屏暂停: 已开启" : L"锁屏暂停: 已关闭", cfg.pause_on_lock_screen); y2 += 56;
        draw_setting_row(col2_x, y2, L"18. 应用程序独立配置 (Game-specific)", utf8_to_wide("已配置应用规则数: " + std::to_string(cfg.app_profiles.size()) + " 个 (支持按游戏独立画质与黑名单)"), UiControlId::SetAddSampleAppProfile, L"➕ 添加示例应用规则"); y2 += 56;

        // Bottom bar in Settings: Global Hotkeys Reference & Reset button
        fill_solid_rect(hdc, 20, y1 + 4, width - 40, 48, RGB(15, 23, 42));
        SelectObject(hdc, fontBody);
        draw_text_w(
            hdc,
            L"⌨️ 全局快捷键: 手动录制 [Ctrl+F11] | 添加标记 [Ctrl+F12] | 保存30秒 [Ctrl+Shift+F11] | 保存5分钟 [Ctrl+Shift+F12] | 悬浮面板 [Ctrl+Shift+Space] | 暂停 [Ctrl+Shift+F10] | 截图 [Ctrl+Shift+S]",
            34,
            y1 + 4,
            width - 260,
            48,
            RGB(191, 219, 254));
        add_btn(width - 210, y1 + 12, 176, 32, UiControlId::SetResetDefaults, 0, L"🔄 恢复全部默认设置", false, true);
    }

    // Render all registered clickable buttons
    SelectObject(hdc, fontSub);
    for (const auto& btn : buttons_) {
        bool hovered = (hover_x_ >= btn.x && hover_x_ <= btn.x + btn.w && hover_y_ >= btn.y && hover_y_ <= btn.y + btn.h);
        COLORREF bg = RGB(30, 41, 59);
        COLORREF fg = RGB(241, 245, 249);
        if (btn.primary) {
            bg = hovered ? RGB(59, 130, 246) : RGB(37, 99, 235);
            fg = RGB(255, 255, 255);
        } else if (btn.danger) {
            bg = hovered ? RGB(220, 38, 38) : RGB(153, 27, 27);
            fg = RGB(254, 226, 226);
        } else if (btn.active) {
            bg = RGB(30, 64, 175);
            fg = RGB(191, 219, 254);
        } else if (hovered) {
            bg = RGB(51, 65, 85);
        }
        fill_solid_rect(hdc, btn.x, btn.y, btn.w, btn.h, bg);
        draw_text_w(hdc, btn.label, btn.x, btn.y, btn.w, btn.h, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // 4. Bottom Footer Status Bar
    fill_solid_rect(hdc, 0, height - 30, width, 30, RGB(15, 23, 42));
    SelectObject(hdc, fontBody);
    draw_text_w(
        hdc,
        L"● 系统托盘常驻中 (关闭此窗口将最小化到右下角系统托盘)  |  本地 SDK 管道: \\\\.\\pipe\\gamers_recorder_events  |  按 Ctrl+Shift+Space 随时呼出游戏内半透明悬浮面板",
        20,
        height - 30,
        width - 40,
        30,
        RGB(100, 116, 139));

    DeleteObject(fontTitle);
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
