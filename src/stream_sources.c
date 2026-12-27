/*
 * PurePlayer.dll - Custom Stream Sources:
 *   1. mpv_stream_cb_add_ro (stream_cb.h - 54/54 100% official libmpv export parity!)
 *   2. libarchive 3.8.7 (ZIP/RAR/7z/TAR/CBZ direct in-memory/streaming playback)
 *   3. libbluray 1.4.1 (bd://, bluray://, BDMV folders)
 *   4. libdvdnav 7.0.0 + libdvdread 7.0.1 + libdvdcss 1.5.0 (dvd://, VIDEO_TS, DVD ISOs)
 */

#include <windows.h>
#include <winioctl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* Win32 CD-ROM IOCTL definitions (zero extra SDK headers needed!) */
#ifndef IOCTL_CDROM_READ_TOC
#define IOCTL_CDROM_READ_TOC   0x00024000
#endif
#ifndef IOCTL_CDROM_RAW_READ
#define IOCTL_CDROM_RAW_READ   0x0002403E
#endif

typedef struct PP_TRACK_DATA {
    uint8_t Reserved;
    uint8_t ControlAdr;
    uint8_t TrackNumber;
    uint8_t Reserved1;
    uint8_t Address[4];
} PP_TRACK_DATA;

typedef struct PP_CDROM_TOC {
    uint8_t       Length[2];
    uint8_t       FirstTrack;
    uint8_t       LastTrack;
    PP_TRACK_DATA TrackData[100];
} PP_CDROM_TOC;

typedef struct PP_RAW_READ_INFO {
    LARGE_INTEGER DiskOffset;
    DWORD         SectorCount;
    DWORD         TrackMode; /* 2 = CDDA */
} PP_RAW_READ_INFO;

#include <libavformat/avformat.h>
#include <libavformat/avio.h>
#include <libavutil/mem.h>

#include <archive.h>
#include <archive_entry.h>
#include <libbluray/bluray.h>
#include <dvdnav/dvdnav.h>

#include "stream_sources.h"

#define MAX_STREAM_PROTOS 16
#define AVIO_BUF_SZ       65536

typedef struct ProtoEntry {
    int                      active;
    char                     proto[64];
    void*                    user_data;
    mpv_stream_cb_open_ro_fn open_fn;
} ProtoEntry;

struct StreamRegistry {
    CRITICAL_SECTION lock;
    ProtoEntry       protos[MAX_STREAM_PROTOS];
};

typedef enum StreamKind {
    STREAM_KIND_CB = 1,
    STREAM_KIND_ARCHIVE = 2,
    STREAM_KIND_BLURAY = 3,
    STREAM_KIND_DVD = 4,
    STREAM_KIND_CDDA = 5
} StreamKind;

struct CustomStreamHandle {
    StreamKind   kind;
    AVIOContext* avio;

    /* 1. mpv_stream_cb */
    mpv_stream_cb_info cb;
    int                cb_seekable;
    int64_t            cb_pos;

    /* 2. libarchive in-memory entry buffer (supports full random seek in FFmpeg!) */
    uint8_t*           arc_buf;
    int64_t            arc_size;
    int64_t            arc_pos;

    /* 3. libbluray */
    BLURAY*            bd;
    int64_t            bd_size;

    /* 4. libdvdnav */
    dvdnav_t*          dvd;
    uint8_t            dvd_block[2048];
    int                dvd_block_len;
    int                dvd_block_pos;
    int                dvd_eof;

    /* 5. Windows IOCTL CD-Audio (cdda://) virtual seekable RIFF/WAV stream */
    HANDLE             cdda_dev;
    uint32_t           cdda_start_lba;
    uint32_t           cdda_num_sectors;
    int64_t            cdda_total_bytes; /* 44-byte WAV header + num_sectors * 2352 */
    int64_t            cdda_pos;
    uint8_t            cdda_wav_hdr[44];
};

StreamRegistry* stream_reg_create(void) {
    StreamRegistry* r = (StreamRegistry*)calloc(1, sizeof(StreamRegistry));
    if (r) InitializeCriticalSection(&r->lock);
    return r;
}

void stream_reg_destroy(StreamRegistry* reg) {
    if (!reg) return;
    DeleteCriticalSection(&reg->lock);
    free(reg);
}

int stream_reg_add_ro(StreamRegistry* reg, const char* protocol,
                      void* user_data, mpv_stream_cb_open_ro_fn open_fn)
{
    if (!reg || !protocol || !*protocol || !open_fn) return -4; /* MPV_ERROR_INVALID_PARAMETER */
    EnterCriticalSection(&reg->lock);
    for (int i = 0; i < MAX_STREAM_PROTOS; i++) {
        if (reg->protos[i].active && _stricmp(reg->protos[i].proto, protocol) == 0) {
            LeaveCriticalSection(&reg->lock);
            return -4; /* duplicate protocol per stream_cb.h spec */
        }
    }
    for (int i = 0; i < MAX_STREAM_PROTOS; i++) {
        if (!reg->protos[i].active) {
            reg->protos[i].active = 1;
            strncpy(reg->protos[i].proto, protocol, sizeof(reg->protos[i].proto) - 1);
            reg->protos[i].user_data = user_data;
            reg->protos[i].open_fn = open_fn;
            LeaveCriticalSection(&reg->lock);
            return 0;
        }
    }
    LeaveCriticalSection(&reg->lock);
    return -2; /* MPV_ERROR_NOMEM */
}

/* ============================================================================
 * 1. mpv_stream_cb AVIO Callbacks
 * ============================================================================ */
static int cb_avio_read(void* opaque, uint8_t* buf, int buf_size) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h || !h->cb.read_fn) return AVERROR_EOF;
    int64_t r = h->cb.read_fn(h->cb.cookie, (char*)buf, (uint64_t)buf_size);
    if (r < 0) return AVERROR(EIO);
    if (r == 0) return AVERROR_EOF;
    h->cb_pos += r;
    return (int)r;
}

static int64_t cb_avio_seek(void* opaque, int64_t offset, int whence) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h) return AVERROR(EINVAL);
    if (whence == AVSEEK_SIZE) {
        if (h->cb.size_fn) {
            int64_t sz = h->cb.size_fn(h->cb.cookie);
            return sz >= 0 ? sz : AVERROR(ENOSYS);
        }
        return AVERROR(ENOSYS);
    }
    if (!h->cb.seek_fn || !h->cb_seekable) return AVERROR(ENOSYS);
    int64_t target = offset;
    if (whence == SEEK_CUR) target = h->cb_pos + offset;
    else if (whence == SEEK_END) {
        if (!h->cb.size_fn) return AVERROR(ENOSYS);
        int64_t sz = h->cb.size_fn(h->cb.cookie);
        if (sz < 0) return AVERROR(ENOSYS);
        target = sz + offset;
    }
    int64_t nr = h->cb.seek_fn(h->cb.cookie, target);
    if (nr < 0) return AVERROR(EIO);
    h->cb_pos = nr;
    return nr;
}

/* ============================================================================
 * 2. libarchive 3.8.7 In-Memory Stream AVIO Callbacks
 * ============================================================================ */
static int arc_avio_read(void* opaque, uint8_t* buf, int buf_size) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h || !h->arc_buf || h->arc_pos >= h->arc_size) return AVERROR_EOF;
    int64_t rem = h->arc_size - h->arc_pos;
    int n = (int)(rem < buf_size ? rem : buf_size);
    memcpy(buf, h->arc_buf + h->arc_pos, (size_t)n);
    h->arc_pos += n;
    return n;
}

static int64_t arc_avio_seek(void* opaque, int64_t offset, int whence) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h) return AVERROR(EINVAL);
    if (whence == AVSEEK_SIZE) return h->arc_size;
    int64_t target = offset;
    if (whence == SEEK_CUR) target = h->arc_pos + offset;
    else if (whence == SEEK_END) target = h->arc_size + offset;
    if (target < 0) target = 0;
    if (target > h->arc_size) target = h->arc_size;
    h->arc_pos = target;
    return target;
}

static int has_ext_ci(const char* path, const char* ext) {
    size_t pl = strlen(path), el = strlen(ext);
    return (pl >= el && _stricmp(path + pl - el, ext) == 0);
}

static int is_archive_filename(const char* path) {
    return has_ext_ci(path, ".zip") || has_ext_ci(path, ".rar") ||
           has_ext_ci(path, ".7z")  || has_ext_ci(path, ".tar") ||
           has_ext_ci(path, ".tar.gz") || has_ext_ci(path, ".tgz") ||
           has_ext_ci(path, ".cbz");
}

static int is_playable_media_entry(const char* name) {
    static const char* exts[] = {
        ".mp4",".mkv",".webm",".avi",".mov",".m4v",".ts",".m2ts",".flv",".wmv",
        ".mpg",".mpeg",".mp3",".flac",".ogg",".opus",".wav",".m4a",".aac",".ac3",".dts",".wv"
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        if (has_ext_ci(name, exts[i])) return 1;
    }
    return 0;
}

static int open_archive_stream(const char* spec, CustomStreamHandle** out_h, char* hint, size_t hint_sz) {
    char arc_path[1024] = {0};
    char wanted_entry[512] = {0};

    const char* p = spec;
    if (_strnicmp(p, "archive://", 10) == 0) p += 10;
    const char* bar = strchr(p, '|');
    if (bar) {
        size_t len = (size_t)(bar - p);
        if (len >= sizeof(arc_path)) len = sizeof(arc_path) - 1;
        memcpy(arc_path, p, len);
        arc_path[len] = '\0';
        strncpy(wanted_entry, bar + 1, sizeof(wanted_entry) - 1);
    } else {
        strncpy(arc_path, p, sizeof(arc_path) - 1);
    }

    struct archive* a = archive_read_new();
    if (!a) return -1;
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);

    wchar_t wpath[1024];
    int opened = -1;
    if (MultiByteToWideChar(CP_UTF8, 0, arc_path, -1, wpath, 1024)) {
        if (archive_read_open_filename_w(a, wpath, 65536) == ARCHIVE_OK) opened = 0;
    }
    if (opened < 0) {
        archive_read_free(a);
        return -1;
    }

    struct archive_entry* entry = NULL;
    int found = 0;
    uint8_t* data = NULL;
    size_t total = 0, cap = 0;
    char found_name[512] = {0};

    while (archive_read_next_header(a, &entry) == ARCHIVE_OK) {
        const char* ename = archive_entry_pathname(entry);
        if (!ename) { archive_read_data_skip(a); continue; }
        int match = 0;
        if (wanted_entry[0]) {
            if (_stricmp(ename, wanted_entry) == 0) match = 1;
        } else if (is_playable_media_entry(ename)) {
            match = 1;
        }
        if (match) {
            int64_t esz = archive_entry_size(entry);
            cap = (esz > 0 && esz < 512 * 1024 * 1024) ? (size_t)esz : 65536;
            data = (uint8_t*)malloc(cap);
            if (!data) break;
            for (;;) {
                if (total + 65536 > cap) {
                    size_t ncap = cap * 2;
                    if (ncap > 512 * 1024 * 1024) break;
                    uint8_t* nd = (uint8_t*)realloc(data, ncap);
                    if (!nd) break;
                    data = nd; cap = ncap;
                }
                la_ssize_t r = archive_read_data(a, data + total, cap - total);
                if (r <= 0) break;
                total += (size_t)r;
            }
            strncpy(found_name, ename, sizeof(found_name) - 1);
            found = (total > 0);
            break;
        }
        archive_read_data_skip(a);
    }
    archive_read_free(a);

    if (!found || !data) {
        free(data);
        return -1;
    }

    CustomStreamHandle* h = (CustomStreamHandle*)calloc(1, sizeof(CustomStreamHandle));
    if (!h) { free(data); return -1; }
    h->kind = STREAM_KIND_ARCHIVE;
    h->arc_buf = data;
    h->arc_size = (int64_t)total;
    h->arc_pos = 0;

    uint8_t* iobuf = (uint8_t*)av_malloc(AVIO_BUF_SZ);
    h->avio = avio_alloc_context(iobuf, AVIO_BUF_SZ, 0, h, arc_avio_read, NULL, arc_avio_seek);
    if (!h->avio) { av_free(iobuf); free(data); free(h); return -1; }

    if (hint && hint_sz > 0) strncpy(hint, found_name, hint_sz - 1);
    *out_h = h;
    return 0;
}

/* ============================================================================
 * 3. libbluray 1.4.1 AVIO Callbacks
 * ============================================================================ */
static int bd_avio_read(void* opaque, uint8_t* buf, int buf_size) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h || !h->bd) return AVERROR_EOF;
    int r = bd_read(h->bd, buf, buf_size);
    if (r <= 0) return AVERROR_EOF;
    return r;
}

static int64_t bd_avio_seek(void* opaque, int64_t offset, int whence) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h || !h->bd) return AVERROR(EINVAL);
    if (whence == AVSEEK_SIZE) return h->bd_size > 0 ? h->bd_size : AVERROR(ENOSYS);
    int64_t target = offset;
    if (whence == SEEK_CUR) target = (int64_t)bd_tell(h->bd) + offset;
    else if (whence == SEEK_END && h->bd_size > 0) target = h->bd_size + offset;
    if (target < 0) target = 0;
    return bd_seek(h->bd, (uint64_t)target);
}

static int open_bluray_stream(const char* uri, CustomStreamHandle** out_h, char* hint, size_t hint_sz) {
    const char* p = uri;
    if (_strnicmp(p, "bd://", 5) == 0) p += 5;
    else if (_strnicmp(p, "bluray://", 9) == 0) p += 9;

    int req_title = -1;
    if (isdigit((unsigned char)p[0])) {
        char* endp = NULL;
        long t = strtol(p, &endp, 10);
        if (endp && (*endp == '/' || *endp == '\\')) {
            req_title = (int)t;
            p = endp + 1;
        }
    }

    BLURAY* bd = bd_open(p, NULL);
    if (!bd) return -1;

    uint32_t ntitles = bd_get_titles(bd, TITLES_RELEVANT, 0);
    if (ntitles == 0) { bd_close(bd); return -1; }

    uint32_t chosen = 0;
    if (req_title >= 0 && (uint32_t)req_title < ntitles) {
        chosen = (uint32_t)req_title;
    } else {
        /* Select longest main movie title */
        uint64_t best_dur = 0;
        for (uint32_t i = 0; i < ntitles; i++) {
            BLURAY_TITLE_INFO* ti = bd_get_title_info(bd, i, 0);
            if (ti) {
                if (ti->duration > best_dur) { best_dur = ti->duration; chosen = i; }
                bd_free_title_info(ti);
            }
        }
    }
    if (!bd_select_title(bd, chosen)) { bd_close(bd); return -1; }

    CustomStreamHandle* h = (CustomStreamHandle*)calloc(1, sizeof(CustomStreamHandle));
    if (!h) { bd_close(bd); return -1; }
    h->kind = STREAM_KIND_BLURAY;
    h->bd = bd;
    h->bd_size = (int64_t)bd_get_title_size(bd);

    uint8_t* iobuf = (uint8_t*)av_malloc(AVIO_BUF_SZ);
    h->avio = avio_alloc_context(iobuf, AVIO_BUF_SZ, 0, h, bd_avio_read, NULL, bd_avio_seek);
    if (!h->avio) { av_free(iobuf); bd_close(bd); free(h); return -1; }

    if (hint && hint_sz > 0) strncpy(hint, "bluray.m2ts", hint_sz - 1);
    *out_h = h;
    return 0;
}

/* ============================================================================
 * 4. libdvdnav 7.0.0 + libdvdread + libdvdcss AVIO Callbacks
 * ============================================================================ */
static int dvd_avio_read(void* opaque, uint8_t* buf, int buf_size) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h || !h->dvd || h->dvd_eof) return AVERROR_EOF;

    int written = 0;
    while (written < buf_size) {
        if (h->dvd_block_pos < h->dvd_block_len) {
            int avail = h->dvd_block_len - h->dvd_block_pos;
            int n = (buf_size - written) < avail ? (buf_size - written) : avail;
            memcpy(buf + written, h->dvd_block + h->dvd_block_pos, (size_t)n);
            h->dvd_block_pos += n;
            written += n;
            continue;
        }
        int event = 0, len = 0;
        dvdnav_status_t st = dvdnav_get_next_block(h->dvd, h->dvd_block, &event, &len);
        if (st == DVDNAV_STATUS_ERR) { h->dvd_eof = 1; break; }
        if (event == DVDNAV_BLOCK_OK) {
            h->dvd_block_len = len > 0 ? len : 2048;
            h->dvd_block_pos = 0;
        } else if (event == DVDNAV_STOP) {
            h->dvd_eof = 1;
            break;
        } else if (event == DVDNAV_STILL_FRAME) {
            dvdnav_still_skip(h->dvd);
        } else if (event == DVDNAV_WAIT) {
            dvdnav_wait_skip(h->dvd);
        }
    }
    return written > 0 ? written : AVERROR_EOF;
}

static int open_dvd_stream(const char* uri, CustomStreamHandle** out_h, char* hint, size_t hint_sz) {
    const char* p = uri;
    if (_strnicmp(p, "dvd://", 6) == 0) p += 6;
    else if (_strnicmp(p, "dvdnav://", 9) == 0) p += 9;

    int req_title = 1;
    if (isdigit((unsigned char)p[0])) {
        char* endp = NULL;
        long t = strtol(p, &endp, 10);
        if (endp && (*endp == '/' || *endp == '\\')) {
            req_title = (int)t;
            p = endp + 1;
        }
    }

    dvdnav_t* dvd = NULL;
    if (dvdnav_open(&dvd, p) != DVDNAV_STATUS_OK || !dvd) return -1;
    dvdnav_set_readahead_flag(dvd, 1);
    dvdnav_set_PGC_positioning_flag(dvd, 1);
    if (req_title > 0) dvdnav_title_play(dvd, req_title);

    CustomStreamHandle* h = (CustomStreamHandle*)calloc(1, sizeof(CustomStreamHandle));
    if (!h) { dvdnav_close(dvd); return -1; }
    h->kind = STREAM_KIND_DVD;
    h->dvd = dvd;

    uint8_t* iobuf = (uint8_t*)av_malloc(AVIO_BUF_SZ);
    h->avio = avio_alloc_context(iobuf, AVIO_BUF_SZ, 0, h, dvd_avio_read, NULL, NULL);
    if (!h->avio) { av_free(iobuf); dvdnav_close(dvd); free(h); return -1; }

    if (hint && hint_sz > 0) strncpy(hint, "dvd.vob", hint_sz - 1);
    *out_h = h;
    return 0;
}

/* ============================================================================
 * 5. Windows Native CD-Audio Reader (cdda://[track][/X:]) via IOCTL_CDROM_RAW_READ
 * ============================================================================ */
static uint32_t msf_to_lba(const uint8_t addr[4]) {
    uint32_t m = addr[1], s = addr[2], f = addr[3];
    uint32_t lba = (m * 60 + s) * 75 + f;
    return lba >= 150 ? (lba - 150) : 0;
}

static int cdda_avio_read(void* opaque, uint8_t* buf, int buf_size) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h || h->cdda_dev == INVALID_HANDLE_VALUE || h->cdda_pos >= h->cdda_total_bytes) return AVERROR_EOF;
    int written = 0;
    while (written < buf_size && h->cdda_pos < h->cdda_total_bytes) {
        if (h->cdda_pos < 44) {
            int n = (int)(44 - h->cdda_pos);
            if (n > buf_size - written) n = buf_size - written;
            memcpy(buf + written, h->cdda_wav_hdr + h->cdda_pos, (size_t)n);
            h->cdda_pos += n;
            written += n;
            continue;
        }
        int64_t pcm_off = h->cdda_pos - 44;
        uint32_t sec_idx = (uint32_t)(pcm_off / 2352);
        uint32_t sec_off = (uint32_t)(pcm_off % 2352);
        if (sec_idx >= h->cdda_num_sectors) break;

        uint8_t sec_buf[2352];
        PP_RAW_READ_INFO rri;
        rri.DiskOffset.QuadPart = (LONGLONG)(h->cdda_start_lba + sec_idx) * 2048LL;
        rri.SectorCount = 1;
        rri.TrackMode = 2; /* CDDA */
        DWORD got = 0;
        if (!DeviceIoControl(h->cdda_dev, IOCTL_CDROM_RAW_READ, &rri, sizeof(rri),
                             sec_buf, sizeof(sec_buf), &got, NULL) || got == 0) {
            break;
        }
        int avail = (int)(2352 - sec_off);
        int n = (buf_size - written) < avail ? (buf_size - written) : avail;
        memcpy(buf + written, sec_buf + sec_off, (size_t)n);
        h->cdda_pos += n;
        written += n;
    }
    return written > 0 ? written : AVERROR_EOF;
}

static int64_t cdda_avio_seek(void* opaque, int64_t offset, int whence) {
    CustomStreamHandle* h = (CustomStreamHandle*)opaque;
    if (!h) return AVERROR(EINVAL);
    if (whence == AVSEEK_SIZE) return h->cdda_total_bytes;
    int64_t target = offset;
    if (whence == SEEK_CUR) target = h->cdda_pos + offset;
    else if (whence == SEEK_END) target = h->cdda_total_bytes + offset;
    if (target < 0) target = 0;
    if (target > h->cdda_total_bytes) target = h->cdda_total_bytes;
    h->cdda_pos = target;
    return target;
}

static int open_cdda_stream(const char* uri, CustomStreamHandle** out_h, char* hint, size_t hint_sz) {
    const char* p = uri;
    if (_strnicmp(p, "cdda://", 7) == 0) p += 7;
    int req_track = 0; /* 0 = whole disc, >=1 = specific track */
    char drive_letter = 0;

    if (isdigit((unsigned char)p[0])) {
        char* ep = NULL;
        req_track = (int)strtol(p, &ep, 10);
        if (ep) p = ep;
        if (*p == '/' || *p == '\\') p++;
    }
    if (isalpha((unsigned char)p[0]) && p[1] == ':') {
        drive_letter = (char)toupper((unsigned char)p[0]);
    } else {
        /* Auto-detect first CD-ROM drive */
        wchar_t drives[256];
        DWORD n = GetLogicalDriveStringsW(255, drives);
        for (wchar_t* d = drives; d < drives + n && *d; d += wcslen(d) + 1) {
            if (GetDriveTypeW(d) == DRIVE_CDROM) { drive_letter = (char)d[0]; break; }
        }
    }
    if (!drive_letter) return -1;

    wchar_t dev_path[32];
    _snwprintf(dev_path, 32, L"\\\\.\\%c:", (wchar_t)drive_letter);
    HANDLE dev = CreateFileW(dev_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, OPEN_EXISTING, 0, NULL);
    if (dev == INVALID_HANDLE_VALUE) return -1;

    PP_CDROM_TOC toc;
    memset(&toc, 0, sizeof(toc));
    DWORD br = 0;
    if (!DeviceIoControl(dev, IOCTL_CDROM_READ_TOC, NULL, 0, &toc, sizeof(toc), &br, NULL) ||
        toc.LastTrack < toc.FirstTrack) {
        CloseHandle(dev);
        return -1;
    }

    int ntracks = toc.LastTrack - toc.FirstTrack + 1;
    uint32_t start_lba = msf_to_lba(toc.TrackData[0].Address);
    uint32_t end_lba   = msf_to_lba(toc.TrackData[ntracks].Address);
    if (req_track >= toc.FirstTrack && req_track <= toc.LastTrack) {
        int ti = req_track - toc.FirstTrack;
        start_lba = msf_to_lba(toc.TrackData[ti].Address);
        end_lba   = msf_to_lba(toc.TrackData[ti + 1].Address);
    }
    if (end_lba <= start_lba) { CloseHandle(dev); return -1; }

    CustomStreamHandle* h = (CustomStreamHandle*)calloc(1, sizeof(CustomStreamHandle));
    if (!h) { CloseHandle(dev); return -1; }
    h->kind = STREAM_KIND_CDDA;
    h->cdda_dev = dev;
    h->cdda_start_lba = start_lba;
    h->cdda_num_sectors = end_lba - start_lba;
    uint32_t data_bytes = h->cdda_num_sectors * 2352U;
    h->cdda_total_bytes = 44LL + (int64_t)data_bytes;

    /* Build standard 44-byte RIFF/WAVE PCM 44.1kHz 16-bit Stereo header */
    uint8_t* w = h->cdda_wav_hdr;
    memcpy(w + 0,  "RIFF", 4); *(uint32_t*)(w + 4)  = 36U + data_bytes;
    memcpy(w + 8,  "WAVE", 4); memcpy(w + 12, "fmt ", 4);
    *(uint32_t*)(w + 16) = 16; *(uint16_t*)(w + 20) = 1; *(uint16_t*)(w + 22) = 2;
    *(uint32_t*)(w + 24) = 44100; *(uint32_t*)(w + 28) = 44100 * 4;
    *(uint16_t*)(w + 32) = 4;  *(uint16_t*)(w + 34) = 16;
    memcpy(w + 36, "data", 4); *(uint32_t*)(w + 40) = data_bytes;

    uint8_t* iobuf = (uint8_t*)av_malloc(AVIO_BUF_SZ);
    h->avio = avio_alloc_context(iobuf, AVIO_BUF_SZ, 0, h, cdda_avio_read, NULL, cdda_avio_seek);
    if (!h->avio) { av_free(iobuf); CloseHandle(dev); free(h); return -1; }
    if (hint && hint_sz > 0) strncpy(hint, "cdda.wav", hint_sz - 1);
    *out_h = h;
    return 0;
}

/* ============================================================================
 * 6. URI Resolvers: smb:// (Windows UNC), edl:// (mpv EDL), mf:// (Image Sequences)
 * ============================================================================ */
static void write_escaped_ffconcat_path(FILE* fp, const char* path) {
    fputs("file '", fp);
    for (const char* p = path; *p; p++) {
        if (*p == '\'') fputs("'\\''", fp);
        else if (*p == '\\') fputc('/', fp);
        else fputc(*p, fp);
    }
    fputs("'\n", fp);
}

static int make_temp_ffconcat_path(char* out_path, size_t out_sz, const char* tag) {
    static volatile LONG seq = 0;
    LONG id = InterlockedIncrement(&seq);
    wchar_t wtmp[512];
    GetTempPathW(512, wtmp);
    char utmp[512] = {0};
    WideCharToMultiByte(CP_UTF8, 0, wtmp, -1, utmp, sizeof(utmp), NULL, NULL);
    snprintf(out_path, out_sz, "%spp_%s_%lu_%ld.ffconcat", utmp, tag, (unsigned long)GetCurrentProcessId(), (long)id);
    return 0;
}

static int cmp_str_ptr(const void* a, const void* b) {
    return _stricmp(*(const char* const*)a, *(const char* const*)b);
}

static int resolve_smb_uri(const char* uri, char* out_path, size_t out_sz) {
    /* smb://[user:pass@]server/share/path/file -> \\server\share\path\file */
    const char* p = uri + 6;
    char user[128] = {0}, pass[128] = {0};
    const char* at = strchr(p, '@');
    const char* sl = strchr(p, '/');
    if (at && (!sl || at < sl)) {
        const char* col = strchr(p, ':');
        if (col && col < at) {
            size_t ul = (size_t)(col - p); if (ul >= sizeof(user)) ul = sizeof(user) - 1;
            memcpy(user, p, ul);
            size_t pl = (size_t)(at - col - 1); if (pl >= sizeof(pass)) pl = sizeof(pass) - 1;
            memcpy(pass, col + 1, pl);
        } else {
            size_t ul = (size_t)(at - p); if (ul >= sizeof(user)) ul = sizeof(user) - 1;
            memcpy(user, p, ul);
        }
        p = at + 1;
    }
    if (out_sz < 6) return -1;
    size_t idx = 0;
    out_path[idx++] = '\\';
    out_path[idx++] = '\\';
    while (*p && idx + 2 < out_sz) {
        out_path[idx++] = (*p == '/') ? '\\' : *p;
        p++;
    }
    out_path[idx] = '\0';

    /* If credentials supplied, authenticate share dynamically via mpr.dll WNetAddConnection2W (0 static import!) */
    if (user[0]) {
        HMODULE hmpr = LoadLibraryW(L"mpr.dll");
        if (hmpr) {
            typedef DWORD (WINAPI *PFN_WNetAdd2W)(void*, LPCWSTR, LPCWSTR, DWORD);
            PFN_WNetAdd2W pAdd = (PFN_WNetAdd2W)GetProcAddress(hmpr, "WNetAddConnection2W");
            if (pAdd) {
                /* Extract \\server\share */
                char share_root[512] = {0};
                const char* s1 = strchr(out_path + 2, '\\');
                const char* s2 = s1 ? strchr(s1 + 1, '\\') : NULL;
                size_t rlen = s2 ? (size_t)(s2 - out_path) : strlen(out_path);
                if (rlen >= sizeof(share_root)) rlen = sizeof(share_root) - 1;
                memcpy(share_root, out_path, rlen);
                wchar_t wshare[512], wuser[128], wpass[128];
                MultiByteToWideChar(CP_UTF8, 0, share_root, -1, wshare, 512);
                MultiByteToWideChar(CP_UTF8, 0, user, -1, wuser, 128);
                MultiByteToWideChar(CP_UTF8, 0, pass, -1, wpass, 128);
                struct { DWORD dwScope, dwType, dwDisplayType, dwUsage; LPWSTR lpLocalName, lpRemoteName, lpComment, lpProvider; } nr = {0};
                nr.dwType = 1; /* RESOURCETYPE_DISK */
                nr.lpRemoteName = wshare;
                pAdd(&nr, wpass, wuser, 0);
            }
            FreeLibrary(hmpr);
        }
    }
    return 1;
}

static int resolve_edl_uri(const char* uri, char* out_path, size_t out_sz) {
    /* mpv EDL spec: edl://[header;]seg1[,start[,length]];seg2... with optional %LEN%path escaping */
    const char* p = uri + 6;
    make_temp_ffconcat_path(out_path, out_sz, "edl");
    wchar_t wout[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, out_path, -1, wout, 1024)) return -1;
    FILE* fp = _wfopen(wout, L"wb");
    if (!fp) return -1;
    fputs("ffconcat version 1.0\n", fp);

    int segs = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        /* Skip EDL directives (!new_stream, !no_clip, !global_tags, etc.) */
        if (*p == '!') {
            while (*p && *p != ';' && *p != '\n') p++;
            if (*p == ';' || *p == '\n') p++;
            continue;
        }
        char seg_file[1024] = {0};
        if (*p == '%') {
            char* ep = NULL;
            long n = strtol(p + 1, &ep, 10);
            if (ep && *ep == '%' && n > 0) {
                p = ep + 1;
                size_t avail = strlen(p);
                size_t take = (size_t)n < avail ? (size_t)n : avail;
                if (take >= sizeof(seg_file)) take = sizeof(seg_file) - 1;
                memcpy(seg_file, p, take);
                seg_file[take] = '\0';
                p += take;
            }
        } else {
            size_t i = 0;
            while (*p && *p != ',' && *p != ';' && *p != '\n' && i + 1 < sizeof(seg_file)) seg_file[i++] = *p++;
            seg_file[i] = '\0';
        }

        double start_s = -1.0, len_s = -1.0;
        if (*p == ',') {
            p++;
            char* ep = NULL;
            if (*p && *p != ',' && *p != ';' && *p != '\n') { start_s = strtod(p, &ep); if (ep) p = ep; }
        }
        if (*p == ',') {
            p++;
            char* ep = NULL;
            if (*p && *p != ',' && *p != ';' && *p != '\n') { len_s = strtod(p, &ep); if (ep) p = ep; }
        }
        while (*p && *p != ';' && *p != '\n') p++;
        if (*p == ';' || *p == '\n') p++;

        if (seg_file[0]) {
            write_escaped_ffconcat_path(fp, seg_file);
            if (start_s >= 0.0) fprintf(fp, "inpoint %.6f\n", start_s);
            if (len_s > 0.0)    fprintf(fp, "outpoint %.6f\n", (start_s >= 0.0 ? start_s : 0.0) + len_s);
            segs++;
        }
    }
    fclose(fp);
    if (segs == 0) { DeleteFileW(wout); return -1; }
    return 1;
}

static int resolve_mf_uri(const char* uri, double mf_fps, char* out_path, size_t out_sz) {
    /* mf://path/*.png OR mf://img1.png,img2.png OR mf://path/frame_%03d.png */
    const char* spec = uri + 5;
    if (mf_fps <= 0.01) mf_fps = 25.0;
    double frame_dur = 1.0 / mf_fps;

    char* files[4096];
    int count = 0;

    if (strchr(spec, ',')) {
        /* Comma-separated explicit list */
        char* copy = _strdup(spec);
        char* p = copy;
        while (p && *p && count < 4096) {
            char* c = strchr(p, ',');
            if (c) *c = '\0';
            while (*p == ' ') p++;
            if (*p) files[count++] = _strdup(p);
            p = c ? (c + 1) : NULL;
        }
        free(copy);
    } else if (strchr(spec, '*') || strchr(spec, '?')) {
        /* Wildcard glob via Win32 FindFirstFileW */
        char dir[1024] = {0};
        const char* s1 = strrchr(spec, '\\');
        const char* s2 = strrchr(spec, '/');
        const char* sep = s2 > s1 ? s2 : s1;
        if (sep) {
            size_t dl = (size_t)(sep - spec + 1);
            if (dl >= sizeof(dir)) dl = sizeof(dir) - 1;
            memcpy(dir, spec, dl);
        }
        wchar_t wpat[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, spec, -1, wpat, 1024)) {
            WIN32_FIND_DATAW fd;
            HANDLE hf = FindFirstFileW(wpat, &fd);
            if (hf != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    char u8[512];
                    WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, u8, sizeof(u8), NULL, NULL);
                    char full[1024];
                    snprintf(full, sizeof(full), "%s%s", dir, u8);
                    if (count < 4096) files[count++] = _strdup(full);
                } while (FindNextFileW(hf, &fd));
                FindClose(hf);
            }
        }
        if (count > 1) qsort(files, (size_t)count, sizeof(char*), cmp_str_ptr);
    } else if (strchr(spec, '%')) {
        /* printf-style sequence: mf://frame_%03d.png (try 0-based or 1-based) */
        for (int idx = 0; idx < 4096; idx++) {
            char cand[1024];
            snprintf(cand, sizeof(cand), spec, idx);
            wchar_t wc[1024];
            MultiByteToWideChar(CP_UTF8, 0, cand, -1, wc, 1024);
            DWORD attr = GetFileAttributesW(wc);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                files[count++] = _strdup(cand);
            } else if (idx > 1 && count > 0) {
                break;
            } else if (idx > 1 && count == 0) {
                break;
            }
        }
    } else {
        files[count++] = _strdup(spec);
    }

    if (count == 0) return -1;

    make_temp_ffconcat_path(out_path, out_sz, "mf");
    wchar_t wout[1024];
    MultiByteToWideChar(CP_UTF8, 0, out_path, -1, wout, 1024);
    FILE* fp = _wfopen(wout, L"wb");
    if (!fp) {
        for (int i = 0; i < count; i++) free(files[i]);
        return -1;
    }
    fputs("ffconcat version 1.0\n", fp);
    for (int i = 0; i < count; i++) {
        write_escaped_ffconcat_path(fp, files[i]);
        fprintf(fp, "duration %.6f\n", frame_dur);
    }
    fclose(fp);
    for (int i = 0; i < count; i++) free(files[i]);
    return 1;
}

int stream_resolve_uri(const char* utf8_uri, double mf_fps,
                       char* out_path, size_t out_sz,
                       int* out_is_concat, int* out_delete_on_close)
{
    if (out_is_concat) *out_is_concat = 0;
    if (out_delete_on_close) *out_delete_on_close = 0;
    if (!utf8_uri || !*utf8_uri || !out_path || out_sz == 0) return 0;

    if (_strnicmp(utf8_uri, "smb://", 6) == 0) {
        return resolve_smb_uri(utf8_uri, out_path, out_sz);
    }
    if (_strnicmp(utf8_uri, "edl://", 6) == 0) {
        if (resolve_edl_uri(utf8_uri, out_path, out_sz) > 0) {
            if (out_is_concat) *out_is_concat = 1;
            if (out_delete_on_close) *out_delete_on_close = 1;
            return 1;
        }
        return -13;
    }
    if (_strnicmp(utf8_uri, "mf://", 5) == 0) {
        if (resolve_mf_uri(utf8_uri, mf_fps, out_path, out_sz) > 0) {
            if (out_is_concat) *out_is_concat = 1;
            if (out_delete_on_close) *out_delete_on_close = 1;
            return 1;
        }
        return -13;
    }
    return 0;
}

/* ============================================================================
 * Public Unified Dispatcher
 * ============================================================================ */
static int dir_has_subdir(const char* dir_utf8, const char* sub) {
    char full[1024];
    snprintf(full, sizeof(full), "%s\\%s", dir_utf8, sub);
    wchar_t wf[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, full, -1, wf, 1024)) return 0;
    DWORD attr = GetFileAttributesW(wf);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
}

int stream_try_open_avio(StreamRegistry* reg, const char* utf8_uri,
                         CustomStreamHandle** out_handle, AVIOContext** out_avio,
                         char* out_hint_filename, size_t hint_sz)
{
    if (!utf8_uri || !*utf8_uri || !out_handle || !out_avio) return 0;
    *out_handle = NULL;
    *out_avio = NULL;
    if (out_hint_filename && hint_sz > 0) out_hint_filename[0] = '\0';

    /* 1. Check registered mpv_stream_cb_add_ro protocols (<proto>://...) */
    const char* sep = strstr(utf8_uri, "://");
    if (sep && reg) {
        size_t plen = (size_t)(sep - utf8_uri);
        if (plen > 0 && plen < 64) {
            char proto[64];
            memcpy(proto, utf8_uri, plen);
            proto[plen] = '\0';

            ProtoEntry match = {0};
            EnterCriticalSection(&reg->lock);
            for (int i = 0; i < MAX_STREAM_PROTOS; i++) {
                if (reg->protos[i].active && _stricmp(reg->protos[i].proto, proto) == 0) {
                    match = reg->protos[i];
                    break;
                }
            }
            LeaveCriticalSection(&reg->lock);

            if (match.active && match.open_fn) {
                CustomStreamHandle* h = (CustomStreamHandle*)calloc(1, sizeof(CustomStreamHandle));
                if (!h) return -2;
                h->kind = STREAM_KIND_CB;
                char* uri_copy = _strdup(utf8_uri);
                int rc = match.open_fn(match.user_data, uri_copy, &h->cb);
                free(uri_copy);
                if (rc < 0 || !h->cb.read_fn || !h->cb.close_fn) {
                    free(h);
                    return -13; /* MPV_ERROR_LOADING_FAILED */
                }
                /* Per stream_cb.h spec: issue seek(0) on open to test seekability! */
                if (h->cb.seek_fn && h->cb.seek_fn(h->cb.cookie, 0) >= 0) {
                    h->cb_seekable = 1;
                }
                uint8_t* iobuf = (uint8_t*)av_malloc(AVIO_BUF_SZ);
                h->avio = avio_alloc_context(iobuf, AVIO_BUF_SZ, 0, h, cb_avio_read, NULL,
                                             (h->cb_seekable || h->cb.size_fn) ? cb_avio_seek : NULL);
                if (!h->avio) {
                    av_free(iobuf);
                    h->cb.close_fn(h->cb.cookie);
                    free(h);
                    return -2;
                }
                if (out_hint_filename && hint_sz > 0) strncpy(out_hint_filename, sep + 3, hint_sz - 1);
                *out_handle = h;
                *out_avio = h->avio;
                return 1;
            }
        }
    }

    /* 2. libarchive: archive://... or .zip/.rar/.7z/.tar/.cbz */
    if (_strnicmp(utf8_uri, "archive://", 10) == 0 || is_archive_filename(utf8_uri)) {
        CustomStreamHandle* h = NULL;
        if (open_archive_stream(utf8_uri, &h, out_hint_filename, hint_sz) == 0) {
            *out_handle = h;
            *out_avio = h->avio;
            return 1;
        }
        return -13;
    }

    /* 3. libbluray: bd://, bluray://, or folder containing BDMV */
    if (_strnicmp(utf8_uri, "bd://", 5) == 0 || _strnicmp(utf8_uri, "bluray://", 9) == 0 ||
        dir_has_subdir(utf8_uri, "BDMV")) {
        CustomStreamHandle* h = NULL;
        if (open_bluray_stream(utf8_uri, &h, out_hint_filename, hint_sz) == 0) {
            *out_handle = h;
            *out_avio = h->avio;
            return 1;
        }
        return -13;
    }

    /* 4. libdvdnav: dvd://, dvdnav://, or folder containing VIDEO_TS */
    if (_strnicmp(utf8_uri, "dvd://", 6) == 0 || _strnicmp(utf8_uri, "dvdnav://", 9) == 0 ||
        dir_has_subdir(utf8_uri, "VIDEO_TS")) {
        CustomStreamHandle* h = NULL;
        if (open_dvd_stream(utf8_uri, &h, out_hint_filename, hint_sz) == 0) {
            *out_handle = h;
            *out_avio = h->avio;
            return 1;
        }
        return -13;
    }

    /* 5. Windows Native CD-Audio: cdda://[track][/drive] */
    if (_strnicmp(utf8_uri, "cdda://", 7) == 0) {
        CustomStreamHandle* h = NULL;
        if (open_cdda_stream(utf8_uri, &h, out_hint_filename, hint_sz) == 0) {
            *out_handle = h;
            *out_avio = h->avio;
            return 1;
        }
        return -13;
    }

    return 0; /* normal FFmpeg file/network URL */
}

void stream_cancel_avio(CustomStreamHandle* h) {
    if (!h) return;
    if (h->kind == STREAM_KIND_CB && h->cb.cancel_fn) {
        h->cb.cancel_fn(h->cb.cookie);
    }
}

void stream_close_avio(CustomStreamHandle* h) {
    if (!h) return;
    if (h->avio) {
        av_freep(&h->avio->buffer);
        avio_context_free(&h->avio);
    }
    if (h->kind == STREAM_KIND_CB && h->cb.close_fn) {
        h->cb.close_fn(h->cb.cookie);
    } else if (h->kind == STREAM_KIND_ARCHIVE) {
        free(h->arc_buf);
    } else if (h->kind == STREAM_KIND_BLURAY && h->bd) {
        bd_close(h->bd);
    } else if (h->kind == STREAM_KIND_DVD && h->dvd) {
        dvdnav_close(h->dvd);
    } else if (h->kind == STREAM_KIND_CDDA && h->cdda_dev && h->cdda_dev != INVALID_HANDLE_VALUE) {
        CloseHandle(h->cdda_dev);
    }
    free(h);
}

int stream_discnav_cmd(CustomStreamHandle* h, const char* cmd) {
    if (!h || h->kind != STREAM_KIND_DVD || !h->dvd || !cmd) return -1;
    pci_t* pci = dvdnav_get_current_nav_pci(h->dvd);
    if (_stricmp(cmd, "up") == 0)          return dvdnav_upper_button_select(h->dvd, pci) == DVDNAV_STATUS_OK ? 0 : -1;
    if (_stricmp(cmd, "down") == 0)        return dvdnav_lower_button_select(h->dvd, pci) == DVDNAV_STATUS_OK ? 0 : -1;
    if (_stricmp(cmd, "left") == 0)        return dvdnav_left_button_select(h->dvd, pci) == DVDNAV_STATUS_OK ? 0 : -1;
    if (_stricmp(cmd, "right") == 0)       return dvdnav_right_button_select(h->dvd, pci) == DVDNAV_STATUS_OK ? 0 : -1;
    if (_stricmp(cmd, "select") == 0)      return dvdnav_button_activate(h->dvd, pci) == DVDNAV_STATUS_OK ? 0 : -1;
    if (_stricmp(cmd, "menu") == 0)        return dvdnav_menu_call(h->dvd, DVD_MENU_Root) == DVDNAV_STATUS_OK ? 0 : -1;
    if (_stricmp(cmd, "prev") == 0)        return dvdnav_go_up(h->dvd) == DVDNAV_STATUS_OK ? 0 : -1;
    return -1;
}
