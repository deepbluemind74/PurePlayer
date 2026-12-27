#ifndef PUREPLAYER_LUA_ENGINE_H
#define PUREPLAYER_LUA_ENGINE_H

#include <stdint.h>

typedef void* PP_Handle;
typedef struct LuaEngine LuaEngine;

LuaEngine*  lua_eng_create(PP_Handle player);
void        lua_eng_destroy(LuaEngine* le);
int         lua_eng_load_file(LuaEngine* le, const char* utf8_path);
int         lua_eng_eval(LuaEngine* le, const char* utf8_code);
const char* lua_eng_get_last_error(LuaEngine* le);

void        lua_eng_set_script_opts(LuaEngine* le, const char* opts_csv);
const char* lua_eng_get_script_opts(LuaEngine* le);
int         lua_eng_eval_profile_cond(LuaEngine* le, const char* expr);

void        lua_eng_dispatch_event(LuaEngine* le, int event_id, const char* event_name);
void        lua_eng_dispatch_script_message(LuaEngine* le, int argc, const char** argv);
void        lua_eng_dispatch_hook(LuaEngine* le, const char* hook_name);
void        lua_eng_tick(LuaEngine* le);

#endif
