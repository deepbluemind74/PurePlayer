# PurePlayer.dll – Übersicht, Architektur & Build-Anleitung

`PurePlayer.dll` ist **eine einzige eigenständige 64-Bit-Windows-DLL** (**59,76 MB**, **0 externe Fremd-DLLs**, **exakt 210/210 saubere Exporte** ohne Fremd-Symbole), die **100 % Export-Parität zur offiziellen `libmpv-2.dll` (45/45 `client.h` + 8/8 `render.h` + 1/1 `stream_cb.h` = 54/54 Exporte)** mit **FASM 1.73.35 x64**, **FFmpeg 9.1 + `libdav1d` AV1 + `libavfilter` + Multi-HWDEC (D3D11VA/DXVA2/NVDEC/Vulkan) + Encoding (`--o=...`)**, **`libplacebo 7.360.1` + `shaderc` + `spirv-cross` + `libdovi 3.3.2`**, **`libass 0.17.4`**, **LittleCMS2 (`lcms2`)**, **`libarchive 3.8.7` + `libbluray 1.4.1` + `libdvdnav 7.0.0`**, **Rubber Band v4.0 R3 („Finer“)**, **Lua 5.5.1** und **MuJS 1.3.9 (JavaScript)** in einer einzigen Datei vereint.

---

## Vollständiger Funktionsumfang (exakt 210 Exporte, 0 Fremd-DLLs)

1. **100 % offizielle `libmpv-2.dll`-ABI (54/54 Exporte) & strikte Export-Hygiene**:
   - Alle 45 `client.h`-Exporte, alle 8 `render.h`-Exporte und `mpv_stream_cb_add_ro` (`stream_cb.h`) für Custom-In-Memory-/Archiv-Protokolle (`myproto://...`).
   - Strikt bereinigte PE-Export-Tabelle (`210/210` eigene Symbole, **0 Fremd-Exporte** aus statischen `.a`-Bibliotheken).
   - Echte unabhängige Multi-Client-Handles (`mpv_create_client` / `weak_client`), Background-Async-Worker-Thread (`*_async`), **synchron blockierende Hooks** (`on_before_start_file`, `on_load`, `on_load_fail`, `on_preloaded`, `on_unload`, `on_after_end_file` inkl. sofortigem Hook-Cancel & `stream-open-filename`-Rewrite), `MPV_FORMAT_NODE`, `user-data/*` & `mpv_del_property`.
2. **`libplacebo 7.360.1` 10-bit/HDR/DoVi GPU-Renderer (Vulkan/D3D11/OpenGL) & volle Render-API**:
   - **Native 10-bit YUV/P010-GPU-Pipeline & Zero-Copy-D3D11VA**, **dynamische pro-Frame HDR10/HLG/Dolby-Vision-Metadaten** (`Mastering Display`, `MaxCLL/FALL`, `AV_FRAME_DATA_DOVI_METADATA` / RPU via `libdovi 3.3.2`), **Disk-Shader- & ICC-Cache** (`pl_cache`), externe **`.cube` 3D-LUTs** (`lut=...`), **Custom GLSL User-Shader** (`glsl-shaders`), **HDR Contrast-Recovery, Gamut-Mapping & Target-Peak**, **EWA-Lanczos / Spline36 / Catmull-Rom**, echte **`pl_queue`-Frame-Interpolation (`tscale`)**, Debanding, Dithering & **GPU-Screenshot-Readback**.
   - Vulkan, NVDEC/CUDA und `mpr.dll` (SMB-Auth) werden rein dynamisch geladen — daher **0 externe Nicht-Windows-DLLs**!
   - Volle `render.h`-Backends inkl. **`MPV_RENDER_PARAM_ADVANCED_CONTROL`**, `DEPTH`, `ICC_PROFILE`, `AMBIENT_LIGHT`, `BLOCK_FOR_TARGET_TIME` & `SKIP_RENDERING`: **`d3d11`** (`render_d3d11.h`), **`opengl`** (`render_gl.h`) und **`sw`**.
3. **FFmpeg 9.1 + Multi-HWDEC + `video-sync=display-resample` + Encoding (`--o=...`) + Spezial-Protokolle**:
   - **Multi-HWDEC**: `D3D11VA`, `DXVA2`, `NVDEC/CUDA` (dynamisch via `ffnvcodec`) und `Vulkan Video` (dynamisch) + CPU/`libdav1d` AV1 (NASM 3.02 AVX2/AVX-512 SIMD).
   - **`video-sync=display-resample`**: liest die echte Windows-Monitor-Bildwiederholrate (z. B. 60/120/144/240 Hz) und synchronisiert Pull-down-Geschwindigkeit (`23.976 -> 24.000`, `video-speed-correction`).
   - **Encoding-/Transcoding-Modus (`--o=...` / `ovc` / `oac` / `of` / `start` / `length`)** sowie `lavfi-complex`, `audio-add`, `video-add`.
   - **Archive, Discs & Spezial-Protokolle**: `archive://` (`.zip`/`.rar`/`.7z`/`.tar`), `bd://`/`bluray://`, `dvd://`/`dvdnav://`, **`edl://`** (Segment-Stitching mit `%LEN%` & Trim), **`mf://`** (Bildsequenzen + `mf-fps`), **`cdda://`** (Windows-IOCTL CD-Audio) und **`smb://`** (Windows UNC/SMB).
4. **Audio-Pipeline: Rubber Band v4.0 R3 („Finer“) + WASAPI Exclusive + HDMI-Bitstreaming**:
   - WASAPI Shared mit statischem **Rubber Band v4.0 R3** (beste Time-Stretch-/Pitch-/Formant-Qualität + direkte `pp_rb_*`- & `rubberband_*`-APIs).
   - **WASAPI Exclusive Mode** (Bit-Perfect PCM, `audio-exclusive=yes`) und **HDMI-Passthrough/Bitstreaming** via FFmpeg-`spdif`-IEC-61937-Muxer (`audio-spdif=ac3,eac3,dts,dts-hd,truehd`).
5. **`libass 0.17.4` Untertitel (`secondary-sid`), `overlay-add`, 3-Seiten-Stats-HUD, Pro-OSC & Live-Konsole**:
   - Statisches `libass 0.17.4` (FreeType + HarfBuzz + FriBidi + DirectWrite + MKV-Fonts), **sekundäre Untertitel (`secondary-sid` / `sub-add ... secondary`)**, `sub-reload`, PGS/VobSub-Bitmaps und **Raw-BGRA/BGR0-Overlays (`overlay-add` / `overlay-remove`)**.
   - **3-Seiten-Stats-HUD** (`1`/`2`/`3`, inkl. Seite 2 **Live-Frame-Timing-Sparkline-Graph** & Seite 3 Spuren/Bitrate/Telemetrie), **Pro-OSC** (Kapitel-Marker, Hover-Zeit-Tooltip, Audio-/Sub-/Fullscreen-Buttons) und **interaktive In-Video-Konsole** (`~`/`F12`).
6. **Multi-Client JSON-IPC, Lua 5.5.1 (inkl. 5.1-Compat-Shim), MuJS 1.3.9 (JS) & Windows C-Plugins (`.dll`)**:
   - **Multi-Client JSON-IPC Named Pipe Server** (`--input-ipc-server=\\.\pipe\...`) mit echtem **Live-Push** für `observe_property` & Player-Events, `watch-later`, `input.conf` (`;`-Ketten & `{section}`), Auto-Profiles & Builtin-`autoload`.
   - Statisches **Lua 5.5.1** (`D:\Assembler\lua-5.5.1`) inkl. vollständigem **Lua-5.1-Compat-Shim** (`unpack`, `loadstring`, `table.maxn`, `bit`/`bit32` inkl. `lrotate`/`rrotate`/`bswap`/`arshift`, `setfenv`/`getfenv`), statisches **MuJS 1.3.9 JavaScript** (`.js` mit `mp.*`, `mp.msg`, `mp.utils`, `setTimeout`/`setInterval`, Hooks) sowie **native Windows C-Plugins (`.dll` mit `mpv_open_cplugin`)**!

---

## Verzeichnisstruktur von `\pure` (ausschließlich zum Kompilieren nötige Dateien + `\docs`)

```text
pure\
├── build.ps1                    # Kompilier- & Link-Skript für PurePlayer.dll
├── src\
│   ├── pureplayer.asm           # FASM x64 Haupteinstieg (format MS64 COFF)
│   ├── equates.inc              # Strukturen, COM-Vtables & Konstanten
│   ├── ff_decoder.asm / .c      # FFmpeg 9.1 + libdav1d + Zero-Copy D3D11VA + libavfilter + MKV-Fonts
│   ├── placebo_renderer.h / .c  # libplacebo 7.360.1 (Vulkan/D3D11/OpenGL/GLSL/DOVI/ICC) + Render-API + OSC
│   ├── audio_ex.h / .c          # WASAPI Exclusive Mode & HDMI IEC-61937 Bitstreaming
│   ├── stream_sources.h / .c    # mpv_stream_cb_add_ro (54/54), libarchive, libbluray & libdvdnav
│   ├── power_features.h / .c    # JSON-IPC Named Pipe, watch-later, input.conf & Auto-Profiles
│   ├── sub_osd.h / .c           # libass 0.17.4 (ASS/SRT/VTT/PGS/VobSub), Lua ASS OSD & Stats-HUD
│   ├── icc_lut.c                # LittleCMS2 33x33x33 3D-LUT -> Direct3D 11 Fallback
│   ├── lua_engine.h / .c        # Statisches Lua 5.5.1 (mp, options, assdraw, input, utils, subprocess, 5.1-Shim)
│   ├── js_engine.h / .c         # Statisches MuJS 1.3.9 JavaScript (mp.*, mp.msg, mp.utils, Timers, Hooks)
│   ├── encoder_o.h / .c         # FFmpeg Encoding-/Transcoding-Modus (--o=... / ovc / oac / of / start / length)
│   ├── mpv_full.c               # 54/54 libmpv, Multi-Client, Async-Worker, Hooks, C-Plugins, Playlist & Render-API
│   ├── audio_wasapi.asm         # WASAPI Shared + RubberBand v4.0 R3 Pipeline + pp_rb_*
│   ├── video_d3d11.asm          # Direct3D 11 Fallback-Renderer & BMP-Export
│   ├── shaders.inc              # Vorkompilierte DXBC-Fallback-Shader (Catmull-Rom + Deband + Dither + HDR + ICC)
│   └── PurePlayer.def           # Export-Definition aller 210 sauberen DLL-Funktionen
├── include\
│   ├── PurePlayer.pbi           # PureBasic 6.50 x64 Modul
│   └── PurePlayer.h             # C / C++ Header
└── docs\
    ├── README.md                # Diese Übersicht & Build-Anleitung
    ├── API-Referenz.md          # Vollständige Referenz aller 210 Exporte
    └── Anwendung-Beispiele.md   # Praxisbeispiele (PureBasic 6.50 x64, C/C++, FASM x64)
```

---

## Kompilieren & x64dbg

```powershell
# Release-Build -> erzeugt build\PurePlayer.dll (59,76 MB, 210/210 saubere Exporte, 0 Fremd-DLLs):
powershell -ExecutionPolicy Bypass -File build.ps1

# Build in beliebiges Ausgabeverzeichnis (hält \pure komplett sauber):
powershell -ExecutionPolicy Bypass -File build.ps1 -OutDir D:\MeinProjekt\bin

# Debug-Build mit Symbolen für D:\Assembler\x64dbg\release\x64\x64dbg.exe:
powershell -ExecutionPolicy Bypass -File build.ps1 -DebugSymbols
```
