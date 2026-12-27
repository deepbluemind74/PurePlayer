#ifndef PUREPLAYER_H
#define PUREPLAYER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Playback states */
#define PP_STATE_IDLE       0
#define PP_STATE_PLAYING    1
#define PP_STATE_PAUSED     2
#define PP_STATE_EOF        3
#define PP_STATE_STOPPED    4

/* Event IDs (exact libmpv mpv_event_id values) */
#define PP_EVENT_NONE               0
#define PP_EVENT_SHUTDOWN           1
#define PP_EVENT_LOG_MESSAGE        2
#define PP_EVENT_GET_PROPERTY_REPLY 3
#define PP_EVENT_SET_PROPERTY_REPLY 4
#define PP_EVENT_COMMAND_REPLY      5
#define PP_EVENT_START_FILE         6
#define PP_EVENT_END_FILE           7
#define PP_EVENT_FILE_LOADED        8
#define PP_EVENT_IDLE               11
#define PP_EVENT_TICK               14
#define PP_EVENT_CLIENT_MESSAGE     16
#define PP_EVENT_VIDEO_RECONFIG     17
#define PP_EVENT_AUDIO_RECONFIG     18
#define PP_EVENT_SEEK               20
#define PP_EVENT_PLAYBACK_RESTART   21
#define PP_EVENT_PROPERTY_CHANGE    22
#define PP_EVENT_QUEUE_OVERFLOW     24
#define PP_EVENT_HOOK               25

/* RubberBand v4.0 Option Flags */
#define PP_RB_PROCESS_OFFLINE       0x00000000
#define PP_RB_PROCESS_REALTIME      0x00000001
#define PP_RB_TRANSIENTS_CRISP      0x00000000
#define PP_RB_TRANSIENTS_MIXED      0x00000100
#define PP_RB_TRANSIENTS_SMOOTH     0x00000200
#define PP_RB_DETECTOR_COMPOUND     0x00000000
#define PP_RB_DETECTOR_PERCUSSIVE   0x00000400
#define PP_RB_DETECTOR_SOFT         0x00000800
#define PP_RB_PHASE_LAMINAR         0x00000000
#define PP_RB_PHASE_INDEPENDENT     0x00002000
#define PP_RB_WINDOW_STANDARD       0x00000000
#define PP_RB_WINDOW_SHORT          0x00100000
#define PP_RB_WINDOW_LONG           0x00200000
#define PP_RB_SMOOTHING_OFF         0x00000000
#define PP_RB_SMOOTHING_ON          0x00800000
#define PP_RB_FORMANT_SHIFTED       0x00000000
#define PP_RB_FORMANT_PRESERVED     0x01000000
#define PP_RB_PITCH_HIGH_SPEED      0x00000000
#define PP_RB_PITCH_HIGH_QUALITY    0x02000000
#define PP_RB_PITCH_HIGH_CONSIST    0x04000000
#define PP_RB_CHANNELS_APART        0x00000000
#define PP_RB_CHANNELS_TOGETHER     0x10000000
#define PP_RB_ENGINE_FASTER         0x00000000
#define PP_RB_ENGINE_FINER          0x20000000
#define PP_RB_DEFAULT_OPTIONS       0x35000101

typedef void* PP_Handle;
typedef void* PP_RBHandle;

/* === Core Lifecycle & Playback === */
uint32_t  pp_get_version(void);
PP_Handle pp_create(void);
void      pp_destroy(PP_Handle ctx);
int       pp_set_hwnd(PP_Handle ctx, void* hwnd);
int       pp_resize(PP_Handle ctx, int width, int height);
int       pp_load(PP_Handle ctx, const char* utf8_path);
int       pp_play(PP_Handle ctx);
int       pp_pause(PP_Handle ctx);
int       pp_toggle_pause(PP_Handle ctx);
int       pp_stop(PP_Handle ctx);
int       pp_seek(PP_Handle ctx, double seconds);
int       pp_seek_relative(PP_Handle ctx, double delta_seconds);
int       pp_frame_step(PP_Handle ctx);
int       pp_frame_back_step(PP_Handle ctx);

/* === RubberBand v4.0 R3 Speed / Pitch / Formant === */
int       pp_set_speed(PP_Handle ctx, double speed);
double    pp_get_speed(PP_Handle ctx);
int       pp_set_pitch_scale(PP_Handle ctx, double scale);
double    pp_get_pitch_scale(PP_Handle ctx);
int       pp_set_pitch_semitones(PP_Handle ctx, double semitones);
double    pp_get_pitch_semitones(PP_Handle ctx);
int       pp_set_pitch_correction(PP_Handle ctx, int enable);
int       pp_get_pitch_correction(PP_Handle ctx);
int       pp_set_formant_scale(PP_Handle ctx, double scale);
double    pp_get_formant_scale(PP_Handle ctx);
int       pp_set_rubberband_options(PP_Handle ctx, int options);
int       pp_get_rubberband_options(PP_Handle ctx);
int       pp_get_rubberband_engine_version(PP_Handle ctx);

/* === Audio / Loop / Tracks === */
int       pp_set_volume(PP_Handle ctx, double volume_0_to_200);
double    pp_get_volume(PP_Handle ctx);
int       pp_set_mute(PP_Handle ctx, int mute);
int       pp_get_mute(PP_Handle ctx);
int       pp_set_audio_delay(PP_Handle ctx, double delay_seconds);
double    pp_get_audio_delay(PP_Handle ctx);
int       pp_set_loop(PP_Handle ctx, int loop_count);
int       pp_get_loop(PP_Handle ctx);
int       pp_set_ab_loop(PP_Handle ctx, double a_sec, double b_sec);
int       pp_set_audio_track(PP_Handle ctx, int track_index);
int       pp_set_video_track(PP_Handle ctx, int track_index);
int       pp_get_track_counts(PP_Handle ctx, int* out_video_tracks, int* out_audio_tracks);

/* === Video Equalizer / HDR / Rotate / HWDec / libplacebo GPU / GLSL / ICC / OSC / Audio Ex / IPC / lavfi === */
int         pp_set_keep_aspect(PP_Handle ctx, int keep_aspect);
int         pp_set_video_eq(PP_Handle ctx, float brightness, float contrast, float saturation, float gamma);
int         pp_set_video_flip(PP_Handle ctx, int flip_x, int flip_y);
int         pp_set_video_rotate(PP_Handle ctx, int degrees);
int         pp_get_hdr_mode(PP_Handle ctx);
int         pp_set_hwdec(PP_Handle ctx, int mode); /* 0=no, 1=auto, 2=d3d11va */
int         pp_get_hwdec_active(PP_Handle ctx);
int         pp_set_gpu_options(PP_Handle ctx, int scale_mode /*0=bilinear,1=catmull_rom*/, int deband, int dither);
int         pp_set_gpu_api(PP_Handle ctx, const char* api_name); /* auto, d3d11, vulkan, opengl */
const char* pp_get_gpu_api(PP_Handle ctx);
int         pp_set_glsl_shaders(PP_Handle ctx, const char* semicolon_paths);
int         pp_set_tscale(PP_Handle ctx, const char* tscale_name, int enable_interpolation);
int         pp_set_lut_file(PP_Handle ctx, const char* utf8_cube_path);
int         pp_set_gpu_cache_dir(PP_Handle ctx, const char* utf8_dir);
int         pp_set_icc_profile(PP_Handle ctx, const char* utf8_icc_path);
int         pp_set_stats_visible(PP_Handle ctx, int visible);
int         pp_set_stats_page(PP_Handle ctx, int page); /* 0=off, 1=overview, 2=frame-time graph, 3=tracks/telemetry */
int         pp_console_toggle(PP_Handle ctx);
int         pp_console_input(PP_Handle ctx, const char* cmd_line);
int         pp_set_osc_enabled(PP_Handle ctx, int enabled);
int         pp_osc_mouse(PP_Handle ctx, int msg, int x, int y, int view_w, int view_h, int wheel_delta);
int         pp_set_autoload(PP_Handle ctx, int enable);
int         pp_screenshot_gpu_bmp(PP_Handle ctx, const char* utf8_path);
int         pp_set_audio_exclusive(PP_Handle ctx, int enable);
int         pp_set_audio_spdif(PP_Handle ctx, const char* codecs_csv); /* ac3,eac3,dts,dts-hd,truehd */
int         pp_spdif_test_packet(PP_Handle ctx, uint8_t* out_buf, int out_cap);
int         pp_set_ipc_server(PP_Handle ctx, const char* pipe_path);
int         pp_load_input_conf(PP_Handle ctx, const char* utf8_path);
int         pp_send_key(PP_Handle ctx, const char* key_name);
int         pp_discnav(PP_Handle ctx, const char* cmd);
int         pp_set_vf(PP_Handle ctx, const char* vf_lavfi_chain);
int         pp_set_af(PP_Handle ctx, const char* af_chain_with_rubberband);
int       pp_get_video_size(PP_Handle ctx, int* out_w, int* out_h);
double    pp_get_video_fps(PP_Handle ctx);
int       pp_get_audio_info(PP_Handle ctx, int* out_rate, int* out_channels);
int       pp_get_video_frame(PP_Handle ctx, void* dst_bgra32, int dst_bytes);
int       pp_screenshot_bmp(PP_Handle ctx, const char* utf8_path);

/* === Subtitles (SRT/ASS/VTT + Embedded Text/PGS/VobSub) & OSD === */
int       pp_sub_add(PP_Handle ctx, const char* utf8_sub_path);
int       pp_set_sub_track(PP_Handle ctx, int track_index);
int       pp_get_sub_track_count(PP_Handle ctx);
int       pp_set_sub_visibility(PP_Handle ctx, int visible);
int       pp_set_sub_delay(PP_Handle ctx, double delay_sec);
int       pp_set_sub_scale(PP_Handle ctx, double scale);
int       pp_set_sub_pos(PP_Handle ctx, double pos_pct);
int       pp_set_sub_color(PP_Handle ctx, uint32_t rgb);
int       pp_osd_show_text(PP_Handle ctx, const char* utf8_text, int duration_ms);
int       pp_set_osd_level(PP_Handle ctx, int level);

/* === Chapters, Metadata & Track Info === */
int       pp_get_chapter_count(PP_Handle ctx);
int       pp_get_chapter_info(PP_Handle ctx, int idx, double* out_start, double* out_end, char* title_buf, int title_sz);
int       pp_seek_chapter(PP_Handle ctx, int idx);
int       pp_get_metadata(PP_Handle ctx, const char* key, char* val_buf, int val_sz);
int       pp_get_track_info(PP_Handle ctx, int type /*0=V,1=A,2=Sub*/, int idx,
                            char* lang_buf, int lsz, char* title_buf, int tsz, char* codec_buf, int csz);

/* === Playlist === */
int       pp_playlist_clear(PP_Handle ctx);
int       pp_playlist_add(PP_Handle ctx, const char* utf8_path);
int       pp_playlist_count(PP_Handle ctx);
int       pp_playlist_get_pos(PP_Handle ctx);
int       pp_playlist_set_pos(PP_Handle ctx, int idx);
int       pp_playlist_next(PP_Handle ctx);
int       pp_playlist_prev(PP_Handle ctx);
int       pp_playlist_remove(PP_Handle ctx, int idx);
int       pp_playlist_load_m3u(PP_Handle ctx, const char* utf8_path, int append);

/* === Embedded Lua 5.5.1, MuJS 1.3.9 JavaScript, Windows C-Plugins & Encoding (--o=) === */
int         pp_lua_load_file(PP_Handle ctx, const char* utf8_lua_path);
int         pp_lua_eval(PP_Handle ctx, const char* utf8_lua_code);
const char* pp_lua_get_last_error(PP_Handle ctx);
int         pp_js_load_file(PP_Handle ctx, const char* utf8_js_path);
int         pp_js_eval(PP_Handle ctx, const char* utf8_js_code);
const char* pp_js_get_last_error(PP_Handle ctx);
int         pp_load_cplugin(PP_Handle ctx, const char* utf8_dll_path);
int         pp_encode_file(PP_Handle ctx, const char* in_path, const char* out_path,
                           const char* vcodec, const char* acodec, const char* format);
int         pp_audio_add(PP_Handle ctx, const char* utf8_path);
int         pp_video_add(PP_Handle ctx, const char* utf8_path);
int         pp_sub_reload(PP_Handle ctx);
int         pp_set_secondary_sub(PP_Handle ctx, int track_index);
int         pp_overlay_add(PP_Handle ctx, int id, int x, int y, const char* utf8_file,
                           int64_t offset, const char* fmt, int w, int h, int stride);
int         pp_overlay_remove(PP_Handle ctx, int id);
int         pp_set_lavfi_complex(PP_Handle ctx, const char* expr);

/* === State / Clock / Events === */
double    pp_get_position(PP_Handle ctx);
double    pp_get_duration(PP_Handle ctx);
int       pp_get_state(PP_Handle ctx);
int       pp_poll_event(PP_Handle ctx);
int       pp_get_last_error(PP_Handle ctx);

/* === Direct Interleaved RubberBand v4.0 R3 Helper API === */
PP_RBHandle  pp_rb_create(unsigned int sample_rate, unsigned int channels, int options);
void         pp_rb_destroy(PP_RBHandle rb);
void         pp_rb_reset(PP_RBHandle rb);
void         pp_rb_set_speed(PP_RBHandle rb, double speed);
void         pp_rb_set_pitch_scale(PP_RBHandle rb, double scale);
void         pp_rb_set_pitch_semitones(PP_RBHandle rb, double semitones);
void         pp_rb_set_formant_scale(PP_RBHandle rb, double scale);
void         pp_rb_process_interleaved(PP_RBHandle rb, const float* in_pcm, unsigned int frames, int final_block);
int          pp_rb_available(PP_RBHandle rb);
unsigned int pp_rb_retrieve_interleaved(PP_RBHandle rb, float* out_pcm, unsigned int max_frames);
unsigned int pp_rb_get_latency(PP_RBHandle rb);
int          pp_rb_get_engine_version(PP_RBHandle rb);

/* === Complete libmpv-2.dll Client & Render API Parity === */
typedef enum mpv_format {
    MPV_FORMAT_NONE       = 0,
    MPV_FORMAT_STRING     = 1,
    MPV_FORMAT_OSD_STRING = 2,
    MPV_FORMAT_FLAG       = 3,
    MPV_FORMAT_INT64      = 4,
    MPV_FORMAT_DOUBLE     = 5,
    MPV_FORMAT_NODE       = 6,
    MPV_FORMAT_NODE_ARRAY = 7,
    MPV_FORMAT_NODE_MAP   = 8,
    MPV_FORMAT_BYTE_ARRAY = 9
} mpv_format;

typedef struct mpv_node_list mpv_node_list;
typedef struct mpv_byte_array { void* data; size_t size; } mpv_byte_array;
typedef struct mpv_node {
    union {
        char* string;
        int flag;
        int64_t int64;
        double double_;
        mpv_node_list* list;
        mpv_byte_array* ba;
    } u;
    mpv_format format;
} mpv_node;
struct mpv_node_list { int num; mpv_node* values; char** keys; };

typedef struct mpv_event {
    int event_id;
    int error;
    uint64_t reply_userdata;
    void* data;
} mpv_event;
typedef struct mpv_event_property { const char* name; mpv_format format; void* data; } mpv_event_property;
typedef struct mpv_event_log_message { const char* prefix; const char* level; const char* text; int log_level; } mpv_event_log_message;
typedef struct mpv_event_hook { const char* name; uint64_t id; } mpv_event_hook;
typedef struct mpv_render_context mpv_render_context;
typedef struct mpv_render_param { int type; void* data; } mpv_render_param;
typedef struct mpv_opengl_init_params { void* (*get_proc_address)(void* ctx, const char* name); void* get_proc_address_ctx; } mpv_opengl_init_params;
typedef struct mpv_opengl_fbo { int fbo; int w; int h; int internal_format; } mpv_opengl_fbo;
typedef struct mpv_d3d11_init_params { void* device; } mpv_d3d11_init_params;
typedef struct mpv_d3d11_fbo { void* tex; } mpv_d3d11_fbo;
typedef struct mpv_render_frame_info { uint64_t flags; int64_t target_time; } mpv_render_frame_info;
typedef void (*mpv_render_update_fn)(void* cb_ctx);

/* stream_cb.h (54/54 = 100% official libmpv-2.dll export parity!) */
typedef int64_t (*mpv_stream_cb_read_fn)(void* cookie, char* buf, uint64_t nbytes);
typedef int64_t (*mpv_stream_cb_seek_fn)(void* cookie, int64_t offset);
typedef int64_t (*mpv_stream_cb_size_fn)(void* cookie);
typedef void    (*mpv_stream_cb_close_fn)(void* cookie);
typedef void    (*mpv_stream_cb_cancel_fn)(void* cookie);
typedef struct mpv_stream_cb_info {
    void*                   cookie;
    mpv_stream_cb_read_fn   read_fn;
    mpv_stream_cb_seek_fn   seek_fn;
    mpv_stream_cb_size_fn   size_fn;
    mpv_stream_cb_close_fn  close_fn;
    mpv_stream_cb_cancel_fn cancel_fn;
} mpv_stream_cb_info;
typedef int (*mpv_stream_cb_open_ro_fn)(void* user_data, char* uri, mpv_stream_cb_info* info);

int           mpv_stream_cb_add_ro(PP_Handle ctx, const char* protocol, void* user_data, mpv_stream_cb_open_ro_fn open_fn);

unsigned long mpv_client_api_version(void);
const char*   mpv_error_string(int error);
const char*   mpv_event_name(int event_id);
int           mpv_event_to_node(mpv_node* dst, mpv_event* src);
void          mpv_free(void* data);
void          mpv_free_node_contents(mpv_node* node);
const char*   mpv_client_name(PP_Handle ctx);
int64_t       mpv_client_id(PP_Handle ctx);
PP_Handle     mpv_create(void);
int           mpv_initialize(PP_Handle ctx);
void          mpv_destroy(PP_Handle ctx);
void          mpv_terminate_destroy(PP_Handle ctx);
PP_Handle     mpv_create_client(PP_Handle ctx, const char* name);
PP_Handle     mpv_create_weak_client(PP_Handle ctx, const char* name);
int           mpv_load_config_file(PP_Handle ctx, const char* filename);
int64_t       mpv_get_time_ns(PP_Handle ctx);
int64_t       mpv_get_time_us(PP_Handle ctx);
int           mpv_get_wakeup_pipe(PP_Handle ctx);
int           mpv_set_option(PP_Handle ctx, const char* name, mpv_format format, void* data);
int           mpv_set_option_string(PP_Handle ctx, const char* name, const char* data);
int           mpv_set_property(PP_Handle ctx, const char* name, mpv_format format, void* data);
int           mpv_set_property_string(PP_Handle ctx, const char* name, const char* data);
int           mpv_set_property_async(PP_Handle ctx, uint64_t reply_userdata, const char* name, mpv_format format, void* data);
int           mpv_del_property(PP_Handle ctx, const char* name);
int           mpv_get_property(PP_Handle ctx, const char* name, mpv_format format, void* data);
char*         mpv_get_property_string(PP_Handle ctx, const char* name);
char*         mpv_get_property_osd_string(PP_Handle ctx, const char* name);
int           mpv_get_property_async(PP_Handle ctx, uint64_t reply_userdata, const char* name, mpv_format format);
int           mpv_observe_property(PP_Handle ctx, uint64_t reply_userdata, const char* name, mpv_format format);
int           mpv_unobserve_property(PP_Handle ctx, uint64_t registered_reply_userdata);
int           mpv_hook_add(PP_Handle ctx, uint64_t reply_userdata, const char* name, int priority);
int           mpv_hook_continue(PP_Handle ctx, uint64_t id);
int           mpv_command(PP_Handle ctx, const char** args);
int           mpv_command_node(PP_Handle ctx, mpv_node* args, mpv_node* result);
int           mpv_command_ret(PP_Handle ctx, const char** args, mpv_node* result);
int           mpv_command_string(PP_Handle ctx, const char* args);
int           mpv_command_async(PP_Handle ctx, uint64_t reply_userdata, const char** args);
int           mpv_command_node_async(PP_Handle ctx, uint64_t reply_userdata, mpv_node* args);
void          mpv_abort_async_command(PP_Handle ctx, uint64_t reply_userdata);
void          mpv_wait_async_requests(PP_Handle ctx);
int           mpv_request_event(PP_Handle ctx, int event_id, int enable);
int           mpv_request_log_messages(PP_Handle ctx, const char* min_level);
mpv_event*    mpv_wait_event(PP_Handle ctx, double timeout);
void          mpv_wakeup(PP_Handle ctx);
void          mpv_set_wakeup_callback(PP_Handle ctx, void (*cb)(void* d), void* d);

int           mpv_render_context_create(mpv_render_context** res, PP_Handle mpv, mpv_render_param* params);
int           mpv_render_context_set_parameter(mpv_render_context* ctx, mpv_render_param param);
int           mpv_render_context_get_info(mpv_render_context* ctx, mpv_render_param param);
void          mpv_render_context_set_update_callback(mpv_render_context* ctx, mpv_render_update_fn cb, void* cb_ctx);
uint64_t      mpv_render_context_update(mpv_render_context* ctx);
int           mpv_render_context_render(mpv_render_context* ctx, mpv_render_param* params);
void          mpv_render_context_report_swap(mpv_render_context* ctx);
void          mpv_render_context_free(mpv_render_context* ctx);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_H */
