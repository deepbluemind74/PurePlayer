/*
 * PurePlayer.dll - Full libplacebo 7.360.1 Multi-Backend Renderer (Vulkan / D3D11 / OpenGL),
 * Disk Shader/ICC Cache (pl_cache), .cube 3D-LUT, HDR Contrast-Recovery/Gamut/Target-Peak,
 * pl_queue Frame-Interpolation, GPU Screenshot Readback, Pro-OSC, 3-Page Stats Graph & Live Console
 */

#define COBJMACROS
#define PL_STATIC 1
#define PL_LIBAV_IMPLEMENTATION 1
#define VK_USE_PLATFORM_WIN32_KHR 1

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <gl/gl.h>
#include <zlib.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <ctype.h>

#include <libplacebo/d3d11.h>
#include <libplacebo/vulkan.h>
#include <libplacebo/opengl.h>
#include <libplacebo/cache.h>
#include <libplacebo/renderer.h>
#include <libplacebo/shaders/custom.h>
#include <libplacebo/shaders/colorspace.h>
#include <libplacebo/shaders/dithering.h>
#include <libplacebo/shaders/sampling.h>
#include <libplacebo/shaders/lut.h>
#include <libplacebo/gamut_mapping.h>
#include <libplacebo/filters.h>
#include <libplacebo/utils/frame_queue.h>
#include <libplacebo/utils/libav.h>
#include <libdovi/rpu_parser.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/dovi_meta.h>

#include "placebo_renderer.h"

/* Static zlib __imp_ bridge for MSYS2 libarchive.a (0 external DLLs!) */
void* __imp_crc32                = (void*)crc32;
void* __imp_inflate              = (void*)inflate;
void* __imp_inflateEnd           = (void*)inflateEnd;
void* __imp_inflateInit_         = (void*)inflateInit_;
void* __imp_inflateInit2_        = (void*)inflateInit2_;
void* __imp_inflateReset         = (void*)inflateReset;
void* __imp_inflateSetDictionary = (void*)inflateSetDictionary;

/* Dynamic Vulkan loader -> ZERO static import on vulkan-1.dll! */
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst, const char* name) {
    static HMODULE hvk = NULL;
    static PFN_vkGetInstanceProcAddr fn = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        hvk = LoadLibraryW(L"vulkan-1.dll");
        if (hvk) fn = (PFN_vkGetInstanceProcAddr)GetProcAddress(hvk, "vkGetInstanceProcAddr");
    }
    return fn ? fn(inst, name) : NULL;
}

/* External player actions invoked by Pro-OSC, Stats & Live Console */
extern int    pp_toggle_pause(void* ctx);
extern int    pp_seek(void* ctx, double sec);
extern double pp_get_duration(void* ctx);
extern int    pp_set_mute(void* ctx, int mute);
extern int    pp_get_mute(void* ctx);
extern int    pp_set_volume(void* ctx, double vol);
extern double pp_get_volume(void* ctx);
extern int    pp_get_chapter_count(void* ctx);
extern int    pp_get_chapter_info(void* ctx, int idx, double* out_s, double* out_e, char* t, int sz);
extern int    pp_get_track_counts(void* ctx, int* out_v, int* out_a);
extern int    pp_get_sub_track_count(void* ctx);
extern int    pp_set_audio_track(void* ctx, int idx);
extern int    pp_set_sub_track(void* ctx, int idx);
extern int    pp_internal_get_cur_tracks(void* ctx, int* v, int* a);
extern int    mpv_command_string(void* ctx, const char* cmd);
extern void   pp_internal_request_repaint(void* ctx);
extern int    power_dispatch_vk_key(void* ctx, UINT vk, int ctrl, int shift, int alt);

#define MAX_GLSL_SHADERS 16

typedef struct GlslShaderSlot {
    char*                 path;
    char*                 source;
    size_t                source_len;
    const struct pl_hook* hook;
} GlslShaderSlot;

struct PlaceboCtx {
    CRITICAL_SECTION lock;
    pl_log           log;
    pl_cache         cache;
    char             cache_dir[512];

    int              req_gpu_api;
    char             active_api[16];

    pl_d3d11         d3d11;
    pl_vk_inst       vk_inst;
    pl_vulkan        vk;
    VkSurfaceKHR     vk_surface;
    pl_gpu           gpu;
    pl_swapchain     swapchain;
    pl_renderer      renderer;
    pl_queue         frame_queue;
    HWND             hwnd;
    int              win_w, win_h;

    pl_tex           bgra_tex;
    pl_tex           ov_tex;
    pl_tex           plane_tex[4];
    pl_tex           shot_tex;

    char             scaler_name[64];
    char             tscale_name[64];
    char             tm_name[64];
    char             gamut_map_name[64];
    int              interpolation;
    int              deband;
    int              dither;
    int              hdr_peak_detect;
    float            hdr_contrast_recovery;
    float            target_peak;
    int              ambient_light_lux;
    int              target_depth_bits;
    int              last_src_bit_depth;
    float            last_hdr_max_luma;
    float            last_hdr_max_cll;
    int              last_has_dovi;
    float            brightness, contrast, saturation, gamma;
    int              keep_aspect, flip_x, flip_y, rotate_deg;

    /* External .cube 3D-LUT */
    struct pl_custom_lut* cube_lut;
    char                  lut_path[512];

    /* Custom GLSL user shaders */
    GlslShaderSlot   shaders[MAX_GLSL_SHADERS];
    int              shader_count;
    char             shader_list_str[2048];
    int              shaders_dirty;

    /* ICC Profile */
    uint8_t*         icc_data;
    size_t           icc_size;
    uint64_t         icc_sig;
    char             icc_path[512];
};

static uint64_t fnv1a_64(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; i++) { h ^= (uint64_t)p[i]; h *= 1099511628211ULL; }
    return h ? h : 1ULL;
}

static char* read_file_utf8(const char* utf8_path, size_t* out_len) {
    if (!utf8_path || !*utf8_path) return NULL;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return NULL;
    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    if (sz <= 0 || sz > 32 * 1024 * 1024) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    return buf;
}

static void cache_file_path_w(const char* dir_utf8, wchar_t* out_w, size_t cap) {
    wchar_t wdir[512] = {0};
    MultiByteToWideChar(CP_UTF8, 0, dir_utf8, -1, wdir, 512);
    CreateDirectoryW(wdir, NULL);
    _snwprintf(out_w, cap, L"%ls\\pureplayer_placebo.cache", wdir);
}

static void load_cache_from_disk_locked(PlaceboCtx* pc) {
    if (!pc->cache || !pc->cache_dir[0]) return;
    wchar_t wf[1024];
    cache_file_path_w(pc->cache_dir, wf, 1024);
    FILE* fp = _wfopen(wf, L"rb");
    if (fp) {
        pl_cache_load_file(pc->cache, fp);
        fclose(fp);
    }
}

static int save_cache_to_disk_locked(PlaceboCtx* pc) {
    if (!pc->cache || !pc->cache_dir[0]) return -1;
    wchar_t wf[1024];
    cache_file_path_w(pc->cache_dir, wf, 1024);
    FILE* fp = _wfopen(wf, L"wb");
    if (!fp) return -1;
    int saved = pl_cache_save_file(pc->cache, fp);
    fclose(fp);
    return saved;
}

static void destroy_primary_hooks(PlaceboCtx* pc) {
    for (int i = 0; i < pc->shader_count; i++) {
        if (pc->shaders[i].hook) pl_mpv_user_shader_destroy(&pc->shaders[i].hook);
    }
}

static void compile_primary_hooks_locked(PlaceboCtx* pc) {
    if (!pc->gpu || !pc->shaders_dirty) return;
    destroy_primary_hooks(pc);
    for (int i = 0; i < pc->shader_count; i++) {
        if (pc->shaders[i].source && pc->shaders[i].source_len > 0) {
            pc->shaders[i].hook = pl_mpv_user_shader_parse(pc->gpu, pc->shaders[i].source, pc->shaders[i].source_len);
        }
    }
    pc->shaders_dirty = 0;
}

static void destroy_gpu_backend_locked(PlaceboCtx* pc) {
    save_cache_to_disk_locked(pc);
    destroy_primary_hooks(pc);
    if (pc->frame_queue) pl_queue_destroy(&pc->frame_queue);
    if (pc->gpu) {
        if (pc->bgra_tex) pl_tex_destroy(pc->gpu, &pc->bgra_tex);
        if (pc->ov_tex)   pl_tex_destroy(pc->gpu, &pc->ov_tex);
        if (pc->shot_tex) pl_tex_destroy(pc->gpu, &pc->shot_tex);
        for (int i = 0; i < 4; i++) if (pc->plane_tex[i]) pl_tex_destroy(pc->gpu, &pc->plane_tex[i]);
    }
    if (pc->renderer)  pl_renderer_destroy(&pc->renderer);
    if (pc->swapchain) pl_swapchain_destroy(&pc->swapchain);
    if (pc->vk)        pl_vulkan_destroy(&pc->vk);
    if (pc->vk_surface && pc->vk_inst) {
        PFN_vkDestroySurfaceKHR pfn = (PFN_vkDestroySurfaceKHR)vkGetInstanceProcAddr(pc->vk_inst->instance, "vkDestroySurfaceKHR");
        if (pfn) pfn(pc->vk_inst->instance, pc->vk_surface, NULL);
        pc->vk_surface = VK_NULL_HANDLE;
    }
    if (pc->vk_inst)   pl_vk_inst_destroy(&pc->vk_inst);
    if (pc->d3d11)     pl_d3d11_destroy(&pc->d3d11);
    pc->gpu = NULL;
    strcpy(pc->active_api, "none");
}

static int init_d3d11_backend_locked(PlaceboCtx* pc, HWND hwnd, int w, int h) {
    struct pl_d3d11_params dparams = pl_d3d11_default_params;
    dparams.allow_software = true;
    dparams.flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    pc->d3d11 = pl_d3d11_create(pc->log, &dparams);
    if (!pc->d3d11) {
        dparams.flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        pc->d3d11 = pl_d3d11_create(pc->log, &dparams);
    }
    if (!pc->d3d11) return -1;

    if (pc->d3d11->device) {
        ID3D10Multithread* mt = NULL;
        if (SUCCEEDED(ID3D11Device_QueryInterface(pc->d3d11->device, &IID_ID3D10Multithread, (void**)&mt)) && mt) {
            ID3D10Multithread_SetMultithreadProtected(mt, TRUE);
            ID3D10Multithread_Release(mt);
        }
    }

    pc->gpu = pc->d3d11->gpu;
    if (pc->cache) pl_gpu_set_cache(pc->gpu, pc->cache);
    if (hwnd) {
        struct pl_d3d11_swapchain_params swp = {0};
        swp.window = hwnd;
        swp.width = w > 0 ? w : 640;
        swp.height = h > 0 ? h : 360;
        pc->swapchain = pl_d3d11_create_swapchain(pc->d3d11, &swp);
        if (!pc->swapchain) { destroy_gpu_backend_locked(pc); return -1; }
    }
    pc->renderer = pl_renderer_create(pc->log, pc->gpu);
    if (!pc->renderer) { destroy_gpu_backend_locked(pc); return -1; }
    pc->frame_queue = pl_queue_create(pc->gpu);
    strcpy(pc->active_api, "d3d11");
    pc->shaders_dirty = 1;
    return 0;
}

static int init_vulkan_backend_locked(PlaceboCtx* pc, HWND hwnd, int w, int h) {
    if (!vkGetInstanceProcAddr(NULL, "vkCreateInstance")) return -1;
    static const char* exts[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
    struct pl_vk_inst_params ip = pl_vk_inst_default_params;
    ip.get_proc_addr = vkGetInstanceProcAddr;
    ip.extensions = hwnd ? exts : NULL;
    ip.num_extensions = hwnd ? 2 : 0;
    pc->vk_inst = pl_vk_inst_create(pc->log, &ip);
    if (!pc->vk_inst) return -1;

    if (hwnd) {
        PFN_vkCreateWin32SurfaceKHR create_surf =
            (PFN_vkCreateWin32SurfaceKHR)vkGetInstanceProcAddr(pc->vk_inst->instance, "vkCreateWin32SurfaceKHR");
        if (!create_surf) { destroy_gpu_backend_locked(pc); return -1; }
        VkWin32SurfaceCreateInfoKHR sci = {0};
        sci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        sci.hinstance = GetModuleHandleW(NULL);
        sci.hwnd = hwnd;
        if (create_surf(pc->vk_inst->instance, &sci, NULL, &pc->vk_surface) != VK_SUCCESS) {
            destroy_gpu_backend_locked(pc); return -1;
        }
    }

    struct pl_vulkan_params vp = pl_vulkan_default_params;
    vp.instance = pc->vk_inst->instance;
    vp.get_proc_addr = vkGetInstanceProcAddr;
    vp.surface = pc->vk_surface;
    vp.allow_software = true;
    pc->vk = pl_vulkan_create(pc->log, &vp);
    if (!pc->vk) { destroy_gpu_backend_locked(pc); return -1; }
    pc->gpu = pc->vk->gpu;
    if (pc->cache) pl_gpu_set_cache(pc->gpu, pc->cache);

    if (hwnd && pc->vk_surface) {
        struct pl_vulkan_swapchain_params swp = {0};
        swp.surface = pc->vk_surface;
        swp.present_mode = VK_PRESENT_MODE_FIFO_KHR;
        pc->swapchain = pl_vulkan_create_swapchain(pc->vk, &swp);
        if (!pc->swapchain) { destroy_gpu_backend_locked(pc); return -1; }
        int rw = w > 0 ? w : 640, rh = h > 0 ? h : 360;
        pl_swapchain_resize(pc->swapchain, &rw, &rh);
    }

    pc->renderer = pl_renderer_create(pc->log, pc->gpu);
    if (!pc->renderer) { destroy_gpu_backend_locked(pc); return -1; }
    pc->frame_queue = pl_queue_create(pc->gpu);
    strcpy(pc->active_api, "vulkan");
    pc->shaders_dirty = 1;
    return 0;
}

PlaceboCtx* placebo_create(void) {
    PlaceboCtx* pc = (PlaceboCtx*)calloc(1, sizeof(PlaceboCtx));
    if (!pc) return NULL;
    InitializeCriticalSection(&pc->lock);
    struct pl_log_params lp = pl_log_default_params;
    lp.log_level = PL_LOG_ERR;
    pc->log = pl_log_create(PL_API_VER, &lp);

    struct pl_cache_params cp = pl_cache_default_params;
    cp.log = pc->log;
    cp.max_object_size = 16 * 1024 * 1024;
    cp.max_total_size  = 64 * 1024 * 1024;
    pc->cache = pl_cache_create(&cp);

    pc->req_gpu_api = PP_GPU_API_AUTO;
    strcpy(pc->active_api, "none");
    strcpy(pc->scaler_name, "ewa_lanczos");
    strcpy(pc->tscale_name, "oversample");
    strcpy(pc->tm_name, "spline");
    strcpy(pc->gamut_map_name, "perceptual");
    pc->dither = 1;
    pc->hdr_peak_detect = 1;
    pc->hdr_contrast_recovery = 0.0f;
    pc->target_peak = 0.0f;
    pc->contrast = 1.0f;
    pc->saturation = 1.0f;
    pc->gamma = 1.0f;
    pc->keep_aspect = 1;
    return pc;
}

void placebo_destroy(PlaceboCtx* pc) {
    if (!pc) return;
    EnterCriticalSection(&pc->lock);
    destroy_gpu_backend_locked(pc);
    if (pc->cube_lut) pl_lut_free(&pc->cube_lut);
    for (int i = 0; i < pc->shader_count; i++) {
        free(pc->shaders[i].path);
        free(pc->shaders[i].source);
    }
    free(pc->icc_data);
    if (pc->cache) pl_cache_destroy(&pc->cache);
    if (pc->log) pl_log_destroy(&pc->log);
    LeaveCriticalSection(&pc->lock);
    DeleteCriticalSection(&pc->lock);
    free(pc);
}

int placebo_set_cache_dir(PlaceboCtx* pc, const char* utf8_dir) {
    if (!pc || !utf8_dir) return -1;
    EnterCriticalSection(&pc->lock);
    strncpy(pc->cache_dir, utf8_dir, sizeof(pc->cache_dir) - 1);
    load_cache_from_disk_locked(pc);
    if (pc->gpu && pc->cache) pl_gpu_set_cache(pc->gpu, pc->cache);
    LeaveCriticalSection(&pc->lock);
    return 0;
}
const char* placebo_get_cache_dir(PlaceboCtx* pc) { return pc ? pc->cache_dir : ""; }
int placebo_save_cache(PlaceboCtx* pc) {
    if (!pc) return -1;
    EnterCriticalSection(&pc->lock);
    int r = save_cache_to_disk_locked(pc);
    LeaveCriticalSection(&pc->lock);
    return r;
}
int placebo_get_cache_objects(PlaceboCtx* pc) {
    if (!pc || !pc->cache) return 0;
    return pl_cache_objects(pc->cache);
}

int placebo_set_lut_file(PlaceboCtx* pc, const char* utf8_cube_path) {
    if (!pc) return -1;
    EnterCriticalSection(&pc->lock);
    if (pc->cube_lut) pl_lut_free(&pc->cube_lut);
    pc->lut_path[0] = '\0';
    if (!utf8_cube_path || !*utf8_cube_path) {
        LeaveCriticalSection(&pc->lock);
        return 0;
    }
    size_t len = 0;
    char* text = read_file_utf8(utf8_cube_path, &len);
    if (!text) { LeaveCriticalSection(&pc->lock); return -1; }
    pc->cube_lut = pl_lut_parse_cube(pc->log, text, len);
    free(text);
    if (!pc->cube_lut) { LeaveCriticalSection(&pc->lock); return -1; }
    strncpy(pc->lut_path, utf8_cube_path, sizeof(pc->lut_path) - 1);
    LeaveCriticalSection(&pc->lock);
    return 0;
}
const char* placebo_get_lut_file(PlaceboCtx* pc) { return pc ? pc->lut_path : ""; }
int placebo_has_lut(PlaceboCtx* pc) { return (pc && pc->cube_lut) ? 1 : 0; }

int placebo_set_gpu_api(PlaceboCtx* pc, const char* api_name) {
    if (!pc || !api_name) return -1;
    EnterCriticalSection(&pc->lock);
    int n = PP_GPU_API_AUTO;
    if (_stricmp(api_name, "d3d11") == 0) n = PP_GPU_API_D3D11;
    else if (_stricmp(api_name, "vulkan") == 0) n = PP_GPU_API_VULKAN;
    else if (_stricmp(api_name, "opengl") == 0) n = PP_GPU_API_OPENGL;
    pc->req_gpu_api = n;
    if (pc->hwnd) {
        HWND hw = pc->hwnd; int w = pc->win_w, h = pc->win_h;
        destroy_gpu_backend_locked(pc);
        if (n == PP_GPU_API_VULKAN) {
            if (init_vulkan_backend_locked(pc, hw, w, h) < 0) init_d3d11_backend_locked(pc, hw, w, h);
        } else init_d3d11_backend_locked(pc, hw, w, h);
    }
    LeaveCriticalSection(&pc->lock);
    return 0;
}
const char* placebo_get_gpu_api_active(PlaceboCtx* pc) { return pc ? pc->active_api : "none"; }

int placebo_set_scaler(PlaceboCtx* pc, const char* s) { if (!pc || !s || !*s) return -1; strncpy(pc->scaler_name, s, 63); return 0; }
const char* placebo_get_scaler(PlaceboCtx* pc) { return pc ? pc->scaler_name : "ewa_lanczos"; }
int placebo_set_tscale(PlaceboCtx* pc, const char* s) { if (!pc || !s || !*s) return -1; strncpy(pc->tscale_name, s, 63); return 0; }
const char* placebo_get_tscale(PlaceboCtx* pc) { return pc ? pc->tscale_name : "oversample"; }
void placebo_set_interpolation(PlaceboCtx* pc, int e) { if (pc) pc->interpolation = e ? 1 : 0; }
int  placebo_get_interpolation(PlaceboCtx* pc) { return pc ? pc->interpolation : 0; }
void placebo_set_deband(PlaceboCtx* pc, int e) { if (pc) pc->deband = e ? 1 : 0; }
int  placebo_get_deband(PlaceboCtx* pc) { return pc ? pc->deband : 0; }
void placebo_set_dither(PlaceboCtx* pc, int e) { if (pc) pc->dither = e ? 1 : 0; }
int  placebo_get_dither(PlaceboCtx* pc) { return pc ? pc->dither : 1; }
void placebo_set_hdr_peak_detect(PlaceboCtx* pc, int e) { if (pc) pc->hdr_peak_detect = e ? 1 : 0; }
int  placebo_set_tone_mapping(PlaceboCtx* pc, const char* s) { if (!pc || !s) return -1; strncpy(pc->tm_name, s, 63); return 0; }
const char* placebo_get_tone_mapping(PlaceboCtx* pc) { return pc ? pc->tm_name : "spline"; }

void placebo_set_hdr_tuning(PlaceboCtx* pc, float contrast_recovery, float target_peak, const char* gamut_mode) {
    if (!pc) return;
    if (contrast_recovery >= 0.0f) pc->hdr_contrast_recovery = contrast_recovery;
    if (target_peak >= 0.0f)       pc->target_peak = target_peak;
    if (gamut_mode && *gamut_mode) strncpy(pc->gamut_map_name, gamut_mode, sizeof(pc->gamut_map_name) - 1);
}
float placebo_get_hdr_contrast_recovery(PlaceboCtx* pc) { return pc ? pc->hdr_contrast_recovery : 0.0f; }
float placebo_get_target_peak(PlaceboCtx* pc) { return pc ? pc->target_peak : 0.0f; }
const char* placebo_get_gamut_mapping(PlaceboCtx* pc) { return pc ? pc->gamut_map_name : "perceptual"; }
void placebo_set_ambient_light(PlaceboCtx* pc, int lux) { if (pc) pc->ambient_light_lux = lux >= 0 ? lux : 0; }
int  placebo_get_ambient_light(PlaceboCtx* pc) { return pc ? pc->ambient_light_lux : 0; }
void placebo_set_target_depth(PlaceboCtx* pc, int depth_bits) { if (pc) pc->target_depth_bits = (depth_bits >= 8 && depth_bits <= 16) ? depth_bits : 0; }
int  placebo_get_target_depth(PlaceboCtx* pc) { return pc ? pc->target_depth_bits : 0; }
int  placebo_get_last_frame_bit_depth(PlaceboCtx* pc) { return pc ? pc->last_src_bit_depth : 0; }
void placebo_get_last_frame_hdr_info(PlaceboCtx* pc, float* out_max_luma, float* out_max_cll, int* out_has_dovi) {
    if (!pc) return;
    if (out_max_luma) *out_max_luma = pc->last_hdr_max_luma;
    if (out_max_cll)  *out_max_cll  = pc->last_hdr_max_cll;
    if (out_has_dovi) *out_has_dovi = pc->last_has_dovi;
}

void placebo_set_eq(PlaceboCtx* pc, float b, float c, float s, float g) { if (pc) { pc->brightness=b; pc->contrast=c; pc->saturation=s; pc->gamma=g; } }
void placebo_set_geometry(PlaceboCtx* pc, int ka, int fx, int fy, int rot) { if (pc) { pc->keep_aspect=ka; pc->flip_x=fx; pc->flip_y=fy; pc->rotate_deg=rot; } }

static void rebuild_shader_list_str(PlaceboCtx* pc) {
    pc->shader_list_str[0] = '\0';
    for (int i = 0; i < pc->shader_count; i++) {
        if (i > 0 && strlen(pc->shader_list_str) + 2 < sizeof(pc->shader_list_str)) strcat(pc->shader_list_str, ";");
        strncat(pc->shader_list_str, pc->shaders[i].path, sizeof(pc->shader_list_str) - strlen(pc->shader_list_str) - 1);
    }
}

void placebo_clear_glsl_shaders(PlaceboCtx* pc) {
    if (!pc) return;
    EnterCriticalSection(&pc->lock);
    destroy_primary_hooks(pc);
    for (int i = 0; i < pc->shader_count; i++) {
        free(pc->shaders[i].path); free(pc->shaders[i].source);
        pc->shaders[i].path = NULL; pc->shaders[i].source = NULL; pc->shaders[i].source_len = 0;
    }
    pc->shader_count = 0; pc->shader_list_str[0] = '\0'; pc->shaders_dirty = 0;
    LeaveCriticalSection(&pc->lock);
}

int placebo_append_glsl_shader(PlaceboCtx* pc, const char* utf8_path) {
    if (!pc || !utf8_path || !*utf8_path) return -1;
    size_t len = 0; char* src = read_file_utf8(utf8_path, &len);
    if (!src) return -1;
    EnterCriticalSection(&pc->lock);
    if (pc->shader_count >= MAX_GLSL_SHADERS) { LeaveCriticalSection(&pc->lock); free(src); return -1; }
    GlslShaderSlot* s = &pc->shaders[pc->shader_count++];
    memset(s, 0, sizeof(*s));
    s->path = _strdup(utf8_path); s->source = src; s->source_len = len;
    pc->shaders_dirty = 1;
    rebuild_shader_list_str(pc);
    if (pc->gpu) compile_primary_hooks_locked(pc);
    LeaveCriticalSection(&pc->lock);
    return 0;
}

int placebo_set_glsl_shaders(PlaceboCtx* pc, const char* path_list) {
    if (!pc) return -1;
    placebo_clear_glsl_shaders(pc);
    if (!path_list || !*path_list) return 0;
    char* copy = _strdup(path_list);
    if (!copy) return -1;
    int loaded = 0; char* p = copy;
    while (*p) {
        char* sep = strchr(p, ';'); if (sep) *sep = '\0';
        while (*p == ' ' || *p == '"') p++;
        size_t n = strlen(p);
        while (n > 0 && (p[n-1] == ' ' || p[n-1] == '"')) p[--n] = '\0';
        if (*p && placebo_append_glsl_shader(pc, p) == 0) loaded++;
        if (!sep) break;
        p = sep + 1;
    }
    free(copy);
    return loaded > 0 ? 0 : -1;
}
int placebo_get_glsl_shader_count(PlaceboCtx* pc) { return pc ? pc->shader_count : 0; }
const char* placebo_get_glsl_shader_list(PlaceboCtx* pc) { return pc ? pc->shader_list_str : ""; }

int placebo_set_icc_mem(PlaceboCtx* pc, const void* data, size_t size) {
    if (!pc) return -1;
    EnterCriticalSection(&pc->lock);
    free(pc->icc_data); pc->icc_data = NULL; pc->icc_size = 0; pc->icc_sig = 0;
    if (data && size > 0) {
        pc->icc_data = (uint8_t*)malloc(size);
        if (pc->icc_data) { memcpy(pc->icc_data, data, size); pc->icc_size = size; pc->icc_sig = fnv1a_64(data, size); }
    }
    LeaveCriticalSection(&pc->lock);
    return 0;
}
int placebo_set_icc_file(PlaceboCtx* pc, const char* utf8_path) {
    if (!pc) return -1;
    if (!utf8_path || !*utf8_path) { placebo_clear_icc(pc); return 0; }
    size_t sz = 0; char* data = read_file_utf8(utf8_path, &sz);
    if (!data) return -1;
    int rc = placebo_set_icc_mem(pc, data, sz); free(data);
    if (rc == 0) strncpy(pc->icc_path, utf8_path, sizeof(pc->icc_path) - 1);
    return rc;
}
void placebo_clear_icc(PlaceboCtx* pc) {
    if (!pc) return;
    EnterCriticalSection(&pc->lock);
    free(pc->icc_data); pc->icc_data = NULL; pc->icc_size = 0; pc->icc_sig = 0; pc->icc_path[0] = '\0';
    LeaveCriticalSection(&pc->lock);
}
int placebo_has_icc(PlaceboCtx* pc) { return (pc && pc->icc_data && pc->icc_size > 0) ? 1 : 0; }

int placebo_attach_hwnd(PlaceboCtx* pc, HWND hwnd, int w, int h) {
    if (!pc) return -1;
    EnterCriticalSection(&pc->lock);
    destroy_gpu_backend_locked(pc);
    pc->hwnd = hwnd; pc->win_w = w > 0 ? w : 640; pc->win_h = h > 0 ? h : 360;
    int rc = -1;
    if (pc->req_gpu_api == PP_GPU_API_VULKAN) {
        rc = init_vulkan_backend_locked(pc, hwnd, pc->win_w, pc->win_h);
        if (rc < 0) rc = init_d3d11_backend_locked(pc, hwnd, pc->win_w, pc->win_h);
    } else {
        rc = init_d3d11_backend_locked(pc, hwnd, pc->win_w, pc->win_h);
        if (rc < 0) rc = init_vulkan_backend_locked(pc, hwnd, pc->win_w, pc->win_h);
    }
    if (rc == 0 && pc->shader_count > 0) compile_primary_hooks_locked(pc);
    LeaveCriticalSection(&pc->lock);
    return rc;
}

void placebo_resize(PlaceboCtx* pc, int w, int h) {
    if (!pc || w <= 0 || h <= 0) return;
    EnterCriticalSection(&pc->lock);
    pc->win_w = w; pc->win_h = h;
    if (pc->swapchain) { int rw = w, rh = h; pl_swapchain_resize(pc->swapchain, &rw, &rh); }
    LeaveCriticalSection(&pc->lock);
}

void placebo_reset_queue(PlaceboCtx* pc) {
    if (!pc) return;
    EnterCriticalSection(&pc->lock);
    if (pc->frame_queue) pl_queue_reset(pc->frame_queue);
    if (pc->renderer) pl_renderer_flush_cache(pc->renderer);
    LeaveCriticalSection(&pc->lock);
}

void* placebo_get_d3d11_device(PlaceboCtx* pc) {
    if (!pc) return NULL;
    void* dev = NULL;
    EnterCriticalSection(&pc->lock);
    if (!pc->gpu && pc->req_gpu_api != PP_GPU_API_VULKAN) init_d3d11_backend_locked(pc, NULL, 0, 0);
    if (pc->d3d11) dev = (void*)pc->d3d11->device;
    LeaveCriticalSection(&pc->lock);
    return dev;
}

static void build_render_params(PlaceboCtx* pc,
                                struct pl_render_params* rp,
                                struct pl_color_adjustment* ca,
                                struct pl_color_map_params* cm,
                                struct pl_deband_params* db,
                                struct pl_dither_params* dt,
                                struct pl_peak_detect_params* pd,
                                const struct pl_hook** hook_arr,
                                int hook_count)
{
    *rp = pl_render_default_params;
    const struct pl_filter_config* up = pl_find_filter_config(pc->scaler_name, PL_FILTER_UPSCALING);
    rp->upscaler = up ? up : &pl_filter_ewa_lanczos;
    rp->downscaler = &pl_filter_hermite;

    if (pc->interpolation) {
        const struct pl_filter_config* fm = pl_find_filter_config(pc->tscale_name, PL_FILTER_FRAME_MIXING);
        rp->frame_mixer = fm ? fm : &pl_filter_oversample;
    } else rp->frame_mixer = NULL;

    *ca = pl_color_adjustment_neutral;
    ca->brightness = pc->brightness;
    ca->contrast   = pc->contrast > 0.01f ? pc->contrast : 1.0f;
    ca->saturation = pc->saturation >= 0.0f ? pc->saturation : 1.0f;
    ca->gamma      = pc->gamma > 0.01f ? pc->gamma : 1.0f;
    rp->color_adjustment = ca;

    *cm = pl_color_map_default_params;
    const struct pl_tone_map_function* tmf = pl_find_tone_map_function(pc->tm_name);
    cm->tone_mapping_function = tmf ? tmf : &pl_tone_map_spline;
    const struct pl_gamut_map_function* gmf = pl_find_gamut_map_function(pc->gamut_map_name);
    if (gmf) cm->gamut_mapping = gmf;
    cm->contrast_recovery = pc->hdr_contrast_recovery;
    rp->color_map_params = cm;

    if (pc->hdr_peak_detect) { *pd = pl_peak_detect_default_params; rp->peak_detect_params = pd; }
    else rp->peak_detect_params = NULL;

    if (pc->deband) { *db = pl_deband_default_params; rp->deband_params = db; }
    else rp->deband_params = NULL;

    if (pc->dither) { *dt = pl_dither_default_params; rp->dither_params = dt; }
    else rp->dither_params = NULL;

    if (pc->cube_lut) {
        rp->lut = pc->cube_lut;
        rp->lut_type = PL_LUT_NORMALIZED;
    }
    if (hook_arr && hook_count > 0) { rp->hooks = hook_arr; rp->num_hooks = hook_count; }
}

static void apply_target_geometry(PlaceboCtx* pc, const struct pl_frame* img, struct pl_frame* target, int flip_y) {
    if (pc->keep_aspect && img && img->crop.x1 > img->crop.x0 && img->crop.y1 > img->crop.y0) {
        float src_aspect = pl_rect2df_aspect(&img->crop);
        if (pc->rotate_deg == 90 || pc->rotate_deg == 270) src_aspect = 1.0f / src_aspect;
        pl_rect2df_aspect_set(&target->crop, src_aspect, 0.0f);
    }
    if (pc->flip_x) { float t = target->crop.x0; target->crop.x0 = target->crop.x1; target->crop.x1 = t; }
    if (pc->flip_y ^ flip_y) { float t = target->crop.y0; target->crop.y0 = target->crop.y1; target->crop.y1 = t; }
    target->rotation = (pc->rotate_deg / 90) & 3;
    if (pc->target_peak > 10.0f) target->color.hdr.max_luma = pc->target_peak;
    if (pc->target_depth_bits >= 8 && pc->target_depth_bits <= 16) {
        target->repr.bits.color_depth = pc->target_depth_bits;
    }
    if (pc->ambient_light_lux > 0) {
        /* Adjust viewing environment gamma compensation softly for ambient light (lux) */
        if (target->color.hdr.min_luma <= 0.0f) target->color.hdr.min_luma = 0.005f * (float)pc->ambient_light_lux;
    }
    if (pc->icc_data && pc->icc_size > 0) {
        target->profile.data = pc->icc_data; target->profile.len = pc->icc_size; target->profile.signature = pc->icc_sig;
    }
}

/* Enrich pl_frame with per-frame HDR10 Mastering Display, MaxCLL/FALL & libdovi Dolby Vision RPU! */
static void enrich_pl_frame_hdr_dovi(PlaceboCtx* pc, struct pl_frame* img, const AVFrame* avf) {
    if (!img || !avf) return;

    /* 1. Ensure Mastering Display & Content Light Level side-data are applied */
    const AVFrameSideData* sd_mdm = av_frame_get_side_data(avf, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
    if (sd_mdm && sd_mdm->size >= sizeof(AVMasteringDisplayMetadata)) {
        const AVMasteringDisplayMetadata* mdm = (const AVMasteringDisplayMetadata*)sd_mdm->data;
        if (mdm->has_luminance) {
            if (mdm->max_luminance.den > 0) {
                float mx = (float)av_q2d(mdm->max_luminance);
                if (mx > 0.0f) img->color.hdr.max_luma = mx;
            }
            if (mdm->min_luminance.den > 0) {
                float mn = (float)av_q2d(mdm->min_luminance);
                if (mn > 0.0f) img->color.hdr.min_luma = mn;
            }
        }
        if (mdm->has_primaries) {
            img->color.hdr.prim.red.x   = (float)av_q2d(mdm->display_primaries[0][0]);
            img->color.hdr.prim.red.y   = (float)av_q2d(mdm->display_primaries[0][1]);
            img->color.hdr.prim.green.x = (float)av_q2d(mdm->display_primaries[1][0]);
            img->color.hdr.prim.green.y = (float)av_q2d(mdm->display_primaries[1][1]);
            img->color.hdr.prim.blue.x  = (float)av_q2d(mdm->display_primaries[2][0]);
            img->color.hdr.prim.blue.y  = (float)av_q2d(mdm->display_primaries[2][1]);
            img->color.hdr.prim.white.x = (float)av_q2d(mdm->white_point[0]);
            img->color.hdr.prim.white.y = (float)av_q2d(mdm->white_point[1]);
        }
    }

    const AVFrameSideData* sd_cll = av_frame_get_side_data(avf, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
    if (sd_cll && sd_cll->size >= sizeof(AVContentLightMetadata)) {
        const AVContentLightMetadata* cll = (const AVContentLightMetadata*)sd_cll->data;
        if (cll->MaxCLL > 0)  img->color.hdr.max_cll  = (float)cll->MaxCLL;
        if (cll->MaxFALL > 0) img->color.hdr.max_fall = (float)cll->MaxFALL;
    }

    /* 2. Parse raw Dolby Vision RPU NAL buffer with static libdovi if present */
    int has_dovi = (img->repr.dovi != NULL) ? 1 : 0;
    if (!has_dovi) {
        const AVFrameSideData* sd_rpu = av_frame_get_side_data(avf, AV_FRAME_DATA_DOVI_RPU_BUFFER);
        if (sd_rpu && sd_rpu->data && sd_rpu->size > 4) {
            DoviRpuOpaque* rpu = dovi_parse_rpu(sd_rpu->data, sd_rpu->size);
            if (rpu) {
                const DoviRpuDataHeader* hdr = dovi_rpu_get_header(rpu);
                const DoviVdrDmData* dm = dovi_rpu_get_vdr_dm_data(rpu);
                if (hdr) {
                    has_dovi = 1;
                    dovi_rpu_free_header(hdr);
                }
                if (dm) {
                    if (dm->source_max_pq > 0) {
                        /* PQ code (0..4095) -> nits via libplacebo PQ helper */
                        img->color.hdr.max_luma = pl_hdr_rescale(PL_HDR_PQ, PL_HDR_NITS, (float)dm->source_max_pq / 4095.0f);
                    }
                    if (dm->source_min_pq > 0) {
                        img->color.hdr.min_luma = pl_hdr_rescale(PL_HDR_PQ, PL_HDR_NITS, (float)dm->source_min_pq / 4095.0f);
                    }
                    dovi_rpu_free_vdr_dm_data(dm);
                }
                dovi_rpu_free(rpu);
            }
        }
    }
    if (!has_dovi && av_frame_get_side_data(avf, AV_FRAME_DATA_DOVI_METADATA) != NULL) {
        has_dovi = 1;
    }

    if (pc) {
        int bdepth = img->repr.bits.color_depth;
        if (bdepth <= 0) {
            const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get((enum AVPixelFormat)avf->format);
            bdepth = (desc && desc->nb_components > 0) ? desc->comp[0].depth : 8;
        }
        pc->last_src_bit_depth = bdepth;
        pc->last_hdr_max_luma  = img->color.hdr.max_luma;
        pc->last_hdr_max_cll   = img->color.hdr.max_cll;
        pc->last_has_dovi      = has_dovi;
    }
}

static int upload_bgra_to_tex(pl_gpu gpu, pl_tex* ptex, const uint8_t* bgra, int w, int h) {
    if (!gpu || !bgra || w <= 0 || h <= 0) return -1;
    struct pl_plane_data pd = {0};
    pd.type = PL_FMT_UNORM; pd.width = w; pd.height = h; pd.pixel_stride = 4; pd.row_stride = (size_t)w * 4;
    pd.component_size[0] = 8; pd.component_size[1] = 8; pd.component_size[2] = 8; pd.component_size[3] = 8;
    pd.component_map[0] = 2; pd.component_map[1] = 1; pd.component_map[2] = 0; pd.component_map[3] = 3;
    pd.pixels = bgra;
    struct pl_plane plane = {0};
    return pl_upload_plane(gpu, &plane, ptex, &pd) ? 0 : -1;
}

/* pl_queue callbacks for real temporal frame-mixing (tscale / interpolation=yes) */
static bool q_map_avframe(pl_gpu gpu, pl_tex* tex, const struct pl_source_frame* src, struct pl_frame* out) {
    AVFrame* f = (AVFrame*)src->frame_data;
    if (!f) return false;
    struct pl_avframe_params avp = { .frame = f, .tex = tex };
    return pl_map_avframe_ex(gpu, out, &avp);
}
static void q_unmap_avframe(pl_gpu gpu, struct pl_frame* frame, const struct pl_source_frame* src) {
    (void)src; pl_unmap_avframe(gpu, frame);
}
static void q_discard_avframe(const struct pl_source_frame* src) {
    AVFrame* f = (AVFrame*)src->frame_data;
    if (f) av_frame_free(&f);
}

int placebo_render_avframe_to_hwnd(PlaceboCtx* pc, const AVFrame* frame, double pts_sec,
                                   const uint8_t* ov_bgra, int ov_w, int ov_h)
{
    if (!pc || !frame) return -1;
    EnterCriticalSection(&pc->lock);
    if (!pc->gpu || !pc->swapchain || !pc->renderer) { LeaveCriticalSection(&pc->lock); return -1; }
    compile_primary_hooks_locked(pc);

    struct pl_swapchain_frame swf;
    if (!pl_swapchain_start_frame(pc->swapchain, &swf)) { LeaveCriticalSection(&pc->lock); return -1; }

    struct pl_frame target = {0};
    pl_frame_from_swapchain(&target, &swf);
    pl_frame_clear(pc->gpu, &target, (const float[3]){0.0f, 0.0f, 0.0f});

    struct pl_overlay ov = {0};
    struct pl_overlay_part ov_part = {0};
    if (ov_bgra && ov_w > 0 && ov_h > 0 && upload_bgra_to_tex(pc->gpu, &pc->ov_tex, ov_bgra, ov_w, ov_h) == 0) {
        ov.tex = pc->ov_tex; ov.mode = PL_OVERLAY_NORMAL;
        ov.repr = pl_color_repr_unknown; ov.repr.alpha = PL_ALPHA_INDEPENDENT;
        ov.color = pl_color_space_srgb;
        ov_part.src = (pl_rect2df){ 0, 0, (float)ov_w, (float)ov_h };
        ov_part.dst = target.crop;
        ov.parts = &ov_part; ov.num_parts = 1;
        target.overlays = &ov; target.num_overlays = 1;
    }

    const struct pl_hook* hooks[MAX_GLSL_SHADERS];
    int nh = 0;
    for (int i = 0; i < pc->shader_count; i++) if (pc->shaders[i].hook) hooks[nh++] = pc->shaders[i].hook;

    struct pl_render_params rp;
    struct pl_color_adjustment ca;
    struct pl_color_map_params cm;
    struct pl_deband_params db;
    struct pl_dither_params dt;
    struct pl_peak_detect_params pd;
    build_render_params(pc, &rp, &ca, &cm, &db, &dt, &pd, hooks, nh);

    bool ok = false;
    if (pc->interpolation && pc->frame_queue && rp.frame_mixer) {
        AVFrame* cloned = av_frame_clone(frame);
        if (cloned) {
            struct pl_source_frame sf = {0};
            sf.pts = pts_sec;
            sf.frame_data = cloned;
            sf.map = q_map_avframe;
            sf.unmap = q_unmap_avframe;
            sf.discard = q_discard_avframe;
            pl_queue_push(pc->frame_queue, &sf);
            struct pl_queue_params qp = *pl_queue_params(.pts = pts_sec, .radius = pl_frame_mix_radius(&rp));
            struct pl_frame_mix mix = {0};
            if (pl_queue_update(pc->frame_queue, &mix, &qp) == PL_QUEUE_OK && mix.num_frames > 0) {
                apply_target_geometry(pc, mix.frames[0], &target, 0);
                ok = pl_render_image_mix(pc->renderer, &mix, &target, &rp);
            }
        }
    }
    if (!ok) {
        struct pl_frame image = {0};
        struct pl_avframe_params avp = { .frame = frame, .tex = pc->plane_tex };
        if (pl_map_avframe_ex(pc->gpu, &image, &avp)) {
            enrich_pl_frame_hdr_dovi(pc, &image, frame);
            apply_target_geometry(pc, &image, &target, 0);
            ok = pl_render_image(pc->renderer, &image, &target, &rp);
            pl_unmap_avframe(pc->gpu, &image);
        }
    }

    pl_swapchain_submit_frame(pc->swapchain);
    pl_swapchain_swap_buffers(pc->swapchain);
    LeaveCriticalSection(&pc->lock);
    return ok ? 0 : -1;
}

int placebo_render_bgra_to_hwnd(PlaceboCtx* pc, const uint8_t* bgra, int w, int h) {
    if (!pc || !bgra || w <= 0 || h <= 0) return -1;
    EnterCriticalSection(&pc->lock);
    if (!pc->gpu || !pc->swapchain || !pc->renderer) { LeaveCriticalSection(&pc->lock); return -1; }
    compile_primary_hooks_locked(pc);

    struct pl_swapchain_frame swf;
    if (!pl_swapchain_start_frame(pc->swapchain, &swf)) { LeaveCriticalSection(&pc->lock); return -1; }

    int ok = (upload_bgra_to_tex(pc->gpu, &pc->bgra_tex, bgra, w, h) == 0);
    struct pl_frame target = {0};
    pl_frame_from_swapchain(&target, &swf);
    pl_frame_clear(pc->gpu, &target, (const float[3]){0.0f, 0.0f, 0.0f});

    if (ok) {
        struct pl_frame image = {0};
        image.num_planes = 1; image.planes[0].texture = pc->bgra_tex; image.planes[0].components = 4;
        image.planes[0].component_mapping[0] = 2; image.planes[0].component_mapping[1] = 1;
        image.planes[0].component_mapping[2] = 0; image.planes[0].component_mapping[3] = 3;
        image.crop = (pl_rect2df){ 0, 0, (float)w, (float)h };
        image.repr = pl_color_repr_rgb; image.color = pl_color_space_srgb;

        apply_target_geometry(pc, &image, &target, 0);
        const struct pl_hook* hooks[MAX_GLSL_SHADERS]; int nh = 0;
        for (int i = 0; i < pc->shader_count; i++) if (pc->shaders[i].hook) hooks[nh++] = pc->shaders[i].hook;

        struct pl_render_params rp; struct pl_color_adjustment ca; struct pl_color_map_params cm;
        struct pl_deband_params db; struct pl_dither_params dt; struct pl_peak_detect_params pd;
        build_render_params(pc, &rp, &ca, &cm, &db, &dt, &pd, hooks, nh);
        pl_render_image(pc->renderer, &image, &target, &rp);
    }

    pl_swapchain_submit_frame(pc->swapchain);
    pl_swapchain_swap_buffers(pc->swapchain);
    LeaveCriticalSection(&pc->lock);
    return ok ? 0 : -1;
}

/* Shared helper: render via libplacebo into offscreen RGBA8 texture and download BGRA32 */
static int render_gpu_screenshot_internal(PlaceboCtx* pc, pl_gpu gpu, pl_renderer rr,
                                          pl_tex* shot_tex, pl_tex* bgra_tex, pl_tex plane_tex[4],
                                          const struct pl_hook** hooks, int nh,
                                          const AVFrame* avf, const uint8_t* src_bgra, int w, int h, uint8_t* dst_bgra)
{
    if (!gpu || !rr || w <= 0 || h <= 0 || !dst_bgra) return -1;
    pl_fmt fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, 8, 8, PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE);
    if (!fmt) fmt = pl_find_fmt(gpu, PL_FMT_UNORM, 4, 8, 8, PL_FMT_CAP_RENDERABLE);
    if (!fmt) return -1;

    struct pl_tex_params tp = {0};
    tp.w = w; tp.h = h; tp.format = fmt;
    tp.renderable = true; tp.host_readable = true; tp.blit_dst = true;
    if (!pl_tex_recreate(gpu, shot_tex, &tp)) return -1;

    struct pl_frame target = {0};
    target.num_planes = 1; target.planes[0].texture = *shot_tex; target.planes[0].components = 4;
    target.planes[0].component_mapping[0] = 0; target.planes[0].component_mapping[1] = 1;
    target.planes[0].component_mapping[2] = 2; target.planes[0].component_mapping[3] = 3;
    target.crop = (pl_rect2df){ 0, 0, (float)w, (float)h };
    target.repr = pl_color_repr_rgb; target.color = pl_color_space_srgb;
    pl_frame_clear(gpu, &target, (const float[3]){0.0f, 0.0f, 0.0f});

    struct pl_render_params rp; struct pl_color_adjustment ca; struct pl_color_map_params cm;
    struct pl_deband_params db; struct pl_dither_params dt; struct pl_peak_detect_params pd;
    build_render_params(pc, &rp, &ca, &cm, &db, &dt, &pd, hooks, nh);

    int ok = 0;
    if (avf) {
        struct pl_frame image = {0};
        struct pl_avframe_params avp = { .frame = avf, .tex = plane_tex };
        if (pl_map_avframe_ex(gpu, &image, &avp)) {
            enrich_pl_frame_hdr_dovi(pc, &image, avf);
            apply_target_geometry(pc, &image, &target, 0);
            ok = pl_render_image(rr, &image, &target, &rp) ? 1 : 0;
            pl_unmap_avframe(gpu, &image);
        }
    }
    if (!ok && src_bgra && upload_bgra_to_tex(gpu, bgra_tex, src_bgra, w, h) == 0) {
        struct pl_frame image = {0};
        image.num_planes = 1; image.planes[0].texture = *bgra_tex; image.planes[0].components = 4;
        image.planes[0].component_mapping[0] = 2; image.planes[0].component_mapping[1] = 1;
        image.planes[0].component_mapping[2] = 0; image.planes[0].component_mapping[3] = 3;
        image.crop = (pl_rect2df){ 0, 0, (float)w, (float)h };
        image.repr = pl_color_repr_rgb; image.color = pl_color_space_srgb;
        apply_target_geometry(pc, &image, &target, 0);
        ok = pl_render_image(rr, &image, &target, &rp) ? 1 : 0;
    }
    if (!ok) return -1;

    uint8_t* rgba = (uint8_t*)malloc((size_t)w * (size_t)h * 4);
    if (!rgba) return -1;
    struct pl_tex_transfer_params dl = { .tex = *shot_tex, .row_pitch = (size_t)w * 4, .ptr = rgba };
    if (!pl_tex_download(gpu, &dl)) { free(rgba); return -1; }
    /* Convert RGBA -> BGRA32 */
    size_t np = (size_t)w * (size_t)h;
    for (size_t i = 0; i < np; i++) {
        dst_bgra[i*4 + 0] = rgba[i*4 + 2];
        dst_bgra[i*4 + 1] = rgba[i*4 + 1];
        dst_bgra[i*4 + 2] = rgba[i*4 + 0];
        dst_bgra[i*4 + 3] = 255;
    }
    free(rgba);
    return 0;
}

int placebo_render_screenshot_bgra(PlaceboCtx* pc, const AVFrame* avf,
                                   const uint8_t* src_bgra, int w, int h, uint8_t* dst_bgra)
{
    if (!pc || !dst_bgra || w <= 0 || h <= 0) return -1;
    EnterCriticalSection(&pc->lock);
    if (!pc->gpu) init_d3d11_backend_locked(pc, NULL, 0, 0);
    if (!pc->gpu || !pc->renderer) { LeaveCriticalSection(&pc->lock); return -1; }
    compile_primary_hooks_locked(pc);
    const struct pl_hook* hooks[MAX_GLSL_SHADERS]; int nh = 0;
    for (int i = 0; i < pc->shader_count; i++) if (pc->shaders[i].hook) hooks[nh++] = pc->shaders[i].hook;
    int rc = render_gpu_screenshot_internal(pc, pc->gpu, pc->renderer, &pc->shot_tex, &pc->bgra_tex,
                                            pc->plane_tex, hooks, nh, avf, src_bgra, w, h, dst_bgra);
    if (pc->cache_dir[0]) save_cache_to_disk_locked(pc);
    LeaveCriticalSection(&pc->lock);
    return rc;
}

/* ============================================================================
 * External Render API Backends (render_d3d11.h & render_gl.h via libplacebo!)
 * ============================================================================ */
struct PlaceboRenderBackend {
    PlaceboCtx*           owner;
    int                   is_d3d11;
    pl_d3d11              d3d11;
    pl_opengl             opengl;
    pl_gpu                gpu;
    pl_renderer           renderer;
    pl_tex                bgra_tex;
    pl_tex                shot_tex;
    pl_tex                plane_tex[4];
    const struct pl_hook* hooks[MAX_GLSL_SHADERS];
    int                   hook_count;
    int                   compiled_shader_count;
};

static void sync_rb_hooks(PlaceboRenderBackend* rb) {
    PlaceboCtx* pc = rb->owner;
    if (!pc || !rb->gpu) return;
    if (rb->compiled_shader_count == pc->shader_count && rb->hook_count == pc->shader_count) return;
    for (int i = 0; i < rb->hook_count; i++) if (rb->hooks[i]) pl_mpv_user_shader_destroy(&rb->hooks[i]);
    rb->hook_count = 0;
    for (int i = 0; i < pc->shader_count; i++) {
        if (pc->shaders[i].source && pc->shaders[i].source_len > 0) {
            const struct pl_hook* hk = pl_mpv_user_shader_parse(rb->gpu, pc->shaders[i].source, pc->shaders[i].source_len);
            if (hk) rb->hooks[rb->hook_count++] = hk;
        }
    }
    rb->compiled_shader_count = pc->shader_count;
}

PlaceboRenderBackend* placebo_rb_create_d3d11(PlaceboCtx* pc, void* id3d11_device) {
    if (!pc || !id3d11_device) return NULL;
    PlaceboRenderBackend* rb = (PlaceboRenderBackend*)calloc(1, sizeof(PlaceboRenderBackend));
    if (!rb) return NULL;
    rb->owner = pc; rb->is_d3d11 = 1;
    struct pl_d3d11_params dp = pl_d3d11_default_params;
    dp.device = (ID3D11Device*)id3d11_device;
    rb->d3d11 = pl_d3d11_create(pc->log, &dp);
    if (!rb->d3d11) { free(rb); return NULL; }
    rb->gpu = rb->d3d11->gpu;
    if (pc->cache) pl_gpu_set_cache(rb->gpu, pc->cache);
    rb->renderer = pl_renderer_create(pc->log, rb->gpu);
    if (!rb->renderer) { pl_d3d11_destroy(&rb->d3d11); free(rb); return NULL; }
    return rb;
}

static int rb_render_to_pl_tex(PlaceboRenderBackend* rb, pl_tex target_tex, int tw, int th,
                               const AVFrame* avf, const uint8_t* bgra, int w, int h, int flip_y)
{
    PlaceboCtx* pc = rb->owner;
    if (!target_tex || !rb->renderer || !pc) return -1;
    EnterCriticalSection(&pc->lock);
    sync_rb_hooks(rb);

    struct pl_frame target = {0};
    target.num_planes = 1; target.planes[0].texture = target_tex; target.planes[0].components = 4;
    target.planes[0].component_mapping[0] = 0; target.planes[0].component_mapping[1] = 1;
    target.planes[0].component_mapping[2] = 2; target.planes[0].component_mapping[3] = 3;
    target.crop = (pl_rect2df){ 0, 0, (float)tw, (float)th };
    target.repr = pl_color_repr_rgb; target.color = pl_color_space_srgb;
    pl_frame_clear(rb->gpu, &target, (const float[3]){0.0f, 0.0f, 0.0f});

    struct pl_render_params rp; struct pl_color_adjustment ca; struct pl_color_map_params cm;
    struct pl_deband_params db; struct pl_dither_params dt; struct pl_peak_detect_params pd;
    build_render_params(pc, &rp, &ca, &cm, &db, &dt, &pd, rb->hooks, rb->hook_count);

    int ok = 0;
    if (avf) {
        struct pl_frame image = {0};
        struct pl_avframe_params avp = { .frame = avf, .tex = rb->plane_tex };
        if (pl_map_avframe_ex(rb->gpu, &image, &avp)) {
            enrich_pl_frame_hdr_dovi(pc, &image, avf);
            apply_target_geometry(pc, &image, &target, flip_y);
            ok = pl_render_image(rb->renderer, &image, &target, &rp) ? 1 : 0;
            pl_unmap_avframe(rb->gpu, &image);
        }
    }
    if (!ok && bgra && w > 0 && h > 0 && upload_bgra_to_tex(rb->gpu, &rb->bgra_tex, bgra, w, h) == 0) {
        struct pl_frame image = {0};
        image.num_planes = 1; image.planes[0].texture = rb->bgra_tex; image.planes[0].components = 4;
        image.planes[0].component_mapping[0] = 2; image.planes[0].component_mapping[1] = 1;
        image.planes[0].component_mapping[2] = 0; image.planes[0].component_mapping[3] = 3;
        image.crop = (pl_rect2df){ 0, 0, (float)w, (float)h };
        image.repr = pl_color_repr_rgb; image.color = pl_color_space_srgb;
        apply_target_geometry(pc, &image, &target, flip_y);
        ok = pl_render_image(rb->renderer, &image, &target, &rp) ? 1 : 0;
    }

    pl_gpu_finish(rb->gpu);
    if (pc->cache_dir[0]) save_cache_to_disk_locked(pc);
    LeaveCriticalSection(&pc->lock);
    return ok ? 0 : -1;
}

int placebo_rb_render_d3d11(PlaceboRenderBackend* rb, void* id3d11_tex2d,
                            const AVFrame* avf, const uint8_t* bgra, int w, int h, int flip_y)
{
    if (!rb || !rb->is_d3d11 || !id3d11_tex2d) return -1;
    ID3D11Texture2D* tex2d = (ID3D11Texture2D*)id3d11_tex2d;
    D3D11_TEXTURE2D_DESC desc; ID3D11Texture2D_GetDesc(tex2d, &desc);
    struct pl_d3d11_wrap_params wp = { .tex = (ID3D11Resource*)tex2d };
    pl_tex target_tex = pl_d3d11_wrap(rb->gpu, &wp);
    if (!target_tex) return -1;
    int rc = rb_render_to_pl_tex(rb, target_tex, (int)desc.Width, (int)desc.Height, avf, bgra, w, h, flip_y);
    pl_tex_destroy(rb->gpu, &target_tex);
    return rc;
}

typedef struct GlProcThunk { void* (*fn)(void*, const char*); void* ctx; } GlProcThunk;
static pl_voidfunc_t gl_proc_bridge(void* ctx, const char* name) {
    GlProcThunk* t = (GlProcThunk*)ctx;
    return (t && t->fn) ? (pl_voidfunc_t)t->fn(t->ctx, name) : NULL;
}

PlaceboRenderBackend* placebo_rb_create_opengl(PlaceboCtx* pc,
                                               void* (*get_proc_address)(void*, const char*), void* get_proc_ctx)
{
    if (!pc) return NULL;
    PlaceboRenderBackend* rb = (PlaceboRenderBackend*)calloc(1, sizeof(PlaceboRenderBackend));
    if (!rb) return NULL;
    rb->owner = pc; rb->is_d3d11 = 0;
    GlProcThunk thunk = { get_proc_address, get_proc_ctx };
    struct pl_opengl_params op = pl_opengl_default_params;
    op.allow_software = true;
    if (get_proc_address) { op.get_proc_addr_ex = gl_proc_bridge; op.proc_ctx = &thunk; }
    rb->opengl = pl_opengl_create(pc->log, &op);
    if (!rb->opengl) { free(rb); return NULL; }
    rb->gpu = rb->opengl->gpu;
    if (pc->cache) pl_gpu_set_cache(rb->gpu, pc->cache);
    rb->renderer = pl_renderer_create(pc->log, rb->gpu);
    if (!rb->renderer) { pl_opengl_destroy(&rb->opengl); free(rb); return NULL; }
    return rb;
}

int placebo_rb_render_opengl(PlaceboRenderBackend* rb, int fbo, int fbo_w, int fbo_h, int iformat,
                             const AVFrame* avf, const uint8_t* bgra, int w, int h, int flip_y)
{
    if (!rb || rb->is_d3d11 || fbo_w <= 0 || fbo_h <= 0) return -1;
    struct pl_opengl_wrap_params wp = { .framebuffer = (unsigned int)fbo, .width = fbo_w, .height = fbo_h,
                                        .iformat = iformat ? iformat : 0x8058 };
    pl_tex target_tex = pl_opengl_wrap(rb->gpu, &wp);
    if (!target_tex) return -1;
    int rc = rb_render_to_pl_tex(rb, target_tex, fbo_w, fbo_h, avf, bgra, w, h, flip_y);
    pl_tex_destroy(rb->gpu, &target_tex);
    return rc;
}

int placebo_rb_screenshot_bgra(PlaceboRenderBackend* rb, const AVFrame* avf,
                               const uint8_t* src_bgra, int w, int h, uint8_t* dst_bgra)
{
    if (!rb || !rb->owner || !rb->gpu || !rb->renderer) return -1;
    EnterCriticalSection(&rb->owner->lock);
    sync_rb_hooks(rb);
    int rc = render_gpu_screenshot_internal(rb->owner, rb->gpu, rb->renderer, &rb->shot_tex, &rb->bgra_tex,
                                            rb->plane_tex, rb->hooks, rb->hook_count, avf, src_bgra, w, h, dst_bgra);
    LeaveCriticalSection(&rb->owner->lock);
    return rc;
}

void placebo_rb_destroy(PlaceboRenderBackend* rb) {
    if (!rb) return;
    for (int i = 0; i < rb->hook_count; i++) if (rb->hooks[i]) pl_mpv_user_shader_destroy(&rb->hooks[i]);
    if (rb->gpu) {
        if (rb->bgra_tex) pl_tex_destroy(rb->gpu, &rb->bgra_tex);
        if (rb->shot_tex) pl_tex_destroy(rb->gpu, &rb->shot_tex);
        for (int i = 0; i < 4; i++) if (rb->plane_tex[i]) pl_tex_destroy(rb->gpu, &rb->plane_tex[i]);
    }
    if (rb->renderer) pl_renderer_destroy(&rb->renderer);
    if (rb->d3d11)    pl_d3d11_destroy(&rb->d3d11);
    if (rb->opengl)   pl_opengl_destroy(&rb->opengl);
    free(rb);
}

/* ============================================================================
 * Pro-OSC + 3-Page Stats Graph + Interactive Live Console (~ / F12)
 * ============================================================================ */

static const wchar_t* OSC_PROP_NAME = L"PurePlayerOscPtr";

static void console_push_log(ConsoleState* c, const char* line) {
    if (!c || !line) return;
    if (c->log_count < CONSOLE_LOG_LINES) {
        strncpy(c->logs[c->log_count++], line, 255);
    } else {
        for (int i = 0; i < CONSOLE_LOG_LINES - 1; i++) strcpy(c->logs[i], c->logs[i + 1]);
        strncpy(c->logs[CONSOLE_LOG_LINES - 1], line, 255);
    }
}

void osc_console_toggle(OscState* osc) {
    if (!osc) return;
    osc->console.visible = !osc->console.visible;
    pp_internal_request_repaint(osc->player_ctx);
}
void osc_console_set_visible(OscState* osc, int vis) {
    if (!osc) return;
    osc->console.visible = vis ? 1 : 0;
    pp_internal_request_repaint(osc->player_ctx);
}
int osc_console_is_visible(OscState* osc) { return osc ? osc->console.visible : 0; }

int osc_console_exec_line(OscState* osc, const char* cmd_line) {
    if (!osc || !cmd_line || !*cmd_line) return -1;
    ConsoleState* c = &osc->console;
    if (c->hist_count < CONSOLE_HIST_MAX) strncpy(c->history[c->hist_count++], cmd_line, 255);
    else {
        for (int i = 0; i < CONSOLE_HIST_MAX - 1; i++) strcpy(c->history[i], c->history[i + 1]);
        strncpy(c->history[CONSOLE_HIST_MAX - 1], cmd_line, 255);
    }
    c->hist_pos = c->hist_count;

    int rc = mpv_command_string(osc->player_ctx, cmd_line);
    char msg[300];
    snprintf(msg, sizeof(msg), "> %s  [%s]", cmd_line, rc >= 0 ? "OK" : "ERR");
    console_push_log(c, msg);
    pp_internal_request_repaint(osc->player_ctx);
    return rc;
}

int osc_console_handle_char(OscState* osc, wchar_t ch) {
    if (!osc || !osc->console.visible) return 0;
    ConsoleState* c = &osc->console;
    if (ch == 27) { /* ESC */
        c->visible = 0; c->input_len = 0; c->input[0] = '\0';
        pp_internal_request_repaint(osc->player_ctx);
        return 1;
    }
    if (ch == '\r' || ch == '\n') {
        if (c->input_len > 0) {
            char tmp[256]; strcpy(tmp, c->input);
            c->input_len = 0; c->input[0] = '\0';
            osc_console_exec_line(osc, tmp);
        }
        return 1;
    }
    if (ch == '\b') {
        if (c->input_len > 0) c->input[--c->input_len] = '\0';
        pp_internal_request_repaint(osc->player_ctx);
        return 1;
    }
    if (ch >= 32 && ch < 127 && c->input_len < 240) {
        c->input[c->input_len++] = (char)ch;
        c->input[c->input_len] = '\0';
        pp_internal_request_repaint(osc->player_ctx);
        return 1;
    }
    return 0;
}

void osc_stats_record_frame(OscState* osc) {
    if (!osc) return;
    StatsHudState* st = &osc->stats;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    if (st->qpc_freq == 0) {
        QueryPerformanceFrequency(&freq);
        st->qpc_freq = (uint64_t)freq.QuadPart;
    }
    if (st->last_frame_qpc > 0 && st->qpc_freq > 0) {
        double dt_ms = (double)((uint64_t)now.QuadPart - st->last_frame_qpc) * 1000.0 / (double)st->qpc_freq;
        if (dt_ms > 0.1 && dt_ms < 250.0) {
            st->frame_ms[st->hist_idx] = (float)dt_ms;
            st->hist_idx = (st->hist_idx + 1) % STATS_HIST_LEN;
            if (st->hist_count < STATS_HIST_LEN) st->hist_count++;
        }
    }
    st->last_frame_qpc = (uint64_t)now.QuadPart;
}

void osc_stats_set_page(OscState* osc, int page) {
    if (!osc) return;
    if (page < 0) page = 0;
    if (page > 3) page = 3;
    osc->stats.page = page;
}
int osc_stats_get_page(OscState* osc) { return osc ? osc->stats.page : 0; }

static LRESULT CALLBACK osc_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    OscState* osc = (OscState*)GetPropW(hwnd, OSC_PROP_NAME);
    WNDPROC orig = osc ? osc->orig_wndproc : DefWindowProcW;

    if (osc) {
        if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEWHEEL) {
            RECT rc; GetClientRect(hwnd, &rc);
            int vw = rc.right - rc.left, vh = rc.bottom - rc.top;
            int mx = (int)(short)LOWORD(lp), my = (int)(short)HIWORD(lp);
            int wheel = (msg == WM_MOUSEWHEEL) ? (int)GET_WHEEL_DELTA_WPARAM(wp) : 0;
            if (msg == WM_MOUSEWHEEL) { POINT pt = { mx, my }; ScreenToClient(hwnd, &pt); mx = pt.x; my = pt.y; }
            if (osc_handle_mouse(osc, msg, mx, my, vw, vh, wheel)) return 0;
        } else if (msg == WM_CHAR && osc->console.visible) {
            if (osc_console_handle_char(osc, (wchar_t)wp)) return 0;
        } else if (msg == WM_KEYDOWN) {
            if (wp == VK_F12 || wp == VK_OEM_3) { osc_console_toggle(osc); return 0; }
            if (osc->console.visible) {
                ConsoleState* c = &osc->console;
                if (wp == VK_UP && c->hist_pos > 0) {
                    c->hist_pos--; strncpy(c->input, c->history[c->hist_pos], 255); c->input_len = (int)strlen(c->input);
                    pp_internal_request_repaint(osc->player_ctx); return 0;
                } else if (wp == VK_DOWN && c->hist_pos + 1 < c->hist_count) {
                    c->hist_pos++; strncpy(c->input, c->history[c->hist_pos], 255); c->input_len = (int)strlen(c->input);
                    pp_internal_request_repaint(osc->player_ctx); return 0;
                }
                return 0;
            }
            int ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            int alt   = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (power_dispatch_vk_key(osc->player_ctx, (UINT)wp, ctrl, shift, alt) == 0) return 0;
        } else if (msg == WM_NCDESTROY) {
            osc_detach_hwnd(osc);
        }
    }
    return CallWindowProcW(orig, hwnd, msg, wp, lp);
}

void osc_init(OscState* osc, void* player_ctx) {
    if (!osc) return;
    memset(osc, 0, sizeof(*osc));
    osc->player_ctx = player_ctx;
    osc->enabled = 0;
}

void osc_detach_hwnd(OscState* osc) {
    if (!osc || !osc->subclassed_hwnd) return;
    if (IsWindow(osc->subclassed_hwnd) && osc->orig_wndproc) {
        SetWindowLongPtrW(osc->subclassed_hwnd, GWLP_WNDPROC, (LONG_PTR)osc->orig_wndproc);
        RemovePropW(osc->subclassed_hwnd, OSC_PROP_NAME);
    }
    osc->subclassed_hwnd = NULL; osc->orig_wndproc = NULL;
}

void osc_attach_hwnd(OscState* osc, HWND hwnd) {
    if (!osc) return;
    osc_detach_hwnd(osc);
    if (!hwnd || !IsWindow(hwnd)) return;
    DWORD pid = 0; GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return;
    SetPropW(hwnd, OSC_PROP_NAME, (HANDLE)osc);
    osc->orig_wndproc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)osc_wndproc);
    osc->subclassed_hwnd = hwnd;
}

void osc_set_enabled(OscState* osc, int enabled) {
    if (!osc) return;
    osc->enabled = enabled ? 1 : 0;
    osc->visible = osc->enabled;
    if (osc->enabled) osc->last_activity_ms = GetTickCount64();
}
int osc_get_enabled(OscState* osc) { return osc ? osc->enabled : 0; }

/* Pro-OSC Layout:
 * Play[12..46] | Seekbar[56..w-268] | Time[w-260..w-178] | A[w-172..w-150] | S[w-146..w-124] | Mute[w-118..w-94] | Vol[w-88..w-34] | FS[w-28..w-8]
 */
static void osc_layout(int w, int h, int* bar_y, int* px0, int* px1, int* sx0, int* sx1,
                       int* ax0, int* ax1, int* subx0, int* subx1, int* mx0, int* mx1,
                       int* vx0, int* vx1, int* fx0, int* fx1)
{
    int bh = h >= 240 ? 48 : 34;
    *bar_y = h - bh;
    *px0 = 12; *px1 = 46;
    *fx1 = w - 8;  *fx0 = w - 28;
    *vx1 = w - 34; *vx0 = w - 88;
    *mx1 = w - 94; *mx0 = w - 118;
    *subx1 = w - 124; *subx0 = w - 146;
    *ax1 = w - 150; *ax0 = w - 172;
    *sx0 = 56; *sx1 = w - 266;
    if (*sx1 < *sx0 + 40) *sx1 = *sx0 + 40;
}

int osc_handle_mouse(OscState* osc, UINT msg, int x, int y, int vw, int vh, int wheel_delta) {
    if (!osc || !osc->enabled || vw <= 0 || vh <= 0) return 0;
    osc->last_mx = x; osc->last_my = y;
    osc->last_activity_ms = GetTickCount64();
    osc->visible = 1;

    int bar_y, px0, px1, sx0, sx1, ax0, ax1, subx0, subx1, mx0, mx1, vx0, vx1, fx0, fx1;
    osc_layout(vw, vh, &bar_y, &px0, &px1, &sx0, &sx1, &ax0, &ax1, &subx0, &subx1, &mx0, &mx1, &vx0, &vx1, &fx0, &fx1);

    if (msg == WM_MOUSEWHEEL && wheel_delta != 0) {
        double vol = pp_get_volume(osc->player_ctx) + (wheel_delta > 0 ? 5.0 : -5.0);
        if (vol < 0.0) vol = 0.0;
        if (vol > 150.0) vol = 150.0;
        pp_set_volume(osc->player_ctx, vol);
        pp_internal_request_repaint(osc->player_ctx);
        return 1;
    }

    int in_bar = (y >= bar_y && y <= vh);
    osc->hover_btn = 0;
    if (in_bar) {
        if (x >= px0 && x <= px1) osc->hover_btn = 1;
        else if (x >= sx0 && x <= sx1) { osc->hover_btn = 2; osc->hover_seek_x = x; }
        else if (x >= mx0 && x <= mx1) osc->hover_btn = 3;
        else if (x >= vx0 && x <= vx1) osc->hover_btn = 4;
        else if (x >= ax0 && x <= ax1) osc->hover_btn = 5;
        else if (x >= subx0 && x <= subx1) osc->hover_btn = 6;
        else if (x >= fx0 && x <= fx1) osc->hover_btn = 7;
    }

    if (msg == WM_LBUTTONDOWN && in_bar) {
        if (osc->hover_btn == 1) {
            pp_toggle_pause(osc->player_ctx);
        } else if (osc->hover_btn == 2) {
            osc->dragging_seek = 1;
            double frac = (double)(x - sx0) / (double)(sx1 - sx0);
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
            double dur = pp_get_duration(osc->player_ctx);
            if (dur > 0.0) pp_seek(osc->player_ctx, frac * dur);
        } else if (osc->hover_btn == 3) {
            pp_set_mute(osc->player_ctx, !pp_get_mute(osc->player_ctx));
        } else if (osc->hover_btn == 4) {
            osc->dragging_vol = 1;
            double frac = (double)(x - vx0) / (double)(vx1 - vx0);
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
            pp_set_volume(osc->player_ctx, frac * 100.0);
        } else if (osc->hover_btn == 5) {
            /* Cycle audio track */
            int vc = 0, ac = 0, cv = 0, ca = 0;
            pp_get_track_counts(osc->player_ctx, &vc, &ac);
            pp_internal_get_cur_tracks(osc->player_ctx, &cv, &ca);
            if (ac > 0) pp_set_audio_track(osc->player_ctx, (ca + 1) % ac);
        } else if (osc->hover_btn == 6) {
            /* Cycle subtitle track */
            int sc = pp_get_sub_track_count(osc->player_ctx);
            if (sc > 0) pp_set_sub_track(osc->player_ctx, 0);
        } else if (osc->hover_btn == 7) {
            osc->fullscreen_state = !osc->fullscreen_state;
        }
        pp_internal_request_repaint(osc->player_ctx);
        return 1;
    } else if (msg == WM_MOUSEMOVE) {
        if (osc->dragging_seek) {
            double frac = (double)(x - sx0) / (double)(sx1 - sx0);
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
            double dur = pp_get_duration(osc->player_ctx);
            if (dur > 0.0) pp_seek(osc->player_ctx, frac * dur);
            pp_internal_request_repaint(osc->player_ctx);
            return 1;
        } else if (osc->dragging_vol) {
            double frac = (double)(x - vx0) / (double)(vx1 - vx0);
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
            pp_set_volume(osc->player_ctx, frac * 100.0);
            pp_internal_request_repaint(osc->player_ctx);
            return 1;
        }
        pp_internal_request_repaint(osc->player_ctx);
    } else if (msg == WM_LBUTTONUP) {
        if (osc->dragging_seek || osc->dragging_vol) {
            osc->dragging_seek = 0; osc->dragging_vol = 0; return 1;
        }
    }
    return 0;
}

/* Compact 3x5 pixel font covering digits, A-Z, punctuation for OSC, Graph & Console */
static uint16_t glyph3x5(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    switch (c) {
        case '0': return 0x7B6F; case '1': return 0x2492; case '2': return 0x73E7; case '3': return 0x73CF;
        case '4': return 0x5BC9; case '5': return 0x79CF; case '6': return 0x79EF; case '7': return 0x7249;
        case '8': return 0x7BEF; case '9': return 0x7BC9; case ':': return 0x0410; case '/': return 0x1248;
        case '.': return 0x0002; case '-': return 0x01C0; case '>': return 0x4924; case '_': return 0x0007;
        case '[': return 0x6496; case ']': return 0x324B; case '=': return 0x0E38; case '+': return 0x05D0;
        case 'A': return 0x2BEA; case 'B': return 0x6BEB; case 'C': return 0x7927; case 'D': return 0x6B6E;
        case 'E': return 0x79E7; case 'F': return 0x79E4; case 'G': return 0x79AF; case 'H': return 0x5BEA;
        case 'I': return 0x7497; case 'J': return 0x124E; case 'K': return 0x5BCA; case 'L': return 0x4927;
        case 'M': return 0x5F6A; case 'N': return 0x5FEA; case 'O': return 0x7B6F; case 'P': return 0x7BE4;
        case 'Q': return 0x7B6D; case 'R': return 0x7BEA; case 'S': return 0x79CF; case 'T': return 0x7492;
        case 'U': return 0x5B6F; case 'V': return 0x5B6A; case 'W': return 0x5BFA; case 'X': return 0x5AAD;
        case 'Y': return 0x5AA2; case 'Z': return 0x72A7; default:  return 0x0000;
    }
}

static void blend_px(uint8_t* bgra, int w, int h, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    uint8_t* p = bgra + ((size_t)y * (size_t)w + (size_t)x) * 4;
    uint32_t ia = 255 - a;
    p[0] = (uint8_t)((b * a + p[0] * ia) / 255);
    p[1] = (uint8_t)((g * a + p[1] * ia) / 255);
    p[2] = (uint8_t)((r * a + p[2] * ia) / 255);
    p[3] = 255;
}

static void fill_rect(uint8_t* bgra, int w, int h, int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            blend_px(bgra, w, h, x, y, r, g, b, a);
}

static void draw_mini_str_col(uint8_t* bgra, int w, int h, int x, int y, const char* s, uint8_t r, uint8_t g, uint8_t b) {
    for (; *s && x < w - 8; s++, x += 8) {
        uint16_t mask = glyph3x5(*s);
        for (int row = 0; row < 5; row++)
            for (int col = 0; col < 3; col++)
                if (mask & (1 << (14 - (row * 3 + col))))
                    fill_rect(bgra, w, h, x + col * 2, y + row * 2, x + col * 2 + 2, y + row * 2 + 2, r, g, b, 245);
    }
}

static void draw_stats_page2_graph(OscState* osc, uint8_t* bgra, int w, int h) {
    StatsHudState* st = &osc->stats;
    int gx = 18, gy = 18;
    int gw = w > 420 ? 380 : (w - 36);
    int gh = 130;
    if (gw < 160 || gy + gh >= h) return;

    fill_rect(bgra, w, h, gx, gy, gx + gw, gy + gh, 14, 16, 22, 215);
    fill_rect(bgra, w, h, gx, gy, gx + gw, gy + 1, 80, 170, 255, 220);

    float mn = 999.0f, mx = 0.0f, sum = 0.0f;
    for (int i = 0; i < st->hist_count; i++) {
        float v = st->frame_ms[i];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
        sum += v;
    }
    float avg = st->hist_count > 0 ? (sum / st->hist_count) : 16.7f;
    if (st->hist_count == 0) { mn = 16.7f; mx = 16.7f; }
    float fps = avg > 0.1f ? (1000.0f / avg) : 0.0f;

    char hdr[96];
    snprintf(hdr, sizeof(hdr), "STATS P2: %.1f FPS  AVG %.1fMS  MAX %.1fMS", fps, avg, mx);
    draw_mini_str_col(bgra, w, h, gx + 8, gy + 8, hdr, 120, 220, 255);

    int plot_x = gx + 10, plot_y = gy + 28, plot_w = gw - 20, plot_h = gh - 38;
    fill_rect(bgra, w, h, plot_x, plot_y, plot_x + plot_w, plot_y + plot_h, 24, 28, 38, 220);

    /* Reference 16.7ms (60fps) dashed line */
    int ref_y = plot_y + plot_h - (int)(plot_h * (16.67f / 50.0f));
    fill_rect(bgra, w, h, plot_x, ref_y, plot_x + plot_w, ref_y + 1, 70, 140, 80, 160);

    /* Plot rolling frame-time bars */
    int n = st->hist_count > 0 ? st->hist_count : 1;
    for (int i = 0; i < st->hist_count; i++) {
        int idx = (st->hist_idx - st->hist_count + i + STATS_HIST_LEN) % STATS_HIST_LEN;
        float ms = st->frame_ms[idx];
        float norm = ms / 50.0f;
        if (norm > 1.0f) norm = 1.0f;
        int bh = (int)(norm * plot_h);
        if (bh < 2) bh = 2;
        int bx0 = plot_x + (i * plot_w) / STATS_HIST_LEN;
        int bx1 = plot_x + ((i + 1) * plot_w) / STATS_HIST_LEN;
        if (bx1 <= bx0) bx1 = bx0 + 1;
        uint8_t cr = ms > 33.0f ? 245 : 70;
        uint8_t cg = ms > 33.0f ? 95  : 225;
        uint8_t cb = ms > 33.0f ? 85  : 145;
        fill_rect(bgra, w, h, bx0, plot_y + plot_h - bh, bx1, plot_y + plot_h, cr, cg, cb, 235);
    }
    (void)n; (void)mn;
}

static void draw_live_console(OscState* osc, uint8_t* bgra, int w, int h) {
    ConsoleState* c = &osc->console;
    int ch = 96;
    int cy0 = h - ch - (osc->enabled && osc->visible ? 50 : 6);
    if (cy0 < 10) cy0 = 10;
    fill_rect(bgra, w, h, 8, cy0, w - 8, cy0 + ch, 10, 12, 18, 225);
    fill_rect(bgra, w, h, 8, cy0, w - 8, cy0 + 2, 100, 210, 255, 240);

    for (int i = 0; i < c->log_count; i++) {
        draw_mini_str_col(bgra, w, h, 16, cy0 + 8 + i * 15, c->logs[i], 195, 205, 215);
    }
    char prompt[280];
    snprintf(prompt, sizeof(prompt), "> %s_", c->input);
    draw_mini_str_col(bgra, w, h, 16, cy0 + ch - 18, prompt, 110, 255, 160);
}

void osc_composite_bgra(OscState* osc, uint8_t* bgra, int w, int h,
                        double pos_sec, double dur_sec, int paused, double volume, int muted)
{
    if (!osc || !bgra || w < 160 || h < 80) return;

    /* 1. Page 2 Live Frame-Timing Graph */
    if (osc->stats.page == 2) {
        draw_stats_page2_graph(osc, bgra, w, h);
    }

    /* 2. Interactive Live Console (~ / F12) */
    if (osc->console.visible) {
        draw_live_console(osc, bgra, w, h);
    }

    /* 3. Pro-OSC Bar */
    if (!osc->enabled) return;
    uint64_t now = GetTickCount64();
    if (!osc->dragging_seek && !osc->dragging_vol && osc->last_activity_ms > 0) {
        int bar_y_tmp = h - (h >= 240 ? 48 : 34);
        if (osc->last_my < bar_y_tmp && (now - osc->last_activity_ms) > 2800) osc->visible = 0;
    }
    if (!osc->visible) return;

    int bar_y, px0, px1, sx0, sx1, ax0, ax1, subx0, subx1, mx0, mx1, vx0, vx1, fx0, fx1;
    osc_layout(w, h, &bar_y, &px0, &px1, &sx0, &sx1, &ax0, &ax1, &subx0, &subx1, &mx0, &mx1, &vx0, &vx1, &fx0, &fx1);
    int cy = bar_y + (h - bar_y) / 2;

    fill_rect(bgra, w, h, 0, bar_y, w, h, 18, 20, 26, 210);
    fill_rect(bgra, w, h, 0, bar_y, w, bar_y + 1, 70, 140, 255, 160);

    /* Play / Pause */
    uint8_t br = (osc->hover_btn == 1) ? 90 : 235, bg = (osc->hover_btn == 1) ? 175 : 240, bb = (osc->hover_btn == 1) ? 255 : 248;
    if (paused) {
        for (int dy = -8; dy <= 8; dy++) {
            int span = (8 - abs(dy)) * 14 / 8;
            fill_rect(bgra, w, h, px0 + 10, cy + dy, px0 + 10 + span, cy + dy + 1, br, bg, bb, 255);
        }
    } else {
        fill_rect(bgra, w, h, px0 + 10, cy - 8, px0 + 15, cy + 8, br, bg, bb, 255);
        fill_rect(bgra, w, h, px0 + 19, cy - 8, px0 + 24, cy + 8, br, bg, bb, 255);
    }

    /* Seekbar + Progress + Chapter Markers */
    double frac = (dur_sec > 0.01) ? (pos_sec / dur_sec) : 0.0;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    int fill_x = sx0 + (int)((sx1 - sx0) * frac);
    fill_rect(bgra, w, h, sx0, cy - 3, sx1, cy + 3, 75, 80, 92, 230);
    fill_rect(bgra, w, h, sx0, cy - 3, fill_x, cy + 3, 64, 158, 255, 255);

    /* Chapter tick markers along seekbar */
    int nch = pp_get_chapter_count(osc->player_ctx);
    if (nch > 0 && dur_sec > 0.1) {
        for (int i = 0; i < nch && i < 64; i++) {
            double cs = 0, ce = 0;
            if (pp_get_chapter_info(osc->player_ctx, i, &cs, &ce, NULL, 0) == 0 && cs > 0.0 && cs < dur_sec) {
                int cx = sx0 + (int)((sx1 - sx0) * (cs / dur_sec));
                fill_rect(bgra, w, h, cx - 1, cy - 5, cx + 1, cy + 5, 255, 215, 70, 240);
            }
        }
    }
    fill_rect(bgra, w, h, fill_x - 4, cy - 6, fill_x + 4, cy + 6, 255, 255, 255, 255);

    /* Hover Time Preview Tooltip above Seekbar */
    if (osc->hover_btn == 2 && dur_sec > 0.1 && bar_y > 26) {
        double hfrac = (double)(osc->hover_seek_x - sx0) / (double)(sx1 - sx0);
        if (hfrac < 0.0) hfrac = 0.0;
        if (hfrac > 1.0) hfrac = 1.0;
        int ht = (int)(hfrac * dur_sec);
        char hstr[16];
        snprintf(hstr, sizeof(hstr), "%02d:%02d", (ht / 60) % 100, ht % 60);
        int tx = osc->hover_seek_x - 24;
        if (tx < 4) tx = 4;
        if (tx > w - 52) tx = w - 52;
        fill_rect(bgra, w, h, tx, bar_y - 22, tx + 48, bar_y - 4, 20, 24, 34, 235);
        draw_mini_str_col(bgra, w, h, tx + 5, bar_y - 18, hstr, 255, 230, 110);
    }

    /* Time display */
    int p_i = (int)(pos_sec < 0 ? 0 : pos_sec), d_i = (int)(dur_sec < 0 ? 0 : dur_sec);
    char tstr[32];
    snprintf(tstr, sizeof(tstr), "%02d:%02d/%02d:%02d", (p_i / 60) % 100, p_i % 60, (d_i / 60) % 100, d_i % 60);
    draw_mini_str_col(bgra, w, h, sx1 + 8, cy - 5, tstr, 240, 240, 245);

    /* Audio Track (A) & Sub Track (S) Buttons */
    fill_rect(bgra, w, h, ax0, cy - 9, ax1, cy + 9, osc->hover_btn == 5 ? 70 : 42, osc->hover_btn == 5 ? 120 : 48, 64, 230);
    draw_mini_str_col(bgra, w, h, ax0 + 7, cy - 5, "A", 230, 240, 255);
    fill_rect(bgra, w, h, subx0, cy - 9, subx1, cy + 9, osc->hover_btn == 6 ? 70 : 42, osc->hover_btn == 6 ? 120 : 48, 64, 230);
    draw_mini_str_col(bgra, w, h, subx0 + 7, cy - 5, "S", 230, 240, 255);

    /* Mute icon */
    uint8_t mr = muted ? 245 : 225, mg = muted ? 80 : 230, mb = muted ? 80 : 240;
    fill_rect(bgra, w, h, mx0 + 4, cy - 4, mx0 + 10, cy + 4, mr, mg, mb, 255);
    fill_rect(bgra, w, h, mx0 + 10, cy - 7, mx0 + 16, cy + 7, mr, mg, mb, 255);
    if (muted) {
        for (int k = -6; k <= 6; k++)
            fill_rect(bgra, w, h, mx0 + 14 + k, cy + k, mx0 + 16 + k, cy + k + 2, 255, 65, 65, 255);
    }

    /* Volume bar */
    double vfrac = muted ? 0.0 : (volume / 100.0);
    if (vfrac < 0.0) vfrac = 0.0;
    if (vfrac > 1.0) vfrac = 1.0;
    int vfill = vx0 + (int)((vx1 - vx0) * vfrac);
    fill_rect(bgra, w, h, vx0, cy - 3, vx1, cy + 3, 75, 80, 92, 230);
    fill_rect(bgra, w, h, vx0, cy - 3, vfill, cy + 3, 85, 215, 130, 255);

    /* Fullscreen icon [] */
    fill_rect(bgra, w, h, fx0, cy - 7, fx1, cy - 5, 220, 230, 245, 230);
    fill_rect(bgra, w, h, fx0, cy + 5, fx1, cy + 7, 220, 230, 245, 230);
    fill_rect(bgra, w, h, fx0, cy - 7, fx0 + 2, cy + 7, 220, 230, 245, 230);
    fill_rect(bgra, w, h, fx1 - 2, cy - 7, fx1, cy + 7, 220, 230, 245, 230);
}
