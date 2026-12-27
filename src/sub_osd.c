/*
 * PurePlayer.dll - Full libass 0.17.4 Subtitle Engine (FreeType + HarfBuzz +
 * FriBidi + DirectWrite + Embedded MKV Fonts) + PGS/VobSub Bitmap Subtitles
 * + Anti-Aliased OSD / Stats Overlay Renderer (ZERO external DLLs!)
 */

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#include <ass/ass.h>
#include "sub_osd.h"

#define MAX_BMP_CUES 32
#define MAX_RAW_OVERLAYS 16

typedef struct RawOverlaySlot {
    int      active;
    int      id;
    int      x, y, w, h;
    uint8_t* bgra;
} RawOverlaySlot;

typedef struct BmpCue {
    double   start_sec;
    double   end_sec;
    int      x, y, w, h;
    int      ref_w, ref_h;
    uint8_t* bgra;
} BmpCue;

struct SubOsdCtx {
    CRITICAL_SECTION lock;

    /* Real libass 0.17.4 library, renderer & tracks */
    ASS_Library*  ass_lib;
    ASS_Renderer* ass_ren;
    ASS_Track*    ext_track;
    ASS_Track*    emb_track;
    ASS_Track*    sec_track;
    ASS_Track*    lua_ass_track;
    int           ext_loaded;
    int           emb_has_header;
    int           sec_visible;
    char          ext_path[512];
    int           last_w, last_h;
    char          default_font[128];

    /* Bitmap subtitles (Blu-ray PGS / DVD VobSub) */
    BmpCue   bmp_cues[MAX_BMP_CUES];
    int      bmp_write;

    /* Raw BGRA/BGR0 Overlays (overlay-add / overlay-remove) */
    RawOverlaySlot overlays[MAX_RAW_OVERLAYS];

    /* OSD overlay & stats HUD */
    char     osd_text[512];
    uint64_t osd_expire_ms;
    char     stats_text[1024];
    int      osd_level;

    /* Subtitle settings */
    int      visible;
    double   delay_sec;
    double   scale;
    double   pos_pct;
    uint32_t color_rgb;

    /* Offscreen GDI DIB solely for OSD / Stats HUD banners */
    HDC       mem_dc;
    HBITMAP   dib_bmp;
    uint32_t* dib_bits;
    int       dib_w;
    int       dib_h;
};

static void ass_quiet_msg_cb(int level, const char* fmt, va_list va, void* data) {
    (void)level; (void)fmt; (void)va; (void)data;
}

static double parse_ts(const char* s) {
    int h = 0, m = 0, sec = 0, ms = 0;
    if (sscanf(s, "%d:%d:%d,%d", &h, &m, &sec, &ms) == 4)
        return h * 3600.0 + m * 60.0 + sec + ms / 1000.0;
    if (sscanf(s, "%d:%d:%d.%d", &h, &m, &sec, &ms) == 4)
        return h * 3600.0 + m * 60.0 + sec + ms / 1000.0;
    if (sscanf(s, "%d:%d.%d", &m, &sec, &ms) == 3)
        return m * 60.0 + sec + ms / 1000.0;
    return -1.0;
}

/* Convert SRT/WebVTT into full ASS script string so libass renders it with FreeType+HarfBuzz+FriBidi */
static char* convert_srt_vtt_to_ass(const char* raw, const char* font_name, uint32_t rgb, double pos_pct) {
    size_t cap = strlen(raw) * 2 + 2048;
    char* out = (char*)malloc(cap);
    if (!out) return NULL;

    uint32_t bgr = ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
    int margin_v = (int)((100.0 - pos_pct) * 7.2);
    if (margin_v < 10) margin_v = 10;

    size_t len = (size_t)snprintf(out, cap,
        "[Script Info]\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 1280\n"
        "PlayResY: 720\n"
        "WrapStyle: 0\n\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,%s,44,&H00%06X,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2.5,1.2,2,40,40,%d,1\n\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n",
        (font_name && *font_name) ? font_name : "Segoe UI",
        (unsigned)bgr, margin_v);

    const char* p = raw;
    while (*p) {
        const char* arrow = strstr(p, "-->");
        if (!arrow) break;
        const char* ls = arrow;
        while (ls > p && ls[-1] != '\n') ls--;
        double t0 = parse_ts(ls);
        const char* t1s = arrow + 3;
        while (*t1s == ' ' || *t1s == '\t') t1s++;
        double t1 = parse_ts(t1s);

        const char* body = strchr(arrow, '\n');
        if (!body) break;
        body++;

        char text[1024];
        size_t ti = 0;
        while (*body) {
            const char* nl = strchr(body, '\n');
            size_t ll = nl ? (size_t)(nl - body) : strlen(body);
            size_t tr = ll;
            while (tr > 0 && (body[tr-1] == '\r' || body[tr-1] == ' ' || body[tr-1] == '\t')) tr--;
            if (tr == 0) { body = nl ? (nl + 1) : (body + ll); break; }
            if (ti > 0 && ti + 3 < sizeof(text)) { text[ti++] = '\\'; text[ti++] = 'N'; }
            for (size_t k = 0; k < tr && ti + 4 < sizeof(text); k++) {
                /* Convert simple HTML <i>/</i>/<b>/</b> to ASS override tags! */
                if (body[k] == '<') {
                    if (_strnicmp(body + k, "<i>", 3) == 0) { memcpy(text + ti, "{\\i1}", 5); ti += 5; k += 2; continue; }
                    if (_strnicmp(body + k, "</i>", 4) == 0) { memcpy(text + ti, "{\\i0}", 5); ti += 5; k += 3; continue; }
                    if (_strnicmp(body + k, "<b>", 3) == 0) { memcpy(text + ti, "{\\b1}", 5); ti += 5; k += 2; continue; }
                    if (_strnicmp(body + k, "</b>", 4) == 0) { memcpy(text + ti, "{\\b0}", 5); ti += 5; k += 3; continue; }
                    const char* gt = memchr(body + k, '>', tr - k);
                    if (gt) { k = (size_t)(gt - body); continue; }
                }
                text[ti++] = body[k];
            }
            body = nl ? (nl + 1) : (body + ll);
        }
        text[ti] = '\0';

        if (t0 >= 0.0 && t1 > t0 && ti > 0) {
            if (len + ti + 128 >= cap) {
                cap *= 2;
                char* nb = (char*)realloc(out, cap);
                if (!nb) break;
                out = nb;
            }
            int h0 = (int)(t0 / 3600), m0 = ((int)t0 / 60) % 60, s0 = (int)t0 % 60, cs0 = (int)((t0 - (int)t0) * 100);
            int h1 = (int)(t1 / 3600), m1 = ((int)t1 / 60) % 60, s1 = (int)t1 % 60, cs1 = (int)((t1 - (int)t1) * 100);
            len += (size_t)snprintf(out + len, cap - len,
                "Dialogue: 0,%d:%02d:%02d.%02d,%d:%02d:%02d.%02d,Default,,0,0,0,,%s\n",
                h0, m0, s0, cs0, h1, m1, s1, cs1, text);
        }
        p = body;
    }
    return out;
}

static void ensure_default_emb_track(SubOsdCtx* s) {
    if (s->emb_track) return;
    s->emb_track = ass_new_track(s->ass_lib);
    if (!s->emb_track) return;
    char hdr[512];
    snprintf(hdr, sizeof(hdr),
        "[Script Info]\nScriptType: v4.00+\nPlayResX: 1280\nPlayResY: 720\n\n"
        "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,%s,44,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2.5,1.2,2,40,40,36,1\n\n"
        "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n",
        s->default_font[0] ? s->default_font : "Segoe UI");
    ass_process_codec_private(s->emb_track, hdr, (int)strlen(hdr));
    s->emb_has_header = 1;
}

/* Blend libass ASS_Image chain onto top-down BGRA32 buffer */
static void blend_ass_images(ASS_Image* img, uint8_t* bgra, int vw, int vh, int stride) {
    for (; img != NULL; img = img->next) {
        if (img->w <= 0 || img->h <= 0 || !img->bitmap) continue;
        uint32_t r = (img->color >> 24) & 0xFF;
        uint32_t g = (img->color >> 16) & 0xFF;
        uint32_t b = (img->color >> 8)  & 0xFF;
        uint32_t alpha_base = 255 - (img->color & 0xFF);
        if (alpha_base == 0) continue;

        for (int y = 0; y < img->h; y++) {
            int dy = img->dst_y + y;
            if (dy < 0 || dy >= vh) continue;
            const uint8_t* src = img->bitmap + y * img->stride;
            uint8_t* dst = bgra + dy * stride;
            for (int x = 0; x < img->w; x++) {
                int dx = img->dst_x + x;
                if (dx < 0 || dx >= vw) continue;
                uint32_t k = ((uint32_t)src[x] * alpha_base) / 255;
                if (k == 0) continue;
                uint32_t inv = 255 - k;
                uint8_t* px = dst + dx * 4;
                px[0] = (uint8_t)((b * k + px[0] * inv) / 255);
                px[1] = (uint8_t)((g * k + px[1] * inv) / 255);
                px[2] = (uint8_t)((r * k + px[2] * inv) / 255);
                px[3] = 255;
            }
        }
    }
}

/* GDI DIB helper for crisp OSD & Stats HUD boxes */
static void ensure_dib(SubOsdCtx* s, int w, int h) {
    if (s->mem_dc && s->dib_bmp && s->dib_w == w && s->dib_h == h) return;
    if (s->dib_bmp) { DeleteObject(s->dib_bmp); s->dib_bmp = NULL; }
    if (!s->mem_dc) s->mem_dc = CreateCompatibleDC(NULL);
    BITMAPINFO bmi;
    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    s->dib_bits = NULL;
    s->dib_bmp = CreateDIBSection(s->mem_dc, &bmi, DIB_RGB_COLORS, (void**)&s->dib_bits, NULL, 0);
    if (s->dib_bmp) {
        SelectObject(s->mem_dc, s->dib_bmp);
        s->dib_w = w;
        s->dib_h = h;
    }
}

static void draw_osd_pill(SubOsdCtx* s, uint8_t* bgra, int vw, int vh, int stride,
                          const char* utf8_text, int font_px, int box_x, int box_y) {
    if (!utf8_text || !utf8_text[0] || vw < 32 || vh < 32) return;
    ensure_dib(s, vw, vh);
    if (!s->mem_dc || !s->dib_bits) return;

    wchar_t wtext[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, utf8_text, -1, wtext, 1024) <= 1) return;

    HFONT font = CreateFontW(-font_px, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT old_font = (HFONT)SelectObject(s->mem_dc, font);

    RECT rc = { box_x, box_y, vw - 16, vh - 16 };
    DrawTextW(s->mem_dc, wtext, -1, &rc, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    int tw = rc.right - rc.left;
    int th = rc.bottom - rc.top;
    if (tw <= 0 || th <= 0) { SelectObject(s->mem_dc, old_font); DeleteObject(font); return; }

    int bx0 = box_x - 10; if (bx0 < 0) bx0 = 0;
    int by0 = box_y - 8;  if (by0 < 0) by0 = 0;
    int bx1 = box_x + tw + 12; if (bx1 > vw) bx1 = vw;
    int by1 = box_y + th + 10; if (by1 > vh) by1 = vh;

    for (int y = by0; y < by1; y++) {
        uint8_t* row = bgra + y * stride + bx0 * 4;
        for (int x = bx0; x < bx1; x++, row += 4) {
            row[0] = (uint8_t)((row[0] * 80) >> 8);
            row[1] = (uint8_t)((row[1] * 80) >> 8);
            row[2] = (uint8_t)((row[2] * 80) >> 8);
        }
        memset(s->dib_bits + y * vw + bx0, 0, (size_t)(bx1 - bx0) * 4);
    }

    SetBkMode(s->mem_dc, TRANSPARENT);
    SetTextColor(s->mem_dc, RGB(255, 255, 255));
    RECT drc = { box_x, box_y, box_x + tw + 4, box_y + th + 4 };
    DrawTextW(s->mem_dc, wtext, -1, &drc, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    GdiFlush();

    SelectObject(s->mem_dc, old_font);
    DeleteObject(font);

    for (int y = by0; y < by1; y++) {
        uint8_t* dst_row = bgra + y * stride;
        for (int x = bx0; x < bx1; x++) {
            uint32_t a = s->dib_bits[y * vw + x] & 0xFF;
            if (a == 0) continue;
            uint32_t inv = 255 - a;
            uint8_t* px = dst_row + x * 4;
            px[0] = (uint8_t)((255 * a + px[0] * inv) >> 8);
            px[1] = (uint8_t)((255 * a + px[1] * inv) >> 8);
            px[2] = (uint8_t)((255 * a + px[2] * inv) >> 8);
            px[3] = 255;
        }
    }
}

/* ============================================================================
 * Public API
 * ============================================================================ */

SubOsdCtx* sub_osd_create(void) {
    SubOsdCtx* s = (SubOsdCtx*)calloc(1, sizeof(SubOsdCtx));
    if (!s) return NULL;
    InitializeCriticalSection(&s->lock);
    s->visible = 1;
    s->sec_visible = 1;
    s->scale = 1.0;
    s->pos_pct = 93.0;
    s->color_rgb = 0xFFFFFF;
    s->osd_level = 1;
    strcpy(s->default_font, "Segoe UI");

    s->ass_lib = ass_library_init();
    if (s->ass_lib) {
        ass_set_message_cb(s->ass_lib, ass_quiet_msg_cb, NULL);
        ass_set_extract_fonts(s->ass_lib, 1);
        s->ass_ren = ass_renderer_init(s->ass_lib);
        if (s->ass_ren) {
            ass_set_fonts(s->ass_ren, NULL, "Segoe UI", ASS_FONTPROVIDER_DIRECTWRITE, NULL, 1);
        }
    }
    return s;
}

void sub_osd_clear_embedded(SubOsdCtx* s) {
    if (!s) return;
    EnterCriticalSection(&s->lock);
    if (s->emb_track) { ass_free_track(s->emb_track); s->emb_track = NULL; }
    s->emb_has_header = 0;
    for (int i = 0; i < MAX_BMP_CUES; i++) {
        if (s->bmp_cues[i].bgra) { free(s->bmp_cues[i].bgra); s->bmp_cues[i].bgra = NULL; }
        s->bmp_cues[i].start_sec = s->bmp_cues[i].end_sec = 0.0;
    }
    s->bmp_write = 0;
    LeaveCriticalSection(&s->lock);
}

void sub_osd_clear_external(SubOsdCtx* s) {
    if (!s) return;
    EnterCriticalSection(&s->lock);
    if (s->ext_track) { ass_free_track(s->ext_track); s->ext_track = NULL; }
    s->ext_loaded = 0;
    LeaveCriticalSection(&s->lock);
}

void sub_osd_clear_secondary(SubOsdCtx* s) {
    if (!s) return;
    EnterCriticalSection(&s->lock);
    if (s->sec_track) { ass_free_track(s->sec_track); s->sec_track = NULL; }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_destroy(SubOsdCtx* s) {
    if (!s) return;
    sub_osd_clear_embedded(s);
    sub_osd_clear_external(s);
    sub_osd_clear_secondary(s);
    for (int i = 0; i < MAX_RAW_OVERLAYS; i++) { free(s->overlays[i].bgra); s->overlays[i].bgra = NULL; }
    if (s->lua_ass_track) { ass_free_track(s->lua_ass_track); s->lua_ass_track = NULL; }
    if (s->ass_ren) ass_renderer_done(s->ass_ren);
    if (s->ass_lib) ass_library_done(s->ass_lib);
    if (s->dib_bmp) DeleteObject(s->dib_bmp);
    if (s->mem_dc) DeleteDC(s->mem_dc);
    DeleteCriticalSection(&s->lock);
    free(s);
}

void sub_osd_add_font(SubOsdCtx* s, const char* name, const char* data, int data_size) {
    if (!s || !s->ass_lib || !name || !data || data_size <= 0) return;
    EnterCriticalSection(&s->lock);
    ass_add_font(s->ass_lib, name, data, data_size);
    LeaveCriticalSection(&s->lock);
}

void sub_osd_init_embedded_ass(SubOsdCtx* s, const char* extradata, int extradata_size) {
    if (!s || !s->ass_lib) return;
    EnterCriticalSection(&s->lock);
    if (s->emb_track) { ass_free_track(s->emb_track); s->emb_track = NULL; }
    s->emb_track = ass_new_track(s->ass_lib);
    if (s->emb_track && extradata && extradata_size > 0) {
        ass_process_codec_private(s->emb_track, (char*)extradata, extradata_size);
        s->emb_has_header = 1;
    } else {
        ensure_default_emb_track(s);
    }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_push_ass_chunk(SubOsdCtx* s, double start_sec, double end_sec, const char* ass_line) {
    if (!s || !s->ass_lib || !ass_line || !*ass_line) return;
    EnterCriticalSection(&s->lock);
    ensure_default_emb_track(s);
    if (s->emb_track) {
        long long start_ms = (long long)(start_sec * 1000.0);
        long long dur_ms   = (long long)((end_sec - start_sec) * 1000.0);
        if (dur_ms <= 50) dur_ms = 3500;
        if (strncmp(ass_line, "Dialogue:", 9) == 0) {
            ass_process_data(s->emb_track, (char*)ass_line, (int)strlen(ass_line));
        } else {
            ass_process_chunk(s->emb_track, (char*)ass_line, (int)strlen(ass_line), start_ms, dur_ms);
        }
    }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_push_text(SubOsdCtx* s, double start_sec, double end_sec, const char* utf8_text) {
    if (!s || !s->ass_lib || !utf8_text || !*utf8_text) return;
    char chunk[1024];
    snprintf(chunk, sizeof(chunk), "0,0,Default,,0,0,0,,%s", utf8_text);
    sub_osd_push_ass_chunk(s, start_sec, end_sec, chunk);
}

int sub_osd_load_file(SubOsdCtx* s, const char* utf8_path) {
    if (!s || !s->ass_lib || !utf8_path || !*utf8_path) return -1;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return -1;

    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 16 * 1024 * 1024) { fclose(fp); return -1; }

    char* data = (char*)malloc((size_t)fsz + 2);
    if (!data) { fclose(fp); return -1; }
    size_t nr = fread(data, 1, (size_t)fsz, fp);
    fclose(fp);
    data[nr] = '\0';

    char* cur = data;
    size_t len = nr;
    if (len >= 3 && (uint8_t)cur[0] == 0xEF && (uint8_t)cur[1] == 0xBB && (uint8_t)cur[2] == 0xBF) {
        cur += 3;
        len -= 3;
    }

    EnterCriticalSection(&s->lock);
    if (s->ext_track) { ass_free_track(s->ext_track); s->ext_track = NULL; }

    int is_ass = (strstr(cur, "[Events]") != NULL || strstr(cur, "[V4+ Styles]") != NULL || strstr(cur, "Dialogue:") != NULL);
    if (is_ass) {
        s->ext_track = ass_read_memory(s->ass_lib, cur, len, NULL);
    } else {
        char* ass_buf = convert_srt_vtt_to_ass(cur, s->default_font, s->color_rgb, s->pos_pct);
        if (ass_buf) {
            s->ext_track = ass_read_memory(s->ass_lib, ass_buf, strlen(ass_buf), NULL);
            free(ass_buf);
        }
    }
    s->ext_loaded = (s->ext_track && s->ext_track->n_events > 0) ? 1 : 0;
    if (s->ext_loaded) strncpy(s->ext_path, utf8_path, sizeof(s->ext_path) - 1);
    int ok = s->ext_loaded;
    LeaveCriticalSection(&s->lock);
    free(data);
    return ok ? 0 : -1;
}

int sub_osd_reload_external(SubOsdCtx* s) {
    if (!s || !s->ext_path[0]) return -1;
    char copy[512];
    strncpy(copy, s->ext_path, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    return sub_osd_load_file(s, copy);
}

static void ensure_default_sec_track(SubOsdCtx* s) {
    if (s->sec_track) return;
    s->sec_track = ass_new_track(s->ass_lib);
    if (!s->sec_track) return;
    char hdr[512];
    snprintf(hdr, sizeof(hdr),
        "[Script Info]\nScriptType: v4.00+\nPlayResX: 1280\nPlayResY: 720\n\n"
        "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,%s,38,&H00A0FFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2.2,1.0,8,40,40,22,1\n\n"
        "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n",
        s->default_font[0] ? s->default_font : "Segoe UI");
    ass_process_codec_private(s->sec_track, hdr, (int)strlen(hdr));
}

void sub_osd_init_secondary_ass(SubOsdCtx* s, const char* extradata, int extradata_size) {
    if (!s || !s->ass_lib) return;
    EnterCriticalSection(&s->lock);
    if (s->sec_track) { ass_free_track(s->sec_track); s->sec_track = NULL; }
    if (extradata && extradata_size > 0) {
        s->sec_track = ass_new_track(s->ass_lib);
        if (s->sec_track) ass_process_codec_private(s->sec_track, (char*)extradata, extradata_size);
    } else {
        ensure_default_sec_track(s);
    }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_push_secondary_ass_chunk(SubOsdCtx* s, double start_sec, double end_sec, const char* ass_line) {
    if (!s || !s->ass_lib || !ass_line || !*ass_line) return;
    EnterCriticalSection(&s->lock);
    ensure_default_sec_track(s);
    if (s->sec_track) {
        long long start_ms = (long long)(start_sec * 1000.0);
        long long dur_ms   = (long long)((end_sec - start_sec) * 1000.0);
        if (dur_ms <= 50) dur_ms = 3500;
        if (strncmp(ass_line, "Dialogue:", 9) == 0) ass_process_data(s->sec_track, (char*)ass_line, (int)strlen(ass_line));
        else ass_process_chunk(s->sec_track, (char*)ass_line, (int)strlen(ass_line), start_ms, dur_ms);
    }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_push_secondary_text(SubOsdCtx* s, double start_sec, double end_sec, const char* utf8_text) {
    if (!s || !s->ass_lib || !utf8_text || !*utf8_text) return;
    char chunk[1024];
    snprintf(chunk, sizeof(chunk), "0,0,Default,,0,0,0,,{\\an8}%s", utf8_text);
    sub_osd_push_secondary_ass_chunk(s, start_sec, end_sec, chunk);
}

int sub_osd_load_secondary_file(SubOsdCtx* s, const char* utf8_path) {
    if (!s || !s->ass_lib || !utf8_path || !*utf8_path) return -1;
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wpath, 1024)) return -1;
    FILE* fp = _wfopen(wpath, L"rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END); long fsz = ftell(fp); fseek(fp, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 16 * 1024 * 1024) { fclose(fp); return -1; }
    char* data = (char*)malloc((size_t)fsz + 2);
    if (!data) { fclose(fp); return -1; }
    size_t nr = fread(data, 1, (size_t)fsz, fp);
    fclose(fp); data[nr] = '\0';
    char* cur = data; size_t len = nr;
    if (len >= 3 && (uint8_t)cur[0] == 0xEF && (uint8_t)cur[1] == 0xBB && (uint8_t)cur[2] == 0xBF) { cur += 3; len -= 3; }

    EnterCriticalSection(&s->lock);
    if (s->sec_track) { ass_free_track(s->sec_track); s->sec_track = NULL; }
    int is_ass = (strstr(cur, "[Events]") != NULL || strstr(cur, "[V4+ Styles]") != NULL || strstr(cur, "Dialogue:") != NULL);
    if (is_ass) {
        s->sec_track = ass_read_memory(s->ass_lib, cur, len, NULL);
    } else {
        /* Top-aligned secondary subtitle */
        char* ass_buf = convert_srt_vtt_to_ass(cur, s->default_font, 0xFFFFA0, 96.0);
        if (ass_buf) {
            /* Change Alignment from 2 (bottom-center) to 8 (top-center) */
            char* st = strstr(ass_buf, ",1,2.5,1.2,2,40,40,");
            if (st) st[11] = '8';
            s->sec_track = ass_read_memory(s->ass_lib, ass_buf, strlen(ass_buf), NULL);
            free(ass_buf);
        }
    }
    int ok = (s->sec_track && s->sec_track->n_events > 0) ? 1 : 0;
    LeaveCriticalSection(&s->lock);
    free(data);
    return ok ? 0 : -1;
}

void sub_osd_set_secondary_visibility(SubOsdCtx* s, int vis) { if (s) s->sec_visible = vis ? 1 : 0; }
int  sub_osd_get_secondary_visibility(SubOsdCtx* s) { return s ? s->sec_visible : 0; }

int sub_osd_overlay_add_file(SubOsdCtx* s, int id, int x, int y, const char* utf8_file,
                             int64_t offset, const char* fmt, int w, int h, int stride) {
    if (!s || !utf8_file || !*utf8_file || w <= 0 || h <= 0) return -1;
    if (stride <= 0) stride = w * 4;
    wchar_t wp[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8_file, -1, wp, 1024)) return -1;
    FILE* fp = _wfopen(wp, L"rb");
    if (!fp) return -1;
    if (offset > 0) _fseeki64(fp, offset, SEEK_SET);
    size_t raw_sz = (size_t)stride * (size_t)h;
    uint8_t* raw = (uint8_t*)malloc(raw_sz);
    if (!raw) { fclose(fp); return -1; }
    size_t got = fread(raw, 1, raw_sz, fp);
    fclose(fp);
    if (got < (size_t)(w * 4)) { free(raw); return -1; }

    uint8_t* bgra = (uint8_t*)malloc((size_t)w * (size_t)h * 4);
    if (!bgra) { free(raw); return -1; }
    int is_bgr0 = (fmt && _stricmp(fmt, "bgr0") == 0);
    int is_rgba = (fmt && (_stricmp(fmt, "rgba") == 0 || _stricmp(fmt, "rgb0") == 0));
    int force_opaque = is_bgr0 || (fmt && _stricmp(fmt, "rgb0") == 0);
    for (int row = 0; row < h; row++) {
        const uint8_t* sp = raw + (size_t)row * (size_t)stride;
        uint8_t* dp = bgra + (size_t)row * (size_t)w * 4;
        for (int col = 0; col < w; col++) {
            if (is_rgba) {
                dp[col*4 + 0] = sp[col*4 + 2];
                dp[col*4 + 1] = sp[col*4 + 1];
                dp[col*4 + 2] = sp[col*4 + 0];
                dp[col*4 + 3] = force_opaque ? 255 : sp[col*4 + 3];
            } else {
                dp[col*4 + 0] = sp[col*4 + 0];
                dp[col*4 + 1] = sp[col*4 + 1];
                dp[col*4 + 2] = sp[col*4 + 2];
                dp[col*4 + 3] = force_opaque ? 255 : sp[col*4 + 3];
            }
        }
    }
    free(raw);

    EnterCriticalSection(&s->lock);
    int slot = -1;
    for (int i = 0; i < MAX_RAW_OVERLAYS; i++) if (s->overlays[i].active && s->overlays[i].id == id) { slot = i; break; }
    if (slot < 0) for (int i = 0; i < MAX_RAW_OVERLAYS; i++) if (!s->overlays[i].active) { slot = i; break; }
    if (slot < 0) { LeaveCriticalSection(&s->lock); free(bgra); return -1; }
    free(s->overlays[slot].bgra);
    s->overlays[slot].active = 1;
    s->overlays[slot].id = id;
    s->overlays[slot].x = x; s->overlays[slot].y = y;
    s->overlays[slot].w = w; s->overlays[slot].h = h;
    s->overlays[slot].bgra = bgra;
    LeaveCriticalSection(&s->lock);
    return 0;
}

int sub_osd_overlay_remove(SubOsdCtx* s, int id) {
    if (!s) return -1;
    EnterCriticalSection(&s->lock);
    for (int i = 0; i < MAX_RAW_OVERLAYS; i++) {
        if (s->overlays[i].active && s->overlays[i].id == id) {
            s->overlays[i].active = 0;
            free(s->overlays[i].bgra);
            s->overlays[i].bgra = NULL;
        }
    }
    LeaveCriticalSection(&s->lock);
    return 0;
}

int sub_osd_get_overlay_count(SubOsdCtx* s) {
    if (!s) return 0;
    int c = 0;
    EnterCriticalSection(&s->lock);
    for (int i = 0; i < MAX_RAW_OVERLAYS; i++) if (s->overlays[i].active) c++;
    LeaveCriticalSection(&s->lock);
    return c;
}

int sub_osd_get_ext_count(SubOsdCtx* s) {
    return (s && s->ext_track) ? s->ext_track->n_events : 0;
}

void sub_osd_push_bitmap(SubOsdCtx* s, double start_sec, double end_sec,
                         int x, int y, int w, int h, int ref_w, int ref_h,
                         const uint8_t* bgra_pixels) {
    if (!s || !bgra_pixels || w <= 0 || h <= 0) return;
    if (end_sec <= start_sec) end_sec = start_sec + 4.0;
    size_t sz = (size_t)w * (size_t)h * 4;
    uint8_t* copy = (uint8_t*)malloc(sz);
    if (!copy) return;
    memcpy(copy, bgra_pixels, sz);

    EnterCriticalSection(&s->lock);
    int idx = s->bmp_write % MAX_BMP_CUES;
    s->bmp_write = (idx + 1) % MAX_BMP_CUES;
    if (s->bmp_cues[idx].bgra) free(s->bmp_cues[idx].bgra);
    s->bmp_cues[idx].start_sec = start_sec;
    s->bmp_cues[idx].end_sec   = end_sec;
    s->bmp_cues[idx].x = x; s->bmp_cues[idx].y = y;
    s->bmp_cues[idx].w = w; s->bmp_cues[idx].h = h;
    s->bmp_cues[idx].ref_w = ref_w > 0 ? ref_w : w;
    s->bmp_cues[idx].ref_h = ref_h > 0 ? ref_h : h;
    s->bmp_cues[idx].bgra = copy;
    LeaveCriticalSection(&s->lock);
}

void sub_osd_show_text(SubOsdCtx* s, const char* utf8_text, int duration_ms) {
    if (!s) return;
    EnterCriticalSection(&s->lock);
    if (!utf8_text || !*utf8_text) {
        s->osd_text[0] = '\0';
        s->osd_expire_ms = 0;
    } else {
        strncpy(s->osd_text, utf8_text, sizeof(s->osd_text) - 1);
        s->osd_text[sizeof(s->osd_text) - 1] = '\0';
        if (duration_ms <= 0) duration_ms = 1500;
        s->osd_expire_ms = GetTickCount64() + (uint64_t)duration_ms;
    }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_set_stats_text(SubOsdCtx* s, const char* utf8_stats) {
    if (!s) return;
    EnterCriticalSection(&s->lock);
    if (!utf8_stats || !*utf8_stats) s->stats_text[0] = '\0';
    else {
        strncpy(s->stats_text, utf8_stats, sizeof(s->stats_text) - 1);
        s->stats_text[sizeof(s->stats_text) - 1] = '\0';
    }
    LeaveCriticalSection(&s->lock);
}

void   sub_osd_set_osd_level(SubOsdCtx* s, int level) { if (s) s->osd_level = level; }
int    sub_osd_get_osd_level(SubOsdCtx* s) { return s ? s->osd_level : 0; }
void   sub_osd_set_visibility(SubOsdCtx* s, int vis) { if (s) s->visible = vis ? 1 : 0; }
int    sub_osd_get_visibility(SubOsdCtx* s) { return s ? s->visible : 0; }
void   sub_osd_set_delay(SubOsdCtx* s, double d) { if (s) s->delay_sec = d; }
double sub_osd_get_delay(SubOsdCtx* s) { return s ? s->delay_sec : 0.0; }
void   sub_osd_set_scale(SubOsdCtx* s, double sc) { if (s) { if (sc < 0.2) sc = 0.2; if (sc > 4.0) sc = 4.0; s->scale = sc; } }
double sub_osd_get_scale(SubOsdCtx* s) { return s ? s->scale : 1.0; }
void   sub_osd_set_pos(SubOsdCtx* s, double pct) { if (s) { if (pct < 5.0) pct = 5.0; if (pct > 100.0) pct = 100.0; s->pos_pct = pct; } }
double sub_osd_get_pos(SubOsdCtx* s) { return s ? s->pos_pct : 93.0; }
void   sub_osd_set_color(SubOsdCtx* s, uint32_t rgb) { if (s) s->color_rgb = rgb & 0xFFFFFF; }
void   sub_osd_set_font(SubOsdCtx* s, const char* font_name) {
    if (!s || !font_name || !*font_name) return;
    EnterCriticalSection(&s->lock);
    strncpy(s->default_font, font_name, sizeof(s->default_font) - 1);
    s->default_font[sizeof(s->default_font) - 1] = '\0';
    if (s->ass_ren) ass_set_fonts(s->ass_ren, NULL, s->default_font, ASS_FONTPROVIDER_DIRECTWRITE, NULL, 1);
    LeaveCriticalSection(&s->lock);
}

void sub_osd_set_lua_ass(SubOsdCtx* s, int res_x, int res_y, const char* ass_events) {
    if (!s || !s->ass_lib) return;
    EnterCriticalSection(&s->lock);
    if (s->lua_ass_track) { ass_free_track(s->lua_ass_track); s->lua_ass_track = NULL; }
    if (ass_events && *ass_events) {
        if (res_x <= 0) res_x = 1280;
        if (res_y <= 0) res_y = 720;
        s->lua_ass_track = ass_new_track(s->ass_lib);
        if (s->lua_ass_track) {
            char hdr[512];
            snprintf(hdr, sizeof(hdr),
                "[Script Info]\nScriptType: v4.00+\nPlayResX: %d\nPlayResY: %d\n"
                "[V4+ Styles]\nFormat: Name,Fontname,Fontsize,PrimaryColour,SecondaryColour,OutlineColour,BackColour,Bold,Italic,Underline,StrikeOut,ScaleX,ScaleY,Spacing,Angle,BorderStyle,Outline,Shadow,Alignment,MarginL,MarginR,MarginV,Encoding\n"
                "Style: Default,Segoe UI,36,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,2,0,7,0,0,0,1\n"
                "[Events]\nFormat: Layer,Start,End,Style,Name,MarginL,MarginR,MarginV,Effect,Text\n",
                res_x, res_y);
            ass_process_data(s->lua_ass_track, hdr, (int)strlen(hdr));
            const char* p = ass_events;
            while (*p) {
                const char* nl = strchr(p, '\n');
                size_t len = nl ? (size_t)(nl - p) : strlen(p);
                if (len > 0) {
                    char* line = (char*)malloc(len + 64);
                    if (line) {
                        snprintf(line, len + 64, "Dialogue: 0,0:00:00.00,9:59:59.00,Default,,0,0,0,,%.*s\n", (int)len, p);
                        ass_process_data(s->lua_ass_track, line, (int)strlen(line));
                        free(line);
                    }
                }
                if (!nl) break;
                p = nl + 1;
            }
        }
    }
    LeaveCriticalSection(&s->lock);
}

void sub_osd_composite_bgra(SubOsdCtx* s, uint8_t* bgra, int w, int h, int stride, double pts_sec) {
    if (!s || !bgra || w < 16 || h < 16) return;

    EnterCriticalSection(&s->lock);

    /* 1. Render libass 0.17.4 vector/styled/animated subtitles (external ASS/SRT/VTT or embedded ASS/SRT) */
    if (s->visible && s->ass_ren) {
        ASS_Track* track = s->ext_track ? s->ext_track : s->emb_track;
        if (track) {
            if (s->last_w != w || s->last_h != h) {
                ass_set_frame_size(s->ass_ren, w, h);
                ass_set_storage_size(s->ass_ren, w, h);
                s->last_w = w;
                s->last_h = h;
            }
            ass_set_font_scale(s->ass_ren, s->scale);
            long long now_ms = (long long)((pts_sec - s->delay_sec) * 1000.0);
            if (now_ms < 0) now_ms = 0;
            int changed = 0;
            ASS_Image* img = ass_render_frame(s->ass_ren, track, now_ms, &changed);
            if (img) blend_ass_images(img, bgra, w, h, stride);
        }

        /* 2. Render PGS / VobSub Bitmap Subtitles */
        double t = pts_sec - s->delay_sec;
        for (int i = 0; i < MAX_BMP_CUES; i++) {
            BmpCue* b = &s->bmp_cues[i];
            if (!b->bgra || t < b->start_sec || t > b->end_sec) continue;
            for (int sy = 0; sy < b->h; sy++) {
                int dy = b->y + sy;
                if (dy < 0 || dy >= h) continue;
                uint8_t* drow = bgra + dy * stride;
                const uint8_t* srow = b->bgra + sy * b->w * 4;
                for (int sx = 0; sx < b->w; sx++) {
                    int dx = b->x + sx;
                    if (dx < 0 || dx >= w) continue;
                    uint32_t a = srow[sx * 4 + 3];
                    if (a == 0) continue;
                    uint32_t inv = 255 - a;
                    uint8_t* px = drow + dx * 4;
                    px[0] = (uint8_t)((srow[sx * 4 + 0] * a + px[0] * inv) >> 8);
                    px[1] = (uint8_t)((srow[sx * 4 + 1] * a + px[1] * inv) >> 8);
                    px[2] = (uint8_t)((srow[sx * 4 + 2] * a + px[2] * inv) >> 8);
                }
            }
        }
    }

    /* 2b. Render Secondary Subtitle Track (secondary-sid, top-aligned) */
    if (s->sec_visible && s->sec_track && s->ass_ren) {
        if (s->last_w != w || s->last_h != h) {
            ass_set_frame_size(s->ass_ren, w, h);
            ass_set_storage_size(s->ass_ren, w, h);
            s->last_w = w; s->last_h = h;
        }
        ass_set_font_scale(s->ass_ren, s->scale);
        long long now_ms = (long long)((pts_sec - s->delay_sec) * 1000.0);
        if (now_ms < 0) now_ms = 0;
        int changed = 0;
        ASS_Image* img = ass_render_frame(s->ass_ren, s->sec_track, now_ms, &changed);
        if (img) blend_ass_images(img, bgra, w, h, stride);
    }

    /* 2c. Render Raw BGRA/BGR0 Overlays (overlay-add) */
    for (int i = 0; i < MAX_RAW_OVERLAYS; i++) {
        RawOverlaySlot* ov = &s->overlays[i];
        if (!ov->active || !ov->bgra) continue;
        for (int sy = 0; sy < ov->h; sy++) {
            int dy = ov->y + sy;
            if (dy < 0 || dy >= h) continue;
            uint8_t* drow = bgra + dy * stride;
            const uint8_t* srow = ov->bgra + (size_t)sy * (size_t)ov->w * 4;
            for (int sx = 0; sx < ov->w; sx++) {
                int dx = ov->x + sx;
                if (dx < 0 || dx >= w) continue;
                uint32_t a = srow[sx * 4 + 3];
                if (a == 0) continue;
                uint32_t inv = 255 - a;
                uint8_t* px = drow + dx * 4;
                px[0] = (uint8_t)((srow[sx * 4 + 0] * a + px[0] * inv) / 255);
                px[1] = (uint8_t)((srow[sx * 4 + 1] * a + px[1] * inv) / 255);
                px[2] = (uint8_t)((srow[sx * 4 + 2] * a + px[2] * inv) / 255);
                px[3] = 255;
            }
        }
    }

    /* 2d. Render Lua ASS Overlay (mp.set_osd_ass / mp.create_osd_overlay) */
    if (s->lua_ass_track && s->ass_ren) {
        if (s->last_w != w || s->last_h != h) {
            ass_set_frame_size(s->ass_ren, w, h);
            ass_set_storage_size(s->ass_ren, w, h);
            s->last_w = w;
            s->last_h = h;
        }
        int changed = 0;
        ASS_Image* img = ass_render_frame(s->ass_ren, s->lua_ass_track, 1000, &changed);
        if (img) blend_ass_images(img, bgra, w, h, stride);
    }

    /* 3. Render OSD Message / Stats HUD */
    if (s->stats_text[0]) {
        int fp = (int)((double)h * 0.036);
        if (fp < 13) fp = 13;
        if (fp > 28) fp = 28;
        draw_osd_pill(s, bgra, w, h, stride, s->stats_text, fp, 18, 18);
    } else if (s->osd_level > 0 && s->osd_text[0]) {
        if (GetTickCount64() <= s->osd_expire_ms) {
            int fp = (int)((double)h * 0.045);
            if (fp < 14) fp = 14;
            if (fp > 48) fp = 48;
            draw_osd_pill(s, bgra, w, h, stride, s->osd_text, fp, 18, 18);
        } else {
            s->osd_text[0] = '\0';
        }
    }

    LeaveCriticalSection(&s->lock);
}
