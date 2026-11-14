#include "gamers_recorder/app/recorder_orchestrator.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

int main(int argc, char* argv[]) {
    bool minimized = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--version" || arg == "-v") {
            std::cout << gamers_recorder::kAppName << " v" << gamers_recorder::kAppVersion
                      << " (Windows x64 Native Instant Replay & Clip Studio)\n";
            return 0;
        }
        if (arg == "--self-test") {
            auto temp_dir = std::filesystem::temp_directory_path() / "gamers_recorder_selftest";
            bool ok = gamers_recorder::RecorderOrchestrator::run_self_test(temp_dir);
            std::cout << (ok ? "[PASS] gamers_recorder self-test succeeded.\n"
                             : "[FAIL] gamers_recorder self-test failed.\n");
            return ok ? 0 : 1;
        }
        if (arg == "--minimized" || arg == "--tray") {
            minimized = true;
        }
    }

    std::filesystem::path app_dir = std::filesystem::current_path() / "gamers_recorder_data";
#ifdef _WIN32
    SetProcessDPIAware();

    // Single-instance guard: if already running in tray, bring existing window to front
    HANDLE single_instance_mutex = CreateMutexW(nullptr, TRUE, L"Local\\GamersRecorderSingleInstanceMutex");
    if (single_instance_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(L"GamersRecorderMainWindowClass", nullptr)) {
            ShowWindow(existing, SW_RESTORE);
            ShowWindow(existing, SW_SHOW);
            SetForegroundWindow(existing);
        }
        CloseHandle(single_instance_mutex);
        return 0;
    }

    if (const char* local_appdata = std::getenv("LOCALAPPDATA")) {
        if (local_appdata[0] != '\0') {
            app_dir = std::filesystem::path(local_appdata) / "gamers_recorder";
        }
    }
#endif

    gamers_recorder::RecorderOrchestrator orchestrator(app_dir);
    if (!orchestrator.initialize(minimized)) {
        std::cerr << "Failed to initialize gamers_recorder.\n";
#ifdef _WIN32
        MessageBoxW(
            nullptr,
            L"gamers_recorder 初始化失败，请检查本地磁盘空间或数据目录权限。",
            L"gamers_recorder",
            MB_OK | MB_ICONERROR);
        if (single_instance_mutex) CloseHandle(single_instance_mutex);
#endif
        return 1;
    }

#ifdef _WIN32
    MSG msg{};
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_HOTKEY && msg.hwnd == nullptr) {
            orchestrator.hotkeys().handle_hotkey_id(static_cast<int>(msg.wParam));
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
#endif

    orchestrator.shutdown();
#ifdef _WIN32
    if (single_instance_mutex) CloseHandle(single_instance_mutex);
#endif
    return 0;
}
