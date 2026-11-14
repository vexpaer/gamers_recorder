#include "gamers_recorder/ui/main_window.hpp"
#include "gamers_recorder/capture/video_capture.hpp"
#include "gamers_recorder/core/json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <winhttp.h>
#include <wtsapi32.h>
#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif
#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif
#endif

namespace gamers_recorder {

namespace {
constexpr uint32_t kWmTrayCallback = 0x8000 + 42;
constexpr uintptr_t kLiveTimerId = 101;

#ifndef _WIN32
std::wstring utf8_to_wide(const std::string& str) {
    return std::wstring(str.begin(), str.end());
}
#endif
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

std::string wide_to_utf8(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

int compare_semver(const std::string& a_raw, const std::string& b_raw) {
    auto parse = [](std::string s) {
        if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s = s.substr(1);
        int nums[3] = {0, 0, 0};
        size_t idx = 0;
        std::string cur;
        for (char c : s) {
            if (c >= '0' && c <= '9') {
                cur.push_back(c);
            } else if (c == '.' && idx < 2) {
                nums[idx++] = cur.empty() ? 0 : std::atoi(cur.c_str());
                cur.clear();
            } else {
                break;
            }
        }
        if (idx < 3 && !cur.empty()) {
            nums[idx] = std::atoi(cur.c_str());
        }
        return std::tuple<int, int, int>(nums[0], nums[1], nums[2]);
    };
    auto ta = parse(a_raw);
    auto tb = parse(b_raw);
    if (ta < tb) return -1;
    if (ta > tb) return 1;
    return 0;
}

std::optional<std::string> http_get_string(const std::wstring& host, const std::wstring& path) {
    HINTERNET hSession = WinHttpOpen(L"gamers_recorder/0.1.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return std::nullopt;
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return std::nullopt;
    }
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return std::nullopt;
    }

    std::string response;
    if (WinHttpSendRequest(hRequest, L"Accept: application/vnd.github+json\r\n", -1L,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD status = 0;
        DWORD status_sz = sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
        if (status >= 200 && status < 300) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (WinHttpReadData(hRequest, chunk.data(), avail, &read) && read > 0) {
                    response.append(chunk.data(), read);
                } else {
                    break;
                }
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    if (response.empty()) return std::nullopt;
    return response;
}

bool http_download_file_url(const std::wstring& url, const std::filesystem::path& dest_path) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0};
    wchar_t path[2048] = {0};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"gamers_recorder/0.1.3", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort ? uc.nPort : INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path, nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD status = 0;
        DWORD status_sz = sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
        if (status >= 200 && status < 300) {
            std::ofstream ofs(dest_path, std::ios::binary | std::ios::trunc);
            if (ofs) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    std::string buf(avail, '\0');
                    DWORD read = 0;
                    if (WinHttpReadData(hRequest, buf.data(), avail, &read) && read > 0) {
                        ofs.write(buf.data(), static_cast<std::streamsize>(read));
                    } else {
                        break;
                    }
                }
                ofs.flush();
                ok = ofs.good() && std::filesystem::exists(dest_path) && std::filesystem::file_size(dest_path) > 1024;
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

float query_wasapi_endpoint_peak(bool capture_mic) {
    float peak = 0.0f;
    HRESULT hr_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IMMDeviceEnumerator* pEnum = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pEnum))) && pEnum) {
        IMMDevice* pDev = nullptr;
        EDataFlow flow = capture_mic ? eCapture : eRender;
        if (SUCCEEDED(pEnum->GetDefaultAudioEndpoint(flow, eConsole, &pDev)) && pDev) {
            IAudioMeterInformation* pMeter = nullptr;
            if (SUCCEEDED(pDev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr,
                                         reinterpret_cast<void**>(&pMeter))) && pMeter) {
                pMeter->GetPeakValue(&peak);
                pMeter->Release();
            }
            pDev->Release();
        }
        pEnum->Release();
    }
    if (SUCCEEDED(hr_init)) CoUninitialize();
    return std::clamp(peak, 0.0f, 1.0f);
}

std::optional<std::string> browse_folder_dialog(HWND owner, const wchar_t* title) {
    HRESULT hr_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* pfd = nullptr;
    std::optional<std::string> result;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pfd))) && pfd) {
        DWORD opts = 0;
        pfd->GetOptions(&opts);
        pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
        if (title) pfd->SetTitle(title);
        if (SUCCEEDED(pfd->Show(owner))) {
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    result = wide_to_utf8(pszPath);
                    CoTaskMemFree(pszPath);
                }
                psi->Release();
            }
        }
        pfd->Release();
    }
    if (SUCCEEDED(hr_init)) CoUninitialize();
    return result;
}

std::optional<std::string> browse_exe_file_dialog(HWND owner) {
    wchar_t file_buf[MAX_PATH] = {0};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"应用程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"选择要独立配置的应用程序";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return std::nullopt;
}

std::wstring vk_to_key_name(uint32_t vk) {
    if (vk >= 'A' && vk <= 'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= '0' && vk <= '9') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F12) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    switch (vk) {
        case VK_SPACE: return L"Space";
        case VK_RETURN: return L"Enter";
        case VK_TAB: return L"Tab";
        case VK_BACK: return L"Backspace";
        case VK_INSERT: return L"Insert";
        case VK_DELETE: return L"Delete";
        case VK_HOME: return L"Home";
        case VK_END: return L"End";
        case VK_PRIOR: return L"PageUp";
        case VK_NEXT: return L"PageDown";
        case VK_UP: return L"Up";
        case VK_DOWN: return L"Down";
        case VK_LEFT: return L"Left";
        case VK_RIGHT: return L"Right";
        case VK_OEM_3: return L"`";
        default: break;
    }
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t name[64] = {0};
    if (GetKeyNameTextW(static_cast<LONG>(scan << 16), name, 64) > 0) {
        return name;
    }
    return L"Key" + std::to_wstring(vk);
}

std::wstring format_mm_ss(int64_t ms) {
    int64_t total_sec = std::max<int64_t>(0, ms / 1000);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%02lld:%02lld", static_cast<long long>(total_sec / 60), static_cast<long long>(total_sec % 60));
    return buf;
}

std::wstring display_mode_w(RecordingMode m) {
    switch (m) {
        case RecordingMode::Off: return L"已关闭 (按需手动)";
        case RecordingMode::Background: return L"后台循环录制";
        case RecordingMode::Manual: return L"手动录制模式";
    }
    return L"已关闭";
}

std::wstring display_mode_short_w(RecordingMode m) {
    switch (m) {
        case RecordingMode::Off: return L"不录制";
        case RecordingMode::Background: return L"后台录制";
        case RecordingMode::Manual: return L"手动录制";
    }
    return L"不录制";
}

std::wstring display_target_w(CaptureTargetType t) {
    switch (t) {
        case CaptureTargetType::EntireMonitor: return L"整个显示器";
        case CaptureTargetType::SpecificMonitor: return L"指定显示器";
        case CaptureTargetType::MultiMonitorCombined: return L"多显示器组合";
        case CaptureTargetType::SpecificWindow: return L"指定应用程序窗口";
        case CaptureTargetType::MouseSelectedWindow: return L"鼠标选择窗口";
        case CaptureTargetType::ScreenRegion: return L"指定屏幕区域";
        case CaptureTargetType::ActiveWindowFollow: return L"当前活动窗口跟随";
        case CaptureTargetType::FullscreenGame: return L"全屏游戏独占";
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

std::wstring display_backend_w(HardwareEncoderBackend b) {
    switch (b) {
        case HardwareEncoderBackend::Auto: return L"自动检测硬件";
        case HardwareEncoderBackend::NVENC: return L"NVIDIA NVENC";
        case HardwareEncoderBackend::AMF: return L"AMD AMF";
        case HardwareEncoderBackend::OneVPL: return L"Intel oneVPL";
        case HardwareEncoderBackend::MediaFoundationHW: return L"MediaFoundation HW";
        case HardwareEncoderBackend::SoftwareFallback: return L"CPU 软件回退";
    }
    return L"自动检测硬件";
}

std::wstring display_quality_w(QualityPreset q, uint32_t kbps) {
    std::wstring qname = L"高";
    if (q == QualityPreset::Low) qname = L"低";
    else if (q == QualityPreset::Medium) qname = L"标准";
    else if (q == QualityPreset::Custom) qname = (kbps >= 45000 ? L"极致" : L"超清");
    return qname + L" · " + std::to_wstring(kbps / 1000) + L" Mbps";
}

std::wstring display_hotkey_action_w(HotkeyAction a) {
    switch (a) {
        case HotkeyAction::ToggleManualRecording: return L"开始 / 停止手动录制";
        case HotkeyAction::AddTimelineMarker: return L"添加时间轴标记";
        case HotkeyAction::SaveLast30Seconds: return L"保存最近 30 秒";
        case HotkeyAction::SaveLast5Minutes: return L"保存最近 5 分钟";
        case HotkeyAction::ToggleFloatingHud: return L"唤起 / 隐藏悬浮覆盖层";
        case HotkeyAction::TogglePauseResume: return L"暂停 / 恢复录制";
        case HotkeyAction::TakeScreenshot: return L"屏幕截图";
    }
    return L"快捷键";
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

void draw_white_projector_badge(HDC hdc, int x, int y, int size) {
    draw_round_box(hdc, x, y, size, size, size / 3, RGB(255, 255, 255), RGB(224, 228, 236));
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

HBITMAP capture_region_thumbnail(HDC screen_dc, int src_x, int src_y, int src_w, int src_h, int dst_w, int dst_h) {
    if (!screen_dc || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) return nullptr;
    HDC memDC = CreateCompatibleDC(screen_dc);
    HBITMAP hBmp = CreateCompatibleBitmap(screen_dc, dst_w, dst_h);
    if (!memDC || !hBmp) {
        if (memDC) DeleteDC(memDC);
        if (hBmp) DeleteObject(hBmp);
        return nullptr;
    }
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);
    SetStretchBltMode(memDC, HALFTONE);
    StretchBlt(memDC, 0, 0, dst_w, dst_h, screen_dc, src_x, src_y, src_w, src_h, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    return hBmp;
}

HBITMAP capture_window_thumbnail(HWND target_hwnd, HDC screen_dc, const ScreenRect& bounds, int dst_w, int dst_h) {
    if (!target_hwnd || !IsWindow(target_hwnd) || !screen_dc || dst_w <= 0 || dst_h <= 0) return nullptr;
    int src_w = std::max<int>(64, bounds.width);
    int src_h = std::max<int>(36, bounds.height);

    HDC srcDC = CreateCompatibleDC(screen_dc);
    HBITMAP srcBmp = CreateCompatibleBitmap(screen_dc, src_w, src_h);
    HBITMAP outBmp = nullptr;
    if (srcDC && srcBmp) {
        HGDIOBJ oldSrc = SelectObject(srcDC, srcBmp);
        BOOL ok = PrintWindow(target_hwnd, srcDC, PW_RENDERFULLCONTENT);
        if (!ok) {
            ok = BitBlt(srcDC, 0, 0, src_w, src_h, screen_dc, bounds.x, bounds.y, SRCCOPY);
        }
        if (ok) {
            HDC dstDC = CreateCompatibleDC(screen_dc);
            outBmp = CreateCompatibleBitmap(screen_dc, dst_w, dst_h);
            if (dstDC && outBmp) {
                HGDIOBJ oldDst = SelectObject(dstDC, outBmp);
                SetStretchBltMode(dstDC, HALFTONE);
                StretchBlt(dstDC, 0, 0, dst_w, dst_h, srcDC, 0, 0, src_w, src_h, SRCCOPY);
                SelectObject(dstDC, oldDst);
            }
            if (dstDC) DeleteDC(dstDC);
        }
        SelectObject(srcDC, oldSrc);
    }
    if (srcBmp) DeleteObject(srcBmp);
    if (srcDC) DeleteDC(srcDC);
    return outBmp;
}

LRESULT CALLBACK MainWindowWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = 1040;
            mmi->ptMinTrackSize.y = 700;
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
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
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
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
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (self && self->on_key_down(static_cast<uint32_t>(wParam))) {
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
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
            return DefWindowProcW(hwnd, msg, wParam, lParam);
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
    alive_flag_->store(false);
    clear_capture_sources();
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

void MainWindow::set_ui_scale(float scale) {
    ui_scale_ = std::clamp(scale, 0.75f, 1.60f);
    auto cfg = config_mgr_.get_config();
    cfg.ui_scale = ui_scale_;
    config_mgr_.update_config(cfg);
    config_mgr_.save();
    char buf[64];
    std::snprintf(buf, sizeof(buf), "UI 缩放 %d%%", static_cast<int>(std::lround(ui_scale_ * 100.0f)));
    status_banner_ = buf;
    render();
}

void MainWindow::set_status_banner(const std::string& message) {
    status_banner_ = message;
    render();
}

bool MainWindow::create(bool start_minimized_to_tray) {
    ui_scale_ = std::clamp(config_mgr_.get_config().ui_scale, 0.75f, 1.60f);
#ifdef _WIN32
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    HICON icon_big = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    HICON icon_small = static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!icon_big) icon_big = LoadIconA(nullptr, IDI_APPLICATION);
    if (!icon_small) icon_small = icon_big;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWindowWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"GamersRecorderMainWindowClass";
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hIcon = icon_big;
    wc.hIconSm = icon_small;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        L"GamersRecorderMainWindowClass",
        L"Gamers Recorder",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1280,
        800,
        nullptr,
        nullptr,
        hInst,
        this);

    if (hwnd) {
        hwnd_ = reinterpret_cast<uint64_t>(hwnd);
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon_big));
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon_small));

        BOOL use_dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &use_dark, sizeof(use_dark));
        DWORD corner_pref = 2 /*DWMWCP_ROUND*/;
        DwmSetWindowAttribute(hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner_pref, sizeof(corner_pref));

        SetTimer(hwnd, kLiveTimerId, 160, nullptr);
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
    clear_capture_sources();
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
            tray_->show_balloon_notification("Gamers Recorder", "已最小化到系统托盘。", false);
        }
        return true;
    }
    destroy();
    return false;
}

void MainWindow::show_and_Switch_tab(MainViewTab tab) {
    active_tab_ = tab;
    visible_ = true;
    close_dropdown();
    capturing_hotkey_.reset();
    if (tab == MainViewTab::CaptureContent) {
        refresh_capture_sources();
    }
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
    close_dropdown();
    capturing_hotkey_.reset();
#ifdef _WIN32
    if (hwnd_ != 0) {
        ShowWindow(reinterpret_cast<HWND>(hwnd_), SW_HIDE);
    }
#endif
}

void MainWindow::clear_capture_sources() {
#ifdef _WIN32
    for (auto& src : capture_sources_) {
        if (src.preview_bmp) {
            DeleteObject(static_cast<HBITMAP>(src.preview_bmp));
            src.preview_bmp = nullptr;
        }
    }
#endif
    capture_sources_.clear();
}

void MainWindow::update_one_capture_thumbnail(size_t index) {
#ifdef _WIN32
    if (index >= capture_sources_.size()) return;
    auto& src = capture_sources_[index];
    HDC hdcScreen = GetDC(nullptr);
    if (!hdcScreen) return;
    constexpr int32_t kThumbW = 240;
    constexpr int32_t kThumbH = 135;
    HBITMAP next_bmp = nullptr;
    if (src.is_multi_monitor) {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = std::max<int>(64, GetSystemMetrics(SM_CXVIRTUALSCREEN));
        int vh = std::max<int>(36, GetSystemMetrics(SM_CYVIRTUALSCREEN));
        next_bmp = capture_region_thumbnail(hdcScreen, vx, vy, vw, vh, kThumbW, kThumbH);
    } else if (src.is_monitor) {
        next_bmp = capture_region_thumbnail(hdcScreen, src.bounds.x, src.bounds.y,
                                            src.bounds.width, src.bounds.height, kThumbW, kThumbH);
    } else if (src.hwnd != 0) {
        next_bmp = capture_window_thumbnail(reinterpret_cast<HWND>(src.hwnd), hdcScreen, src.bounds, kThumbW, kThumbH);
    }
    ReleaseDC(nullptr, hdcScreen);
    if (next_bmp) {
        if (src.preview_bmp) {
            DeleteObject(static_cast<HBITMAP>(src.preview_bmp));
        }
        src.preview_bmp = next_bmp;
        src.bmp_w = kThumbW;
        src.bmp_h = kThumbH;
    }
#else
    (void)index;
#endif
}

void MainWindow::refresh_capture_sources() {
    clear_capture_sources();
    auto monitors = VideoCaptureEngine::enumerate_monitors();
    for (const auto& mon : monitors) {
        CaptureSourceCard card;
        card.is_monitor = true;
        card.monitor_index = mon.index;
        card.bounds = mon.bounds;
        card.raw_title = "显示器 " + std::to_string(mon.index + 1) + (mon.is_primary ? " (主屏)" : "");
        card.title = utf8_to_wide(card.raw_title);
        card.exe_name = std::to_string(mon.bounds.width) + "×" + std::to_string(mon.bounds.height);
        capture_sources_.push_back(std::move(card));
    }
    if (monitors.size() > 1) {
        CaptureSourceCard multi;
        multi.is_monitor = true;
        multi.is_multi_monitor = true;
        multi.raw_title = "所有显示器组合";
        multi.title = L"所有显示器组合";
        multi.exe_name = std::to_string(monitors.size()) + " 屏拼接";
        capture_sources_.push_back(std::move(multi));
    }

#ifdef _WIN32
    auto windows = VideoCaptureEngine::enumerate_windows();
    for (const auto& w : windows) {
        if (w.hwnd == hwnd_ || w.title.empty()) continue;
        if (w.title == "Program Manager" || w.title == "Windows Input Experience") continue;
        HWND wh = reinterpret_cast<HWND>(w.hwnd);
        if (IsIconic(wh)) continue;
        LONG_PTR ex = GetWindowLongPtrW(wh, GWL_EXSTYLE);
        if ((ex & WS_EX_TOOLWINDOW) != 0) continue;
        BOOL cloaked = FALSE;
        if (SUCCEEDED(DwmGetWindowAttribute(wh, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
        if (w.bounds.width < 120 || w.bounds.height < 80) continue;

        CaptureSourceCard card;
        card.is_monitor = false;
        card.hwnd = w.hwnd;
        card.raw_title = w.title;
        card.title = utf8_to_wide(w.title);
        card.exe_name = w.exe_name;
        card.bounds = w.bounds;
        capture_sources_.push_back(std::move(card));
        if (capture_sources_.size() >= 8) break;
    }
#endif
    next_thumb_refresh_idx_ = 0;
    for (size_t i = 0; i < capture_sources_.size(); ++i) {
        update_one_capture_thumbnail(i);
    }
}

void MainWindow::poll_audio_levels() {
    auto cfg = config_mgr_.get_config();
#ifdef _WIN32
    float raw_sys = cfg.audio.system_output.enabled ? query_wasapi_endpoint_peak(false) : 0.0f;
    float raw_mic = cfg.audio.microphone_input.enabled ? query_wasapi_endpoint_peak(true) : 0.0f;
#else
    float raw_sys = 0.0f;
    float raw_mic = 0.0f;
#endif
    float scaled_sys = std::clamp(raw_sys * cfg.audio.system_output.volume, 0.0f, 1.0f);
    float scaled_mic = std::clamp(raw_mic * cfg.audio.microphone_input.volume, 0.0f, 1.0f);

    sys_audio_peak_ = scaled_sys > sys_audio_peak_ ? scaled_sys : (sys_audio_peak_ * 0.72f + scaled_sys * 0.28f);
    mic_audio_peak_ = scaled_mic > mic_audio_peak_ ? scaled_mic : (mic_audio_peak_ * 0.72f + scaled_mic * 0.28f);

    if (sys_audio_peak_ >= sys_audio_peak_hold_) {
        sys_audio_peak_hold_ = sys_audio_peak_;
    } else {
        sys_audio_peak_hold_ = std::max(0.0f, sys_audio_peak_hold_ - 0.025f);
    }
    if (mic_audio_peak_ >= mic_audio_peak_hold_) {
        mic_audio_peak_hold_ = mic_audio_peak_;
    } else {
        mic_audio_peak_hold_ = std::max(0.0f, mic_audio_peak_hold_ - 0.025f);
    }
}

void MainWindow::trigger_update_check() {
    {
        std::lock_guard<std::mutex> lock(update_mutex_);
        if (update_checking_ || update_downloading_) return;
        update_checking_ = true;
        update_status_text_ = "正在检查更新...";
    }
    status_banner_ = "检查更新中";
    render();

    auto alive = alive_flag_;
    std::thread([this, alive]() {
        std::string found_tag;
        std::string found_url = "https://github.com/vexpaer/gamers_recorder/releases/latest";
        std::string status_msg = "无法连接 GitHub";
#ifdef _WIN32
        auto body = http_get_string(L"api.github.com", L"/repos/vexpaer/gamers_recorder/releases/latest");
        if (body.has_value()) {
            try {
                JsonValue root = JsonValue::parse(*body);
                found_tag = root["tag_name"].as_string();
                if (root.contains("html_url")) {
                    std::string html = root["html_url"].as_string();
                    if (!html.empty()) found_url = html;
                }
                if (root.contains("assets") && root["assets"].is_array()) {
                    for (const auto& asset : root["assets"].as_array()) {
                        std::string name = asset["name"].as_string();
                        std::string dl = asset["browser_download_url"].as_string();
                        if (!dl.empty() && name.find("setup") != std::string::npos && name.ends_with(".exe")) {
                            found_url = dl;
                            break;
                        }
                    }
                }
                if (!found_tag.empty()) {
                    int cmp = compare_semver(found_tag, kAppVersion);
                    if (cmp > 0) {
                        status_msg = "发现新版本 " + found_tag;
                    } else {
                        status_msg = "已是最新版本 (v" + std::string(kAppVersion) + ")";
                    }
                } else {
                    status_msg = "未找到可用发布版本";
                }
            } catch (...) {
                status_msg = "解析版本信息失败";
            }
        }
#endif
        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            update_checking_ = false;
            latest_release_tag_ = found_tag;
            latest_download_url_ = found_url;
            update_status_text_ = status_msg;
        }
        status_banner_ = status_msg;
        render();
    }).detach();
}

void MainWindow::trigger_update_download() {
    std::string dl_url;
    std::string tag;
    {
        std::lock_guard<std::mutex> lock(update_mutex_);
        if (update_downloading_) return;
        dl_url = latest_download_url_;
        tag = latest_release_tag_;
        if (dl_url.empty()) {
            dl_url = "https://github.com/vexpaer/gamers_recorder/releases/latest";
        }
        update_downloading_ = true;
        update_status_text_ = "正在下载更新...";
    }
    status_banner_ = "正在下载更新";
    render();

    auto alive = alive_flag_;
    std::thread([this, alive, dl_url, tag]() {
        bool launched_installer = false;
#ifdef _WIN32
        std::string resolved_url = dl_url;
        std::string resolved_tag = tag;
        if (resolved_url.find(".exe") == std::string::npos) {
            auto body = http_get_string(L"api.github.com", L"/repos/vexpaer/gamers_recorder/releases/latest");
            if (body.has_value()) {
                try {
                    JsonValue root = JsonValue::parse(*body);
                    resolved_tag = root["tag_name"].as_string();
                    if (root.contains("assets") && root["assets"].is_array()) {
                        for (const auto& asset : root["assets"].as_array()) {
                            std::string name = asset["name"].as_string();
                            std::string dl = asset["browser_download_url"].as_string();
                            if (!dl.empty() && name.find("setup") != std::string::npos && name.ends_with(".exe")) {
                                resolved_url = dl;
                                break;
                            }
                        }
                    }
                } catch (...) {}
            }
        }

        if (resolved_url.find(".exe") != std::string::npos) {
            std::filesystem::path tmp = std::filesystem::temp_directory_path() / "gamers_recorder-update-setup.exe";
            if (http_download_file_url(utf8_to_wide(resolved_url), tmp)) {
                ShellExecuteW(nullptr, L"open", tmp.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                launched_installer = true;
            }
        }
        if (!launched_installer) {
            ShellExecuteW(nullptr, L"open", utf8_to_wide(resolved_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
#endif
        if (!alive->load()) return;
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            update_downloading_ = false;
            update_status_text_ = launched_installer ? "已启动安装程序" : "已打开下载页面";
        }
        status_banner_ = launched_installer ? "更新程序已就绪" : "已打开下载页";
        render();
    }).detach();
}

void MainWindow::on_timer() {
    ++pulse_tick_;
    if (callbacks_.on_timer_tick) {
        callbacks_.on_timer_tick();
    }
    if (timeline_.is_playing()) {
        int64_t step = static_cast<int64_t>(160.0 * timeline_.playback_rate());
        timeline_.seek(timeline_.playhead_ms() + step);
    }
    if (active_tab_ == MainViewTab::CaptureContent && visible_) {
        poll_audio_levels();
        if (!capture_sources_.empty() && (pulse_tick_ % 3 == 0)) {
            update_one_capture_thumbnail(next_thumb_refresh_idx_ % capture_sources_.size());
            next_thumb_refresh_idx_ = (next_thumb_refresh_idx_ + 1) % capture_sources_.size();
        }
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

void MainWindow::get_visible_timeline_bounds(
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

int64_t MainWindow::time_from_x(int32_t logical_x) const {
    int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
    get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
    int64_t span = std::max<int64_t>(1, vis_max - vis_min);
    double ratio = std::clamp(
        static_cast<double>(logical_x - timeline_scrub_rect_.x) / static_cast<double>(std::max<int32_t>(1, timeline_scrub_rect_.width)),
        0.0, 1.0);
    return vis_min + static_cast<int64_t>(ratio * static_cast<double>(span));
}

int32_t MainWindow::x_from_time(int64_t t_ms) const {
    int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
    get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
    int64_t span = std::max<int64_t>(1, vis_max - vis_min);
    double ratio = static_cast<double>(t_ms - vis_min) / static_cast<double>(span);
    return timeline_scrub_rect_.x + static_cast<int32_t>(ratio * static_cast<double>(timeline_scrub_rect_.width));
}

int32_t MainWindow::cursor_type_at(int32_t phys_x, int32_t phys_y) const {
    if (active_tab_ != MainViewTab::ClipEditor || share_modal_open_ || dropdown_open_) return 0;
    int32_t lx = static_cast<int32_t>(std::lround(phys_x / ui_scale_));
    int32_t ly = static_cast<int32_t>(std::lround(phys_y / ui_scale_));
    if (lx < timeline_scrub_rect_.x || lx > timeline_scrub_rect_.x + timeline_scrub_rect_.width ||
        ly < timeline_scrub_rect_.y || ly > timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
        return 0;
    }
    int64_t cs = clip_editor_.draft_start_ms();
    int64_t ce = clip_editor_.draft_end_ms();
    if (ce > cs) {
        int32_t x1 = x_from_time(cs);
        int32_t x2 = x_from_time(ce);
        if (std::abs(lx - x1) <= 7 || std::abs(lx - x2) <= 7) return 1;
        if (lx > x1 + 7 && lx < x2 - 7) return 2;
    }
    return 0;
}

void MainWindow::close_dropdown() {
    dropdown_open_ = false;
    dropdown_options_.clear();
}

void MainWindow::open_dropdown(UiControlId owner_id, int64_t item_id, const UiClickableButton& anchor, std::vector<DropdownOption> options) {
    if (dropdown_open_ && dropdown_owner_id_ == owner_id && dropdown_item_id_ == item_id) {
        close_dropdown();
        return;
    }
    dropdown_owner_id_ = owner_id;
    dropdown_item_id_ = item_id;
    int32_t row_h = 34;
    int32_t pad = 6;
    int32_t menu_w = std::max<int32_t>(anchor.w, 210);
    int32_t menu_h = static_cast<int32_t>(options.size()) * row_h + pad * 2;

    int32_t menu_x = anchor.x + anchor.w - menu_w;
    int32_t menu_y = anchor.y + anchor.h + 6;
#ifdef _WIN32
    if (hwnd_ != 0) {
        RECT crc{};
        GetClientRect(reinterpret_cast<HWND>(hwnd_), &crc);
        int32_t log_w = std::max<int32_t>(720, static_cast<int32_t>(std::lround(static_cast<int32_t>(crc.right) / ui_scale_)));
        int32_t log_h = std::max<int32_t>(500, static_cast<int32_t>(std::lround(static_cast<int32_t>(crc.bottom) / ui_scale_)));
        if (menu_y + menu_h > log_h - 16) {
            menu_y = std::max<int32_t>(16, anchor.y - menu_h - 6);
        }
        menu_x = std::clamp<int32_t>(menu_x, 16, std::max<int32_t>(16, log_w - menu_w - 16));
    }
#endif
    dropdown_rect_ = ScreenRect{menu_x, menu_y, menu_w, menu_h};
    for (size_t i = 0; i < options.size(); ++i) {
        options[i].x = menu_x + pad;
        options[i].y = menu_y + pad + static_cast<int32_t>(i) * row_h;
        options[i].w = menu_w - pad * 2;
        options[i].h = row_h;
    }
    dropdown_options_ = std::move(options);
    dropdown_open_ = true;
}

void MainWindow::apply_dropdown_selection(UiControlId owner_id, int64_t item_id, int32_t value) {
    auto cfg = config_mgr_.get_config();
    bool apply_host = false;

    switch (owner_id) {
        case UiControlId::EdSpeedDropdown:
            timeline_.set_playback_rate(static_cast<double>(value) / 100.0);
            close_dropdown();
            return;
        case UiControlId::EdMoreMenu:
            close_dropdown();
            execute_control(static_cast<UiControlId>(value), 0);
            return;
        case UiControlId::SetDropRecordingMode:
            cfg.recording_mode = static_cast<RecordingMode>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            apply_host = true;
            break;
        case UiControlId::SetDropBufferDuration:
            cfg.buffer_duration_sec = static_cast<uint32_t>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        case UiControlId::SetDropLowDiskThreshold:
            cfg.low_disk_space_threshold_bytes = static_cast<uint64_t>(value) * 1024ULL * 1024 * 1024;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            ring_buffer_.set_limits(cfg.buffer_duration_sec, cfg.max_cache_bytes, cfg.low_disk_space_threshold_bytes);
            break;
        case UiControlId::SetDropScreenshotFormat:
            cfg.screenshot_format = static_cast<ImageFormat>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropCaptureTarget:
            cfg.capture_target.type = static_cast<CaptureTargetType>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropResolution:
            cfg.resolution = static_cast<ResolutionPreset>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropFrameRate:
            cfg.frame_rate = static_cast<FrameRatePreset>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropVideoCodec:
            cfg.video_codec = static_cast<VideoCodec>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropEncoderBackend:
            cfg.encoder_backend = static_cast<HardwareEncoderBackend>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropQualityBitrate: {
            if (value == 8000) { cfg.quality = QualityPreset::Low; cfg.video_bitrate_kbps = 8000; }
            else if (value == 14000) { cfg.quality = QualityPreset::Medium; cfg.video_bitrate_kbps = 14000; }
            else if (value == 20000) { cfg.quality = QualityPreset::High; cfg.video_bitrate_kbps = 20000; }
            else if (value == 35000) { cfg.quality = QualityPreset::Custom; cfg.video_bitrate_kbps = 35000; }
            else { cfg.quality = QualityPreset::Custom; cfg.video_bitrate_kbps = 50000; }
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        }
        case UiControlId::SetDropGameAudioOnly:
            cfg.audio.game_audio_only = (value != 0);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropSystemVolume:
            cfg.audio.system_output.volume = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropMicVolume:
            cfg.audio.microphone_input.volume = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropAudioSampleRate:
            cfg.audio.sample_rate_hz = static_cast<uint32_t>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropAudioBitrate:
            cfg.audio.bitrate_kbps = static_cast<uint32_t>(value);
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropBackdropDim:
            cfg.hud.backdrop_dim_opacity = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_ && hud_->is_visible()) hud_->show();
            break;
        case UiControlId::SetDropHudOpacity:
            cfg.hud.opacity = static_cast<float>(value) / 100.0f;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->set_opacity(cfg.hud.opacity);
            break;
        case UiControlId::SetCycleAppProfileModeBase: {
            int64_t idx = 0;
            for (auto& [key, prof] : cfg.app_profiles) {
                if (idx == item_id) {
                    prof.mode = static_cast<RecordingMode>(value);
                    config_mgr_.set_app_profile(prof);
                    config_mgr_.save();
                    break;
                }
                ++idx;
            }
            break;
        }
        default:
            break;
    }

    close_dropdown();
    if (apply_host && callbacks_.on_apply_config) {
        callbacks_.on_apply_config();
    }
    status_banner_ = "设置已更新";
}

bool MainWindow::on_key_down(uint32_t vk_code) {
#ifdef _WIN32
    if (capturing_hotkey_.has_value()) {
        if (vk_code == VK_ESCAPE) {
            capturing_hotkey_.reset();
            status_banner_ = "已取消快捷键修改";
            return true;
        }
        if (vk_code == VK_CONTROL || vk_code == VK_LCONTROL || vk_code == VK_RCONTROL ||
            vk_code == VK_SHIFT || vk_code == VK_LSHIFT || vk_code == VK_RSHIFT ||
            vk_code == VK_MENU || vk_code == VK_LMENU || vk_code == VK_RMENU ||
            vk_code == VK_LWIN || vk_code == VK_RWIN) {
            return true;
        }

        HotkeyCombo combo;
        combo.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        combo.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        combo.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        combo.win = false;
        combo.vk_code = vk_code;
        combo.key_name = wide_to_utf8(vk_to_key_name(vk_code));

        config_mgr_.bind_hotkey(*capturing_hotkey_, combo, false);
        config_mgr_.save();
        capturing_hotkey_.reset();
        if (callbacks_.on_apply_config) callbacks_.on_apply_config();

        auto conflicts = config_mgr_.detect_hotkey_conflicts();
        status_banner_ = conflicts.empty() ? ("已绑定 " + combo.to_display_string()) : "存在快捷键冲突";
        return true;
    }

    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl) {
        if (vk_code == VK_OEM_PLUS || vk_code == VK_ADD) {
            set_ui_scale(ui_scale_ + 0.10f);
            return true;
        }
        if (vk_code == VK_OEM_MINUS || vk_code == VK_SUBTRACT) {
            set_ui_scale(ui_scale_ - 0.10f);
            return true;
        }
        if (vk_code == '0' || vk_code == VK_NUMPAD0) {
            set_ui_scale(1.0f);
            return true;
        }
    }

    if (vk_code == VK_SPACE && active_tab_ == MainViewTab::ClipEditor && !share_modal_open_) {
        timeline_.toggle_play_pause();
        return true;
    }

    if (vk_code == VK_ESCAPE && dropdown_open_) {
        close_dropdown();
        return true;
    }
#else
    (void)vk_code;
#endif
    return false;
}

bool MainWindow::on_mouse_wheel(int32_t phys_x, int32_t phys_y, int32_t delta, bool ctrl_held) {
    (void)phys_y;
    if (active_tab_ != MainViewTab::ClipEditor || share_modal_open_) return false;
    int32_t lx = static_cast<int32_t>(std::lround(phys_x / ui_scale_));

    if (ctrl_held) {
        double old_zoom = timeline_zoom_;
        double factor = (delta > 0) ? 1.25 : 0.8;
        timeline_zoom_ = std::clamp(timeline_zoom_ * factor, 1.0, 20.0);
        if (timeline_zoom_ <= 1.01) {
            timeline_zoom_ = 1.0;
            timeline_view_start_norm_ = 0.0;
        } else {
            double cursor_ratio = std::clamp(
                static_cast<double>(lx - timeline_scrub_rect_.x) / static_cast<double>(std::max<int32_t>(1, timeline_scrub_rect_.width)),
                0.0, 1.0);
            double anchor_norm = timeline_view_start_norm_ + cursor_ratio / old_zoom;
            double max_start = std::max(0.0, 1.0 - 1.0 / timeline_zoom_);
            timeline_view_start_norm_ = std::clamp(anchor_norm - cursor_ratio / timeline_zoom_, 0.0, max_start);
        }
        char buf[32];
        std::snprintf(buf, sizeof(buf), "时间轴 %.1fx", timeline_zoom_);
        status_banner_ = buf;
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

void MainWindow::on_mouse_down(int32_t phys_x, int32_t phys_y, bool right_button) {
    int32_t x = static_cast<int32_t>(std::lround(phys_x / ui_scale_));
    int32_t y = static_cast<int32_t>(std::lround(phys_y / ui_scale_));

    if (dropdown_open_) {
        if (!right_button &&
            x >= dropdown_rect_.x && x <= dropdown_rect_.x + dropdown_rect_.width &&
            y >= dropdown_rect_.y && y <= dropdown_rect_.y + dropdown_rect_.height) {
            for (const auto& opt : dropdown_options_) {
                if (x >= opt.x && x <= opt.x + opt.w && y >= opt.y && y <= opt.y + opt.h) {
                    apply_dropdown_selection(dropdown_owner_id_, dropdown_item_id_, opt.value);
                    return;
                }
            }
            return;
        }
        close_dropdown();
        return;
    }

    if (capturing_hotkey_.has_value()) {
        capturing_hotkey_.reset();
    }

    if (active_tab_ == MainViewTab::CaptureContent && !right_button) {
        auto update_slider = [&](const ScreenRect& rc, bool is_sys) {
            double ratio = std::clamp(static_cast<double>(x - rc.x) / static_cast<double>(std::max<int32_t>(1, rc.width)), 0.0, 1.0);
            float vol = static_cast<float>(ratio * 2.0);  // 0% .. 200%
            auto cfg = config_mgr_.get_config();
            if (is_sys) cfg.audio.system_output.volume = vol;
            else cfg.audio.microphone_input.volume = vol;
            config_mgr_.update_config(cfg);
        };
        if (x >= sys_slider_rect_.x - 6 && x <= sys_slider_rect_.x + sys_slider_rect_.width + 6 &&
            y >= sys_slider_rect_.y - 6 && y <= sys_slider_rect_.y + sys_slider_rect_.height + 6) {
            dragging_audio_slider_ = 1;
            update_slider(sys_slider_rect_, true);
            return;
        }
        if (x >= mic_slider_rect_.x - 6 && x <= mic_slider_rect_.x + mic_slider_rect_.width + 6 &&
            y >= mic_slider_rect_.y - 6 && y <= mic_slider_rect_.y + mic_slider_rect_.height + 6) {
            dragging_audio_slider_ = 2;
            update_slider(mic_slider_rect_, false);
            return;
        }
    }

    if (active_tab_ == MainViewTab::ClipEditor && !share_modal_open_ &&
        x >= timeline_scrub_rect_.x && x <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
        y >= timeline_scrub_rect_.y && y <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
        if (right_button) {
            timeline_.seek(time_from_x(x));
            int64_t mid = timeline_.add_user_marker(timeline_.playhead_ms(), "时间轴标记", "");
            if (mid > 0) status_banner_ = "已添加标记";
            return;
        }
        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs) {
            int32_t x1 = x_from_time(cs);
            int32_t x2 = x_from_time(ce);
            if (std::abs(x - x1) <= 7) {
                timeline_drag_mode_ = TimelineDragMode::ResizeClipStart;
                drag_orig_clip_start_ms_ = cs;
                drag_orig_clip_end_ms_ = ce;
                return;
            }
            if (std::abs(x - x2) <= 7) {
                timeline_drag_mode_ = TimelineDragMode::ResizeClipEnd;
                drag_orig_clip_start_ms_ = cs;
                drag_orig_clip_end_ms_ = ce;
                return;
            }
            if (x > x1 + 7 && x < x2 - 7) {
                timeline_drag_mode_ = TimelineDragMode::MoveClipBar;
                drag_anchor_time_ms_ = time_from_x(x);
                drag_orig_clip_start_ms_ = cs;
                drag_orig_clip_end_ms_ = ce;
                return;
            }
        }
        timeline_drag_mode_ = TimelineDragMode::ScrubPlayhead;
        timeline_.seek(time_from_x(x));
        return;
    }

    if (right_button) return;

    for (const auto& btn : buttons_) {
        if (x >= btn.x && x <= btn.x + btn.w && y >= btn.y && y <= btn.y + btn.h) {
            execute_control(btn.id, btn.item_id, &btn);
            return;
        }
    }
}

void MainWindow::on_mouse_move(int32_t phys_x, int32_t phys_y, bool left_button_held) {
    int32_t x = static_cast<int32_t>(std::lround(phys_x / ui_scale_));
    int32_t y = static_cast<int32_t>(std::lround(phys_y / ui_scale_));
    hover_x_ = x;
    hover_y_ = y;

    if (!left_button_held) return;

    if (dragging_audio_slider_ != 0) {
        const ScreenRect& rc = (dragging_audio_slider_ == 1) ? sys_slider_rect_ : mic_slider_rect_;
        double ratio = std::clamp(static_cast<double>(x - rc.x) / static_cast<double>(std::max<int32_t>(1, rc.width)), 0.0, 1.0);
        float vol = static_cast<float>(ratio * 2.0);
        auto cfg = config_mgr_.get_config();
        if (dragging_audio_slider_ == 1) cfg.audio.system_output.volume = vol;
        else cfg.audio.microphone_input.volume = vol;
        config_mgr_.update_config(cfg);
        return;
    }

    if (timeline_drag_mode_ != TimelineDragMode::None) {
        int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
        get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
        int64_t t = time_from_x(x);
        switch (timeline_drag_mode_) {
            case TimelineDragMode::ScrubPlayhead:
                timeline_.seek(t);
                break;
            case TimelineDragMode::ResizeClipStart: {
                int64_t ns = std::clamp<int64_t>(t, tot_min, drag_orig_clip_end_ms_ - 500);
                clip_editor_.set_clip_start(ns);
                timeline_.seek(ns);
                break;
            }
            case TimelineDragMode::ResizeClipEnd: {
                int64_t ne = std::clamp<int64_t>(t, drag_orig_clip_start_ms_ + 500, tot_max);
                clip_editor_.set_clip_end(ne);
                timeline_.seek(ne);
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
}

void MainWindow::on_mouse_up() {
    if (dragging_audio_slider_ != 0) {
        dragging_audio_slider_ = 0;
        config_mgr_.save();
        status_banner_ = "音量已保存";
    }
    timeline_drag_mode_ = TimelineDragMode::None;
}

void MainWindow::execute_control(UiControlId id, int64_t item_id, const UiClickableButton* anchor) {
    auto cfg = config_mgr_.get_config();
    auto ensure_anchor = [&]() -> UiClickableButton {
        return anchor ? *anchor : UiClickableButton{500, 200, 180, 32, id, item_id, L""};
    };

    switch (id) {
        case UiControlId::TabLibrary:
            active_tab_ = MainViewTab::Library;
            share_modal_open_ = false;
            break;
        case UiControlId::TabCaptureContent:
            active_tab_ = MainViewTab::CaptureContent;
            share_modal_open_ = false;
            refresh_capture_sources();
            break;
        case UiControlId::TabClipEditor:
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::TabSettings:
            active_tab_ = MainViewTab::Settings;
            share_modal_open_ = false;
            break;

        // Sidebar Bottom Quick Actions
        case UiControlId::QuickToggleManualRec:
            if (callbacks_.toggle_manual_recording) callbacks_.toggle_manual_recording();
            break;
        case UiControlId::QuickPauseResume:
            if (callbacks_.toggle_pause_resume) callbacks_.toggle_pause_resume();
            break;
        case UiControlId::QuickAddMarker: {
            int64_t mid = timeline_.add_user_marker(0, "高光标记", "");
            status_banner_ = (mid > 0) ? "已添加标记" : "";
            break;
        }
        case UiControlId::QuickSave30s: {
            int64_t cid = clip_editor_.save_recent_seconds(30, "高光片段");
            if (cid > 0) status_banner_ = "已保存最近 30 秒";
            break;
        }
        case UiControlId::QuickTakeScreenshot:
            if (callbacks_.take_screenshot) callbacks_.take_screenshot();
            status_banner_ = "已保存截图";
            break;

        // Capture Content Tab controls
        case UiControlId::CapModeMonitor:
            cfg.capture_target.type = CaptureTargetType::EntireMonitor;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "目标: 显示器";
            break;
        case UiControlId::CapModeMultiMonitor:
            cfg.capture_target.type = CaptureTargetType::MultiMonitorCombined;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "目标: 多显示器";
            break;
        case UiControlId::CapModeActiveFollow:
            cfg.capture_target.type = CaptureTargetType::ActiveWindowFollow;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "目标: 活动窗口跟随";
            break;
        case UiControlId::CapModeFullscreenGame:
            cfg.capture_target.type = CaptureTargetType::FullscreenGame;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "目标: 全屏游戏";
            break;
        case UiControlId::CapModeRegion:
            cfg.capture_target.type = CaptureTargetType::ScreenRegion;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            status_banner_ = "目标: 屏幕区域";
            break;
        case UiControlId::CapRefreshSources:
            refresh_capture_sources();
            status_banner_ = "已刷新窗口列表";
            break;
        case UiControlId::CapSelectSourceBase: {
            if (item_id >= 0 && static_cast<size_t>(item_id) < capture_sources_.size()) {
                const auto& src = capture_sources_[static_cast<size_t>(item_id)];
                if (src.is_multi_monitor) {
                    cfg.capture_target.type = CaptureTargetType::MultiMonitorCombined;
                } else if (src.is_monitor) {
                    cfg.capture_target.type = (src.monitor_index == 0) ? CaptureTargetType::EntireMonitor : CaptureTargetType::SpecificMonitor;
                    cfg.capture_target.monitor_index = src.monitor_index;
                    cfg.capture_target.region = src.bounds;
                    cfg.capture_target.window_handle = 0;
                    cfg.capture_target.window_title = src.raw_title;
                    cfg.capture_target.exe_name.clear();
                } else {
                    cfg.capture_target.type = CaptureTargetType::SpecificWindow;
                    cfg.capture_target.window_handle = src.hwnd;
                    cfg.capture_target.window_title = src.raw_title;
                    cfg.capture_target.exe_name = src.exe_name;
                    cfg.capture_target.region = src.bounds;
                }
                config_mgr_.update_config(cfg);
                config_mgr_.save();
                status_banner_ = "已选择 " + src.raw_title;
            }
            break;
        }
        case UiControlId::CapToggleSystemMute:
            cfg.audio.system_output.enabled = !cfg.audio.system_output.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::CapToggleGameAudioOnly:
            cfg.audio.game_audio_only = !cfg.audio.game_audio_only;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::CapToggleMicMute:
            cfg.audio.microphone_input.enabled = !cfg.audio.microphone_input.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;

        // Library controls
        case UiControlId::LibFilterAll: library_filter_mode_ = 0; break;
        case UiControlId::LibFilterSessions: library_filter_mode_ = 1; break;
        case UiControlId::LibFilterClips: library_filter_mode_ = 2; break;
        case UiControlId::LibFilterScreenshots: library_filter_mode_ = 3; break;
        case UiControlId::SetOpenMediaDir: {
            auto dir = cfg.media_library_dir;
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
#ifdef _WIN32
            ShellExecuteW(nullptr, L"open", utf8_to_wide(dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
            break;
        }
        case UiControlId::LibOpenSessionBase:
            timeline_.set_active_session(item_id);
            clip_editor_.begin_clip_at_playhead();
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::LibQuickClipSessionBase: {
            timeline_.set_active_session(item_id);
            int64_t cid = clip_editor_.save_recent_seconds(30, "高光片段");
            if (cid > 0) status_banner_ = "已保存 30 秒片段";
            break;
        }
        case UiControlId::LibEditClipBase:
            clip_editor_.open_saved_clip(item_id);
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::LibExportClipBase: {
            Mp4ExportOptions opts;
            opts.output_path = std::filesystem::path(cfg.media_library_dir) / "exports" /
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
        case UiControlId::LibShareClipBase:
            shared_clip_id_ = item_id;
            active_lan_share_ = share_mgr_.create_lan_share(item_id);
            active_cloud_share_ = share_mgr_.create_temporary_cloud_link(item_id, 48, true);
            active_qr_matrix_ = ShareManager::generate_qr_code(active_lan_share_.url);
            share_modal_open_ = true;
            active_tab_ = MainViewTab::ClipEditor;
            break;
        case UiControlId::LibCopyClipBase: {
            auto c = db_.get_clip(item_id);
            if (c.has_value()) {
                std::string path = c->exported_mp4_path.empty()
                                       ? (cfg.media_library_dir + "/exports/clip_" + std::to_string(item_id) + ".mp4")
                                       : c->exported_mp4_path;
                clip_editor_.copy_video_file_to_clipboard(path);
                status_banner_ = "已复制视频";
            }
            break;
        }
        case UiControlId::LibDeleteClipBase:
            clip_editor_.delete_clip(item_id);
            status_banner_ = "已删除片段";
            break;
        case UiControlId::LibCopyShotBase: {
            for (const auto& s : db_.query_screenshots()) {
                if (s.id == item_id) {
                    clip_editor_.copy_screenshot_to_clipboard(s.file_path);
                    status_banner_ = "已复制截图";
                    break;
                }
            }
            break;
        }
        case UiControlId::LibDeleteShotBase:
            db_.delete_screenshot(item_id, true);
            status_banner_ = "已删除截图";
            break;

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
        case UiControlId::EdSpeedDropdown: {
            int cur = static_cast<int>(timeline_.playback_rate() * 100.0 + 0.5);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"0.5x", cur == 50},
                {100, L"1.0x", cur == 100},
                {150, L"1.5x", cur == 150},
                {200, L"2.0x", cur == 200},
                {400, L"4.0x", cur == 400}
            });
            break;
        }
        case UiControlId::EdMoreMenu:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(UiControlId::EdBeginClipDraft), L"✂ 新建选区", false},
                {static_cast<int32_t>(UiControlId::EdSetClipStart), L"[ 设当前为起点", false},
                {static_cast<int32_t>(UiControlId::EdSetClipEnd), L"] 设当前为终点", false},
                {static_cast<int32_t>(UiControlId::EdExportMp4), L"📤 导出 MP4", false},
                {static_cast<int32_t>(UiControlId::EdCopyVideoFile), L"📋 复制视频文件", false},
                {static_cast<int32_t>(UiControlId::EdOpenShareModal), L"🔗 扫码分享", false},
                {static_cast<int32_t>(UiControlId::EdEmitDemoSdkEvent), L"✨ 模拟高光事件", false}
            });
            break;
        case UiControlId::EdEmitDemoSdkEvent:
            if (ipc_server_) {
                ipc_server_->process_incoming_json_payload(
                    R"json({"name":"五杀高光","description":"SDK 事件","icon":"trophy","color":"#FFD60A","game_state":"InGame","game_mode":"Ranked"})json");
                status_banner_ = "已记录高光事件";
            }
            break;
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
            opts.output_path = std::filesystem::path(cfg.media_library_dir) / "exports" /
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
                                    ? (cfg.media_library_dir + "/exports/clip_" + std::to_string(clips.front().id) + ".mp4")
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

        // Settings Sub-Tabs
        case UiControlId::SetSubGeneralStorage: settings_sub_tab_ = SettingsSubTab::GeneralStorage; break;
        case UiControlId::SetSubVideoCapture: settings_sub_tab_ = SettingsSubTab::VideoCapture; break;
        case UiControlId::SetSubAudio: settings_sub_tab_ = SettingsSubTab::Audio; break;
        case UiControlId::SetSubOverlay: settings_sub_tab_ = SettingsSubTab::Overlay; break;
        case UiControlId::SetSubShortcuts: settings_sub_tab_ = SettingsSubTab::Shortcuts; break;
        case UiControlId::SetSubAppProfiles: settings_sub_tab_ = SettingsSubTab::AppProfiles; break;

        // General & Storage
        case UiControlId::SetDropRecordingMode:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(RecordingMode::Off), L"已关闭 (按需手动)", cfg.recording_mode == RecordingMode::Off},
                {static_cast<int32_t>(RecordingMode::Background), L"后台循环录制", cfg.recording_mode == RecordingMode::Background},
                {static_cast<int32_t>(RecordingMode::Manual), L"手动录制模式", cfg.recording_mode == RecordingMode::Manual}
            });
            break;
        case UiControlId::SetBrowseMediaDir: {
#ifdef _WIN32
            if (auto chosen = browse_folder_dialog(reinterpret_cast<HWND>(hwnd_), L"选择录像与循环缓存保存目录")) {
                cfg.media_library_dir = *chosen;
                std::error_code ec;
                std::filesystem::create_directories(cfg.media_library_dir, ec);
                config_mgr_.update_config(cfg);
                config_mgr_.save();
                ring_buffer_.set_storage_root(cfg.media_library_dir);
                if (callbacks_.on_apply_config) callbacks_.on_apply_config();
                status_banner_ = "已更新缓存目录";
            }
#endif
            break;
        }
        case UiControlId::SetBrowseScreenshotDir: {
#ifdef _WIN32
            if (auto chosen = browse_folder_dialog(reinterpret_cast<HWND>(hwnd_), L"选择截图保存目录")) {
                cfg.screenshot_dir = *chosen;
                std::error_code ec;
                std::filesystem::create_directories(cfg.screenshot_dir, ec);
                config_mgr_.update_config(cfg);
                config_mgr_.save();
                if (screenshots_) screenshots_->set_default_directory(cfg.screenshot_dir);
                if (callbacks_.on_apply_config) callbacks_.on_apply_config();
                status_banner_ = "已更新截图目录";
            }
#endif
            break;
        }
        case UiControlId::SetDropBufferDuration:
            open_dropdown(id, 0, ensure_anchor(), {
                {300, L"5 分钟", cfg.buffer_duration_sec == 300},
                {900, L"15 分钟", cfg.buffer_duration_sec == 900},
                {1800, L"30 分钟", cfg.buffer_duration_sec == 1800},
                {3600, L"60 分钟", cfg.buffer_duration_sec == 3600},
                {7200, L"120 分钟", cfg.buffer_duration_sec == 7200}
            });
            break;
        case UiControlId::SetDropLowDiskThreshold: {
            int cur_gb = static_cast<int>(cfg.low_disk_space_threshold_bytes / (1024ULL * 1024 * 1024));
            open_dropdown(id, 0, ensure_anchor(), {
                {1, L"1 GB", cur_gb == 1},
                {2, L"2 GB", cur_gb == 2},
                {5, L"5 GB", cur_gb == 5},
                {10, L"10 GB", cur_gb == 10}
            });
            break;
        }
        case UiControlId::SetDropScreenshotFormat:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(ImageFormat::PNG), L"PNG 无损", cfg.screenshot_format == ImageFormat::PNG},
                {static_cast<int32_t>(ImageFormat::JPEG), L"JPEG 高画质", cfg.screenshot_format == ImageFormat::JPEG}
            });
            break;
        case UiControlId::SetToggleAutostart:
            cfg.start_with_windows = !cfg.start_with_windows;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            TrayController::set_windows_autostart(cfg.start_with_windows);
            break;
        case UiControlId::SetToggleMinimizeToTray:
            cfg.minimize_to_tray_on_close = !cfg.minimize_to_tray_on_close;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetTogglePauseOnLock:
            cfg.pause_on_lock_screen = !cfg.pause_on_lock_screen;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetCheckUpdates:
            trigger_update_check();
            break;
        case UiControlId::SetDownloadUpdate:
            trigger_update_download();
            break;

        // Video & Capture
        case UiControlId::SetDropCaptureTarget:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(CaptureTargetType::EntireMonitor), L"整个显示器", cfg.capture_target.type == CaptureTargetType::EntireMonitor},
                {static_cast<int32_t>(CaptureTargetType::SpecificMonitor), L"指定显示器", cfg.capture_target.type == CaptureTargetType::SpecificMonitor},
                {static_cast<int32_t>(CaptureTargetType::MultiMonitorCombined), L"多显示器组合", cfg.capture_target.type == CaptureTargetType::MultiMonitorCombined},
                {static_cast<int32_t>(CaptureTargetType::SpecificWindow), L"指定应用程序窗口", cfg.capture_target.type == CaptureTargetType::SpecificWindow},
                {static_cast<int32_t>(CaptureTargetType::MouseSelectedWindow), L"鼠标选择窗口", cfg.capture_target.type == CaptureTargetType::MouseSelectedWindow},
                {static_cast<int32_t>(CaptureTargetType::ScreenRegion), L"指定屏幕区域", cfg.capture_target.type == CaptureTargetType::ScreenRegion},
                {static_cast<int32_t>(CaptureTargetType::ActiveWindowFollow), L"当前活动窗口跟随", cfg.capture_target.type == CaptureTargetType::ActiveWindowFollow},
                {static_cast<int32_t>(CaptureTargetType::FullscreenGame), L"全屏游戏独占", cfg.capture_target.type == CaptureTargetType::FullscreenGame}
            });
            break;
        case UiControlId::SetDropResolution:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(ResolutionPreset::P720), L"720p (1280×720)", cfg.resolution == ResolutionPreset::P720},
                {static_cast<int32_t>(ResolutionPreset::P1080), L"1080p (1920×1080)", cfg.resolution == ResolutionPreset::P1080},
                {static_cast<int32_t>(ResolutionPreset::P1440), L"1440p (2560×1440)", cfg.resolution == ResolutionPreset::P1440},
                {static_cast<int32_t>(ResolutionPreset::P2160_4K), L"4K (3840×2160)", cfg.resolution == ResolutionPreset::P2160_4K},
                {static_cast<int32_t>(ResolutionPreset::Original), L"原始分辨率", cfg.resolution == ResolutionPreset::Original}
            });
            break;
        case UiControlId::SetDropFrameRate:
            open_dropdown(id, 0, ensure_anchor(), {
                {30, L"30 FPS", cfg.frame_rate == FrameRatePreset::FPS30},
                {60, L"60 FPS", cfg.frame_rate == FrameRatePreset::FPS60},
                {120, L"120 FPS", cfg.frame_rate == FrameRatePreset::FPS120}
            });
            break;
        case UiControlId::SetDropVideoCodec:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(VideoCodec::H264), L"H.264 (AVC)", cfg.video_codec == VideoCodec::H264},
                {static_cast<int32_t>(VideoCodec::HEVC), L"H.265 (HEVC)", cfg.video_codec == VideoCodec::HEVC},
                {static_cast<int32_t>(VideoCodec::AV1), L"AV1 (硬件)", cfg.video_codec == VideoCodec::AV1}
            });
            break;
        case UiControlId::SetDropEncoderBackend:
            open_dropdown(id, 0, ensure_anchor(), {
                {static_cast<int32_t>(HardwareEncoderBackend::Auto), L"自动检测硬件", cfg.encoder_backend == HardwareEncoderBackend::Auto},
                {static_cast<int32_t>(HardwareEncoderBackend::NVENC), L"NVIDIA NVENC", cfg.encoder_backend == HardwareEncoderBackend::NVENC},
                {static_cast<int32_t>(HardwareEncoderBackend::AMF), L"AMD AMF", cfg.encoder_backend == HardwareEncoderBackend::AMF},
                {static_cast<int32_t>(HardwareEncoderBackend::OneVPL), L"Intel oneVPL", cfg.encoder_backend == HardwareEncoderBackend::OneVPL},
                {static_cast<int32_t>(HardwareEncoderBackend::MediaFoundationHW), L"MediaFoundation HW", cfg.encoder_backend == HardwareEncoderBackend::MediaFoundationHW}
            });
            break;
        case UiControlId::SetDropQualityBitrate:
            open_dropdown(id, 0, ensure_anchor(), {
                {8000, L"低 · 8 Mbps", cfg.video_bitrate_kbps == 8000},
                {14000, L"标准 · 14 Mbps", cfg.video_bitrate_kbps == 14000},
                {20000, L"高 · 20 Mbps", cfg.video_bitrate_kbps == 20000},
                {35000, L"超清 · 35 Mbps", cfg.video_bitrate_kbps == 35000},
                {50000, L"极致 · 50 Mbps", cfg.video_bitrate_kbps >= 50000}
            });
            break;
        case UiControlId::SetToggleHdr:
            cfg.hdr_enabled = !cfg.hdr_enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleCursor:
            cfg.capture_cursor = !cfg.capture_cursor;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleSoftwareFallback:
            cfg.allow_software_fallback = !cfg.allow_software_fallback;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;

        // Audio
        case UiControlId::SetToggleSystemAudio:
            cfg.audio.system_output.enabled = !cfg.audio.system_output.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropGameAudioOnly:
            open_dropdown(id, 0, ensure_anchor(), {
                {1, L"仅录制游戏音频", cfg.audio.game_audio_only},
                {0, L"全部系统音频", !cfg.audio.game_audio_only}
            });
            break;
        case UiControlId::SetDropSystemVolume: {
            int cur = static_cast<int>(cfg.audio.system_output.volume * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"50%", cur == 50},
                {80, L"80%", cur == 80},
                {100, L"100%", cur == 100},
                {125, L"125%", cur == 125},
                {150, L"150%", cur == 150}
            });
            break;
        }
        case UiControlId::SetToggleMicAudio:
            cfg.audio.microphone_input.enabled = !cfg.audio.microphone_input.enabled;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropMicVolume: {
            int cur = static_cast<int>(cfg.audio.microphone_input.volume * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"50%", cur == 50},
                {80, L"80%", cur == 80},
                {100, L"100%", cur == 100},
                {125, L"125%", cur == 125},
                {150, L"150%", cur == 150}
            });
            break;
        }
        case UiControlId::SetToggleMicMono:
            cfg.audio.mic_force_mono = !cfg.audio.mic_force_mono;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleMicAutoGain:
            cfg.audio.mic_auto_gain = !cfg.audio.mic_auto_gain;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetDropAudioSampleRate:
            open_dropdown(id, 0, ensure_anchor(), {
                {44100, L"44.1 kHz", cfg.audio.sample_rate_hz == 44100},
                {48000, L"48 kHz", cfg.audio.sample_rate_hz == 48000}
            });
            break;
        case UiControlId::SetDropAudioBitrate:
            open_dropdown(id, 0, ensure_anchor(), {
                {128, L"128 kbps", cfg.audio.bitrate_kbps == 128},
                {160, L"160 kbps", cfg.audio.bitrate_kbps == 160},
                {192, L"192 kbps", cfg.audio.bitrate_kbps == 192},
                {256, L"256 kbps", cfg.audio.bitrate_kbps == 256},
                {320, L"320 kbps", cfg.audio.bitrate_kbps == 320}
            });
            break;

        // Overlay & Notifications
        case UiControlId::SetDropBackdropDim: {
            int cur = static_cast<int>(cfg.hud.backdrop_dim_opacity * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {50, L"50% 轻度暗化", cur == 50},
                {65, L"65% 标准暗化", cur == 65},
                {72, L"72% 默认暗化", cur == 72},
                {85, L"85% 深度暗化", cur == 85}
            });
            break;
        }
        case UiControlId::SetDropHudOpacity: {
            int cur = static_cast<int>(cfg.hud.opacity * 100.0f + 0.5f);
            open_dropdown(id, 0, ensure_anchor(), {
                {72, L"72%", cur == 72},
                {85, L"85%", cur == 85},
                {94, L"94%", cur == 94},
                {100, L"100% 不透明", cur == 100}
            });
            break;
        }
        case UiControlId::SetToggleRecCornerBadge:
            cfg.hud.show_rec_corner_badge = !cfg.hud.show_rec_corner_badge;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->refresh_rec_badge_visibility();
            break;
        case UiControlId::SetToggleHotkeyNotif:
            cfg.show_hotkey_notifications = !cfg.show_hotkey_notifications;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            break;
        case UiControlId::SetToggleExcludeCapture:
            cfg.hud.exclude_from_capture = !cfg.hud.exclude_from_capture;
            config_mgr_.update_config(cfg);
            config_mgr_.save();
            if (hud_) hud_->set_exclude_from_capture(cfg.hud.exclude_from_capture);
            break;

        // Shortcuts
        case UiControlId::SetRebindHotkeyBase:
            capturing_hotkey_ = static_cast<HotkeyAction>(item_id);
            status_banner_ = "请按下新组合键 (Esc 取消)";
            break;
        case UiControlId::SetRestoreDefaultHotkeys:
            config_mgr_.reset_hotkeys_to_default();
            config_mgr_.save();
            capturing_hotkey_.reset();
            if (callbacks_.on_apply_config) callbacks_.on_apply_config();
            status_banner_ = "已恢复默认快捷键";
            break;

        // App Profiles
        case UiControlId::SetAddExeProfilePicker: {
#ifdef _WIN32
            if (auto exe_path = browse_exe_file_dialog(reinterpret_cast<HWND>(hwnd_))) {
                std::filesystem::path p(*exe_path);
                AppProfile prof;
                prof.exe_name = p.filename().string();
                prof.display_name = p.stem().string();
                prof.mode = RecordingMode::Background;
                config_mgr_.set_app_profile(prof);
                config_mgr_.save();
                status_banner_ = "已添加应用: " + prof.exe_name;
            }
#endif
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
            status_banner_ = "已添加预设规则";
            break;
        }
        case UiControlId::SetCycleAppProfileModeBase: {
            int64_t idx = 0;
            for (const auto& [key, prof] : cfg.app_profiles) {
                if (idx == item_id) {
                    open_dropdown(id, item_id, ensure_anchor(), {
                        {static_cast<int32_t>(RecordingMode::Off), L"不录制 (隐私排除)", prof.mode == RecordingMode::Off},
                        {static_cast<int32_t>(RecordingMode::Background), L"后台循环录制", prof.mode == RecordingMode::Background},
                        {static_cast<int32_t>(RecordingMode::Manual), L"仅手动录制", prof.mode == RecordingMode::Manual}
                    });
                    break;
                }
                ++idx;
            }
            break;
        }
        case UiControlId::SetDeleteAppProfileBase: {
            int64_t idx = 0;
            for (const auto& [key, prof] : cfg.app_profiles) {
                if (idx == item_id) {
                    config_mgr_.remove_app_profile(key);
                    config_mgr_.save();
                    status_banner_ = "已删除应用规则";
                    break;
                }
                ++idx;
            }
            break;
        }
        case UiControlId::SetResetDefaults: {
            GlobalConfig def;
            def.hotkeys = ConfigManager::default_hotkeys();
            def.media_library_dir = cfg.media_library_dir;
            def.screenshot_dir = cfg.screenshot_dir;
            def.ui_scale = 1.0f;
            ui_scale_ = 1.0f;
            config_mgr_.update_config(def);
            config_mgr_.save();
            if (callbacks_.on_apply_config) callbacks_.on_apply_config();
            status_banner_ = "已恢复默认设置";
            break;
        }
        default:
            break;
    }
}

void MainWindow::on_paint_hdc(void* hdc_ptr, int32_t phys_width, int32_t phys_height) {
#ifdef _WIN32
    HDC hdc = static_cast<HDC>(hdc_ptr);
    buttons_.clear();

    // Fill physical backing surface first to guarantee zero unpainted edges
    fill_solid_rect(hdc, 0, 0, phys_width, phys_height, RGB(9, 9, 11));

    // Apply global UI scale via GDI World Transform (Ctrl + +/-)
    SetGraphicsMode(hdc, GM_ADVANCED);
    XFORM xf{ui_scale_, 0.0f, 0.0f, ui_scale_, 0.0f, 0.0f};
    SetWorldTransform(hdc, &xf);

    int32_t width = std::max<int32_t>(720, static_cast<int32_t>(std::lround(phys_width / ui_scale_)));
    int32_t height = std::max<int32_t>(500, static_cast<int32_t>(std::lround(phys_height / ui_scale_)));

    HFONT fontHero = CreateFontW(-22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontBrand = CreateFontW(-16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Display");
    HFONT fontSub = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    HFONT fontBody = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI Variable Text");
    SetBkMode(hdc, TRANSPARENT);

    auto add_btn = [&](int32_t x, int32_t y, int32_t w, int32_t h, UiControlId id, int64_t item_id, const std::wstring& label,
                       bool primary = false, bool danger = false, bool active = false, bool is_toggle = false, bool is_dropdown = false) {
        buttons_.push_back({x, y, w, h, id, item_id, label, primary, danger, active, is_toggle, is_dropdown});
    };

    // =========================================================================
    // 1. Left macOS-Style Sidebar (0..220)
    // =========================================================================
    constexpr int32_t kSidebarW = 220;
    fill_solid_rect(hdc, 0, 0, kSidebarW, height, RGB(14, 14, 18));
    fill_solid_rect(hdc, kSidebarW - 1, 0, 1, height, RGB(28, 28, 36));

    // White-background 📽️ Brand Badge + Title
    draw_white_projector_badge(hdc, 18, 18, 32);
    SelectObject(hdc, fontBrand);
    draw_text_w(hdc, L"Gamers Recorder", 58, 20, 150, 28, RGB(245, 245, 247));

    // Sidebar Navigation Pills (媒体库 / 录制内容 / 回放 / 设置)
    add_btn(14, 74, kSidebarW - 28, 38, UiControlId::TabLibrary, 0, L"媒体库", false, false, active_tab_ == MainViewTab::Library);
    add_btn(14, 118, kSidebarW - 28, 38, UiControlId::TabCaptureContent, 0, L"录制内容", false, false, active_tab_ == MainViewTab::CaptureContent);
    add_btn(14, 162, kSidebarW - 28, 38, UiControlId::TabClipEditor, 0, L"回放", false, false, active_tab_ == MainViewTab::ClipEditor);
    add_btn(14, 206, kSidebarW - 28, 38, UiControlId::TabSettings, 0, L"设置", false, false, active_tab_ == MainViewTab::Settings);

    // Sidebar Bottom Live Status & Quick-Action Deck (No 10 GB, No 打开目录, No 整理缓存)
    RecordingState rec_state = callbacks_.get_recording_state ? callbacks_.get_recording_state() : RecordingState::Idle;
    auto cfg = config_mgr_.get_config();
    auto tl_snap = timeline_.get_snapshot();
    int64_t active_rec_ms = (rec_state == RecordingState::ManualRecording || rec_state == RecordingState::BackgroundRecording)
                                ? std::max<int64_t>(0, tl_snap.latest_live_ms - tl_snap.earliest_playable_ms)
                                : 0;

    int32_t card_y = height - 148;
    COLORREF card_border = RGB(34, 34, 44);
    COLORREF dot_col = RGB(134, 134, 139);
    std::wstring st_name = L"未录制";
    if (rec_state == RecordingState::ManualRecording) {
        dot_col = (pulse_tick_ % 3 == 0) ? RGB(180, 32, 28) : RGB(255, 69, 58);
        card_border = RGB(255, 69, 58);
        st_name = L"REC 录制中";
    } else if (rec_state == RecordingState::BackgroundRecording) {
        dot_col = (pulse_tick_ % 3 == 0) ? RGB(28, 140, 56) : RGB(48, 209, 88);
        card_border = RGB(48, 209, 88);
        st_name = L"后台录制";
    } else if (rec_state == RecordingState::Paused) {
        dot_col = RGB(255, 159, 10);
        card_border = RGB(255, 159, 10);
        st_name = L"已暂停";
    }
    draw_round_box(hdc, 14, card_y, kSidebarW - 28, 134, 14, RGB(20, 20, 26), card_border);

    HBRUSH dbr = CreateSolidBrush(dot_col);
    HPEN dpen = CreatePen(PS_SOLID, 1, dot_col);
    SelectObject(hdc, dbr);
    SelectObject(hdc, dpen);
    Ellipse(hdc, 28, card_y + 18, 38, card_y + 28);
    DeleteObject(dbr);
    DeleteObject(dpen);

    SelectObject(hdc, fontSub);
    draw_text_w(hdc, st_name, 46, card_y + 11, 90, 24, RGB(245, 245, 247));
    SelectObject(hdc, fontBody);
    draw_text_w(hdc, format_mm_ss(active_rec_ms), 138, card_y + 11, 54, 24, RGB(180, 180, 188), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // Quick-Action Buttons cleanly arranged inside Bottom-Left Card (Icon-first!)
    int32_t qy1 = card_y + 44;
    add_btn(24, qy1, 118, 34, UiControlId::QuickToggleManualRec, 0,
            rec_state == RecordingState::ManualRecording ? L"⏹ 停止" : L"● 录制",
            false, rec_state == RecordingState::ManualRecording);
    add_btn(148, qy1, 48, 34, UiControlId::QuickPauseResume, 0,
            rec_state == RecordingState::Paused ? L"▶" : L"⏸");

    int32_t qy2 = card_y + 86;
    add_btn(24, qy2, 48, 34, UiControlId::QuickAddMarker, 0, L"🔖");
    add_btn(78, qy2, 64, 34, UiControlId::QuickSave30s, 0, L"⚡30s", true);
    add_btn(148, qy2, 48, 34, UiControlId::QuickTakeScreenshot, 0, L"📷");

    // =========================================================================
    // 2. Clean Top Header Bar (No Overlay button, no top-right action clutter)
    // =========================================================================
    int32_t content_x = kSidebarW + 26;
    int32_t content_w = width - content_x - 26;

    SelectObject(hdc, fontHero);
    std::wstring page_title = L"媒体库";
    if (active_tab_ == MainViewTab::CaptureContent) page_title = L"录制内容";
    else if (active_tab_ == MainViewTab::ClipEditor) page_title = L"回放";
    else if (active_tab_ == MainViewTab::Settings) page_title = L"设置";
    draw_text_w(hdc, page_title, content_x, 20, 120, 32, RGB(245, 245, 247));

    if (rec_state != RecordingState::Idle) {
        int32_t pill_x = content_x + 116;
        COLORREF pbg = RGB(56, 18, 22);
        COLORREF pbd = RGB(255, 69, 58);
        std::wstring ptxt = L"● REC  " + format_mm_ss(active_rec_ms);
        if (rec_state == RecordingState::BackgroundRecording) {
            pbg = RGB(16, 44, 26);
            pbd = RGB(48, 209, 88);
            ptxt = L"● 后台  " + format_mm_ss(active_rec_ms);
        } else if (rec_state == RecordingState::Paused) {
            pbg = RGB(52, 34, 12);
            pbd = RGB(255, 159, 10);
            ptxt = L"⏸ 已暂停";
        }
        draw_round_box(hdc, pill_x, 22, 130, 28, 14, pbg, pbd);
        SelectObject(hdc, fontSub);
        draw_text_w(hdc, ptxt, pill_x, 22, 130, 28, RGB(250, 250, 252), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    if (active_tab_ == MainViewTab::Library) {
        int32_t fx = content_x + (rec_state != RecordingState::Idle ? 260 : 108);
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterAll, 0, L"全部", false, false, library_filter_mode_ == 0); fx += 64;
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterSessions, 0, L"会话", false, false, library_filter_mode_ == 1); fx += 64;
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterClips, 0, L"片段", false, false, library_filter_mode_ == 2); fx += 64;
        add_btn(fx, 20, 58, 32, UiControlId::LibFilterScreenshots, 0, L"截图", false, false, library_filter_mode_ == 3);
    }

    if (!status_banner_.empty()) {
        SelectObject(hdc, fontBody);
        draw_text_w(hdc, utf8_to_wide(status_banner_), content_x + content_w - 220, 20, 220, 32, RGB(10, 132, 255), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    fill_solid_rect(hdc, content_x, 68, content_w, 1, RGB(24, 24, 30));

    // =========================================================================
    // 3. Main View Body
    // =========================================================================
    if (active_tab_ == MainViewTab::Library) {
        int32_t cur_y = 88;

        // A. Sessions
        if (library_filter_mode_ == 0 || library_filter_mode_ == 1) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"录制会话", content_x, cur_y, 200, 22, RGB(134, 134, 139));
            cur_y += 28;

            auto sessions = db_.query_sessions();
            if (sessions.empty()) {
                draw_round_box(hdc, content_x, cur_y, content_w, 52, 12, RGB(16, 16, 20), RGB(28, 28, 36));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无录制会话", content_x, cur_y, content_w, 52, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                cur_y += 62;
            } else {
                size_t max_sess = std::min<size_t>(sessions.size(), 3);
                for (size_t i = 0; i < max_sess; ++i) {
                    const auto& s = sessions[i];
                    draw_round_box(hdc, content_x, cur_y, content_w, 54, 12, RGB(18, 18, 23), RGB(32, 32, 40));

                    COLORREF sc = s.is_active ? RGB(48, 209, 88) : RGB(10, 132, 255);
                    draw_round_box(hdc, content_x + 16, cur_y + 18, 6, 18, 4, sc, sc);

                    SelectObject(hdc, fontSub);
                    std::wstring title = utf8_to_wide(s.app_name.empty() ? "Desktop" : s.app_name);
                    draw_text_w(hdc, title, content_x + 34, cur_y + 8, 280, 20, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    int64_t dur_s = (s.end_time_ms > s.start_time_ms) ? ((s.end_time_ms - s.start_time_ms) / 1000) : 0;
                    wchar_t meta[256];
                    std::swprintf(
                        meta, 256,
                        L"%ux%u · %u FPS · %ls · %ls · %lld 秒 · %llu KB",
                        s.width, s.height, s.fps,
                        utf8_to_wide(to_string(s.codec)).c_str(),
                        display_mode_short_w(s.mode).c_str(),
                        static_cast<long long>(dur_s),
                        static_cast<unsigned long long>(s.total_bytes / 1024));
                    draw_text_w(hdc, meta, content_x + 34, cur_y + 28, content_w - 150, 18, RGB(134, 134, 139));

                    add_btn(content_x + content_w - 118, cur_y + 11, 44, 32, UiControlId::LibOpenSessionBase, s.id, L"▶", true);
                    add_btn(content_x + content_w - 66, cur_y + 11, 54, 32, UiControlId::LibQuickClipSessionBase, s.id, L"⚡30s");
                    cur_y += 62;
                }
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
                        cmeta, 256,
                        L"%lld 秒 · 会话 #%lld%ls",
                        static_cast<long long>(cdur_s),
                        static_cast<long long>(c.session_id),
                        c.exported_mp4_path.empty() ? L"" : L" · MP4");
                    draw_text_w(hdc, cmeta, content_x + 34, cur_y + 28, content_w - 280, 18, RGB(134, 134, 139));

                    int32_t bx = content_x + content_w - 228;
                    add_btn(bx, cur_y + 11, 38, 32, UiControlId::LibEditClipBase, c.id, L"✂"); bx += 44;
                    add_btn(bx, cur_y + 11, 38, 32, UiControlId::LibExportClipBase, c.id, L"📤", true); bx += 44;
                    add_btn(bx, cur_y + 11, 38, 32, UiControlId::LibShareClipBase, c.id, L"🔗"); bx += 44;
                    add_btn(bx, cur_y + 11, 38, 32, UiControlId::LibCopyClipBase, c.id, L"📋"); bx += 44;
                    add_btn(bx, cur_y + 11, 38, 32, UiControlId::LibDeleteClipBase, c.id, L"🗑", false, true);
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

                    add_btn(content_x + content_w - 94, cur_y + 9, 38, 32, UiControlId::LibCopyShotBase, s.id, L"📋");
                    add_btn(content_x + content_w - 50, cur_y + 9, 38, 32, UiControlId::LibDeleteShotBase, s.id, L"🗑", false, true);
                    cur_y += 58;
                }
            }
        }
    } else if (active_tab_ == MainViewTab::CaptureContent) {
        // =====================================================================
        // Capture Content: Alt+Tab Live Preview Picker + OBS Audio Meter Mixer
        // =====================================================================
        if (capture_sources_.empty()) {
            refresh_capture_sources();
        }

        int32_t bar_y = 84;
        int32_t mx = content_x;
        add_btn(mx, bar_y, 88, 32, UiControlId::CapModeMonitor, 0, L"🖥 屏幕", false, false,
                cfg.capture_target.type == CaptureTargetType::EntireMonitor || cfg.capture_target.type == CaptureTargetType::SpecificMonitor); mx += 94;
        add_btn(mx, bar_y, 84, 32, UiControlId::CapModeMultiMonitor, 0, L"🗖 多屏", false, false,
                cfg.capture_target.type == CaptureTargetType::MultiMonitorCombined); mx += 90;
        add_btn(mx, bar_y, 108, 32, UiControlId::CapModeActiveFollow, 0, L"🪟 跟随活动", false, false,
                cfg.capture_target.type == CaptureTargetType::ActiveWindowFollow); mx += 114;
        add_btn(mx, bar_y, 98, 32, UiControlId::CapModeFullscreenGame, 0, L"🎮 全屏游戏", false, false,
                cfg.capture_target.type == CaptureTargetType::FullscreenGame); mx += 104;
        add_btn(mx, bar_y, 78, 32, UiControlId::CapModeRegion, 0, L"✂ 区域", false, false,
                cfg.capture_target.type == CaptureTargetType::ScreenRegion);
        add_btn(content_x + content_w - 40, bar_y, 40, 32, UiControlId::CapRefreshSources, 0, L"↻");

        // Alt+Tab Live Preview Card Grid (4 columns x up to 2 rows)
        int32_t grid_y = bar_y + 46;
        int32_t audio_h = 158;
        int32_t grid_h = std::max<int32_t>(240, height - grid_y - audio_h - 36);
        int32_t cols = 4;
        int32_t gap = 14;
        int32_t card_w = (content_w - gap * (cols - 1)) / cols;
        int32_t card_h = std::min<int32_t>((grid_h - gap) / 2, (card_w * 9) / 16 + 44);
        int32_t thumb_h = card_h - 40;

        size_t max_cards = std::min<size_t>(capture_sources_.size(), 8);
        for (size_t i = 0; i < max_cards; ++i) {
            const auto& src = capture_sources_[i];
            int32_t r = static_cast<int32_t>(i / cols);
            int32_t c = static_cast<int32_t>(i % cols);
            int32_t cx = content_x + c * (card_w + gap);
            int32_t cy = grid_y + r * (card_h + gap);

            bool selected = false;
            if (src.is_multi_monitor && cfg.capture_target.type == CaptureTargetType::MultiMonitorCombined) selected = true;
            else if (src.is_monitor && !src.is_multi_monitor &&
                     (cfg.capture_target.type == CaptureTargetType::EntireMonitor || cfg.capture_target.type == CaptureTargetType::SpecificMonitor) &&
                     cfg.capture_target.monitor_index == src.monitor_index) selected = true;
            else if (!src.is_monitor && cfg.capture_target.type == CaptureTargetType::SpecificWindow &&
                     cfg.capture_target.window_handle == src.hwnd) selected = true;

            bool hovered = (!dropdown_open_) && (hover_x_ >= cx && hover_x_ <= cx + card_w && hover_y_ >= cy && hover_y_ <= cy + card_h);
            COLORREF fill = selected ? RGB(20, 32, 52) : (hovered ? RGB(24, 24, 32) : RGB(18, 18, 24));
            COLORREF border = selected ? RGB(10, 132, 255) : (hovered ? RGB(58, 58, 76) : RGB(34, 34, 44));
            draw_round_box(hdc, cx, cy, card_w, card_h, 12, fill, border);

            // Render live bitmap thumbnail
            int32_t tx = cx + 6;
            int32_t ty = cy + 6;
            int32_t tw = card_w - 12;
            int32_t th = thumb_h - 6;
            draw_round_box(hdc, tx, ty, tw, th, 8, RGB(10, 10, 14), RGB(28, 28, 36));
            if (src.preview_bmp) {
                HDC bmpDC = CreateCompatibleDC(hdc);
                HGDIOBJ oldB = SelectObject(bmpDC, static_cast<HBITMAP>(src.preview_bmp));
                SetStretchBltMode(hdc, HALFTONE);
                StretchBlt(hdc, tx + 1, ty + 1, tw - 2, th - 2, bmpDC, 0, 0, src.bmp_w, src.bmp_h, SRCCOPY);
                SelectObject(bmpDC, oldB);
                DeleteDC(bmpDC);
            }

            if (selected) {
                draw_round_box(hdc, cx + card_w - 28, cy + 10, 20, 20, 10, RGB(10, 132, 255), RGB(10, 132, 255));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"✓", cx + card_w - 28, cy + 10, 20, 20, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            SelectObject(hdc, fontSub);
            draw_text_w(hdc, src.title, cx + 10, cy + thumb_h + 2, card_w - 20, 18, RGB(245, 245, 247));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(src.exe_name), cx + 10, cy + thumb_h + 20, card_w - 20, 16, RGB(134, 134, 139));

            // Register invisible hit zone as clickable card trigger
            add_btn(cx, cy, card_w, card_h, UiControlId::CapSelectSourceBase, static_cast<int64_t>(i), L"");
        }

        // Bottom OBS-Style Audio Preview & Mixer Cards (Desktop Audio + Microphone)
        int32_t aud_y = height - audio_h - 18;
        int32_t aud_gap = 18;
        int32_t aud_w = (content_w - aud_gap) / 2;

        auto draw_obs_audio_card = [&](int32_t ax, const std::wstring& title, bool enabled, float volume,
                                       float peak, float peak_hold, UiControlId mute_id, bool is_desktop,
                                       ScreenRect& out_slider_rc) {
            draw_round_box(hdc, ax, aud_y, aud_w, audio_h, 14, RGB(18, 18, 24), RGB(34, 34, 44));
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, title, ax + 18, aud_y + 14, 180, 24, RGB(245, 245, 247));

            if (is_desktop) {
                add_btn(ax + aud_w - 178, aud_y + 12, 82, 28, UiControlId::CapToggleGameAudioOnly, 0,
                        cfg.audio.game_audio_only ? L"🎮 仅游戏" : L"🖥 全部", false, false, cfg.audio.game_audio_only);
            }
            add_btn(ax + aud_w - 90, aud_y + 12, 36, 28, mute_id, 0, enabled ? L"🔊" : L"🔇", false, !enabled);

            wchar_t vbuf[32];
            std::swprintf(vbuf, 32, L"%d%%", static_cast<int>(std::lround(volume * 100.0f)));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, vbuf, ax + aud_w - 50, aud_y + 12, 38, 28, RGB(210, 210, 220), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // Segmented OBS VU Peak Meter Bar
            int32_t mx0 = ax + 18;
            int32_t my0 = aud_y + 54;
            int32_t mw0 = aud_w - 36;
            int32_t mh0 = 18;
            draw_round_box(hdc, mx0, my0, mw0, mh0, 6, RGB(10, 10, 14), RGB(32, 32, 42));

            constexpr int32_t kSegs = 28;
            int32_t seg_gap = 2;
            int32_t seg_w = std::max<int32_t>(4, (mw0 - 8 - seg_gap * (kSegs - 1)) / kSegs);
            int32_t lit_segs = enabled ? static_cast<int32_t>(std::lround(std::clamp(peak, 0.0f, 1.0f) * kSegs)) : 0;
            int32_t hold_seg = enabled ? static_cast<int32_t>(std::lround(std::clamp(peak_hold, 0.0f, 1.0f) * (kSegs - 1))) : -1;

            for (int32_t s = 0; s < kSegs; ++s) {
                int32_t sx = mx0 + 4 + s * (seg_w + seg_gap);
                double frac = static_cast<double>(s) / static_cast<double>(kSegs);
                COLORREF col_on = RGB(48, 209, 88);   // Green
                COLORREF col_off = RGB(20, 42, 26);
                if (frac >= 0.85) {
                    col_on = RGB(255, 69, 58);        // Red clip zone
                    col_off = RGB(48, 22, 22);
                } else if (frac >= 0.65) {
                    col_on = RGB(255, 214, 10);       // Yellow warn zone
                    col_off = RGB(48, 42, 18);
                }
                bool is_lit = (s < lit_segs) || (hold_seg >= 0 && s == hold_seg && peak_hold > 0.02f);
                fill_solid_rect(hdc, sx, my0 + 3, seg_w, mh0 - 6, is_lit ? col_on : col_off);
            }

            // dB Scale Markers
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, L"-60", mx0, my0 + 21, 36, 16, RGB(100, 100, 110));
            draw_text_w(hdc, L"-20", mx0 + mw0 / 2 - 18, my0 + 21, 36, 16, RGB(100, 100, 110), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            draw_text_w(hdc, L"-9", mx0 + (mw0 * 78) / 100 - 12, my0 + 21, 24, 16, RGB(180, 150, 50), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            draw_text_w(hdc, L"0 dB", mx0 + mw0 - 36, my0 + 21, 36, 16, RGB(200, 90, 80), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // Draggable Volume Slider (0%..200%)
            int32_t sx0 = ax + 18;
            int32_t sy0 = aud_y + 114;
            int32_t sw0 = aud_w - 36;
            out_slider_rc = ScreenRect{sx0, sy0 - 6, sw0, 22};

            draw_round_box(hdc, sx0, sy0, sw0, 8, 8, RGB(32, 32, 42), RGB(44, 44, 56));
            double vratio = std::clamp(static_cast<double>(volume) / 2.0, 0.0, 1.0);
            int32_t vfill = static_cast<int32_t>(sw0 * vratio);
            if (vfill > 4) {
                draw_round_box(hdc, sx0, sy0, vfill, 8, 8, enabled ? RGB(10, 132, 255) : RGB(80, 80, 92), RGB(10, 132, 255));
            }
            int32_t knob_x = std::clamp<int32_t>(sx0 + vfill - 8, sx0, sx0 + sw0 - 16);
            draw_round_box(hdc, knob_x, sy0 - 4, 16, 16, 16, RGB(245, 245, 247), RGB(180, 180, 190));
        };

        draw_obs_audio_card(content_x, L"🔊 桌面 / 游戏音频", cfg.audio.system_output.enabled,
                            cfg.audio.system_output.volume, sys_audio_peak_, sys_audio_peak_hold_,
                            UiControlId::CapToggleSystemMute, true, sys_slider_rect_);
        draw_obs_audio_card(content_x + aud_w + aud_gap, L"🎙 麦克风预览", cfg.audio.microphone_input.enabled,
                            cfg.audio.microphone_input.volume, mic_audio_peak_, mic_audio_peak_hold_,
                            UiControlId::CapToggleMicMute, false, mic_slider_rect_);

        // Render capture card selection buttons transparently (only hover/selection already drawn above, skip empty buttons in step 4)
    } else if (active_tab_ == MainViewTab::ClipEditor) {
        auto snap = timeline_.get_snapshot();

        int32_t stage_x = content_x;
        int32_t stage_y = 84;
        int32_t stage_w = content_w;
        int32_t stage_h = height - 246;
        draw_round_box(hdc, stage_x, stage_y, stage_w, stage_h, 16, RGB(15, 15, 20), RGB(30, 30, 38));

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

        draw_round_box(hdc, stage_x + 20, stage_y + 20, 96, 28, 14, RGB(18, 18, 24), RGB(42, 42, 54));
        draw_white_projector_badge(hdc, stage_x + 25, stage_y + 24, 20);
        SelectObject(hdc, fontSub);
        draw_text_w(hdc, L"LIVE", stage_x + 50, stage_y + 20, 56, 28, RGB(245, 245, 247));

        if (timeline_zoom_ > 1.01) {
            wchar_t zbuf[32];
            std::swprintf(zbuf, 32, L"🔍 %.1fx", timeline_zoom_);
            draw_round_box(hdc, stage_x + stage_w - 102, stage_y + 20, 82, 28, 14, RGB(22, 34, 54), RGB(10, 132, 255));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, zbuf, stage_x + stage_w - 102, stage_y + 20, 82, 28, RGB(140, 200, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        wchar_t tc_buf[64];
        std::swprintf(tc_buf, 64, L"%ls  ·  %.1fx", format_mm_ss(snap.playhead_ms).c_str(), snap.playback_rate);
        draw_round_box(hdc, stage_x + stage_w - 134, stage_y + stage_h - 46, 114, 28, 14, RGB(18, 18, 24), RGB(42, 42, 54));
        SelectObject(hdc, fontBody);
        draw_text_w(hdc, tc_buf, stage_x + stage_w - 134, stage_y + stage_h - 46, 114, 28, RGB(212, 212, 216), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (share_modal_open_) {
            int32_t mw = 480, mh = 250;
            int32_t mx = stage_x + (stage_w - mw) / 2;
            int32_t my = stage_y + (stage_h - mh) / 2;
            draw_round_box(hdc, mx, my, mw, mh, 18, RGB(22, 22, 28), RGB(52, 52, 66));

            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"分享片段", mx + 24, my + 18, 160, 24, RGB(245, 245, 247));
            add_btn(mx + mw - 48, my + 16, 30, 30, UiControlId::EdCloseShareModal, 0, L"✕");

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

            add_btn(sx, my + 126, 108, 34, UiControlId::EdCopyLanUrl, 0, L"🔗 局域网", true);
            add_btn(sx + 116, my + 126, 108, 34, UiControlId::EdCopyCloudUrl, 0, L"☁ 云端");
            add_btn(sx, my + 170, 90, 32, UiControlId::EdRevokeShare, 0, L"🗑 撤销", false, true);
        }

        // Steam-Style Zoomable Timeline + Draggable Yellow Clip Trim Bar
        int32_t tl_y = stage_y + stage_h + 20;
        timeline_scrub_rect_ = ScreenRect{content_x, tl_y, content_w, 50};
        draw_round_box(hdc, timeline_scrub_rect_.x, timeline_scrub_rect_.y, timeline_scrub_rect_.width, timeline_scrub_rect_.height, 14, RGB(18, 18, 24), RGB(34, 34, 44));
        draw_round_box(hdc, timeline_scrub_rect_.x + 8, timeline_scrub_rect_.y + 17, timeline_scrub_rect_.width - 16, 16, 8, RGB(26, 42, 74), RGB(36, 58, 102));

        int64_t vis_min = 0, vis_max = 0, tot_min = 0, tot_max = 0;
        get_visible_timeline_bounds(vis_min, vis_max, tot_min, tot_max);
        int64_t vis_span = std::max<int64_t>(1, vis_max - vis_min);

        int64_t cs = clip_editor_.draft_start_ms();
        int64_t ce = clip_editor_.draft_end_ms();
        if (ce > cs && ce >= vis_min && cs <= vis_max) {
            int32_t x1 = std::clamp<int32_t>(x_from_time(cs), timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 12);
            int32_t x2 = std::clamp<int32_t>(x_from_time(ce), timeline_scrub_rect_.x + 12, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 4);
            if (x2 > x1 + 6) {
                draw_round_box(hdc, x1, timeline_scrub_rect_.y + 6, x2 - x1, timeline_scrub_rect_.height - 12, 8, RGB(112, 84, 14), RGB(255, 214, 10));
                draw_round_box(hdc, x1 - 3, timeline_scrub_rect_.y + 4, 8, timeline_scrub_rect_.height - 8, 4, RGB(255, 214, 10), RGB(255, 232, 102));
                draw_round_box(hdc, x2 - 5, timeline_scrub_rect_.y + 4, 8, timeline_scrub_rect_.height - 8, 4, RGB(255, 214, 10), RGB(255, 232, 102));
                if (x2 - x1 > 64) {
                    wchar_t dbuf[32];
                    std::swprintf(dbuf, 32, L"%.1fs", static_cast<double>(ce - cs) / 1000.0);
                    SelectObject(hdc, fontBody);
                    draw_text_w(hdc, dbuf, x1 + 6, timeline_scrub_rect_.y + 6, x2 - x1 - 12, timeline_scrub_rect_.height - 12,
                                RGB(255, 240, 160), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
            }
        }

        for (const auto& m : snap.markers) {
            if (m.timestamp_ms < vis_min || m.timestamp_ms > vis_max) continue;
            int32_t mx = x_from_time(m.timestamp_ms);
            if (mx >= timeline_scrub_rect_.x + 6 && mx <= timeline_scrub_rect_.x + timeline_scrub_rect_.width - 6) {
                COLORREF mc = (m.type == MarkerType::AppSdkEvent) ? RGB(255, 159, 10) : RGB(10, 132, 255);
                draw_round_box(hdc, mx - 3, timeline_scrub_rect_.y + 10, 6, timeline_scrub_rect_.height - 20, 4, mc, mc);
            }
        }

        if (snap.playhead_ms >= vis_min && snap.playhead_ms <= vis_max) {
            int32_t px = std::clamp<int32_t>(x_from_time(snap.playhead_ms), timeline_scrub_rect_.x + 4, timeline_scrub_rect_.x + timeline_scrub_rect_.width - 6);
            draw_round_box(hdc, px - 1, timeline_scrub_rect_.y + 2, 3, timeline_scrub_rect_.height - 4, 2, RGB(255, 69, 58), RGB(255, 69, 58));
        }

        if (hover_x_ >= timeline_scrub_rect_.x && hover_x_ <= timeline_scrub_rect_.x + timeline_scrub_rect_.width &&
            hover_y_ >= timeline_scrub_rect_.y && hover_y_ <= timeline_scrub_rect_.y + timeline_scrub_rect_.height) {
            double h_ratio = static_cast<double>(hover_x_ - timeline_scrub_rect_.x) / static_cast<double>(std::max<int32_t>(1, timeline_scrub_rect_.width));
            int64_t h_ms = vis_min + static_cast<int64_t>(h_ratio * static_cast<double>(vis_span));
            int32_t tip_x = std::clamp<int32_t>(hover_x_ - 36, content_x, width - 100);
            draw_round_box(hdc, tip_x, timeline_scrub_rect_.y - 28, 72, 22, 10, RGB(28, 28, 36), RGB(48, 48, 60));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, format_mm_ss(h_ms), tip_x, timeline_scrub_rect_.y - 28, 72, 22, RGB(245, 245, 247), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        // Single Clean Icon-First Transport Row + Secondary Menu (⋯)
        int32_t row_y = tl_y + 68;
        int32_t total_row_w = 576;
        int32_t cx = content_x + (content_w - total_row_w) / 2;
        add_btn(cx, row_y, 40, 36, UiControlId::EdPrevEvent, 0, L"⏮"); cx += 46;
        add_btn(cx, row_y, 40, 36, UiControlId::EdRewind5s, 0, L"⏪"); cx += 46;
        add_btn(cx, row_y, 40, 36, UiControlId::EdStepBack, 0, L"◀"); cx += 46;
        add_btn(cx, row_y, 56, 36, UiControlId::EdPlayPause, 0, snap.is_playing ? L"⏸" : L"▶", true); cx += 62;
        add_btn(cx, row_y, 40, 36, UiControlId::EdStepForward, 0, L"▶▏"); cx += 46;
        add_btn(cx, row_y, 40, 36, UiControlId::EdFastForward5s, 0, L"⏩"); cx += 46;
        add_btn(cx, row_y, 40, 36, UiControlId::EdNextEvent, 0, L"⏭"); cx += 52;

        wchar_t spd_lbl[32];
        std::swprintf(spd_lbl, 32, L"%.1fx", snap.playback_rate);
        add_btn(cx, row_y, 72, 36, UiControlId::EdSpeedDropdown, 0, spd_lbl, false, false, false, false, true); cx += 82;
        add_btn(cx, row_y, 82, 36, UiControlId::EdSaveClipInstant, 0, L"✓ 保存", true); cx += 90;
        add_btn(cx, row_y, 42, 36, UiControlId::EdMoreMenu, 0, L"⋯");
    } else {
        // =====================================================================
        // Apple System Settings (Clean Categories + Updates + No Cache Cap)
        // =====================================================================
        int32_t sub_y = 84;
        int32_t sx = content_x;
        add_btn(sx, sub_y, 114, 34, UiControlId::SetSubGeneralStorage, 0, L"常规与存储", false, false, settings_sub_tab_ == SettingsSubTab::GeneralStorage); sx += 122;
        add_btn(sx, sub_y, 114, 34, UiControlId::SetSubVideoCapture, 0, L"视频与画质", false, false, settings_sub_tab_ == SettingsSubTab::VideoCapture); sx += 122;
        add_btn(sx, sub_y, 84, 34, UiControlId::SetSubAudio, 0, L"音频", false, false, settings_sub_tab_ == SettingsSubTab::Audio); sx += 92;
        add_btn(sx, sub_y, 122, 34, UiControlId::SetSubOverlay, 0, L"悬浮窗与提示", false, false, settings_sub_tab_ == SettingsSubTab::Overlay); sx += 130;
        add_btn(sx, sub_y, 96, 34, UiControlId::SetSubShortcuts, 0, L"快捷键", false, false, settings_sub_tab_ == SettingsSubTab::Shortcuts); sx += 104;
        add_btn(sx, sub_y, 122, 34, UiControlId::SetSubAppProfiles, 0, L"应用独立规则", false, false, settings_sub_tab_ == SettingsSubTab::AppProfiles);

        add_btn(content_x + content_w - 88, sub_y, 88, 34, UiControlId::SetResetDefaults, 0, L"↻ 重置", false, true);

        int32_t panel_y = 132;
        int32_t panel_h = height - panel_y - 24;
        int32_t row_h = 48;

        auto draw_row_toggle = [&](int32_t x, int32_t y, int32_t w, const std::wstring& label, UiControlId id, bool on, bool divider = true) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, label, x + 22, y, w - 110, row_h, RGB(245, 245, 247));
            add_btn(x + w - 68, y + 12, 46, 24, id, 0, L"", false, false, on, true);
            if (divider) fill_solid_rect(hdc, x + 22, y + row_h - 1, w - 44, 1, RGB(28, 28, 36));
        };

        auto draw_row_dropdown = [&](int32_t x, int32_t y, int32_t w, const std::wstring& label, UiControlId id, const std::wstring& val_text, bool divider = true) {
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, label, x + 22, y, w - 260, row_h, RGB(245, 245, 247));
            add_btn(x + w - 222, y + 8, 200, 32, id, 0, val_text, false, false, false, false, true);
            if (divider) fill_solid_rect(hdc, x + 22, y + row_h - 1, w - 44, 1, RGB(28, 28, 36));
        };

        if (settings_sub_tab_ == SettingsSubTab::GeneralStorage) {
            int32_t card1_h = row_h * 4;
            draw_round_box(hdc, content_x, panel_y, content_w, card1_h, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            int32_t ry = panel_y;
            draw_row_dropdown(content_x, ry, content_w, L"默认录制模式", UiControlId::SetDropRecordingMode, display_mode_w(cfg.recording_mode)); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"后台循环缓存时长", UiControlId::SetDropBufferDuration, std::to_wstring(cfg.buffer_duration_sec / 60) + L" 分钟"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"低磁盘空间提醒阈值", UiControlId::SetDropLowDiskThreshold, std::to_wstring(cfg.low_disk_space_threshold_bytes / (1024ULL * 1024 * 1024)) + L" GB"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"截图保存格式", UiControlId::SetDropScreenshotFormat, cfg.screenshot_format == ImageFormat::PNG ? L"PNG 无损" : L"JPEG 高画质", false);

            int32_t card2_y = panel_y + card1_h + 14;
            draw_round_box(hdc, content_x, card2_y, content_w, row_h * 2, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"录像与缓存目录", content_x + 22, card2_y, 160, row_h, RGB(245, 245, 247));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(cfg.media_library_dir), content_x + 186, card2_y, content_w - 320, row_h, RGB(150, 150, 160));
            add_btn(content_x + content_w - 122, card2_y + 8, 56, 32, UiControlId::SetBrowseMediaDir, 0, L"📂", true);
            add_btn(content_x + content_w - 60, card2_y + 8, 42, 32, UiControlId::SetOpenMediaDir, 0, L"↗");
            fill_solid_rect(hdc, content_x + 22, card2_y + row_h - 1, content_w - 44, 1, RGB(28, 28, 36));

            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"截图保存目录", content_x + 22, card2_y + row_h, 160, row_h, RGB(245, 245, 247));
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(cfg.screenshot_dir), content_x + 186, card2_y + row_h, content_w - 260, row_h, RGB(150, 150, 160));
            add_btn(content_x + content_w - 74, card2_y + row_h + 8, 56, 32, UiControlId::SetBrowseScreenshotDir, 0, L"📂", true);

            int32_t card3_y = card2_y + row_h * 2 + 14;
            draw_round_box(hdc, content_x, card3_y, content_w, row_h * 3, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            draw_row_toggle(content_x, card3_y, content_w, L"开机自动启动并静默常驻托盘", UiControlId::SetToggleAutostart, cfg.start_with_windows);
            draw_row_toggle(content_x, card3_y + row_h, content_w, L"关闭主窗口时最小化到系统托盘", UiControlId::SetToggleMinimizeToTray, cfg.minimize_to_tray_on_close);
            draw_row_toggle(content_x, card3_y + row_h * 2, content_w, L"锁屏或屏保时自动暂停录制", UiControlId::SetTogglePauseOnLock, cfg.pause_on_lock_screen, false);

            // Software Update Card (检测更新 & 下载更新)
            int32_t card4_y = card3_y + row_h * 3 + 14;
            draw_round_box(hdc, content_x, card4_y, content_w, 54, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            SelectObject(hdc, fontSub);
            draw_text_w(hdc, L"软件更新", content_x + 22, card4_y, 120, 54, RGB(245, 245, 247));
            std::string upd_str;
            {
                std::lock_guard<std::mutex> lock(update_mutex_);
                upd_str = update_status_text_;
            }
            SelectObject(hdc, fontBody);
            draw_text_w(hdc, utf8_to_wide(upd_str), content_x + 148, card4_y, content_w - 380, 54, RGB(150, 150, 160));
            add_btn(content_x + content_w - 216, card4_y + 11, 96, 32, UiControlId::SetCheckUpdates, 0, L"检测更新");
            add_btn(content_x + content_w - 112, card4_y + 11, 96, 32, UiControlId::SetDownloadUpdate, 0, L"下载更新", true);
        } else if (settings_sub_tab_ == SettingsSubTab::VideoCapture) {
            int32_t col_gap = 20;
            int32_t col_w = (content_w - col_gap) / 2;
            draw_round_box(hdc, content_x, panel_y, col_w, row_h * 6, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            draw_round_box(hdc, content_x + col_w + col_gap, panel_y, col_w, row_h * 3, 14, RGB(18, 18, 23), RGB(32, 32, 40));

            int32_t y1 = panel_y;
            draw_row_dropdown(content_x, y1, col_w, L"捕获目标", UiControlId::SetDropCaptureTarget, display_target_w(cfg.capture_target.type)); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"输出分辨率", UiControlId::SetDropResolution, display_res_w(cfg.resolution)); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"目标帧率", UiControlId::SetDropFrameRate, std::to_wstring(static_cast<uint32_t>(cfg.frame_rate)) + L" FPS"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"视频编码器", UiControlId::SetDropVideoCodec, utf8_to_wide(to_string(cfg.video_codec))); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"GPU 硬件后端", UiControlId::SetDropEncoderBackend, display_backend_w(cfg.encoder_backend)); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"画质与目标码率", UiControlId::SetDropQualityBitrate, display_quality_w(cfg.quality, cfg.video_bitrate_kbps), false);

            int32_t col2_x = content_x + col_w + col_gap;
            int32_t y2 = panel_y;
            draw_row_toggle(col2_x, y2, col_w, L"HDR10 高动态范围捕获", UiControlId::SetToggleHdr, cfg.hdr_enabled); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"录制时显示鼠标指针", UiControlId::SetToggleCursor, cfg.capture_cursor); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"硬件不可用时允许 CPU 回退", UiControlId::SetToggleSoftwareFallback, cfg.allow_software_fallback, false);
        } else if (settings_sub_tab_ == SettingsSubTab::Audio) {
            int32_t col_gap = 20;
            int32_t col_w = (content_w - col_gap) / 2;
            draw_round_box(hdc, content_x, panel_y, col_w, row_h * 5, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            draw_round_box(hdc, content_x + col_w + col_gap, panel_y, col_w, row_h * 4, 14, RGB(18, 18, 23), RGB(32, 32, 40));

            int32_t y1 = panel_y;
            draw_row_toggle(content_x, y1, col_w, L"录制系统声音", UiControlId::SetToggleSystemAudio, cfg.audio.system_output.enabled); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"系统音范围", UiControlId::SetDropGameAudioOnly, cfg.audio.game_audio_only ? L"仅录制游戏音频" : L"全部系统音频"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"系统音音量", UiControlId::SetDropSystemVolume, std::to_wstring(static_cast<int>(cfg.audio.system_output.volume * 100.0f + 0.5f)) + L"%"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"音频采样率", UiControlId::SetDropAudioSampleRate, cfg.audio.sample_rate_hz == 44100 ? L"44.1 kHz" : L"48 kHz"); y1 += row_h;
            draw_row_dropdown(content_x, y1, col_w, L"AAC 音频码率", UiControlId::SetDropAudioBitrate, std::to_wstring(cfg.audio.bitrate_kbps) + L" kbps", false);

            int32_t col2_x = content_x + col_w + col_gap;
            int32_t y2 = panel_y;
            draw_row_toggle(col2_x, y2, col_w, L"录制麦克风输入", UiControlId::SetToggleMicAudio, cfg.audio.microphone_input.enabled); y2 += row_h;
            draw_row_dropdown(col2_x, y2, col_w, L"麦克风增益音量", UiControlId::SetDropMicVolume, std::to_wstring(static_cast<int>(cfg.audio.microphone_input.volume * 100.0f + 0.5f)) + L"%"); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"麦克风强制单声道", UiControlId::SetToggleMicMono, cfg.audio.mic_force_mono); y2 += row_h;
            draw_row_toggle(col2_x, y2, col_w, L"麦克风自动增益控制", UiControlId::SetToggleMicAutoGain, cfg.audio.mic_auto_gain, false);
        } else if (settings_sub_tab_ == SettingsSubTab::Overlay) {
            draw_round_box(hdc, content_x, panel_y, content_w, row_h * 5, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            int32_t ry = panel_y;
            draw_row_dropdown(content_x, ry, content_w, L"背景暗化强度", UiControlId::SetDropBackdropDim, std::to_wstring(static_cast<int>(cfg.hud.backdrop_dim_opacity * 100.0f + 0.5f)) + L"%"); ry += row_h;
            draw_row_dropdown(content_x, ry, content_w, L"覆盖层面板不透明度", UiControlId::SetDropHudOpacity, std::to_wstring(static_cast<int>(cfg.hud.opacity * 100.0f + 0.5f)) + L"%"); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"录制时屏幕右上角显示 REC 状态标", UiControlId::SetToggleRecCornerBadge, cfg.hud.show_rec_corner_badge); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"快捷键触发后显示轻提示通知", UiControlId::SetToggleHotkeyNotif, cfg.show_hotkey_notifications); ry += row_h;
            draw_row_toggle(content_x, ry, content_w, L"从录制视频画面中排除悬浮面板自身", UiControlId::SetToggleExcludeCapture, cfg.hud.exclude_from_capture, false);
        } else if (settings_sub_tab_ == SettingsSubTab::Shortcuts) {
            int32_t list_h = row_h * 7;
            draw_round_box(hdc, content_x, panel_y, content_w, list_h, 14, RGB(18, 18, 23), RGB(32, 32, 40));
            const HotkeyAction actions[7] = {
                HotkeyAction::ToggleManualRecording,
                HotkeyAction::AddTimelineMarker,
                HotkeyAction::SaveLast30Seconds,
                HotkeyAction::SaveLast5Minutes,
                HotkeyAction::ToggleFloatingHud,
                HotkeyAction::TogglePauseResume,
                HotkeyAction::TakeScreenshot
            };
            int32_t ry = panel_y;
            for (int i = 0; i < 7; ++i) {
                HotkeyAction act = actions[i];
                SelectObject(hdc, fontSub);
                draw_text_w(hdc, display_hotkey_action_w(act), content_x + 22, ry, content_w - 340, row_h, RGB(245, 245, 247));

                bool is_capturing = capturing_hotkey_.has_value() && (*capturing_hotkey_ == act);
                std::wstring combo_txt = L"未设置";
                auto it = cfg.hotkeys.find(act);
                if (it != cfg.hotkeys.end() && !it->second.empty()) {
                    combo_txt = utf8_to_wide(it->second.front().to_display_string());
                }
                if (is_capturing) {
                    combo_txt = L"请按下新组合键...";
                }

                draw_round_box(hdc, content_x + content_w - 296, ry + 8, 190, 32, 10,
                               is_capturing ? RGB(20, 48, 86) : RGB(24, 24, 32),
                               is_capturing ? RGB(10, 132, 255) : RGB(44, 44, 56));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, combo_txt, content_x + content_w - 296, ry + 8, 190, 32,
                            is_capturing ? RGB(100, 185, 255) : RGB(230, 230, 236), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

                add_btn(content_x + content_w - 94, ry + 8, 72, 32, UiControlId::SetRebindHotkeyBase,
                        static_cast<int64_t>(act), is_capturing ? L"..." : L"⌨ 修改", is_capturing);

                if (i < 6) fill_solid_rect(hdc, content_x + 22, ry + row_h - 1, content_w - 44, 1, RGB(28, 28, 36));
                ry += row_h;
            }

            int32_t bot_y = panel_y + list_h + 14;
            auto conflicts = config_mgr_.detect_hotkey_conflicts();
            if (!conflicts.empty()) {
                draw_round_box(hdc, content_x, bot_y, content_w - 150, 38, 10, RGB(58, 20, 22), RGB(255, 69, 58));
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"检测到快捷键冲突：" + utf8_to_wide(conflicts.front().combo.to_display_string()),
                            content_x + 16, bot_y, content_w - 180, 38, RGB(255, 120, 114));
            }
            add_btn(content_x + content_w - 130, bot_y + 1, 130, 36, UiControlId::SetRestoreDefaultHotkeys, 0, L"↻ 恢复默认");
        } else if (settings_sub_tab_ == SettingsSubTab::AppProfiles) {
            add_btn(content_x, panel_y, 152, 36, UiControlId::SetAddExeProfilePicker, 0, L"+ 选择应用", true);
            add_btn(content_x + 164, panel_y, 124, 36, UiControlId::SetAddSampleAppProfile, 0, L"+ 预设示例");

            int32_t list_y = panel_y + 50;
            int32_t avail_h = std::max<int32_t>(120, panel_h - 56);
            draw_round_box(hdc, content_x, list_y, content_w, avail_h, 14, RGB(18, 18, 23), RGB(32, 32, 40));

            if (cfg.app_profiles.empty()) {
                SelectObject(hdc, fontBody);
                draw_text_w(hdc, L"暂无应用独立规则", content_x, list_y, content_w, avail_h, RGB(100, 100, 108), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                int32_t ry = list_y;
                int64_t idx = 0;
                for (const auto& [key, prof] : cfg.app_profiles) {
                    if (ry + row_h > list_y + avail_h) break;
                    SelectObject(hdc, fontSub);
                    std::wstring app_lbl = utf8_to_wide(prof.display_name.empty() ? prof.exe_name : (prof.display_name + "  (" + prof.exe_name + ")"));
                    draw_text_w(hdc, app_lbl, content_x + 22, ry, content_w - 400, row_h, RGB(245, 245, 247));

                    SelectObject(hdc, fontBody);
                    wchar_t pmeta[64];
                    std::swprintf(pmeta, 64, L"%u FPS · %u Mbps", static_cast<uint32_t>(prof.fps), prof.custom_bitrate_kbps / 1000);
                    draw_text_w(hdc, pmeta, content_x + content_w - 386, ry, 130, row_h, RGB(134, 134, 139), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

                    add_btn(content_x + content_w - 242, ry + 8, 168, 32, UiControlId::SetCycleAppProfileModeBase, idx,
                            display_mode_short_w(prof.mode), false, false, false, false, true);
                    add_btn(content_x + content_w - 62, ry + 8, 40, 32, UiControlId::SetDeleteAppProfileBase, idx, L"🗑", false, true);

                    fill_solid_rect(hdc, content_x + 22, ry + row_h - 1, content_w - 44, 1, RGB(28, 28, 36));
                    ry += row_h;
                    ++idx;
                }
            }
        }
    }

    // =========================================================================
    // 4. Render Interactive Buttons, Dropdown Triggers & iOS Switches
    // =========================================================================
    SelectObject(hdc, fontSub);
    for (const auto& btn : buttons_) {
        if (btn.id == UiControlId::CapSelectSourceBase) continue;  // Visual card rendered above

        bool hovered = (!dropdown_open_) && (hover_x_ >= btn.x && hover_x_ <= btn.x + btn.w && hover_y_ >= btn.y && hover_y_ <= btn.y + btn.h);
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
        if (btn.is_dropdown) {
            draw_text_w(hdc, btn.label, btn.x + 12, btn.y, btn.w - 30, btn.h, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            draw_text_w(hdc, L"▾", btn.x + btn.w - 22, btn.y, 16, btn.h, RGB(160, 160, 170), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            draw_text_w(hdc, btn.label, btn.x, btn.y, btn.w, btn.h, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // =========================================================================
    // 5. Render Floating Apple-Style Popup Dropdown / Secondary Menu
    // =========================================================================
    if (dropdown_open_) {
        draw_round_box(hdc, dropdown_rect_.x, dropdown_rect_.y, dropdown_rect_.width, dropdown_rect_.height, 12, RGB(26, 26, 34), RGB(66, 66, 84));
        SelectObject(hdc, fontBody);
        for (const auto& opt : dropdown_options_) {
            bool opt_hover = (hover_x_ >= opt.x && hover_x_ <= opt.x + opt.w && hover_y_ >= opt.y && hover_y_ <= opt.y + opt.h);
            if (opt_hover) {
                draw_round_box(hdc, opt.x, opt.y, opt.w, opt.h, 8, RGB(10, 132, 255), RGB(10, 132, 255));
            }
            if (opt.selected) {
                draw_text_w(hdc, L"✓", opt.x + 6, opt.y, 18, opt.h, opt_hover ? RGB(255, 255, 255) : RGB(10, 132, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            draw_text_w(hdc, opt.label, opt.x + 26, opt.y, opt.w - 32, opt.h, RGB(245, 245, 247), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    XFORM id_xf{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    SetWorldTransform(hdc, &id_xf);
    SetGraphicsMode(hdc, GM_COMPATIBLE);

    DeleteObject(fontHero);
    DeleteObject(fontBrand);
    DeleteObject(fontSub);
    DeleteObject(fontBody);
#else
    (void)hdc_ptr;
    (void)phys_width;
    (void)phys_height;
#endif
}

void MainWindow::render() {
#ifdef _WIN32
    if (hwnd_ != 0 && visible_) {
        InvalidateRect(reinterpret_cast<HWND>(hwnd_), nullptr, FALSE);
    }
#endif
}

}  // namespace gamers_recorder
