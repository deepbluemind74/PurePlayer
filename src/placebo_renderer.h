/*
 * PurePlayer.dll - Full libplacebo 7.360.1 Multi-Backend Renderer (Vulkan / D3D11 / OpenGL),
 * Disk Shader/ICC Cache (pl_cache), .cube 3D-LUT, HDR Contrast-Recovery/Gamut/Target-Peak,
 * pl_queue Frame-Interpolation, GPU Screenshot Readback, Pro-OSC, 3-Page Stats Graph & Live Console
 */
#ifndef PUREPLAYER_PLACEBO_RENDERER_H
#define PUREPLAYER_PLACEBO_RENDERER_H

#include <windows.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PlaceboCtx PlaceboCtx;
typedef struct AVFrame AVFrame;
typedef struct SubOsdCtx SubOsdCtx;

#define PP_GPU_API_AUTO   0
#define PP_GPU_API_D3D11  1
#define PP_GPU_API_VULKAN 2
#define PP_GPU_API_OPENGL 3

/* Lifecycle */
PlaceboCtx* placebo_create(void);
void        placebo_destroy(PlaceboCtx* pc);

/* Configure GPU & libplacebo options */
int         placebo_set_gpu_api(PlaceboCtx* pc, const char* api_name);
const char* placebo_get_gpu_api_active(PlaceboCtx* pc);
int         placebo_set_scaler(PlaceboCtx* pc, const char* scaler_name);
const char* placebo_get_scaler(PlaceboCtx* pc);
int         placebo_set_tscale(PlaceboCtx* pc, const char* tscale_name);
const char* placebo_get_tscale(PlaceboCtx* pc);
void        placebo_set_interpolation(PlaceboCtx* pc, int enable);
int         placebo_get_interpolation(PlaceboCtx* pc);
void        placebo_set_deband(PlaceboCtx* pc, int enable);
int         placebo_get_deband(PlaceboCtx* pc);
void        placebo_set_dither(PlaceboCtx* pc, int enable);
int         placebo_get_dither(PlaceboCtx* pc);
void        placebo_set_hdr_peak_detect(PlaceboCtx* pc, int enable);
int         placebo_set_tone_mapping(PlaceboCtx* pc, const char* tm_name);
const char* placebo_get_tone_mapping(PlaceboCtx* pc);
void        placebo_set_hdr_tuning(PlaceboCtx* pc, float contrast_recovery, float target_peak, const char* gamut_mode);
float       placebo_get_hdr_contrast_recovery(PlaceboCtx* pc);
float       placebo_get_target_peak(PlaceboCtx* pc);
const char* placebo_get_gamut_mapping(PlaceboCtx* pc);
void        placebo_set_ambient_light(PlaceboCtx* pc, int lux);
int         placebo_get_ambient_light(PlaceboCtx* pc);
void        placebo_set_target_depth(PlaceboCtx* pc, int depth_bits);
int         placebo_get_target_depth(PlaceboCtx* pc);
int         placebo_get_last_frame_bit_depth(PlaceboCtx* pc);
void        placebo_get_last_frame_hdr_info(PlaceboCtx* pc, float* out_max_luma, float* out_max_cll, int* out_has_dovi);
void        placebo_set_eq(PlaceboCtx* pc, float brightness, float contrast, float saturation, float gamma);
void        placebo_set_geometry(PlaceboCtx* pc, int keep_aspect, int flip_x, int flip_y, int rotate_deg);

/* Persistent Disk Shader & ICC Cache (pl_cache) */
int         placebo_set_cache_dir(PlaceboCtx* pc, const char* utf8_dir);
const char* placebo_get_cache_dir(PlaceboCtx* pc);
int         placebo_save_cache(PlaceboCtx* pc);
int         placebo_get_cache_objects(PlaceboCtx* pc);

/* External .cube 3D-LUT (pl_lut_parse_cube) */
int         placebo_set_lut_file(PlaceboCtx* pc, const char* utf8_cube_path);
const char* placebo_get_lut_file(PlaceboCtx* pc);
int         placebo_has_lut(PlaceboCtx* pc);

/* Custom GLSL user-shaders (mpv .glsl hooks) */
int         placebo_set_glsl_shaders(PlaceboCtx* pc, const char* path_list_semicolon);
int         placebo_append_glsl_shader(PlaceboCtx* pc, const char* utf8_path);
void        placebo_clear_glsl_shaders(PlaceboCtx* pc);
int         placebo_get_glsl_shader_count(PlaceboCtx* pc);
const char* placebo_get_glsl_shader_list(PlaceboCtx* pc);

/* ICC Profile */
int         placebo_set_icc_file(PlaceboCtx* pc, const char* utf8_path);
int         placebo_set_icc_mem(PlaceboCtx* pc, const void* data, size_t size);
void        placebo_clear_icc(PlaceboCtx* pc);
int         placebo_has_icc(PlaceboCtx* pc);

/* HWND swapchain attach & resize */
int         placebo_attach_hwnd(PlaceboCtx* pc, HWND hwnd, int w, int h);
void        placebo_resize(PlaceboCtx* pc, int w, int h);
void*       placebo_get_d3d11_device(PlaceboCtx* pc);
void        placebo_reset_queue(PlaceboCtx* pc);

/* Render AVFrame (zero-copy D3D11VA / pl_queue frame-mix / SW) or BGRA to HWND */
int         placebo_render_avframe_to_hwnd(PlaceboCtx* pc, const AVFrame* frame, double pts_sec,
                                           const uint8_t* overlay_bgra, int ov_w, int ov_h);
int         placebo_render_bgra_to_hwnd(PlaceboCtx* pc, const uint8_t* bgra, int w, int h);

/* GPU-rendered screenshot readback via libplacebo (applies GLSL shaders, .cube LUT, HDR, ICC!) */
int         placebo_render_screenshot_bgra(PlaceboCtx* pc, const AVFrame* avf,
                                           const uint8_t* src_bgra, int w, int h, uint8_t* dst_bgra);

/* External Render API backends (render_d3d11.h & render_gl.h via libplacebo!) */
typedef struct PlaceboRenderBackend PlaceboRenderBackend;

PlaceboRenderBackend* placebo_rb_create_d3d11(PlaceboCtx* pc, void* id3d11_device);
int                   placebo_rb_render_d3d11(PlaceboRenderBackend* rb, void* id3d11_tex2d,
                                              const AVFrame* avf, const uint8_t* bgra, int w, int h, int flip_y);
PlaceboRenderBackend* placebo_rb_create_opengl(PlaceboCtx* pc,
                                               void* (*get_proc_address)(void* ctx, const char* name),
                                               void* get_proc_ctx);
int                   placebo_rb_render_opengl(PlaceboRenderBackend* rb, int fbo, int fbo_w, int fbo_h, int iformat,
                                               const AVFrame* avf, const uint8_t* bgra, int w, int h, int flip_y);
int                   placebo_rb_screenshot_bgra(PlaceboRenderBackend* rb, const AVFrame* avf,
                                                 const uint8_t* src_bgra, int w, int h, uint8_t* dst_bgra);
void                  placebo_rb_destroy(PlaceboRenderBackend* rb);

/* ============================================================================
 * Pro-OSC (Chapters, Hover-Tooltip, Audio/Sub/Fullscreen Buttons) +
 * 3-Page Stats-HUD (incl. Frame-Time Graph) + Live Interactive Console (~ / F12)
 * ============================================================================ */
#define STATS_HIST_LEN 120
#define CONSOLE_HIST_MAX 16
#define CONSOLE_LOG_LINES 4

typedef struct ConsoleState {
    int  visible;
    char input[256];
    int  input_len;
    char history[CONSOLE_HIST_MAX][256];
    int  hist_count;
    int  hist_pos;
    char logs[CONSOLE_LOG_LINES][256];
    int  log_count;
} ConsoleState;

typedef struct StatsHudState {
    int      page; /* 0=off, 1=overview, 2=frame-time graph, 3=tracks/cache/bitrate */
    float    frame_ms[STATS_HIST_LEN];
    int      hist_idx;
    int      hist_count;
    uint64_t last_frame_qpc;
    uint64_t qpc_freq;
} StatsHudState;

typedef struct OscState {
    int      enabled;
    int      visible;
    int      dragging_seek;
    int      dragging_vol;
    int      hover_btn;      /* 0=none, 1=play, 2=seek, 3=mute, 4=vol, 5=audio, 6=sub, 7=fs */
    int      hover_seek_x;
    int      fullscreen_state;
    int      last_mx, last_my;
    uint64_t last_activity_ms;
    HWND     subclassed_hwnd;
    WNDPROC  orig_wndproc;
    void*    player_ctx;

    StatsHudState stats;
    ConsoleState  console;
} OscState;

void osc_init(OscState* osc, void* player_ctx);
void osc_detach_hwnd(OscState* osc);
void osc_attach_hwnd(OscState* osc, HWND hwnd);
void osc_set_enabled(OscState* osc, int enabled);
int  osc_get_enabled(OscState* osc);

void osc_stats_record_frame(OscState* osc);
void osc_stats_set_page(OscState* osc, int page); /* 0..3 */
int  osc_stats_get_page(OscState* osc);

void osc_console_toggle(OscState* osc);
void osc_console_set_visible(OscState* osc, int vis);
int  osc_console_is_visible(OscState* osc);
int  osc_console_exec_line(OscState* osc, const char* cmd_line);
int  osc_console_handle_char(OscState* osc, wchar_t ch);

int  osc_handle_mouse(OscState* osc, UINT msg, int x, int y, int view_w, int view_h, int wheel_delta);

/* Composites Pro-OSC, Page-2 Frame-Time Graph & Live Console onto BGRA32 */
void osc_composite_bgra(OscState* osc, uint8_t* bgra, int w, int h,
                        double pos_sec, double dur_sec, int paused, double volume, int muted);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_PLACEBO_RENDERER_H */
