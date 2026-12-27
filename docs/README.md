# PurePlayer.dll – Architecture & Build Guide

`PurePlayer.dll` is **one single standalone 64-bit Windows DLL** (**59.76 MB**, **0 external non-Windows DLLs**, **exact 210/210 clean exports** with zero stray static-library exports). It delivers **100% export parity with official `libmpv-2.dll` (`45/45 client.h` + `8/8 render.h` + `1/1 stream_cb.h` = `54/54` exports, API `2.7`)** powered by:

- **FASM 1.73.35 x64 Assembly Core** (player thread, A/V sync, HR-seek, WASAPI/D3D11 fallbacks, core C-ABI dispatch)
- **FFmpeg 9.1 + `libdav1d 1.5.3` (AV1) + `libavfilter` + Multi-HWDEC (`D3D11VA`, `DXVA2`, `NVDEC/CUDA` dynamic, `Vulkan Video` dynamic) + `--o=` Encoding/Transcoding + NASM 3.02 AVX2/AVX-512 SIMD**
- **`libplacebo 7.360.1` + `shaderc` + `SPIRV-Cross` + `glslang` + `libdovi 3.3.2` (Dolby Vision RPU)**
- **`libass 0.17.4`** (FreeType + HarfBuzz + FriBidi + DirectWrite + embedded MKV fonts)
- **LittleCMS2 (`lcms2` 2.19.1)** ICC 3D-LUT color management
- **`libarchive 3.8.7` + `libbluray 1.4.1` + `libdvdnav 7.0.0` / `libdvdread 7.0.1` / `libdvdcss 1.5.0`**
- **Rubber Band Library v4.0 R3 ("Finer")** real-time audio time-stretching & pitch-shifting
- **Lua 5.5.1** (with comprehensive Lua 5.1 compatibility shim), **MuJS 1.3.9** (JavaScript), and **Windows C-Plugins (`.dll`)**

---

## Core Subsystems

1. **100% Official `libmpv-2.dll` ABI (54/54 Exports) & Export Hygiene**
   - Full `client.h` (`45/45`), `render.h` (`8/8`), and `stream_cb.h` (`1/1`) coverage.
   - Strict PE export hygiene: `.drectve` sections from static `.a` libraries are stripped before linking with `-Wl,--exclude-libs,ALL`, guaranteeing **exactly 210/210 exports** defined in `src/PurePlayer.def`.
   - True independent multi-client handles (`mpv_create_client` / `mpv_create_weak_client`), background async worker thread (`*_async`, `mpv_abort_async_command`, `mpv_wait_async_requests`), and synchronous blocking lifecycle hooks (`on_before_start_file`, `on_load`, `on_load_fail`, `on_preloaded`, `on_unload`, `on_after_end_file` with instant hook cancellation and `stream-open-filename` rewriting).
2. **`libplacebo 7.360.1` 10-bit / HDR10 / Dolby Vision GPU Pipeline & Render API**
   - Multi-backend GPU support: **Vulkan** (dynamically loaded from `vulkan-1.dll`), **Direct3D 11**, and **OpenGL**.
   - Native **10-bit YUV/P010 GPU texture upload** (`YUV420P10LE`, `P010LE`, Zero-Copy D3D11VA) and per-frame **HDR10/HLG/Dolby Vision** side-data extraction (`Mastering Display`, `MaxCLL/MaxFALL`, `AV_FRAME_DATA_DOVI_METADATA` & raw RPU via `dovi_parse_rpu()`).
   - Persistent disk shader & ICC cache (`pl_cache`), external `.cube` 3D-LUTs (`lut=...`), custom mpv `.glsl` user shaders (`glsl-shaders`), HDR contrast recovery, gamut mapping, target peak, EWA-Lanczos/Spline36/Catmull-Rom scaling, real `pl_queue` frame interpolation (`tscale`), debanding, dithering, and GPU screenshot readback.
   - Full `render.h` API: `d3d11`, `opengl`, and `sw` backends supporting `ADVANCED_CONTROL`, `DEPTH`, `ICC_PROFILE`, `AMBIENT_LIGHT`, `BLOCK_FOR_TARGET_TIME`, and `SKIP_RENDERING`.
3. **FFmpeg 9.1, Multi-HWDEC, Display-Resample Sync, Encoding (`--o=...`) & Specialized Protocols**
   - Hardware decoding (`hwdec=auto|d3d11va|dxva2|nvdec|vulkan|no`): `NVDEC/CUDA` (`ffnvcodec`) and `Vulkan Video` load dynamically at runtime with zero static vendor DLL dependencies.
   - `video-sync=display-resample`: queries Windows monitor refresh rate (`EnumDisplaySettingsW`, e.g., 60/120/144/240 Hz) and smoothly locks pull-down speed (`23.976 -> 24.000`, `video-speed-correction`).
   - Built-in encoding/transcoding (`--o=...`, `ovc`, `oac`, `of`, `start`, `length`, `pp_encode_file`) supporting MP4, MKV, WebM, MOV, AVI, WAV, FLAC, ADTS, MPEG-TS, and OGG.
   - Specialized protocols: `archive://` (`.zip`/`.rar`/`.7z`/`.tar`/`.cbz`), `bd://`/`bluray://`, `dvd://`/`dvdnav://` (+ `discnav`), `edl://` (segment stitching with `%LEN%` & trim), `mf://` (image sequences + `mf-fps`), `cdda://` (native Win32 IOCTL CD-Audio), `smb://` (native Windows UNC + dynamic `mpr.dll` auth), `mpv_stream_cb_add_ro`, and optional `yt-dlp`.
4. **Audio Pipeline: Rubber Band v4.0 R3 ("Finer"), WASAPI Exclusive & HDMI Bitstreaming**
   - WASAPI Shared mode with static **Rubber Band v4.0 R3** (pitch-preserving time-stretch, semitone shifting, formant preservation) + direct PCM APIs (`pp_rb_*` and `rubberband_*`).
   - Bit-perfect **WASAPI Exclusive mode** (`audio-exclusive=yes`) and **HDMI/S/PDIF IEC-61937 bitstreaming** (`audio-spdif=ac3,eac3,dts,dts-hd,truehd`).
5. **Subtitles, Raw Overlays, Pro-OSC, 3-Page Stats HUD & Live Console**
   - Static `libass 0.17.4` (ASS/SSA/SRT/VTT + embedded MKV fonts), **secondary subtitles (`secondary-sid` / `sub-add ... secondary`)**, `sub-reload`, PGS/VobSub bitmaps, and raw BGRA/BGR0 overlays (`overlay-add` / `overlay-remove`).
   - Pro-OSC (chapter markers, hover time tooltip, Audio/Sub/Fullscreen buttons), 3-page Stats HUD (incl. Page 2 live frame-time sparkline graph), and interactive live console (`~` / `F12`).
6. **Multi-Client JSON-IPC, Config, Lua 5.5.1, MuJS 1.3.9 & Windows C-Plugins**
   - Concurrent Named Pipe JSON-IPC server with real-time event/property push, `mpv.conf`, `input.conf` (`;` command chains & `{section}` bindings), Auto-Profiles (`profile-cond`), `watch-later` resume, and built-in `autoload`.
   - Static **Lua 5.5.1** with full **Lua 5.1 compat shim** (`unpack`, `loadstring`, `table.maxn`, `bit`/`bit32`, `setfenv`/`getfenv`), static **MuJS 1.3.9** JavaScript engine (`.js`), and native **Windows C-Plugins** (`.dll` exporting `mpv_open_cplugin`).

---

## Building & Debugging (`x64dbg`)

```powershell
# Standard Release build -> build\PurePlayer.dll (59.76 MB, 210/210 exports, 0 external DLLs)
powershell -ExecutionPolicy Bypass -File build.ps1

# Clean build into a separate output directory
powershell -ExecutionPolicy Bypass -File build.ps1 -OutDir D:\Builds\PurePlayer

# Full rebuild of static FFmpeg 9.1, Rubber Band R3, and Lua 5.5.1
powershell -ExecutionPolicy Bypass -File build.ps1 -RebuildFFmpeg -RebuildRubberband -RebuildLua

# Debug build with DWARF symbols for x64dbg / gdb
powershell -ExecutionPolicy Bypass -File build.ps1 -DebugSymbols
```

---

## Documentation Index

- **English**:
  - [Architecture & Build Guide](README.md) (this file)
  - [Complete API Reference (210 Exports)](API-Reference.md)
  - [Usage & Code Examples](Usage-Examples.md)
- **German (Deutsch)**:
  - [Übersicht & Build-Anleitung](de/README.md)
  - [Vollständige API-Referenz (210 Exporte)](de/API-Referenz.md)
  - [Anwendungs- und Codebeispiele](de/Anwendung-Beispiele.md)
