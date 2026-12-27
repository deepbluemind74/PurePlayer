/*
 * PurePlayer.dll - Static JavaScript Scripting Engine (MuJS 1.3.9)
 * Complete mpv JavaScript API (mp.*, mp.msg.*, mp.utils.*, timers, events, observers, hooks)
 */

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#include <mujs.h>
#include "js_engine.h"

/* Forward declarations into mpv_full.c */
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

extern int     mpv_command(PP_Handle ctx, const char** args);
extern int     mpv_command_string(PP_Handle ctx, const char* args);
extern int     mpv_get_property(PP_Handle ctx, const char* name, mpv_format format, void* data);
extern int     mpv_set_property(PP_Handle ctx, const char* name, mpv_format format, void* data);
extern int     mpv_set_property_string(PP_Handle ctx, const char* name, const char* val);
extern int     mpv_del_property(PP_Handle ctx, const char* name);
extern char*   mpv_get_property_string(PP_Handle ctx, const char* name);
extern char*   mpv_get_property_osd_string(PP_Handle ctx, const char* name);
extern void    mpv_free(void* p);
extern void    mpv_free_node_contents(mpv_node* node);
extern int64_t mpv_get_time_us(PP_Handle ctx);
extern int     pp_osd_show_text(PP_Handle ctx, const char* text, int duration_ms);
extern void    ext_lua_log(PP_Handle ctx, const char* prefix, int lvl_num, const char* lvl_str, const char* text);

#define MAX_JS_EVENTS 64
#define MAX_JS_OBS    64
#define MAX_JS_TIMERS 64
#define MAX_JS_MSGS   64
#define MAX_JS_HOOKS  32

typedef struct JsEvHandler {
    int   active;
    char  event_name[64];
    const char* fn_ref;
} JsEvHandler;

typedef struct JsObsHandler {
    int        active;
    char       prop_name[64];
    mpv_format fmt;
    const char* fn_ref;
    char       last_str[128];
} JsObsHandler;

typedef struct JsTimer {
    int         active;
    int         id;
    int         periodic;
    double      interval_ms;
    uint64_t    next_fire_ms;
    const char* fn_ref;
} JsTimer;

typedef struct JsMsgHandler {
    int         active;
    char        msg_name[64];
    const char* fn_ref;
} JsMsgHandler;

typedef struct JsHookHandler {
    int         active;
    int         priority;
    char        hook_name[64];
    const char* fn_ref;
} JsHookHandler;

struct JsEngine {
    CRITICAL_SECTION lock;
    PP_Handle        player;
    js_State*        J;
    char             last_error[512];
    char             script_opts[2048];
    char             cur_script_name[128];
    int              next_timer_id;
    JsEvHandler      events[MAX_JS_EVENTS];
    JsObsHandler     observers[MAX_JS_OBS];
    JsTimer          timers[MAX_JS_TIMERS];
    JsMsgHandler     msgs[MAX_JS_MSGS];
    JsHookHandler    hooks[MAX_JS_HOOKS];
};

static JsEngine* get_je(js_State* J) {
    return (JsEngine*)js_getcontext(J);
}

static void record_js_err(JsEngine* je, js_State* J) {
    const char* err = js_trystring(J, -1, "JavaScript error");
    if (err) {
        strncpy(je->last_error, err, sizeof(je->last_error) - 1);
        je->last_error[sizeof(je->last_error) - 1] = '\0';
        ext_lua_log(je->player, "js", 20, "error", je->last_error);
    }
    js_pop(J, 1);
}

static void js_push_mpv_node(js_State* J, const mpv_node* n) {
    if (!n) { js_pushundefined(J); return; }
    switch (n->format) {
        case MPV_FORMAT_STRING:
        case MPV_FORMAT_OSD_STRING:
            js_pushstring(J, n->u.string ? n->u.string : "");
            break;
        case MPV_FORMAT_FLAG:
            js_pushboolean(J, n->u.flag ? 1 : 0);
            break;
        case MPV_FORMAT_INT64:
            js_pushnumber(J, (double)n->u.int64);
            break;
        case MPV_FORMAT_DOUBLE:
            js_pushnumber(J, n->u.double_);
            break;
        case MPV_FORMAT_NODE_ARRAY:
            js_newarray(J);
            if (n->u.list) {
                for (int i = 0; i < n->u.list->num; i++) {
                    js_push_mpv_node(J, &n->u.list->values[i]);
                    js_setindex(J, -2, i);
                }
            }
            break;
        case MPV_FORMAT_NODE_MAP:
            js_newobject(J);
            if (n->u.list) {
                for (int i = 0; i < n->u.list->num; i++) {
                    if (n->u.list->keys && n->u.list->keys[i]) {
                        js_push_mpv_node(J, &n->u.list->values[i]);
                        js_setproperty(J, -2, n->u.list->keys[i]);
                    }
                }
            }
            break;
        default:
            js_pushundefined(J);
            break;
    }
}

/* ============================================================================
 * Win32 Subprocess for mp.command_native({name:"subprocess",...}) & mp.utils.subprocess
 * ============================================================================ */
static char* js_read_pipe(HANDLE hPipe, size_t* out_len) {
    size_t cap = 4096, len = 0;
    char* buf = (char*)malloc(cap);
    if (!buf) { if (out_len) *out_len = 0; return NULL; }
    for (;;) {
        if (len + 1024 > cap) {
            if (cap > 8 * 1024 * 1024) break;
            cap *= 2;
            char* nb = (char*)realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        DWORD got = 0;
        if (!ReadFile(hPipe, buf + len, (DWORD)(cap - len - 1), &got, NULL) || got == 0) break;
        len += got;
    }
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

static void js_run_subprocess(js_State* J, int obj_idx) {
    if (!js_isobject(J, obj_idx)) { js_pushundefined(J); return; }
    js_getproperty(J, obj_idx, "args");
    if (!js_isarray(J, -1)) {
        js_pop(J, 1);
        js_newobject(J);
        js_pushnumber(J, -1); js_setproperty(J, -2, "status");
        js_pushstring(J, "missing args"); js_setproperty(J, -2, "error_string");
        return;
    }
    int len = js_getlength(J, -1);
    char cmdline[4096] = {0};
    for (int i = 0; i < len; i++) {
        js_getindex(J, -1, i);
        const char* a = js_tostring(J, -1);
        if (i > 0 && strlen(cmdline) + 2 < sizeof(cmdline)) strcat(cmdline, " ");
        int need_q = (a && (strchr(a, ' ') || strchr(a, '\t') || *a == '\0'));
        if (need_q && strlen(cmdline) + 2 < sizeof(cmdline)) strcat(cmdline, "\"");
        if (a) strncat(cmdline, a, sizeof(cmdline) - strlen(cmdline) - 4);
        if (need_q && strlen(cmdline) + 2 < sizeof(cmdline)) strcat(cmdline, "\"");
        js_pop(J, 1);
    }
    js_pop(J, 1); /* args */

    int cap_out = 1, cap_err = 0;
    js_getproperty(J, obj_idx, "capture_stdout");
    if (!js_isundefined(J, -1)) cap_out = js_toboolean(J, -1);
    js_pop(J, 1);
    js_getproperty(J, obj_idx, "capture_stderr");
    if (!js_isundefined(J, -1)) cap_err = js_toboolean(J, -1);
    js_pop(J, 1);

    wchar_t wcmd[4096];
    MultiByteToWideChar(CP_UTF8, 0, cmdline, -1, wcmd, 4096);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL;
    STARTUPINFOW si; memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
    PROCESS_INFORMATION pi; memset(&pi, 0, sizeof(pi));
    si.dwFlags = STARTF_USESHOWWINDOW | ((cap_out || cap_err) ? STARTF_USESTDHANDLES : 0);
    si.wShowWindow = SW_HIDE;
    if (cap_out) { CreatePipe(&out_r, &out_w, &sa, 0); SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0); }
    if (cap_err) { CreatePipe(&err_r, &err_w, &sa, 0); SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0); }
    if (cap_out || cap_err) {
        si.hStdOutput = out_w ? out_w : GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError  = err_w ? err_w : GetStdHandle(STD_ERROR_HANDLE);
        si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    }

    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, (cap_out || cap_err) ? TRUE : FALSE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (out_w) CloseHandle(out_w);
    if (err_w) CloseHandle(err_w);
    if (!ok) {
        if (out_r) CloseHandle(out_r);
        if (err_r) CloseHandle(err_r);
        js_newobject(J);
        js_pushnumber(J, -1); js_setproperty(J, -2, "status");
        js_pushstring(J, "init"); js_setproperty(J, -2, "error_string");
        return;
    }

    size_t out_len = 0, err_len = 0;
    char* out_s = out_r ? js_read_pipe(out_r, &out_len) : NULL;
    char* err_s = err_r ? js_read_pipe(err_r, &err_len) : NULL;
    if (out_r) CloseHandle(out_r);
    if (err_r) CloseHandle(err_r);
    WaitForSingleObject(pi.hProcess, 15000);
    DWORD ec = 0; GetExitCodeProcess(pi.hProcess, &ec);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);

    js_newobject(J);
    js_pushnumber(J, (double)(int32_t)ec); js_setproperty(J, -2, "status");
    js_pushstring(J, ""); js_setproperty(J, -2, "error_string");
    js_pushboolean(J, 0); js_setproperty(J, -2, "killed_by_us");
    js_pushstring(J, out_s ? out_s : ""); js_setproperty(J, -2, "stdout");
    js_pushstring(J, err_s ? err_s : ""); js_setproperty(J, -2, "stderr");
    free(out_s); free(err_s);
}

/* ============================================================================
 * mp.* JS Bindings
 * ============================================================================ */
static void j_mp_command(js_State* J) {
    JsEngine* je = get_je(J);
    const char* s = js_tostring(J, 1);
    int rc = mpv_command_string(je->player, s);
    js_pushboolean(J, rc >= 0);
}

static void j_mp_commandv(js_State* J) {
    JsEngine* je = get_je(J);
    int top = js_gettop(J) - 1;
    if (top <= 0) { js_pushboolean(J, 0); return; }
    if (top > 15) top = 15;
    const char* argv[16] = {0};
    for (int i = 0; i < top; i++) argv[i] = js_tostring(J, i + 1);
    int rc = mpv_command(je->player, argv);
    js_pushboolean(J, rc >= 0);
}

static void j_mp_command_native(js_State* J) {
    JsEngine* je = get_je(J);
    if (js_isarray(J, 1)) {
        int n = js_getlength(J, 1);
        if (n <= 0) { js_pushundefined(J); return; }
        if (n > 15) n = 15;
        char* bufs[16] = {0};
        const char* argv[16] = {0};
        for (int i = 0; i < n; i++) {
            js_getindex(J, 1, i);
            bufs[i] = _strdup(js_tostring(J, -1));
            argv[i] = bufs[i];
            js_pop(J, 1);
        }
        int rc = mpv_command(je->player, argv);
        for (int i = 0; i < n; i++) free(bufs[i]);
        js_pushboolean(J, rc >= 0);
        return;
    }
    if (js_isobject(J, 1)) {
        js_getproperty(J, 1, "name");
        const char* cname = js_isstring(J, -1) ? js_tostring(J, -1) : "";
        int is_sub = (strcmp(cname, "subprocess") == 0);
        js_pop(J, 1);
        if (is_sub) { js_run_subprocess(J, 1); return; }
    }
    js_pushundefined(J);
}

static void j_mp_get_property(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    char* v = mpv_get_property_string(je->player, name);
    if (v) { js_pushstring(J, v); mpv_free(v); return; }
    if (js_gettop(J) >= 3 && !js_isundefined(J, 2)) js_copy(J, 2);
    else js_pushundefined(J);
}

static void j_mp_get_property_osd(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    char* v = mpv_get_property_osd_string(je->player, name);
    if (v) { js_pushstring(J, v); mpv_free(v); return; }
    if (js_gettop(J) >= 3 && !js_isundefined(J, 2)) js_copy(J, 2);
    else js_pushstring(J, "");
}

static void j_mp_get_property_number(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    double v = 0.0;
    if (mpv_get_property(je->player, name, MPV_FORMAT_DOUBLE, &v) >= 0) { js_pushnumber(J, v); return; }
    if (js_gettop(J) >= 3 && !js_isundefined(J, 2)) js_copy(J, 2);
    else js_pushundefined(J);
}

static void j_mp_get_property_bool(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    int v = 0;
    if (mpv_get_property(je->player, name, MPV_FORMAT_FLAG, &v) >= 0) { js_pushboolean(J, v); return; }
    if (js_gettop(J) >= 3 && !js_isundefined(J, 2)) js_copy(J, 2);
    else js_pushundefined(J);
}

static void j_mp_get_property_native(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    mpv_node node; memset(&node, 0, sizeof(node));
    if (mpv_get_property(je->player, name, MPV_FORMAT_NODE, &node) >= 0) {
        js_push_mpv_node(J, &node);
        mpv_free_node_contents(&node);
        return;
    }
    if (js_gettop(J) >= 3 && !js_isundefined(J, 2)) js_copy(J, 2);
    else js_pushundefined(J);
}

static void j_mp_set_property(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    const char* val = js_tostring(J, 2);
    js_pushboolean(J, mpv_set_property_string(je->player, name, val) >= 0);
}

static void j_mp_set_property_number(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    double v = js_tonumber(J, 2);
    js_pushboolean(J, mpv_set_property(je->player, name, MPV_FORMAT_DOUBLE, &v) >= 0);
}

static void j_mp_set_property_bool(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    int v = js_toboolean(J, 2);
    js_pushboolean(J, mpv_set_property(je->player, name, MPV_FORMAT_FLAG, &v) >= 0);
}

static void j_mp_del_property(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    js_pushboolean(J, mpv_del_property(je->player, name) >= 0);
}

static void j_mp_osd_message(js_State* J) {
    JsEngine* je = get_je(J);
    const char* text = js_tostring(J, 1);
    double sec = (js_gettop(J) >= 3 && !js_isundefined(J, 2)) ? js_tonumber(J, 2) : 1.0;
    pp_osd_show_text(je->player, text, (int)(sec * 1000.0));
    js_pushundefined(J);
}

static void j_mp_get_time(js_State* J) {
    JsEngine* je = get_je(J);
    js_pushnumber(J, (double)mpv_get_time_us(je->player) / 1000000.0);
}

static void j_mp_get_script_name(js_State* J) {
    JsEngine* je = get_je(J);
    js_pushstring(J, je->cur_script_name[0] ? je->cur_script_name : "js_script");
}

static void j_mp_get_opt(js_State* J) {
    JsEngine* je = get_je(J);
    const char* key = js_tostring(J, 1);
    const char* p = je->script_opts;
    size_t klen = strlen(key);
    while (*p) {
        const char* comma = strchr(p, ',');
        size_t slen = comma ? (size_t)(comma - p) : strlen(p);
        if (slen > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            char val[256];
            size_t vlen = slen - klen - 1;
            if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
            memcpy(val, p + klen + 1, vlen); val[vlen] = '\0';
            js_pushstring(J, val);
            return;
        }
        if (!comma) break;
        p = comma + 1;
    }
    if (js_gettop(J) >= 3 && !js_isundefined(J, 2)) js_copy(J, 2);
    else js_pushundefined(J);
}

static void j_mp_register_event(js_State* J) {
    JsEngine* je = get_je(J);
    const char* ev = js_tostring(J, 1);
    if (!js_iscallable(J, 2)) { js_pushundefined(J); return; }
    for (int i = 0; i < MAX_JS_EVENTS; i++) {
        if (!je->events[i].active) {
            je->events[i].active = 1;
            strncpy(je->events[i].event_name, ev, 63);
            js_copy(J, 2);
            je->events[i].fn_ref = js_ref(J);
            break;
        }
    }
    js_pushundefined(J);
}

static void j_mp_observe_property(js_State* J) {
    JsEngine* je = get_je(J);
    const char* prop = js_tostring(J, 1);
    const char* type = js_isstring(J, 2) ? js_tostring(J, 2) : "string";
    int fn_idx = js_iscallable(J, 3) ? 3 : (js_iscallable(J, 2) ? 2 : 0);
    if (!fn_idx) { js_pushundefined(J); return; }
    mpv_format fmt = MPV_FORMAT_STRING;
    if (strcmp(type, "number") == 0) fmt = MPV_FORMAT_DOUBLE;
    else if (strcmp(type, "bool") == 0) fmt = MPV_FORMAT_FLAG;
    else if (strcmp(type, "native") == 0) fmt = MPV_FORMAT_NODE;
    for (int i = 0; i < MAX_JS_OBS; i++) {
        if (!je->observers[i].active) {
            je->observers[i].active = 1;
            strncpy(je->observers[i].prop_name, prop, 63);
            je->observers[i].fmt = fmt;
            char* cur = mpv_get_property_string(je->player, prop);
            if (cur) { strncpy(je->observers[i].last_str, cur, 127); mpv_free(cur); }
            else je->observers[i].last_str[0] = '\0';
            js_copy(J, fn_idx);
            je->observers[i].fn_ref = js_ref(J);
            break;
        }
    }
    js_pushundefined(J);
}

static void j_mp_add_hook(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    int prio = js_isnumber(J, 2) ? (int)js_tonumber(J, 2) : 50;
    int fn_idx = js_iscallable(J, 3) ? 3 : (js_iscallable(J, 2) ? 2 : 0);
    if (!fn_idx) { js_pushundefined(J); return; }
    for (int i = 0; i < MAX_JS_HOOKS; i++) {
        if (!je->hooks[i].active) {
            je->hooks[i].active = 1;
            je->hooks[i].priority = prio;
            strncpy(je->hooks[i].hook_name, name, 63);
            js_copy(J, fn_idx);
            je->hooks[i].fn_ref = js_ref(J);
            break;
        }
    }
    js_pushundefined(J);
}

static void j_mp_register_script_message(js_State* J) {
    JsEngine* je = get_je(J);
    const char* name = js_tostring(J, 1);
    if (!js_iscallable(J, 2)) { js_pushundefined(J); return; }
    for (int i = 0; i < MAX_JS_MSGS; i++) {
        if (!je->msgs[i].active) {
            je->msgs[i].active = 1;
            strncpy(je->msgs[i].msg_name, name, 63);
            js_copy(J, 2);
            je->msgs[i].fn_ref = js_ref(J);
            break;
        }
    }
    js_pushundefined(J);
}

static void j_mp_add_key_binding(js_State* J) {
    /* Register as script message name (compatible with input.conf script-binding) */
    JsEngine* je = get_je(J);
    const char* name = js_isstring(J, 2) ? js_tostring(J, 2) : js_tostring(J, 1);
    int fn_idx = js_iscallable(J, 3) ? 3 : (js_iscallable(J, 2) ? 2 : 0);
    if (fn_idx && name && *name) {
        for (int i = 0; i < MAX_JS_MSGS; i++) {
            if (!je->msgs[i].active) {
                je->msgs[i].active = 1;
                strncpy(je->msgs[i].msg_name, name, 63);
                js_copy(J, fn_idx);
                je->msgs[i].fn_ref = js_ref(J);
                break;
            }
        }
    }
    js_pushundefined(J);
}

/* Timers: setTimeout / setInterval / clearTimeout / clearInterval */
static void js_add_timer_common(js_State* J, int periodic) {
    JsEngine* je = get_je(J);
    if (!js_iscallable(J, 1)) { js_pushnumber(J, 0); return; }
    double ms = js_isnumber(J, 2) ? js_tonumber(J, 2) : 0.0;
    if (ms < 1.0) ms = 1.0;
    for (int i = 0; i < MAX_JS_TIMERS; i++) {
        if (!je->timers[i].active) {
            je->timers[i].active = 1;
            je->timers[i].id = ++je->next_timer_id;
            je->timers[i].periodic = periodic;
            je->timers[i].interval_ms = ms;
            je->timers[i].next_fire_ms = GetTickCount64() + (uint64_t)ms;
            js_copy(J, 1);
            je->timers[i].fn_ref = js_ref(J);
            js_pushnumber(J, je->timers[i].id);
            return;
        }
    }
    js_pushnumber(J, 0);
}
static void j_set_timeout(js_State* J)  { js_add_timer_common(J, 0); }
static void j_set_interval(js_State* J) { js_add_timer_common(J, 1); }
static void j_clear_timer(js_State* J) {
    JsEngine* je = get_je(J);
    int id = (int)js_tonumber(J, 1);
    for (int i = 0; i < MAX_JS_TIMERS; i++) {
        if (je->timers[i].active && je->timers[i].id == id) {
            je->timers[i].active = 0;
            if (je->timers[i].fn_ref) { js_unref(J, je->timers[i].fn_ref); je->timers[i].fn_ref = NULL; }
        }
    }
    js_pushundefined(J);
}

/* mp.msg.* */
static void js_msg_log_level(js_State* J, int lvl_num, const char* lvl_str, int arg_start) {
    JsEngine* je = get_je(J);
    char buf[1024] = {0};
    int top = js_gettop(J);
    for (int i = arg_start; i < top; i++) {
        if (i > arg_start && strlen(buf) + 2 < sizeof(buf)) strcat(buf, " ");
        const char* s = js_trystring(J, i, "");
        if (s) strncat(buf, s, sizeof(buf) - strlen(buf) - 1);
    }
    ext_lua_log(je->player, je->cur_script_name[0] ? je->cur_script_name : "js", lvl_num, lvl_str, buf);
    js_pushundefined(J);
}
static void j_msg_log(js_State* J) {
    const char* lv = js_tostring(J, 1);
    int n = 40;
    if (strcmp(lv, "fatal") == 0) n = 10;
    else if (strcmp(lv, "error") == 0) n = 20;
    else if (strcmp(lv, "warn") == 0) n = 30;
    else if (strcmp(lv, "v") == 0) n = 50;
    else if (strcmp(lv, "debug") == 0) n = 60;
    js_msg_log_level(J, n, lv, 2);
}
static void j_msg_fatal(js_State* J)   { js_msg_log_level(J, 10, "fatal", 1); }
static void j_msg_error(js_State* J)   { js_msg_log_level(J, 20, "error", 1); }
static void j_msg_warn(js_State* J)    { js_msg_log_level(J, 30, "warn",  1); }
static void j_msg_info(js_State* J)    { js_msg_log_level(J, 40, "info",  1); }
static void j_msg_verbose(js_State* J) { js_msg_log_level(J, 50, "v",     1); }
static void j_msg_debug(js_State* J)   { js_msg_log_level(J, 60, "debug", 1); }

/* mp.utils.* */
static void j_utils_read_file(js_State* J) {
    const char* p = js_tostring(J, 1);
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, p, -1, wp, 1024)) js_error(J, "invalid path");
    FILE* fp = _wfopen(wp, L"rb");
    if (!fp) js_error(J, "cannot open file: %s", p);
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    if (sz < 0) sz = 0;
    if (sz > 16 * 1024 * 1024) sz = 16 * 1024 * 1024;
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); js_error(J, "oom"); }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[got] = '\0';
    js_pushlstring(J, buf, (int)got);
    free(buf);
}

static void j_utils_write_file(js_State* J) {
    const char* p = js_tostring(J, 1);
    const char* data = js_tostring(J, 2);
    if (strncmp(p, "file://", 7) == 0) p += 7;
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, p, -1, wp, 1024)) js_error(J, "invalid path");
    FILE* fp = _wfopen(wp, L"wb");
    if (!fp) js_error(J, "cannot write file: %s", p);
    fwrite(data, 1, strlen(data), fp);
    fclose(fp);
    js_pushundefined(J);
}

static void j_utils_join_path(js_State* J) {
    const char* a = js_tostring(J, 1);
    const char* b = js_tostring(J, 2);
    char out[1024];
    size_t al = strlen(a);
    if (al > 0 && (a[al-1] == '\\' || a[al-1] == '/')) snprintf(out, sizeof(out), "%s%s", a, b);
    else snprintf(out, sizeof(out), "%s\\%s", a, b);
    js_pushstring(J, out);
}

static void j_utils_split_path(js_State* J) {
    const char* p = js_tostring(J, 1);
    const char* s1 = strrchr(p, '\\');
    const char* s2 = strrchr(p, '/');
    const char* sep = s2 > s1 ? s2 : s1;
    js_newarray(J);
    if (!sep) {
        js_pushstring(J, ""); js_setindex(J, -2, 0);
        js_pushstring(J, p);  js_setindex(J, -2, 1);
    } else {
        size_t dl = (size_t)(sep - p + 1);
        char dir[1024]; if (dl >= sizeof(dir)) dl = sizeof(dir) - 1;
        memcpy(dir, p, dl); dir[dl] = '\0';
        js_pushstring(J, dir);     js_setindex(J, -2, 0);
        js_pushstring(J, sep + 1); js_setindex(J, -2, 1);
    }
}

static void j_utils_getcwd(js_State* J) {
    wchar_t wdir[1024];
    DWORD n = GetCurrentDirectoryW(1024, wdir);
    char out[1024] = {0};
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, wdir, -1, out, 1024, NULL, NULL);
    js_pushstring(J, out);
}

static void j_utils_getpid(js_State* J) {
    js_pushnumber(J, (double)GetCurrentProcessId());
}

static void j_utils_getenv(js_State* J) {
    const char* k = js_tostring(J, 1);
    const char* v = getenv(k);
    if (v) js_pushstring(J, v); else js_pushundefined(J);
}

static void j_utils_file_info(js_State* J) {
    const char* p = js_tostring(J, 1);
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, p, -1, wp, 1024)) { js_pushundefined(J); return; }
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(wp, GetFileExInfoStandard, &fad)) { js_pushundefined(J); return; }
    uint64_t sz = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    js_newobject(J);
    js_pushnumber(J, (double)sz); js_setproperty(J, -2, "size");
    js_pushboolean(J, (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0); js_setproperty(J, -2, "is_dir");
    js_pushboolean(J, (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : 1); js_setproperty(J, -2, "is_file");
}

static void j_utils_readdir(js_State* J) {
    const char* dir = js_tostring(J, 1);
    char pat[1024];
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    wchar_t wpat[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, pat, -1, wpat, 1024)) { js_pushundefined(J); return; }
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(wpat, &fd);
    if (hf == INVALID_HANDLE_VALUE) { js_pushundefined(J); return; }
    js_newarray(J);
    int idx = 0;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        char u8[512];
        WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, u8, sizeof(u8), NULL, NULL);
        js_pushstring(J, u8);
        js_setindex(J, -2, idx++);
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

static void j_utils_subprocess(js_State* J) {
    js_run_subprocess(J, 1);
}

static void j_print(js_State* J) { js_msg_log_level(J, 40, "info", 1); }

static void reg_fn(js_State* J, const char* name, js_CFunction fn, int nargs) {
    js_newcfunction(J, fn, name, nargs);
    js_setproperty(J, -2, name);
}

/* ============================================================================
 * Public Lifecycle & Dispatch
 * ============================================================================ */

JsEngine* js_eng_create(PP_Handle player) {
    JsEngine* je = (JsEngine*)calloc(1, sizeof(JsEngine));
    if (!je) return NULL;
    InitializeCriticalSection(&je->lock);
    je->player = player;

    js_State* J = js_newstate(NULL, NULL, JS_STRICT);
    if (!J) { DeleteCriticalSection(&je->lock); free(je); return NULL; }
    je->J = J;
    js_setcontext(J, je);

    /* Global helpers: print, dump, setTimeout, setInterval, clearTimeout, clearInterval */
    js_newcfunction(J, j_print, "print", 1); js_setglobal(J, "print");
    js_newcfunction(J, j_print, "dump",  1); js_setglobal(J, "dump");
    js_newcfunction(J, j_set_timeout,  "setTimeout",    2); js_setglobal(J, "setTimeout");
    js_newcfunction(J, j_set_interval, "setInterval",   2); js_setglobal(J, "setInterval");
    js_newcfunction(J, j_clear_timer,  "clearTimeout",  1); js_setglobal(J, "clearTimeout");
    js_newcfunction(J, j_clear_timer,  "clearInterval", 1); js_setglobal(J, "clearInterval");

    /* Global mp object */
    js_newobject(J);
    reg_fn(J, "command",                 j_mp_command,                 1);
    reg_fn(J, "commandv",                j_mp_commandv,                0);
    reg_fn(J, "command_native",          j_mp_command_native,          1);
    reg_fn(J, "get_property",            j_mp_get_property,            2);
    reg_fn(J, "get_property_osd",        j_mp_get_property_osd,        2);
    reg_fn(J, "get_property_number",     j_mp_get_property_number,     2);
    reg_fn(J, "get_property_bool",       j_mp_get_property_bool,       2);
    reg_fn(J, "get_property_native",     j_mp_get_property_native,     2);
    reg_fn(J, "set_property",            j_mp_set_property,            2);
    reg_fn(J, "set_property_number",     j_mp_set_property_number,     2);
    reg_fn(J, "set_property_bool",       j_mp_set_property_bool,       2);
    reg_fn(J, "del_property",            j_mp_del_property,            1);
    reg_fn(J, "osd_message",             j_mp_osd_message,             2);
    reg_fn(J, "get_time",                j_mp_get_time,                0);
    reg_fn(J, "get_script_name",         j_mp_get_script_name,         0);
    reg_fn(J, "get_opt",                 j_mp_get_opt,                 2);
    reg_fn(J, "register_event",          j_mp_register_event,          2);
    reg_fn(J, "observe_property",        j_mp_observe_property,        3);
    reg_fn(J, "add_hook",                j_mp_add_hook,                3);
    reg_fn(J, "register_script_message", j_mp_register_script_message, 2);
    reg_fn(J, "add_key_binding",         j_mp_add_key_binding,         3);
    reg_fn(J, "add_forced_key_binding",  j_mp_add_key_binding,         3);

    /* mp.msg */
    js_newobject(J);
    reg_fn(J, "log",     j_msg_log,     2);
    reg_fn(J, "fatal",   j_msg_fatal,   1);
    reg_fn(J, "error",   j_msg_error,   1);
    reg_fn(J, "warn",    j_msg_warn,    1);
    reg_fn(J, "info",    j_msg_info,    1);
    reg_fn(J, "verbose", j_msg_verbose, 1);
    reg_fn(J, "debug",   j_msg_debug,   1);
    js_setproperty(J, -2, "msg");

    /* mp.utils */
    js_newobject(J);
    reg_fn(J, "read_file",  j_utils_read_file,  1);
    reg_fn(J, "write_file", j_utils_write_file, 2);
    reg_fn(J, "join_path",  j_utils_join_path,  2);
    reg_fn(J, "split_path", j_utils_split_path, 1);
    reg_fn(J, "getcwd",     j_utils_getcwd,     0);
    reg_fn(J, "getpid",     j_utils_getpid,     0);
    reg_fn(J, "getenv",     j_utils_getenv,     1);
    reg_fn(J, "file_info",  j_utils_file_info,  1);
    reg_fn(J, "readdir",    j_utils_readdir,    1);
    reg_fn(J, "subprocess", j_utils_subprocess, 1);
    js_setproperty(J, -2, "utils");

    js_setglobal(J, "mp");

    /* Bootstrap mp.options.read_options & mp.utils.format_json / parse_json */
    static const char* JS_BOOT =
        "mp.options = {\n"
        "  read_options: function(opts, id) {\n"
        "    var pfx = (id || mp.get_script_name()) + '-';\n"
        "    for (var k in opts) {\n"
        "      var v = mp.get_opt(pfx + k);\n"
        "      if (v === undefined) v = mp.get_opt(k);\n"
        "      if (v !== undefined) {\n"
        "        if (typeof opts[k] === 'boolean') opts[k] = (v === 'yes' || v === 'true' || v === '1');\n"
        "        else if (typeof opts[k] === 'number') opts[k] = Number(v);\n"
        "        else opts[k] = String(v);\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "};\n"
        "mp.utils.format_json = function(v) { return JSON.stringify(v); };\n"
        "mp.utils.parse_json = function(s) { return JSON.parse(s); };\n";
    if (js_dostring(J, JS_BOOT) != 0) {
        record_js_err(je, J);
    }
    return je;
}

void js_eng_destroy(JsEngine* je) {
    if (!je) return;
    EnterCriticalSection(&je->lock);
    if (je->J) { js_freestate(je->J); je->J = NULL; }
    LeaveCriticalSection(&je->lock);
    DeleteCriticalSection(&je->lock);
    free(je);
}

void js_eng_set_script_opts(JsEngine* je, const char* opts_csv) {
    if (!je) return;
    EnterCriticalSection(&je->lock);
    strncpy(je->script_opts, opts_csv ? opts_csv : "", sizeof(je->script_opts) - 1);
    LeaveCriticalSection(&je->lock);
}

int js_eng_load_file(JsEngine* je, const char* utf8_path) {
    if (!je || !je->J || !utf8_path || !*utf8_path) return -1;
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wp, 1024)) return -1;
    FILE* fp = _wfopen(wp, L"rb");
    if (!fp) {
        snprintf(je->last_error, sizeof(je->last_error), "cannot open js script: %s", utf8_path);
        return -1;
    }
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(fp); return -1; }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return -1; }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[got] = '\0';

    const char* code = buf;
    if (got >= 3 && (uint8_t)code[0] == 0xEF && (uint8_t)code[1] == 0xBB && (uint8_t)code[2] == 0xBF) code += 3;

    const char* base = strrchr(utf8_path, '\\');
    const char* b2 = strrchr(utf8_path, '/');
    if (b2 > base) base = b2;
    base = base ? base + 1 : utf8_path;

    EnterCriticalSection(&je->lock);
    strncpy(je->cur_script_name, base, sizeof(je->cur_script_name) - 1);
    char* dot = strrchr(je->cur_script_name, '.');
    if (dot) *dot = '\0';
    je->last_error[0] = '\0';

    int rc = 0;
    if (js_ploadstring(je->J, utf8_path, code) == 0) {
        js_pushundefined(je->J);
        if (js_pcall(je->J, 0) != 0) { record_js_err(je, je->J); rc = -1; }
        else js_pop(je->J, 1);
    } else {
        record_js_err(je, je->J); rc = -1;
    }
    LeaveCriticalSection(&je->lock);
    free(buf);
    return rc;
}

int js_eng_eval(JsEngine* je, const char* utf8_code) {
    if (!je || !je->J || !utf8_code) return -1;
    EnterCriticalSection(&je->lock);
    je->last_error[0] = '\0';
    int rc = 0;
    if (js_ploadstring(je->J, "[eval]", utf8_code) == 0) {
        js_pushundefined(je->J);
        if (js_pcall(je->J, 0) != 0) { record_js_err(je, je->J); rc = -1; }
        else js_pop(je->J, 1);
    } else {
        record_js_err(je, je->J); rc = -1;
    }
    LeaveCriticalSection(&je->lock);
    return rc;
}

const char* js_eng_get_last_error(JsEngine* je) { return je ? je->last_error : ""; }

void js_eng_dispatch_event(JsEngine* je, int event_id, const char* event_name) {
    if (!je || !je->J || !event_name) return;
    EnterCriticalSection(&je->lock);
    js_State* J = je->J;
    for (int i = 0; i < MAX_JS_EVENTS; i++) {
        if (je->events[i].active && strcmp(je->events[i].event_name, event_name) == 0 && je->events[i].fn_ref) {
            js_getregistry(J, je->events[i].fn_ref);
            js_pushundefined(J);
            js_newobject(J);
            js_pushstring(J, event_name); js_setproperty(J, -2, "event");
            js_pushnumber(J, (double)event_id); js_setproperty(J, -2, "id");
            if (js_pcall(J, 1) != 0) record_js_err(je, J);
            else js_pop(J, 1);
        }
    }
    LeaveCriticalSection(&je->lock);
}

void js_eng_dispatch_script_message(JsEngine* je, int argc, const char** argv) {
    if (!je || !je->J || argc < 1 || !argv || !argv[0]) return;
    EnterCriticalSection(&je->lock);
    js_State* J = je->J;
    for (int i = 0; i < MAX_JS_MSGS; i++) {
        if (je->msgs[i].active && strcmp(je->msgs[i].msg_name, argv[0]) == 0 && je->msgs[i].fn_ref) {
            js_getregistry(J, je->msgs[i].fn_ref);
            js_pushundefined(J);
            for (int a = 1; a < argc; a++) js_pushstring(J, argv[a] ? argv[a] : "");
            if (js_pcall(J, argc - 1) != 0) record_js_err(je, J);
            else js_pop(J, 1);
        }
    }
    LeaveCriticalSection(&je->lock);
}

void js_eng_dispatch_hook(JsEngine* je, const char* hook_name) {
    if (!je || !je->J || !hook_name) return;
    EnterCriticalSection(&je->lock);
    js_State* J = je->J;
    for (int i = 0; i < MAX_JS_HOOKS; i++) {
        if (je->hooks[i].active && strcmp(je->hooks[i].hook_name, hook_name) == 0 && je->hooks[i].fn_ref) {
            js_getregistry(J, je->hooks[i].fn_ref);
            js_pushundefined(J);
            if (js_pcall(J, 0) != 0) record_js_err(je, J);
            else js_pop(J, 1);
        }
    }
    LeaveCriticalSection(&je->lock);
}

void js_eng_tick(JsEngine* je) {
    if (!je || !je->J) return;
    EnterCriticalSection(&je->lock);
    js_State* J = je->J;
    uint64_t now = GetTickCount64();

    for (int i = 0; i < MAX_JS_TIMERS; i++) {
        JsTimer* t = &je->timers[i];
        if (!t->active || now < t->next_fire_ms || !t->fn_ref) continue;
        const char* ref = t->fn_ref;
        if (t->periodic) t->next_fire_ms = now + (uint64_t)t->interval_ms;
        else { t->active = 0; t->fn_ref = NULL; }
        js_getregistry(J, ref);
        js_pushundefined(J);
        if (!t->periodic) js_unref(J, ref);
        if (js_pcall(J, 0) != 0) record_js_err(je, J);
        else js_pop(J, 1);
    }

    for (int i = 0; i < MAX_JS_OBS; i++) {
        JsObsHandler* o = &je->observers[i];
        if (!o->active || !o->fn_ref) continue;
        char* cur = mpv_get_property_string(je->player, o->prop_name);
        if (!cur) continue;
        if (strcmp(cur, o->last_str) != 0) {
            strncpy(o->last_str, cur, sizeof(o->last_str) - 1);
            o->last_str[sizeof(o->last_str) - 1] = '\0';
            js_getregistry(J, o->fn_ref);
            js_pushundefined(J);
            js_pushstring(J, o->prop_name);
            if (o->fmt == MPV_FORMAT_STRING) js_pushstring(J, cur);
            else if (o->fmt == MPV_FORMAT_DOUBLE) {
                double d = 0;
                if (mpv_get_property(je->player, o->prop_name, MPV_FORMAT_DOUBLE, &d) >= 0) js_pushnumber(J, d); else js_pushundefined(J);
            } else if (o->fmt == MPV_FORMAT_FLAG) {
                int f = 0;
                if (mpv_get_property(je->player, o->prop_name, MPV_FORMAT_FLAG, &f) >= 0) js_pushboolean(J, f); else js_pushundefined(J);
            } else if (o->fmt == MPV_FORMAT_NODE) {
                mpv_node n; memset(&n, 0, sizeof(n));
                if (mpv_get_property(je->player, o->prop_name, MPV_FORMAT_NODE, &n) >= 0) { js_push_mpv_node(J, &n); mpv_free_node_contents(&n); }
                else js_pushundefined(J);
            } else js_pushundefined(J);
            if (js_pcall(J, 2) != 0) record_js_err(je, J);
            else js_pop(J, 1);
        }
        mpv_free(cur);
    }
    LeaveCriticalSection(&je->lock);
}
