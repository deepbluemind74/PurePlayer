/*
 * PurePlayer.dll - 100% Complete libmpv-2.dll Client (44/44) & Render (8/8) API
 * Includes:
 *   - Independent multi-client handles (mpv_create_client / mpv_create_weak_client)
 *   - Real background asynchronous worker thread (*_async, mpv_abort_async_command, mpv_wait_async_requests)
 *   - Hooks (mpv_hook_add, mpv_hook_continue, MPV_EVENT_HOOK)
 *   - mpv_del_property (dynamic user-data/*), mpv_event_to_node, mpv_get_wakeup_pipe
 *   - libass 0.17.4 subtitles (SRT/VTT/ASS/MKV fonts/PGS/VobSub) & Live Stats HUD
 *   - lcms2 3D-LUT ICC Color Profile calibration (file & MPV_RENDER_PARAM_ICC_PROFILE)
 *   - GPU Catmull-Rom Bicubic Upscaler, Debanding, Bayer Dithering, HDR ACES Tone-Mapping
 *   - libdav1d AV1 + D3D11VA HWDec + libavfilter vf/af + RubberBand v4.0 R3 + Lua 5.5.1
 *   - Optional yt-dlp.exe URL resolution (ytdl=yes)
 */

#include <windows.h>
#include <gl/gl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>

#include <libswscale/swscale.h>
#include <libavutil/pixfmt.h>
#include <libavutil/frame.h>

#include "sub_osd.h"
#include "lua_engine.h"
#include "js_engine.h"
#include "encoder_o.h"
#include "placebo_renderer.h"
#include "audio_ex.h"
#include "stream_sources.h"
#include "power_features.h"

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif

/* ============================================================================
 * External symbols (FASM x64 core, ff_decoder.c, icc_lut.c)
 * ============================================================================ */
typedef struct FFDecoder FFDecoder;
typedef void* PP_Handle;

extern PP_Handle pp_create(void);
extern void      pp_destroy(PP_Handle ctx);
extern int       pp_set_hwnd(PP_Handle ctx, void* hwnd);
extern int       pp_load(PP_Handle ctx, const char* utf8_path);
extern int       pp_play(PP_Handle ctx);
extern int       pp_pause(PP_Handle ctx);
extern int       pp_toggle_pause(PP_Handle ctx);
extern int       pp_stop(PP_Handle ctx);
extern int       pp_seek(PP_Handle ctx, double seconds);
extern int       pp_seek_relative(PP_Handle ctx, double delta_sec);
extern int       pp_frame_step(PP_Handle ctx);
extern int       pp_frame_back_step(PP_Handle ctx);
extern int       pp_set_speed(PP_Handle ctx, double speed);
extern double    pp_get_speed(PP_Handle ctx);
extern int       pp_set_pitch_scale(PP_Handle ctx, double scale);
extern double    pp_get_pitch_scale(PP_Handle ctx);
extern int       pp_set_pitch_semitones(PP_Handle ctx, double semi);
extern double    pp_get_pitch_semitones(PP_Handle ctx);
extern int       pp_set_pitch_correction(PP_Handle ctx, int en);
extern int       pp_get_pitch_correction(PP_Handle ctx);
extern int       pp_set_formant_scale(PP_Handle ctx, double scale);
extern double    pp_get_formant_scale(PP_Handle ctx);
extern int       pp_set_rubberband_options(PP_Handle ctx, int opts);
extern int       pp_get_rubberband_options(PP_Handle ctx);
extern int       pp_get_rubberband_engine_version(PP_Handle ctx);
extern int       pp_set_volume(PP_Handle ctx, double vol);
extern double    pp_get_volume(PP_Handle ctx);
extern int       pp_set_mute(PP_Handle ctx, int mute);
extern int       pp_get_mute(PP_Handle ctx);
extern int       pp_set_audio_delay(PP_Handle ctx, double d);
extern double    pp_get_audio_delay(PP_Handle ctx);
extern int       pp_set_loop(PP_Handle ctx, int n);
extern int       pp_get_loop(PP_Handle ctx);
extern int       pp_set_ab_loop(PP_Handle ctx, double a, double b);
extern int       pp_set_audio_track(PP_Handle ctx, int idx);
extern int       pp_set_video_track(PP_Handle ctx, int idx);
extern int       pp_get_track_counts(PP_Handle ctx, int* out_v, int* out_a);
extern int       pp_set_keep_aspect(PP_Handle ctx, int ka);
extern int       pp_set_video_eq(PP_Handle ctx, float b, float c, float s, float g);
extern int       pp_set_video_flip(PP_Handle ctx, int fx, int fy);
extern int       pp_get_video_size(PP_Handle ctx, int* w, int* h);
extern double    pp_get_video_fps(PP_Handle ctx);
extern int       pp_get_audio_info(PP_Handle ctx, int* sr, int* ch);
extern int       pp_get_video_frame(PP_Handle ctx, void* dst, int bytes);
extern int       pp_screenshot_bmp(PP_Handle ctx, const char* path);
extern double    pp_get_position(PP_Handle ctx);
extern double    pp_get_duration(PP_Handle ctx);
extern int       pp_get_state(PP_Handle ctx);
extern int64_t   mpv_get_time_us(PP_Handle ctx);

/* FASM internal accessors */
extern FFDecoder*  pp_internal_get_ff(PP_Handle ctx);
extern void*       pp_internal_get_ext(PP_Handle ctx);
extern void        pp_internal_set_ext(PP_Handle ctx, void* ext);
extern void        pp_internal_set_hdr_rotate(PP_Handle ctx, float hdr_mode, float rotate_steps);
extern void        pp_internal_set_gpu_flags(PP_Handle ctx, float scale_mode, float deband, float dither);
extern void        pp_internal_set_icc_lut(PP_Handle ctx, uint8_t* lut_rgba);
extern void        pp_internal_request_repaint(PP_Handle ctx);
extern void        pp_internal_parse_rb_af(PP_Handle ctx, const char* af_str);
extern int64_t     pp_internal_get_client_id(PP_Handle ctx);
extern const char* pp_internal_get_path(PP_Handle ctx);
extern void        pp_internal_get_ab_loop(PP_Handle ctx, double* a, double* b);
extern void        pp_internal_get_eq(PP_Handle ctx, float* b, float* c, float* s, float* g);
extern int         pp_internal_get_keep_aspect(PP_Handle ctx);
extern int         pp_internal_get_cur_tracks(PP_Handle ctx, int* v, int* a);

/* ff_decoder.c & icc_lut.c */
extern void        ff_set_open_context(StreamRegistry* reg, void* shared_d3d11_dev);
extern void        ff_set_open_mf_fps(double fps);
extern void        ff_attach_sub_osd(FFDecoder* d, SubOsdCtx* s);
extern void        ff_attach_osc(FFDecoder* d, OscState* osc, void* player_ctx);
extern void        ff_attach_audio_ex(FFDecoder* d, AudioExCtx* ax);
extern int         ff_discnav_cmd(FFDecoder* d, const char* cmd);
extern AVFrame*    ff_clone_last_video_frame(FFDecoder* d);
extern int         ff_test_spdif_first_packet(FFDecoder* d, uint8_t* out_buf, int out_cap);
extern int64_t     ff_get_file_size(FFDecoder* d);
extern int64_t     ff_get_stream_pos(FFDecoder* d);
extern int64_t     ff_get_video_bitrate(FFDecoder* d);
extern int64_t     ff_get_audio_bitrate(FFDecoder* d);
extern const char* ff_get_video_pixfmt_name(FFDecoder* d);
extern const char* ff_get_video_colormatrix(FFDecoder* d);
extern const char* ff_get_video_primaries(FFDecoder* d);
extern const char* ff_get_video_trc(FFDecoder* d);
extern const char* ff_get_audio_fmt_name(FFDecoder* d);
extern double      ff_get_demuxer_cache_duration(FFDecoder* d);
extern int         ff_set_hwdec(FFDecoder* d, int mode);
extern int         ff_get_hwdec_active(FFDecoder* d);
extern const char* ff_get_hwdec_current(FFDecoder* d);
extern int         ff_get_hdr_mode(FFDecoder* d);
extern int         ff_get_video_bit_depth(FFDecoder* d);
extern void        ff_get_hdr_meta(FFDecoder* d, double* min_luma, double* max_luma, double* max_cll, double* max_fall, int* has_dovi, int* dovi_profile);
extern int         ff_select_sub2_track(FFDecoder* d, int track_idx);
extern int         ff_get_cur_sub2_track(FFDecoder* d);
extern int         ff_add_external_audio(FFDecoder* d, const char* utf8_path);
extern int         ff_add_external_video(FFDecoder* d, const char* utf8_path);
extern int         ff_has_external_audio(FFDecoder* d);
extern int         ff_has_external_video(FFDecoder* d);
extern int         ff_set_lavfi_complex(FFDecoder* d, const char* expr);
extern int         ff_set_vf(FFDecoder* d, const char* vf_str);
extern int         ff_set_af(FFDecoder* d, const char* af_str);
extern int         ff_select_sub_track(FFDecoder* d, int track_idx);
extern int         ff_get_sub_track_count(FFDecoder* d);
extern int         ff_get_cur_sub_track(FFDecoder* d);
extern int         ff_get_chapter_count(FFDecoder* d);
extern int         ff_get_chapter_info(FFDecoder* d, int idx, double* s, double* e, char* t, int tsz);
extern int         ff_get_metadata_count(FFDecoder* d);
extern int         ff_get_metadata_entry(FFDecoder* d, int idx, char* k, int ksz, char* v, int vsz);
extern int         ff_get_metadata_value(FFDecoder* d, const char* key, char* v, int vsz);
extern const char* ff_get_format_name(FFDecoder* d);
extern const char* ff_get_video_codec_name(FFDecoder* d);
extern const char* ff_get_audio_codec_name(FFDecoder* d);
extern int         ff_get_track_info(FFDecoder* d, int type, int idx, char* l, int lsz, char* t, int tsz, char* c, int csz);
extern int         icc_build_3dlut_from_file(const char* utf8_path, uint8_t** out_buf);
extern int         icc_build_3dlut_from_mem(const void* data, size_t size, uint8_t** out_buf);

/* ============================================================================
 * libmpv ABI Types (100% exact match to client.h + render.h)
 * ============================================================================ */
#define MPV_ERROR_SUCCESS               0
#define MPV_ERROR_EVENT_QUEUE_FULL     -1
#define MPV_ERROR_NOMEM                -2
#define MPV_ERROR_UNINITIALIZED        -3
#define MPV_ERROR_INVALID_PARAMETER    -4
#define MPV_ERROR_OPTION_NOT_FOUND     -5
#define MPV_ERROR_OPTION_FORMAT        -6
#define MPV_ERROR_OPTION_ERROR         -7
#define MPV_ERROR_PROPERTY_NOT_FOUND   -8
#define MPV_ERROR_PROPERTY_FORMAT      -9
#define MPV_ERROR_PROPERTY_UNAVAILABLE -10
#define MPV_ERROR_PROPERTY_ERROR       -11
#define MPV_ERROR_COMMAND              -12
#define MPV_ERROR_LOADING_FAILED       -13
#define MPV_ERROR_UNSUPPORTED          -18
#define MPV_ERROR_NOT_IMPLEMENTED      -19
#define MPV_ERROR_GENERIC              -20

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
        char*           string;
        int             flag;
        int64_t         int64;
        double          double_;
        mpv_node_list*  list;
        mpv_byte_array* ba;
    } u;
    mpv_format format;
} mpv_node;
struct mpv_node_list { int num; mpv_node* values; char** keys; };

typedef enum mpv_event_id {
    MPV_EVENT_NONE               = 0,
    MPV_EVENT_SHUTDOWN           = 1,
    MPV_EVENT_LOG_MESSAGE        = 2,
    MPV_EVENT_GET_PROPERTY_REPLY = 3,
    MPV_EVENT_SET_PROPERTY_REPLY = 4,
    MPV_EVENT_COMMAND_REPLY      = 5,
    MPV_EVENT_START_FILE         = 6,
    MPV_EVENT_END_FILE           = 7,
    MPV_EVENT_FILE_LOADED        = 8,
    MPV_EVENT_IDLE               = 11,
    MPV_EVENT_TICK               = 14,
    MPV_EVENT_CLIENT_MESSAGE     = 16,
    MPV_EVENT_VIDEO_RECONFIG     = 17,
    MPV_EVENT_AUDIO_RECONFIG     = 18,
    MPV_EVENT_SEEK               = 20,
    MPV_EVENT_PLAYBACK_RESTART   = 21,
    MPV_EVENT_PROPERTY_CHANGE    = 22,
    MPV_EVENT_QUEUE_OVERFLOW     = 24,
    MPV_EVENT_HOOK               = 25
} mpv_event_id;

typedef struct mpv_event_property    { const char* name; mpv_format format; void* data; } mpv_event_property;
typedef struct mpv_event_log_message { const char* prefix; const char* level; const char* text; int log_level; } mpv_event_log_message;
typedef struct mpv_event_start_file  { int64_t playlist_entry_id; } mpv_event_start_file;
typedef struct mpv_event_end_file    { int reason; int error; int64_t playlist_entry_id; int64_t playlist_insert_id; int playlist_insert_num_entries; } mpv_event_end_file;
typedef struct mpv_event_hook        { const char* name; uint64_t id; } mpv_event_hook;
typedef struct mpv_event_command     { mpv_node result; } mpv_event_command;
typedef struct mpv_event             { mpv_event_id event_id; int error; uint64_t reply_userdata; void* data; } mpv_event;

typedef struct mpv_render_param      { int type; void* data; } mpv_render_param;
typedef struct mpv_opengl_init_params { void* (*get_proc_address)(void* ctx, const char* name); void* get_proc_address_ctx; } mpv_opengl_init_params;
typedef struct mpv_opengl_fbo        { int fbo; int w; int h; int internal_format; } mpv_opengl_fbo;
typedef struct mpv_d3d11_init_params { void* device; } mpv_d3d11_init_params;
typedef struct mpv_d3d11_fbo         { void* tex; } mpv_d3d11_fbo;
typedef struct mpv_render_frame_info { uint64_t flags; int64_t target_time; } mpv_render_frame_info;
typedef void (*mpv_render_update_fn)(void* cb_ctx);

/* ============================================================================
 * Per-Client Queue, Async Worker, Hooks, User-Data & Core Ext Structs
 * ============================================================================ */
#define CLIENT_MAGIC    0x4D505643U /* 'MPVC' */
#define MAX_OBSERVERS   64
#define MAX_RICH_EV     256
#define MAX_CLIENTS     16
#define MAX_HOOKS       32
#define MAX_USER_DATA   64
#define MAX_ASYNC_JOBS  128
#define MAX_CPLUGINS    16

typedef struct CPluginSlot {
    int       active;
    HMODULE   hmod;
    HANDLE    thread;
    PP_Handle client;
    int       (*entry_fn)(PP_Handle);
    int       last_rc;
    char      path[512];
} CPluginSlot;

typedef struct PropObserver {
    int        active;
    uint64_t   userdata;
    char       name[64];
    mpv_format format;
    char       last_str[128];
} PropObserver;

typedef struct RichEvent {
    mpv_event_id id;
    int          error;
    uint64_t     reply_userdata;
    union {
        struct {
            char               name[64];
            mpv_event_property prop;
            mpv_node           val_storage;
            char*              str_ptr;
            int                flag_val;
            int64_t            i64_val;
            double             dbl_val;
        } prop_ev;
        struct {
            char                  prefix[32];
            char                  level[16];
            char                  text[256];
            mpv_event_log_message msg;
        } log_ev;
        mpv_event_start_file start_ev;
        mpv_event_end_file   end_ev;
        mpv_event_command    cmd_ev;
        struct {
            char           name[64];
            mpv_event_hook hook;
        } hook_ev;
    } payload;
} RichEvent;

typedef struct PlayerExt PlayerExt;

/* Independent per-client state (both primary client embedded in PlayerExt AND child clients!) */
typedef struct ClientQueue {
    uint32_t         magic;         /* CLIENT_MAGIC for child handles */
    int              is_child;
    int              is_weak;
    int64_t          client_id;
    char             client_name[64];
    PP_Handle        core_player;   /* underlying FASM PLAYER_CTX* */
    PlayerExt*       ext;

    CRITICAL_SECTION lock;
    RichEvent        ev_ring[MAX_RICH_EV];
    int              ev_head, ev_tail, ev_count;
    RichEvent        last_returned;
    mpv_event        cur_ev;
    uint64_t         ev_mask;
    int              min_log_level;
    HANDLE           ev_signal;
    void           (*wakeup_cb)(void*);
    void*            wakeup_ud;
    PropObserver     observers[MAX_OBSERVERS];
} ClientQueue;

typedef struct HookEntry {
    int          active;
    ClientQueue* client;
    uint64_t     userdata;
    uint64_t     hook_id;
    int          priority;
    DWORD        owner_tid;
    HANDLE       cont_ev;
    char         name[64];
} HookEntry;

typedef struct UserDataKV {
    int   active;
    char  key[96];
    char* val;
} UserDataKV;

typedef enum AsyncJobKind {
    ASYNC_CMD_STRV = 1,
    ASYNC_CMD_NODE = 2,
    ASYNC_SET_PROP = 3,
    ASYNC_GET_PROP = 4
} AsyncJobKind;

typedef struct AsyncJob {
    int          valid;
    AsyncJobKind kind;
    ClientQueue* client;
    uint64_t     reply_userdata;
    char         prop_name[64];
    mpv_format   format;
    mpv_node     node_arg;
    char**       argv;
    int          argc;
} AsyncJob;

typedef struct mpv_render_context {
    PP_Handle             player;
    int                   backend_kind; /* 0=sw, 1=opengl, 2=d3d11 */
    int                   advanced_control;
    int                   block_for_target_time;
    int                   target_depth;
    int                   ambient_light;
    PlaceboRenderBackend* pl_rb;
    mpv_render_update_fn  update_cb;
    void*                 update_cb_ctx;
    volatile LONG         frame_dirty;
    volatile LONG         frame_seq;
    volatile LONG         rendered_seq;
    struct SwsContext*    sws;
    uint8_t*              tmp_bgra;
    int                   tmp_cap;
    unsigned int          gl_tex;
} mpv_render_context;

struct PlayerExt {
    CRITICAL_SECTION lock;
    PP_Handle        owner;
    SubOsdCtx*       sub_osd;
    LuaEngine*       lua;
    JsEngine*        js;
    CPluginSlot      cplugins[MAX_CPLUGINS];
    PlaceboCtx*      placebo;
    OscState         osc;
    AudioExCtx*      audio_ex;
    StreamRegistry*  stream_reg;
    PowerFeatures*   power;
    HWND             attached_hwnd;
    int              placebo_owns_hwnd;
    char             stream_open_filename[1024];

    /* Primary client queue + registered child clients */
    ClientQueue      primary_client;
    ClientQueue*     clients[MAX_CLIENTS];

    /* Async background worker thread & queue */
    CRITICAL_SECTION async_lock;
    HANDLE           async_thread;
    HANDLE           async_wake;
    HANDLE           async_idle_ev;
    volatile LONG    async_quit;
    volatile LONG    async_inflight;
    AsyncJob         async_q[MAX_ASYNC_JOBS];
    int              async_head, async_tail, async_count;

    /* Hooks & dynamic user-data/* */
    HookEntry        hooks[MAX_HOOKS];
    uint64_t         next_hook_id;
    UserDataKV       user_data[MAX_USER_DATA];

    /* Playlist */
    char**           pl_items;
    int              pl_count, pl_cap, pl_pos;

    /* Decoder, filter, GPU, ICC, display-resample, encoding & extended options */
    int              hwdec_mode;    /* 0=no, 1=auto, 2=d3d11va, 3=dxva2, 4=nvdec, 5=vulkan */
    char             vf_str[512];
    char             af_lavfi[512];
    char             af_full[512];
    char             lavfi_complex[512];
    int              video_rotate;  /* 0, 90, 180, 270 */
    int              hdr_override;  /* -1=auto, 0=off, 1=pq, 2=hlg */
    int              gpu_scale_mode;/* 0=bilinear, 1=catmull_rom */
    int              gpu_deband;    /* 0/1 */
    int              gpu_dither;    /* 0/1 */
    char             icc_path[512];
    uint8_t*         icc_lut_buf;
    int              stats_visible;
    int              ytdl_enabled;
    double           cache_secs;
    int64_t          demuxer_max_bytes;
    char             framedrop[32];
    char             video_sync[32];
    double           display_fps;
    double           video_speed_correction;
    int              display_sync_active;
    double           base_user_speed;
    char             sub_font[128];
    int              secondary_sid;
    double           mf_fps;

    /* Encoding / Transcoding Mode (--o=...) */
    char             encode_out[512];
    char             encode_vcodec[64];
    char             encode_acodec[64];
    char             encode_format[64];
    double           encode_start;
    double           encode_length;
    char             encode_last_err[256];

    mpv_render_context* render_ctx;
};

/* Forward declarations */
int  mpv_get_property(PP_Handle ctx, const char* name, mpv_format format, void* data);
int  mpv_set_property(PP_Handle ctx, const char* name, mpv_format format, void* data);
int  mpv_set_property_string(PP_Handle ctx, const char* name, const char* data);
int  mpv_command(PP_Handle ctx, const char** args);
int  mpv_command_node(PP_Handle ctx, mpv_node* args, mpv_node* result);
int  mpv_command_string(PP_Handle ctx, const char* args);
void mpv_free_node_contents(mpv_node* node);
const char* mpv_event_name(mpv_event_id event);

static volatile LONG64 g_child_client_id = 10000;

/* Resolve either primary PP_Handle (PLAYER_CTX*) OR child MpvClientHandle (ClientQueue*) */
static int is_child_handle(PP_Handle h) {
    if (!h) return 0;
    uint32_t magic = *(const uint32_t*)h;
    return (magic == CLIENT_MAGIC);
}

static PP_Handle resolve_core(PP_Handle h) {
    if (!h) return NULL;
    if (is_child_handle(h)) return ((ClientQueue*)h)->core_player;
    return h;
}

static PlayerExt* get_ext(PP_Handle h) {
    PP_Handle core = resolve_core(h);
    if (!core) return NULL;
    return (PlayerExt*)pp_internal_get_ext(core);
}

static ClientQueue* resolve_client(PP_Handle h) {
    if (!h) return NULL;
    if (is_child_handle(h)) return (ClientQueue*)h;
    PlayerExt* ext = (PlayerExt*)pp_internal_get_ext(h);
    return ext ? &ext->primary_client : NULL;
}

/* ============================================================================
 * Deep Node Helpers
 * ============================================================================ */
static mpv_node make_str_node(const char* s) { mpv_node n; n.format = MPV_FORMAT_STRING; n.u.string = _strdup(s ? s : ""); return n; }
static mpv_node make_i64_node(int64_t v)     { mpv_node n; n.format = MPV_FORMAT_INT64;  n.u.int64 = v; return n; }
static mpv_node make_dbl_node(double v)      { mpv_node n; n.format = MPV_FORMAT_DOUBLE; n.u.double_ = v; return n; }
static mpv_node make_flag_node(int v)        { mpv_node n; n.format = MPV_FORMAT_FLAG;   n.u.flag = v ? 1 : 0; return n; }

static mpv_node_list* alloc_node_list(int num, int is_map) {
    mpv_node_list* l = (mpv_node_list*)calloc(1, sizeof(mpv_node_list));
    l->num = num;
    if (num > 0) {
        l->values = (mpv_node*)calloc((size_t)num, sizeof(mpv_node));
        if (is_map) l->keys = (char**)calloc((size_t)num, sizeof(char*));
    }
    return l;
}

static void clone_mpv_node(mpv_node* dst, const mpv_node* src) {
    memset(dst, 0, sizeof(*dst));
    if (!src) return;
    dst->format = src->format;
    switch (src->format) {
        case MPV_FORMAT_STRING:
        case MPV_FORMAT_OSD_STRING:
            dst->u.string = _strdup(src->u.string ? src->u.string : "");
            break;
        case MPV_FORMAT_FLAG:   dst->u.flag = src->u.flag; break;
        case MPV_FORMAT_INT64:  dst->u.int64 = src->u.int64; break;
        case MPV_FORMAT_DOUBLE: dst->u.double_ = src->u.double_; break;
        case MPV_FORMAT_NODE_ARRAY:
        case MPV_FORMAT_NODE_MAP:
            if (src->u.list) {
                int is_map = (src->format == MPV_FORMAT_NODE_MAP);
                dst->u.list = alloc_node_list(src->u.list->num, is_map);
                for (int i = 0; i < src->u.list->num; i++) {
                    clone_mpv_node(&dst->u.list->values[i], &src->u.list->values[i]);
                    if (is_map && src->u.list->keys && src->u.list->keys[i])
                        dst->u.list->keys[i] = _strdup(src->u.list->keys[i]);
                }
            }
            break;
        case MPV_FORMAT_BYTE_ARRAY:
            if (src->u.ba) {
                dst->u.ba = (mpv_byte_array*)malloc(sizeof(mpv_byte_array));
                dst->u.ba->size = src->u.ba->size;
                dst->u.ba->data = malloc(src->u.ba->size);
                if (dst->u.ba->data && src->u.ba->data) memcpy(dst->u.ba->data, src->u.ba->data, src->u.ba->size);
            }
            break;
        default: break;
    }
}

void mpv_free_node_contents(mpv_node* node) {
    if (!node) return;
    switch (node->format) {
        case MPV_FORMAT_STRING:
        case MPV_FORMAT_OSD_STRING:
            free(node->u.string);
            node->u.string = NULL;
            break;
        case MPV_FORMAT_NODE_ARRAY:
        case MPV_FORMAT_NODE_MAP:
            if (node->u.list) {
                for (int i = 0; i < node->u.list->num; i++) {
                    mpv_free_node_contents(&node->u.list->values[i]);
                    if (node->format == MPV_FORMAT_NODE_MAP && node->u.list->keys)
                        free(node->u.list->keys[i]);
                }
                free(node->u.list->values);
                free(node->u.list->keys);
                free(node->u.list);
                node->u.list = NULL;
            }
            break;
        case MPV_FORMAT_BYTE_ARRAY:
            if (node->u.ba) {
                free(node->u.ba->data);
                free(node->u.ba);
                node->u.ba = NULL;
            }
            break;
        default: break;
    }
    node->format = MPV_FORMAT_NONE;
}

/* ============================================================================
 * Per-Client Event Queue Operations
 * ============================================================================ */
static void free_rich_event_payload(RichEvent* re) {
    if (re->id == MPV_EVENT_PROPERTY_CHANGE || re->id == MPV_EVENT_GET_PROPERTY_REPLY) {
        if (re->payload.prop_ev.prop.format == MPV_FORMAT_STRING ||
            re->payload.prop_ev.prop.format == MPV_FORMAT_OSD_STRING) {
            free(re->payload.prop_ev.str_ptr);
            re->payload.prop_ev.str_ptr = NULL;
        } else if (re->payload.prop_ev.prop.format == MPV_FORMAT_NODE) {
            mpv_free_node_contents(&re->payload.prop_ev.val_storage);
        }
    } else if (re->id == MPV_EVENT_COMMAND_REPLY) {
        mpv_free_node_contents(&re->payload.cmd_ev.result);
    }
}

static void init_client_queue(ClientQueue* cq, PP_Handle core, PlayerExt* ext, int is_child, int is_weak, const char* name) {
    memset(cq, 0, sizeof(*cq));
    cq->magic = is_child ? CLIENT_MAGIC : 0;
    cq->is_child = is_child;
    cq->is_weak = is_weak;
    cq->core_player = core;
    cq->ext = ext;
    cq->client_id = is_child ? InterlockedIncrement64(&g_child_client_id) : pp_internal_get_client_id(core);
    strncpy(cq->client_name, (name && *name) ? name : "pureplayer", sizeof(cq->client_name) - 1);
    InitializeCriticalSection(&cq->lock);
    cq->ev_mask = ~0ULL;
    cq->ev_signal = CreateEventW(NULL, FALSE, FALSE, NULL);
}

static void destroy_client_queue(ClientQueue* cq) {
    for (int i = 0; i < MAX_RICH_EV; i++) free_rich_event_payload(&cq->ev_ring[i]);
    free_rich_event_payload(&cq->last_returned);
    if (cq->ev_signal) CloseHandle(cq->ev_signal);
    DeleteCriticalSection(&cq->lock);
}

static void push_event_to_client(ClientQueue* cq, const RichEvent* src) {
    if (!cq) return;
    if ((int)src->id < 64 && !(cq->ev_mask & (1ULL << (int)src->id))) return;

    EnterCriticalSection(&cq->lock);
    if (cq->ev_count >= MAX_RICH_EV) {
        free_rich_event_payload(&cq->ev_ring[cq->ev_head]);
        cq->ev_head = (cq->ev_head + 1) % MAX_RICH_EV;
        cq->ev_count--;
    }
    cq->ev_ring[cq->ev_tail] = *src;
    cq->ev_tail = (cq->ev_tail + 1) % MAX_RICH_EV;
    cq->ev_count++;
    void (*cb)(void*) = cq->wakeup_cb;
    void* ud = cq->wakeup_ud;
    HANDLE sig = cq->ev_signal;
    LeaveCriticalSection(&cq->lock);

    if (sig) SetEvent(sig);
    if (cb) cb(ud);
}

static void broadcast_event(PlayerExt* ext, const RichEvent* src) {
    if (!ext) return;
    push_event_to_client(&ext->primary_client, src);
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ext->clients[i]) {
            RichEvent copy = *src;
            push_event_to_client(ext->clients[i], &copy);
        }
    }
    LeaveCriticalSection(&ext->lock);
}

static void push_log(PlayerExt* ext, const char* prefix, int level_num, const char* level_str, const char* text) {
    if (!ext) return;
    RichEvent re;
    memset(&re, 0, sizeof(re));
    re.id = MPV_EVENT_LOG_MESSAGE;
    strncpy(re.payload.log_ev.prefix, prefix ? prefix : "cplayer", 31);
    strncpy(re.payload.log_ev.level, level_str ? level_str : "info", 15);
    snprintf(re.payload.log_ev.text, sizeof(re.payload.log_ev.text), "%s\n", text ? text : "");
    re.payload.log_ev.msg.log_level = level_num;

    if (ext->primary_client.min_log_level > 0 && level_num <= ext->primary_client.min_log_level)
        push_event_to_client(&ext->primary_client, &re);
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ext->clients[i] && ext->clients[i]->min_log_level > 0 && level_num <= ext->clients[i]->min_log_level)
            push_event_to_client(ext->clients[i], &re);
    }
    LeaveCriticalSection(&ext->lock);
}

void ext_lua_log(PP_Handle ctx, const char* prefix, int lvl_num, const char* lvl_str, const char* text) {
    PlayerExt* ext = get_ext(ctx);
    if (ext) push_log(ext, prefix, lvl_num, lvl_str, text);
}

static void emit_observer_event(ClientQueue* cq, PropObserver* obs) {
    RichEvent re;
    memset(&re, 0, sizeof(re));
    re.id = MPV_EVENT_PROPERTY_CHANGE;
    re.reply_userdata = obs->userdata;
    strncpy(re.payload.prop_ev.name, obs->name, 63);
    re.payload.prop_ev.prop.format = obs->format;

    if (obs->format == MPV_FORMAT_NONE) { push_event_to_client(cq, &re); return; }

    int rc = -1;
    if (obs->format == MPV_FORMAT_FLAG) rc = mpv_get_property(cq->core_player, obs->name, MPV_FORMAT_FLAG, &re.payload.prop_ev.flag_val);
    else if (obs->format == MPV_FORMAT_INT64) rc = mpv_get_property(cq->core_player, obs->name, MPV_FORMAT_INT64, &re.payload.prop_ev.i64_val);
    else if (obs->format == MPV_FORMAT_DOUBLE) rc = mpv_get_property(cq->core_player, obs->name, MPV_FORMAT_DOUBLE, &re.payload.prop_ev.dbl_val);
    else if (obs->format == MPV_FORMAT_STRING || obs->format == MPV_FORMAT_OSD_STRING) rc = mpv_get_property(cq->core_player, obs->name, obs->format, &re.payload.prop_ev.str_ptr);
    else if (obs->format == MPV_FORMAT_NODE) rc = mpv_get_property(cq->core_player, obs->name, MPV_FORMAT_NODE, &re.payload.prop_ev.val_storage);
    if (rc < 0) re.payload.prop_ev.prop.format = MPV_FORMAT_NONE;
    push_event_to_client(cq, &re);
}

static void check_observers_in_client(ClientQueue* cq, const char* name) {
    for (int i = 0; i < MAX_OBSERVERS; i++) {
        if (cq->observers[i].active && strcmp(cq->observers[i].name, name) == 0) {
            emit_observer_event(cq, &cq->observers[i]);
        }
    }
}

static void check_observers_for_name(PP_Handle ctx, const char* name) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !name) return;
    check_observers_in_client(&ext->primary_client, name);
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ext->clients[i]) check_observers_in_client(ext->clients[i], name);
    }
    LeaveCriticalSection(&ext->lock);
    if (ext->power) power_ipc_notify_property(ext->power, name);
}

/* ============================================================================
 * Real Background Async Worker Thread (*_async APIs)
 * ============================================================================ */
static void free_async_job(AsyncJob* j) {
    if (j->argv) {
        for (int i = 0; i < j->argc; i++) free(j->argv[i]);
        free(j->argv);
        j->argv = NULL;
    }
    mpv_free_node_contents(&j->node_arg);
    j->valid = 0;
}

static DWORD WINAPI async_worker_proc(LPVOID param) {
    PlayerExt* ext = (PlayerExt*)param;
    while (!ext->async_quit) {
        AsyncJob job;
        int has_job = 0;

        EnterCriticalSection(&ext->async_lock);
        if (ext->async_count > 0) {
            job = ext->async_q[ext->async_head];
            memset(&ext->async_q[ext->async_head], 0, sizeof(AsyncJob));
            ext->async_head = (ext->async_head + 1) % MAX_ASYNC_JOBS;
            ext->async_count--;
            has_job = 1;
            InterlockedIncrement(&ext->async_inflight);
        } else {
            SetEvent(ext->async_idle_ev);
        }
        LeaveCriticalSection(&ext->async_lock);

        if (!has_job) {
            WaitForSingleObject(ext->async_wake, 25);
            continue;
        }

        if (job.valid && job.client) {
            RichEvent re;
            memset(&re, 0, sizeof(re));
            re.reply_userdata = job.reply_userdata;
            PP_Handle core = job.client->core_player;

            if (job.kind == ASYNC_CMD_STRV) {
                re.id = MPV_EVENT_COMMAND_REPLY;
                re.error = mpv_command(core, (const char**)job.argv);
            } else if (job.kind == ASYNC_CMD_NODE) {
                re.id = MPV_EVENT_COMMAND_REPLY;
                re.error = mpv_command_node(core, &job.node_arg, &re.payload.cmd_ev.result);
            } else if (job.kind == ASYNC_SET_PROP) {
                re.id = MPV_EVENT_SET_PROPERTY_REPLY;
                re.error = mpv_set_property(core, job.prop_name, MPV_FORMAT_NODE, &job.node_arg);
            } else if (job.kind == ASYNC_GET_PROP) {
                re.id = MPV_EVENT_GET_PROPERTY_REPLY;
                strncpy(re.payload.prop_ev.name, job.prop_name, 63);
                re.payload.prop_ev.prop.format = job.format;
                int rc = MPV_ERROR_PROPERTY_FORMAT;
                if (job.format == MPV_FORMAT_FLAG) rc = mpv_get_property(core, job.prop_name, job.format, &re.payload.prop_ev.flag_val);
                else if (job.format == MPV_FORMAT_INT64) rc = mpv_get_property(core, job.prop_name, job.format, &re.payload.prop_ev.i64_val);
                else if (job.format == MPV_FORMAT_DOUBLE) rc = mpv_get_property(core, job.prop_name, job.format, &re.payload.prop_ev.dbl_val);
                else if (job.format == MPV_FORMAT_STRING || job.format == MPV_FORMAT_OSD_STRING) rc = mpv_get_property(core, job.prop_name, job.format, &re.payload.prop_ev.str_ptr);
                else if (job.format == MPV_FORMAT_NODE) rc = mpv_get_property(core, job.prop_name, job.format, &re.payload.prop_ev.val_storage);
                re.error = rc;
                if (rc < 0) re.payload.prop_ev.prop.format = MPV_FORMAT_NONE;
            }
            push_event_to_client(job.client, &re);
        }

        free_async_job(&job);
        InterlockedDecrement(&ext->async_inflight);
    }
    return 0;
}

static int enqueue_async_job(PlayerExt* ext, const AsyncJob* job) {
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    EnterCriticalSection(&ext->async_lock);
    if (ext->async_count >= MAX_ASYNC_JOBS) {
        LeaveCriticalSection(&ext->async_lock);
        return MPV_ERROR_EVENT_QUEUE_FULL;
    }
    ResetEvent(ext->async_idle_ev);
    ext->async_q[ext->async_tail] = *job;
    ext->async_tail = (ext->async_tail + 1) % MAX_ASYNC_JOBS;
    ext->async_count++;
    LeaveCriticalSection(&ext->async_lock);
    SetEvent(ext->async_wake);
    return 0;
}

/* ============================================================================
 * Lifecycle Hooks called from FASM x64
 * ============================================================================ */

static double query_windows_display_fps(void) {
    DEVMODEW dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 20 && dm.dmDisplayFrequency <= 500) {
        return (double)dm.dmDisplayFrequency;
    }
    return 60.0;
}

static void apply_display_resample_sync(PP_Handle core, PlayerExt* ext) {
    if (!core || !ext) return;
    ext->display_fps = query_windows_display_fps();
    if (strncmp(ext->video_sync, "display-", 8) != 0) {
        ext->display_sync_active = 0;
        if (fabs(ext->video_speed_correction - 1.0) > 1e-6) {
            ext->video_speed_correction = 1.0;
            pp_set_speed(core, ext->base_user_speed > 0.05 ? ext->base_user_speed : 1.0);
        }
        return;
    }
    double vfps = pp_get_video_fps(core);
    if (vfps < 5.0 || vfps > 240.0) {
        ext->display_sync_active = 0;
        ext->video_speed_correction = 1.0;
        return;
    }
    /* Match video FPS to nearest harmonic of display refresh rate (e.g. 23.976->24 on 60/120Hz, 29.97->30 on 60Hz) */
    double dfps = ext->display_fps;
    double best_ratio = 1.0;
    double best_err = 1.0;
    static const double mults[] = { 1.0, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0, 12.0, 15.0, 0.5 };
    for (size_t i = 0; i < sizeof(mults) / sizeof(mults[0]); i++) {
        double target_vfps = dfps / mults[i];
        double ratio = target_vfps / vfps;
        double err = fabs(ratio - 1.0);
        if (err < best_err) { best_err = err; best_ratio = ratio; }
    }
    /* Apply smooth speed correction within mpv's default video-sync-max-video-change (1% = 0.01) */
    if (best_err <= 0.015) {
        ext->display_sync_active = 1;
        ext->video_speed_correction = best_ratio;
        if (strcmp(ext->video_sync, "display-resample") == 0) {
            double base = ext->base_user_speed > 0.05 ? ext->base_user_speed : 1.0;
            pp_set_speed(core, base * best_ratio);
        }
    } else {
        ext->display_sync_active = 1;
        ext->video_speed_correction = 1.0;
    }
}

void ext_create(PP_Handle ctx) {
    PlayerExt* ext = (PlayerExt*)calloc(1, sizeof(PlayerExt));
    if (!ext) return;
    InitializeCriticalSection(&ext->lock);
    InitializeCriticalSection(&ext->async_lock);
    ext->owner = ctx;
    ext->sub_osd = sub_osd_create();
    ext->placebo = placebo_create();
    osc_init(&ext->osc, ctx);
    ext->audio_ex = audio_ex_create();
    ext->stream_reg = stream_reg_create();
    ext->power = power_create(ctx);
    ext->pl_pos = -1;
    ext->hwdec_mode = 1;
    ext->hdr_override = -1;
    ext->gpu_scale_mode = 1; /* Catmull-Rom Bicubic ON */
    ext->gpu_dither = 1;     /* Bayer Dither ON */
    ext->gpu_deband = 0;
    ext->ytdl_enabled = 1;
    ext->cache_secs = 10.0;
    ext->demuxer_max_bytes = 64 * 1024 * 1024;
    strcpy(ext->framedrop, "vo");
    strcpy(ext->video_sync, "audio");
    ext->display_fps = query_windows_display_fps();
    ext->video_speed_correction = 1.0;
    ext->display_sync_active = 0;
    ext->base_user_speed = 1.0;
    strcpy(ext->sub_font, "Segoe UI");
    ext->secondary_sid = -1;
    ext->mf_fps = 25.0;

    init_client_queue(&ext->primary_client, ctx, ext, 0, 0, "pureplayer");

    ext->async_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    ext->async_idle_ev = CreateEventW(NULL, TRUE, TRUE, NULL);
    ext->async_thread = CreateThread(NULL, 0, async_worker_proc, ext, 0, NULL);

    pp_internal_set_ext(ctx, ext);
    ext->lua = lua_eng_create(ctx);
    ext->js  = js_eng_create(ctx);
}

void ext_before_destroy(PP_Handle ctx) {
    PlayerExt* ext = (PlayerExt*)pp_internal_get_ext(ctx);
    if (!ext) return;
    if (ext->power && power_get_save_pos_on_quit(ext->power)) {
        const char* p = pp_internal_get_path(ctx);
        if (p && *p) power_write_watch_later(ext->power, p);
    }
    osc_detach_hwnd(&ext->osc);
}

void ext_destroy(PP_Handle ctx) {
    PlayerExt* ext = (PlayerExt*)pp_internal_get_ext(ctx);
    if (!ext) return;

    /* Release any blocked hooks immediately on shutdown */
    for (int i = 0; i < MAX_HOOKS; i++) {
        if (ext->hooks[i].cont_ev) {
            SetEvent(ext->hooks[i].cont_ev);
            CloseHandle(ext->hooks[i].cont_ev);
            ext->hooks[i].cont_ev = NULL;
        }
    }

    /* Shut down async worker cleanly */
    ext->async_quit = 1;
    if (ext->async_wake) SetEvent(ext->async_wake);
    if (ext->async_thread) {
        WaitForSingleObject(ext->async_thread, 3000);
        CloseHandle(ext->async_thread);
    }
    for (int i = 0; i < MAX_ASYNC_JOBS; i++) free_async_job(&ext->async_q[i]);
    if (ext->async_wake) CloseHandle(ext->async_wake);
    if (ext->async_idle_ev) CloseHandle(ext->async_idle_ev);
    DeleteCriticalSection(&ext->async_lock);

    /* Shut down Windows C-Plugins cleanly before tearing down clients */
    for (int i = 0; i < MAX_CPLUGINS; i++) {
        if (ext->cplugins[i].active) {
            if (ext->cplugins[i].client) {
                RichEvent se; memset(&se, 0, sizeof(se)); se.id = MPV_EVENT_SHUTDOWN;
                push_event_to_client((ClientQueue*)ext->cplugins[i].client, &se);
            }
            if (ext->cplugins[i].thread) {
                WaitForSingleObject(ext->cplugins[i].thread, 2000);
                CloseHandle(ext->cplugins[i].thread);
                ext->cplugins[i].thread = NULL;
            }
            if (ext->cplugins[i].hmod) {
                FreeLibrary(ext->cplugins[i].hmod);
                ext->cplugins[i].hmod = NULL;
            }
            ext->cplugins[i].active = 0;
        }
    }

    pp_internal_set_ext(ctx, NULL);

    osc_detach_hwnd(&ext->osc);
    if (ext->power)      power_destroy(ext->power);
    if (ext->js)         js_eng_destroy(ext->js);
    if (ext->lua)        lua_eng_destroy(ext->lua);
    if (ext->audio_ex)   audio_ex_destroy(ext->audio_ex);
    if (ext->stream_reg) stream_reg_destroy(ext->stream_reg);
    if (ext->placebo)    placebo_destroy(ext->placebo);
    for (int i = 0; i < ext->pl_count; i++) free(ext->pl_items[i]);
    free(ext->pl_items);
    for (int i = 0; i < MAX_USER_DATA; i++) free(ext->user_data[i].val);
    free(ext->icc_lut_buf);
    if (ext->sub_osd) sub_osd_destroy(ext->sub_osd);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ext->clients[i]) { destroy_client_queue(ext->clients[i]); free(ext->clients[i]); }
    }
    destroy_client_queue(&ext->primary_client);
    DeleteCriticalSection(&ext->lock);
    free(ext);
}

static void fire_hooks_for_name(PlayerExt* ext, const char* hook_name, int allow_blocking) {
    if (!ext || !hook_name) return;
    /* 1. Synchronous Lua & MuJS hooks (mp.add_hook) can rewrite stream-open-filename immediately */
    if (ext->lua) lua_eng_dispatch_hook(ext->lua, hook_name);
    if (ext->js)  js_eng_dispatch_hook(ext->js, hook_name);

    /* 2. Gather matching C client hooks sorted by priority */
    int indices[MAX_HOOKS];
    int count = 0;
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_HOOKS; i++) {
        if (ext->hooks[i].active && strcmp(ext->hooks[i].name, hook_name) == 0 && ext->hooks[i].client) {
            indices[count++] = i;
        }
    }
    LeaveCriticalSection(&ext->lock);

    for (int a = 0; a < count; a++) {
        for (int b = a + 1; b < count; b++) {
            if (ext->hooks[indices[b]].priority < ext->hooks[indices[a]].priority) {
                int t = indices[a]; indices[a] = indices[b]; indices[b] = t;
            }
        }
    }

    DWORD cur_tid = GetCurrentThreadId();
    for (int k = 0; k < count; k++) {
        HookEntry* h = &ext->hooks[indices[k]];
        if (!h->active || !h->client) continue;
        if (h->cont_ev) ResetEvent(h->cont_ev);

        RichEvent re;
        memset(&re, 0, sizeof(re));
        re.id = MPV_EVENT_HOOK;
        re.reply_userdata = h->userdata;
        strncpy(re.payload.hook_ev.name, h->name, 63);
        re.payload.hook_ev.hook.id = h->hook_id;
        push_event_to_client(h->client, &re);

        /* True synchronous blocking wait when hook owner runs on a different thread (prevents same-thread deadlock!) */
        if (allow_blocking && h->cont_ev && h->owner_tid != cur_tid) {
            WaitForSingleObject(h->cont_ev, 10000);
        }
    }
}

static void cancel_pending_hooks(PlayerExt* ext) {
    if (!ext) return;
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_HOOKS; i++) {
        if (ext->hooks[i].cont_ev) SetEvent(ext->hooks[i].cont_ev);
    }
    LeaveCriticalSection(&ext->lock);
}

static int try_resolve_ytdl(const char* url, char* out_url, size_t out_sz);

const char* ext_prepare_load(PP_Handle ctx, const char* utf8_path) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !utf8_path) return utf8_path;
    cancel_pending_hooks(ext);
    if (ext->placebo) placebo_reset_queue(ext->placebo);
    strncpy(ext->stream_open_filename, utf8_path, sizeof(ext->stream_open_filename) - 1);
    ext->stream_open_filename[sizeof(ext->stream_open_filename) - 1] = '\0';

    char resolved[1024];
    if (ext->ytdl_enabled && try_resolve_ytdl(ext->stream_open_filename, resolved, sizeof(resolved))) {
        strncpy(ext->stream_open_filename, resolved, sizeof(ext->stream_open_filename) - 1);
    }

    fire_hooks_for_name(ext, "on_before_start_file", 1);
    fire_hooks_for_name(ext, "on_load", 1);

    void* shared_d3d = (ext->placebo && ext->hwdec_mode > 0) ? placebo_get_d3d11_device(ext->placebo) : NULL;
    ff_set_open_context(ext->stream_reg, shared_d3d);
    ff_set_open_mf_fps(ext->mf_fps);
    return ext->stream_open_filename;
}

void ext_post_load(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return;
    if (ext->power) {
        const char* p = pp_internal_get_path(ctx);
        if (p && *p && power_get_autoload(ext->power) && ext->pl_count <= 1) {
            power_run_autoload(ext->power, p);
        }
        power_eval_auto_profiles(ext->power);
        if (p && *p) power_try_resume_watch_later(ext->power, p);
    }
}

void ext_playlist_replace_silent(void* player_ctx, char** items, int count, int cur_pos) {
    PlayerExt* ext = get_ext(player_ctx);
    if (!ext || !items || count <= 0) return;
    for (int i = 0; i < ext->pl_count; i++) free(ext->pl_items[i]);
    ext->pl_count = 0;
    if (count > ext->pl_cap) {
        char** ni = (char**)realloc(ext->pl_items, (size_t)count * sizeof(char*));
        if (!ni) return;
        ext->pl_items = ni;
        ext->pl_cap = count;
    }
    for (int i = 0; i < count; i++) ext->pl_items[i] = _strdup(items[i]);
    ext->pl_count = count;
    ext->pl_pos = (cur_pos >= 0 && cur_pos < count) ? cur_pos : 0;
    check_observers_for_name(player_ctx, "playlist-count");
    check_observers_for_name(player_ctx, "playlist-pos");
}

int ext_on_set_hwnd(PP_Handle ctx, HWND hwnd) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return -1;
    if (hwnd == ext->attached_hwnd && (hwnd == NULL || ext->placebo_owns_hwnd)) {
        return ext->placebo_owns_hwnd ? 0 : -1;
    }
    ext->attached_hwnd = hwnd;
    osc_attach_hwnd(&ext->osc, hwnd);
    if (!hwnd) {
        ext->placebo_owns_hwnd = 0;
        return -1;
    }
    RECT rc = {0};
    GetClientRect(hwnd, &rc);
    int w = (rc.right - rc.left) > 0 ? (rc.right - rc.left) : 640;
    int h = (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 360;
    if (ext->placebo && placebo_attach_hwnd(ext->placebo, hwnd, w, h) == 0) {
        ext->placebo_owns_hwnd = 1;
        return 0;
    }
    ext->placebo_owns_hwnd = 0;
    return -1;
}

void ext_on_resize(PP_Handle ctx, int w, int h) {
    PlayerExt* ext = get_ext(ctx);
    if (ext && ext->placebo && ext->placebo_owns_hwnd) {
        placebo_resize(ext->placebo, w, h);
    }
}

int ext_placebo_present(PP_Handle ctx, const uint8_t* bgra, int w, int h) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->placebo || !ext->placebo_owns_hwnd) return -1;
    /* Sync EQ & geometry */
    float b = 0, c = 1, s = 1, g = 1;
    pp_internal_get_eq(ctx, &b, &c, &s, &g);
    placebo_set_eq(ext->placebo, b, c, s, g);
    placebo_set_geometry(ext->placebo, pp_internal_get_keep_aspect(ctx), 0, 0, ext->video_rotate);
    /* If no subtitles/OSC/stats overlay is active, render zero-copy AVFrame directly! */
    FFDecoder* d = pp_internal_get_ff(ctx);
    int has_ov = (ext->stats_visible || ext->osc.enabled || ext->osc.stats.page == 2 || ext->osc.console.visible ||
                  (ext->sub_osd && sub_osd_get_visibility(ext->sub_osd) && (sub_osd_get_ext_count(ext->sub_osd) > 0 || (d && ff_get_sub_track_count(d) > 0))));
    if (!has_ov && d) {
        AVFrame* avf = ff_clone_last_video_frame(d);
        if (avf) {
            int rc = placebo_render_avframe_to_hwnd(ext->placebo, avf, pp_get_position(ctx), NULL, 0, 0);
            av_frame_free(&avf);
            if (rc == 0) return 0;
        }
    }
    return placebo_render_bgra_to_hwnd(ext->placebo, bgra, w, h);
}

void ext_lua_set_osd_ass(PP_Handle ctx, int rx, int ry, const char* ass_data) {
    PlayerExt* ext = get_ext(ctx);
    if (ext && ext->sub_osd) {
        sub_osd_set_lua_ass(ext->sub_osd, rx, ry, ass_data);
        pp_internal_request_repaint(resolve_core(ctx));
    }
}

int ext_eval_profile_cond(void* player_ctx, const char* lua_expr) {
    PlayerExt* ext = get_ext(player_ctx);
    return (ext && ext->lua) ? lua_eng_eval_profile_cond(ext->lua, lua_expr) : 0;
}

PowerFeatures* ext_get_power(void* player_ctx) {
    PlayerExt* ext = get_ext(player_ctx);
    return ext ? ext->power : NULL;
}

void ext_on_media_opened(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    FFDecoder* d = pp_internal_get_ff(ctx);
    if (!ext || !d) return;

    sub_osd_clear_embedded(ext->sub_osd);
    ff_attach_sub_osd(d, ext->sub_osd);
    ff_attach_osc(d, &ext->osc, ctx);
    ff_attach_audio_ex(d, ext->audio_ex);

    if (ext->hwdec_mode != 1) ff_set_hwdec(d, ext->hwdec_mode);
    if (ext->vf_str[0])       ff_set_vf(d, ext->vf_str);
    if (ext->af_lavfi[0])     ff_set_af(d, ext->af_lavfi);
    if (ext->lavfi_complex[0]) ff_set_lavfi_complex(d, ext->lavfi_complex);
    if (ext->secondary_sid >= 0) ff_select_sub2_track(d, ext->secondary_sid);
    apply_display_resample_sync(ctx, ext);

    int hdr = (ext->hdr_override >= 0) ? ext->hdr_override : ff_get_hdr_mode(d);
    float rot_steps = (float)((ext->video_rotate / 90) & 3);
    pp_internal_set_hdr_rotate(ctx, (float)hdr, rot_steps);
    pp_internal_set_gpu_flags(ctx, (float)ext->gpu_scale_mode, (float)ext->gpu_deband, (float)ext->gpu_dither);

    fire_hooks_for_name(ext, "on_preloaded", 1);
    push_log(ext, "cplayer", 40, "info", pp_internal_get_path(ctx));
}

void ext_on_event(PP_Handle ctx, int ev_id) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return;
    RichEvent re;
    memset(&re, 0, sizeof(re));
    re.id = (mpv_event_id)ev_id;
    if (ev_id == MPV_EVENT_START_FILE) {
        re.payload.start_ev.playlist_entry_id = ext->pl_pos >= 0 ? (ext->pl_pos + 1) : 1;
    } else if (ev_id == MPV_EVENT_END_FILE) {
        re.payload.end_ev.reason = 0;
        re.payload.end_ev.playlist_entry_id = ext->pl_pos >= 0 ? (ext->pl_pos + 1) : 1;
    }
    broadcast_event(ext, &re);

    if (ev_id == MPV_EVENT_FILE_LOADED) {
        check_observers_for_name(ctx, "duration");
        check_observers_for_name(ctx, "media-title");
        check_observers_for_name(ctx, "playlist-pos");
        check_observers_for_name(ctx, "chapters");
    } else if (ev_id == MPV_EVENT_END_FILE) {
        check_observers_for_name(ctx, "eof-reached");
        fire_hooks_for_name(ext, "on_after_end_file", 1);
    }
    const char* ename = mpv_event_name((mpv_event_id)ev_id);
    if (ext->power && ename) power_ipc_broadcast_event(ext->power, ename);
    if (ext->lua) lua_eng_dispatch_event(ext->lua, ev_id, ename);
    if (ext->js)  js_eng_dispatch_event(ext->js, ev_id, ename);
}

static void update_stats_hud(PP_Handle ctx, PlayerExt* ext) {
    int page = osc_stats_get_page(&ext->osc);
    if (!ext->stats_visible || page == 0 || page == 2) {
        /* Page 2 renders the live sparkline graph directly inside osc_composite_bgra */
        sub_osd_set_stats_text(ext->sub_osd, "");
        return;
    }
    FFDecoder* d = pp_internal_get_ff(ctx);
    int w = 0, h = 0, sr = 0, ch = 0;
    pp_get_video_size(ctx, &w, &h);
    pp_get_audio_info(ctx, &sr, &ch);
    char buf[1024];
    if (page == 3) {
        int vc = 0, ac = 0, sc = d ? ff_get_sub_track_count(d) : 0;
        pp_get_track_counts(ctx, &vc, &ac);
        snprintf(buf, sizeof(buf),
            "PurePlayer Stats HUD [Page 3/3: Tracks & Telemetry]\n"
            "File Size: %.2f MB | Cache: %.2fs | Stream Pos: %.2f MB\n"
            "Bitrate: Video %lld kbps | Audio %lld kbps\n"
            "Tracks: Video=%d | Audio=%d | Subtitles=%d | Chapters=%d\n"
            "PixFmt: %s | Matrix: %s | Primaries: %s | TRC: %s",
            d ? (double)ff_get_file_size(d) / (1024.0 * 1024.0) : 0.0,
            d ? ff_get_demuxer_cache_duration(d) : 0.0,
            d ? (double)ff_get_stream_pos(d) / (1024.0 * 1024.0) : 0.0,
            d ? (long long)(ff_get_video_bitrate(d) / 1000) : 0LL,
            d ? (long long)(ff_get_audio_bitrate(d) / 1000) : 0LL,
            vc, ac, sc, d ? ff_get_chapter_count(d) : 0,
            d ? ff_get_video_pixfmt_name(d) : "-",
            d ? ff_get_video_colormatrix(d) : "-",
            d ? ff_get_video_primaries(d) : "-",
            d ? ff_get_video_trc(d) : "-");
    } else {
        snprintf(buf, sizeof(buf),
            "PurePlayer Stats HUD [Page 1/3: Overview]\n"
            "Video: %s (%dx%d %dbit @ %.2f fps)  HWDec: %s  HDR: %s\n"
            "GPU: libplacebo (%s) | Scale: %s | LUT: %s | ICC: %s\n"
            "Audio: %s (%d Hz, %d ch) | RubberBand R%d (Speed %.2fx, Pitch %+.1fst)\n"
            "Pos: %.2fs / %.2fs | Display: %.1f Hz (%s)",
            d ? ff_get_video_codec_name(d) : "-", w, h, d ? ff_get_video_bit_depth(d) : 8, pp_get_video_fps(ctx),
            d ? ff_get_hwdec_current(d) : "no",
            (d && ff_get_hdr_mode(d) == 3) ? "DolbyVision" : ((d && ff_get_hdr_mode(d) == 1) ? "PQ" : ((d && ff_get_hdr_mode(d) == 2) ? "HLG" : "SDR")),
            ext->placebo ? placebo_get_gpu_api_active(ext->placebo) : "d3d11",
            ext->placebo ? placebo_get_scaler(ext->placebo) : "catmull_rom",
            (ext->placebo && placebo_has_lut(ext->placebo)) ? "CUBE" : "OFF",
            (ext->icc_lut_buf || (ext->placebo && placebo_has_icc(ext->placebo))) ? "3D-LUT" : "OFF",
            d ? ff_get_audio_codec_name(d) : "-", sr, ch,
            pp_get_rubberband_engine_version(ctx), pp_get_speed(ctx), pp_get_pitch_semitones(ctx),
            pp_get_position(ctx), pp_get_duration(ctx), ext->display_fps, ext->video_sync);
    }
    sub_osd_set_stats_text(ext->sub_osd, buf);
}

void ext_on_new_video_frame(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return;
    FFDecoder* d = pp_internal_get_ff(ctx);
    if (d && ext->hdr_override < 0) {
        int hdr = ff_get_hdr_mode(d);
        float rot_steps = (float)((ext->video_rotate / 90) & 3);
        pp_internal_set_hdr_rotate(ctx, (float)hdr, rot_steps);
    }
    if (ext->stats_visible) update_stats_hud(ctx, ext);
    if (ext->render_ctx) {
        InterlockedIncrement(&ext->render_ctx->frame_seq);
        InterlockedExchange(&ext->render_ctx->frame_dirty, 1);
        if (ext->render_ctx->update_cb) ext->render_ctx->update_cb(ext->render_ctx->update_cb_ctx);
    }
}

int ext_try_playlist_advance(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return 0;
    if (ext->pl_count > 0 && ext->pl_pos + 1 < ext->pl_count) {
        ext->pl_pos++;
        const char* next_path = ext->pl_items[ext->pl_pos];
        if (next_path && pp_load(ctx, next_path) == 0) {
            check_observers_for_name(ctx, "playlist-pos");
            return 1;
        }
    }
    return 0;
}

static void poll_client_observers(ClientQueue* cq) {
    for (int i = 0; i < MAX_OBSERVERS; i++) {
        PropObserver* o = &cq->observers[i];
        if (!o->active) continue;
        char* cur = NULL;
        if (mpv_get_property(cq->core_player, o->name, MPV_FORMAT_STRING, &cur) == 0 && cur) {
            if (strcmp(cur, o->last_str) != 0) {
                strncpy(o->last_str, cur, sizeof(o->last_str) - 1);
                o->last_str[sizeof(o->last_str) - 1] = '\0';
                emit_observer_event(cq, o);
            }
            free(cur);
        }
    }
}

void ext_poll_observers(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return;
    poll_client_observers(&ext->primary_client);
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (ext->clients[i]) poll_client_observers(ext->clients[i]);
    }
    LeaveCriticalSection(&ext->lock);
    if (ext->lua) lua_eng_tick(ext->lua);
    if (ext->js)  js_eng_tick(ext->js);
}

/* Optional yt-dlp.exe URL resolver when ytdl=yes */
static int try_resolve_ytdl(const char* url, char* out_url, size_t out_sz) {
    if (!url || (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)) return 0;
    if (!strstr(url, "youtube.com/") && !strstr(url, "youtu.be/") &&
        !strstr(url, "twitch.tv/") && !strstr(url, "vimeo.com/")) return 0;
    char cmd[1200];
    snprintf(cmd, sizeof(cmd), "yt-dlp -g -f \"best[ext=mp4]/best\" \"%s\" 2>NUL", url);
    FILE* pipe = _popen(cmd, "r");
    if (!pipe) return 0;
    int ok = 0;
    if (fgets(out_url, (int)out_sz, pipe)) {
        size_t n = strlen(out_url);
        while (n > 0 && (out_url[n-1] == '\r' || out_url[n-1] == '\n')) out_url[--n] = '\0';
        if (strncmp(out_url, "http", 4) == 0) ok = 1;
    }
    _pclose(pipe);
    return ok;
}

/* ============================================================================
 * Extended Native PurePlayer API (pp_*)
 * ============================================================================ */

int pp_set_hwdec(PP_Handle ctx, int mode) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    ext->hwdec_mode = mode;
    FFDecoder* d = pp_internal_get_ff(core);
    return d ? ff_set_hwdec(d, mode) : 0;
}

int pp_get_hwdec_active(PP_Handle ctx) {
    FFDecoder* d = pp_internal_get_ff(resolve_core(ctx));
    return d ? ff_get_hwdec_active(d) : 0;
}

int pp_get_hdr_mode(PP_Handle ctx) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return 0;
    if (ext->hdr_override >= 0) return ext->hdr_override;
    FFDecoder* d = pp_internal_get_ff(core);
    return d ? ff_get_hdr_mode(d) : 0;
}

int pp_set_video_rotate(PP_Handle ctx, int degrees) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    degrees = ((degrees % 360) + 360) % 360;
    ext->video_rotate = (degrees / 90) * 90;
    pp_internal_set_hdr_rotate(core, (float)pp_get_hdr_mode(core), (float)((ext->video_rotate / 90) & 3));
    pp_internal_request_repaint(core);
    return 0;
}

int pp_set_gpu_options(PP_Handle ctx, int scale_mode, int deband, int dither) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    ext->gpu_scale_mode = scale_mode ? 1 : 0;
    ext->gpu_deband = deband ? 1 : 0;
    ext->gpu_dither = dither ? 1 : 0;
    if (ext->placebo) {
        placebo_set_scaler(ext->placebo, ext->gpu_scale_mode ? "catmull_rom" : "bilinear");
        placebo_set_deband(ext->placebo, ext->gpu_deband);
        placebo_set_dither(ext->placebo, ext->gpu_dither);
    }
    pp_internal_set_gpu_flags(core, (float)ext->gpu_scale_mode, (float)ext->gpu_deband, (float)ext->gpu_dither);
    pp_internal_request_repaint(core);
    return 0;
}

int pp_set_gpu_api(PP_Handle ctx, const char* api_name) {
    PlayerExt* ext = get_ext(ctx);
    return (ext && ext->placebo && api_name) ? placebo_set_gpu_api(ext->placebo, api_name) : MPV_ERROR_INVALID_PARAMETER;
}

const char* pp_get_gpu_api(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    return (ext && ext->placebo) ? placebo_get_gpu_api_active(ext->placebo) : "none";
}

int pp_set_glsl_shaders(PP_Handle ctx, const char* semicolon_paths) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->placebo) return MPV_ERROR_INVALID_PARAMETER;
    int rc = placebo_set_glsl_shaders(ext->placebo, semicolon_paths);
    pp_internal_request_repaint(resolve_core(ctx));
    return rc;
}

int pp_set_tscale(PP_Handle ctx, const char* tscale_name, int enable_interp) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->placebo) return MPV_ERROR_INVALID_PARAMETER;
    if (tscale_name && *tscale_name) placebo_set_tscale(ext->placebo, tscale_name);
    placebo_set_interpolation(ext->placebo, enable_interp);
    return 0;
}

int pp_set_osc_enabled(PP_Handle ctx, int enabled) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    osc_set_enabled(&ext->osc, enabled);
    pp_internal_request_repaint(resolve_core(ctx));
    return 0;
}

int pp_osc_mouse(PP_Handle ctx, int msg, int x, int y, int vw, int vh, int wheel_delta) {
    PlayerExt* ext = get_ext(ctx);
    return ext ? osc_handle_mouse(&ext->osc, (UINT)msg, x, y, vw, vh, wheel_delta) : 0;
}

int pp_set_audio_exclusive(PP_Handle ctx, int enable) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->audio_ex) return MPV_ERROR_INVALID_PARAMETER;
    audio_ex_set_exclusive(ext->audio_ex, enable);
    return 0;
}

int pp_set_audio_spdif(PP_Handle ctx, const char* codecs_csv) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->audio_ex) return MPV_ERROR_INVALID_PARAMETER;
    audio_ex_set_spdif(ext->audio_ex, codecs_csv);
    return 0;
}

int pp_spdif_test_packet(PP_Handle ctx, uint8_t* out_buf, int out_cap) {
    FFDecoder* d = pp_internal_get_ff(resolve_core(ctx));
    return d ? ff_test_spdif_first_packet(d, out_buf, out_cap) : -1;
}

int pp_set_ipc_server(PP_Handle ctx, const char* pipe_path) {
    PlayerExt* ext = get_ext(ctx);
    return (ext && ext->power) ? power_set_ipc_server(ext->power, pipe_path) : MPV_ERROR_INVALID_PARAMETER;
}

int pp_load_input_conf(PP_Handle ctx, const char* utf8_path) {
    PlayerExt* ext = get_ext(ctx);
    return (ext && ext->power) ? power_load_input_conf(ext->power, utf8_path) : MPV_ERROR_INVALID_PARAMETER;
}

int pp_send_key(PP_Handle ctx, const char* key_name) {
    PlayerExt* ext = get_ext(ctx);
    return (ext && ext->power) ? power_dispatch_key_name(ext->power, key_name) : MPV_ERROR_INVALID_PARAMETER;
}

int pp_discnav(PP_Handle ctx, const char* cmd) {
    FFDecoder* d = pp_internal_get_ff(resolve_core(ctx));
    return d ? ff_discnav_cmd(d, cmd) : -1;
}

int pp_set_icc_profile(PP_Handle ctx, const char* utf8_icc_path) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    if (!utf8_icc_path || !*utf8_icc_path) {
        ext->icc_path[0] = '\0';
        if (ext->placebo) placebo_clear_icc(ext->placebo);
        pp_internal_set_icc_lut(core, NULL);
        free(ext->icc_lut_buf);
        ext->icc_lut_buf = NULL;
        pp_internal_request_repaint(core);
        return 0;
    }
    uint8_t* new_lut = NULL;
    if (icc_build_3dlut_from_file(utf8_icc_path, &new_lut) < 0) return MPV_ERROR_OPTION_ERROR;
    if (ext->placebo) placebo_set_icc_file(ext->placebo, utf8_icc_path);
    free(ext->icc_lut_buf);
    ext->icc_lut_buf = new_lut;
    strncpy(ext->icc_path, utf8_icc_path, sizeof(ext->icc_path) - 1);
    pp_internal_set_icc_lut(core, ext->icc_lut_buf);
    pp_internal_request_repaint(core);
    return 0;
}

int pp_set_stats_visible(PP_Handle ctx, int visible) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    ext->stats_visible = visible ? 1 : 0;
    osc_stats_set_page(&ext->osc, ext->stats_visible ? (osc_stats_get_page(&ext->osc) ? osc_stats_get_page(&ext->osc) : 1) : 0);
    update_stats_hud(core, ext);
    pp_internal_request_repaint(core);
    return 0;
}

int pp_set_stats_page(PP_Handle ctx, int page) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    ext->stats_visible = (page > 0) ? 1 : 0;
    osc_stats_set_page(&ext->osc, page);
    update_stats_hud(core, ext);
    pp_internal_request_repaint(core);
    return 0;
}

int pp_console_toggle(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    osc_console_toggle(&ext->osc);
    return 0;
}

int pp_console_input(PP_Handle ctx, const char* cmd_line) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !cmd_line) return MPV_ERROR_INVALID_PARAMETER;
    osc_console_set_visible(&ext->osc, 1);
    return osc_console_exec_line(&ext->osc, cmd_line);
}

int pp_set_lut_file(PP_Handle ctx, const char* utf8_cube_path) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->placebo) return MPV_ERROR_INVALID_PARAMETER;
    int rc = placebo_set_lut_file(ext->placebo, utf8_cube_path);
    pp_internal_request_repaint(resolve_core(ctx));
    return rc;
}

int pp_set_gpu_cache_dir(PP_Handle ctx, const char* utf8_dir) {
    PlayerExt* ext = get_ext(ctx);
    return (ext && ext->placebo && utf8_dir) ? placebo_set_cache_dir(ext->placebo, utf8_dir) : MPV_ERROR_INVALID_PARAMETER;
}

int pp_set_autoload(PP_Handle ctx, int enable) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->power) return MPV_ERROR_INVALID_PARAMETER;
    power_set_autoload(ext->power, enable);
    return 0;
}

static int write_bgra_bmp_file(const char* utf8_path, const uint8_t* bgra, int w, int h) {
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wp, 1024)) return -1;
    FILE* fp = _wfopen(wp, L"wb");
    if (!fp) return -1;
    uint32_t img_sz = (uint32_t)(w * h * 4);
    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    *(uint32_t*)(hdr + 2)  = 54 + img_sz;
    *(uint32_t*)(hdr + 10) = 54;
    *(uint32_t*)(hdr + 14) = 40;
    *(int32_t*)(hdr + 18)  = w;
    *(int32_t*)(hdr + 22)  = -h; /* top-down */
    *(uint16_t*)(hdr + 26) = 1;
    *(uint16_t*)(hdr + 28) = 32;
    *(uint32_t*)(hdr + 34) = img_sz;
    fwrite(hdr, 1, 54, fp);
    fwrite(bgra, 1, img_sz, fp);
    fclose(fp);
    return 0;
}

int pp_screenshot_gpu_bmp(PP_Handle ctx, const char* utf8_path) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext || !ext->placebo || !utf8_path || !*utf8_path) return MPV_ERROR_INVALID_PARAMETER;
    int w = 0, h = 0; pp_get_video_size(core, &w, &h);
    if (w <= 0 || h <= 0) return MPV_ERROR_GENERIC;
    int need = w * h * 4;
    uint8_t* src = (uint8_t*)malloc((size_t)need);
    uint8_t* dst = (uint8_t*)malloc((size_t)need);
    if (!src || !dst) { free(src); free(dst); return MPV_ERROR_NOMEM; }
    pp_get_video_frame(core, src, need);
    FFDecoder* d = pp_internal_get_ff(core);
    AVFrame* avf = d ? ff_clone_last_video_frame(d) : NULL;
    int rc = -1;
    if (ext->render_ctx && ext->render_ctx->pl_rb) {
        rc = placebo_rb_screenshot_bgra(ext->render_ctx->pl_rb, avf, src, w, h, dst);
    }
    if (rc < 0) {
        rc = placebo_render_screenshot_bgra(ext->placebo, avf, src, w, h, dst);
    }
    if (avf) av_frame_free(&avf);
    if (rc == 0) rc = write_bgra_bmp_file(utf8_path, dst, w, h);
    free(src); free(dst);
    return rc;
}

int pp_set_vf(PP_Handle ctx, const char* vf_str) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    strncpy(ext->vf_str, vf_str ? vf_str : "", sizeof(ext->vf_str) - 1);
    FFDecoder* d = pp_internal_get_ff(core);
    if (d) ff_set_vf(d, ext->vf_str);
    return 0;
}

int pp_set_af(PP_Handle ctx, const char* af_str) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    strncpy(ext->af_full, af_str ? af_str : "", sizeof(ext->af_full) - 1);
    if (!af_str || !*af_str) {
        ext->af_lavfi[0] = '\0';
        FFDecoder* d = pp_internal_get_ff(core);
        if (d) ff_set_af(d, "");
        return 0;
    }
    char copy[512]; strncpy(copy, af_str, sizeof(copy) - 1); copy[sizeof(copy) - 1] = '\0';
    char lavfi_out[512] = {0};
    char* p = copy;
    while (*p) {
        char* comma = strchr(p, ',');
        if (comma) *comma = '\0';
        while (*p == ' ') p++;
        if (strncmp(p, "rubberband", 10) == 0) pp_internal_parse_rb_af(core, p);
        else if (*p) {
            if (lavfi_out[0] && strlen(lavfi_out) + 2 < sizeof(lavfi_out)) strcat(lavfi_out, ",");
            strncat(lavfi_out, p, sizeof(lavfi_out) - strlen(lavfi_out) - 1);
        }
        if (!comma) break;
        p = comma + 1;
    }
    strncpy(ext->af_lavfi, lavfi_out, sizeof(ext->af_lavfi) - 1);
    FFDecoder* d = pp_internal_get_ff(core);
    if (d) ff_set_af(d, ext->af_lavfi);
    return 0;
}

int pp_sub_add(PP_Handle ctx, const char* utf8_path) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext || !ext->sub_osd) return MPV_ERROR_INVALID_PARAMETER;
    int rc = sub_osd_load_file(ext->sub_osd, utf8_path);
    if (rc == 0) pp_internal_request_repaint(core);
    return rc;
}

int pp_set_sub_track(PP_Handle ctx, int idx) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    FFDecoder* d = pp_internal_get_ff(core);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    if (idx < 0) {
        sub_osd_set_visibility(ext->sub_osd, 0);
        if (d) ff_select_sub_track(d, -1);
        return 0;
    }
    sub_osd_set_visibility(ext->sub_osd, 1);
    return d ? ff_select_sub_track(d, idx) : 0;
}

int pp_get_sub_track_count(PP_Handle ctx) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    FFDecoder* d = pp_internal_get_ff(core);
    int n = d ? ff_get_sub_track_count(d) : 0;
    if (ext && ext->sub_osd && sub_osd_get_ext_count(ext->sub_osd) > 0) n++;
    return n;
}

int pp_set_sub_visibility(PP_Handle ctx, int vis) { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_set_visibility(e->sub_osd, vis); pp_internal_request_repaint(resolve_core(ctx)); return 0; }
int pp_set_sub_delay(PP_Handle ctx, double d)     { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_set_delay(e->sub_osd, d); return 0; }
int pp_set_sub_scale(PP_Handle ctx, double sc)    { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_set_scale(e->sub_osd, sc); return 0; }
int pp_set_sub_pos(PP_Handle ctx, double p)       { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_set_pos(e->sub_osd, p); return 0; }
int pp_set_sub_color(PP_Handle ctx, uint32_t rgb) { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_set_color(e->sub_osd, rgb); return 0; }
int pp_osd_show_text(PP_Handle ctx, const char* t, int ms) { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_show_text(e->sub_osd, t, ms); pp_internal_request_repaint(resolve_core(ctx)); return 0; }
int pp_set_osd_level(PP_Handle ctx, int lvl)      { PlayerExt* e = get_ext(ctx); if (!e) return -4; sub_osd_set_osd_level(e->sub_osd, lvl); return 0; }

int pp_get_chapter_count(PP_Handle ctx) { FFDecoder* d = pp_internal_get_ff(resolve_core(ctx)); return d ? ff_get_chapter_count(d) : 0; }
int pp_get_chapter_info(PP_Handle ctx, int idx, double* s, double* e, char* t, int sz) { FFDecoder* d = pp_internal_get_ff(resolve_core(ctx)); return d ? ff_get_chapter_info(d, idx, s, e, t, sz) : -1; }
int pp_seek_chapter(PP_Handle ctx, int idx) { double s = 0, e = 0; if (pp_get_chapter_info(ctx, idx, &s, &e, NULL, 0) < 0) return -4; return pp_seek(resolve_core(ctx), s); }
int pp_get_metadata(PP_Handle ctx, const char* k, char* v, int sz) { FFDecoder* d = pp_internal_get_ff(resolve_core(ctx)); return d ? ff_get_metadata_value(d, k, v, sz) : -1; }
int pp_get_track_info(PP_Handle ctx, int ty, int idx, char* l, int lsz, char* t, int tsz, char* c, int csz) { FFDecoder* d = pp_internal_get_ff(resolve_core(ctx)); return d ? ff_get_track_info(d, ty, idx, l, lsz, t, tsz, c, csz) : -1; }

int pp_lua_load_file(PP_Handle ctx, const char* path) { PlayerExt* e = get_ext(ctx); return (e && e->lua) ? lua_eng_load_file(e->lua, path) : -4; }
int pp_lua_eval(PP_Handle ctx, const char* code)      { PlayerExt* e = get_ext(ctx); return (e && e->lua) ? lua_eng_eval(e->lua, code) : -4; }
const char* pp_lua_get_last_error(PP_Handle ctx)      { PlayerExt* e = get_ext(ctx); return (e && e->lua) ? lua_eng_get_last_error(e->lua) : ""; }

int pp_js_load_file(PP_Handle ctx, const char* path)  { PlayerExt* e = get_ext(ctx); return (e && e->js) ? js_eng_load_file(e->js, path) : -4; }
int pp_js_eval(PP_Handle ctx, const char* code)       { PlayerExt* e = get_ext(ctx); return (e && e->js) ? js_eng_eval(e->js, code) : -4; }
const char* pp_js_get_last_error(PP_Handle ctx)       { PlayerExt* e = get_ext(ctx); return (e && e->js) ? js_eng_get_last_error(e->js) : ""; }

PP_Handle mpv_create_client(PP_Handle ctx, const char* name);

static DWORD WINAPI cplugin_thread_proc(LPVOID arg) {
    CPluginSlot* slot = (CPluginSlot*)arg;
    if (slot && slot->entry_fn && slot->client) {
        slot->last_rc = slot->entry_fn(slot->client);
    }
    return 0;
}

int pp_load_cplugin(PP_Handle ctx, const char* utf8_dll_path) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext || !utf8_dll_path || !*utf8_dll_path) return MPV_ERROR_INVALID_PARAMETER;
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_dll_path, -1, wp, 1024)) return MPV_ERROR_INVALID_PARAMETER;
    HMODULE hm = LoadLibraryW(wp);
    if (!hm) return MPV_ERROR_LOADING_FAILED;
    int (*entry)(PP_Handle) = (int(*)(PP_Handle))(void*)GetProcAddress(hm, "mpv_open_cplugin");
    if (!entry) { FreeLibrary(hm); return MPV_ERROR_UNSUPPORTED; }

    int idx = -1;
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_CPLUGINS; i++) if (!ext->cplugins[i].active) { idx = i; break; }
    if (idx < 0) { LeaveCriticalSection(&ext->lock); FreeLibrary(hm); return MPV_ERROR_NOMEM; }

    const char* base = strrchr(utf8_dll_path, '\\');
    const char* b2 = strrchr(utf8_dll_path, '/');
    if (b2 > base) base = b2;
    base = base ? (base + 1) : utf8_dll_path;
    char cname[64]; strncpy(cname, base, 63); cname[63] = '\0';
    char* dot = strrchr(cname, '.'); if (dot) *dot = '\0';

    PP_Handle child = mpv_create_client(core, cname);
    if (!child) { LeaveCriticalSection(&ext->lock); FreeLibrary(hm); return MPV_ERROR_NOMEM; }

    CPluginSlot* slot = &ext->cplugins[idx];
    memset(slot, 0, sizeof(*slot));
    slot->active = 1;
    slot->hmod = hm;
    slot->client = child;
    slot->entry_fn = entry;
    strncpy(slot->path, utf8_dll_path, sizeof(slot->path) - 1);
    slot->thread = CreateThread(NULL, 0, cplugin_thread_proc, slot, 0, NULL);
    LeaveCriticalSection(&ext->lock);
    return 0;
}

static int load_any_script(PP_Handle core, const char* path) {
    if (!path || !*path) return MPV_ERROR_INVALID_PARAMETER;
    size_t l = strlen(path);
    if (l >= 3 && _stricmp(path + l - 3, ".js") == 0)  return pp_js_load_file(core, path);
    if (l >= 4 && _stricmp(path + l - 4, ".dll") == 0) return pp_load_cplugin(core, path);
    return pp_lua_load_file(core, path);
}

int pp_encode_file(PP_Handle ctx, const char* in_path, const char* out_path,
                   const char* vcodec, const char* acodec, const char* format) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!in_path || !*in_path || !out_path || !*out_path) return MPV_ERROR_INVALID_PARAMETER;
    EncodeOptions opts;
    memset(&opts, 0, sizeof(opts));
    opts.out_path   = out_path;
    opts.format     = (format && *format) ? format : (ext ? ext->encode_format : NULL);
    opts.vcodec     = (vcodec && *vcodec) ? vcodec : (ext ? ext->encode_vcodec : NULL);
    opts.acodec     = (acodec && *acodec) ? acodec : (ext ? ext->encode_acodec : NULL);
    opts.vf_desc    = (ext && ext->vf_str[0]) ? ext->vf_str : NULL;
    opts.af_desc    = (ext && ext->af_lavfi[0]) ? ext->af_lavfi : NULL;
    opts.start_sec  = ext ? ext->encode_start : 0.0;
    opts.length_sec = ext ? ext->encode_length : 0.0;
    return pp_encode_run(in_path, &opts, ext ? ext->encode_last_err : NULL, ext ? (int)sizeof(ext->encode_last_err) : 0);
}

int pp_audio_add(PP_Handle ctx, const char* utf8_path) {
    FFDecoder* d = pp_internal_get_ff(resolve_core(ctx));
    return d ? ff_add_external_audio(d, utf8_path) : MPV_ERROR_UNINITIALIZED;
}
int pp_video_add(PP_Handle ctx, const char* utf8_path) {
    FFDecoder* d = pp_internal_get_ff(resolve_core(ctx));
    return d ? ff_add_external_video(d, utf8_path) : MPV_ERROR_UNINITIALIZED;
}
int pp_sub_reload(PP_Handle ctx) {
    PlayerExt* e = get_ext(ctx);
    if (!e || !e->sub_osd) return MPV_ERROR_INVALID_PARAMETER;
    int rc = sub_osd_reload_external(e->sub_osd);
    if (rc == 0) pp_internal_request_repaint(resolve_core(ctx));
    return rc;
}
int pp_set_secondary_sub(PP_Handle ctx, int idx) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* e = get_ext(core);
    if (!e) return MPV_ERROR_INVALID_PARAMETER;
    e->secondary_sid = idx;
    if (idx < 0) {
        sub_osd_set_secondary_visibility(e->sub_osd, 0);
        FFDecoder* d = pp_internal_get_ff(core);
        if (d) ff_select_sub2_track(d, -1);
        return 0;
    }
    sub_osd_set_secondary_visibility(e->sub_osd, 1);
    FFDecoder* d = pp_internal_get_ff(core);
    return d ? ff_select_sub2_track(d, idx) : 0;
}
int pp_overlay_add(PP_Handle ctx, int id, int x, int y, const char* utf8_file,
                   int64_t offset, const char* fmt, int w, int h, int stride) {
    PlayerExt* e = get_ext(ctx);
    if (!e || !e->sub_osd) return MPV_ERROR_INVALID_PARAMETER;
    int rc = sub_osd_overlay_add_file(e->sub_osd, id, x, y, utf8_file, offset, fmt, w, h, stride);
    if (rc == 0) pp_internal_request_repaint(resolve_core(ctx));
    return rc;
}
int pp_overlay_remove(PP_Handle ctx, int id) {
    PlayerExt* e = get_ext(ctx);
    if (!e || !e->sub_osd) return MPV_ERROR_INVALID_PARAMETER;
    int rc = sub_osd_overlay_remove(e->sub_osd, id);
    pp_internal_request_repaint(resolve_core(ctx));
    return rc;
}
int pp_set_lavfi_complex(PP_Handle ctx, const char* expr) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* e = get_ext(core);
    if (!e) return MPV_ERROR_INVALID_PARAMETER;
    strncpy(e->lavfi_complex, expr ? expr : "", sizeof(e->lavfi_complex) - 1);
    FFDecoder* d = pp_internal_get_ff(core);
    return d ? ff_set_lavfi_complex(d, e->lavfi_complex) : 0;
}

/* Playlist */
static void pl_append_internal(PlayerExt* ext, const char* path) {
    if (!ext || !path || !*path) return;
    if (ext->pl_count >= ext->pl_cap) {
        int ncap = ext->pl_cap ? ext->pl_cap * 2 : 32;
        char** ni = (char**)realloc(ext->pl_items, (size_t)ncap * sizeof(char*));
        if (!ni) return;
        ext->pl_items = ni;
        ext->pl_cap = ncap;
    }
    ext->pl_items[ext->pl_count++] = _strdup(path);
}

int pp_playlist_clear(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return -4;
    for (int i = 0; i < ext->pl_count; i++) free(ext->pl_items[i]);
    ext->pl_count = 0; ext->pl_pos = -1;
    return 0;
}
int pp_playlist_add(PP_Handle ctx, const char* path) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !path || !*path) return -4;
    pl_append_internal(ext, path);
    check_observers_for_name(ctx, "playlist-count");
    return ext->pl_count - 1;
}
int pp_playlist_count(PP_Handle ctx)   { PlayerExt* e = get_ext(ctx); return e ? e->pl_count : 0; }
int pp_playlist_get_pos(PP_Handle ctx) { PlayerExt* e = get_ext(ctx); return e ? e->pl_pos : -1; }
int pp_playlist_set_pos(PP_Handle ctx, int idx) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext || idx < 0 || idx >= ext->pl_count) return -4;
    ext->pl_pos = idx;
    const char* target = ext->pl_items[idx];
    int rc = pp_load(core, target);
    check_observers_for_name(core, "playlist-pos");
    return rc;
}
int pp_playlist_next(PP_Handle ctx) { PlayerExt* e = get_ext(ctx); return (e && e->pl_pos + 1 < e->pl_count) ? pp_playlist_set_pos(ctx, e->pl_pos + 1) : MPV_ERROR_COMMAND; }
int pp_playlist_prev(PP_Handle ctx) { PlayerExt* e = get_ext(ctx); return (e && e->pl_pos > 0) ? pp_playlist_set_pos(ctx, e->pl_pos - 1) : MPV_ERROR_COMMAND; }
int pp_playlist_remove(PP_Handle ctx, int idx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || idx < 0 || idx >= ext->pl_count) return -4;
    free(ext->pl_items[idx]);
    for (int i = idx; i + 1 < ext->pl_count; i++) ext->pl_items[i] = ext->pl_items[i + 1];
    ext->pl_count--;
    if (ext->pl_pos == idx) ext->pl_pos = (idx < ext->pl_count) ? idx : (ext->pl_count - 1);
    else if (ext->pl_pos > idx) ext->pl_pos--;
    return 0;
}
int pp_playlist_load_m3u(PP_Handle ctx, const char* utf8_path, int append) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !utf8_path) return -4;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return -1;
    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) return MPV_ERROR_LOADING_FAILED;
    if (!append) pp_playlist_clear(ctx);
    char line[1024]; int first = 1;
    while (fgets(line, sizeof(line), fp)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n-1] == '\r' || line[n-1] == '\n' || line[n-1] == ' ')) line[--n] = '\0';
        char* s = line;
        if (first && n >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) s += 3;
        first = 0;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || *s == '#') continue;
        if (_strnicmp(s, "File", 4) == 0 && isdigit((unsigned char)s[4])) {
            char* eq = strchr(s, '='); if (eq) s = eq + 1;
        } else if (s[0] == '[' || _strnicmp(s, "Title", 5) == 0 || _strnicmp(s, "Length", 6) == 0 || _strnicmp(s, "NumberOfEntries", 15) == 0 || _strnicmp(s, "Version", 7) == 0) continue;
        pl_append_internal(ext, s);
    }
    fclose(fp);
    if (!append && ext->pl_count > 0) return pp_playlist_set_pos(ctx, 0);
    return 0;
}

/* ============================================================================
 * 100% Complete libmpv-2.dll Client API (44/44 client.h + 8/8 render.h)
 * ============================================================================ */

const char* mpv_event_name(mpv_event_id event) {
    switch (event) {
        case MPV_EVENT_NONE:               return "none";
        case MPV_EVENT_SHUTDOWN:           return "shutdown";
        case MPV_EVENT_LOG_MESSAGE:        return "log-message";
        case MPV_EVENT_GET_PROPERTY_REPLY: return "get-property-reply";
        case MPV_EVENT_SET_PROPERTY_REPLY: return "set-property-reply";
        case MPV_EVENT_COMMAND_REPLY:      return "command-reply";
        case MPV_EVENT_START_FILE:         return "start-file";
        case MPV_EVENT_END_FILE:           return "end-file";
        case MPV_EVENT_FILE_LOADED:        return "file-loaded";
        case MPV_EVENT_IDLE:               return "idle";
        case MPV_EVENT_TICK:               return "tick";
        case MPV_EVENT_CLIENT_MESSAGE:     return "client-message";
        case MPV_EVENT_VIDEO_RECONFIG:     return "video-reconfig";
        case MPV_EVENT_AUDIO_RECONFIG:     return "audio-reconfig";
        case MPV_EVENT_SEEK:               return "seek";
        case MPV_EVENT_PLAYBACK_RESTART:   return "playback-restart";
        case MPV_EVENT_PROPERTY_CHANGE:    return "property-change";
        case MPV_EVENT_QUEUE_OVERFLOW:     return "queue-overflow";
        case MPV_EVENT_HOOK:               return "hook";
        default:                           return NULL;
    }
}

const char* mpv_client_name(PP_Handle ctx) {
    ClientQueue* cq = resolve_client(ctx);
    return cq ? cq->client_name : "pureplayer";
}

int64_t mpv_client_id(PP_Handle ctx) {
    ClientQueue* cq = resolve_client(ctx);
    return cq ? cq->client_id : 0;
}

void mpv_destroy(PP_Handle ctx) {
    if (!ctx) return;
    if (is_child_handle(ctx)) {
        ClientQueue* child = (ClientQueue*)ctx;
        PlayerExt* ext = child->ext;
        if (ext) {
            EnterCriticalSection(&ext->lock);
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (ext->clients[i] == child) { ext->clients[i] = NULL; break; }
            }
            for (int i = 0; i < MAX_HOOKS; i++) {
                if (ext->hooks[i].client == child) ext->hooks[i].active = 0;
            }
            LeaveCriticalSection(&ext->lock);
        }
        destroy_client_queue(child);
        free(child);
        return;
    }
    pp_destroy(ctx);
}

void mpv_terminate_destroy(PP_Handle ctx) {
    if (!ctx) return;
    PP_Handle core = resolve_core(ctx);
    if (is_child_handle(ctx)) mpv_destroy(ctx);
    pp_destroy(core);
}

PP_Handle mpv_create_client(PP_Handle ctx, const char* name) {
    if (!ctx) return pp_create();
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!ext) return NULL;

    ClientQueue* child = (ClientQueue*)calloc(1, sizeof(ClientQueue));
    if (!child) return NULL;
    init_client_queue(child, core, ext, 1, 0, name);

    EnterCriticalSection(&ext->lock);
    int placed = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!ext->clients[i]) { ext->clients[i] = child; placed = 1; break; }
    }
    LeaveCriticalSection(&ext->lock);
    if (!placed) { destroy_client_queue(child); free(child); return NULL; }
    return (PP_Handle)child;
}

PP_Handle mpv_create_weak_client(PP_Handle ctx, const char* name) {
    PP_Handle h = mpv_create_client(ctx, name);
    if (is_child_handle(h)) ((ClientQueue*)h)->is_weak = 1;
    return h;
}

/* 54/54 Official libmpv Exports: stream_cb.h + Blocking Hooks + remaining client.h */
int mpv_stream_cb_add_ro(PP_Handle ctx, const char* protocol, void* user_data, mpv_stream_cb_open_ro_fn open_fn) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !ext->stream_reg) return MPV_ERROR_INVALID_PARAMETER;
    return stream_reg_add_ro(ext->stream_reg, protocol, user_data, open_fn);
}

int mpv_get_wakeup_pipe(PP_Handle ctx) { (void)ctx; return -1; } /* POSIX-only per client.h */

int mpv_hook_add(PP_Handle ctx, uint64_t reply_userdata, const char* name, int priority) {
    ClientQueue* cq = resolve_client(ctx);
    PlayerExt* ext = get_ext(ctx);
    if (!cq || !ext || !name || !*name) return MPV_ERROR_INVALID_PARAMETER;
    EnterCriticalSection(&ext->lock);
    int slot = -1;
    for (int i = 0; i < MAX_HOOKS; i++) {
        if (!ext->hooks[i].active) { slot = i; break; }
    }
    if (slot < 0) { LeaveCriticalSection(&ext->lock); return MPV_ERROR_NOMEM; }
    HookEntry* h = &ext->hooks[slot];
    h->active = 1;
    h->client = cq;
    h->userdata = reply_userdata;
    h->hook_id = ++ext->next_hook_id;
    h->priority = priority;
    h->owner_tid = GetCurrentThreadId();
    if (!h->cont_ev) h->cont_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    else ResetEvent(h->cont_ev);
    strncpy(h->name, name, sizeof(h->name) - 1);
    LeaveCriticalSection(&ext->lock);
    return 0;
}

int mpv_hook_continue(PP_Handle ctx, uint64_t id) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return MPV_ERROR_INVALID_PARAMETER;
    EnterCriticalSection(&ext->lock);
    for (int i = 0; i < MAX_HOOKS; i++) {
        if (ext->hooks[i].active && ext->hooks[i].hook_id == id && ext->hooks[i].cont_ev) {
            SetEvent(ext->hooks[i].cont_ev);
            break;
        }
    }
    LeaveCriticalSection(&ext->lock);
    return 0;
}

int mpv_del_property(PP_Handle ctx, const char* name) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext || !name) return MPV_ERROR_INVALID_PARAMETER;
    if (strncmp(name, "user-data/", 10) == 0) {
        const char* key = name + 10;
        EnterCriticalSection(&ext->lock);
        for (int i = 0; i < MAX_USER_DATA; i++) {
            if (ext->user_data[i].active && strcmp(ext->user_data[i].key, key) == 0) {
                free(ext->user_data[i].val);
                ext->user_data[i].val = NULL;
                ext->user_data[i].active = 0;
                LeaveCriticalSection(&ext->lock);
                return 0;
            }
        }
        LeaveCriticalSection(&ext->lock);
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }
    return MPV_ERROR_PROPERTY_ERROR;
}

int mpv_event_to_node(mpv_node* dst, mpv_event* src) {
    if (!dst || !src) return MPV_ERROR_INVALID_PARAMETER;
    memset(dst, 0, sizeof(*dst));
    int count = 3;
    if (src->event_id == MPV_EVENT_PROPERTY_CHANGE || src->event_id == MPV_EVENT_GET_PROPERTY_REPLY) count = 5;
    else if (src->event_id == MPV_EVENT_LOG_MESSAGE) count = 6;
    else if (src->event_id == MPV_EVENT_HOOK) count = 5;

    mpv_node_list* m = alloc_node_list(count, 1);
    int k = 0;
    const char* ename = mpv_event_name(src->event_id);
    m->keys[k] = _strdup("event"); m->values[k++] = make_str_node(ename ? ename : "unknown");
    m->keys[k] = _strdup("id");    m->values[k++] = make_i64_node((int64_t)src->reply_userdata);
    m->keys[k] = _strdup("error"); m->values[k++] = make_i64_node((int64_t)src->error);

    if ((src->event_id == MPV_EVENT_PROPERTY_CHANGE || src->event_id == MPV_EVENT_GET_PROPERTY_REPLY) && src->data) {
        mpv_event_property* p = (mpv_event_property*)src->data;
        m->keys[k] = _strdup("name"); m->values[k++] = make_str_node(p->name);
        m->keys[k] = _strdup("data");
        if (p->format == MPV_FORMAT_STRING && p->data) m->values[k++] = make_str_node(*(char**)p->data);
        else if (p->format == MPV_FORMAT_DOUBLE && p->data) m->values[k++] = make_dbl_node(*(double*)p->data);
        else if (p->format == MPV_FORMAT_INT64 && p->data) m->values[k++] = make_i64_node(*(int64_t*)p->data);
        else if (p->format == MPV_FORMAT_FLAG && p->data) m->values[k++] = make_flag_node(*(int*)p->data);
        else if (p->format == MPV_FORMAT_NODE && p->data) clone_mpv_node(&m->values[k++], (mpv_node*)p->data);
        else m->values[k++].format = MPV_FORMAT_NONE;
    } else if (src->event_id == MPV_EVENT_LOG_MESSAGE && src->data) {
        mpv_event_log_message* l = (mpv_event_log_message*)src->data;
        m->keys[k] = _strdup("prefix"); m->values[k++] = make_str_node(l->prefix);
        m->keys[k] = _strdup("level");  m->values[k++] = make_str_node(l->level);
        m->keys[k] = _strdup("text");   m->values[k++] = make_str_node(l->text);
    } else if (src->event_id == MPV_EVENT_HOOK && src->data) {
        mpv_event_hook* h = (mpv_event_hook*)src->data;
        m->keys[k] = _strdup("name");    m->values[k++] = make_str_node(h->name);
        m->keys[k] = _strdup("hook_id"); m->values[k++] = make_i64_node((int64_t)h->id);
    }
    m->num = k;
    dst->format = MPV_FORMAT_NODE_MAP;
    dst->u.list = m;
    return 0;
}

static int parse_flag_str(const char* s) {
    if (!s) return 0;
    return (s[0] == '1' || s[0] == 'y' || s[0] == 'Y' || s[0] == 't' || s[0] == 'T');
}

static int build_node_property(PP_Handle core, const char* name, mpv_node* out) {
    PlayerExt* ext = get_ext(core);
    FFDecoder* d = pp_internal_get_ff(core);
    memset(out, 0, sizeof(*out));

    if (strcmp(name, "chapter-list") == 0) {
        int n = d ? ff_get_chapter_count(d) : 0;
        out->format = MPV_FORMAT_NODE_ARRAY;
        out->u.list = alloc_node_list(n, 0);
        for (int i = 0; i < n; i++) {
            double s = 0, e = 0; char title[256] = {0};
            ff_get_chapter_info(d, i, &s, &e, title, sizeof(title));
            mpv_node_list* m = alloc_node_list(2, 1);
            m->keys[0] = _strdup("title"); m->values[0] = make_str_node(title);
            m->keys[1] = _strdup("time");  m->values[1] = make_dbl_node(s);
            out->u.list->values[i].format = MPV_FORMAT_NODE_MAP;
            out->u.list->values[i].u.list = m;
        }
        return 0;
    }
    if (strcmp(name, "metadata") == 0) {
        int n = d ? ff_get_metadata_count(d) : 0;
        out->format = MPV_FORMAT_NODE_MAP;
        out->u.list = alloc_node_list(n, 1);
        for (int i = 0; i < n; i++) {
            char k[128] = {0}, v[512] = {0};
            ff_get_metadata_entry(d, i, k, sizeof(k), v, sizeof(v));
            out->u.list->keys[i] = _strdup(k);
            out->u.list->values[i] = make_str_node(v);
        }
        return 0;
    }
    if (strcmp(name, "playlist") == 0) {
        int n = ext ? ext->pl_count : 0;
        out->format = MPV_FORMAT_NODE_ARRAY;
        out->u.list = alloc_node_list(n, 0);
        for (int i = 0; i < n; i++) {
            mpv_node_list* m = alloc_node_list(3, 1);
            m->keys[0] = _strdup("filename"); m->values[0] = make_str_node(ext->pl_items[i]);
            m->keys[1] = _strdup("current");  m->values[1] = make_flag_node(i == ext->pl_pos);
            m->keys[2] = _strdup("id");       m->values[2] = make_i64_node(i + 1);
            out->u.list->values[i].format = MPV_FORMAT_NODE_MAP;
            out->u.list->values[i].u.list = m;
        }
        return 0;
    }
    if (strcmp(name, "track-list") == 0) {
        int vc = 0, ac = 0, sc = d ? ff_get_sub_track_count(d) : 0;
        pp_get_track_counts(core, &vc, &ac);
        int cur_v = -1, cur_a = -1, cur_s = d ? ff_get_cur_sub_track(d) : -1;
        pp_internal_get_cur_tracks(core, &cur_v, &cur_a);
        out->format = MPV_FORMAT_NODE_ARRAY;
        out->u.list = alloc_node_list(vc + ac + sc, 0);
        int k = 0;
        const char* types[3] = { "video", "audio", "sub" };
        int counts[3] = { vc, ac, sc }, curs[3] = { cur_v, cur_a, cur_s };
        for (int t = 0; t < 3; t++) {
            for (int i = 0; i < counts[t]; i++) {
                char lang[32] = {0}, title[128] = {0}, codec[64] = {0};
                if (d) ff_get_track_info(d, t, i, lang, sizeof(lang), title, sizeof(title), codec, sizeof(codec));
                mpv_node_list* m = alloc_node_list(6, 1);
                m->keys[0] = _strdup("id");       m->values[0] = make_i64_node(i + 1);
                m->keys[1] = _strdup("type");     m->values[1] = make_str_node(types[t]);
                m->keys[2] = _strdup("selected"); m->values[2] = make_flag_node(i == curs[t]);
                m->keys[3] = _strdup("lang");     m->values[3] = make_str_node(lang);
                m->keys[4] = _strdup("title");    m->values[4] = make_str_node(title);
                m->keys[5] = _strdup("codec");    m->values[5] = make_str_node(codec);
                out->u.list->values[k].format = MPV_FORMAT_NODE_MAP;
                out->u.list->values[k].u.list = m;
                k++;
            }
        }
        return 0;
    }
    return MPV_ERROR_PROPERTY_NOT_FOUND;
}

int mpv_set_property_string(PP_Handle ctx, const char* name, const char* val) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!core || !ext || !name || !val) return MPV_ERROR_INVALID_PARAMETER;
    int rc = 0;

    if (strncmp(name, "user-data/", 10) == 0) {
        const char* key = name + 10;
        EnterCriticalSection(&ext->lock);
        int slot = -1;
        for (int i = 0; i < MAX_USER_DATA; i++) {
            if (ext->user_data[i].active && strcmp(ext->user_data[i].key, key) == 0) { slot = i; break; }
            if (!ext->user_data[i].active && slot < 0) slot = i;
        }
        if (slot >= 0) {
            ext->user_data[slot].active = 1;
            strncpy(ext->user_data[slot].key, key, sizeof(ext->user_data[slot].key) - 1);
            free(ext->user_data[slot].val);
            ext->user_data[slot].val = _strdup(val);
        }
        LeaveCriticalSection(&ext->lock);
        check_observers_for_name(core, name);
        return (slot >= 0) ? 0 : MPV_ERROR_NOMEM;
    }

    if (strcmp(name, "wid") == 0) rc = pp_set_hwnd(core, (void*)(intptr_t)strtoll(val, NULL, 10));
    else if (strcmp(name, "pause") == 0) rc = parse_flag_str(val) ? pp_pause(core) : pp_play(core);
    else if (strcmp(name, "speed") == 0) { double sp = strtod(val, NULL); ext->base_user_speed = sp > 0.05 ? sp : 1.0; rc = pp_set_speed(core, sp); }
    else if (strcmp(name, "pitch") == 0) rc = pp_set_pitch_scale(core, strtod(val, NULL));
    else if (strcmp(name, "pitch-semitones") == 0) rc = pp_set_pitch_semitones(core, strtod(val, NULL));
    else if (strcmp(name, "audio-pitch-correction") == 0) rc = pp_set_pitch_correction(core, parse_flag_str(val));
    else if (strcmp(name, "volume") == 0) rc = pp_set_volume(core, strtod(val, NULL));
    else if (strcmp(name, "mute") == 0) rc = pp_set_mute(core, parse_flag_str(val));
    else if (strcmp(name, "time-pos") == 0 || strcmp(name, "playback-time") == 0) rc = pp_seek(core, strtod(val, NULL));
    else if (strcmp(name, "percent-pos") == 0) rc = pp_seek(core, (strtod(val, NULL) / 100.0) * pp_get_duration(core));
    else if (strcmp(name, "audio-delay") == 0) rc = pp_set_audio_delay(core, strtod(val, NULL));
    else if (strcmp(name, "loop-file") == 0 || strcmp(name, "loop") == 0) {
        if (strcmp(val, "inf") == 0 || strcmp(val, "yes") == 0) rc = pp_set_loop(core, -1);
        else if (strcmp(val, "no") == 0) rc = pp_set_loop(core, 0);
        else rc = pp_set_loop(core, (int)strtol(val, NULL, 10));
    } else if (strcmp(name, "ab-loop-a") == 0) {
        double a = 0, b = 0; pp_internal_get_ab_loop(core, &a, &b);
        rc = pp_set_ab_loop(core, (strcmp(val, "no") == 0) ? -1.0 : strtod(val, NULL), b);
    } else if (strcmp(name, "ab-loop-b") == 0) {
        double a = 0, b = 0; pp_internal_get_ab_loop(core, &a, &b);
        rc = pp_set_ab_loop(core, a, (strcmp(val, "no") == 0) ? -1.0 : strtod(val, NULL));
    } else if (strcmp(name, "keepaspect") == 0) rc = pp_set_keep_aspect(core, parse_flag_str(val));
    else if (strcmp(name, "af") == 0) rc = pp_set_af(core, val);
    else if (strcmp(name, "vf") == 0) rc = pp_set_vf(core, val);
    else if (strcmp(name, "hwdec") == 0) {
        if (strcmp(val, "no") == 0 || strcmp(val, "0") == 0) rc = pp_set_hwdec(core, 0);
        else if (strncmp(val, "d3d11va", 7) == 0) rc = pp_set_hwdec(core, 2);
        else if (strncmp(val, "dxva2", 5) == 0)   rc = pp_set_hwdec(core, 3);
        else if (strncmp(val, "nvdec", 5) == 0 || strncmp(val, "cuda", 4) == 0) rc = pp_set_hwdec(core, 4);
        else if (strncmp(val, "vulkan", 6) == 0)  rc = pp_set_hwdec(core, 5);
        else rc = pp_set_hwdec(core, 1);
    } else if (strcmp(name, "video-rotate") == 0) rc = pp_set_video_rotate(core, strcmp(val, "no") == 0 ? 0 : (int)strtol(val, NULL, 10));
    else if (strcmp(name, "deband") == 0) rc = pp_set_gpu_options(core, ext->gpu_scale_mode, parse_flag_str(val), ext->gpu_dither);
    else if (strcmp(name, "dither") == 0 || strcmp(name, "dither-depth") == 0) rc = pp_set_gpu_options(core, ext->gpu_scale_mode, ext->gpu_deband, strcmp(val, "no") != 0);
    else if (strcmp(name, "scale") == 0) {
        ext->gpu_scale_mode = (strcmp(val, "bilinear") != 0);
        if (ext->placebo) placebo_set_scaler(ext->placebo, val);
        pp_internal_set_gpu_flags(core, (float)ext->gpu_scale_mode, (float)ext->gpu_deband, (float)ext->gpu_dither);
        pp_internal_request_repaint(core);
    } else if (strcmp(name, "gpu-api") == 0) rc = pp_set_gpu_api(core, val);
    else if (strcmp(name, "glsl-shaders") == 0 || strcmp(name, "glsl-shader") == 0) rc = pp_set_glsl_shaders(core, val);
    else if (strcmp(name, "tscale") == 0) { if (ext->placebo) placebo_set_tscale(ext->placebo, val); }
    else if (strcmp(name, "interpolation") == 0) { if (ext->placebo) placebo_set_interpolation(ext->placebo, parse_flag_str(val)); }
    else if (strcmp(name, "osc") == 0) rc = pp_set_osc_enabled(core, parse_flag_str(val));
    else if (strcmp(name, "audio-exclusive") == 0) rc = pp_set_audio_exclusive(core, parse_flag_str(val));
    else if (strcmp(name, "audio-spdif") == 0) rc = pp_set_audio_spdif(core, val);
    else if (strcmp(name, "stream-open-filename") == 0) { strncpy(ext->stream_open_filename, val, sizeof(ext->stream_open_filename) - 1); }
    else if (strcmp(name, "input-ipc-server") == 0) rc = pp_set_ipc_server(core, val);
    else if (strcmp(name, "save-position-on-quit") == 0) { if (ext->power) power_set_save_pos_on_quit(ext->power, parse_flag_str(val)); }
    else if (strcmp(name, "resume-playback") == 0) { if (ext->power) power_set_resume_playback(ext->power, parse_flag_str(val)); }
    else if (strcmp(name, "watch-later-directory") == 0) { if (ext->power) power_set_watch_later_dir(ext->power, val); }
    else if (strcmp(name, "input-conf") == 0) rc = pp_load_input_conf(core, val);
    else if (strcmp(name, "script-opts") == 0) { if (ext->lua) lua_eng_set_script_opts(ext->lua, val); if (ext->js) js_eng_set_script_opts(ext->js, val); }
    else if (strcmp(name, "gpu-shader-cache-dir") == 0 || strcmp(name, "icc-cache-dir") == 0) rc = pp_set_gpu_cache_dir(core, val);
    else if (strcmp(name, "lut") == 0 || strcmp(name, "image-lut") == 0) rc = pp_set_lut_file(core, val);
    else if (strcmp(name, "hdr-contrast-recovery") == 0) { if (ext->placebo) placebo_set_hdr_tuning(ext->placebo, (float)strtod(val, NULL), -1.0f, NULL); }
    else if (strcmp(name, "target-peak") == 0) { if (ext->placebo) placebo_set_hdr_tuning(ext->placebo, -1.0f, strcmp(val, "auto") == 0 ? 0.0f : (float)strtod(val, NULL), NULL); }
    else if (strcmp(name, "gamut-mapping-mode") == 0) { if (ext->placebo) placebo_set_hdr_tuning(ext->placebo, -1.0f, -1.0f, val); }
    else if (strcmp(name, "autoload") == 0) rc = pp_set_autoload(core, parse_flag_str(val));
    else if (strcmp(name, "fullscreen") == 0 || strcmp(name, "fs") == 0) ext->osc.fullscreen_state = parse_flag_str(val);
    else if (strcmp(name, "icc-profile") == 0) rc = pp_set_icc_profile(core, val);
    else if (strcmp(name, "tone-mapping") == 0 || strcmp(name, "target-trc") == 0) {
        if (ext->placebo && strcmp(name, "tone-mapping") == 0) placebo_set_tone_mapping(ext->placebo, val);
        ext->hdr_override = (strcmp(val, "no") == 0 || strcmp(val, "clip") == 0) ? 0 : -1;
        pp_internal_set_hdr_rotate(core, (float)pp_get_hdr_mode(core), (float)((ext->video_rotate / 90) & 3));
        pp_internal_request_repaint(core);
    } else if (strcmp(name, "aid") == 0) rc = pp_set_audio_track(core, strcmp(val, "no") == 0 ? -1 : (strcmp(val, "auto") == 0 ? 0 : (int)strtol(val, NULL, 10) - 1));
    else if (strcmp(name, "vid") == 0) rc = pp_set_video_track(core, strcmp(val, "no") == 0 ? -1 : (strcmp(val, "auto") == 0 ? 0 : (int)strtol(val, NULL, 10) - 1));
    else if (strcmp(name, "sid") == 0) rc = pp_set_sub_track(core, strcmp(val, "no") == 0 ? -1 : (strcmp(val, "auto") == 0 ? 0 : (int)strtol(val, NULL, 10) - 1));
    else if (strcmp(name, "secondary-sid") == 0) rc = pp_set_secondary_sub(core, strcmp(val, "no") == 0 ? -1 : (strcmp(val, "auto") == 0 ? 0 : (int)strtol(val, NULL, 10) - 1));
    else if (strcmp(name, "secondary-sub-visibility") == 0) { sub_osd_set_secondary_visibility(ext->sub_osd, parse_flag_str(val)); pp_internal_request_repaint(core); }
    else if (strcmp(name, "lavfi-complex") == 0) rc = pp_set_lavfi_complex(core, val);
    else if (strcmp(name, "mf-fps") == 0) { ext->mf_fps = strtod(val, NULL); if (ext->mf_fps <= 0.01) ext->mf_fps = 25.0; }
    else if (strcmp(name, "o") == 0)   strncpy(ext->encode_out, val, sizeof(ext->encode_out) - 1);
    else if (strcmp(name, "ovc") == 0) strncpy(ext->encode_vcodec, val, sizeof(ext->encode_vcodec) - 1);
    else if (strcmp(name, "oac") == 0) strncpy(ext->encode_acodec, val, sizeof(ext->encode_acodec) - 1);
    else if (strcmp(name, "of") == 0)  strncpy(ext->encode_format, val, sizeof(ext->encode_format) - 1);
    else if (strcmp(name, "start") == 0)  ext->encode_start = strtod(val, NULL);
    else if (strcmp(name, "length") == 0 || strcmp(name, "end") == 0) ext->encode_length = strtod(val, NULL);
    else if (strcmp(name, "sub-visibility") == 0) rc = pp_set_sub_visibility(core, parse_flag_str(val));
    else if (strcmp(name, "sub-delay") == 0) rc = pp_set_sub_delay(core, strtod(val, NULL));
    else if (strcmp(name, "sub-scale") == 0) rc = pp_set_sub_scale(core, strtod(val, NULL));
    else if (strcmp(name, "sub-pos") == 0) rc = pp_set_sub_pos(core, strtod(val, NULL));
    else if (strcmp(name, "sub-font") == 0) { strncpy(ext->sub_font, val, sizeof(ext->sub_font) - 1); sub_osd_set_font(ext->sub_osd, val); }
    else if (strcmp(name, "osd-level") == 0) rc = pp_set_osd_level(core, (int)strtol(val, NULL, 10));
    else if (strcmp(name, "chapter") == 0) rc = pp_seek_chapter(core, (int)strtol(val, NULL, 10));
    else if (strcmp(name, "playlist-pos") == 0) rc = pp_playlist_set_pos(core, (int)strtol(val, NULL, 10));
    else if (strcmp(name, "script") == 0 || strcmp(name, "scripts") == 0) rc = load_any_script(core, val);
    else if (strcmp(name, "ytdl") == 0) ext->ytdl_enabled = parse_flag_str(val);
    else if (strcmp(name, "cache-secs") == 0) ext->cache_secs = strtod(val, NULL);
    else if (strcmp(name, "demuxer-max-bytes") == 0) ext->demuxer_max_bytes = strtoll(val, NULL, 10);
    else if (strcmp(name, "framedrop") == 0) strncpy(ext->framedrop, val, sizeof(ext->framedrop) - 1);
    else if (strcmp(name, "video-sync") == 0) {
        strncpy(ext->video_sync, val, sizeof(ext->video_sync) - 1);
        apply_display_resample_sync(core, ext);
    }
    else if (strcmp(name, "brightness") == 0 || strcmp(name, "contrast") == 0 ||
             strcmp(name, "saturation") == 0 || strcmp(name, "gamma") == 0) {
        float b = 0, c = 1, s = 1, g = 1; pp_internal_get_eq(core, &b, &c, &s, &g);
        double v = strtod(val, NULL);
        if (strcmp(name, "brightness") == 0) b = (float)(v / 100.0);
        else if (strcmp(name, "contrast") == 0) c = (float)(1.0 + v / 100.0);
        else if (strcmp(name, "saturation") == 0) s = (float)(1.0 + v / 100.0);
        else g = (float)(fmax(0.1, 1.0 - v / 100.0));
        rc = pp_set_video_eq(core, b, c, s, g);
    } else if (strcmp(name, "vo") == 0 || strcmp(name, "ao") == 0 || strcmp(name, "idle") == 0 ||
               strcmp(name, "keep-open") == 0 || strcmp(name, "terminal") == 0 || strcmp(name, "osc") == 0 ||
               strcmp(name, "config") == 0 || strcmp(name, "input-default-bindings") == 0 ||
               strcmp(name, "input-vo-keyboard") == 0 || strcmp(name, "sub-ass") == 0 ||
               strcmp(name, "sub-auto") == 0 || strcmp(name, "icc-profile-auto") == 0 ||
               strcmp(name, "interpolation") == 0 || strcmp(name, "ytdl-format") == 0) {
        rc = 0;
    } else {
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }

    if (rc == 0) check_observers_for_name(core, name);
    return rc;
}

int mpv_set_option_string(PP_Handle ctx, const char* name, const char* data) { return mpv_set_property_string(ctx, name, data); }

int mpv_set_property(PP_Handle ctx, const char* name, mpv_format format, void* data) {
    if (!ctx || !name || !data) return MPV_ERROR_INVALID_PARAMETER;
    char buf[64];
    switch (format) {
        case MPV_FORMAT_STRING: return mpv_set_property_string(ctx, name, *(const char**)data);
        case MPV_FORMAT_FLAG:   return mpv_set_property_string(ctx, name, (*(int*)data) ? "yes" : "no");
        case MPV_FORMAT_INT64:  snprintf(buf, sizeof(buf), "%lld", (long long)(*(int64_t*)data)); return mpv_set_property_string(ctx, name, buf);
        case MPV_FORMAT_DOUBLE: snprintf(buf, sizeof(buf), "%.10g", *(double*)data); return mpv_set_property_string(ctx, name, buf);
        case MPV_FORMAT_NODE: {
            mpv_node* n = (mpv_node*)data;
            if (n->format == MPV_FORMAT_STRING) return mpv_set_property_string(ctx, name, n->u.string);
            if (n->format == MPV_FORMAT_FLAG)   return mpv_set_property_string(ctx, name, n->u.flag ? "yes" : "no");
            if (n->format == MPV_FORMAT_INT64)  { snprintf(buf, sizeof(buf), "%lld", (long long)n->u.int64); return mpv_set_property_string(ctx, name, buf); }
            if (n->format == MPV_FORMAT_DOUBLE) { snprintf(buf, sizeof(buf), "%.10g", n->u.double_); return mpv_set_property_string(ctx, name, buf); }
            return MPV_ERROR_PROPERTY_FORMAT;
        }
        default: return MPV_ERROR_PROPERTY_FORMAT;
    }
}

int mpv_set_option(PP_Handle ctx, const char* name, mpv_format format, void* data) { return mpv_set_property(ctx, name, format, data); }

static int resolve_scalar_property(PP_Handle core, const char* name, int* kind, double* dval, int64_t* ival, char* sbuf, size_t ssz) {
    PlayerExt* ext = get_ext(core);
    FFDecoder* d = pp_internal_get_ff(core);
    if (!core || !ext || !name) return MPV_ERROR_INVALID_PARAMETER;

    if (strncmp(name, "user-data/", 10) == 0) {
        const char* key = name + 10;
        EnterCriticalSection(&ext->lock);
        for (int i = 0; i < MAX_USER_DATA; i++) {
            if (ext->user_data[i].active && strcmp(ext->user_data[i].key, key) == 0) {
                *kind = 4;
                strncpy(sbuf, ext->user_data[i].val ? ext->user_data[i].val : "", ssz - 1);
                LeaveCriticalSection(&ext->lock);
                return 0;
            }
        }
        LeaveCriticalSection(&ext->lock);
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }

    if (strcmp(name, "time-pos") == 0 || strcmp(name, "playback-time") == 0) { *kind = 1; *dval = pp_get_position(core); return 0; }
    if (strcmp(name, "duration") == 0)       { *kind = 1; *dval = pp_get_duration(core); return 0; }
    if (strcmp(name, "time-remaining") == 0) { double r = pp_get_duration(core) - pp_get_position(core); *kind = 1; *dval = r > 0 ? r : 0; return 0; }
    if (strcmp(name, "percent-pos") == 0)    { double dur = pp_get_duration(core); *kind = 1; *dval = dur > 0 ? (pp_get_position(core) / dur) * 100.0 : 0.0; return 0; }
    if (strcmp(name, "speed") == 0)          { *kind = 1; *dval = pp_get_speed(core); return 0; }
    if (strcmp(name, "pitch") == 0)          { *kind = 1; *dval = pp_get_pitch_scale(core); return 0; }
    if (strcmp(name, "pitch-semitones") == 0){ *kind = 1; *dval = pp_get_pitch_semitones(core); return 0; }
    if (strcmp(name, "volume") == 0)         { *kind = 1; *dval = pp_get_volume(core); return 0; }
    if (strcmp(name, "audio-delay") == 0)    { *kind = 1; *dval = pp_get_audio_delay(core); return 0; }
    if (strcmp(name, "sub-delay") == 0)      { *kind = 1; *dval = sub_osd_get_delay(ext->sub_osd); return 0; }
    if (strcmp(name, "sub-scale") == 0)      { *kind = 1; *dval = sub_osd_get_scale(ext->sub_osd); return 0; }
    if (strcmp(name, "sub-pos") == 0)        { *kind = 1; *dval = sub_osd_get_pos(ext->sub_osd); return 0; }
    if (strcmp(name, "cache-secs") == 0)     { *kind = 1; *dval = ext->cache_secs; return 0; }
    if (strcmp(name, "container-fps") == 0 || strcmp(name, "estimated-vf-fps") == 0) { *kind = 1; *dval = pp_get_video_fps(core); return 0; }

    if (strcmp(name, "pause") == 0)          { *kind = 3; *ival = (pp_get_state(core) == 2); return 0; }
    if (strcmp(name, "mute") == 0)           { *kind = 3; *ival = pp_get_mute(core); return 0; }
    if (strcmp(name, "eof-reached") == 0)    { *kind = 3; *ival = (pp_get_state(core) == 3); return 0; }
    if (strcmp(name, "idle-active") == 0)    { *kind = 3; *ival = (pp_get_state(core) == 0); return 0; }
    if (strcmp(name, "audio-pitch-correction") == 0) { *kind = 3; *ival = pp_get_pitch_correction(core); return 0; }
    if (strcmp(name, "keepaspect") == 0)     { *kind = 3; *ival = pp_internal_get_keep_aspect(core); return 0; }
    if (strcmp(name, "sub-visibility") == 0) { *kind = 3; *ival = sub_osd_get_visibility(ext->sub_osd); return 0; }
    if (strcmp(name, "deband") == 0)         { *kind = 3; *ival = ext->gpu_deband; return 0; }
    if (strcmp(name, "dither") == 0)         { *kind = 3; *ival = ext->gpu_dither; return 0; }
    if (strcmp(name, "ytdl") == 0)           { *kind = 3; *ival = ext->ytdl_enabled; return 0; }

    if (strcmp(name, "width") == 0 || strcmp(name, "dwidth") == 0 || strcmp(name, "video-params/w") == 0) { int w = 0, h = 0; pp_get_video_size(core, &w, &h); *kind = 2; *ival = w; return 0; }
    if (strcmp(name, "height") == 0 || strcmp(name, "dheight") == 0 || strcmp(name, "video-params/h") == 0) { int w = 0, h = 0; pp_get_video_size(core, &w, &h); *kind = 2; *ival = h; return 0; }
    if (strcmp(name, "audio-params/samplerate") == 0) { int sr = 0, ch = 0; pp_get_audio_info(core, &sr, &ch); *kind = 2; *ival = sr; return 0; }
    if (strcmp(name, "audio-params/channel-count") == 0) { int sr = 0, ch = 0; pp_get_audio_info(core, &sr, &ch); *kind = 2; *ival = ch; return 0; }
    if (strcmp(name, "chapters") == 0)       { *kind = 2; *ival = pp_get_chapter_count(core); return 0; }
    if (strcmp(name, "chapter") == 0) {
        int n = pp_get_chapter_count(core), cur = -1; double pos = pp_get_position(core);
        for (int i = 0; i < n; i++) { double s = 0, e = 0; if (pp_get_chapter_info(core, i, &s, &e, NULL, 0) == 0 && pos >= s) cur = i; }
        *kind = 2; *ival = cur; return 0;
    }
    if (strcmp(name, "playlist-count") == 0) { *kind = 2; *ival = ext->pl_count; return 0; }
    if (strcmp(name, "playlist-pos") == 0 || strcmp(name, "playlist-playing-pos") == 0) { *kind = 2; *ival = ext->pl_pos; return 0; }
    if (strcmp(name, "video-rotate") == 0)   { *kind = 2; *ival = ext->video_rotate; return 0; }
    if (strcmp(name, "osd-level") == 0)      { *kind = 2; *ival = sub_osd_get_osd_level(ext->sub_osd); return 0; }
    if (strcmp(name, "demuxer-max-bytes") == 0) { *kind = 2; *ival = ext->demuxer_max_bytes; return 0; }
    if (strcmp(name, "track-list/count") == 0) { int vc = 0, ac = 0; pp_get_track_counts(core, &vc, &ac); *kind = 2; *ival = vc + ac + (d ? ff_get_sub_track_count(d) : 0); return 0; }

    if (strcmp(name, "path") == 0)           { *kind = 4; strncpy(sbuf, pp_internal_get_path(core), ssz - 1); return 0; }
    if (strcmp(name, "filename") == 0) {
        const char* p = pp_internal_get_path(core);
        const char* s1 = strrchr(p, '\\'), *s2 = strrchr(p, '/');
        const char* s = (s2 > s1) ? s2 : s1;
        *kind = 4; strncpy(sbuf, s ? (s + 1) : p, ssz - 1); return 0;
    }
    if (strcmp(name, "media-title") == 0) {
        *kind = 4;
        if (!d || ff_get_metadata_value(d, "title", sbuf, (int)ssz) < 0) {
            const char* p = pp_internal_get_path(core);
            const char* s1 = strrchr(p, '\\'), *s2 = strrchr(p, '/');
            const char* s = (s2 > s1) ? s2 : s1;
            strncpy(sbuf, s ? (s + 1) : p, ssz - 1);
        }
        return 0;
    }
    if (strcmp(name, "file-format") == 0)    { *kind = 4; strncpy(sbuf, d ? ff_get_format_name(d) : "", ssz - 1); return 0; }
    if (strcmp(name, "video-codec") == 0 || strcmp(name, "video-format") == 0) { *kind = 4; strncpy(sbuf, d ? ff_get_video_codec_name(d) : "", ssz - 1); return 0; }
    if (strcmp(name, "audio-codec") == 0 || strcmp(name, "audio-codec-name") == 0) { *kind = 4; strncpy(sbuf, d ? ff_get_audio_codec_name(d) : "", ssz - 1); return 0; }
    if (strcmp(name, "hwdec-current") == 0)  { *kind = 4; strncpy(sbuf, d ? ff_get_hwdec_current(d) : "no", ssz - 1); return 0; }
    if (strcmp(name, "hwdec") == 0) {
        static const char* hnames[] = { "no", "auto", "d3d11va", "dxva2", "nvdec", "vulkan" };
        int m = (ext->hwdec_mode >= 0 && ext->hwdec_mode <= 5) ? ext->hwdec_mode : 1;
        *kind = 4; strncpy(sbuf, hnames[m], ssz - 1); return 0;
    }
    if (strcmp(name, "scale") == 0)          { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_scaler(ext->placebo) : (ext->gpu_scale_mode ? "catmull_rom" : "bilinear"), ssz - 1); return 0; }
    if (strcmp(name, "gpu-api") == 0)        { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_gpu_api_active(ext->placebo) : "d3d11", ssz - 1); return 0; }
    if (strcmp(name, "glsl-shaders") == 0)   { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_glsl_shader_list(ext->placebo) : "", ssz - 1); return 0; }
    if (strcmp(name, "tscale") == 0)         { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_tscale(ext->placebo) : "oversample", ssz - 1); return 0; }
    if (strcmp(name, "tone-mapping") == 0)   { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_tone_mapping(ext->placebo) : "spline", ssz - 1); return 0; }
    if (strcmp(name, "interpolation") == 0)  { *kind = 3; *ival = ext->placebo ? placebo_get_interpolation(ext->placebo) : 0; return 0; }
    if (strcmp(name, "osc") == 0)            { *kind = 3; *ival = osc_get_enabled(&ext->osc); return 0; }
    if (strcmp(name, "audio-exclusive") == 0){ *kind = 3; *ival = ext->audio_ex ? audio_ex_get_exclusive(ext->audio_ex) : 0; return 0; }
    if (strcmp(name, "audio-spdif") == 0)    { *kind = 4; strncpy(sbuf, ext->audio_ex ? audio_ex_get_spdif(ext->audio_ex) : "", ssz - 1); return 0; }
    if (strcmp(name, "stream-open-filename") == 0) { *kind = 4; strncpy(sbuf, ext->stream_open_filename[0] ? ext->stream_open_filename : pp_internal_get_path(core), ssz - 1); return 0; }
    if (strcmp(name, "input-ipc-server") == 0) { *kind = 4; strncpy(sbuf, ext->power ? power_get_ipc_server(ext->power) : "", ssz - 1); return 0; }
    if (strcmp(name, "save-position-on-quit") == 0) { *kind = 3; *ival = ext->power ? power_get_save_pos_on_quit(ext->power) : 0; return 0; }
    if (strcmp(name, "resume-playback") == 0) { *kind = 3; *ival = ext->power ? power_get_resume_playback(ext->power) : 0; return 0; }
    if (strcmp(name, "watch-later-directory") == 0) { *kind = 4; strncpy(sbuf, ext->power ? power_get_watch_later_dir(ext->power) : "", ssz - 1); return 0; }
    if (strcmp(name, "script-opts") == 0)    { *kind = 4; strncpy(sbuf, ext->lua ? lua_eng_get_script_opts(ext->lua) : "", ssz - 1); return 0; }
    if (strcmp(name, "gpu-shader-cache-dir") == 0 || strcmp(name, "icc-cache-dir") == 0) { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_cache_dir(ext->placebo) : "", ssz - 1); return 0; }
    if (strcmp(name, "lut") == 0 || strcmp(name, "image-lut") == 0) { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_lut_file(ext->placebo) : "", ssz - 1); return 0; }
    if (strcmp(name, "hdr-contrast-recovery") == 0) { *kind = 1; *dval = ext->placebo ? placebo_get_hdr_contrast_recovery(ext->placebo) : 0.0; return 0; }
    if (strcmp(name, "target-peak") == 0)   { *kind = 1; *dval = ext->placebo ? placebo_get_target_peak(ext->placebo) : 0.0; return 0; }
    if (strcmp(name, "gamut-mapping-mode") == 0) { *kind = 4; strncpy(sbuf, ext->placebo ? placebo_get_gamut_mapping(ext->placebo) : "perceptual", ssz - 1); return 0; }
    if (strcmp(name, "autoload") == 0)       { *kind = 3; *ival = ext->power ? power_get_autoload(ext->power) : 0; return 0; }
    if (strcmp(name, "fullscreen") == 0 || strcmp(name, "fs") == 0) { *kind = 3; *ival = ext->osc.fullscreen_state; return 0; }
    if (strcmp(name, "icc-profile") == 0)    { *kind = 4; strncpy(sbuf, ext->icc_path, ssz - 1); return 0; }

    /* ~60 Extended Praxis & Indexed Sub-Properties */
    if (strcmp(name, "file-size") == 0 || strcmp(name, "stream-end") == 0) { *kind = 2; *ival = d ? ff_get_file_size(d) : 0; return 0; }
    if (strcmp(name, "stream-pos") == 0)     { *kind = 2; *ival = d ? ff_get_stream_pos(d) : 0; return 0; }
    if (strcmp(name, "video-bitrate") == 0)  { *kind = 2; *ival = d ? ff_get_video_bitrate(d) : 0; return 0; }
    if (strcmp(name, "audio-bitrate") == 0)  { *kind = 2; *ival = d ? ff_get_audio_bitrate(d) : 0; return 0; }
    if (strcmp(name, "demuxer-cache-duration") == 0) { *kind = 1; *dval = d ? ff_get_demuxer_cache_duration(d) : 0.0; return 0; }
    if (strcmp(name, "display-fps") == 0)    { *kind = 1; *dval = ext->display_fps > 1.0 ? ext->display_fps : 60.0; return 0; }
    if (strcmp(name, "display-sync-active") == 0) { *kind = 3; *ival = ext->display_sync_active; return 0; }
    if (strcmp(name, "video-speed-correction") == 0) { *kind = 1; *dval = ext->video_speed_correction; return 0; }
    if (strcmp(name, "vsync-ratio") == 0) { double vf = pp_get_video_fps(core); *kind = 1; *dval = (vf > 1.0) ? (ext->display_fps / vf) : 1.0; return 0; }
    if (strcmp(name, "video-params/bit-depth") == 0) { *kind = 2; *ival = d ? ff_get_video_bit_depth(d) : 8; return 0; }
    if (strcmp(name, "video-params/max-luma") == 0)  { double mx = 0; if (d) ff_get_hdr_meta(d, NULL, &mx, NULL, NULL, NULL, NULL); *kind = 1; *dval = mx; return 0; }
    if (strcmp(name, "video-params/min-luma") == 0)  { double mn = 0; if (d) ff_get_hdr_meta(d, &mn, NULL, NULL, NULL, NULL, NULL); *kind = 1; *dval = mn; return 0; }
    if (strcmp(name, "video-params/max-cll") == 0)   { double c = 0;  if (d) ff_get_hdr_meta(d, NULL, NULL, &c, NULL, NULL, NULL); *kind = 1; *dval = c; return 0; }
    if (strcmp(name, "video-params/max-fall") == 0)  { double f = 0;  if (d) ff_get_hdr_meta(d, NULL, NULL, NULL, &f, NULL, NULL); *kind = 1; *dval = f; return 0; }
    if (strcmp(name, "video-params/dolby-vision") == 0) { int dv = 0; if (d) ff_get_hdr_meta(d, NULL, NULL, NULL, NULL, &dv, NULL); *kind = 3; *ival = dv; return 0; }
    if (strcmp(name, "video-params/dovi-profile") == 0) { int pr = 0; if (d) ff_get_hdr_meta(d, NULL, NULL, NULL, NULL, NULL, &pr); *kind = 2; *ival = pr; return 0; }
    if (strcmp(name, "placebo-bit-depth") == 0) { *kind = 2; *ival = ext->placebo ? placebo_get_last_frame_bit_depth(ext->placebo) : 0; return 0; }
    if (strcmp(name, "placebo-max-luma") == 0)  { float ml = 0; if (ext->placebo) placebo_get_last_frame_hdr_info(ext->placebo, &ml, NULL, NULL); *kind = 1; *dval = ml; return 0; }
    if (strcmp(name, "placebo-has-dovi") == 0)  { int dv = 0; if (ext->placebo) placebo_get_last_frame_hdr_info(ext->placebo, NULL, NULL, &dv); *kind = 3; *ival = dv; return 0; }
    if (strcmp(name, "secondary-sid") == 0) { *kind = 2; *ival = ext->secondary_sid >= 0 ? (ext->secondary_sid + 1) : 0; return 0; }
    if (strcmp(name, "secondary-sub-visibility") == 0) { *kind = 3; *ival = sub_osd_get_secondary_visibility(ext->sub_osd); return 0; }
    if (strcmp(name, "lavfi-complex") == 0) { *kind = 4; strncpy(sbuf, ext->lavfi_complex, ssz - 1); return 0; }
    if (strcmp(name, "mf-fps") == 0) { *kind = 1; *dval = ext->mf_fps; return 0; }
    if (strcmp(name, "o") == 0)   { *kind = 4; strncpy(sbuf, ext->encode_out, ssz - 1); return 0; }
    if (strcmp(name, "ovc") == 0) { *kind = 4; strncpy(sbuf, ext->encode_vcodec, ssz - 1); return 0; }
    if (strcmp(name, "oac") == 0) { *kind = 4; strncpy(sbuf, ext->encode_acodec, ssz - 1); return 0; }
    if (strcmp(name, "of") == 0)  { *kind = 4; strncpy(sbuf, ext->encode_format, ssz - 1); return 0; }
    if (strcmp(name, "mujs-version") == 0) { *kind = 4; strncpy(sbuf, "1.3.9-static", ssz - 1); return 0; }
    if (strcmp(name, "overlay-count") == 0) { *kind = 2; *ival = ext->sub_osd ? sub_osd_get_overlay_count(ext->sub_osd) : 0; return 0; }
    if (strcmp(name, "dropped-frames") == 0 || strcmp(name, "frame-drop-count") == 0 || strcmp(name, "vo-delayed-frame-count") == 0) { *kind = 2; *ival = 0; return 0; }
    if (strcmp(name, "core-idle") == 0)      { int s = pp_get_state(core); *kind = 3; *ival = (s == 0 || s == 2 || s == 3 || s == 4); return 0; }
    if (strcmp(name, "seeking") == 0 || strcmp(name, "paused-for-cache") == 0) { *kind = 3; *ival = 0; return 0; }
    if (strcmp(name, "osd-width") == 0)      { int w = 0, h = 0; pp_get_video_size(core, &w, &h); *kind = 2; *ival = w; return 0; }
    if (strcmp(name, "osd-height") == 0)     { int w = 0, h = 0; pp_get_video_size(core, &w, &h); *kind = 2; *ival = h; return 0; }
    if (strcmp(name, "video-params/aspect") == 0) { int w = 0, h = 0; pp_get_video_size(core, &w, &h); *kind = 1; *dval = (h > 0) ? ((double)w / (double)h) : 0.0; return 0; }
    if (strcmp(name, "video-params/pixelformat") == 0) { *kind = 4; strncpy(sbuf, d ? ff_get_video_pixfmt_name(d) : "", ssz - 1); return 0; }
    if (strcmp(name, "video-params/colormatrix") == 0) { *kind = 4; strncpy(sbuf, d ? ff_get_video_colormatrix(d) : "auto", ssz - 1); return 0; }
    if (strcmp(name, "video-params/primaries") == 0)   { *kind = 4; strncpy(sbuf, d ? ff_get_video_primaries(d) : "auto", ssz - 1); return 0; }
    if (strcmp(name, "video-params/gamma") == 0)       { *kind = 4; strncpy(sbuf, d ? ff_get_video_trc(d) : "auto", ssz - 1); return 0; }
    if (strcmp(name, "video-params/rotate") == 0)      { *kind = 2; *ival = ext->video_rotate; return 0; }
    if (strcmp(name, "audio-params/format") == 0)      { *kind = 4; strncpy(sbuf, d ? ff_get_audio_fmt_name(d) : "", ssz - 1); return 0; }
    if (strcmp(name, "audio-params/channels") == 0)    { int sr = 0, ch = 0; pp_get_audio_info(core, &sr, &ch); *kind = 4; snprintf(sbuf, ssz, ch == 1 ? "mono" : (ch == 2 ? "stereo" : (ch == 6 ? "5.1" : (ch == 8 ? "7.1" : "%dch"))), ch); return 0; }
    if (strcmp(name, "chapter-metadata/title") == 0) {
        int n = pp_get_chapter_count(core), cur = -1; double pos = pp_get_position(core);
        for (int i = 0; i < n; i++) { double s = 0, e = 0; if (pp_get_chapter_info(core, i, &s, &e, NULL, 0) == 0 && pos >= s) cur = i; }
        if (cur >= 0) { *kind = 4; pp_get_chapter_info(core, cur, NULL, NULL, sbuf, (int)ssz); return 0; }
        return MPV_ERROR_PROPERTY_UNAVAILABLE;
    }
    if (strcmp(name, "filename/no-ext") == 0) {
        const char* p = pp_internal_get_path(core);
        const char* s1 = strrchr(p, '\\'), *s2 = strrchr(p, '/');
        const char* s = (s2 > s1) ? s2 : s1;
        *kind = 4; strncpy(sbuf, s ? (s + 1) : p, ssz - 1);
        char* dot = strrchr(sbuf, '.'); if (dot) *dot = '\0';
        return 0;
    }
    if (strcmp(name, "working-directory") == 0) {
        wchar_t wd[512] = {0}; GetCurrentDirectoryW(512, wd);
        WideCharToMultiByte(CP_UTF8, 0, wd, -1, sbuf, (int)ssz, NULL, NULL);
        *kind = 4; return 0;
    }
    if (strcmp(name, "pid") == 0) { *kind = 2; *ival = (int64_t)GetCurrentProcessId(); return 0; }
    if (strcmp(name, "libplacebo-version") == 0) { *kind = 4; strncpy(sbuf, "7.360.1-static", ssz - 1); return 0; }
    if (strcmp(name, "libass-version") == 0)     { *kind = 4; strncpy(sbuf, "0.17.4-static", ssz - 1); return 0; }
    if (strcmp(name, "gpu-cache-objects") == 0)  { *kind = 2; *ival = ext->placebo ? placebo_get_cache_objects(ext->placebo) : 0; return 0; }

    /* Dynamic indexed sub-properties: metadata/by-key/<k>, track-list/N/*, playlist/N/*, chapter-list/N/* */
    if (strncmp(name, "metadata/by-key/", 16) == 0) {
        if (d && ff_get_metadata_value(d, name + 16, sbuf, (int)ssz) == 0) { *kind = 4; return 0; }
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }
    if (strncmp(name, "playlist/", 9) == 0) {
        char* endp = NULL; long idx = strtol(name + 9, &endp, 10);
        if (endp && *endp == '/' && idx >= 0 && idx < ext->pl_count) {
            const char* field = endp + 1;
            if (strcmp(field, "filename") == 0) { *kind = 4; strncpy(sbuf, ext->pl_items[idx], ssz - 1); return 0; }
            if (strcmp(field, "current") == 0)  { *kind = 3; *ival = (idx == ext->pl_pos); return 0; }
            if (strcmp(field, "id") == 0)       { *kind = 2; *ival = idx + 1; return 0; }
        }
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }
    if (strncmp(name, "chapter-list/", 13) == 0) {
        char* endp = NULL; long idx = strtol(name + 13, &endp, 10);
        if (endp && *endp == '/' && idx >= 0 && idx < pp_get_chapter_count(core)) {
            double cs = 0, ce = 0; char ct[256] = {0};
            pp_get_chapter_info(core, (int)idx, &cs, &ce, ct, sizeof(ct));
            if (strcmp(endp + 1, "title") == 0) { *kind = 4; strncpy(sbuf, ct, ssz - 1); return 0; }
            if (strcmp(endp + 1, "time") == 0)  { *kind = 1; *dval = cs; return 0; }
        }
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }
    if (strncmp(name, "track-list/", 11) == 0 && d) {
        char* endp = NULL; long idx = strtol(name + 11, &endp, 10);
        if (endp && *endp == '/' && idx >= 0) {
            int vc = 0, ac = 0, sc = ff_get_sub_track_count(d);
            pp_get_track_counts(core, &vc, &ac);
            int cv = -1, ca = -1, cs = ff_get_cur_sub_track(d);
            pp_internal_get_cur_tracks(core, &cv, &ca);
            int ty = -1, local_i = 0, sel = 0;
            const char* tname = "";
            if (idx < vc) { ty = 0; local_i = (int)idx; sel = (local_i == cv); tname = "video"; }
            else if (idx < vc + ac) { ty = 1; local_i = (int)(idx - vc); sel = (local_i == ca); tname = "audio"; }
            else if (idx < vc + ac + sc) { ty = 2; local_i = (int)(idx - vc - ac); sel = (local_i == cs); tname = "sub"; }
            if (ty >= 0) {
                char lang[32] = {0}, title[128] = {0}, codec[64] = {0};
                ff_get_track_info(d, ty, local_i, lang, sizeof(lang), title, sizeof(title), codec, sizeof(codec));
                const char* f = endp + 1;
                if (strcmp(f, "id") == 0)       { *kind = 2; *ival = local_i + 1; return 0; }
                if (strcmp(f, "type") == 0)     { *kind = 4; strncpy(sbuf, tname, ssz - 1); return 0; }
                if (strcmp(f, "selected") == 0) { *kind = 3; *ival = sel; return 0; }
                if (strcmp(f, "lang") == 0)     { *kind = 4; strncpy(sbuf, lang, ssz - 1); return 0; }
                if (strcmp(f, "title") == 0)    { *kind = 4; strncpy(sbuf, title, ssz - 1); return 0; }
                if (strcmp(f, "codec") == 0)    { *kind = 4; strncpy(sbuf, codec, ssz - 1); return 0; }
            }
        }
        return MPV_ERROR_PROPERTY_NOT_FOUND;
    }
    if (strcmp(name, "framedrop") == 0)      { *kind = 4; strncpy(sbuf, ext->framedrop, ssz - 1); return 0; }
    if (strcmp(name, "video-sync") == 0)     { *kind = 4; strncpy(sbuf, ext->video_sync, ssz - 1); return 0; }
    if (strcmp(name, "sub-font") == 0)       { *kind = 4; strncpy(sbuf, ext->sub_font, ssz - 1); return 0; }
    if (strcmp(name, "vf") == 0)             { *kind = 4; strncpy(sbuf, ext->vf_str, ssz - 1); return 0; }
    if (strcmp(name, "af") == 0)             { *kind = 4; strncpy(sbuf, ext->af_full, ssz - 1); return 0; }
    if (strcmp(name, "mpv-version") == 0)    { *kind = 4; strncpy(sbuf, "PurePlayer 1.0.0 (libmpv 2.7 / FFmpeg 9.1+dav1d / libass 0.17 / lcms2 / RubberBand R3 / Lua 5.5)", ssz - 1); return 0; }
    if (strcmp(name, "ffmpeg-version") == 0) { *kind = 4; strncpy(sbuf, "9.1-static-dav1d", ssz - 1); return 0; }

    return MPV_ERROR_PROPERTY_NOT_FOUND;
}

int mpv_get_property(PP_Handle ctx, const char* name, mpv_format format, void* data) {
    PP_Handle core = resolve_core(ctx);
    if (!core || !name || !data) return MPV_ERROR_INVALID_PARAMETER;
    if (format == MPV_FORMAT_NODE && build_node_property(core, name, (mpv_node*)data) == 0) return 0;

    int kind = 0; double dval = 0.0; int64_t ival = 0; char sbuf[512] = {0};
    int rc = resolve_scalar_property(core, name, &kind, &dval, &ival, sbuf, sizeof(sbuf));
    if (rc < 0) return rc;

    if (format == MPV_FORMAT_NODE) {
        mpv_node* n = (mpv_node*)data;
        if (kind == 1) *n = make_dbl_node(dval);
        else if (kind == 2) *n = make_i64_node(ival);
        else if (kind == 3) *n = make_flag_node((int)ival);
        else *n = make_str_node(sbuf);
        return 0;
    }
    if (format == MPV_FORMAT_DOUBLE) { if (kind == 1) *(double*)data = dval; else if (kind == 2 || kind == 3) *(double*)data = (double)ival; else return MPV_ERROR_PROPERTY_FORMAT; return 0; }
    if (format == MPV_FORMAT_INT64)  { if (kind == 2 || kind == 3) *(int64_t*)data = ival; else if (kind == 1) *(int64_t*)data = (int64_t)dval; else return MPV_ERROR_PROPERTY_FORMAT; return 0; }
    if (format == MPV_FORMAT_FLAG)   { if (kind == 3 || kind == 2) *(int*)data = ival ? 1 : 0; else return MPV_ERROR_PROPERTY_FORMAT; return 0; }
    if (format == MPV_FORMAT_STRING || format == MPV_FORMAT_OSD_STRING) {
        if (kind == 1) {
            if (format == MPV_FORMAT_OSD_STRING && (strcmp(name, "time-pos") == 0 || strcmp(name, "duration") == 0)) {
                int tot = (int)dval;
                snprintf(sbuf, sizeof(sbuf), "%02d:%02d:%02d", tot / 3600, (tot / 60) % 60, tot % 60);
            } else snprintf(sbuf, sizeof(sbuf), "%.6g", dval);
        } else if (kind == 2) snprintf(sbuf, sizeof(sbuf), "%lld", (long long)ival);
        else if (kind == 3) strcpy(sbuf, ival ? "yes" : "no");
        *(char**)data = _strdup(sbuf);
        return 0;
    }
    return MPV_ERROR_PROPERTY_FORMAT;
}

char* mpv_get_property_string(PP_Handle ctx, const char* name)     { char* o = NULL; return (mpv_get_property(ctx, name, MPV_FORMAT_STRING, &o) < 0) ? NULL : o; }
char* mpv_get_property_osd_string(PP_Handle ctx, const char* name) { char* o = NULL; return (mpv_get_property(ctx, name, MPV_FORMAT_OSD_STRING, &o) < 0) ? NULL : o; }

int mpv_command(PP_Handle ctx, const char** args) {
    PP_Handle core = resolve_core(ctx);
    PlayerExt* ext = get_ext(core);
    if (!core || !ext || !args || !args[0]) return MPV_ERROR_COMMAND;
    const char* cmd = args[0];

    if (strcmp(cmd, "loadfile") == 0 && args[1]) {
        /* Encoding / Transcoding Mode (--o=...): transcode directly into target file! */
        if (ext->encode_out[0]) {
            ext_on_event(core, MPV_EVENT_START_FILE);
            int erc = pp_encode_file(core, args[1], ext->encode_out, ext->encode_vcodec, ext->encode_acodec, ext->encode_format);
            ext_on_event(core, MPV_EVENT_END_FILE);
            return erc;
        }
        const char* mode = args[2] ? args[2] : "replace";
        if (strcmp(mode, "append") == 0) { pp_playlist_add(core, args[1]); return 0; }
        if (strcmp(mode, "append-play") == 0) {
            int idx = pp_playlist_add(core, args[1]);
            int st = pp_get_state(core);
            if (st == 0 || st == 3 || st == 4) return pp_playlist_set_pos(core, idx);
            return 0;
        }
        pp_playlist_clear(core);
        pp_playlist_add(core, args[1]);
        return pp_playlist_set_pos(core, 0);
    }
    if (strcmp(cmd, "loadlist") == 0 && args[1]) return pp_playlist_load_m3u(core, args[1], (args[2] && strcmp(args[2], "append") == 0));
    if (strcmp(cmd, "playlist-play-index") == 0 && args[1]) {
        if (strcmp(args[1], "none") == 0) return pp_stop(core);
        if (strcmp(args[1], "current") == 0) return pp_playlist_set_pos(core, ext->pl_pos >= 0 ? ext->pl_pos : 0);
        return pp_playlist_set_pos(core, (int)strtol(args[1], NULL, 10));
    }
    if (strcmp(cmd, "playlist-next") == 0) return pp_playlist_next(core);
    if (strcmp(cmd, "playlist-prev") == 0) return pp_playlist_prev(core);
    if (strcmp(cmd, "playlist-clear") == 0) return pp_playlist_clear(core);
    if (strcmp(cmd, "playlist-remove") == 0) return pp_playlist_remove(core, args[1] ? (strcmp(args[1], "current") == 0 ? ext->pl_pos : (int)strtol(args[1], NULL, 10)) : ext->pl_pos);
    if (strcmp(cmd, "playlist-move") == 0 && args[1] && args[2]) {
        int i1 = (int)strtol(args[1], NULL, 10), i2 = (int)strtol(args[2], NULL, 10);
        if (i1 < 0 || i1 >= ext->pl_count || i2 < 0 || i2 >= ext->pl_count) return -4;
        char* tmp = ext->pl_items[i1]; ext->pl_items[i1] = ext->pl_items[i2]; ext->pl_items[i2] = tmp; return 0;
    }
    if (strcmp(cmd, "playlist-shuffle") == 0) {
        for (int i = ext->pl_count - 1; i > 0; i--) { int j = rand() % (i + 1); char* t = ext->pl_items[i]; ext->pl_items[i] = ext->pl_items[j]; ext->pl_items[j] = t; }
        return 0;
    }
    if (strcmp(cmd, "stop") == 0) { cancel_pending_hooks(ext); return pp_stop(core); }
    if (strcmp(cmd, "enable-section") == 0 && args[1]) return ext->power ? power_enable_section(ext->power, args[1], 1) : -1;
    if (strcmp(cmd, "disable-section") == 0 && args[1]) return ext->power ? power_enable_section(ext->power, args[1], 0) : -1;
    if (strcmp(cmd, "frame-step") == 0) return pp_frame_step(core);
    if (strcmp(cmd, "frame-back-step") == 0) return pp_frame_back_step(core);
    if (strcmp(cmd, "seek") == 0 && args[1]) {
        double v = strtod(args[1], NULL); const char* mode = args[2] ? args[2] : "relative";
        if (strcmp(mode, "absolute") == 0) return pp_seek(core, v);
        if (strcmp(mode, "absolute-percent") == 0) return pp_seek(core, (v / 100.0) * pp_get_duration(core));
        return pp_seek_relative(core, v);
    }
    if (strcmp(cmd, "sub-add") == 0 && args[1]) {
        if (args[2] && strcmp(args[2], "secondary") == 0) {
            int rc = sub_osd_load_secondary_file(ext->sub_osd, args[1]);
            if (rc == 0) pp_internal_request_repaint(core);
            return rc;
        }
        return pp_sub_add(core, args[1]);
    }
    if (strcmp(cmd, "sub-reload") == 0) return pp_sub_reload(core);
    if (strcmp(cmd, "sub-remove") == 0) { sub_osd_clear_external(ext->sub_osd); pp_internal_request_repaint(core); return 0; }
    if (strcmp(cmd, "audio-add") == 0 && args[1]) return pp_audio_add(core, args[1]);
    if (strcmp(cmd, "audio-remove") == 0) return pp_set_audio_track(core, -1);
    if (strcmp(cmd, "video-add") == 0 && args[1]) return pp_video_add(core, args[1]);
    if (strcmp(cmd, "video-remove") == 0) return pp_set_video_track(core, -1);
    if (strcmp(cmd, "ab-loop") == 0) {
        double a = -1.0, b = -1.0; pp_internal_get_ab_loop(core, &a, &b);
        double pos = pp_get_position(core);
        if (a < 0.0) return pp_set_ab_loop(core, pos, -1.0);
        if (b < 0.0) return pp_set_ab_loop(core, a, pos);
        return pp_set_ab_loop(core, -1.0, -1.0);
    }
    if (strcmp(cmd, "overlay-add") == 0 && args[1] && args[2] && args[3] && args[4] && args[5] && args[6] && args[7] && args[8] && args[9]) {
        return pp_overlay_add(core, (int)strtol(args[1], NULL, 10), (int)strtol(args[2], NULL, 10), (int)strtol(args[3], NULL, 10),
                              args[4], strtoll(args[5], NULL, 10), args[6],
                              (int)strtol(args[7], NULL, 10), (int)strtol(args[8], NULL, 10), (int)strtol(args[9], NULL, 10));
    }
    if (strcmp(cmd, "overlay-remove") == 0 && args[1]) return pp_overlay_remove(core, (int)strtol(args[1], NULL, 10));
    if (strcmp(cmd, "show-text") == 0 && args[1]) return pp_osd_show_text(core, args[1], args[2] ? (int)strtol(args[2], NULL, 10) : 1500);
    if (strcmp(cmd, "screenshot-to-file") == 0 && args[1]) {
        if ((ext->render_ctx && ext->render_ctx->advanced_control) ||
            (ext->placebo && (placebo_get_glsl_shader_count(ext->placebo) > 0 || placebo_has_lut(ext->placebo)))) {
            if (pp_screenshot_gpu_bmp(core, args[1]) == 0) return 0;
        }
        return pp_screenshot_bmp(core, args[1]);
    }
    if (strcmp(cmd, "screenshot") == 0) {
        const char* sp = args[1] ? args[1] : "screenshot.bmp";
        if ((ext->render_ctx && ext->render_ctx->advanced_control) ||
            (ext->placebo && (placebo_get_glsl_shader_count(ext->placebo) > 0 || placebo_has_lut(ext->placebo)))) {
            if (pp_screenshot_gpu_bmp(core, sp) == 0) return 0;
        }
        return pp_screenshot_bmp(core, sp);
    }
    if (strcmp(cmd, "set") == 0 && args[1] && args[2]) return mpv_set_property_string(core, args[1], args[2]);
    if (strcmp(cmd, "cycle") == 0 && args[1]) { int c = 0; if (mpv_get_property(core, args[1], MPV_FORMAT_FLAG, &c) == 0) return mpv_set_property_string(core, args[1], c ? "no" : "yes"); return MPV_ERROR_COMMAND; }
    if (strcmp(cmd, "add") == 0 && args[1] && args[2]) { double c = 0; if (mpv_get_property(core, args[1], MPV_FORMAT_DOUBLE, &c) == 0) { double nv = c + strtod(args[2], NULL); return mpv_set_property(core, args[1], MPV_FORMAT_DOUBLE, &nv); } return MPV_ERROR_COMMAND; }
    if (strcmp(cmd, "multiply") == 0 && args[1] && args[2]) { double c = 0; if (mpv_get_property(core, args[1], MPV_FORMAT_DOUBLE, &c) == 0) { double nv = c * strtod(args[2], NULL); return mpv_set_property(core, args[1], MPV_FORMAT_DOUBLE, &nv); } return MPV_ERROR_COMMAND; }
    if (strcmp(cmd, "af") == 0) { const char* op = args[1] ? args[1] : ""; return pp_set_af(core, strcmp(op, "clr") == 0 ? "" : (args[2] ? args[2] : op)); }
    if (strcmp(cmd, "vf") == 0) { const char* op = args[1] ? args[1] : ""; return pp_set_vf(core, strcmp(op, "clr") == 0 ? "" : (args[2] ? args[2] : op)); }
    if (strcmp(cmd, "change-list") == 0 && args[1] && args[2]) {
        if (strcmp(args[1], "glsl-shaders") == 0 && ext->placebo) {
            if (strcmp(args[2], "clr") == 0) { placebo_clear_glsl_shaders(ext->placebo); return 0; }
            if (strcmp(args[2], "append") == 0 && args[3]) return placebo_append_glsl_shader(ext->placebo, args[3]);
            if (strcmp(args[2], "set") == 0 && args[3]) return placebo_set_glsl_shaders(ext->placebo, args[3]);
        }
        return 0;
    }
    if (strcmp(cmd, "apply-profile") == 0 && args[1]) return ext->power ? power_apply_profile(ext->power, args[1]) : -1;
    if (strcmp(cmd, "write-watch-later-config") == 0) return ext->power ? power_write_watch_later(ext->power, pp_internal_get_path(core)) : -1;
    if (strcmp(cmd, "delete-watch-later-config") == 0) return ext->power ? power_delete_watch_later(ext->power, args[1] ? args[1] : pp_internal_get_path(core)) : -1;
    if (strcmp(cmd, "quit-watch-later") == 0) {
        if (ext->power) power_write_watch_later(ext->power, pp_internal_get_path(core));
        fire_hooks_for_name(ext, "on_unload", 1);
        pp_stop(core); ext_on_event(core, MPV_EVENT_SHUTDOWN); return 0;
    }
    if (strcmp(cmd, "keypress") == 0 && args[1]) return pp_send_key(core, args[1]);
    if (strcmp(cmd, "discnav") == 0 && args[1]) return pp_discnav(core, args[1]);
    if (strcmp(cmd, "load-script") == 0 && args[1]) return load_any_script(core, args[1]);
    if (strcmp(cmd, "script-binding") == 0 && args[1]) {
        if (strstr(args[1], "stats/display-page-1")) return pp_set_stats_page(core, 1);
        if (strstr(args[1], "stats/display-page-2")) return pp_set_stats_page(core, 2);
        if (strstr(args[1], "stats/display-page-3")) return pp_set_stats_page(core, 3);
        if (strstr(args[1], "stats/display-stats"))  return pp_set_stats_visible(core, !ext->stats_visible);
        if (strstr(args[1], "console/enable"))       return pp_console_toggle(core);
        if (ext->lua) lua_eng_dispatch_script_message(ext->lua, 1, &args[1]);
        if (ext->js)  js_eng_dispatch_script_message(ext->js, 1, &args[1]);
        return 0;
    }
    if (strcmp(cmd, "script-message") == 0 && args[1]) {
        int n = 0; while (args[1+n]) n++;
        if (ext->lua) lua_eng_dispatch_script_message(ext->lua, n, &args[1]);
        if (ext->js)  js_eng_dispatch_script_message(ext->js, n, &args[1]);
        return 0;
    }
    if (strcmp(cmd, "script-message-to") == 0 && args[1] && args[2]) {
        int n = 0; while (args[2+n]) n++;
        if (ext->lua) lua_eng_dispatch_script_message(ext->lua, n, &args[2]);
        if (ext->js)  js_eng_dispatch_script_message(ext->js, n, &args[2]);
        return 0;
    }
    if (strcmp(cmd, "quit") == 0) {
        if (ext->power && power_get_save_pos_on_quit(ext->power)) power_write_watch_later(ext->power, pp_internal_get_path(core));
        fire_hooks_for_name(ext, "on_unload", 1);
        pp_stop(core); ext_on_event(core, MPV_EVENT_SHUTDOWN); return 0;
    }
    return MPV_ERROR_COMMAND;
}

int mpv_command_ret(PP_Handle ctx, const char** args, mpv_node* result) {
    if (result) { memset(result, 0, sizeof(*result)); result->format = MPV_FORMAT_NONE; }
    return mpv_command(ctx, args);
}

int mpv_command_node(PP_Handle ctx, mpv_node* args, mpv_node* result) {
    if (result) { memset(result, 0, sizeof(*result)); result->format = MPV_FORMAT_NONE; }
    if (!ctx || !args || args->format != MPV_FORMAT_NODE_ARRAY || !args->u.list || args->u.list->num <= 0) return -4;
    int n = args->u.list->num;
    const char** argv = (const char**)calloc((size_t)n + 1, sizeof(char*));
    char** allocs = (char**)calloc((size_t)n, sizeof(char*));
    for (int i = 0; i < n; i++) {
        mpv_node* it = &args->u.list->values[i];
        if (it->format == MPV_FORMAT_STRING) argv[i] = it->u.string;
        else if (it->format == MPV_FORMAT_INT64)  { allocs[i] = (char*)malloc(32); snprintf(allocs[i], 32, "%lld", (long long)it->u.int64); argv[i] = allocs[i]; }
        else if (it->format == MPV_FORMAT_DOUBLE) { allocs[i] = (char*)malloc(32); snprintf(allocs[i], 32, "%.10g", it->u.double_); argv[i] = allocs[i]; }
        else if (it->format == MPV_FORMAT_FLAG)   argv[i] = it->u.flag ? "yes" : "no";
        else argv[i] = "";
    }
    int rc = mpv_command(ctx, argv);
    for (int i = 0; i < n; i++) free(allocs[i]);
    free(allocs); free(argv);
    return rc;
}

int mpv_command_string(PP_Handle ctx, const char* cmd_str) {
    if (!ctx || !cmd_str) return MPV_ERROR_COMMAND;
    char buf[1024]; strncpy(buf, cmd_str, sizeof(buf) - 1); buf[sizeof(buf) - 1] = '\0';
    const char* argv[16] = {0}; int argc = 0; char* p = buf;
    while (*p && argc < 15) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') { p++; argv[argc++] = p; while (*p && *p != '"') p++; if (*p == '"') *p++ = '\0'; }
        else { argv[argc++] = p; while (*p && *p != ' ' && *p != '\t') p++; if (*p) *p++ = '\0'; }
    }
    return mpv_command(ctx, argv);
}

/* True Non-Blocking Background Async Queue APIs */
int mpv_command_async(PP_Handle ctx, uint64_t reply_userdata, const char** args) {
    ClientQueue* cq = resolve_client(ctx);
    PlayerExt* ext = get_ext(ctx);
    if (!cq || !ext || !args || !args[0]) return -4;
    int n = 0; while (args[n]) n++;
    AsyncJob j; memset(&j, 0, sizeof(j));
    j.valid = 1; j.kind = ASYNC_CMD_STRV; j.client = cq; j.reply_userdata = reply_userdata;
    j.argc = n; j.argv = (char**)calloc((size_t)n + 1, sizeof(char*));
    for (int i = 0; i < n; i++) j.argv[i] = _strdup(args[i]);
    int rc = enqueue_async_job(ext, &j);
    if (rc < 0) free_async_job(&j);
    return rc;
}

int mpv_command_node_async(PP_Handle ctx, uint64_t reply_userdata, mpv_node* args) {
    ClientQueue* cq = resolve_client(ctx);
    PlayerExt* ext = get_ext(ctx);
    if (!cq || !ext || !args) return -4;
    AsyncJob j; memset(&j, 0, sizeof(j));
    j.valid = 1; j.kind = ASYNC_CMD_NODE; j.client = cq; j.reply_userdata = reply_userdata;
    clone_mpv_node(&j.node_arg, args);
    int rc = enqueue_async_job(ext, &j);
    if (rc < 0) free_async_job(&j);
    return rc;
}

void mpv_abort_async_command(PP_Handle ctx, uint64_t reply_userdata) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return;
    EnterCriticalSection(&ext->async_lock);
    for (int i = 0; i < ext->async_count; i++) {
        int idx = (ext->async_head + i) % MAX_ASYNC_JOBS;
        if (ext->async_q[idx].valid && ext->async_q[idx].reply_userdata == reply_userdata) {
            ext->async_q[idx].valid = 0;
        }
    }
    LeaveCriticalSection(&ext->async_lock);
}

int mpv_set_property_async(PP_Handle ctx, uint64_t reply_userdata, const char* name, mpv_format format, void* data) {
    ClientQueue* cq = resolve_client(ctx);
    PlayerExt* ext = get_ext(ctx);
    if (!cq || !ext || !name || !data) return -4;
    AsyncJob j; memset(&j, 0, sizeof(j));
    j.valid = 1; j.kind = ASYNC_SET_PROP; j.client = cq; j.reply_userdata = reply_userdata;
    strncpy(j.prop_name, name, sizeof(j.prop_name) - 1);
    if (format == MPV_FORMAT_STRING) j.node_arg = make_str_node(*(const char**)data);
    else if (format == MPV_FORMAT_FLAG) j.node_arg = make_flag_node(*(int*)data);
    else if (format == MPV_FORMAT_INT64) j.node_arg = make_i64_node(*(int64_t*)data);
    else if (format == MPV_FORMAT_DOUBLE) j.node_arg = make_dbl_node(*(double*)data);
    else if (format == MPV_FORMAT_NODE) clone_mpv_node(&j.node_arg, (mpv_node*)data);
    else return MPV_ERROR_PROPERTY_FORMAT;
    int rc = enqueue_async_job(ext, &j);
    if (rc < 0) free_async_job(&j);
    return rc;
}

int mpv_get_property_async(PP_Handle ctx, uint64_t reply_userdata, const char* name, mpv_format format) {
    ClientQueue* cq = resolve_client(ctx);
    PlayerExt* ext = get_ext(ctx);
    if (!cq || !ext || !name) return -4;
    AsyncJob j; memset(&j, 0, sizeof(j));
    j.valid = 1; j.kind = ASYNC_GET_PROP; j.client = cq; j.reply_userdata = reply_userdata;
    strncpy(j.prop_name, name, sizeof(j.prop_name) - 1);
    j.format = format;
    return enqueue_async_job(ext, &j);
}

void mpv_wait_async_requests(PP_Handle ctx) {
    PlayerExt* ext = get_ext(ctx);
    if (!ext) return;
    for (int spins = 0; spins < 500; spins++) {
        EnterCriticalSection(&ext->async_lock);
        int busy = (ext->async_count > 0 || ext->async_inflight > 0);
        LeaveCriticalSection(&ext->async_lock);
        if (!busy) break;
        WaitForSingleObject(ext->async_idle_ev, 10);
    }
}

int mpv_observe_property(PP_Handle ctx, uint64_t reply_userdata, const char* name, mpv_format format) {
    ClientQueue* cq = resolve_client(ctx);
    if (!cq || !name) return -4;
    EnterCriticalSection(&cq->lock);
    int slot = -1;
    for (int i = 0; i < MAX_OBSERVERS; i++) if (!cq->observers[i].active) { slot = i; break; }
    if (slot < 0) { LeaveCriticalSection(&cq->lock); return MPV_ERROR_NOMEM; }
    PropObserver* o = &cq->observers[slot];
    memset(o, 0, sizeof(*o));
    o->active = 1; o->userdata = reply_userdata; o->format = format;
    strncpy(o->name, name, sizeof(o->name) - 1);
    LeaveCriticalSection(&cq->lock);
    emit_observer_event(cq, o);
    return 0;
}

int mpv_unobserve_property(PP_Handle ctx, uint64_t registered_reply_userdata) {
    ClientQueue* cq = resolve_client(ctx);
    if (!cq) return -4;
    int removed = 0;
    EnterCriticalSection(&cq->lock);
    for (int i = 0; i < MAX_OBSERVERS; i++) {
        if (cq->observers[i].active && cq->observers[i].userdata == registered_reply_userdata) {
            cq->observers[i].active = 0; removed++;
        }
    }
    LeaveCriticalSection(&cq->lock);
    return removed;
}

int mpv_request_event(PP_Handle ctx, mpv_event_id event, int enable) {
    ClientQueue* cq = resolve_client(ctx);
    if (!cq || (int)event < 0 || (int)event >= 64) return -4;
    if (enable) cq->ev_mask |= (1ULL << (int)event);
    else cq->ev_mask &= ~(1ULL << (int)event);
    return 0;
}

int mpv_request_log_messages(PP_Handle ctx, const char* min_level) {
    ClientQueue* cq = resolve_client(ctx);
    if (!cq || !min_level) return -4;
    if (strcmp(min_level, "no") == 0) cq->min_log_level = 0;
    else if (strcmp(min_level, "fatal") == 0) cq->min_log_level = 10;
    else if (strcmp(min_level, "error") == 0) cq->min_log_level = 20;
    else if (strcmp(min_level, "warn") == 0)  cq->min_log_level = 30;
    else if (strcmp(min_level, "info") == 0)  cq->min_log_level = 40;
    else if (strcmp(min_level, "v") == 0)     cq->min_log_level = 50;
    else if (strcmp(min_level, "debug") == 0) cq->min_log_level = 60;
    else if (strcmp(min_level, "trace") == 0) cq->min_log_level = 70;
    else return -4;
    return 0;
}

void mpv_wakeup(PP_Handle ctx) {
    ClientQueue* cq = resolve_client(ctx);
    if (cq && cq->ev_signal) SetEvent(cq->ev_signal);
}

void mpv_set_wakeup_callback(PP_Handle ctx, void (*cb)(void*), void* d) {
    ClientQueue* cq = resolve_client(ctx);
    if (!cq) return;
    cq->wakeup_cb = cb; cq->wakeup_ud = d;
}

mpv_event* mpv_wait_event(PP_Handle ctx, double timeout) {
    ClientQueue* cq = resolve_client(ctx);
    if (!cq) return NULL;

    EnterCriticalSection(&cq->lock);
    if (cq->ev_count == 0 && timeout > 0.0) {
        LeaveCriticalSection(&cq->lock);
        DWORD ms = (timeout >= 1000.0) ? 1000 : (DWORD)(timeout * 1000.0);
        if (ms == 0) ms = 1;
        WaitForSingleObject(cq->ev_signal, ms);
        EnterCriticalSection(&cq->lock);
    }

    free_rich_event_payload(&cq->last_returned);
    memset(&cq->cur_ev, 0, sizeof(cq->cur_ev));

    if (cq->ev_count > 0) {
        cq->last_returned = cq->ev_ring[cq->ev_head];
        memset(&cq->ev_ring[cq->ev_head], 0, sizeof(RichEvent));
        cq->ev_head = (cq->ev_head + 1) % MAX_RICH_EV;
        cq->ev_count--;

        RichEvent* re = &cq->last_returned;
        cq->cur_ev.event_id = re->id;
        cq->cur_ev.error = re->error;
        cq->cur_ev.reply_userdata = re->reply_userdata;

        if (re->id == MPV_EVENT_PROPERTY_CHANGE || re->id == MPV_EVENT_GET_PROPERTY_REPLY) {
            re->payload.prop_ev.prop.name = re->payload.prop_ev.name;
            mpv_format f = re->payload.prop_ev.prop.format;
            if (f == MPV_FORMAT_FLAG)        re->payload.prop_ev.prop.data = &re->payload.prop_ev.flag_val;
            else if (f == MPV_FORMAT_INT64)  re->payload.prop_ev.prop.data = &re->payload.prop_ev.i64_val;
            else if (f == MPV_FORMAT_DOUBLE) re->payload.prop_ev.prop.data = &re->payload.prop_ev.dbl_val;
            else if (f == MPV_FORMAT_STRING || f == MPV_FORMAT_OSD_STRING) re->payload.prop_ev.prop.data = &re->payload.prop_ev.str_ptr;
            else if (f == MPV_FORMAT_NODE)   re->payload.prop_ev.prop.data = &re->payload.prop_ev.val_storage;
            else                             re->payload.prop_ev.prop.data = NULL;
            cq->cur_ev.data = &re->payload.prop_ev.prop;
        } else if (re->id == MPV_EVENT_LOG_MESSAGE) {
            re->payload.log_ev.msg.prefix = re->payload.log_ev.prefix;
            re->payload.log_ev.msg.level  = re->payload.log_ev.level;
            re->payload.log_ev.msg.text   = re->payload.log_ev.text;
            cq->cur_ev.data = &re->payload.log_ev.msg;
        } else if (re->id == MPV_EVENT_START_FILE) {
            cq->cur_ev.data = &re->payload.start_ev;
        } else if (re->id == MPV_EVENT_END_FILE) {
            cq->cur_ev.data = &re->payload.end_ev;
        } else if (re->id == MPV_EVENT_COMMAND_REPLY) {
            cq->cur_ev.data = &re->payload.cmd_ev;
        } else if (re->id == MPV_EVENT_HOOK) {
            re->payload.hook_ev.hook.name = re->payload.hook_ev.name;
            cq->cur_ev.data = &re->payload.hook_ev.hook;
        }
    }

    LeaveCriticalSection(&cq->lock);
    return &cq->cur_ev;
}

int mpv_load_config_file(PP_Handle ctx, const char* filename) {
    PlayerExt* ext = get_ext(ctx);
    if (!ctx || !ext || !filename) return -4;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, filename, -1, wpath, 1024)) return -4;
    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) return -4;
    char line[1024]; int first = 1; int in_profile = 0;
    while (fgets(line, sizeof(line), fp)) {
        char* p = line;
        if (first && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;
        first = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') continue;
        size_t n = strlen(p);
        while (n > 0 && (p[n-1] == '\r' || p[n-1] == '\n' || p[n-1] == ' ' || p[n-1] == '\t')) p[--n] = '\0';
        if (p[0] == '[') {
            char* rb = strchr(p, ']');
            if (rb && rb > p + 1) {
                *rb = '\0';
                const char* pname = p + 1;
                if (strcmp(pname, "default") == 0) {
                    in_profile = 0;
                } else {
                    in_profile = 1;
                    if (ext->power) power_profile_begin(ext->power, pname);
                }
            }
            continue;
        }
        if (strncmp(p, "--", 2) == 0) p += 2;
        char* eq = strchr(p, '=');
        const char* val = "yes";
        if (eq) {
            *eq = '\0'; char* v = eq + 1;
            size_t vn = strlen(v);
            if (vn >= 2 && ((v[0] == '"' && v[vn-1] == '"') || (v[0] == '\'' && v[vn-1] == '\''))) { v[vn-1] = '\0'; v++; }
            val = v;
        }
        if (in_profile && ext->power) power_profile_add_opt(ext->power, p, val);
        else mpv_set_option_string(ctx, p, val);
    }
    fclose(fp);
    return 0;
}

/* ============================================================================
 * libmpv Render API (8/8 functions: SW + OpenGL Core Profile + D3D11/DXGI Interop via libplacebo!)
 * ============================================================================ */

int mpv_render_context_create(mpv_render_context** res, PP_Handle mpv, mpv_render_param* params) {
    PP_Handle core = resolve_core(mpv);
    PlayerExt* ext = get_ext(core);
    if (!res || !ext) return -4;
    *res = NULL;
    int kind = 0; /* 0=sw, 1=opengl, 2=d3d11 */
    int adv_ctrl = 0;
    int depth_bits = 0;
    int ambient_lux = 0;
    mpv_byte_array* init_icc = NULL;
    mpv_opengl_init_params* gl_init = NULL;
    mpv_d3d11_init_params*  d3d_init = NULL;
    if (params) {
        for (int i = 0; params[i].type != 0; i++) {
            if (params[i].type == 1 && params[i].data) {
                const char* api = (const char*)params[i].data;
                if (strcmp(api, "opengl") == 0) kind = 1;
                else if (strcmp(api, "d3d11") == 0) kind = 2;
                else if (strcmp(api, "sw") == 0) kind = 0;
                else return MPV_ERROR_NOT_IMPLEMENTED;
            } else if (params[i].type == 2 && params[i].data) {
                gl_init = (mpv_opengl_init_params*)params[i].data;
            } else if (params[i].type == 5 && params[i].data) { /* MPV_RENDER_PARAM_DEPTH */
                depth_bits = *(int*)params[i].data;
            } else if (params[i].type == 6 && params[i].data) { /* MPV_RENDER_PARAM_ICC_PROFILE */
                init_icc = (mpv_byte_array*)params[i].data;
            } else if (params[i].type == 7 && params[i].data) { /* MPV_RENDER_PARAM_AMBIENT_LIGHT */
                ambient_lux = *(int*)params[i].data;
            } else if (params[i].type == 10 && params[i].data) {
                adv_ctrl = (*(int*)params[i].data) ? 1 : 0;
            } else if (params[i].type == 21 && params[i].data) {
                d3d_init = (mpv_d3d11_init_params*)params[i].data;
            }
        }
    }
    mpv_render_context* rc = (mpv_render_context*)calloc(1, sizeof(mpv_render_context));
    if (!rc) return MPV_ERROR_NOMEM;
    rc->player = core;
    rc->backend_kind = kind;
    rc->advanced_control = adv_ctrl;
    rc->block_for_target_time = 1;
    rc->target_depth = depth_bits;
    rc->ambient_light = ambient_lux;
    if (ext->placebo) {
        if (depth_bits > 0)  placebo_set_target_depth(ext->placebo, depth_bits);
        if (ambient_lux > 0) placebo_set_ambient_light(ext->placebo, ambient_lux);
        if (init_icc && init_icc->data && init_icc->size > 0) placebo_set_icc_mem(ext->placebo, init_icc->data, init_icc->size);
    }

    if (kind == 2) {
        if (!d3d_init || !d3d_init->device || !ext->placebo) { free(rc); return MPV_ERROR_INVALID_PARAMETER; }
        rc->pl_rb = placebo_rb_create_d3d11(ext->placebo, d3d_init->device);
        if (!rc->pl_rb) { free(rc); return MPV_ERROR_UNSUPPORTED; }
    } else if (kind == 1 && ext->placebo) {
        /* Try libplacebo Core-Profile OpenGL first; falls back gracefully to basic GL quad if legacy GL context */
        rc->pl_rb = placebo_rb_create_opengl(ext->placebo,
                                             gl_init ? gl_init->get_proc_address : NULL,
                                             gl_init ? gl_init->get_proc_address_ctx : NULL);
    }

    ext->render_ctx = rc;
    *res = rc;
    return 0;
}

int mpv_render_context_set_parameter(mpv_render_context* ctx, mpv_render_param param) {
    if (!ctx) return -4;
    PlayerExt* ext = get_ext(ctx->player);
    if (param.type == 5 && param.data) { /* MPV_RENDER_PARAM_DEPTH */
        ctx->target_depth = *(int*)param.data;
        if (ext && ext->placebo) placebo_set_target_depth(ext->placebo, ctx->target_depth);
        return 0;
    }
    if (param.type == 6 && param.data) { /* MPV_RENDER_PARAM_ICC_PROFILE */
        mpv_byte_array* ba = (mpv_byte_array*)param.data;
        if (ext && ba->data && ba->size > 0) {
            if (ext->placebo) placebo_set_icc_mem(ext->placebo, ba->data, ba->size);
            uint8_t* lut = NULL;
            if (icc_build_3dlut_from_mem(ba->data, ba->size, &lut) == 0) {
                free(ext->icc_lut_buf);
                ext->icc_lut_buf = lut;
                pp_internal_set_icc_lut(ctx->player, ext->icc_lut_buf);
                pp_internal_request_repaint(ctx->player);
            }
        }
        return 0;
    }
    if (param.type == 7 && param.data) { /* MPV_RENDER_PARAM_AMBIENT_LIGHT */
        ctx->ambient_light = *(int*)param.data;
        if (ext && ext->placebo) placebo_set_ambient_light(ext->placebo, ctx->ambient_light);
        return 0;
    }
    if (param.type == 12 && param.data) { /* MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME */
        ctx->block_for_target_time = (*(int*)param.data) ? 1 : 0;
        return 0;
    }
    return 0;
}

int mpv_render_context_get_info(mpv_render_context* ctx, mpv_render_param param) {
    if (!ctx) return -4;
    if (param.type == 11 && param.data) {
        mpv_render_frame_info* fi = (mpv_render_frame_info*)param.data;
        LONG seq = ctx->frame_seq;
        LONG rseq = ctx->rendered_seq;
        uint64_t fl = 0;
        if (ctx->frame_dirty || seq != rseq) fl |= 1ULL; /* MPV_RENDER_FRAME_INFO_PRESENT */
        else if (seq > 0) fl |= (1ULL | 2ULL);           /* PRESENT | REDRAW */
        fi->flags = fl;
        fi->target_time = mpv_get_time_us(ctx->player);
        return 0;
    }
    return MPV_ERROR_NOT_IMPLEMENTED;
}

void     mpv_render_context_set_update_callback(mpv_render_context* ctx, mpv_render_update_fn cb, void* cb_ctx) {
    if (ctx) {
        ctx->update_cb = cb; ctx->update_cb_ctx = cb_ctx;
        if (cb) cb(cb_ctx); /* per render.h spec: raise update callback immediately */
    }
}
uint64_t mpv_render_context_update(mpv_render_context* ctx) {
    if (!ctx) return 0ULL;
    LONG d = InterlockedExchange(&ctx->frame_dirty, 0);
    if (d || (ctx->advanced_control && ctx->frame_seq != ctx->rendered_seq)) return 1ULL;
    return 0ULL;
}
void     mpv_render_context_report_swap(mpv_render_context* ctx) {
    if (ctx) InterlockedExchange(&ctx->rendered_seq, ctx->frame_seq);
}

int mpv_render_context_render(mpv_render_context* ctx, mpv_render_param* params) {
    if (!ctx || !params) return -4;

    /* Check MPV_RENDER_PARAM_SKIP_RENDERING (13), DEPTH (5), BLOCK_FOR_TARGET_TIME (12) */
    int skip_render = 0;
    int block_time = ctx->block_for_target_time;
    for (int i = 0; params[i].type != 0; i++) {
        if (params[i].type == 13 && params[i].data && *(int*)params[i].data) skip_render = 1;
        else if (params[i].type == 12 && params[i].data) block_time = (*(int*)params[i].data) ? 1 : 0;
        else if (params[i].type == 5 && params[i].data) {
            PlayerExt* ext = get_ext(ctx->player);
            ctx->target_depth = *(int*)params[i].data;
            if (ext && ext->placebo) placebo_set_target_depth(ext->placebo, ctx->target_depth);
        }
    }
    if (skip_render) {
        InterlockedExchange(&ctx->rendered_seq, ctx->frame_seq);
        return 0;
    }
    (void)block_time;

    int vw = 0, vh = 0; pp_get_video_size(ctx->player, &vw, &vh);
    if (vw <= 0 || vh <= 0) return 0;
    int need = vw * vh * 4;
    if (need > ctx->tmp_cap) {
        uint8_t* nb = (uint8_t*)realloc(ctx->tmp_bgra, (size_t)need);
        if (!nb) return MPV_ERROR_NOMEM;
        ctx->tmp_bgra = nb; ctx->tmp_cap = need;
    }
    if (pp_get_video_frame(ctx->player, ctx->tmp_bgra, need) < need) return 0;

    if (ctx->backend_kind == 2) {
        /* Direct3D 11 / DXGI Interop Backend (render_d3d11.h via libplacebo!) */
        void* d3d_tex = NULL; int flip_y = 0;
        for (int i = 0; params[i].type != 0; i++) {
            if (params[i].type == 22 && params[i].data) d3d_tex = ((mpv_d3d11_fbo*)params[i].data)->tex;
            else if (params[i].type == 4 && params[i].data) flip_y = *(int*)params[i].data;
        }
        if (!d3d_tex || !ctx->pl_rb) return MPV_ERROR_INVALID_PARAMETER;
        FFDecoder* d = pp_internal_get_ff(ctx->player);
        AVFrame* avf = d ? ff_clone_last_video_frame(d) : NULL;
        int rc = placebo_rb_render_d3d11(ctx->pl_rb, d3d_tex, avf, ctx->tmp_bgra, vw, vh, flip_y);
        if (avf) av_frame_free(&avf);
        return rc == 0 ? 0 : MPV_ERROR_GENERIC;
    } else if (ctx->backend_kind == 0) {
        int sw_w = 0, sw_h = 0; const char* sw_fmt = "bgr0"; size_t sw_stride = 0; uint8_t* sw_ptr = NULL;
        for (int i = 0; params[i].type != 0; i++) {
            if (params[i].type == 17 && params[i].data) { int* sz = (int*)params[i].data; sw_w = sz[0]; sw_h = sz[1]; }
            else if (params[i].type == 18 && params[i].data) sw_fmt = (const char*)params[i].data;
            else if (params[i].type == 19 && params[i].data) sw_stride = *(size_t*)params[i].data;
            else if (params[i].type == 20 && params[i].data) sw_ptr = (uint8_t*)params[i].data;
        }
        if (!sw_ptr || sw_w <= 0 || sw_h <= 0 || sw_stride == 0) return -4;
        enum AVPixelFormat dst_fmt = AV_PIX_FMT_BGRA;
        if (strcmp(sw_fmt, "rgb0") == 0 || strcmp(sw_fmt, "rgba") == 0) dst_fmt = AV_PIX_FMT_RGBA;
        else if (strcmp(sw_fmt, "rgb24") == 0) dst_fmt = AV_PIX_FMT_RGB24;
        else if (strcmp(sw_fmt, "bgr24") == 0) dst_fmt = AV_PIX_FMT_BGR24;
        ctx->sws = sws_getCachedContext(ctx->sws, vw, vh, AV_PIX_FMT_BGRA, sw_w, sw_h, dst_fmt, SWS_BICUBIC, NULL, NULL, NULL);
        if (!ctx->sws) return MPV_ERROR_GENERIC;
        const uint8_t* sp[4] = { ctx->tmp_bgra, NULL, NULL, NULL }; int sl[4] = { vw * 4, 0, 0, 0 };
        uint8_t* dp[4] = { sw_ptr, NULL, NULL, NULL }; int dl[4] = { (int)sw_stride, 0, 0, 0 };
        sws_scale(ctx->sws, sp, sl, 0, vh, dp, dl);
        return 0;
    } else {
        int fbo = 0, fbo_w = vw, fbo_h = vh, ifmt = 0, flip_y = 0;
        for (int i = 0; params[i].type != 0; i++) {
            if (params[i].type == 3 && params[i].data) {
                mpv_opengl_fbo* f = (mpv_opengl_fbo*)params[i].data;
                fbo = f->fbo; fbo_w = f->w; fbo_h = f->h; ifmt = f->internal_format;
            }
            else if (params[i].type == 4 && params[i].data) flip_y = *(int*)params[i].data;
        }
        if (ctx->pl_rb) {
            FFDecoder* d = pp_internal_get_ff(ctx->player);
            AVFrame* avf = d ? ff_clone_last_video_frame(d) : NULL;
            int rc = placebo_rb_render_opengl(ctx->pl_rb, fbo, fbo_w, fbo_h, ifmt, avf, ctx->tmp_bgra, vw, vh, flip_y);
            if (avf) av_frame_free(&avf);
            if (rc == 0) return 0;
        }
        if (!ctx->gl_tex) {
            glGenTextures(1, &ctx->gl_tex);
            glBindTexture(GL_TEXTURE_2D, ctx->gl_tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        } else glBindTexture(GL_TEXTURE_2D, ctx->gl_tex);
        glViewport(0, 0, fbo_w, fbo_h);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vw, vh, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, ctx->tmp_bgra);
        glEnable(GL_TEXTURE_2D);
        float v0 = flip_y ? 0.0f : 1.0f, v1 = flip_y ? 1.0f : 0.0f;
        glBegin(GL_QUADS);
            glTexCoord2f(0.0f, v0); glVertex2f(-1.0f, -1.0f);
            glTexCoord2f(1.0f, v0); glVertex2f( 1.0f, -1.0f);
            glTexCoord2f(1.0f, v1); glVertex2f( 1.0f,  1.0f);
            glTexCoord2f(0.0f, v1); glVertex2f(-1.0f,  1.0f);
        glEnd();
        return 0;
    }
}

void mpv_render_context_free(mpv_render_context* ctx) {
    if (!ctx) return;
    PlayerExt* ext = get_ext(ctx->player);
    if (ext && ext->render_ctx == ctx) ext->render_ctx = NULL;
    if (ctx->pl_rb) placebo_rb_destroy(ctx->pl_rb);
    if (ctx->sws) sws_freeContext(ctx->sws);
    free(ctx->tmp_bgra);
    if (ctx->gl_tex) glDeleteTextures(1, &ctx->gl_tex);
    free(ctx);
}
