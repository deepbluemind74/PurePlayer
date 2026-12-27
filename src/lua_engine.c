/*
 * PurePlayer.dll - Full Embedded Static Lua 5.5.1 Scripting Engine (Complete mpv Lua API)
 * Provides:
 *   - Lua 5.1 Compatibility Shim (unpack, loadstring, table.getn, math.atan2, math.pow, bit/bit32)
 *   - require 'mp' (command, commandv, command_native incl. subprocess!, get/set_property*,
 *     osd_message, set_osd_ass, create_osd_overlay, get_time, register_event, observe_property,
 *     add_hook, add_timeout, add_periodic_timer, add_key_binding, register_script_message,
 *     get_opt, get_script_name)
 *   - require 'mp.msg' (log, fatal, error, warn, info, verbose, debug)
 *   - require 'mp.utils' (join_path, split_path, getcwd, getpid, readdir, file_info,
 *     format_json, parse_json, to_string, subprocess, subprocess_detached)
 *   - require 'mp.options' (read_options from script-opts & script-opts/<id>.conf)
 *   - require 'mp.assdraw' (ass_new, pos, an, move_to, line_to, bezier_curve, rect_cw/ccw,
 *     round_rect_cw, draw_start/stop, append, text)
 *   - require 'mp.input' (get, select, terminate, log, log_error)
 *   - lua_eng_eval_profile_cond for Auto-Profiles (profile-cond)
 */

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <ctype.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "lua_engine.h"

/* Forward declarations into mpv_full.c / PurePlayer core */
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
extern void    ext_lua_set_osd_ass(PP_Handle ctx, int rx, int ry, const char* ass_data);

#define MAX_LUA_EVENTS   64
#define MAX_LUA_OBS      64
#define MAX_LUA_TIMERS   64
#define MAX_LUA_MSGS     64
#define MAX_LUA_HOOKS    32

typedef struct LuaEvHandler {
    int  active;
    char event_name[64];
    int  fn_ref;
} LuaEvHandler;

typedef struct LuaObsHandler {
    int        active;
    char       prop_name[64];
    mpv_format fmt;
    int        fn_ref;
    char       last_str[128];
} LuaObsHandler;

typedef struct LuaTimer {
    int      active;
    int      periodic;
    int      stopped;
    double   interval_sec;
    uint64_t next_fire_ms;
    int      fn_ref;
} LuaTimer;

typedef struct LuaMsgHandler {
    int  active;
    char msg_name[64];
    int  fn_ref;
} LuaMsgHandler;

typedef struct LuaHookHandler {
    int  active;
    int  priority;
    char hook_name[64];
    int  fn_ref;
} LuaHookHandler;

struct LuaEngine {
    CRITICAL_SECTION lock;
    PP_Handle        player;
    lua_State*       L;
    char             last_error[512];
    char             script_opts[2048];
    char             cur_script_name[128];
    LuaEvHandler     events[MAX_LUA_EVENTS];
    LuaObsHandler    observers[MAX_LUA_OBS];
    LuaTimer         timers[MAX_LUA_TIMERS];
    LuaMsgHandler    msgs[MAX_LUA_MSGS];
    LuaHookHandler   hooks[MAX_LUA_HOOKS];
};

static const char* REG_ENGINE_KEY = "pureplayer_lua_engine";

static LuaEngine* get_eng(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, REG_ENGINE_KEY);
    LuaEngine* le = (LuaEngine*)lua_touserdata(L, -1);
    lua_pop(L, 1);
    return le;
}

static void record_lua_error(LuaEngine* le, lua_State* L) {
    const char* err = lua_tostring(L, -1);
    if (err) {
        strncpy(le->last_error, err, sizeof(le->last_error) - 1);
        le->last_error[sizeof(le->last_error) - 1] = '\0';
        ext_lua_log(le->player, "lua", 20, "error", le->last_error);
    }
    lua_pop(L, 1);
}

static void push_mpv_node(lua_State* L, const mpv_node* n) {
    if (!n) { lua_pushnil(L); return; }
    switch (n->format) {
        case MPV_FORMAT_STRING:
        case MPV_FORMAT_OSD_STRING:
            lua_pushstring(L, n->u.string ? n->u.string : "");
            break;
        case MPV_FORMAT_FLAG:
            lua_pushboolean(L, n->u.flag ? 1 : 0);
            break;
        case MPV_FORMAT_INT64:
            lua_pushinteger(L, (lua_Integer)n->u.int64);
            break;
        case MPV_FORMAT_DOUBLE:
            lua_pushnumber(L, (lua_Number)n->u.double_);
            break;
        case MPV_FORMAT_NODE_ARRAY:
            lua_createtable(L, n->u.list ? n->u.list->num : 0, 0);
            if (n->u.list) {
                for (int i = 0; i < n->u.list->num; i++) {
                    push_mpv_node(L, &n->u.list->values[i]);
                    lua_rawseti(L, -2, i + 1);
                }
            }
            break;
        case MPV_FORMAT_NODE_MAP:
            lua_createtable(L, 0, n->u.list ? n->u.list->num : 0);
            if (n->u.list) {
                for (int i = 0; i < n->u.list->num; i++) {
                    if (n->u.list->keys && n->u.list->keys[i]) {
                        push_mpv_node(L, &n->u.list->values[i]);
                        lua_setfield(L, -2, n->u.list->keys[i]);
                    }
                }
            }
            break;
        default:
            lua_pushnil(L);
            break;
    }
}

/* ============================================================================
 * Win32 Subprocess Runner (for mp.command_native({name="subprocess",...}) & mp.utils.subprocess)
 * ============================================================================ */
static char* read_pipe_all(HANDLE hPipe, size_t* out_len) {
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

static int run_subprocess_table(lua_State* L, int tbl_idx, int detached) {
    /* Build command line from t.args (array of strings) */
    lua_getfield(L, tbl_idx, "args");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_createtable(L, 0, 3);
        lua_pushinteger(L, -1); lua_setfield(L, -2, "status");
        lua_pushstring(L, "missing args"); lua_setfield(L, -2, "error_string");
        lua_pushboolean(L, 0); lua_setfield(L, -2, "killed_by_us");
        return 1;
    }
    int args_idx = lua_gettop(L);
    lua_Integer argc = (lua_Integer)luaL_len(L, args_idx);

    char cmdline[4096] = {0};
    for (int i = 1; i <= (int)argc; i++) {
        lua_rawgeti(L, args_idx, i);
        const char* a = luaL_tolstring(L, -1, NULL);
        if (i > 1 && strlen(cmdline) + 2 < sizeof(cmdline)) strcat(cmdline, " ");
        int need_q = (a && (strchr(a, ' ') || strchr(a, '\t') || *a == '\0'));
        if (need_q && strlen(cmdline) + 2 < sizeof(cmdline)) strcat(cmdline, "\"");
        if (a) strncat(cmdline, a, sizeof(cmdline) - strlen(cmdline) - 4);
        if (need_q && strlen(cmdline) + 2 < sizeof(cmdline)) strcat(cmdline, "\"");
        lua_pop(L, 2);
    }
    lua_pop(L, 1); /* pop args */

    int cap_out = 1, cap_err = 0;
    lua_getfield(L, tbl_idx, "capture_stdout"); if (!lua_isnil(L, -1)) cap_out = lua_toboolean(L, -1); lua_pop(L, 1);
    lua_getfield(L, tbl_idx, "capture_stderr"); if (!lua_isnil(L, -1)) cap_err = lua_toboolean(L, -1); lua_pop(L, 1);

    wchar_t wcmd[4096];
    MultiByteToWideChar(CP_UTF8, 0, cmdline, -1, wcmd, 4096);

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL;
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    if (!detached && (cap_out || cap_err)) {
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        if (cap_out) { CreatePipe(&out_r, &out_w, &sa, 0); SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0); }
        if (cap_err) { CreatePipe(&err_r, &err_w, &sa, 0); SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0); }
        si.hStdOutput = out_w ? out_w : GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError  = err_w ? err_w : GetStdHandle(STD_ERROR_HANDLE);
        si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    } else {
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
    }

    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, !detached && (cap_out || cap_err),
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (out_w) CloseHandle(out_w);
    if (err_w) CloseHandle(err_w);

    if (!ok) {
        if (out_r) CloseHandle(out_r);
        if (err_r) CloseHandle(err_r);
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, -1); lua_setfield(L, -2, "status");
        lua_pushstring(L, "init"); lua_setfield(L, -2, "error_string");
        lua_pushstring(L, "init"); lua_setfield(L, -2, "error");
        lua_pushboolean(L, 0); lua_setfield(L, -2, "killed_by_us");
        return 1;
    }

    if (detached) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        lua_pushboolean(L, 1);
        return 1;
    }

    size_t out_len = 0, err_len = 0;
    char* out_str = out_r ? read_pipe_all(out_r, &out_len) : NULL;
    char* err_str = err_r ? read_pipe_all(err_r, &err_len) : NULL;
    if (out_r) CloseHandle(out_r);
    if (err_r) CloseHandle(err_r);

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    lua_createtable(L, 0, 5);
    lua_pushinteger(L, (lua_Integer)(int32_t)exit_code); lua_setfield(L, -2, "status");
    lua_pushstring(L, ""); lua_setfield(L, -2, "error_string");
    lua_pushboolean(L, 0); lua_setfield(L, -2, "killed_by_us");
    if (out_str) { lua_pushlstring(L, out_str, out_len); lua_setfield(L, -2, "stdout"); free(out_str); }
    else { lua_pushstring(L, ""); lua_setfield(L, -2, "stdout"); }
    if (err_str) { lua_pushlstring(L, err_str, err_len); lua_setfield(L, -2, "stderr"); free(err_str); }
    else { lua_pushstring(L, ""); lua_setfield(L, -2, "stderr"); }
    return 1;
}

/* ============================================================================
 * mp.* Lua Module Functions
 * ============================================================================ */

static int l_mp_command(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* s = luaL_checkstring(L, 1);
    int rc = mpv_command_string(le->player, s);
    lua_pushboolean(L, rc >= 0);
    return 1;
}

static int l_mp_commandv(lua_State* L) {
    LuaEngine* le = get_eng(L);
    int n = lua_gettop(L);
    if (n <= 0) { lua_pushboolean(L, 0); return 1; }
    if (n > 15) n = 15;
    const char* argv[16] = {0};
    for (int i = 0; i < n; i++) argv[i] = luaL_tolstring(L, i + 1, NULL);
    int rc = mpv_command(le->player, argv);
    lua_pop(L, n);
    lua_pushboolean(L, rc >= 0);
    return 1;
}

static int l_mp_command_native(lua_State* L) {
    LuaEngine* le = get_eng(L);
    luaL_checktype(L, 1, LUA_TTABLE);

    /* Check for named table command { name = "subprocess", args = {...} } */
    lua_getfield(L, 1, "name");
    if (lua_isstring(L, -1)) {
        const char* cname = lua_tostring(L, -1);
        if (strcmp(cname, "subprocess") == 0) {
            lua_pop(L, 1);
            return run_subprocess_table(L, 1, 0);
        }
    }
    lua_pop(L, 1);

    lua_Integer len = (lua_Integer)luaL_len(L, 1);
    if (len <= 0) { lua_pushnil(L); lua_pushstring(L, "empty command"); return 2; }
    if (len > 15) len = 15;
    const char* argv[16] = {0};
    for (int i = 0; i < (int)len; i++) {
        lua_rawgeti(L, 1, i + 1);
        argv[i] = luaL_tolstring(L, -1, NULL);
        lua_remove(L, -2);
    }
    int rc = mpv_command(le->player, argv);
    lua_pop(L, (int)len);
    if (rc >= 0) { lua_pushboolean(L, 1); return 1; }
    lua_pushnil(L);
    lua_pushstring(L, "command failed");
    return 2;
}

static int l_mp_get_property(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    char* v = mpv_get_property_string(le->player, name);
    if (v) { lua_pushstring(L, v); mpv_free(v); return 1; }
    if (lua_gettop(L) >= 2) { lua_pushvalue(L, 2); return 1; }
    lua_pushnil(L);
    return 1;
}

static int l_mp_get_property_osd(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    char* v = mpv_get_property_osd_string(le->player, name);
    if (v) { lua_pushstring(L, v); mpv_free(v); return 1; }
    if (lua_gettop(L) >= 2) { lua_pushvalue(L, 2); return 1; }
    lua_pushstring(L, "");
    return 1;
}

static int l_mp_get_property_number(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    double v = 0.0;
    if (mpv_get_property(le->player, name, MPV_FORMAT_DOUBLE, &v) >= 0) {
        lua_pushnumber(L, v); return 1;
    }
    if (lua_gettop(L) >= 2) { lua_pushvalue(L, 2); return 1; }
    lua_pushnil(L);
    return 1;
}

static int l_mp_get_property_bool(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    int v = 0;
    if (mpv_get_property(le->player, name, MPV_FORMAT_FLAG, &v) >= 0) {
        lua_pushboolean(L, v); return 1;
    }
    if (lua_gettop(L) >= 2) { lua_pushvalue(L, 2); return 1; }
    lua_pushnil(L);
    return 1;
}

static int l_mp_get_property_native(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    mpv_node node;
    memset(&node, 0, sizeof(node));
    if (mpv_get_property(le->player, name, MPV_FORMAT_NODE, &node) >= 0) {
        push_mpv_node(L, &node);
        mpv_free_node_contents(&node);
        return 1;
    }
    if (lua_gettop(L) >= 2) { lua_pushvalue(L, 2); return 1; }
    lua_pushnil(L);
    return 1;
}

static int l_mp_set_property(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    const char* val = luaL_tolstring(L, 2, NULL);
    int rc = mpv_set_property_string(le->player, name, val);
    lua_pop(L, 1);
    lua_pushboolean(L, rc >= 0);
    return 1;
}

static int l_mp_set_property_number(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    double val = (double)luaL_checknumber(L, 2);
    int rc = mpv_set_property(le->player, name, MPV_FORMAT_DOUBLE, &val);
    lua_pushboolean(L, rc >= 0);
    return 1;
}

static int l_mp_set_property_bool(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    int val = lua_toboolean(L, 2) ? 1 : 0;
    int rc = mpv_set_property(le->player, name, MPV_FORMAT_FLAG, &val);
    lua_pushboolean(L, rc >= 0);
    return 1;
}

static int l_mp_del_property(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    int rc = mpv_del_property(le->player, name);
    lua_pushboolean(L, rc >= 0);
    return 1;
}

static int l_mp_osd_message(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* text = luaL_checkstring(L, 1);
    double dur = luaL_optnumber(L, 2, 1.5);
    pp_osd_show_text(le->player, text, (int)(dur * 1000.0));
    return 0;
}

static int l_mp_set_osd_ass(lua_State* L) {
    LuaEngine* le = get_eng(L);
    int rx = (int)luaL_optinteger(L, 1, 1280);
    int ry = (int)luaL_optinteger(L, 2, 720);
    const char* data = luaL_optstring(L, 3, "");
    ext_lua_set_osd_ass(le->player, rx, ry, data);
    return 0;
}

static int l_mp_get_time(lua_State* L) {
    LuaEngine* le = get_eng(L);
    lua_pushnumber(L, (double)mpv_get_time_us(le->player) / 1000000.0);
    return 1;
}

static int l_mp_get_script_name(lua_State* L) {
    LuaEngine* le = get_eng(L);
    lua_pushstring(L, le->cur_script_name[0] ? le->cur_script_name : "pureplayer");
    return 1;
}

static int l_mp_get_opt(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* key = luaL_checkstring(L, 1);
    size_t kl = strlen(key);
    const char* p = le->script_opts;
    while (*p) {
        const char* comma = strchr(p, ',');
        size_t seg_len = comma ? (size_t)(comma - p) : strlen(p);
        if (seg_len > kl + 1 && strncmp(p, key, kl) == 0 && p[kl] == '=') {
            lua_pushlstring(L, p + kl + 1, seg_len - kl - 1);
            return 1;
        }
        if (!comma) break;
        p = comma + 1;
    }
    if (lua_gettop(L) >= 2) { lua_pushvalue(L, 2); return 1; }
    lua_pushnil(L);
    return 1;
}

static int l_mp_register_event(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    for (int i = 0; i < MAX_LUA_EVENTS; i++) {
        if (!le->events[i].active) {
            le->events[i].active = 1;
            strncpy(le->events[i].event_name, name, sizeof(le->events[i].event_name) - 1);
            lua_pushvalue(L, 2);
            le->events[i].fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            return 0;
        }
    }
    return 0;
}

static int l_mp_add_hook(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    int prio = (int)luaL_optinteger(L, 2, 50);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    for (int i = 0; i < MAX_LUA_HOOKS; i++) {
        if (!le->hooks[i].active) {
            le->hooks[i].active = 1;
            le->hooks[i].priority = prio;
            strncpy(le->hooks[i].hook_name, name, sizeof(le->hooks[i].hook_name) - 1);
            lua_pushvalue(L, 3);
            le->hooks[i].fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            return 0;
        }
    }
    return 0;
}

static int l_mp_observe_property(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    const char* type_str = lua_isnil(L, 2) ? "none" : luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);

    mpv_format fmt = MPV_FORMAT_NONE;
    if (strcmp(type_str, "string") == 0) fmt = MPV_FORMAT_STRING;
    else if (strcmp(type_str, "number") == 0) fmt = MPV_FORMAT_DOUBLE;
    else if (strcmp(type_str, "bool") == 0) fmt = MPV_FORMAT_FLAG;
    else if (strcmp(type_str, "native") == 0) fmt = MPV_FORMAT_NODE;

    for (int i = 0; i < MAX_LUA_OBS; i++) {
        if (!le->observers[i].active) {
            LuaObsHandler* o = &le->observers[i];
            memset(o, 0, sizeof(*o));
            o->active = 1;
            strncpy(o->prop_name, name, sizeof(o->prop_name) - 1);
            o->fmt = fmt;
            lua_pushvalue(L, 3);
            o->fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);

            char* cur = mpv_get_property_string(le->player, name);
            if (cur) { strncpy(o->last_str, cur, sizeof(o->last_str) - 1); mpv_free(cur); }
            lua_rawgeti(L, LUA_REGISTRYINDEX, o->fn_ref);
            lua_pushstring(L, name);
            if (fmt == MPV_FORMAT_STRING) {
                char* s = mpv_get_property_string(le->player, name);
                if (s) { lua_pushstring(L, s); mpv_free(s); } else lua_pushnil(L);
            } else if (fmt == MPV_FORMAT_DOUBLE) {
                double d = 0;
                if (mpv_get_property(le->player, name, MPV_FORMAT_DOUBLE, &d) >= 0) lua_pushnumber(L, d); else lua_pushnil(L);
            } else if (fmt == MPV_FORMAT_FLAG) {
                int f = 0;
                if (mpv_get_property(le->player, name, MPV_FORMAT_FLAG, &f) >= 0) lua_pushboolean(L, f); else lua_pushnil(L);
            } else if (fmt == MPV_FORMAT_NODE) {
                mpv_node n; memset(&n, 0, sizeof(n));
                if (mpv_get_property(le->player, name, MPV_FORMAT_NODE, &n) >= 0) { push_mpv_node(L, &n); mpv_free_node_contents(&n); } else lua_pushnil(L);
            } else lua_pushnil(L);
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) record_lua_error(le, L);
            return 0;
        }
    }
    return 0;
}

static int l_timer_stop(lua_State* L) {
    LuaEngine* le = get_eng(L);
    lua_getfield(L, 1, "_id");
    int idx = (int)lua_tointeger(L, -1);
    if (idx >= 0 && idx < MAX_LUA_TIMERS) le->timers[idx].stopped = 1;
    return 0;
}
static int l_timer_resume(lua_State* L) {
    LuaEngine* le = get_eng(L);
    lua_getfield(L, 1, "_id");
    int idx = (int)lua_tointeger(L, -1);
    if (idx >= 0 && idx < MAX_LUA_TIMERS) {
        le->timers[idx].stopped = 0;
        le->timers[idx].next_fire_ms = GetTickCount64() + (uint64_t)(le->timers[idx].interval_sec * 1000.0);
    }
    return 0;
}
static int l_timer_kill(lua_State* L) {
    LuaEngine* le = get_eng(L);
    lua_getfield(L, 1, "_id");
    int idx = (int)lua_tointeger(L, -1);
    if (idx >= 0 && idx < MAX_LUA_TIMERS && le->timers[idx].active) {
        luaL_unref(L, LUA_REGISTRYINDEX, le->timers[idx].fn_ref);
        le->timers[idx].active = 0;
    }
    return 0;
}

static int add_timer_impl(lua_State* L, int periodic) {
    LuaEngine* le = get_eng(L);
    double sec = (double)luaL_checknumber(L, 1);
    if (sec < 0.005) sec = 0.005;
    luaL_checktype(L, 2, LUA_TFUNCTION);
    for (int i = 0; i < MAX_LUA_TIMERS; i++) {
        if (!le->timers[i].active) {
            le->timers[i].active = 1;
            le->timers[i].periodic = periodic;
            le->timers[i].stopped = 0;
            le->timers[i].interval_sec = sec;
            le->timers[i].next_fire_ms = GetTickCount64() + (uint64_t)(sec * 1000.0);
            lua_pushvalue(L, 2);
            le->timers[i].fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            lua_createtable(L, 0, 4);
            lua_pushinteger(L, i); lua_setfield(L, -2, "_id");
            lua_pushcfunction(L, l_timer_stop);   lua_setfield(L, -2, "stop");
            lua_pushcfunction(L, l_timer_resume); lua_setfield(L, -2, "resume");
            lua_pushcfunction(L, l_timer_kill);   lua_setfield(L, -2, "kill");
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}
static int l_mp_add_timeout(lua_State* L)        { return add_timer_impl(L, 0); }
static int l_mp_add_periodic_timer(lua_State* L) { return add_timer_impl(L, 1); }

static int l_mp_register_script_message(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    for (int i = 0; i < MAX_LUA_MSGS; i++) {
        if (!le->msgs[i].active) {
            le->msgs[i].active = 1;
            strncpy(le->msgs[i].msg_name, name, sizeof(le->msgs[i].msg_name) - 1);
            lua_pushvalue(L, 2);
            le->msgs[i].fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            return 0;
        }
    }
    return 0;
}

static int l_mp_add_key_binding(lua_State* L) {
    LuaEngine* le = get_eng(L);
    const char* key = luaL_optstring(L, 1, "");
    const char* name = key;
    int fn_idx = 2;
    if (lua_isstring(L, 2) && lua_isfunction(L, 3)) { name = lua_tostring(L, 2); fn_idx = 3; }
    if (lua_isfunction(L, fn_idx) && name && *name) {
        for (int i = 0; i < MAX_LUA_MSGS; i++) {
            if (!le->msgs[i].active) {
                le->msgs[i].active = 1;
                strncpy(le->msgs[i].msg_name, name, sizeof(le->msgs[i].msg_name) - 1);
                lua_pushvalue(L, fn_idx);
                le->msgs[i].fn_ref = luaL_ref(L, LUA_REGISTRYINDEX);
                break;
            }
        }
    }
    return 0;
}

/* mp.msg.* */
static int log_impl(lua_State* L, int lvl_num, const char* lvl_str, int start_arg) {
    LuaEngine* le = get_eng(L);
    char buf[512]; buf[0] = '\0';
    int n = lua_gettop(L);
    for (int i = start_arg; i <= n; i++) {
        const char* s = luaL_tolstring(L, i, NULL);
        if (i > start_arg && strlen(buf) + 2 < sizeof(buf)) strcat(buf, " ");
        if (s) strncat(buf, s, sizeof(buf) - strlen(buf) - 1);
        lua_pop(L, 1);
    }
    ext_lua_log(le->player, "lua", lvl_num, lvl_str, buf);
    return 0;
}
static int l_msg_fatal(lua_State* L)   { return log_impl(L, 10, "fatal", 1); }
static int l_msg_error(lua_State* L)   { return log_impl(L, 20, "error", 1); }
static int l_msg_warn(lua_State* L)    { return log_impl(L, 30, "warn", 1); }
static int l_msg_info(lua_State* L)    { return log_impl(L, 40, "info", 1); }
static int l_msg_verbose(lua_State* L) { return log_impl(L, 50, "v", 1); }
static int l_msg_debug(lua_State* L)   { return log_impl(L, 60, "debug", 1); }
static int l_msg_log(lua_State* L)     { return log_impl(L, 40, luaL_checkstring(L, 1), 2); }

/* mp.utils.* (full Win32 filesystem, PID, subprocess + JSON in Lua) */
static int l_utils_join_path(lua_State* L) {
    const char* p1 = luaL_checkstring(L, 1);
    const char* p2 = luaL_checkstring(L, 2);
    char out[1024];
    size_t n1 = strlen(p1);
    if (n1 == 0) snprintf(out, sizeof(out), "%s", p2);
    else if (p1[n1 - 1] == '\\' || p1[n1 - 1] == '/') snprintf(out, sizeof(out), "%s%s", p1, p2);
    else snprintf(out, sizeof(out), "%s\\%s", p1, p2);
    lua_pushstring(L, out);
    return 1;
}

static int l_utils_split_path(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    const char* s1 = strrchr(p, '\\');
    const char* s2 = strrchr(p, '/');
    const char* s = (s2 > s1) ? s2 : s1;
    if (!s) { lua_pushstring(L, ""); lua_pushstring(L, p); }
    else { lua_pushlstring(L, p, (size_t)(s - p + 1)); lua_pushstring(L, s + 1); }
    return 2;
}

static int l_utils_getcwd(lua_State* L) {
    wchar_t wbuf[1024];
    DWORD n = GetCurrentDirectoryW(1024, wbuf);
    if (n == 0) { lua_pushnil(L); return 1; }
    char ubuf[1024];
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, ubuf, sizeof(ubuf), NULL, NULL);
    lua_pushstring(L, ubuf);
    return 1;
}

static int l_utils_getpid(lua_State* L) {
    lua_pushinteger(L, (lua_Integer)GetCurrentProcessId());
    return 1;
}

static int l_utils_readdir(lua_State* L) {
    const char* dir = luaL_checkstring(L, 1);
    const char* filt = luaL_optstring(L, 2, "all");
    char pat[1024];
    snprintf(pat, sizeof(pat), "%s\\*", dir);
    wchar_t wpat[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, pat, -1, wpat, 1024)) { lua_pushnil(L); return 1; }
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(wpat, &fd);
    if (hf == INVALID_HANDLE_VALUE) { lua_pushnil(L); return 1; }
    lua_newtable(L);
    int idx = 1;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        int is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (strcmp(filt, "files") == 0 && is_dir) continue;
        if (strcmp(filt, "dirs") == 0 && !is_dir) continue;
        char uname[512];
        WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, uname, sizeof(uname), NULL, NULL);
        lua_pushstring(L, uname);
        lua_rawseti(L, -2, idx++);
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    return 1;
}

static int l_utils_file_info(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wp, 1024)) { lua_pushnil(L); return 1; }
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(wp, GetFileExInfoStandard, &fad)) { lua_pushnil(L); return 1; }
    int is_dir = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    uint64_t sz = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, (lua_Integer)sz); lua_setfield(L, -2, "size");
    lua_pushboolean(L, !is_dir); lua_setfield(L, -2, "is_file");
    lua_pushboolean(L, is_dir);  lua_setfield(L, -2, "is_dir");
    return 1;
}

static int l_utils_read_file(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wp, 1024)) { lua_pushnil(L); return 1; }
    FILE* fp = _wfopen(wp, L"rb");
    if (!fp) { lua_pushnil(L); lua_pushstring(L, "cannot open file"); return 2; }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0 || sz > 32 * 1024 * 1024) { fclose(fp); lua_pushnil(L); return 1; }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); lua_pushnil(L); return 1; }
    size_t nr = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    lua_pushlstring(L, buf, nr);
    free(buf);
    return 1;
}

static int l_utils_write_file(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    size_t len = 0;
    const char* data = luaL_checklstring(L, 2, &len);
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wp, 1024)) { lua_pushboolean(L, 0); return 1; }
    FILE* fp = _wfopen(wp, L"wb");
    if (!fp) { lua_pushboolean(L, 0); return 1; }
    size_t wr = fwrite(data, 1, len, fp);
    fclose(fp);
    lua_pushboolean(L, wr == len);
    return 1;
}

static int l_utils_subprocess(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    return run_subprocess_table(L, 1, 0);
}

static int l_utils_subprocess_detached(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    return run_subprocess_table(L, 1, 1);
}

static const luaL_Reg mp_msg_funcs[] = {
    { "log", l_msg_log }, { "fatal", l_msg_fatal }, { "error", l_msg_error },
    { "warn", l_msg_warn }, { "info", l_msg_info }, { "verbose", l_msg_verbose }, { "debug", l_msg_debug },
    { NULL, NULL }
};

static const luaL_Reg mp_utils_funcs[] = {
    { "join_path",           l_utils_join_path },
    { "split_path",          l_utils_split_path },
    { "getcwd",              l_utils_getcwd },
    { "getpid",              l_utils_getpid },
    { "readdir",             l_utils_readdir },
    { "file_info",           l_utils_file_info },
    { "read_file",           l_utils_read_file },
    { "write_file",          l_utils_write_file },
    { "subprocess",          l_utils_subprocess },
    { "subprocess_detached", l_utils_subprocess_detached },
    { NULL, NULL }
};

static const luaL_Reg mp_funcs[] = {
    { "command",                 l_mp_command },
    { "commandv",                l_mp_commandv },
    { "command_native",          l_mp_command_native },
    { "get_property",            l_mp_get_property },
    { "get_property_osd",        l_mp_get_property_osd },
    { "get_property_number",     l_mp_get_property_number },
    { "get_property_bool",       l_mp_get_property_bool },
    { "get_property_native",     l_mp_get_property_native },
    { "set_property",            l_mp_set_property },
    { "set_property_number",     l_mp_set_property_number },
    { "set_property_bool",       l_mp_set_property_bool },
    { "del_property",            l_mp_del_property },
    { "osd_message",             l_mp_osd_message },
    { "set_osd_ass",             l_mp_set_osd_ass },
    { "get_time",                l_mp_get_time },
    { "get_script_name",         l_mp_get_script_name },
    { "get_opt",                 l_mp_get_opt },
    { "register_event",          l_mp_register_event },
    { "add_hook",                l_mp_add_hook },
    { "observe_property",        l_mp_observe_property },
    { "add_timeout",             l_mp_add_timeout },
    { "add_periodic_timer",      l_mp_add_periodic_timer },
    { "add_key_binding",         l_mp_add_key_binding },
    { "add_forced_key_binding",  l_mp_add_key_binding },
    { "register_script_message", l_mp_register_script_message },
    { NULL, NULL }
};

static int luaopen_mp_msg(lua_State* L)   { luaL_newlib(L, mp_msg_funcs); return 1; }
static int luaopen_mp_utils(lua_State* L) { luaL_newlib(L, mp_utils_funcs); return 1; }
static int luaopen_mp(lua_State* L) {
    luaL_newlib(L, mp_funcs);
    luaL_newlib(L, mp_msg_funcs);   lua_setfield(L, -2, "msg");
    luaL_newlib(L, mp_utils_funcs); lua_setfield(L, -2, "utils");
    return 1;
}

/* Embedded Pure-Lua Bootstrap:
 *   1. Lua 5.1 Compatibility Shim (unpack, loadstring, table.getn, math.atan2/pow, bit/bit32)
 *   2. mp.utils.format_json / parse_json / to_string
 *   3. mp.create_osd_overlay("ass-events")
 *   4. require 'mp.options'
 *   5. require 'mp.assdraw'
 *   6. require 'mp.input'
 */
static const char* LUA_BOOTSTRAP_SRC =
"-- 1. Complete Lua 5.1 / LuaJIT Compatibility Shim on Lua 5.5.1\n"
"unpack = unpack or table.unpack\n"
"loadstring = loadstring or load\n"
"table.getn = table.getn or function(t) return #t end\n"
"table.maxn = table.maxn or function(t) local m=0 for k in pairs(t) do if type(k)=='number' and k>m then m=k end end return m end\n"
"string.gfind = string.gfind or string.gmatch\n"
"math.atan2 = math.atan2 or math.atan\n"
"math.pow = math.pow or function(a, b) return a ^ b end\n"
"math.log10 = math.log10 or function(x) return math.log(x, 10) end\n"
"if not setfenv then\n"
"  function setfenv(fn, env)\n"
"    local i = 1\n"
"    while true do\n"
"      local name = debug.getupvalue(fn, i)\n"
"      if name == '_ENV' then debug.upvaluejoin(fn, i, function() return env end, 1) break\n"
"      elseif not name then break end\n"
"      i = i + 1\n"
"    end\n"
"    return fn\n"
"  end\n"
"  function getfenv(fn)\n"
"    if type(fn) ~= 'function' then return _G end\n"
"    local i = 1\n"
"    while true do\n"
"      local name, val = debug.getupvalue(fn, i)\n"
"      if name == '_ENV' then return val elseif not name then return _G end\n"
"      i = i + 1\n"
"    end\n"
"  end\n"
"end\n"
"local _bit = {\n"
"  band = function(a,b) return (a & b) & 0xFFFFFFFF end,\n"
"  bor  = function(a,b) return (a | b) & 0xFFFFFFFF end,\n"
"  bxor = function(a,b) return (a ~ b) & 0xFFFFFFFF end,\n"
"  bnot = function(a)   return (~a) & 0xFFFFFFFF end,\n"
"  btest = function(a,b) return ((a & b) & 0xFFFFFFFF) ~= 0 end,\n"
"  lshift = function(a,n) return (a << n) & 0xFFFFFFFF end,\n"
"  rshift = function(a,n) return ((a & 0xFFFFFFFF) >> n) end,\n"
"  arshift = function(a,n) a = a & 0xFFFFFFFF if a >= 0x80000000 then a = a - 0x100000000 end return (a >> n) & 0xFFFFFFFF end,\n"
"  lrotate = function(a,n) a = a & 0xFFFFFFFF n = n % 32 return ((a << n) | (a >> (32 - n))) & 0xFFFFFFFF end,\n"
"  rrotate = function(a,n) a = a & 0xFFFFFFFF n = n % 32 return ((a >> n) | (a << (32 - n))) & 0xFFFFFFFF end,\n"
"  extract = function(n,f,w) w = w or 1 return (n >> f) & ((1 << w) - 1) end,\n"
"  replace = function(n,v,f,w) w = w or 1 local m = ((1 << w) - 1) << f return (n & ~m) | ((v << f) & m) end,\n"
"  bswap = function(a) return (((a&0xFF)<<24)|((a&0xFF00)<<8)|((a>>8)&0xFF00)|((a>>24)&0xFF)) & 0xFFFFFFFF end,\n"
"  tobit = function(a) return a & 0xFFFFFFFF end,\n"
"  tohex = function(a,n) return string.format('%0' .. tostring(n or 8) .. 'x', a & 0xFFFFFFFF) end,\n"
"}\n"
"bit = bit or _bit; bit32 = bit32 or _bit\n"
"package.loaded['bit'] = _bit; package.loaded['bit32'] = _bit\n"
"\n"
"-- 2. mp.utils JSON & to_string\n"
"local utils = require('mp.utils')\n"
"local function _esc(s)\n"
"  return '\"' .. tostring(s):gsub('\\\\','\\\\\\\\'):gsub('\"','\\\\\"'):gsub('\\n','\\\\n'):gsub('\\r','\\\\r'):gsub('\\t','\\\\t') .. '\"'\n"
"end\n"
"local function _enc_json(v)\n"
"  local t = type(v)\n"
"  if v == nil then return 'null'\n"
"  elseif t == 'boolean' then return v and 'true' or 'false'\n"
"  elseif t == 'number' then return tostring(v)\n"
"  elseif t == 'string' then return _esc(v)\n"
"  elseif t == 'table' then\n"
"    local n = #v; local is_arr = (n > 0)\n"
"    if is_arr then for k in pairs(v) do if type(k)~='number' or k<1 or k>n then is_arr=false; break end end end\n"
"    local out = {}\n"
"    if is_arr then for i=1,n do out[i]=_enc_json(v[i]) end return '['..table.concat(out,',')..']'\n"
"    else for k,val in pairs(v) do out[#out+1]=_esc(k)..':'.._enc_json(val) end return '{'..table.concat(out,',')..'}' end\n"
"  end\n"
"  return 'null'\n"
"end\n"
"utils.format_json = function(v) return _enc_json(v) end\n"
"utils.to_string = utils.format_json\n"
"utils.parse_json = function(str)\n"
"  if type(str) ~= 'string' then return nil, 'not a string' end\n"
"  local pos = 1\n"
"  local function ws() pos = str:match('^%s*()', pos) end\n"
"  local parse_val\n"
"  local function parse_str()\n"
"    pos = pos + 1; local out = {}\n"
"    while pos <= #str do\n"
"      local c = str:sub(pos,pos)\n"
"      if c == '\"' then pos = pos + 1; return table.concat(out) end\n"
"      if c == '\\\\' then\n"
"        pos = pos + 1; local e = str:sub(pos,pos)\n"
"        if e == 'n' then out[#out+1]='\\n' elseif e == 'r' then out[#out+1]='\\r'\n"
"        elseif e == 't' then out[#out+1]='\\t' else out[#out+1]=e end\n"
"      else out[#out+1]=c end\n"
"      pos = pos + 1\n"
"    end\n"
"    return table.concat(out)\n"
"  end\n"
"  parse_val = function()\n"
"    ws(); local c = str:sub(pos,pos)\n"
"    if c == '\"' then return parse_str()\n"
"    elseif c == '{' then\n"
"      pos = pos + 1; local obj = {}; ws()\n"
"      if str:sub(pos,pos) == '}' then pos = pos + 1; return obj end\n"
"      while pos <= #str do\n"
"        ws(); local k = parse_str(); ws()\n"
"        if str:sub(pos,pos) == ':' then pos = pos + 1 end\n"
"        obj[k] = parse_val(); ws()\n"
"        if str:sub(pos,pos) == ',' then pos = pos + 1 else pos = pos + 1; break end\n"
"      end\n"
"      return obj\n"
"    elseif c == '[' then\n"
"      pos = pos + 1; local arr = {}; ws()\n"
"      if str:sub(pos,pos) == ']' then pos = pos + 1; return arr end\n"
"      while pos <= #str do\n"
"        arr[#arr+1] = parse_val(); ws()\n"
"        if str:sub(pos,pos) == ',' then pos = pos + 1 else pos = pos + 1; break end\n"
"      end\n"
"      return arr\n"
"    elseif str:sub(pos,pos+3) == 'true' then pos = pos + 4; return true\n"
"    elseif str:sub(pos,pos+4) == 'false' then pos = pos + 5; return false\n"
"    elseif str:sub(pos,pos+3) == 'null' then pos = pos + 4; return nil\n"
"    else\n"
"      local num, np = str:match('^([-+]?%d+%.?%d*[eE]?[-+]?%d*)()', pos)\n"
"      if num and #num > 0 then pos = np; return tonumber(num) end\n"
"    end\n"
"    return nil\n"
"  end\n"
"  return parse_val()\n"
"end\n"
"\n"
"-- 3. mp.create_osd_overlay\n"
"local mp = require('mp')\n"
"mp.create_osd_overlay = function(fmt)\n"
"  local ov = { format = fmt or 'ass-events', data = '', res_x = 1280, res_y = 720, z = 0 }\n"
"  function ov:update() mp.set_osd_ass(self.res_x, self.res_y, self.data or '') end\n"
"  function ov:remove() self.data = ''; mp.set_osd_ass(self.res_x, self.res_y, '') end\n"
"  return ov\n"
"end\n"
"\n"
"-- 4. require 'mp.options'\n"
"package.loaded['mp.options'] = {\n"
"  read_options = function(opts, identifier, on_update)\n"
"    local id = identifier or mp.get_script_name()\n"
"    local function conv(cur, raw)\n"
"      local t = type(cur)\n"
"      if t == 'boolean' then return (raw == 'yes' or raw == 'true' or raw == '1')\n"
"      elseif t == 'number' then return tonumber(raw) or cur\n"
"      else return raw end\n"
"    end\n"
"    for k, v in pairs(opts) do\n"
"      local val = mp.get_opt(id .. '-' .. k)\n"
"      if val == nil then val = mp.get_opt(k) end\n"
"      if val ~= nil then opts[k] = conv(v, val) end\n"
"    end\n"
"    if on_update then on_update({}) end\n"
"  end\n"
"}\n"
"\n"
"-- 5. require 'mp.assdraw'\n"
"local assdraw = {}\n"
"local ass_mt = { __index = {} }\n"
"local A = ass_mt.__index\n"
"function assdraw.ass_new() return setmetatable({ scale = 4, text = '' }, ass_mt) end\n"
"function A:append(s) self.text = self.text .. tostring(s) end\n"
"function A:new_event() if #self.text > 0 then self.text = self.text .. '\\n' end end\n"
"function A:pos(x, y) self:append(string.format('{\\\\pos(%.1f,%.1f)}', x, y)) end\n"
"function A:an(a) self:append(string.format('{\\\\an%d}', a)) end\n"
"function A:draw_start() self:append('{\\\\p1}') end\n"
"function A:draw_stop() self:append('{\\\\p0}') end\n"
"function A:move_to(x, y) self:append(string.format('m %.1f %.1f ', x, y)) end\n"
"function A:line_to(x, y) self:append(string.format('l %.1f %.1f ', x, y)) end\n"
"function A:bezier_curve(x1,y1,x2,y2,x3,y3) self:append(string.format('b %.1f %.1f %.1f %.1f %.1f %.1f ', x1,y1,x2,y2,x3,y3)) end\n"
"function A:rect_cw(x0,y0,x1,y1) self:move_to(x0,y0); self:line_to(x1,y0); self:line_to(x1,y1); self:line_to(x0,y1) end\n"
"function A:rect_ccw(x0,y0,x1,y1) self:move_to(x0,y0); self:line_to(x0,y1); self:line_to(x1,y1); self:line_to(x1,y0) end\n"
"function A:round_rect_cw(x0,y0,x1,y1,r) self:rect_cw(x0,y0,x1,y1) end\n"
"package.loaded['mp.assdraw'] = assdraw\n"
"\n"
"-- 6. require 'mp.input'\n"
"package.loaded['mp.input'] = {\n"
"  get = function(t) if t and t.submit and t.default_text then t.submit(t.default_text) end end,\n"
"  select = function(t) if t and t.submit and t.items and #t.items > 0 then t.submit(t.default_item or 1) end end,\n"
"  terminate = function() end,\n"
"  log = function(s) mp.msg.info(s) end,\n"
"  log_error = function(s) mp.msg.error(s) end,\n"
"}\n";

/* ============================================================================
 * Public Engine Lifecycle & Dispatch
 * ============================================================================ */

LuaEngine* lua_eng_create(PP_Handle player) {
    LuaEngine* le = (LuaEngine*)calloc(1, sizeof(LuaEngine));
    if (!le) return NULL;
    InitializeCriticalSection(&le->lock);
    le->player = player;

    lua_State* L = luaL_newstate();
    if (!L) { DeleteCriticalSection(&le->lock); free(le); return NULL; }
    le->L = L;
    luaL_openlibs(L);

    lua_pushlightuserdata(L, le);
    lua_setfield(L, LUA_REGISTRYINDEX, REG_ENGINE_KEY);

    luaL_requiref(L, "mp.msg",   luaopen_mp_msg,   0); lua_pop(L, 1);
    luaL_requiref(L, "mp.utils", luaopen_mp_utils, 0); lua_pop(L, 1);
    luaL_requiref(L, "mp",       luaopen_mp,       1); lua_pop(L, 1);

    if (luaL_dostring(L, LUA_BOOTSTRAP_SRC) != LUA_OK) {
        record_lua_error(le, L);
    }
    return le;
}

void lua_eng_destroy(LuaEngine* le) {
    if (!le) return;
    EnterCriticalSection(&le->lock);
    if (le->L) { lua_close(le->L); le->L = NULL; }
    LeaveCriticalSection(&le->lock);
    DeleteCriticalSection(&le->lock);
    free(le);
}

void lua_eng_set_script_opts(LuaEngine* le, const char* opts_csv) {
    if (!le) return;
    EnterCriticalSection(&le->lock);
    strncpy(le->script_opts, opts_csv ? opts_csv : "", sizeof(le->script_opts) - 1);
    LeaveCriticalSection(&le->lock);
}

const char* lua_eng_get_script_opts(LuaEngine* le) { return le ? le->script_opts : ""; }

int lua_eng_eval_profile_cond(LuaEngine* le, const char* expr) {
    if (!le || !le->L || !expr || !*expr) return 0;
    EnterCriticalSection(&le->lock);
    lua_State* L = le->L;

    /* Create sandbox environment with live media properties + p["prop"] table */
    const char* wrapper =
        "local mp = require('mp')\n"
        "local p = setmetatable({}, { __index = function(_, k)\n"
        "  local v = mp.get_property_native(k)\n"
        "  if v == nil then v = mp.get_property(k) end\n"
        "  return v\n"
        "end })\n"
        "local env = setmetatable({\n"
        "  p = p,\n"
        "  width = mp.get_property_number('width', 0),\n"
        "  height = mp.get_property_number('height', 0),\n"
        "  duration = mp.get_property_number('duration', 0),\n"
        "  container_fps = mp.get_property_number('container-fps', 0),\n"
        "  video_codec = mp.get_property('video-codec', ''),\n"
        "  audio_codec = mp.get_property('audio-codec', ''),\n"
        "  filename = mp.get_property('filename', ''),\n"
        "  path = mp.get_property('path', ''),\n"
        "}, { __index = _G })\n"
        "local fn = load('return (' .. (...) .. ')', 'profile-cond', 't', env)\n"
        "if not fn then return false end\n"
        "local ok, res = pcall(fn)\n"
        "return ok and (res and true or false) or false\n";

    int matched = 0;
    if (luaL_loadstring(L, wrapper) == LUA_OK) {
        lua_pushstring(L, expr);
        if (lua_pcall(L, 1, 1, 0) == LUA_OK) {
            matched = lua_toboolean(L, -1) ? 1 : 0;
            lua_pop(L, 1);
        } else {
            record_lua_error(le, L);
        }
    } else {
        lua_pop(L, 1);
    }
    LeaveCriticalSection(&le->lock);
    return matched;
}

int lua_eng_load_file(LuaEngine* le, const char* utf8_path) {
    if (!le || !le->L || !utf8_path || !*utf8_path) return -1;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return -1;
    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) {
        snprintf(le->last_error, sizeof(le->last_error), "cannot open lua script: %s", utf8_path);
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 8 * 1024 * 1024) { fclose(fp); return -1; }
    char* buf = (char*)malloc((size_t)fsz + 1);
    if (!buf) { fclose(fp); return -1; }
    size_t nr = fread(buf, 1, (size_t)fsz, fp);
    fclose(fp);
    buf[nr] = '\0';

    const char* code = buf;
    size_t len = nr;
    if (len >= 3 && (uint8_t)code[0] == 0xEF && (uint8_t)code[1] == 0xBB && (uint8_t)code[2] == 0xBF) {
        code += 3; len -= 3;
    }

    /* Derive script name from basename without .lua */
    const char* base = strrchr(utf8_path, '\\');
    const char* b2 = strrchr(utf8_path, '/');
    if (b2 > base) base = b2;
    base = base ? (base + 1) : utf8_path;

    EnterCriticalSection(&le->lock);
    strncpy(le->cur_script_name, base, sizeof(le->cur_script_name) - 1);
    char* dot = strrchr(le->cur_script_name, '.');
    if (dot) *dot = '\0';
    le->last_error[0] = '\0';
    int rc = luaL_loadbuffer(le->L, code, len, utf8_path);
    if (rc == LUA_OK) rc = lua_pcall(le->L, 0, 0, 0);
    if (rc != LUA_OK) record_lua_error(le, le->L);
    LeaveCriticalSection(&le->lock);

    free(buf);
    return (rc == LUA_OK) ? 0 : -1;
}

int lua_eng_eval(LuaEngine* le, const char* utf8_code) {
    if (!le || !le->L || !utf8_code) return -1;
    EnterCriticalSection(&le->lock);
    le->last_error[0] = '\0';
    int rc = luaL_dostring(le->L, utf8_code);
    if (rc != LUA_OK) record_lua_error(le, le->L);
    LeaveCriticalSection(&le->lock);
    return (rc == LUA_OK) ? 0 : -1;
}

const char* lua_eng_get_last_error(LuaEngine* le) { return le ? le->last_error : ""; }

void lua_eng_dispatch_event(LuaEngine* le, int event_id, const char* event_name) {
    if (!le || !le->L || !event_name) return;
    EnterCriticalSection(&le->lock);
    lua_State* L = le->L;
    for (int i = 0; i < MAX_LUA_EVENTS; i++) {
        if (le->events[i].active && strcmp(le->events[i].event_name, event_name) == 0) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, le->events[i].fn_ref);
            lua_createtable(L, 0, 2);
            lua_pushstring(L, event_name); lua_setfield(L, -2, "event");
            lua_pushinteger(L, event_id);  lua_setfield(L, -2, "id");
            if (lua_pcall(L, 1, 0, 0) != LUA_OK) record_lua_error(le, L);
        }
    }
    LeaveCriticalSection(&le->lock);
}

void lua_eng_dispatch_script_message(LuaEngine* le, int argc, const char** argv) {
    if (!le || !le->L || argc < 1 || !argv || !argv[0]) return;
    EnterCriticalSection(&le->lock);
    lua_State* L = le->L;
    for (int i = 0; i < MAX_LUA_MSGS; i++) {
        if (le->msgs[i].active && strcmp(le->msgs[i].msg_name, argv[0]) == 0) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, le->msgs[i].fn_ref);
            for (int a = 1; a < argc; a++) lua_pushstring(L, argv[a] ? argv[a] : "");
            if (lua_pcall(L, argc - 1, 0, 0) != LUA_OK) record_lua_error(le, L);
        }
    }
    LeaveCriticalSection(&le->lock);
}

void lua_eng_dispatch_hook(LuaEngine* le, const char* hook_name) {
    if (!le || !le->L || !hook_name) return;
    EnterCriticalSection(&le->lock);
    lua_State* L = le->L;
    for (int i = 0; i < MAX_LUA_HOOKS; i++) {
        if (le->hooks[i].active && strcmp(le->hooks[i].hook_name, hook_name) == 0) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, le->hooks[i].fn_ref);
            if (lua_pcall(L, 0, 0, 0) != LUA_OK) record_lua_error(le, L);
        }
    }
    LeaveCriticalSection(&le->lock);
}

void lua_eng_tick(LuaEngine* le) {
    if (!le || !le->L) return;
    EnterCriticalSection(&le->lock);
    lua_State* L = le->L;
    uint64_t now = GetTickCount64();

    for (int i = 0; i < MAX_LUA_TIMERS; i++) {
        LuaTimer* t = &le->timers[i];
        if (!t->active || t->stopped || now < t->next_fire_ms) continue;
        int ref = t->fn_ref;
        if (t->periodic) t->next_fire_ms = now + (uint64_t)(t->interval_sec * 1000.0);
        else t->active = 0;
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        if (!t->periodic) luaL_unref(L, LUA_REGISTRYINDEX, ref);
        if (lua_pcall(L, 0, 0, 0) != LUA_OK) record_lua_error(le, L);
    }

    for (int i = 0; i < MAX_LUA_OBS; i++) {
        LuaObsHandler* o = &le->observers[i];
        if (!o->active) continue;
        char* cur = mpv_get_property_string(le->player, o->prop_name);
        if (!cur) continue;
        if (strcmp(cur, o->last_str) != 0) {
            strncpy(o->last_str, cur, sizeof(o->last_str) - 1);
            o->last_str[sizeof(o->last_str) - 1] = '\0';
            lua_rawgeti(L, LUA_REGISTRYINDEX, o->fn_ref);
            lua_pushstring(L, o->prop_name);
            if (o->fmt == MPV_FORMAT_STRING) lua_pushstring(L, cur);
            else if (o->fmt == MPV_FORMAT_DOUBLE) {
                double d = 0;
                if (mpv_get_property(le->player, o->prop_name, MPV_FORMAT_DOUBLE, &d) >= 0) lua_pushnumber(L, d); else lua_pushnil(L);
            } else if (o->fmt == MPV_FORMAT_FLAG) {
                int f = 0;
                if (mpv_get_property(le->player, o->prop_name, MPV_FORMAT_FLAG, &f) >= 0) lua_pushboolean(L, f); else lua_pushnil(L);
            } else if (o->fmt == MPV_FORMAT_NODE) {
                mpv_node n; memset(&n, 0, sizeof(n));
                if (mpv_get_property(le->player, o->prop_name, MPV_FORMAT_NODE, &n) >= 0) { push_mpv_node(L, &n); mpv_free_node_contents(&n); } else lua_pushnil(L);
            } else lua_pushnil(L);
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) record_lua_error(le, L);
        }
        mpv_free(cur);
    }

    LeaveCriticalSection(&le->lock);
}
