<div align="center">

# 📽️ Gamers Recorder

**Instant Replay & Clip Studio for Windows.**  
Always-on background recording. Zero performance overhead. Pure native C++20.

[![Release](https://img.shields.io/github/v/release/vexpaer/gamers_recorder?style=flat-square&color=0A84FF&label=release)](https://github.com/vexpaer/gamers_recorder/releases/latest)
[![CI](https://img.shields.io/github/actions/workflow/status/vexpaer/gamers_recorder/ci-release.yml?branch=main&style=flat-square&label=build)](https://github.com/vexpaer/gamers_recorder/actions)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-18181B?style=flat-square)](https://github.com/vexpaer/gamers_recorder/releases/latest)
[![License](https://img.shields.io/badge/license-MITNC--1.0-18181B?style=flat-square)](LICENSE)

[**Download Installer**](https://github.com/vexpaer/gamers_recorder/releases/latest) · [**Portable ZIP**](https://github.com/vexpaer/gamers_recorder/releases/latest) · [**Game SDK**](include/gamers_recorder/sdk/gamers_recorder_sdk.h)

</div>

---

## Highlights

- **Alt+Tab Visual Picker & OBS Audio Mixer** — Preview every monitor and live desktop window before capturing, paired with real-time WASAPI green/yellow/red peak VU meters and interactive gain sliders.
- **Steam-Authentic Overlay & Timeline** — Press `Ctrl + Shift + Space` for the dimmed full-screen video overlay (`WDA_EXCLUDEFROMCAPTURE`), zoom timelines with `Ctrl + Wheel`, drag the yellow clip bar or trim handles, and press `Space` to play/pause.
- **Hardware-First Pipeline** — Direct3D 11 zero-copy capture (`Windows.Graphics.Capture` + `DXGI Desktop Duplication`) with `NVENC`, `AMD AMF`, and `Intel oneVPL` (`H.264` / `HEVC` / `AV1` / `HDR10`).
- **One-Click Clips & QR Sharing** — Trim non-destructively, export lossless MP4 stream copies, and share over LAN QR or revocable 48-hour links.
- **Zero Bloat & Scalable UI** — Single native C++20 executable (`< 2 MB`) with `Ctrl + +/-` global UI scaling and built-in GitHub Releases updater.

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
| **Scale UI / Zoom Timeline** | `Ctrl + +/-` · `Ctrl + Wheel` |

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

Download [`gamers_recorder-setup-0.1.3-x64.exe`](https://github.com/vexpaer/gamers_recorder/releases/latest) or extract the portable archive [`gamers_recorder-0.1.3-win-x64.zip`](https://github.com/vexpaer/gamers_recorder/releases/latest).

### Build from Source

```powershell
cmake -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

---

## License

[MITNC-1.0](LICENSE) © Gamers Recorder Contributors
