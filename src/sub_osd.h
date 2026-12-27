#ifndef PUREPLAYER_SUB_OSD_H
#define PUREPLAYER_SUB_OSD_H

#include <stdint.h>
#include <stddef.h>

typedef struct SubOsdCtx SubOsdCtx;

SubOsdCtx* sub_osd_create(void);
void       sub_osd_destroy(SubOsdCtx* s);
void       sub_osd_clear_embedded(SubOsdCtx* s);
void       sub_osd_clear_external(SubOsdCtx* s);

/* Embedded MKV fonts & embedded ASS codec_private (for full libass 0.17.4 rendering!) */
void       sub_osd_add_font(SubOsdCtx* s, const char* name, const char* data, int data_size);
void       sub_osd_init_embedded_ass(SubOsdCtx* s, const char* extradata, int extradata_size);
void       sub_osd_push_ass_chunk(SubOsdCtx* s, double start_sec, double end_sec, const char* ass_line);

/* External subtitle loading (.ass, .ssa, .srt, .vtt -> rendered via libass!) */
int        sub_osd_load_file(SubOsdCtx* s, const char* utf8_path);
int        sub_osd_reload_external(SubOsdCtx* s);
int        sub_osd_get_ext_count(SubOsdCtx* s);

/* Secondary Subtitle Track (secondary-sid, rendered at top of frame like mpv!) */
void       sub_osd_clear_secondary(SubOsdCtx* s);
void       sub_osd_init_secondary_ass(SubOsdCtx* s, const char* extradata, int extradata_size);
void       sub_osd_push_secondary_ass_chunk(SubOsdCtx* s, double start_sec, double end_sec, const char* ass_line);
void       sub_osd_push_secondary_text(SubOsdCtx* s, double start_sec, double end_sec, const char* utf8_text);
int        sub_osd_load_secondary_file(SubOsdCtx* s, const char* utf8_path);
void       sub_osd_set_secondary_visibility(SubOsdCtx* s, int visible);
int        sub_osd_get_secondary_visibility(SubOsdCtx* s);

/* Raw BGRA/BGR0 Overlays (mpv overlay-add / overlay-remove commands!) */
int        sub_osd_overlay_add_file(SubOsdCtx* s, int id, int x, int y, const char* utf8_file,
                                    int64_t offset, const char* fmt, int w, int h, int stride);
int        sub_osd_overlay_remove(SubOsdCtx* s, int id);
int        sub_osd_get_overlay_count(SubOsdCtx* s);

/* Embedded plain text & bitmap subtitles (PGS / VobSub) */
void       sub_osd_push_text(SubOsdCtx* s, double start_sec, double end_sec, const char* utf8_text);
void       sub_osd_push_bitmap(SubOsdCtx* s, double start_sec, double end_sec,
                               int x, int y, int w, int h, int ref_w, int ref_h,
                               const uint8_t* bgra_pixels);

/* OSD overlay text, Lua ASS overlays (mp.set_osd_ass) & stats HUD */
void       sub_osd_show_text(SubOsdCtx* s, const char* utf8_text, int duration_ms);
void       sub_osd_set_lua_ass(SubOsdCtx* s, int res_x, int res_y, const char* ass_events);
void       sub_osd_set_stats_text(SubOsdCtx* s, const char* utf8_stats);
void       sub_osd_set_osd_level(SubOsdCtx* s, int level);
int        sub_osd_get_osd_level(SubOsdCtx* s);

/* Subtitle rendering options */
void       sub_osd_set_visibility(SubOsdCtx* s, int visible);
int        sub_osd_get_visibility(SubOsdCtx* s);
void       sub_osd_set_delay(SubOsdCtx* s, double delay_sec);
double     sub_osd_get_delay(SubOsdCtx* s);
void       sub_osd_set_scale(SubOsdCtx* s, double scale);
double     sub_osd_get_scale(SubOsdCtx* s);
void       sub_osd_set_pos(SubOsdCtx* s, double pos_pct);
double     sub_osd_get_pos(SubOsdCtx* s);
void       sub_osd_set_color(SubOsdCtx* s, uint32_t rgb);
void       sub_osd_set_font(SubOsdCtx* s, const char* font_name);

/* Alpha-blend active libass subtitles, PGS/VobSub bitmaps & OSD onto top-down BGRA32 video frame */
void       sub_osd_composite_bgra(SubOsdCtx* s, uint8_t* bgra, int w, int h, int stride, double pts_sec);

#endif
