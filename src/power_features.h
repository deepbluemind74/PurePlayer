/*
 * PurePlayer.dll - Power-User Subsystem:
 *   1. Multi-Client JSON-IPC Named Pipe Server with Live Event Push (--input-ipc-server)
 *   2. watch-later Resume Persistence (save-position-on-quit, resume-playback)
 *   3. input.conf Keybinding Engine (Multi-Command ';' Chains + Named Sections)
 *   4. Auto-Profiles ([profile] + profile-cond + profile-restore=copy)
 *   5. Builtin autoload (auto-loads neighboring media files into playlist)
 */
#ifndef PUREPLAYER_POWER_FEATURES_H
#define PUREPLAYER_POWER_FEATURES_H

#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PowerFeatures PowerFeatures;

PowerFeatures* power_create(void* player_ctx);
void           power_destroy(PowerFeatures* pf);

/* 1. Multi-Client JSON-IPC Named Pipe with Live Event Push */
int         power_set_ipc_server(PowerFeatures* pf, const char* pipe_path);
const char* power_get_ipc_server(PowerFeatures* pf);
int         power_handle_ipc_json(PowerFeatures* pf, const char* req_json, char* resp_buf, int resp_sz);
void        power_ipc_broadcast_event(PowerFeatures* pf, const char* event_name);
void        power_ipc_notify_property(PowerFeatures* pf, const char* prop_name);

/* 2. watch-later */
void        power_set_save_pos_on_quit(PowerFeatures* pf, int enable);
int         power_get_save_pos_on_quit(PowerFeatures* pf);
void        power_set_resume_playback(PowerFeatures* pf, int enable);
int         power_get_resume_playback(PowerFeatures* pf);
void        power_set_watch_later_dir(PowerFeatures* pf, const char* utf8_dir);
const char* power_get_watch_later_dir(PowerFeatures* pf);
int         power_write_watch_later(PowerFeatures* pf, const char* media_path);
int         power_delete_watch_later(PowerFeatures* pf, const char* media_path);
int         power_try_resume_watch_later(PowerFeatures* pf, const char* media_path);

/* 3. input.conf Keybindings (Multi-command ';' chains & named sections) */
int         power_load_input_conf(PowerFeatures* pf, const char* utf8_path);
int         power_bind_key(PowerFeatures* pf, const char* key_name, const char* cmd_str);
int         power_bind_key_section(PowerFeatures* pf, const char* section, const char* key_name, const char* cmd_str);
int         power_enable_section(PowerFeatures* pf, const char* section, int enable);
int         power_dispatch_key_name(PowerFeatures* pf, const char* key_name);
int         power_dispatch_vk_key(void* player_ctx, UINT vk, int ctrl, int shift, int alt);

/* 4. Auto-Profiles */
void        power_profile_begin(PowerFeatures* pf, const char* name);
void        power_profile_add_opt(PowerFeatures* pf, const char* key, const char* val);
int         power_apply_profile(PowerFeatures* pf, const char* name);
void        power_eval_auto_profiles(PowerFeatures* pf);

/* 5. Builtin autoload */
void        power_set_autoload(PowerFeatures* pf, int enable);
int         power_get_autoload(PowerFeatures* pf);
int         power_run_autoload(PowerFeatures* pf, const char* current_media_path);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_POWER_FEATURES_H */
