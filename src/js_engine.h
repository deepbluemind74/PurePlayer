/*
 * PurePlayer.dll - Static JavaScript Scripting Engine (MuJS 1.3.9)
 * Implements mpv's JS API: mp.*, mp.msg.*, mp.utils.*, setTimeout/setInterval,
 * events, property observers, hooks, key bindings & script messages.
 */
#ifndef PUREPLAYER_JS_ENGINE_H
#define PUREPLAYER_JS_ENGINE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void* PP_Handle;
typedef struct JsEngine JsEngine;

JsEngine*   js_eng_create(PP_Handle player);
void        js_eng_destroy(JsEngine* je);
int         js_eng_load_file(JsEngine* je, const char* utf8_path);
int         js_eng_eval(JsEngine* je, const char* utf8_code);
const char* js_eng_get_last_error(JsEngine* je);

void        js_eng_set_script_opts(JsEngine* je, const char* opts_csv);
void        js_eng_dispatch_event(JsEngine* je, int event_id, const char* event_name);
void        js_eng_dispatch_script_message(JsEngine* je, int argc, const char** argv);
void        js_eng_dispatch_hook(JsEngine* je, const char* hook_name);
void        js_eng_tick(JsEngine* je);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_JS_ENGINE_H */
