/*
 * PurePlayer.dll - Custom Stream Sources:
 *   1. mpv_stream_cb_add_ro (stream_cb.h - 54/54 100% official libmpv export parity!)
 *   2. libarchive 3.8.7 (direct playback from ZIP/RAR/7z/TAR/CBZ without temp files)
 *   3. libbluray 1.4.1 (bd://, bluray://, BDMV folders/ISOs)
 *   4. libdvdnav 7.0.0 + libdvdread 7.0.1 + libdvdcss 1.5.0 (dvd://, VIDEO_TS, DVD ISOs)
 */
#ifndef PUREPLAYER_STREAM_SOURCES_H
#define PUREPLAYER_STREAM_SOURCES_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AVIOContext AVIOContext;
typedef struct StreamRegistry StreamRegistry;
typedef struct CustomStreamHandle CustomStreamHandle;

/* Exact stream_cb.h callback typedefs */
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

/* Per-player protocol registry */
StreamRegistry* stream_reg_create(void);
void            stream_reg_destroy(StreamRegistry* reg);
int             stream_reg_add_ro(StreamRegistry* reg, const char* protocol,
                                  void* user_data, mpv_stream_cb_open_ro_fn open_fn);

/* Attempt to open a custom AVIOContext for:
 *   - Registered mpv_stream_cb_add_ro protocols (<proto>://...)
 *   - archive://<path>[|<entry>] or .zip/.rar/.7z/.tar/.tar.gz/.cbz files
 *   - bd://[title][/path] or bluray://[path] or BDMV directories
 *   - dvd://[title][/path] or VIDEO_TS directories
 *   - cdda://[track][/drive] (Windows IOCTL CD-Audio direct reader)
 * Returns 1 if handled and AVIO created, 0 if normal FFmpeg file/URL should be used, <0 on open error.
 */
int  stream_try_open_avio(StreamRegistry* reg, const char* utf8_uri,
                          CustomStreamHandle** out_handle, AVIOContext** out_avio,
                          char* out_hint_filename, size_t hint_sz);

/* Resolve high-level URI schemes before avformat_open_input:
 *   - smb://[user:pass@]server/share/path -> Windows UNC \\server\share\path
 *   - edl://seg1[,start[,len]];seg2...    -> temporary ffconcat manifest (*out_is_concat=1)
 *   - mf://glob_or_csv                    -> temporary ffconcat image sequence (*out_is_concat=1)
 * Returns 1 if rewritten into out_path, 0 if unchanged, <0 on parse/file error.
 */
int  stream_resolve_uri(const char* utf8_uri, double mf_fps,
                        char* out_path, size_t out_sz,
                        int* out_is_concat, int* out_delete_on_close);

void stream_close_avio(CustomStreamHandle* h);
void stream_cancel_avio(CustomStreamHandle* h);

/* Interactive DVD menu navigation ("up","down","left","right","select","menu","prev") */
int  stream_discnav_cmd(CustomStreamHandle* h, const char* cmd);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_STREAM_SOURCES_H */
