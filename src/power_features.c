/*
 * PurePlayer.dll - Power-User Subsystem:
 *   1. Multi-Client JSON-IPC Named Pipe Server with Live Event Push (--input-ipc-server)
 *   2. watch-later Resume Persistence
 *   3. input.conf Keybinding Engine (Multi-Command ';' Chains & Named Sections)
 *   4. Auto-Profiles ([profile] + profile-cond + profile-restore=copy)
 *   5. Builtin autoload (auto-populates playlist with neighboring media files)
 */

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>

#include "power_features.h"

extern int    mpv_command(void* ctx, const char** args);
extern int    mpv_command_string(void* ctx, const char* cmd);
extern int    mpv_set_property_string(void* ctx, const char* name, const char* val);
extern int    mpv_set_option_string(void* ctx, const char* name, const char* val);
extern char*  mpv_get_property_string(void* ctx, const char* name);
extern void   mpv_free(void* p);
extern double pp_get_position(void* ctx);
extern double pp_get_duration(void* ctx);
extern int    pp_seek(void* ctx, double sec);
extern int    ext_eval_profile_cond(void* player_ctx, const char* lua_expr);
extern void   ext_playlist_replace_silent(void* player_ctx, char** items, int count, int cur_pos);
extern PowerFeatures* ext_get_power(void* player_ctx);

#define MAX_KEYBINDS     160
#define MAX_SECTIONS     16
#define MAX_PROFILES     32
#define MAX_PROFILE_OPTS 32
#define MAX_IPC_CLIENTS  16
#define MAX_IPC_OBS      32

typedef struct KeyBind {
    int  active;
    char section[32]; /* "" = default active */
    char key[48];
    char cmd[256];
} KeyBind;

typedef struct KeySection {
    int  active;
    char name[32];
} KeySection;

typedef struct ProfileOpt {
    char key[64];
    char val[256];
    char saved_orig[256];
    int  has_saved;
} ProfileOpt;

typedef struct ProfileDef {
    int        active;
    char       name[64];
    char       cond[256];
    int        restore_copy;
    int        applied;
    ProfileOpt opts[MAX_PROFILE_OPTS];
    int        opt_count;
} ProfileDef;

typedef struct IpcObs {
    int     active;
    int64_t id;
    char    name[64];
} IpcObs;

typedef struct IpcClient {
    int              active;
    PowerFeatures*   owner;
    HANDLE           pipe;
    HANDLE           thread;
    CRITICAL_SECTION write_lock;
    IpcObs           obs[MAX_IPC_OBS];
} IpcClient;

struct PowerFeatures {
    CRITICAL_SECTION lock;
    void*            player;

    /* 1. Multi-Client JSON-IPC Named Pipe */
    char             ipc_path[256];
    HANDLE           ipc_thread;
    HANDLE           ipc_stop_ev;
    volatile LONG    ipc_quit;
    CRITICAL_SECTION ipc_lock;
    IpcClient        ipc_clients[MAX_IPC_CLIENTS];

    /* 2. watch-later */
    int              save_pos_on_quit;
    int              resume_playback;
    char             watch_later_dir[512];

    /* 3. input.conf keybindings & sections */
    KeyBind          binds[MAX_KEYBINDS];
    KeySection       sections[MAX_SECTIONS];

    /* 4. Auto-Profiles */
    ProfileDef       profiles[MAX_PROFILES];
    int              cur_edit_profile;

    /* 5. Builtin autoload */
    int              autoload_enabled;
};

static uint64_t hash_str64(const char* s) {
    uint64_t h = 14695981039346656037ULL;
    while (s && *s) { h ^= (uint8_t)*s++; h *= 1099511628211ULL; }
    return h;
}

static void json_escape(const char* src, char* dst, size_t dst_sz) {
    size_t o = 0;
    for (size_t i = 0; src && src[i] && o + 2 < dst_sz; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') { if (o + 3 >= dst_sz) break; dst[o++] = '\\'; dst[o++] = (char)c; }
        else if (c == '\n') { if (o + 3 >= dst_sz) break; dst[o++] = '\\'; dst[o++] = 'n'; }
        else if (c == '\r') { if (o + 3 >= dst_sz) break; dst[o++] = '\\'; dst[o++] = 'r'; }
        else if (c == '\t') { if (o + 3 >= dst_sz) break; dst[o++] = '\\'; dst[o++] = 't'; }
        else if (c >= 0x20) dst[o++] = (char)c;
    }
    dst[o] = '\0';
}

static void format_prop_json_value(const char* val, char* out, size_t out_sz) {
    if (!val) { snprintf(out, out_sz, "null"); return; }
    if (strcmp(val, "yes") == 0) { snprintf(out, out_sz, "true"); return; }
    if (strcmp(val, "no") == 0)  { snprintf(out, out_sz, "false"); return; }
    char* ep = NULL;
    double dv = strtod(val, &ep);
    if (ep && ep != val && *ep == '\0' && isfinite(dv)) {
        snprintf(out, out_sz, "%.10g", dv);
        return;
    }
    char esc[1024];
    json_escape(val, esc, sizeof(esc));
    snprintf(out, out_sz, "\"%s\"", esc);
}

static const char* skip_ws(const char* p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char* parse_json_token(const char* p, char* out, size_t out_sz, int* is_str) {
    p = skip_ws(p);
    if (is_str) *is_str = 0;
    if (!p || !*p) return NULL;
    if (*p == '"') {
        if (is_str) *is_str = 1;
        p++;
        size_t o = 0;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) {
                p++;
                char c = *p;
                if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
                if (o + 1 < out_sz) out[o++] = c;
                p++;
            } else {
                if (o + 1 < out_sz) out[o++] = *p;
                p++;
            }
        }
        out[o] = '\0';
        if (*p == '"') p++;
        return p;
    }
    size_t o = 0;
    while (*p && *p != ',' && *p != ']' && *p != '}' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (o + 1 < out_sz) out[o++] = *p;
        p++;
    }
    out[o] = '\0';
    return p;
}

static void ipc_write_line(IpcClient* cl, const char* line) {
    if (!cl || !cl->active || cl->pipe == INVALID_HANDLE_VALUE || !line) return;
    EnterCriticalSection(&cl->write_lock);
    if (cl->active && cl->pipe != INVALID_HANDLE_VALUE) {
        OVERLAPPED wov = {0};
        wov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        DWORD written = 0;
        if (!WriteFile(cl->pipe, line, (DWORD)strlen(line), &written, &wov) &&
            GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(wov.hEvent, 500) == WAIT_OBJECT_0) {
                GetOverlappedResult(cl->pipe, &wov, &written, FALSE);
            } else {
                CancelIoEx(cl->pipe, &wov);
            }
        }
        if (wov.hEvent) CloseHandle(wov.hEvent);
    }
    LeaveCriticalSection(&cl->write_lock);
}

static int handle_ipc_json_for_client(PowerFeatures* pf, IpcClient* cl, const char* req_json, char* resp_buf, int resp_sz) {
    if (!pf || !req_json || !resp_buf || resp_sz < 32) return -1;

    int has_req_id = 0; int64_t req_id = 0;
    const char* rid_p = strstr(req_json, "\"request_id\"");
    if (rid_p) {
        const char* col = strchr(rid_p, ':');
        if (col) { has_req_id = 1; req_id = _strtoi64(skip_ws(col + 1), NULL, 10); }
    }

    const char* cmd_p = strstr(req_json, "\"command\"");
    const char* arr = cmd_p ? strchr(cmd_p, '[') : NULL;
    if (!arr) { snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"invalid command\"}\n"); return 0; }
    arr++;

    char toks[16][256];
    const char* argv[17] = {0};
    int argc = 0;
    const char* p = arr;
    while (*p && argc < 16) {
        p = skip_ws(p);
        if (*p == ']') break;
        int is_str = 0;
        const char* np = parse_json_token(p, toks[argc], sizeof(toks[argc]), &is_str);
        if (!np || np == p) break;
        if (!is_str) {
            if (strcmp(toks[argc], "true") == 0) strcpy(toks[argc], "yes");
            else if (strcmp(toks[argc], "false") == 0) strcpy(toks[argc], "no");
        }
        argv[argc] = toks[argc];
        argc++;
        p = skip_ws(np);
        if (*p == ',') p++;
        else if (*p == ']') break;
    }
    if (argc == 0) { snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"empty command\"}\n"); return 0; }

    char id_part[64] = {0};
    if (has_req_id) snprintf(id_part, sizeof(id_part), ",\"request_id\":%lld", (long long)req_id);

    if (strcmp(argv[0], "observe_property") == 0 && argc >= 3 && cl) {
        int64_t oid = _strtoi64(argv[1], NULL, 10);
        const char* pname = argv[2];
        EnterCriticalSection(&pf->ipc_lock);
        for (int i = 0; i < MAX_IPC_OBS; i++) {
            if (!cl->obs[i].active) {
                cl->obs[i].active = 1;
                cl->obs[i].id = oid;
                strncpy(cl->obs[i].name, pname, 63);
                break;
            }
        }
        LeaveCriticalSection(&pf->ipc_lock);
        snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"success\"%s}\n", id_part);
        /* Also send initial property-change push immediately after reply! */
        return 1;
    }

    if (strcmp(argv[0], "unobserve_property") == 0 && argc >= 2 && cl) {
        int64_t oid = _strtoi64(argv[1], NULL, 10);
        EnterCriticalSection(&pf->ipc_lock);
        for (int i = 0; i < MAX_IPC_OBS; i++) {
            if (cl->obs[i].active && cl->obs[i].id == oid) cl->obs[i].active = 0;
        }
        LeaveCriticalSection(&pf->ipc_lock);
        snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"success\"%s}\n", id_part);
        return 0;
    }

    if ((strcmp(argv[0], "get_property") == 0 || strcmp(argv[0], "get_property_string") == 0) && argc >= 2) {
        char* val = mpv_get_property_string(pf->player, argv[1]);
        if (!val) {
            snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"property unavailable\"%s}\n", id_part);
        } else {
            if (strcmp(argv[0], "get_property") == 0) {
                char jv[1200];
                format_prop_json_value(val, jv, sizeof(jv));
                snprintf(resp_buf, (size_t)resp_sz, "{\"data\":%s%s,\"error\":\"success\"}\n", jv, id_part);
            } else {
                char esc[1024]; json_escape(val, esc, sizeof(esc));
                snprintf(resp_buf, (size_t)resp_sz, "{\"data\":\"%s\"%s,\"error\":\"success\"}\n", esc, id_part);
            }
            mpv_free(val);
        }
        return 0;
    }

    if ((strcmp(argv[0], "set_property") == 0 || strcmp(argv[0], "set_property_string") == 0) && argc >= 3) {
        int rc = mpv_set_property_string(pf->player, argv[1], argv[2]);
        snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"%s\"%s}\n", rc >= 0 ? "success" : "property error", id_part);
        return 0;
    }

    int rc = mpv_command(pf->player, argv);
    snprintf(resp_buf, (size_t)resp_sz, "{\"error\":\"%s\"%s}\n", rc >= 0 ? "success" : "error running command", id_part);
    return 0;
}

int power_handle_ipc_json(PowerFeatures* pf, const char* req_json, char* resp_buf, int resp_sz) {
    return handle_ipc_json_for_client(pf, NULL, req_json, resp_buf, resp_sz);
}

void power_ipc_broadcast_event(PowerFeatures* pf, const char* event_name) {
    if (!pf || !event_name || !pf->ipc_path[0]) return;
    char line[256];
    snprintf(line, sizeof(line), "{\"event\":\"%s\"}\n", event_name);
    EnterCriticalSection(&pf->ipc_lock);
    for (int i = 0; i < MAX_IPC_CLIENTS; i++) {
        if (pf->ipc_clients[i].active) ipc_write_line(&pf->ipc_clients[i], line);
    }
    LeaveCriticalSection(&pf->ipc_lock);
}

void power_ipc_notify_property(PowerFeatures* pf, const char* prop_name) {
    if (!pf || !prop_name || !pf->ipc_path[0]) return;
    int any = 0;
    EnterCriticalSection(&pf->ipc_lock);
    for (int i = 0; i < MAX_IPC_CLIENTS && !any; i++) {
        if (!pf->ipc_clients[i].active) continue;
        for (int j = 0; j < MAX_IPC_OBS; j++) {
            if (pf->ipc_clients[i].obs[j].active && strcmp(pf->ipc_clients[i].obs[j].name, prop_name) == 0) {
                any = 1; break;
            }
        }
    }
    LeaveCriticalSection(&pf->ipc_lock);
    if (!any) return;

    char* val = mpv_get_property_string(pf->player, prop_name);
    char jv[1200];
    format_prop_json_value(val, jv, sizeof(jv));
    if (val) mpv_free(val);

    EnterCriticalSection(&pf->ipc_lock);
    for (int i = 0; i < MAX_IPC_CLIENTS; i++) {
        IpcClient* cl = &pf->ipc_clients[i];
        if (!cl->active) continue;
        for (int j = 0; j < MAX_IPC_OBS; j++) {
            if (cl->obs[j].active && strcmp(cl->obs[j].name, prop_name) == 0) {
                char msg[1500];
                snprintf(msg, sizeof(msg), "{\"event\":\"property-change\",\"id\":%lld,\"name\":\"%s\",\"data\":%s}\n",
                         (long long)cl->obs[j].id, prop_name, jv);
                ipc_write_line(cl, msg);
            }
        }
    }
    LeaveCriticalSection(&pf->ipc_lock);
}

static DWORD WINAPI ipc_client_thread(LPVOID arg) {
    IpcClient* cl = (IpcClient*)arg;
    PowerFeatures* pf = cl->owner;
    char line_buf[4096];
    int line_len = 0;

    while (!pf->ipc_quit && cl->active) {
        char chunk[512];
        OVERLAPPED rov = {0};
        rov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        DWORD got = 0;
        BOOL ok = ReadFile(cl->pipe, chunk, sizeof(chunk), &got, &rov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { pf->ipc_stop_ev, rov.hEvent };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr == WAIT_OBJECT_0 || pf->ipc_quit) {
                    CancelIoEx(cl->pipe, &rov);
                    CloseHandle(rov.hEvent);
                    break;
                }
                ok = GetOverlappedResult(cl->pipe, &rov, &got, FALSE);
            }
        }
        CloseHandle(rov.hEvent);
        if (!ok || got == 0) break;

        for (DWORD i = 0; i < got; i++) {
            if (chunk[i] == '\n') {
                line_buf[line_len] = '\0';
                if (line_len > 0) {
                    char resp[2048];
                    handle_ipc_json_for_client(pf, cl, line_buf, resp, sizeof(resp));
                    ipc_write_line(cl, resp);
                }
                line_len = 0;
            } else if (chunk[i] != '\r' && line_len + 1 < (int)sizeof(line_buf)) {
                line_buf[line_len++] = chunk[i];
            }
        }
    }

    EnterCriticalSection(&pf->ipc_lock);
    HANDLE p = cl->pipe;
    cl->active = 0;
    cl->pipe = INVALID_HANDLE_VALUE;
    memset(cl->obs, 0, sizeof(cl->obs));
    LeaveCriticalSection(&pf->ipc_lock);
    if (p != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(p);
        DisconnectNamedPipe(p);
        CloseHandle(p);
    }
    return 0;
}

static DWORD WINAPI ipc_server_thread(LPVOID arg) {
    PowerFeatures* pf = (PowerFeatures*)arg;
    wchar_t wpipe[300];
    if (!MultiByteToWideChar(CP_UTF8, 0, pf->ipc_path, -1, wpipe, 300)) return 0;

    while (!pf->ipc_quit) {
        HANDLE hPipe = CreateNamedPipeW(
            wpipe,
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            8192, 8192, 0, NULL);
        if (hPipe == INVALID_HANDLE_VALUE) { Sleep(50); continue; }

        OVERLAPPED ov = {0};
        ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        BOOL connected = ConnectNamedPipe(hPipe, &ov);
        if (!connected) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { pf->ipc_stop_ev, ov.hEvent };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr == WAIT_OBJECT_0 || pf->ipc_quit) {
                    CancelIo(hPipe); CloseHandle(ov.hEvent); CloseHandle(hPipe); break;
                }
                DWORD dummy = 0;
                connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE);
            } else if (err == ERROR_PIPE_CONNECTED) connected = TRUE;
        }
        CloseHandle(ov.hEvent);

        if (connected && !pf->ipc_quit) {
            IpcClient* slot = NULL;
            EnterCriticalSection(&pf->ipc_lock);
            for (int i = 0; i < MAX_IPC_CLIENTS; i++) {
                if (!pf->ipc_clients[i].active) {
                    if (pf->ipc_clients[i].thread) { CloseHandle(pf->ipc_clients[i].thread); pf->ipc_clients[i].thread = NULL; }
                    slot = &pf->ipc_clients[i];
                    slot->active = 1;
                    slot->owner = pf;
                    slot->pipe = hPipe;
                    memset(slot->obs, 0, sizeof(slot->obs));
                    break;
                }
            }
            LeaveCriticalSection(&pf->ipc_lock);
            if (slot) {
                slot->thread = CreateThread(NULL, 0, ipc_client_thread, slot, 0, NULL);
                if (!slot->thread) {
                    EnterCriticalSection(&pf->ipc_lock); slot->active = 0; slot->pipe = INVALID_HANDLE_VALUE; LeaveCriticalSection(&pf->ipc_lock);
                    CloseHandle(hPipe);
                }
            } else {
                CloseHandle(hPipe);
            }
        } else {
            CloseHandle(hPipe);
        }
    }
    return 0;
}

static void stop_ipc_server(PowerFeatures* pf) {
    if (!pf) return;
    InterlockedExchange(&pf->ipc_quit, 1);
    if (pf->ipc_stop_ev) SetEvent(pf->ipc_stop_ev);
    if (pf->ipc_thread) {
        WaitForSingleObject(pf->ipc_thread, 2000);
        CloseHandle(pf->ipc_thread);
        pf->ipc_thread = NULL;
    }
    for (int i = 0; i < MAX_IPC_CLIENTS; i++) {
        if (pf->ipc_clients[i].thread) {
            WaitForSingleObject(pf->ipc_clients[i].thread, 1500);
            CloseHandle(pf->ipc_clients[i].thread);
            pf->ipc_clients[i].thread = NULL;
        }
        pf->ipc_clients[i].active = 0;
        pf->ipc_clients[i].pipe = INVALID_HANDLE_VALUE;
    }
    InterlockedExchange(&pf->ipc_quit, 0);
    if (pf->ipc_stop_ev) ResetEvent(pf->ipc_stop_ev);
}

int power_set_ipc_server(PowerFeatures* pf, const char* pipe_path) {
    if (!pf) return -1;
    stop_ipc_server(pf);
    pf->ipc_path[0] = '\0';
    if (!pipe_path || !*pipe_path) return 0;
    if (strncmp(pipe_path, "\\\\.\\pipe\\", 9) == 0) strncpy(pf->ipc_path, pipe_path, sizeof(pf->ipc_path) - 1);
    else snprintf(pf->ipc_path, sizeof(pf->ipc_path), "\\\\.\\pipe\\%s", pipe_path);
    pf->ipc_thread = CreateThread(NULL, 0, ipc_server_thread, pf, 0, NULL);
    return pf->ipc_thread ? 0 : -1;
}
const char* power_get_ipc_server(PowerFeatures* pf) { return pf ? pf->ipc_path : ""; }

/* ============================================================================
 * 2. watch-later Resume Engine
 * ============================================================================ */
static void watch_later_file_path(PowerFeatures* pf, const char* media_path, wchar_t* out_w, size_t out_cap) {
    wchar_t wdir[512];
    if (!MultiByteToWideChar(CP_UTF8, 0, pf->watch_later_dir, -1, wdir, 512)) return;
    CreateDirectoryW(wdir, NULL);
    _snwprintf(out_w, out_cap, L"%ls\\%016llX", wdir, (unsigned long long)hash_str64(media_path));
}

void power_set_save_pos_on_quit(PowerFeatures* pf, int e) { if (pf) pf->save_pos_on_quit = e ? 1 : 0; }
int  power_get_save_pos_on_quit(PowerFeatures* pf) { return pf ? pf->save_pos_on_quit : 0; }
void power_set_resume_playback(PowerFeatures* pf, int e) { if (pf) pf->resume_playback = e ? 1 : 0; }
int  power_get_resume_playback(PowerFeatures* pf) { return pf ? pf->resume_playback : 0; }
void power_set_watch_later_dir(PowerFeatures* pf, const char* d) { if (pf && d) strncpy(pf->watch_later_dir, d, sizeof(pf->watch_later_dir) - 1); }
const char* power_get_watch_later_dir(PowerFeatures* pf) { return pf ? pf->watch_later_dir : ""; }

int power_write_watch_later(PowerFeatures* pf, const char* media_path) {
    if (!pf || !media_path || !*media_path) return -1;
    double pos = pp_get_position(pf->player);
    double dur = pp_get_duration(pf->player);
    if (pos < 0.0) pos = 0.0;
    if (dur > 0.0 && pos > dur) pos = dur;

    wchar_t wf[1024]; watch_later_file_path(pf, media_path, wf, 1024);
    FILE* fp = _wfopen(wf, L"wb");
    if (!fp) return -1;
    fprintf(fp, "# PurePlayer watch-later\nstart=%.6f\n", pos);
    char* vol = mpv_get_property_string(pf->player, "volume");
    char* spd = mpv_get_property_string(pf->player, "speed");
    char* sid = mpv_get_property_string(pf->player, "sid");
    char* aid = mpv_get_property_string(pf->player, "aid");
    if (vol) { fprintf(fp, "volume=%s\n", vol); mpv_free(vol); }
    if (spd) { fprintf(fp, "speed=%s\n", spd);  mpv_free(spd); }
    if (sid) { fprintf(fp, "sid=%s\n", sid);    mpv_free(sid); }
    if (aid) { fprintf(fp, "aid=%s\n", aid);    mpv_free(aid); }
    fclose(fp);
    return 0;
}

int power_delete_watch_later(PowerFeatures* pf, const char* media_path) {
    if (!pf || !media_path || !*media_path) return -1;
    wchar_t wf[1024]; watch_later_file_path(pf, media_path, wf, 1024);
    return DeleteFileW(wf) ? 0 : -1;
}

int power_try_resume_watch_later(PowerFeatures* pf, const char* media_path) {
    if (!pf || !pf->resume_playback || !media_path || !*media_path) return 0;
    wchar_t wf[1024]; watch_later_file_path(pf, media_path, wf, 1024);
    FILE* fp = _wfopen(wf, L"rb");
    if (!fp) return 0;
    double start_pos = -1.0; char line[512];
    while (fgets(line, sizeof(line), fp)) {
        char* p = line; while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') continue;
        size_t n = strlen(p); while (n > 0 && (p[n-1] == '\r' || p[n-1] == '\n')) p[--n] = '\0';
        char* eq = strchr(p, '='); if (!eq) continue;
        *eq = '\0'; const char* val = eq + 1;
        if (strcmp(p, "start") == 0) start_pos = strtod(val, NULL);
        else mpv_set_property_string(pf->player, p, val);
    }
    fclose(fp);
    if (start_pos > 0.05) { pp_seek(pf->player, start_pos); return 1; }
    return 0;
}

/* ============================================================================
 * 3. input.conf Keybinding Engine (Multi-Command ';' Chains & Named Sections)
 * ============================================================================ */
int power_bind_key_section(PowerFeatures* pf, const char* section, const char* key_name, const char* cmd_str) {
    if (!pf || !key_name || !*key_name || !cmd_str) return -1;
    const char* sec = section ? section : "";
    EnterCriticalSection(&pf->lock);
    int slot = -1;
    for (int i = 0; i < MAX_KEYBINDS; i++) {
        if (pf->binds[i].active && _stricmp(pf->binds[i].section, sec) == 0 && _stricmp(pf->binds[i].key, key_name) == 0) {
            slot = i; break;
        }
        if (!pf->binds[i].active && slot < 0) slot = i;
    }
    if (slot >= 0) {
        pf->binds[slot].active = 1;
        strncpy(pf->binds[slot].section, sec, sizeof(pf->binds[slot].section) - 1);
        strncpy(pf->binds[slot].key, key_name, sizeof(pf->binds[slot].key) - 1);
        strncpy(pf->binds[slot].cmd, cmd_str, sizeof(pf->binds[slot].cmd) - 1);
    }
    LeaveCriticalSection(&pf->lock);
    return slot >= 0 ? 0 : -1;
}

int power_bind_key(PowerFeatures* pf, const char* key_name, const char* cmd_str) {
    return power_bind_key_section(pf, "", key_name, cmd_str);
}

int power_enable_section(PowerFeatures* pf, const char* section, int enable) {
    if (!pf || !section || !*section) return -1;
    EnterCriticalSection(&pf->lock);
    int slot = -1;
    for (int i = 0; i < MAX_SECTIONS; i++) {
        if (pf->sections[i].active && _stricmp(pf->sections[i].name, section) == 0) { slot = i; break; }
        if (!pf->sections[i].active && slot < 0) slot = i;
    }
    if (enable && slot >= 0) {
        pf->sections[slot].active = 1;
        strncpy(pf->sections[slot].name, section, sizeof(pf->sections[slot].name) - 1);
    } else if (!enable && slot >= 0 && pf->sections[slot].active) {
        pf->sections[slot].active = 0;
    }
    LeaveCriticalSection(&pf->lock);
    return 0;
}

static int is_section_enabled_locked(PowerFeatures* pf, const char* sec) {
    if (!sec || !*sec) return 1;
    for (int i = 0; i < MAX_SECTIONS; i++) {
        if (pf->sections[i].active && _stricmp(pf->sections[i].name, sec) == 0) return 1;
    }
    return 0;
}

static void install_default_keybinds(PowerFeatures* pf) {
    power_bind_key(pf, "SPACE", "cycle pause");
    power_bind_key(pf, "p",     "cycle pause");
    power_bind_key(pf, "RIGHT", "seek 5 relative");
    power_bind_key(pf, "LEFT",  "seek -5 relative");
    power_bind_key(pf, "UP",    "seek 60 relative");
    power_bind_key(pf, "DOWN",  "seek -60 relative");
    power_bind_key(pf, "m",     "cycle mute");
    power_bind_key(pf, "9",     "add volume -2");
    power_bind_key(pf, "0",     "add volume 2");
    power_bind_key(pf, "[",     "multiply speed 0.9091");
    power_bind_key(pf, "]",     "multiply speed 1.1");
    power_bind_key(pf, ".",     "frame-step");
    power_bind_key(pf, ",",     "frame-back-step");
    power_bind_key(pf, "i",     "script-binding stats/display-stats-toggle");
    power_bind_key(pf, "1",     "script-binding stats/display-page-1");
    power_bind_key(pf, "2",     "script-binding stats/display-page-2");
    power_bind_key(pf, "3",     "script-binding stats/display-page-3");
    power_bind_key(pf, "~",     "script-binding console/enable");
    power_bind_key(pf, "F12",   "script-binding console/enable");
    power_bind_key(pf, "s",     "screenshot");
    power_bind_key(pf, "q",     "quit");
}

int power_load_input_conf(PowerFeatures* pf, const char* utf8_path) {
    if (!pf || !utf8_path || !*utf8_path) return -1;
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wp, 1024)) return -1;
    FILE* fp = _wfopen(wp, L"rb");
    if (!fp) return -1;
    char line[512]; int first = 1;
    while (fgets(line, sizeof(line), fp)) {
        char* p = line;
        if (first && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;
        first = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#') continue;
        size_t n = strlen(p);
        while (n > 0 && (p[n-1] == '\r' || p[n-1] == '\n' || p[n-1] == ' ' || p[n-1] == '\t')) p[--n] = '\0';

        char sec[32] = {0};
        if (p[0] == '{') {
            char* rb = strchr(p, '}');
            if (rb) {
                size_t sl = (size_t)(rb - p - 1);
                if (sl >= sizeof(sec)) sl = sizeof(sec) - 1;
                memcpy(sec, p + 1, sl); sec[sl] = '\0';
                p = rb + 1;
                while (*p == ' ' || *p == '\t') p++;
            }
        }
        char* sp = p;
        while (*sp && *sp != ' ' && *sp != '\t') sp++;
        if (!*sp) continue;
        *sp++ = '\0';
        while (*sp == ' ' || *sp == '\t') sp++;
        if (*sp) power_bind_key_section(pf, sec, p, sp);
    }
    fclose(fp);
    return 0;
}

static int exec_chained_commands(void* player, const char* cmd_chain) {
    char copy[512];
    strncpy(copy, cmd_chain, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    char* p = copy;
    int last_rc = 0;
    while (*p) {
        /* Split on ';' outside quotes */
        int in_q = 0;
        char* semi = NULL;
        for (char* q = p; *q; q++) {
            if (*q == '"') in_q = !in_q;
            else if (*q == ';' && !in_q) { semi = q; break; }
        }
        if (semi) *semi = '\0';
        while (*p == ' ' || *p == '\t') p++;
        if (*p) last_rc = mpv_command_string(player, p);
        if (!semi) break;
        p = semi + 1;
    }
    return last_rc;
}

int power_dispatch_key_name(PowerFeatures* pf, const char* key_name) {
    if (!pf || !key_name || !*key_name) return -1;
    char cmd[256] = {0};
    EnterCriticalSection(&pf->lock);
    /* Prefer enabled named section bindings over default bindings */
    for (int pass = 0; pass < 2 && !cmd[0]; pass++) {
        for (int i = 0; i < MAX_KEYBINDS; i++) {
            if (!pf->binds[i].active) continue;
            int is_named = (pf->binds[i].section[0] != '\0');
            if ((pass == 0 && !is_named) || (pass == 1 && is_named)) continue;
            if (!is_section_enabled_locked(pf, pf->binds[i].section)) continue;
            if (_stricmp(pf->binds[i].key, key_name) == 0) {
                strncpy(cmd, pf->binds[i].cmd, sizeof(cmd) - 1);
                break;
            }
        }
    }
    LeaveCriticalSection(&pf->lock);
    if (!cmd[0]) return -1;
    return exec_chained_commands(pf->player, cmd);
}

int power_dispatch_vk_key(void* player_ctx, UINT vk, int ctrl, int shift, int alt) {
    PowerFeatures* pf = ext_get_power(player_ctx);
    if (!pf) return -1;
    char base[32] = {0};
    if (vk == VK_SPACE) strcpy(base, "SPACE");
    else if (vk == VK_RIGHT) strcpy(base, "RIGHT");
    else if (vk == VK_LEFT) strcpy(base, "LEFT");
    else if (vk == VK_UP) strcpy(base, "UP");
    else if (vk == VK_DOWN) strcpy(base, "DOWN");
    else if (vk == VK_RETURN) strcpy(base, "ENTER");
    else if (vk == VK_ESCAPE) strcpy(base, "ESC");
    else if (vk == VK_OEM_3) strcpy(base, "~");
    else if (vk == VK_OEM_4) strcpy(base, "[");
    else if (vk == VK_OEM_6) strcpy(base, "]");
    else if (vk == VK_OEM_PERIOD) strcpy(base, ".");
    else if (vk == VK_OEM_COMMA) strcpy(base, ",");
    else if (vk >= '0' && vk <= '9') { base[0] = (char)vk; base[1] = '\0'; }
    else if (vk >= 'A' && vk <= 'Z') { base[0] = (char)(shift ? vk : (vk + 32)); base[1] = '\0'; }
    else if (vk >= VK_F1 && vk <= VK_F12) snprintf(base, sizeof(base), "F%u", vk - VK_F1 + 1);
    else return -1;

    char full[48] = {0};
    if (ctrl) strcat(full, "Ctrl+");
    if (alt)  strcat(full, "Alt+");
    strcat(full, base);
    return power_dispatch_key_name(pf, full);
}

/* ============================================================================
 * 4. Auto-Profiles
 * ============================================================================ */
void power_profile_begin(PowerFeatures* pf, const char* name) {
    if (!pf || !name || !*name) return;
    EnterCriticalSection(&pf->lock);
    int slot = -1;
    for (int i = 0; i < MAX_PROFILES; i++) {
        if (pf->profiles[i].active && strcmp(pf->profiles[i].name, name) == 0) { slot = i; break; }
        if (!pf->profiles[i].active && slot < 0) slot = i;
    }
    if (slot >= 0) {
        ProfileDef* pr = &pf->profiles[slot];
        memset(pr, 0, sizeof(*pr));
        pr->active = 1;
        strncpy(pr->name, name, sizeof(pr->name) - 1);
        pf->cur_edit_profile = slot;
    } else pf->cur_edit_profile = -1;
    LeaveCriticalSection(&pf->lock);
}

void power_profile_add_opt(PowerFeatures* pf, const char* key, const char* val) {
    if (!pf || pf->cur_edit_profile < 0 || !key || !val) return;
    EnterCriticalSection(&pf->lock);
    ProfileDef* pr = &pf->profiles[pf->cur_edit_profile];
    if (strcmp(key, "profile-cond") == 0) strncpy(pr->cond, val, sizeof(pr->cond) - 1);
    else if (strcmp(key, "profile-restore") == 0) pr->restore_copy = (strstr(val, "copy") != NULL) ? 1 : 0;
    else if (pr->opt_count < MAX_PROFILE_OPTS) {
        ProfileOpt* o = &pr->opts[pr->opt_count++];
        strncpy(o->key, key, sizeof(o->key) - 1);
        strncpy(o->val, val, sizeof(o->val) - 1);
    }
    LeaveCriticalSection(&pf->lock);
}

int power_apply_profile(PowerFeatures* pf, const char* name) {
    if (!pf || !name || !*name) return -1;
    int idx = -1;
    EnterCriticalSection(&pf->lock);
    for (int i = 0; i < MAX_PROFILES; i++) {
        if (pf->profiles[i].active && strcmp(pf->profiles[i].name, name) == 0) { idx = i; break; }
    }
    LeaveCriticalSection(&pf->lock);
    if (idx < 0) return -1;
    ProfileDef* pr = &pf->profiles[idx];
    for (int j = 0; j < pr->opt_count; j++) {
        ProfileOpt* o = &pr->opts[j];
        if (pr->restore_copy && !pr->applied) {
            char* cur = mpv_get_property_string(pf->player, o->key);
            if (cur) { strncpy(o->saved_orig, cur, sizeof(o->saved_orig) - 1); o->has_saved = 1; mpv_free(cur); }
        }
        mpv_set_option_string(pf->player, o->key, o->val);
    }
    pr->applied = 1;
    return 0;
}

void power_eval_auto_profiles(PowerFeatures* pf) {
    if (!pf) return;
    for (int i = 0; i < MAX_PROFILES; i++) {
        ProfileDef* pr = &pf->profiles[i];
        if (!pr->active || !pr->cond[0]) continue;
        int matched = ext_eval_profile_cond(pf->player, pr->cond);
        if (matched && !pr->applied) power_apply_profile(pf, pr->name);
        else if (!matched && pr->applied && pr->restore_copy) {
            for (int j = 0; j < pr->opt_count; j++)
                if (pr->opts[j].has_saved) mpv_set_option_string(pf->player, pr->opts[j].key, pr->opts[j].saved_orig);
            pr->applied = 0;
        }
    }
}

/* ============================================================================
 * 5. Builtin autoload (auto-populates playlist with neighboring media files)
 * ============================================================================ */
void power_set_autoload(PowerFeatures* pf, int e) { if (pf) pf->autoload_enabled = e ? 1 : 0; }
int  power_get_autoload(PowerFeatures* pf) { return pf ? pf->autoload_enabled : 0; }

static int is_autoload_media_ext(const char* name) {
    static const char* exts[] = {
        ".mp4",".mkv",".webm",".avi",".mov",".m4v",".ts",".m2ts",".flv",".wmv",
        ".mpg",".mpeg",".mp3",".flac",".ogg",".opus",".wav",".m4a",".aac",".ac3",".dts"
    };
    size_t nl = strlen(name);
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        size_t el = strlen(exts[i]);
        if (nl >= el && _stricmp(name + nl - el, exts[i]) == 0) return 1;
    }
    return 0;
}

static int cmp_str_ci(const void* a, const void* b) {
    return _stricmp(*(const char* const*)a, *(const char* const*)b);
}

int power_run_autoload(PowerFeatures* pf, const char* current_media_path) {
    if (!pf || !pf->autoload_enabled || !current_media_path || !*current_media_path) return 0;
    if (strstr(current_media_path, "://")) return 0; /* skip URLs/protocols */

    const char* s1 = strrchr(current_media_path, '\\');
    const char* s2 = strrchr(current_media_path, '/');
    const char* sep = (s2 > s1) ? s2 : s1;
    if (!sep) return 0;

    char dir[768] = {0};
    size_t dlen = (size_t)(sep - current_media_path);
    if (dlen >= sizeof(dir)) dlen = sizeof(dir) - 1;
    memcpy(dir, current_media_path, dlen);
    const char* cur_base = sep + 1;

    char pat[800]; snprintf(pat, sizeof(pat), "%s\\*", dir);
    wchar_t wpat[800];
    if (!MultiByteToWideChar(CP_UTF8, 0, pat, -1, wpat, 800)) return 0;

    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(wpat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return 0;

    int cap = 32, cnt = 0;
    char** names = (char**)malloc((size_t)cap * sizeof(char*));
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        char uname[512];
        WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, uname, sizeof(uname), NULL, NULL);
        if (!is_autoload_media_ext(uname)) continue;
        if (cnt >= cap) {
            if (cap >= 512) break;
            cap *= 2;
            char** nn = (char**)realloc(names, (size_t)cap * sizeof(char*));
            if (!nn) break;
            names = nn;
        }
        names[cnt++] = _strdup(uname);
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);

    if (cnt <= 1) {
        for (int i = 0; i < cnt; i++) free(names[i]);
        free(names);
        return cnt;
    }

    qsort(names, (size_t)cnt, sizeof(char*), cmp_str_ci);
    char** full_paths = (char**)malloc((size_t)cnt * sizeof(char*));
    int cur_pos = 0;
    for (int i = 0; i < cnt; i++) {
        char fp[1024];
        snprintf(fp, sizeof(fp), "%s\\%s", dir, names[i]);
        full_paths[i] = _strdup(fp);
        if (_stricmp(names[i], cur_base) == 0) cur_pos = i;
        free(names[i]);
    }
    free(names);

    ext_playlist_replace_silent(pf->player, full_paths, cnt, cur_pos);
    for (int i = 0; i < cnt; i++) free(full_paths[i]);
    free(full_paths);
    return cnt;
}

/* ============================================================================
 * Lifecycle
 * ============================================================================ */
PowerFeatures* power_create(void* player_ctx) {
    PowerFeatures* pf = (PowerFeatures*)calloc(1, sizeof(PowerFeatures));
    if (!pf) return NULL;
    InitializeCriticalSection(&pf->lock);
    InitializeCriticalSection(&pf->ipc_lock);
    for (int i = 0; i < MAX_IPC_CLIENTS; i++) {
        InitializeCriticalSection(&pf->ipc_clients[i].write_lock);
        pf->ipc_clients[i].pipe = INVALID_HANDLE_VALUE;
    }
    pf->player = player_ctx;
    pf->cur_edit_profile = -1;
    pf->ipc_stop_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    pf->resume_playback = 1;

    wchar_t wtmp[384] = {0}; GetTempPathW(384, wtmp);
    char utmp[480] = {0}; WideCharToMultiByte(CP_UTF8, 0, wtmp, -1, utmp, sizeof(utmp), NULL, NULL);
    snprintf(pf->watch_later_dir, sizeof(pf->watch_later_dir), "%spureplayer_watch_later", utmp);

    install_default_keybinds(pf);
    return pf;
}

void power_destroy(PowerFeatures* pf) {
    if (!pf) return;
    stop_ipc_server(pf);
    if (pf->ipc_stop_ev) CloseHandle(pf->ipc_stop_ev);
    for (int i = 0; i < MAX_IPC_CLIENTS; i++) DeleteCriticalSection(&pf->ipc_clients[i].write_lock);
    DeleteCriticalSection(&pf->ipc_lock);
    DeleteCriticalSection(&pf->lock);
    free(pf);
}
