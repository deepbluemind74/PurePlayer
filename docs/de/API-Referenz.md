# PurePlayer.dll – Vollständige API-Referenz (210 Exporte)

`PurePlayer.dll` exportiert **exakt 210 saubere Windows-x64-C-ABI-Funktionen** (`PrototypeC` in PureBasic, **0 Fremd-Exporte**), alle Pfade & Strings in **UTF-8**. Rückgabewerte `>= 0` bedeuten Erfolg, `< 0` Fehler.

---

## 1. Native `PurePlayer`-API (`pp_*` — 120 Exporte)

### Lebenszyklus, Fenster & Wiedergabe
- `pp_get_version()` -> `0x00010000` (1.0.0)
- `pp_create()` / `pp_destroy(ctx)`
- `pp_set_hwnd(ctx, hwnd)` / `pp_resize(ctx, w, h)`
- `pp_load(ctx, utf8_path)` — öffnet Datei, Stream, Custom-`stream_cb`, Archiv (`.zip`/`.rar`/`.7z`/`.tar`), `bd://`, `dvd://`, `edl://`, `mf://`, `cdda://`, `smb://` oder `yt-dlp`-URL
- `pp_play(ctx)` / `pp_pause(ctx)` / `pp_toggle_pause(ctx)` / `pp_stop(ctx)`
- `pp_seek(ctx, seconds)` (framegenaues HR-Seek) / `pp_seek_relative(ctx, delta_sec)`
- `pp_frame_step(ctx)` / `pp_frame_back_step(ctx)`

### Rubber Band v4.0 R3 („Finer“) – Speed, Pitch & Formanten
- `pp_set_speed(ctx, speed)` / `pp_get_speed(ctx)`
- `pp_set_pitch_scale(ctx, scale)` / `pp_get_pitch_scale(ctx)`
- `pp_set_pitch_semitones(ctx, semitones)` / `pp_get_pitch_semitones(ctx)`
- `pp_set_pitch_correction(ctx, enable)` / `pp_get_pitch_correction(ctx)`
- `pp_set_formant_scale(ctx, scale)` / `pp_get_formant_scale(ctx)`
- `pp_set_rubberband_options(ctx, bitmask)` / `pp_get_rubberband_options(ctx)`
- `pp_get_rubberband_engine_version(ctx)` -> `3` (R3 Finer) oder `2` (R2 Faster)

### `libplacebo` GPU-Renderer, GLSL-Shader, ICC-3D-LUT, OSC, Audio Exclusive/HDMI, IPC & `libavfilter`
- `pp_set_hwdec(ctx, mode)` (`0`=aus, `1`=auto, `2`=D3D11VA, `3`=DXVA2, `4`=NVDEC/CUDA dynamisch, `5`=Vulkan Video dynamisch) / `pp_get_hwdec_active(ctx)`
- `pp_set_gpu_api(ctx, api_name)` (`"auto"`, `"d3d11"`, `"vulkan"`, `"opengl"`) / `pp_get_gpu_api(ctx)`
- `pp_set_gpu_options(ctx, scale_mode, deband, dither)`
- `pp_set_glsl_shaders(ctx, semicolon_paths)` — lädt mpv-`.glsl`-User-Shader (Anime4K, FSRCNNX, …) via `shaderc` + `spirv-cross`
- `pp_set_tscale(ctx, tscale_name, enable_interpolation)` — echte `pl_queue`-Frame-Interpolation (`"oversample"`, `"linear"`, `"mitchell"`, …)
- `pp_set_lut_file(ctx, utf8_cube_path)` — lädt externe `.cube` 3D-LUT über `pl_lut_parse_cube`
- `pp_set_gpu_cache_dir(ctx, utf8_dir)` — persistenter `pl_cache` Disk-Shader- & ICC-Cache
- `pp_set_icc_profile(ctx, utf8_icc_path)` — lädt ICC/ICM-Profil in `libplacebo` / `lcms2` 3D-LUT (`""` zum Deaktivieren)
- `pp_set_stats_visible(ctx, visible)` / `pp_set_stats_page(ctx, page)` (`0`=aus, `1`=Übersicht, `2`=Frame-Time-Graph, `3`=Spuren/Telemetrie)
- `pp_console_toggle(ctx)` / `pp_console_input(ctx, cmd_line)` — interaktive Live-Konsole (`~` / `F12`)
- `pp_set_osc_enabled(ctx, enabled)` / `pp_osc_mouse(ctx, msg, x, y, vw, vh, wheel)` — Pro-OSC (Kapitel-Marker, Hover-Tooltip, Audio/Sub/FS)
- `pp_set_autoload(ctx, enable)` — automatisches Nachladen benachbarter Mediendateien im selben Ordner
- `pp_screenshot_gpu_bmp(ctx, utf8_path)` — GPU-gerenderter Screenshot direkt aus `libplacebo` (inkl. GLSL-Shader, `.cube`-LUT & ICC)
- `pp_set_audio_exclusive(ctx, enable)` — WASAPI Exclusive Mode (Bit-Perfect PCM)
- `pp_set_audio_spdif(ctx, codecs_csv)` — HDMI-Passthrough/Bitstreaming (`"ac3,eac3,dts,dts-hd,truehd"`) / `pp_spdif_test_packet(ctx, *buf, cap)`
- `pp_set_ipc_server(ctx, pipe_path)` — startet JSON-IPC Named Pipe Server (`\\.\pipe\...`)
- `pp_load_input_conf(ctx, utf8_path)` / `pp_send_key(ctx, key_name)` — `input.conf`-Keybindings
- `pp_discnav(ctx, cmd)` — DVD-Menüsteuerung (`"up"`, `"down"`, `"left"`, `"right"`, `"select"`, `"menu"`, `"prev"`)
- `pp_set_vf(ctx, vf_str)` / `pp_set_af(ctx, af_str)` — FFmpeg `libavfilter`-Ketten (+ `rubberband=...`)
- `pp_set_video_rotate(ctx, degrees)` / `pp_get_hdr_mode(ctx)` / `pp_set_keep_aspect(ctx, ka)` / `pp_set_video_eq(ctx, b, c, s, g)` / `pp_set_video_flip(ctx, fx, fy)`
- `pp_get_video_size(ctx, *w, *h)` / `pp_get_video_fps(ctx)` / `pp_get_audio_info(ctx, *sr, *ch)` / `pp_get_video_frame(ctx, *dst, bytes)` / `pp_screenshot_bmp(ctx, path)`

### Untertitel (`libass 0.17.4` + `secondary-sid`), Overlays, Zusatz-Spuren, Encoding (`--o=`), Lua 5.5.1, MuJS 1.3.9 & C-Plugins
- `pp_sub_add`, `pp_sub_reload`, `pp_set_sub_track`, `pp_set_secondary_sub`, `pp_get_sub_track_count`, `pp_set_sub_visibility`, `pp_set_sub_delay`, `pp_set_sub_scale`, `pp_set_sub_pos`, `pp_set_sub_color`, `pp_osd_show_text`, `pp_set_osd_level`
- `pp_overlay_add`, `pp_overlay_remove`, `pp_audio_add`, `pp_video_add`, `pp_set_lavfi_complex`
- `pp_encode_file(ctx, in_path, out_path, vcodec, acodec, format)` — Transcoding-/Encoding-API (`--o=...`)
- `pp_get_chapter_count`, `pp_get_chapter_info`, `pp_seek_chapter`, `pp_get_metadata`, `pp_get_track_counts`, `pp_get_track_info`, `pp_set_audio_track`, `pp_set_video_track`
- `pp_set_volume`, `pp_get_volume`, `pp_set_mute`, `pp_get_mute`, `pp_set_audio_delay`, `pp_get_audio_delay`, `pp_set_loop`, `pp_get_loop`, `pp_set_ab_loop`
- `pp_playlist_clear`, `pp_playlist_add`, `pp_playlist_count`, `pp_playlist_get_pos`, `pp_playlist_set_pos`, `pp_playlist_next`, `pp_playlist_prev`, `pp_playlist_remove`, `pp_playlist_load_m3u`
- `pp_lua_load_file`, `pp_lua_eval`, `pp_lua_get_last_error` (Lua 5.5.1 + Lua-5.1-Compat-Shim)
- `pp_js_load_file`, `pp_js_eval`, `pp_js_get_last_error` (statisches MuJS 1.3.9 JavaScript)
- `pp_load_cplugin(ctx, utf8_dll_path)` (Windows C-Plugins mit `mpv_open_cplugin`)
- `pp_get_position`, `pp_get_duration`, `pp_get_state`, `pp_poll_event`, `pp_get_last_error`

---

## 2. Direkte RubberBand-v4.0-R3-API (`pp_rb_*` + `rubberband_*` — 36 Exporte)
- **12 Interleaved-Helper**: `pp_rb_create`, `pp_rb_destroy`, `pp_rb_reset`, `pp_rb_set_speed`, `pp_rb_set_pitch_scale`, `pp_rb_set_pitch_semitones`, `pp_rb_set_formant_scale`, `pp_rb_process_interleaved`, `pp_rb_available`, `pp_rb_retrieve_interleaved`, `pp_rb_get_latency`, `pp_rb_get_engine_version`.
- **24 Standard-C-API-Funktionen** aus `rubberband-c.h` (`rubberband_new`, `rubberband_process`, `rubberband_retrieve`, …).

---

## 3. 100 % Vollständige `libmpv-2.dll`-API-Parität (45/45 `client.h` + 8/8 `render.h` + 1/1 `stream_cb.h` = 54/54 Exporte)

### Alle 45 `client.h` + 1 `stream_cb.h`-Exporte
`mpv_stream_cb_add_ro`, `mpv_client_api_version` (`2.7`), `mpv_error_string`, `mpv_event_name`, `mpv_event_to_node`, `mpv_free`, `mpv_free_node_contents`, `mpv_client_name`, `mpv_client_id`, `mpv_create`, `mpv_initialize`, `mpv_destroy`, `mpv_terminate_destroy`, `mpv_create_client`, `mpv_create_weak_client`, `mpv_load_config_file`, `mpv_get_time_ns`, `mpv_get_time_us`, `mpv_get_wakeup_pipe`, `mpv_set_option`, `mpv_set_option_string`, `mpv_set_property`, `mpv_set_property_string`, `mpv_set_property_async`, `mpv_del_property`, `mpv_get_property`, `mpv_get_property_string`, `mpv_get_property_osd_string`, `mpv_get_property_async`, `mpv_observe_property`, `mpv_unobserve_property`, `mpv_hook_add`, `mpv_hook_continue`, `mpv_command`, `mpv_command_node`, `mpv_command_ret`, `mpv_command_string`, `mpv_command_async`, `mpv_command_node_async`, `mpv_abort_async_command`, `mpv_wait_async_requests`, `mpv_request_event`, `mpv_request_log_messages`, `mpv_wait_event`, `mpv_wakeup`, `mpv_set_wakeup_callback`.

### Alle 8 `render.h`-Exporte (`render_d3d11.h` + `render_gl.h` + `sw`)
`mpv_render_context_create`, `mpv_render_context_set_parameter`, `mpv_render_context_get_info`, `mpv_render_context_set_update_callback`, `mpv_render_context_update`, `mpv_render_context_render`, `mpv_render_context_report_swap`, `mpv_render_context_free`.
- **`MPV_RENDER_API_TYPE_D3D11` (`"d3d11"`)**: `MPV_RENDER_PARAM_D3D11_INIT_PARAMS (21)` + `MPV_RENDER_PARAM_D3D11_FBO (22)` direkt über `libplacebo`.
- **`MPV_RENDER_API_TYPE_OPENGL` (`"opengl"`)**: `MPV_RENDER_PARAM_OPENGL_INIT_PARAMS (2)` + `MPV_RENDER_PARAM_OPENGL_FBO (3)` über `libplacebo` Core-Profile (mit GL-Fallback).
- **`MPV_RENDER_API_TYPE_SW` (`"sw"`)**: Software-Surface (`bgr0`/`bgra`/`rgb0`/`rgba`/`rgb24`/`bgr24`).

### Wichtige `mpv`-Properties & Kommandos
- **GPU, HDR & Video**: `gpu-api`, `gpu-shader-cache-dir`, `icc-cache-dir`, `gpu-cache-objects`, `lut`, `scale`, `glsl-shaders`, `tscale`, `interpolation`, `deband`, `dither`, `tone-mapping`, `hdr-contrast-recovery`, `gamut-mapping-mode`, `target-peak`, `icc-profile`, `hwdec` (`auto`/`d3d11va`/`dxva2`/`nvdec`/`vulkan`/`no`), `hwdec-current`, `video-sync` (`audio`/`display-resample`/`display-vdrop`/`display-adrop`), `display-fps`, `display-sync-active`, `video-speed-correction`, `vsync-ratio`, `vf`, `lavfi-complex`, `video-rotate`, `keepaspect`, `brightness`/`contrast`/`saturation`/`gamma`, `osc`, `fullscreen`
- **10-bit & HDR/DoVi-Telemetrie**: `video-params/bit-depth`, `video-params/max-luma`, `video-params/min-luma`, `video-params/max-cll`, `video-params/max-fall`, `video-params/dolby-vision`, `video-params/dovi-profile`, `placebo-bit-depth`, `placebo-max-luma`, `placebo-has-dovi`
- **Encoding (`--o=`) & Protokolle**: `o`, `ovc`, `oac`, `of`, `start`, `length`/`end`, `mf-fps`, `secondary-sid`, `secondary-sub-visibility`, `overlay-count`
- **Audio**: `volume`, `mute`, `speed`, `pitch`, `pitch-semitones`, `audio-pitch-correction`, `audio-delay`, `audio-exclusive`, `audio-spdif`, `af`
- **Hooks, IPC, Config, Lua, MuJS & C-Plugins**: `stream-open-filename`, `input-ipc-server`, `save-position-on-quit`, `resume-playback`, `watch-later-directory`, `input-conf`, `autoload`, `script-opts`, `script` (`.lua` / `.js` / `.dll`), `mujs-version`, `user-data/*`, `ytdl`
- **Telemetrie & indexierte Sub-Properties**: `track-list/N/(id|type|lang|title|codec|selected)`, `playlist/N/(filename|current|id)`, `chapter-list/N/(title|time)`, `metadata/by-key/<k>`, `file-size`, `stream-pos`, `stream-end`, `video-bitrate`, `audio-bitrate`, `demuxer-cache-duration`, `dropped-frames`, `core-idle`, `osd-width`/`height`, `video-params/*`, `audio-params/*`, `filename/no-ext`, `working-directory`, `pid`, `libplacebo-version`, `libass-version`
- **Strukturierte Nodes**: `chapter-list`, `metadata`, `track-list`, `playlist`
- **Kommandos**: `loadfile`, `loadlist`, `playlist-play-index`, `playlist-next/prev/clear/remove/move/shuffle`, `stop`, `seek`, `ab-loop`, `frame-step`, `frame-back-step`, `sub-add` (inkl. `secondary`), `sub-reload`, `sub-remove`, `audio-add`, `audio-remove`, `video-add`, `video-remove`, `overlay-add`, `overlay-remove`, `show-text`, `screenshot`, `screenshot-to-file`, `set`, `cycle`, `add`, `multiply`, `af`, `vf`, `change-list glsl-shaders ...`, `apply-profile`, `write-watch-later-config`, `delete-watch-later-config`, `quit-watch-later`, `keypress`, `enable-section`, `disable-section`, `discnav`, `load-script` (`.lua`/`.js`/`.dll`), `script-binding` (`stats/display-page-1..3`, `console/enable`), `script-message`, `script-message-to`, `quit`.
