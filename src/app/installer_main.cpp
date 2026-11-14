#include "gamers_recorder/core/types.hpp"
#include "gamers_recorder/ui/tray_controller.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#endif

namespace {

std::filesystem::path default_install_dir() {
#ifdef _WIN32
    char local_appdata[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local_appdata))) {
        return std::filesystem::path(local_appdata) / "Programs" / "gamers_recorder";
    }
#endif
    return std::filesystem::current_path() / "gamers_recorder_installed";
}

bool perform_install(const std::filesystem::path& target_dir, bool enable_autostart) {
    std::error_code ec;
    std::filesystem::create_directories(target_dir, ec);
    if (ec) return false;

    std::filesystem::path src_exe = std::filesystem::current_path() / "gamers_recorder.exe";
    std::filesystem::path dst_exe = target_dir / "gamers_recorder.exe";
    if (std::filesystem::exists(src_exe, ec)) {
        std::filesystem::copy_file(src_exe, dst_exe, std::filesystem::copy_options::overwrite_existing, ec);
    }

    std::filesystem::path src_inst = std::filesystem::current_path() / "gamers_recorder_installer.exe";
    std::filesystem::path dst_inst = target_dir / "gamers_recorder_installer.exe";
    if (std::filesystem::exists(src_inst, ec)) {
        std::filesystem::copy_file(src_inst, dst_inst, std::filesystem::copy_options::overwrite_existing, ec);
    }

#ifdef _WIN32
    // Register in HKCU Uninstall registry (no administrator privileges required per Section 2)
    HKEY hKey = nullptr;
    const char* uninst_key = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\gamers_recorder";
    if (RegCreateKeyExA(HKEY_CURRENT_USER, uninst_key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        std::string display_name = "gamers_recorder - Global Instant Replay";
        std::string version = gamers_recorder::kAppVersion;
        std::string publisher = "gamers_recorder Project";
        std::string uninst_cmd = "\"" + dst_inst.string() + "\" --uninstall";
        RegSetValueExA(hKey, "DisplayName", 0, REG_SZ, reinterpret_cast<const BYTE*>(display_name.c_str()), static_cast<DWORD>(display_name.size() + 1));
        RegSetValueExA(hKey, "DisplayVersion", 0, REG_SZ, reinterpret_cast<const BYTE*>(version.c_str()), static_cast<DWORD>(version.size() + 1));
        RegSetValueExA(hKey, "Publisher", 0, REG_SZ, reinterpret_cast<const BYTE*>(publisher.c_str()), static_cast<DWORD>(publisher.size() + 1));
        RegSetValueExA(hKey, "UninstallString", 0, REG_SZ, reinterpret_cast<const BYTE*>(uninst_cmd.c_str()), static_cast<DWORD>(uninst_cmd.size() + 1));
        RegCloseKey(hKey);
    }
#endif

    if (enable_autostart) {
        gamers_recorder::TrayController::set_windows_autostart(true, "\"" + dst_exe.string() + "\" --minimized");
    }

    std::ofstream manifest(target_dir / "install_manifest.txt", std::ios::trunc);
    manifest << "product=" << gamers_recorder::kAppName << "\n"
             << "version=" << gamers_recorder::kAppVersion << "\n"
             << "install_dir=" << target_dir.string() << "\n";
    return true;
}

bool perform_uninstall(const std::filesystem::path& target_dir) {
    gamers_recorder::TrayController::set_windows_autostart(false);
#ifdef _WIN32
    RegDeleteKeyA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\gamers_recorder");
#endif
    std::error_code ec;
    if (std::filesystem::exists(target_dir / "install_manifest.txt", ec)) {
        std::filesystem::remove_all(target_dir, ec);
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[]) {
    bool uninstall_mode = false;
    bool enable_autostart = true;
    bool cli_mode = false;
    std::filesystem::path target_dir = default_install_dir();

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--uninstall" || arg == "/uninstall") {
            uninstall_mode = true;
        } else if (arg == "--no-autostart") {
            enable_autostart = false;
            cli_mode = true;
        } else if (arg == "--target-dir" && i + 1 < argc) {
            target_dir = argv[++i];
            cli_mode = true;
        } else if (arg == "--version") {
            std::cout << "gamers_recorder Installer/Uninstaller v" << gamers_recorder::kAppVersion << "\n";
            return 0;
        }
    }

#ifdef _WIN32
    if (!cli_mode && !uninstall_mode) {
        int resp = MessageBoxW(
            nullptr,
            L"欢迎安装 gamers_recorder v0.1.0 (Windows 全局即时回放与轻量剪辑软件)！\n\n"
            L"• 将安装至当前用户目录 (%LOCALAPPDATA%\\Programs\\gamers_recorder)，无需管理员权限\n"
            L"• 自动配置开机启动与系统托盘常驻\n\n"
            L"是否立即安装并启动 gamers_recorder？",
            L"gamers_recorder 安装向导",
            MB_YESNO | MB_ICONQUESTION);
        if (resp != IDYES) {
            return 0;
        }
    }
#endif

    if (uninstall_mode) {
        bool ok = perform_uninstall(target_dir);
#ifdef _WIN32
        if (!cli_mode) {
            MessageBoxW(
                nullptr,
                ok ? L"已成功卸载 gamers_recorder 并移除开机自启项。" : L"卸载失败。",
                L"gamers_recorder 卸载程序",
                ok ? MB_OK | MB_ICONINFORMATION : MB_OK | MB_ICONERROR);
        }
#endif
        std::cout << (ok ? "Uninstalled gamers_recorder successfully.\n" : "Uninstall failed.\n");
        return ok ? 0 : 1;
    }

    bool ok = perform_install(target_dir, enable_autostart);
#ifdef _WIN32
    if (!cli_mode && ok) {
        std::filesystem::path installed_exe = target_dir / "gamers_recorder.exe";
        if (!std::filesystem::exists(installed_exe)) {
            installed_exe = std::filesystem::current_path() / "gamers_recorder.exe";
        }
        int launch = MessageBoxW(
            nullptr,
            L"gamers_recorder v0.1.0 安装成功！\n\n是否立即打开 gamers_recorder 主界面？",
            L"gamers_recorder 安装完成",
            MB_YESNO | MB_ICONINFORMATION);
        if (launch == IDYES && std::filesystem::exists(installed_exe)) {
            ShellExecuteA(nullptr, "open", installed_exe.string().c_str(), nullptr, target_dir.string().c_str(), SW_SHOWNORMAL);
        }
    }
#endif
    std::cout << (ok ? ("Installed gamers_recorder v" + std::string(gamers_recorder::kAppVersion) + " to " + target_dir.string() + "\n")
                     : "Installation failed.\n");
    return ok ? 0 : 1;
}
