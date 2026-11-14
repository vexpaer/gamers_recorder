<div align="center">

# 📽️ Gamers Recorder

**Instant Replay & Clip Studio for Windows.**  
Always-on background recording. Zero performance overhead. Pure native C++20.

[![Release](https://img.shields.io/github/v/release/vexpaer/gamers_recorder?style=flat-square&color=0A84FF&label=release)](https://github.com/vexpaer/gamers_recorder/releases/latest)
[![CI](https://img.shields.io/github/actions/workflow/status/vexpaer/gamers_recorder/ci-release.yml?branch=main&style=flat-square&label=build)](https://github.com/vexpaer/gamers_recorder/actions)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-18181B?style=flat-square)](https://github.com/vexpaer/gamers_recorder/releases/latest)
[![License](https://img.shields.io/badge/license-MIT-18181B?style=flat-square)](LICENSE)

[**Download Installer**](https://github.com/vexpaer/gamers_recorder/releases/latest) · [**Portable ZIP**](https://github.com/vexpaer/gamers_recorder/releases/latest) · [**Game SDK**](include/gamers_recorder/sdk/gamers_recorder_sdk.h)

</div>

---

## Highlights

- **On-Demand & Ring Buffer** — Starts idle with zero background resource usage; toggle manual recording or opt into continuous 2-second keyframe-aligned ring buffering with dual time & disk quotas.
- **Hardware-First Pipeline** — Direct3D 11 zero-copy capture (`Windows.Graphics.Capture` + `DXGI Desktop Duplication`) paired with `NVENC`, `AMD AMF`, and `Intel oneVPL` (`H.264` / `HEVC` / `AV1` / `HDR10`).
- **Steam-Style Dimmed Overlay** — Summon a centered, translucent video & timeline overlay over a dimmed backdrop anywhere with `Ctrl + Shift + Space` (`WDA_EXCLUDEFROMCAPTURE`), plus a subtle corner `REC` indicator.
- **Lossless Instant Clips** — Mark highlights, scrub frame-by-frame, trim non-destructively, and export MP4 via direct stream copy in milliseconds.
- **QR & Ephemeral Sharing** — Built-in LAN HTTP server with instant QR pairing for mobile devices and revocable 48-hour share links.
- **Zero Bloat** — Single native executable (`< 2 MB`). No Electron, no Chromium, no admin privileges required.

---

## Shortcuts

| Action | Shortcut |
| :--- | :--- |
| **Start / Stop Manual Recording** | `Ctrl + F11` |
| **Add Timeline Marker** | `Ctrl + F12` |
| **Save Last 30 Seconds** | `Ctrl + Shift + F11` |
| **Save Last 5 Minutes** | `Ctrl + Shift + F12` |
| **Toggle Overlay** | `Ctrl + Shift + Space` |
| **Pause / Resume Recording** | `Ctrl + Shift + F10` |
| **Capture Screenshot** | `Ctrl + Shift + S` |

---

## Game Event SDK

Games and desktop apps can push real-time highlight markers to the timeline via the single-header C/C++ SDK ([`gamers_recorder_sdk.h`](include/gamers_recorder/sdk/gamers_recorder_sdk.h)):

```c
#include "gamers_recorder_sdk.h"

GamersRecorderEventDesc ev = {
    "Pentakill", "Ranked Match", "trophy", "#FFD60A", "InGame", "5v5", "Inferno", "{}"
};
gamers_recorder_emit_event(&ev);
```

---

## Install

Download [`gamers_recorder-setup-0.1.2-x64.exe`](https://github.com/vexpaer/gamers_recorder/releases/latest) or extract the portable archive [`gamers_recorder-0.1.2-win-x64.zip`](https://github.com/vexpaer/gamers_recorder/releases/latest).

### Build from Source

```powershell
cmake -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

---

## License

[MIT](LICENSE) © Gamers Recorder Contributors
