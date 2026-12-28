# PurePlayer.dll

> **Sprache:** [English](README.md) | **Deutsch**

[![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D6.svg)](#)
[![Core](https://img.shields.io/badge/core-FASM%201.73.35%20x64-orange.svg)](#architektur--repository-struktur)
[![libmpv ABI](https://img.shields.io/badge/libmpv%20ABI-54%2F54%20(API%202.7)-brightgreen.svg)](#libmpv-2dll-drop-in-parität)
[![Exports](https://img.shields.io/badge/exports-210%2F210%20sauber-blue.svg)](#api-übersicht)
[![Dependencies](https://img.shields.io/badge/externe%20DLLs-0%20(nur%20Windows%20OS)-success.svg)](#zero-dependency-single-dll)
[![License](https://img.shields.io/badge/license-GPL--3.0--or--later-red.svg)](LICENSE)

**PurePlayer.dll** ist **eine einzige eigenständige 64-Bit-Windows-Multimedia-Engine-DLL** (~59,8 MB, **0 externe Nicht-Windows-DLL-Abhängigkeiten**, **exakt 210/210 saubere PE-Exporte**), entwickelt in **FASM 1.73.35 x64 Assembler** und C/C++.

Sie vereint **100 % offizielle `libmpv-2.dll` C-ABI-Export-Parität (`54/54` Exporte, API-Version `2.7`)** mit **nativen `pp_*`- / PureBasic- / C- / FASM-Bindings**, **Rubber Band v4.0 R3 („Finer“)** für Echtzeit-Time-Stretching & Pitch-Shifting, **FFmpeg 9.1 + `libdav1d` AV1 + Multi-HWDEC + Encoding (`--o=...`)**, **`libplacebo 7.360.1` 10-bit/HDR10/Dolby-Vision-GPU-Rendering**, **`libass 0.17.4`**, **LittleCMS2**, **`libarchive`/`libbluray`/`libdvdnav`**, **Lua 5.5.1 (mit Lua-5.1-Compat-Shim)**, **MuJS 1.3.9 (JavaScript)** und **Windows C-Plugins (`.dll`)** — alles statisch gelinkt in **eine einzige `.dll`-Datei**.

---

## Highlights

### Zero-Dependency Single DLL
- **1 eigenständige Datei**: `PurePlayer.dll` importiert **ausschließlich Standard-Windows-OS-DLLs** (`KERNEL32`, `USER32`, `GDI32`, `d3d11`, `OPENGL32`, `DWrite`, `WINMM`, `ole32`, `WS2_32`, UCRT usw.).
- **Dynamische GPU- & optionale Loader**: `vulkan-1.dll`, NVIDIA `nvcuda.dll`/`nvcuvid.dll` (`ffnvcodec`) und `mpr.dll` (SMB-Auth) werden zur Laufzeit dynamisch per `LoadLibraryW` geladen — keinerlei Pflicht-Abhängigkeiten.
- **Strikte Export-Tabellen-Hygiene**: `.drectve`-Exporte aus statischen `.a`-Archiven werden beim Linken entfernt, sodass die DLL **exakt 210/210 gewollte Symbole** exportiert (`0` Fremd-Symbole).

### `libmpv-2.dll` Drop-In-Parität
- **54 / 54 offizielle `libmpv`-Exporte**: `45/45 client.h` + `8/8 render.h` + `1/1 stream_cb.h` (`mpv_stream_cb_add_ro`).
- **Volle Render-API**: `d3d11` (`render_d3d11.h`), `opengl` (`render_gl.h`) und `sw` inkl. `MPV_RENDER_PARAM_ADVANCED_CONTROL`, `DEPTH`, `ICC_PROFILE`, `AMBIENT_LIGHT`, `BLOCK_FOR_TARGET_TIME` und `SKIP_RENDERING`.
- **Multi-Client- & Async-Architektur**: Unabhängige Child-Handles (`mpv_create_client` / `mpv_create_weak_client`), Background-Async-Worker-Thread (`*_async`, `mpv_abort_async_command`, `mpv_wait_async_requests`) und synchron blockierende Lifecycle-Hooks (`on_before_start_file`, `on_load`, `on_load_fail`, `on_preloaded`, `on_unload`, `on_after_end_file` mit sofortigem Abbruch).

### Video, 10-bit HDR10 / Dolby Vision & `libplacebo 7.360.1`
- **Multi-Backend-GPU-Renderer**: Vulkan (dynamisch), Direct3D 11 und OpenGL über `libplacebo 7.360.1` + `shaderc` + `SPIRV-Cross` + `glslang`.
- **Native 10-bit-YUV/P010-GPU-Pipeline**: Zero-Copy-D3D11VA (`NV12`/`P010`) sowie nativer 10-bit-`YUV420P10LE`/`P010LE`-Textur-Upload direkt in `libplacebo`.
- **Pro-Frame HDR10, HLG & Dolby Vision**: Wertet `AV_FRAME_DATA_MASTERING_DISPLAY_METADATA`, `AV_FRAME_DATA_CONTENT_LIGHT_LEVEL` und `AV_FRAME_DATA_DOVI_METADATA` / RPU über statisches **`libdovi 3.3.2`** aus.
- **Profi-GPU-Optionen**: Persistenter Disk-Shader-/ICC-Cache (`pl_cache`), externe `.cube` 3D-LUTs (`lut=...`), benutzerdefinierte mpv-`.glsl`-Shader (`glsl-shaders`), HDR Contrast Recovery, Gamut-Mapping, Target Peak, EWA-Lanczos/Spline36/Catmull-Rom, echte `pl_queue`-Frame-Interpolation (`tscale`), Debanding, Dithering, `lcms2` ICC 3D-LUTs und GPU-Screenshot-Readback.
- **Multi-HWDEC & Display-Sync**: `D3D11VA`, `DXVA2`, `NVDEC/CUDA` (dynamisch), `Vulkan Video` (dynamisch) + `libdav1d` AV1 + NASM 3.02 AVX2/AVX-512 SIMD sowie `video-sync=display-resample` mit echter Windows-Monitor-Refresh-Rate (60/120/144/240 Hz).

### Audio, Rubber Band v4.0 R3 & Bitstreaming
- **Rubber Band v4.0 R3 („Finer“)**: Studio-Qualität für Echtzeit-Time-Stretching, Pitch-Shifting und Formant-Erhalt — sowohl in der Wiedergabe (`speed`, `pitch-semitones`, `af=rubberband=...`) als auch direkt auf Float32-PCM über die exportierten `pp_rb_*`- und `rubberband_*`-APIs nutzbar.
- **WASAPI Shared & Exclusive**: Event-driven WASAPI, Bit-Perfect WASAPI Exclusive Mode (`audio-exclusive=yes`) und HDMI/S/PDIF IEC-61937 Bitstreaming (`audio-spdif=ac3,eac3,dts,dts-hd,truehd`).

### Formate, Discs, Archive, Spezial-Protokolle & Encoding (`--o=...`)
- **Alle FFmpeg-9.1-Formate & -Codecs** + `libavfilter` (`vf`, `af`, `lavfi-complex`), externe Spuren (`audio-add`, `video-add`) und **Transcoding-/Encoding-Modus (`--o=...`, `ovc`, `oac`, `of`, `start`, `length`, `pp_encode_file`)**.
- **Direkte Archiv- & Disc-Wiedergabe**: `archive://` (`.zip`, `.rar`, `.7z`, `.tar`, `.cbz` via `libarchive 3.8.7`), `bd://`/`bluray://` (`libbluray 1.4.1`), `dvd://`/`dvdnav://` (`libdvdnav 7.0.0` + `libdvdread 7.0.1` + `libdvdcss 1.5.0` inkl. `discnav`-Menüsteuerung).
- **Spezial-Protokolle**: `edl://` (mpv-EDL-Segment-Stitching mit `%LEN%` & Trim), `mf://` (Bildsequenzen + `mf-fps`), `cdda://` (nativer Windows-IOCTL CD-Audio-Reader), `smb://` (Windows UNC/SMB), `mpv_stream_cb_add_ro` und optional `yt-dlp`.

### Untertitel, Pro-OSC, Stats-HUD, Live-Konsole & 3 Skript-Engines
- **`libass 0.17.4`**: Volles ASS/SSA-Rendering (FreeType + HarfBuzz + FriBidi + DirectWrite + eingebettete MKV-Fonts), SRT/VTT, PGS/VobSub-Bitmaps, **sekundäre Untertitel (`secondary-sid`)**, `sub-reload` und Raw-BGRA/BGR0-Overlays (`overlay-add` / `overlay-remove`).
- **Eingebaute UI-Overlays**: Pro-OSC (Kapitelmarken, Hover-Zeit-Tooltip, Audio-/Sub-/Fullscreen-Buttons), 3-Seiten-Stats-HUD (inkl. Seite 2 Live-Frame-Time-Sparkline-Graph) und interaktive In-Video-Konsole (`~` / `F12`).
- **Multi-Client JSON-IPC & Config**: Paralleler Named-Pipe-JSON-IPC-Server mit Live-Event-/Property-Push, `mpv.conf`, `input.conf` (`;`-Befehlsketten & `{section}`-Bindings), Auto-Profiles (`profile-cond`), `watch-later`-Resume und eingebautes `autoload`.
- **3 Skript-/Plugin-Laufzeitumgebungen**:
  - Statisches **Lua 5.5.1** mit vollständigem **Lua-5.1-Compat-Shim** (`unpack`, `loadstring`, `table.maxn`, `bit`/`bit32`, `setfenv`/`getfenv`) und voller `mp`, `mp.msg`, `mp.utils`, `mp.options`, `mp.assdraw`, `mp.input`-API.
  - Statisches **MuJS 1.3.9** JavaScript (`.js`-Skripte mit `mp.*`, `mp.msg`, `mp.utils`, Timern, Hooks).
  - Native **Windows C-Plugins** (`.dll` mit Export `int mpv_open_cplugin(mpv_handle*)`).

---

## Dokumentation & Kompilier-Anleitung

- **Detaillierte Anleitung zum Kompilieren**:
  - **[Kompilier-Anleitung (Deutsch)](docs/de/BUILD.md)** | **[Build Guide (English)](docs/BUILD.md)**
- **Deutsche Dokumentation**:
  - [Architektur & Übersicht](docs/de/README.md)
  - [Vollständige API-Referenz (210 Exporte)](docs/de/API-Referenz.md)
  - [Anwendungs- und Codebeispiele](docs/de/Anwendung-Beispiele.md)
- **English Documentation**:
  - [Architecture & Build Guide](docs/README.md)
  - [Complete API Reference (210 Exports)](docs/API-Reference.md)
  - [Usage & Code Examples](docs/Usage-Examples.md)

---

## Schnellstart: Kompilieren aus dem Quellcode

> Alle Voraussetzungen, MSYS2-Pakete, Pfade, Parameter und Fehlerbehebung findest du Schritt für Schritt in der **[detaillierten deutschen Kompilier-Anleitung (docs/de/BUILD.md)](docs/de/BUILD.md)** (bzw. **[English Build Guide](docs/BUILD.md)**).

### Option 1: Interaktiver All-in-One Setup- & Build-Assistent (`setup-and-build.ps1`)
Prüft alle benötigten Tools & Bibliotheken, lädt fehlende Komponenten **erst nach deiner `[J/n]`-Bestätigung bei jedem Schritt** geordnet in **einen gemeinsamen Ordner** (`tools\` + `deps\`) und kompiliert anschließend auf Wunsch direkt `PurePlayer.dll`:

```powershell
# Interaktiver Assistent (fragt zu Beginn nach Sprache: English / Deutsch):
powershell -ExecutionPolicy Bypass -File setup-and-build.ps1

# Direkt auf Deutsch in einen eigenständigen All-in-One-Sammelordner:
powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang de -WorkspaceDir D:\PurePlayer-AllInOne

# Nur unverbindliche Bestandsprüfung (keine Downloads oder Änderungen):
powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang de -CheckOnly
```

### Option 2: Direkte Build-Befehle (`build.ps1`)

```powershell
# Release-Build -> erzeugt build\PurePlayer.dll (~59,8 MB, 210 Exporte, 0 externe DLLs)
powershell -ExecutionPolicy Bypass -File build.ps1

# Build in ein eigenes Ausgabeverzeichnis (hält das Repository sauber)
powershell -ExecutionPolicy Bypass -File build.ps1 -OutDir D:\Out\PurePlayerBin

# Kompletter Clean-Rebuild inkl. FFmpeg 9.1, Rubber Band R3 und Lua 5.5.1
powershell -ExecutionPolicy Bypass -File build.ps1 -RebuildFFmpeg -RebuildRubberband -RebuildLua

# Debug-Build mit DWARF-Symbolen (für x64dbg / gdb)
powershell -ExecutionPolicy Bypass -File build.ps1 -DebugSymbols
```

---

## Schnellstart: Verwendung

### C / C++ (`libmpv`-kompatible API)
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
/* ... Event-Loop ... */
mpv_terminate_destroy(mpv);
```

### PureBasic 6.50 x64
```purebasic
XIncludeFile "include/PurePlayer.pbi"

If PurePlayer::Init("PurePlayer.dll")
  ctx = PurePlayer::Create()
  PurePlayer::SetHwnd(ctx, WindowID(0))
  PurePlayer::SetSpeed(ctx, 1.25)          ; RubberBand v4.0 R3 Finer (Tonhöhe bleibt!)
  PurePlayer::SetPitchSemitones(ctx, -2.0) ; -2 Halbtöne mit Formant-Erhalt
  PurePlayer::Load(ctx, "movie.mkv")
  ; ... Event-Loop ...
  PurePlayer::Destroy(ctx)
  PurePlayer::Free()
EndIf
```

---

## API-Übersicht

`PurePlayer.dll` exportiert **exakt 210 Funktionen** (`cdecl` / Windows x64 ABI, UTF-8-Strings):
- **54 offizielle `libmpv-2.dll`-Exporte**: `45 client.h` + `8 render.h` + `1 stream_cb.h`
- **120 native `pp_*`-Exporte**: Lebenszyklus, Wiedergabe, HR-Seek, Rubber Band R3, `libplacebo` GPU/HDR/LUT/Shader/Cache, Pro-OSC/Stats/Konsole, WASAPI Exclusive/SPDIF, IPC, `input.conf`, `libass` + `secondary-sid` + `overlay-add`, `audio-add`/`video-add`, `lavfi-complex`, `--o=` Encoding, Lua 5.5.1, MuJS 1.3.9 und Windows C-Plugins
- **36 Rubber Band v4.0 R3 DSP-Exporte**: `12 pp_rb_*` Interleaved-Float32-Helper + `24 rubberband_*` Standard-C-API-Funktionen

---

## Lizenzen & Drittanbieter-Hinweise

- **Kombinierte Projekt- & Binary-Lizenz**: **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** — vollständiger Lizenztext in [LICENSE](LICENSE).
- **Warum GPL-3.0-or-later?** `PurePlayer.dll` linkt statisch Bibliotheken unter `GPL-2.0-or-later` (Rubber Band Library, `libdvdnav`, `libdvdread`, `libdvdcss`), `GPL-3.0-or-later` (`lcms2_fast_float`), `LGPL-2.1-or-later` (FFmpeg 9.1, `libplacebo`, `libbluray`, `FriBidi`, `GLib`, `Graphite2`), `Apache-2.0` (`shaderc`, `SPIRV-Cross`, `SPIRV-Tools`, `OpenSSL`), `MIT` (`Lua 5.5.1`, `libdovi`, `HarfBuzz`, `Brotli`, `Expat`, `libxml2`, `lcms2`), `ISC` (`MuJS 1.3.9`, `libass`, mpv API-Header), `BSD-2/3-Clause` (`dav1d`, `libarchive`, `glslang`, `PCRE2`, `zstd`, `lz4`) sowie `Zlib`/`CC0`/`bzip2`. Unter GPLv3 sind all diese Lizenzen in einer einzigen statisch gelinkten DLL rechtlich sauber miteinander kombinierbar.
- **Vollständige Komponenten- & Lizenzliste**: Siehe [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) mit exakten Versionen, SPDX-Kennungen und Projekt-URLs aller eingebundenen Bibliotheken.
