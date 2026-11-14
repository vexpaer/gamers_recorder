# gamers_recorder (v0.1.0)

**Windows 全局即时回放与轻量剪辑软件 (Windows Native Global Instant Replay & Clip Studio)**

`gamers_recorder` 是一个常驻 Windows 系统托盘的原生 C++20 轻量级即时录屏与回放软件，完整复刻 Steam Game Recording 的核心功能体系，并扩展支持任意桌面界面、浏览器、窗口及多显示器录制。

---

## 核心特性 (Key Features)

1. **三种录制模式 (`RecordingMode`)**
   - **关闭录制 (`Off`)**：完全停止音视频采集，释放 GPU 与内存资源。
   - **后台循环录制 (`Background`)**：启动后自动在后台持续录制 2 秒关键帧分段，支持按**时长（默认 30 分钟）**与**磁盘空间（默认 10 GB）**双重限制自动循环覆盖最旧的未保护分段；已保存的 Clip 分段受引用计数保护绝不覆盖。
   - **手动录制 (`Manual`)**：通过全局快捷键随时启停、暂停/恢复，永久保存并具备低磁盘空间保护。

2. **全场景捕获与 GPU 零拷贝管线**
   - 自动根据目标切换 **Windows Graphics Capture (WGC)** 与 **DXGI Desktop Duplication**。
   - 支持整个显示器、指定显示器、多显示器组合、指定窗口、鼠标选定窗口、指定区域、当前活动窗口自动跟随、DirectX 全屏游戏。
   - 捕获纹理全程保留在 D3D11 GPU 显存中直接送入硬件编码器（**NVIDIA NVENC / AMD AMF / Intel oneVPL / Media Foundation HW**），默认禁止高负载 CPU 软件编码。
   - 支持 **720p / 1080p / 1440p / 4K / 原始分辨率**、**30 / 60 / 120 FPS**、**H.264 / HEVC / AV1** 及 **HDR10**。

3. **时间轴、事件标记与 Highlight Viewer**
   - **用户标记**：快捷键或右键时间轴打点，支持备注、重命名与删除。
   - **自动标记**：截图、录制启停、前台应用切换自动打点。
   - **游戏与应用 SDK (`gamers_recorder_sdk.h`)**：通过本地 Named Pipe (`\\.\pipe\gamers_recorder_events`) 接收游戏实时事件、图标、颜色、游戏状态与关卡元数据。
   - **Highlight Viewer**：一键跳转上/下一个高光事件，并直接从事件生成前后自定义时长的剪辑建议。

4. **半透明悬浮面板 (`Floating HUD`)**
   - 全局快捷键毫秒级唤起，支持**紧凑模式**与**展开时间轴模式**、圆角深色半透明、透明度调节、位置记忆与鼠标穿透。
   - 调用 `SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)` 自动从录制画面中排除自身，且不抢占全屏游戏焦点。

5. **非破坏性剪辑与智能 MP4 导出**
   - 保存 Clip 立即完成元数据落盘与分段引用保护，无需等待重编码。
   - 导出 MP4 时优先直接流式封装（Stream Copy）内部 2 秒分段，仅对精确裁切边界按需重编码。
   - 支持复制视频文件 (`CF_HDROP`)、文件路径、截图与分享链接到系统剪贴板。

6. **局域网传输与 48 小时临时分享链接**
   - 支持局域网设备发现、QR Code 扫码配对与手机浏览器临时下载页面。
   - 支持用户主动触发生成默认 48 小时过期的临时分享链接，支持提前撤销与下载权限控制。

---

## 默认全局快捷键 (Default Global Hotkeys)

| 操作 | 默认快捷键 |
|---|---|
| 开始 / 停止手动录制 | `Ctrl + F11` |
| 添加时间轴标记 | `Ctrl + F12` |
| 保存最近 30 秒 | `Ctrl + Shift + F11` |
| 保存最近 5 分钟 | `Ctrl + Shift + F12` |
| 唤起 / 隐藏悬浮面板 | `Ctrl + Shift + Space` |
| 暂停 / 恢复录制 | `Ctrl + Shift + F10` |
| 截图 | `Ctrl + Shift + S` |

---

## 构建与测试 (Build & Test)

### Windows x64 (MSVC / Visual Studio 2022)

```powershell
cmake -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure -V
```

### 打包安装程序 (Inno Setup)

```powershell
iscc installer\gamers_recorder.iss
```

生成的安装包位于 `dist\gamers_recorder-setup-0.1.0-x64.exe`，同时支持内置的轻量安装/卸载工具 `gamers_recorder_installer.exe`。
