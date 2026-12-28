# PurePlayer.dll

> **Language:** **English** | [Deutsch](README.de.md)

[![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D6.svg)](#)
[![Core](https://img.shields.io/badge/core-FASM%201.73.35%20x64-orange.svg)](#architecture)
[![libmpv ABI](https://img.shields.io/badge/libmpv%20ABI-54%2F54%20(API%202.7)-brightgreen.svg)](#libmpv-2dll-drop-in-parity)
[![Exports](https://img.shields.io/badge/exports-210%2F210%20clean-blue.svg)](#api-overview)
[![Dependencies](https://img.shields.io/badge/external%20DLLs-0%20(OS%20only)-success.svg)](#zero-dependency-single-dll)
[![License](https://img.shields.io/badge/license-GPL--3.0--or--later-red.svg)](LICENSE)

**PurePlayer.dll** is a **single, standalone 64-bit Windows multimedia engine DLL** (~59.8 MB, **zero external non-Windows DLL dependencies**, **exactly 210/210 clean PE exports**) written in **FASM 1.73.35 x64 Assembly** and C/C++.

It combines **100% official `libmpv-2.dll` C-ABI export parity (`54/54` exports, API version `2.7`)** with **native `pp_*` / PureBasic / C / FASM bindings**, **Rubber Band v4.0 R3 ("Finer")** real-time audio time-stretching & pitch-shifting, **FFmpeg 9.1 + `libdav1d` AV1 + Multi-HWDEC + Encoding (`--o=...`)**, **`libplacebo 7.360.1` 10-bit/HDR10/Dolby-Vision GPU rendering**, **`libass 0.17.4`**, **LittleCMS2**, **`libarchive`/`libbluray`/`libdvdnav`**, **Lua 5.5.1 (with Lua 5.1 compat shim)**, **MuJS 1.3.9 (JavaScript)**, and **Windows C-Plugins (`.dll`)** — all statically linked into **one single `.dll` file**.

---

## Key Highlights

### Zero-Dependency Single DLL
- **1 standalone file**: `PurePlayer.dll` imports **only standard Windows OS DLLs** (`KERNEL32`, `USER32`, `GDI32`, `d3d11`, `OPENGL32`, `DWrite`, `WINMM`, `ole32`, `WS2_32`, UCRT, etc.).
- **Dynamic GPU & optional loaders**: `vulkan-1.dll`, NVIDIA `nvcuda.dll`/`nvcuvid.dll` (`ffnvcodec`), and `mpr.dll` (SMB credentials) are loaded dynamically at runtime via `LoadLibraryW` — zero hard runtime dependencies.
- **Strict Export Table Hygiene**: Static archive `.drectve` exports are stripped during linking so the DLL exposes **exact 210/210 intended symbols** (`0` stray symbols from third-party `.a` archives).

### `libmpv-2.dll` Drop-In Parity
- **54 / 54 official `libmpv` exports**: `45/45 client.h` + `8/8 render.h` + `1/1 stream_cb.h` (`mpv_stream_cb_add_ro`).
- **Full Render API**: `d3d11` (`render_d3d11.h`), `opengl` (`render_gl.h`), and `sw` backends, including `MPV_RENDER_PARAM_ADVANCED_CONTROL`, `DEPTH`, `ICC_PROFILE`, `AMBIENT_LIGHT`, `BLOCK_FOR_TARGET_TIME`, and `SKIP_RENDERING`.
- **Multi-Client & Async Architecture**: Independent child handles (`mpv_create_client` / `mpv_create_weak_client`), background async worker thread (`*_async`, `mpv_abort_async_command`, `mpv_wait_async_requests`), synchronous blocking lifecycle hooks (`on_before_start_file`, `on_load`, `on_load_fail`, `on_preloaded`, `on_unload`, `on_after_end_file` with instant hook cancellation).

### Video, 10-bit HDR10 / Dolby Vision & `libplacebo 7.360.1`
- **Multi-backend GPU renderer**: Vulkan (dynamic), Direct3D 11, and OpenGL via `libplacebo 7.360.1` + `shaderc` + `SPIRV-Cross` + `glslang`.
- **Native 10-bit YUV/P010 GPU pipeline**: Zero-copy D3D11VA (`NV12`/`P010`) and native 10-bit `YUV420P10LE`/`P010LE` texture upload directly into `libplacebo`.
- **Per-frame HDR10, HLG & Dolby Vision**: Extracts `AV_FRAME_DATA_MASTERING_DISPLAY_METADATA`, `AV_FRAME_DATA_CONTENT_LIGHT_LEVEL`, and `AV_FRAME_DATA_DOVI_METADATA` / raw RPU via static **`libdovi 3.3.2`**.
- **Pro-grade GPU controls**: Persistent disk shader/ICC cache (`pl_cache`), external `.cube` 3D-LUTs (`lut=...`), custom mpv `.glsl` user shaders (`glsl-shaders`), HDR contrast recovery, gamut mapping, target peak, EWA-Lanczos/Spline36/Catmull-Rom scaling, real `pl_queue` frame interpolation (`tscale`), debanding, dithering, `lcms2` ICC 3D-LUTs, and GPU screenshot readback.
- **Multi-HWDEC & Display Sync**: `D3D11VA`, `DXVA2`, `NVDEC/CUDA` (dynamic), `Vulkan Video` (dynamic) + `libdav1d` AV1 + NASM 3.02 AVX2/AVX-512 SIMD, plus `video-sync=display-resample` querying real Windows monitor refresh rates (60/120/144/240 Hz).

### Audio, Rubber Band v4.0 R3 & Bitstreaming
- **Rubber Band v4.0 R3 ("Finer")**: Studio-grade real-time time-stretching, pitch-shifting, and formant preservation — usable both in playback (`speed`, `pitch-semitones`, `af=rubberband=...`) and directly on raw Float32 PCM via exported `pp_rb_*` and `rubberband_*` APIs.
- **WASAPI Shared & Exclusive**: Low-latency event-driven WASAPI output, bit-perfect WASAPI Exclusive mode (`audio-exclusive=yes`), and HDMI/S/PDIF IEC-61937 bitstreaming (`audio-spdif=ac3,eac3,dts,dts-hd,truehd`).

### Formats, Discs, Archives, Specialized Protocols & Encoding (`--o=...`)
- **All FFmpeg 9.1 formats & codecs** + `libavfilter` (`vf`, `af`, `lavfi-complex`), external tracks (`audio-add`, `video-add`), and **transcoding/encoding mode (`--o=...`, `ovc`, `oac`, `of`, `start`, `length`, `pp_encode_file`)**.
- **Direct archive & optical disc playback**: `archive://` (`.zip`, `.rar`, `.7z`, `.tar`, `.cbz` via `libarchive 3.8.7`), `bd://`/`bluray://` (`libbluray 1.4.1`), `dvd://`/`dvdnav://` (`libdvdnav 7.0.0` + `libdvdread 7.0.1` + `libdvdcss 1.5.0` with `discnav` menu control).
- **Specialized protocols**: `edl://` (mpv EDL segment stitching with `%LEN%` & trim), `mf://` (image sequences + `mf-fps`), `cdda://` (native Windows IOCTL CD-Audio reader), `smb://` (native Windows UNC/SMB), `mpv_stream_cb_add_ro`, and optional `yt-dlp` URL resolution.

### Subtitles, Pro-OSC, Stats HUD, Live Console & Multi-Language Scripting
- **`libass 0.17.4`**: Full ASS/SSA rendering (FreeType + HarfBuzz + FriBidi + DirectWrite + embedded MKV fonts), SRT/VTT, PGS/VobSub bitmaps, **secondary subtitles (`secondary-sid`)**, `sub-reload`, and raw BGRA/BGR0 overlays (`overlay-add` / `overlay-remove`).
- **Built-in UI overlays**: Pro-OSC (chapter ticks, hover time preview tooltip, Audio/Sub/Fullscreen buttons), 3-page Stats HUD (incl. Page 2 live frame-time sparkline graph), and interactive in-video console (`~` / `F12`).
- **Multi-Client JSON-IPC & Config**: Concurrent Named Pipe JSON-IPC server with live event/property push, `mpv.conf`, `input.conf` (`;` command chains & `{section}` bindings), Auto-Profiles (`profile-cond`), `watch-later` resume, and built-in `autoload`.
- **3 Scripting/Plugin Runtimes**:
  - Static **Lua 5.5.1** with comprehensive **Lua 5.1 compatibility shim** (`unpack`, `loadstring`, `table.maxn`, `bit`/`bit32`, `setfenv`/`getfenv`) and full `mp`, `mp.msg`, `mp.utils`, `mp.options`, `mp.assdraw`, `mp.input` APIs.
  - Static **MuJS 1.3.9** JavaScript engine (`.js` scripts with `mp.*`, `mp.msg`, `mp.utils`, timers, hooks).
  - Native **Windows C-Plugins** (`.dll` exporting `int mpv_open_cplugin(mpv_handle*)`).

---

## Architecture & Repository Layout

```text
PurePlayer/
├── README.md                    # English project overview, build guide, quickstart & licenses
├── README.de.md                 # German project overview (Deutsche Übersicht)
├── LICENSE                      # GNU General Public License v3.0 (GPL-3.0-or-later)
├── THIRD_PARTY_LICENSES.md      # Complete third-party license table & compliance notices
├── setup-and-build.ps1          # Interactive bilingual (EN/DE) all-in-one setup & build wizard
├── build.ps1                    # Automated Windows x64 build & zero-dependency audit script
├── src/
│   ├── pureplayer.asm           # FASM 1.73.35 x64 entry point (MS64 COFF)
│   ├── equates.inc              # Core structs, COM vtables & constants
│   ├── player_core.asm          # Worker thread, A/V sync, HR-seek, frame-step & pp_* core
│   ├── audio_wasapi.asm         # WASAPI Shared + RubberBand v4.0 R3 pipeline & pp_rb_*
│   ├── video_d3d11.asm          # Direct3D 11 fallback renderer & BMP screenshots
│   ├── shaders.inc              # Precompiled DXBC fallback shaders
│   ├── ff_decoder.asm / .c      # FFmpeg 9.1, libdav1d, Multi-HWDEC, 10-bit HDR/DoVi, vf/af/lavfi-complex
│   ├── placebo_renderer.h / .c  # libplacebo 7.360.1 (Vulkan/D3D11/OpenGL), pl_cache, .cube LUT, Pro-OSC, Stats, Console
│   ├── audio_ex.h / .c          # WASAPI Exclusive mode & HDMI IEC-61937 spdif bitstreaming
│   ├── stream_sources.h / .c    # mpv_stream_cb_add_ro, libarchive, libbluray, libdvdnav, edl://, mf://, cdda://, smb://
│   ├── sub_osd.h / .c           # libass 0.17.4, secondary-sid, PGS/VobSub, overlay-add & OSD
│   ├── icc_lut.c                # LittleCMS2 33x33x33 3D-LUT builder
│   ├── power_features.h / .c    # Multi-client JSON-IPC pipe, watch-later, input.conf, Auto-Profiles & autoload
│   ├── lua_engine.h / .c        # Static Lua 5.5.1 + Lua 5.1 compat shim
│   ├── js_engine.h / .c         # Static MuJS 1.3.9 JavaScript engine
│   ├── encoder_o.h / .c         # FFmpeg encoding/transcoding mode (--o=...)
│   ├── mpv_full.c               # 54/54 libmpv ABI, Multi-Client, Async worker, Hooks, C-Plugins & Render API
│   └── PurePlayer.def           # Exact 210-symbol export definition
├── include/
│   ├── PurePlayer.h             # C / C++ header (all 210 exports)
│   └── PurePlayer.pbi           # PureBasic 6.50 x64 module
└── docs/
    ├── BUILD.md                 # Detailed English step-by-step build guide
    ├── README.md                # Full English architecture & build guide
    ├── API-Reference.md         # Complete English API reference (210 exports)
    ├── Usage-Examples.md        # English code examples (PureBasic, C/C++, FASM, Lua, JS, C-Plugin)
    └── de/                      # Complete German documentation
        ├── BUILD.md             # Detailed German step-by-step build guide
        ├── README.md
        ├── API-Referenz.md
        └── Anwendung-Beispiele.md
```

---

## Documentation

- **Detailed Build Guide (Step-by-Step)**:
  - **[Build Guide (English)](docs/BUILD.md)** | **[Kompilier-Anleitung (Deutsch)](docs/de/BUILD.md)**
- **English Documentation**:
  - [Architecture & Build Guide](docs/README.md)
  - [Complete API Reference (210 Exports)](docs/API-Reference.md)
  - [Usage & Code Examples](docs/Usage-Examples.md)
- **German Documentation (Deutsch)**:
  - [Übersicht & Build-Anleitung](docs/de/README.md)
  - [Vollständige API-Referenz (210 Exporte)](docs/de/API-Referenz.md)
  - [Anwendungs- und Codebeispiele](docs/de/Anwendung-Beispiele.md)

---

## Building from Source (Windows x64)

> For full step-by-step instructions (MSYS2 UCRT64 setup, FASM/NASM/Lua/FFmpeg/RubberBand paths, build flags, verification & troubleshooting), see the **[Detailed Build Guide (docs/BUILD.md)](docs/BUILD.md)** (or **[Deutsch: docs/de/BUILD.md](docs/de/BUILD.md)**).

### Prerequisites
1. **MSYS2 UCRT64** (`C:\msys64\ucrt64`) with static libraries:
   ```bash
   pacman -S --needed \
     mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-make mingw-w64-ucrt-x86_64-pkgconf \
     mingw-w64-ucrt-x86_64-dav1d mingw-w64-ucrt-x86_64-libplacebo mingw-w64-ucrt-x86_64-shaderc \
     mingw-w64-ucrt-x86_64-spirv-cross mingw-w64-ucrt-x86_64-spirv-tools mingw-w64-ucrt-x86_64-glslang \
     mingw-w64-ucrt-x86_64-libdovi mingw-w64-ucrt-x86_64-libass mingw-w64-ucrt-x86_64-lcms2 \
     mingw-w64-ucrt-x86_64-libbluray mingw-w64-ucrt-x86_64-libdvdnav mingw-w64-ucrt-x86_64-libdvdread \
     mingw-w64-ucrt-x86_64-libdvdcss mingw-w64-ucrt-x86_64-libarchive mingw-w64-ucrt-x86_64-mujs \
     mingw-w64-ucrt-x86_64-ffnvcodec-headers mingw-w64-ucrt-x86_64-vulkan-headers
   ```
2. **FASM 1.73.35** (`D:\Assembler\fasmw17335\FASM.EXE`)
3. **NASM 3.02** (`D:\Assembler\nasm-3.02`)
4. **Upstream source directories** (not committed to this repo — clone/extract locally):
   - `FFmpeg/` (FFmpeg 9.1 source tree)
   - `rubberband/` (Rubber Band Library v4.0 source tree with `single/RubberBandSingle.cpp`)
   - `D:\Assembler\lua-5.5.1\src` (Lua 5.5.1 C sources)

### Option 1: Interactive All-in-One Setup & Build Wizard (`setup-and-build.ps1`)
Checks all required tools & libraries, downloads any missing components into **one unified folder** (`tools\` + `deps\`) **only after your `[Y/n]` confirmation at every step**, and compiles `PurePlayer.dll`:

```powershell
# Interactive wizard (prompts for language: English / Deutsch):
powershell -ExecutionPolicy Bypass -File setup-and-build.ps1

# Directly in English into a self-contained folder:
powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang en -WorkspaceDir D:\PurePlayer-AllInOne

# Read-only dependency audit (makes no changes):
powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang en -CheckOnly
```

### Option 2: Direct Build Commands (`build.ps1`)

```powershell
# Release build -> produces build\PurePlayer.dll (~59.8 MB, 210 exports, 0 external DLLs)
powershell -ExecutionPolicy Bypass -File build.ps1

# Build into a custom output directory (keeps repository clean)
powershell -ExecutionPolicy Bypass -File build.ps1 -OutDir D:\Out\PurePlayerBin

# Full clean rebuild including static FFmpeg 9.1, Rubber Band R3, and Lua 5.5.1
powershell -ExecutionPolicy Bypass -File build.ps1 -RebuildFFmpeg -RebuildRubberband -RebuildLua

# Debug build with DWARF symbols (for x64dbg / gdb)
powershell -ExecutionPolicy Bypass -File build.ps1 -DebugSymbols
```

---

## Quick Start

### C / C++ (`libmpv`-compatible API)
```c
#include "include/PurePlayer.h"

mpv_handle* mpv = mpv_create();
mpv_initialize(mpv);
mpv_set_property_string(mpv, "hwdec", "auto");
mpv_set_property_string(mpv, "video-sync", "display-resample");
mpv_set_property_string(mpv, "af", "rubberband=engine=finer:formant=preserved:channels=together");
mpv_set_property_string(mpv, "speed", "1.25");
mpv_set_property_string(mpv, "pitch-semitones", "-2.0");
mpv_command_string(mpv, "loadfile \"movie.mkv\"");
/* ... event loop ... */
mpv_terminate_destroy(mpv);
```

### PureBasic 6.50 x64
```purebasic
XIncludeFile "include/PurePlayer.pbi"

If PurePlayer::Init("PurePlayer.dll")
  ctx = PurePlayer::Create()
  PurePlayer::SetHwnd(ctx, WindowID(0))
  PurePlayer::SetSpeed(ctx, 1.25)          ; RubberBand v4.0 R3 Finer (pitch preserved)
  PurePlayer::SetPitchSemitones(ctx, -2.0) ; -2 semitones with formant preservation
  PurePlayer::Load(ctx, "movie.mkv")
  ; ... event loop ...
  PurePlayer::Destroy(ctx)
  PurePlayer::Free()
EndIf
```

---

## API Overview

`PurePlayer.dll` exports **exactly 210 functions** (`cdecl` / Windows x64 ABI, UTF-8 strings):
- **54 official `libmpv-2.dll` exports**: `45 client.h` + `8 render.h` + `1 stream_cb.h`
- **120 native `pp_*` exports**: lifecycle, playback, HR-seek, Rubber Band R3 controls, `libplacebo` GPU/HDR/LUT/shader/cache controls, Pro-OSC/Stats/Console, WASAPI Exclusive/SPDIF, IPC, `input.conf`, `libass` + `secondary-sid` + `overlay-add`, `audio-add`/`video-add`, `lavfi-complex`, `--o=` encoding, Lua 5.5.1, MuJS 1.3.9, and Windows C-Plugins
- **36 Rubber Band v4.0 R3 DSP exports**: `12 pp_rb_*` interleaved Float32 helpers + `24 rubberband_*` standard C-API functions

See [docs/API-Reference.md](docs/API-Reference.md) for the complete reference.

---

## Licensing & Third-Party Notices

- **Combined Project & Binary License**: **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** — full text in [LICENSE](LICENSE).
- **Why GPL-3.0-or-later?** Because `PurePlayer.dll` statically links components licensed under `GPL-2.0-or-later` (Rubber Band Library, `libdvdnav`, `libdvdread`, `libdvdcss`), `GPL-3.0-or-later` (`lcms2_fast_float`), `LGPL-2.1-or-later` (FFmpeg 9.1, `libplacebo`, `libbluray`, `FriBidi`, `GLib`, `Graphite2`), `Apache-2.0` (`shaderc`, `SPIRV-Cross`, `SPIRV-Tools`, `OpenSSL`), `MIT` (`Lua 5.5.1`, `libdovi`, `HarfBuzz`, `Brotli`, `Expat`, `libxml2`, `lcms2`), `ISC` (`MuJS 1.3.9`, `libass`, mpv API headers), `BSD-2/3-Clause` (`dav1d`, `libarchive`, `glslang`, `PCRE2`, `zstd`, `lz4`), and `Zlib`/`CC0`/`bzip2`. Under GPLv3, all of these licenses are mutually compatible in a single statically linked binary.
- **Full Component & Attribution List**: See [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) for every library's exact version, SPDX license identifier, and upstream URL.
