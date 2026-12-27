/*
 * PurePlayer.dll - Full Static FFmpeg 9.1 Decoder + D3D11VA HWDec + libavfilter
 * (vf/af) + Embedded Subtitles (Text/ASS/PGS/VobSub) + Chapters + Metadata Bridge
 */

#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/dovi_meta.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>

#include "sub_osd.h"
#include "stream_sources.h"
#include "placebo_renderer.h"
#include "audio_ex.h"

extern double pp_get_position(void* ctx);
extern double pp_get_duration(void* ctx);
extern int    pp_get_state(void* ctx);
extern double pp_get_volume(void* ctx);
extern int    pp_get_mute(void* ctx);

/* Thread-local context passed cleanly from mpv_full.c into ff_open() */
static __thread StreamRegistry* tl_stream_reg = NULL;
static __thread void*           tl_d3d11_dev  = NULL;
static __thread double          tl_mf_fps     = 25.0;

void ff_set_open_context(StreamRegistry* reg, void* shared_d3d11_dev) {
    tl_stream_reg = reg;
    tl_d3d11_dev  = shared_d3d11_dev;
}

void ff_set_open_mf_fps(double fps) {
    tl_mf_fps = fps > 0.01 ? fps : 25.0;
}

#define FF_MAX_TRACKS    16
#define FF_MAX_PKT_QUEUE 512

typedef struct PktNode {
    AVPacket* pkt;
    struct PktNode* next;
} PktNode;

typedef struct PktQueue {
    PktNode* head;
    PktNode* tail;
    int count;
} PktQueue;

/* Must match FFI_* offsets in src\ff_decoder.asm (48 bytes) */
typedef struct FFMediaInfo {
    int32_t  has_video;
    int32_t  has_audio;
    uint32_t video_w;
    uint32_t video_h;
    uint32_t audio_rate;
    uint32_t audio_channels;
    uint32_t video_track_count;
    uint32_t audio_track_count;
    double   video_fps;
    double   duration_sec;
} FFMediaInfo;

typedef struct FFDecoder {
    AVFormatContext* fmt;
    AVCodecContext*  vdec;
    AVCodecContext*  adec;
    AVCodecContext*  sdec;
    AVCodecContext*  sdec2; /* secondary-sid decoder */
    struct SwsContext* sws;
    SwrContext*      swr;

    /* External audio-add & video-add auxiliary tracks */
    AVFormatContext* ext_afmt;
    AVCodecContext*  ext_adec;
    SwrContext*      ext_swr;
    int              ext_astream_idx;
    int              ext_a_active;
    char             ext_a_path[512];

    AVFormatContext* ext_vfmt;
    AVCodecContext*  ext_vdec;
    int              ext_vstream_idx;
    int              ext_v_active;
    char             ext_v_path[512];

    /* Multi-Backend Hardware Decoding (D3D11VA / DXVA2 / NVDEC-CUDA / Vulkan Video) */
    AVBufferRef*     hw_device_ctx;
    enum AVPixelFormat hw_pix_fmt;
    int              hwdec_mode;      /* 0=no, 1=auto, 2=d3d11va, 3=dxva2, 4=nvdec/cuda, 5=vulkan */
    int              hwdec_active;    /* 1 if actively decoding via HW */
    char             hwdec_current[32]; /* "no","d3d11va","dxva2","nvdec","vulkan" */

    /* Pro-frame HDR10 / HLG / Dolby Vision Metadata */
    int              video_bit_depth;
    double           hdr_min_luma;
    double           hdr_max_luma;
    double           hdr_max_cll;
    double           hdr_max_fall;
    int              hdr_has_dovi;
    int              hdr_dovi_profile;

    /* libavfilter Video & Audio Filter Graphs */
    AVFilterGraph*   vf_graph;
    AVFilterContext* vf_src;
    AVFilterContext* vf_sink;
    char             vf_desc[512];
    int              vf_src_w, vf_src_h, vf_src_fmt;

    AVFilterGraph*   af_graph;
    AVFilterContext* af_src;
    AVFilterContext* af_sink;
    char             af_desc[512];
    int              af_src_rate, af_src_fmt, af_src_ch;

    AVFrame*         vframe;
    AVFrame*         sw_frame;
    AVFrame*         vf_frame;
    AVFrame*         aframe;
    AVFrame*         af_frame;

    int video_streams[FF_MAX_TRACKS];
    int audio_streams[FF_MAX_TRACKS];
    int sub_streams[FF_MAX_TRACKS];
    int video_track_count;
    int audio_track_count;
    int sub_track_count;
    int cur_video_track;
    int cur_audio_track;
    int cur_sub_track;
    int cur_sub2_track;
    int vstream_idx;
    int astream_idx;
    int sstream_idx;
    int sstream2_idx;

    int video_w;
    int video_h;
    double video_fps;
    int audio_rate;
    int audio_channels;
    double duration_sec;
    int hdr_mode; /* 0=SDR, 1=PQ (ST.2084), 2=HLG */

    int demux_eof;
    int video_eof;
    int audio_eof;

    PktQueue vq;
    PktQueue aq;

    float* audio_out_buf;
    int    audio_out_cap_frames;

    SubOsdCtx*          sub_osd; /* borrowed pointer from player_ext */
    CustomStreamHandle* custom_stream;
    char                temp_concat_file[1024];
    void*               shared_d3d11_dev;
    CRITICAL_SECTION    last_frame_lock;
    AVFrame*            last_video_frame; /* Zero-Copy D3D11VA or YUV/HDR/Dolby-Vision AVFrame for libplacebo! */
    OscState*           osc;
    void*               osc_player_ctx;
    AudioExCtx*         audio_ex;
} FFDecoder;

static void pq_push(PktQueue* q, AVPacket* pkt) {
    PktNode* n = (PktNode*)malloc(sizeof(PktNode));
    if (!n) { av_packet_free(&pkt); return; }
    n->pkt = pkt;
    n->next = NULL;
    if (q->tail) q->tail->next = n;
    else q->head = n;
    q->tail = n;
    q->count++;
}

static AVPacket* pq_pop(PktQueue* q) {
    if (!q->head) return NULL;
    PktNode* n = q->head;
    AVPacket* pkt = n->pkt;
    q->head = n->next;
    if (!q->head) q->tail = NULL;
    q->count--;
    free(n);
    return pkt;
}

static void pq_clear(PktQueue* q) {
    AVPacket* pkt;
    while ((pkt = pq_pop(q)) != NULL) av_packet_free(&pkt);
}

static enum AVPixelFormat get_hw_format_cb(AVCodecContext* ctx, const enum AVPixelFormat* pix_fmts) {
    FFDecoder* d = (FFDecoder*)ctx->opaque;
    for (const enum AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; p++) {
        if (*p == d->hw_pix_fmt) return *p;
    }
    /* Graceful fallback to software pixel format */
    d->hwdec_active = 0;
    return pix_fmts[0];
}

static void free_vf_graph(FFDecoder* d) {
    if (d->vf_graph) {
        avfilter_graph_free(&d->vf_graph);
        d->vf_src = NULL;
        d->vf_sink = NULL;
    }
}

static void free_af_graph(FFDecoder* d) {
    if (d->af_graph) {
        avfilter_graph_free(&d->af_graph);
        d->af_src = NULL;
        d->af_sink = NULL;
    }
}

static int rebuild_vf_graph(FFDecoder* d, int w, int h, enum AVPixelFormat fmt) {
    free_vf_graph(d);
    if (!d->vf_desc[0]) return 0;

    AVFilterGraph* g = avfilter_graph_alloc();
    if (!g) return -1;

    const AVFilter* buf_src  = avfilter_get_by_name("buffer");
    const AVFilter* buf_sink = avfilter_get_by_name("buffersink");
    AVFilterInOut* outputs = avfilter_inout_alloc();
    AVFilterInOut* inputs  = avfilter_inout_alloc();
    AVStream* st = d->fmt->streams[d->vstream_idx];

    char args[256];
    snprintf(args, sizeof(args),
             "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=1/1",
             w, h, (int)fmt,
             st->time_base.num > 0 ? st->time_base.num : 1,
             st->time_base.den > 0 ? st->time_base.den : 1000);

    AVFilterContext *src_ctx = NULL, *sink_ctx = NULL;
    int rc = avfilter_graph_create_filter(&src_ctx, buf_src, "in", args, NULL, g);
    if (rc >= 0) rc = avfilter_graph_create_filter(&sink_ctx, buf_sink, "out", NULL, NULL, g);
    if (rc >= 0 && outputs && inputs) {
        outputs->name = av_strdup("in");
        outputs->filter_ctx = src_ctx;
        outputs->pad_idx = 0;
        outputs->next = NULL;

        inputs->name = av_strdup("out");
        inputs->filter_ctx = sink_ctx;
        inputs->pad_idx = 0;
        inputs->next = NULL;

        rc = avfilter_graph_parse_ptr(g, d->vf_desc, &inputs, &outputs, NULL);
        if (rc >= 0) rc = avfilter_graph_config(g, NULL);
    }

    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);

    if (rc < 0) {
        avfilter_graph_free(&g);
        return -1;
    }

    d->vf_graph = g;
    d->vf_src = src_ctx;
    d->vf_sink = sink_ctx;
    d->vf_src_w = w;
    d->vf_src_h = h;
    d->vf_src_fmt = (int)fmt;
    return 0;
}

static int rebuild_af_graph(FFDecoder* d, int sr, enum AVSampleFormat fmt, const AVChannelLayout* ch_layout) {
    free_af_graph(d);
    if (!d->af_desc[0]) return 0;

    AVFilterGraph* g = avfilter_graph_alloc();
    if (!g) return -1;

    const AVFilter* abuf_src  = avfilter_get_by_name("abuffer");
    const AVFilter* abuf_sink = avfilter_get_by_name("abuffersink");
    AVFilterInOut* outputs = avfilter_inout_alloc();
    AVFilterInOut* inputs  = avfilter_inout_alloc();

    char ch_buf[64];
    av_channel_layout_describe(ch_layout, ch_buf, sizeof(ch_buf));
    char args[256];
    snprintf(args, sizeof(args),
             "time_base=1/%d:sample_rate=%d:sample_fmt=%s:channel_layout=%s",
             sr, sr, av_get_sample_fmt_name(fmt), ch_buf);

    AVFilterContext *src_ctx = NULL, *sink_ctx = NULL;
    int rc = avfilter_graph_create_filter(&src_ctx, abuf_src, "in", args, NULL, g);
    if (rc >= 0) rc = avfilter_graph_create_filter(&sink_ctx, abuf_sink, "out", NULL, NULL, g);
    if (rc >= 0 && outputs && inputs) {
        outputs->name = av_strdup("in");
        outputs->filter_ctx = src_ctx;
        outputs->pad_idx = 0;
        outputs->next = NULL;

        inputs->name = av_strdup("out");
        inputs->filter_ctx = sink_ctx;
        inputs->pad_idx = 0;
        inputs->next = NULL;

        rc = avfilter_graph_parse_ptr(g, d->af_desc, &inputs, &outputs, NULL);
        if (rc >= 0) rc = avfilter_graph_config(g, NULL);
    }

    avfilter_inout_free(&inputs);
    avfilter_inout_free(&outputs);

    if (rc < 0) {
        avfilter_graph_free(&g);
        return -1;
    }

    d->af_graph = g;
    d->af_src = src_ctx;
    d->af_sink = sink_ctx;
    d->af_src_rate = sr;
    d->af_src_fmt = (int)fmt;
    d->af_src_ch = ch_layout->nb_channels;
    return 0;
}

static const char* hwtype_to_name(enum AVHWDeviceType t) {
    switch (t) {
        case AV_HWDEVICE_TYPE_D3D11VA: return "d3d11va";
        case AV_HWDEVICE_TYPE_DXVA2:   return "dxva2";
        case AV_HWDEVICE_TYPE_CUDA:    return "nvdec";
        case AV_HWDEVICE_TYPE_VULKAN:  return "vulkan";
        default: return "no";
    }
}

static int try_init_hwdec_type(FFDecoder* d, const AVCodec* codec, AVCodecContext* ctx, enum AVHWDeviceType want) {
    for (int i = 0; ; i++) {
        const AVCodecHWConfig* cfg = avcodec_get_hw_config(codec, i);
        if (!cfg) break;
        if ((cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && cfg->device_type == want) {
            int created = 0;
            if (want == AV_HWDEVICE_TYPE_D3D11VA && d->shared_d3d11_dev) {
                /* Share libplacebo's exact ID3D11Device for ZERO-COPY D3D11VA (NV12 & 10-bit P010!) */
                AVBufferRef* ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
                if (ref) {
                    AVHWDeviceContext* hwctx = (AVHWDeviceContext*)ref->data;
                    AVD3D11VADeviceContext* d3dctx = (AVD3D11VADeviceContext*)hwctx->hwctx;
                    d3dctx->device = (ID3D11Device*)d->shared_d3d11_dev;
                    ID3D11Device_AddRef(d3dctx->device);
                    if (av_hwdevice_ctx_init(ref) >= 0) { d->hw_device_ctx = ref; created = 1; }
                    else av_buffer_unref(&ref);
                }
            }
            if (!created && av_hwdevice_ctx_create(&d->hw_device_ctx, want, NULL, NULL, 0) >= 0) {
                created = 1;
            }
            if (created) {
                d->hw_pix_fmt = cfg->pix_fmt;
                ctx->hw_device_ctx = av_buffer_ref(d->hw_device_ctx);
                ctx->get_format = get_hw_format_cb;
                d->hwdec_active = 1;
                strncpy(d->hwdec_current, hwtype_to_name(want), sizeof(d->hwdec_current) - 1);
                return 1;
            }
            break;
        }
    }
    return 0;
}

static int open_video_decoder(FFDecoder* d, int track_idx) {
    if (d->vdec) avcodec_free_context(&d->vdec);
    if (d->hw_device_ctx) av_buffer_unref(&d->hw_device_ctx);
    if (d->sws) { sws_freeContext(d->sws); d->sws = NULL; }
    free_vf_graph(d);
    d->vstream_idx = -1;
    d->cur_video_track = -1;
    d->video_w = 0;
    d->video_h = 0;
    d->video_fps = 30.0;
    d->video_eof = 0;
    d->hwdec_active = 0;
    d->hw_pix_fmt = AV_PIX_FMT_NONE;
    strcpy(d->hwdec_current, "no");
    d->hdr_mode = 0;
    d->video_bit_depth = 8;
    d->hdr_min_luma = 0.0; d->hdr_max_luma = 0.0;
    d->hdr_max_cll = 0.0;  d->hdr_max_fall = 0.0;
    d->hdr_has_dovi = 0;   d->hdr_dovi_profile = 0;

    if (track_idx < 0 || track_idx >= d->video_track_count) return 0;

    int si = d->video_streams[track_idx];
    AVStream* st = d->fmt->streams[si];
    const AVCodec* codec = NULL;
    /* Prefer ultra-fast libdav1d decoder for AV1 when hwdec is off or fallback */
    if (st->codecpar->codec_id == AV_CODEC_ID_AV1 && d->hwdec_mode == 0) {
        codec = avcodec_find_decoder_by_name("libdav1d");
    }
    if (!codec && st->codecpar->codec_id == AV_CODEC_ID_AV1 && d->hwdec_mode <= 1) {
        codec = avcodec_find_decoder_by_name("libdav1d");
    }
    if (!codec) codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) return -1;

    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) return -1;
    if (avcodec_parameters_to_context(ctx, st->codecpar) < 0) {
        avcodec_free_context(&ctx);
        return -1;
    }
    ctx->opaque = d;
    ctx->thread_count = 0;

    /* Multi-HWDEC selection: 1=auto (D3D11VA->DXVA2->NVDEC->Vulkan), 2=d3d11va, 3=dxva2, 4=nvdec, 5=vulkan */
    if (d->hwdec_mode > 0) {
        if (d->hwdec_mode == 2)      try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_D3D11VA);
        else if (d->hwdec_mode == 3) try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_DXVA2);
        else if (d->hwdec_mode == 4) try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_CUDA);
        else if (d->hwdec_mode == 5) try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_VULKAN);
        else {
            if (!try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_D3D11VA))
                if (!try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_DXVA2))
                    if (!try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_CUDA))
                        try_init_hwdec_type(d, codec, ctx, AV_HWDEVICE_TYPE_VULKAN);
        }
    }

    if (avcodec_open2(ctx, codec, NULL) < 0) {
        /* Fallback cleanly without hwdec if GPU decoder rejected stream */
        if (d->hwdec_active) {
            avcodec_free_context(&ctx);
            av_buffer_unref(&d->hw_device_ctx);
            d->hwdec_active = 0;
            d->hw_pix_fmt = AV_PIX_FMT_NONE;
            strcpy(d->hwdec_current, "no");
            ctx = avcodec_alloc_context3(codec);
            if (!ctx || avcodec_parameters_to_context(ctx, st->codecpar) < 0 ||
                avcodec_open2(ctx, codec, NULL) < 0) {
                if (ctx) avcodec_free_context(&ctx);
                return -1;
            }
            ctx->thread_count = 0;
        } else {
            avcodec_free_context(&ctx);
            return -1;
        }
    }

    d->vdec = ctx;
    d->vstream_idx = si;
    d->cur_video_track = track_idx;
    d->video_w = ctx->width;
    d->video_h = ctx->height;

    const AVPixFmtDescriptor* pdesc = av_pix_fmt_desc_get((enum AVPixelFormat)st->codecpar->format);
    if (pdesc && pdesc->nb_components > 0) d->video_bit_depth = pdesc->comp[0].depth;

    if (st->codecpar->color_trc == AVCOL_TRC_SMPTE2084) d->hdr_mode = 1;
    else if (st->codecpar->color_trc == AVCOL_TRC_ARIB_STD_B67) d->hdr_mode = 2;

    /* Check stream-level HDR10 & Dolby Vision configuration side-data */
    const AVPacketSideData* psd_dovi = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                               st->codecpar->nb_coded_side_data,
                                                               AV_PKT_DATA_DOVI_CONF);
    if (psd_dovi && psd_dovi->size >= sizeof(AVDOVIDecoderConfigurationRecord)) {
        const AVDOVIDecoderConfigurationRecord* dc = (const AVDOVIDecoderConfigurationRecord*)psd_dovi->data;
        d->hdr_has_dovi = 1;
        d->hdr_dovi_profile = dc->dv_profile;
        d->hdr_mode = 3; /* Dolby Vision */
    }
    const AVPacketSideData* psd_mdm = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                              st->codecpar->nb_coded_side_data,
                                                              AV_PKT_DATA_MASTERING_DISPLAY_METADATA);
    if (psd_mdm && psd_mdm->size >= sizeof(AVMasteringDisplayMetadata)) {
        const AVMasteringDisplayMetadata* mdm = (const AVMasteringDisplayMetadata*)psd_mdm->data;
        if (mdm->has_luminance) {
            if (mdm->max_luminance.den > 0) d->hdr_max_luma = av_q2d(mdm->max_luminance);
            if (mdm->min_luminance.den > 0) d->hdr_min_luma = av_q2d(mdm->min_luminance);
        }
    }
    const AVPacketSideData* psd_cll = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                              st->codecpar->nb_coded_side_data,
                                                              AV_PKT_DATA_CONTENT_LIGHT_LEVEL);
    if (psd_cll && psd_cll->size >= sizeof(AVContentLightMetadata)) {
        const AVContentLightMetadata* cll = (const AVContentLightMetadata*)psd_cll->data;
        d->hdr_max_cll  = (double)cll->MaxCLL;
        d->hdr_max_fall = (double)cll->MaxFALL;
    }

    AVRational fr = av_guess_frame_rate(d->fmt, st, NULL);
    if (fr.num > 0 && fr.den > 0) {
        double fps = av_q2d(fr);
        if (fps > 1.0 && fps < 240.0) d->video_fps = fps;
    }
    return 0;
}

static int open_audio_decoder(FFDecoder* d, int track_idx) {
    if (d->adec) avcodec_free_context(&d->adec);
    if (d->swr) swr_free(&d->swr);
    free_af_graph(d);
    d->astream_idx = -1;
    d->cur_audio_track = -1;
    d->audio_rate = 0;
    d->audio_channels = 0;
    d->audio_eof = 0;

    if (track_idx < 0 || track_idx >= d->audio_track_count) return 0;

    int si = d->audio_streams[track_idx];
    AVStream* st = d->fmt->streams[si];
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) return -1;

    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) return -1;
    if (avcodec_parameters_to_context(ctx, st->codecpar) < 0 ||
        avcodec_open2(ctx, codec, NULL) < 0) {
        avcodec_free_context(&ctx);
        return -1;
    }

    int sr = ctx->sample_rate > 0 ? ctx->sample_rate : 48000;
    int ch = ctx->ch_layout.nb_channels;
    if (ch < 1) ch = 2;
    if (ch > 8) ch = 8;

    AVChannelLayout in_layout = ctx->ch_layout;
    AVChannelLayout fallback_in = {0};
    if (in_layout.nb_channels <= 0) {
        av_channel_layout_default(&fallback_in, ch);
        in_layout = fallback_in;
    }
    AVChannelLayout out_layout = {0};
    av_channel_layout_default(&out_layout, ch);

    SwrContext* swr = NULL;
    if (swr_alloc_set_opts2(&swr,
                            &out_layout, AV_SAMPLE_FMT_FLT, sr,
                            &in_layout, ctx->sample_fmt, sr,
                            0, NULL) < 0 || !swr || swr_init(swr) < 0) {
        if (swr) swr_free(&swr);
        av_channel_layout_uninit(&out_layout);
        if (fallback_in.nb_channels) av_channel_layout_uninit(&fallback_in);
        avcodec_free_context(&ctx);
        return -1;
    }
    av_channel_layout_uninit(&out_layout);
    if (fallback_in.nb_channels) av_channel_layout_uninit(&fallback_in);

    d->adec = ctx;
    d->swr = swr;
    d->astream_idx = si;
    d->cur_audio_track = track_idx;
    d->audio_rate = sr;
    d->audio_channels = ch;
    return 0;
}

static int open_sub_decoder(FFDecoder* d, int track_idx) {
    if (d->sdec) avcodec_free_context(&d->sdec);
    d->sstream_idx = -1;
    d->cur_sub_track = -1;
    if (d->sub_osd) sub_osd_clear_embedded(d->sub_osd);

    if (track_idx < 0 || track_idx >= d->sub_track_count) return 0;

    int si = d->sub_streams[track_idx];
    AVStream* st = d->fmt->streams[si];
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) return -1;

    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) return -1;
    if (avcodec_parameters_to_context(ctx, st->codecpar) < 0 ||
        avcodec_open2(ctx, codec, NULL) < 0) {
        avcodec_free_context(&ctx);
        return -1;
    }
    d->sdec = ctx;
    d->sstream_idx = si;
    d->cur_sub_track = track_idx;
    if (d->sub_osd && st->codecpar->extradata && st->codecpar->extradata_size > 0) {
        sub_osd_init_embedded_ass(d->sub_osd, (const char*)st->codecpar->extradata, st->codecpar->extradata_size);
    }
    return 0;
}

static void decode_embedded_sub_packet(FFDecoder* d, AVPacket* pkt) {
    if (!d->sdec || !d->sub_osd) return;
    AVSubtitle sub;
    int got_sub = 0;
    if (avcodec_decode_subtitle2(d->sdec, &sub, &got_sub, pkt) < 0 || !got_sub)
        return;

    AVStream* st = d->fmt->streams[d->sstream_idx];
    double base_pts = 0.0;
    if (pkt->pts != AV_NOPTS_VALUE) {
        int64_t st_start = (st->start_time != AV_NOPTS_VALUE) ? st->start_time : 0;
        base_pts = (double)(pkt->pts - st_start) * av_q2d(st->time_base);
    } else if (sub.pts != AV_NOPTS_VALUE) {
        base_pts = (double)sub.pts / (double)AV_TIME_BASE;
    }

    double t0 = base_pts + (double)sub.start_display_time / 1000.0;
    double dur = (double)(sub.end_display_time - sub.start_display_time) / 1000.0;
    if (dur <= 0.05 && pkt->duration > 0) dur = (double)pkt->duration * av_q2d(st->time_base);
    if (dur <= 0.05) dur = 4.0;
    double t1 = t0 + dur;

    for (unsigned i = 0; i < sub.num_rects; i++) {
        AVSubtitleRect* r = sub.rects[i];
        if (r->type == SUBTITLE_ASS && r->ass) {
            sub_osd_push_ass_chunk(d->sub_osd, t0, t1, r->ass);
        } else if (r->type == SUBTITLE_TEXT && r->text) {
            sub_osd_push_text(d->sub_osd, t0, t1, r->text);
        } else if (r->type == SUBTITLE_BITMAP && r->w > 0 && r->h > 0 && r->data[0] && r->data[1]) {
            /* Convert paletted bitmap (PGS / DVD VobSub) to BGRA32 */
            uint8_t* bgra = (uint8_t*)malloc((size_t)r->w * (size_t)r->h * 4);
            if (bgra) {
                const uint32_t* pal = (const uint32_t*)r->data[1];
                for (int y = 0; y < r->h; y++) {
                    const uint8_t* idx_row = r->data[0] + y * r->linesize[0];
                    uint8_t* out_row = bgra + y * r->w * 4;
                    for (int x = 0; x < r->w; x++) {
                        uint32_t c = pal[idx_row[x]]; /* 0xAARRGGBB */
                        out_row[x*4 + 0] = (uint8_t)(c & 0xFF);
                        out_row[x*4 + 1] = (uint8_t)((c >> 8) & 0xFF);
                        out_row[x*4 + 2] = (uint8_t)((c >> 16) & 0xFF);
                        out_row[x*4 + 3] = (uint8_t)((c >> 24) & 0xFF);
                    }
                }
                sub_osd_push_bitmap(d->sub_osd, t0, t1, r->x, r->y, r->w, r->h, d->video_w, d->video_h, bgra);
                free(bgra);
            }
        }
    }
    avsubtitle_free(&sub);
}

static int open_sub2_decoder(FFDecoder* d, int track_idx) {
    if (d->sdec2) avcodec_free_context(&d->sdec2);
    d->sstream2_idx = -1;
    d->cur_sub2_track = -1;
    if (d->sub_osd) sub_osd_clear_secondary(d->sub_osd);
    if (track_idx < 0 || track_idx >= d->sub_track_count) return 0;

    int si = d->sub_streams[track_idx];
    AVStream* st = d->fmt->streams[si];
    const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec) return -1;
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) return -1;
    if (avcodec_parameters_to_context(ctx, st->codecpar) < 0 || avcodec_open2(ctx, codec, NULL) < 0) {
        avcodec_free_context(&ctx); return -1;
    }
    d->sdec2 = ctx;
    d->sstream2_idx = si;
    d->cur_sub2_track = track_idx;
    if (d->sub_osd) {
        sub_osd_init_secondary_ass(d->sub_osd,
            (st->codecpar->extradata && st->codecpar->extradata_size > 0) ? (const char*)st->codecpar->extradata : NULL,
            st->codecpar->extradata_size);
    }
    return 0;
}

static void decode_secondary_sub_packet(FFDecoder* d, AVPacket* pkt) {
    if (!d->sdec2 || !d->sub_osd) return;
    AVSubtitle sub;
    int got_sub = 0;
    if (avcodec_decode_subtitle2(d->sdec2, &sub, &got_sub, pkt) < 0 || !got_sub) return;
    AVStream* st = d->fmt->streams[d->sstream2_idx];
    double base_pts = 0.0;
    if (pkt->pts != AV_NOPTS_VALUE) {
        int64_t st_start = (st->start_time != AV_NOPTS_VALUE) ? st->start_time : 0;
        base_pts = (double)(pkt->pts - st_start) * av_q2d(st->time_base);
    }
    double t0 = base_pts + (double)sub.start_display_time / 1000.0;
    double dur = (double)(sub.end_display_time - sub.start_display_time) / 1000.0;
    if (dur <= 0.05 && pkt->duration > 0) dur = (double)pkt->duration * av_q2d(st->time_base);
    if (dur <= 0.05) dur = 4.0;
    for (unsigned i = 0; i < sub.num_rects; i++) {
        AVSubtitleRect* r = sub.rects[i];
        if (r->type == SUBTITLE_ASS && r->ass) sub_osd_push_secondary_ass_chunk(d->sub_osd, t0, t0 + dur, r->ass);
        else if (r->type == SUBTITLE_TEXT && r->text) sub_osd_push_secondary_text(d->sub_osd, t0, t0 + dur, r->text);
    }
    avsubtitle_free(&sub);
}

static int demux_one_packet(FFDecoder* d) {
    if (d->demux_eof) return 0;
    AVPacket* pkt = av_packet_alloc();
    if (!pkt) return -1;

    int r = av_read_frame(d->fmt, pkt);
    if (r < 0) {
        av_packet_free(&pkt);
        d->demux_eof = 1;
        return 0;
    }

    if (pkt->stream_index == d->vstream_idx && d->vq.count < FF_MAX_PKT_QUEUE) {
        pq_push(&d->vq, pkt);
    } else if (pkt->stream_index == d->astream_idx && d->aq.count < FF_MAX_PKT_QUEUE) {
        pq_push(&d->aq, pkt);
    } else {
        if (pkt->stream_index == d->sstream_idx && d->sdec) decode_embedded_sub_packet(d, pkt);
        if (pkt->stream_index == d->sstream2_idx && d->sdec2) decode_secondary_sub_packet(d, pkt);
        av_packet_free(&pkt);
    }
    return 1;
}

/* ============================================================================
 * Public C-ABI called from FASM x64 & mpv_full.c
 * ============================================================================ */

FFDecoder* ff_open(const char* utf8_path, FFMediaInfo* out_info) {
    if (!utf8_path || !*utf8_path) return NULL;
    av_log_set_level(AV_LOG_QUIET);

    FFDecoder* d = (FFDecoder*)calloc(1, sizeof(FFDecoder));
    if (!d) return NULL;
    InitializeCriticalSection(&d->last_frame_lock);
    d->vstream_idx = -1;
    d->astream_idx = -1;
    d->sstream_idx = -1;
    d->sstream2_idx = -1;
    d->ext_astream_idx = -1;
    d->ext_vstream_idx = -1;
    d->cur_video_track = -1;
    d->cur_audio_track = -1;
    d->cur_sub_track = -1;
    d->cur_sub2_track = -1;
    d->hwdec_mode = 1; /* auto D3D11VA->DXVA2->NVDEC->Vulkan with CPU fallback */
    strcpy(d->hwdec_current, "no");
    d->video_bit_depth = 8;
    d->shared_d3d11_dev = tl_d3d11_dev;

    /* Resolve smb:// (Windows UNC), edl:// (ffconcat) and mf:// (image sequence ffconcat) */
    char resolved_uri[1024] = {0};
    int is_concat = 0, del_on_close = 0;
    const char* open_path = utf8_path;
    int rres = stream_resolve_uri(utf8_path, tl_mf_fps, resolved_uri, sizeof(resolved_uri), &is_concat, &del_on_close);
    if (rres < 0) {
        DeleteCriticalSection(&d->last_frame_lock);
        free(d);
        return NULL;
    }
    if (rres > 0) {
        open_path = resolved_uri;
        if (del_on_close) strncpy(d->temp_concat_file, resolved_uri, sizeof(d->temp_concat_file) - 1);
    }

    /* Check custom stream sources: mpv_stream_cb_add_ro, libarchive, libbluray, libdvdnav, cdda! */
    AVIOContext* custom_avio = NULL;
    char hint_fn[512] = {0};
    int sres = is_concat ? 0 : stream_try_open_avio(tl_stream_reg, open_path, &d->custom_stream, &custom_avio, hint_fn, sizeof(hint_fn));
    if (sres < 0) {
        if (d->temp_concat_file[0]) { wchar_t wt[1024]; if (MultiByteToWideChar(CP_UTF8,0,d->temp_concat_file,-1,wt,1024)) DeleteFileW(wt); }
        DeleteCriticalSection(&d->last_frame_lock);
        free(d);
        return NULL;
    }
    if (sres > 0 && custom_avio) {
        d->fmt = avformat_alloc_context();
        if (!d->fmt) {
            stream_close_avio(d->custom_stream);
            DeleteCriticalSection(&d->last_frame_lock);
            free(d);
            return NULL;
        }
        d->fmt->pb = custom_avio;
        d->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
        if (avformat_open_input(&d->fmt, hint_fn[0] ? hint_fn : NULL, NULL, NULL) < 0) {
            if (d->fmt) { d->fmt->pb = NULL; avformat_free_context(d->fmt); d->fmt = NULL; }
            stream_close_avio(d->custom_stream);
            DeleteCriticalSection(&d->last_frame_lock);
            free(d);
            return NULL;
        }
    } else {
        AVDictionary* open_opts = NULL;
        const AVInputFormat* forced_fmt = NULL;
        if (is_concat) {
            forced_fmt = av_find_input_format("concat");
            av_dict_set(&open_opts, "safe", "0", 0);
        }
        int orc = avformat_open_input(&d->fmt, open_path, forced_fmt, &open_opts);
        av_dict_free(&open_opts);
        if (orc < 0) {
            if (d->temp_concat_file[0]) { wchar_t wt[1024]; if (MultiByteToWideChar(CP_UTF8,0,d->temp_concat_file,-1,wt,1024)) DeleteFileW(wt); }
            DeleteCriticalSection(&d->last_frame_lock);
            free(d);
            return NULL;
        }
    }
    if (avformat_find_stream_info(d->fmt, NULL) < 0) {
        if (d->custom_stream && d->fmt) d->fmt->pb = NULL;
        avformat_close_input(&d->fmt);
        if (d->custom_stream) stream_close_avio(d->custom_stream);
        DeleteCriticalSection(&d->last_frame_lock);
        free(d);
        return NULL;
    }
    d->last_video_frame = av_frame_alloc();

    d->vframe   = av_frame_alloc();
    d->sw_frame = av_frame_alloc();
    d->vf_frame = av_frame_alloc();
    d->aframe   = av_frame_alloc();
    d->af_frame = av_frame_alloc();
    if (!d->vframe || !d->sw_frame || !d->vf_frame || !d->aframe || !d->af_frame) {
        av_frame_free(&d->vframe);
        av_frame_free(&d->sw_frame);
        av_frame_free(&d->vf_frame);
        av_frame_free(&d->aframe);
        av_frame_free(&d->af_frame);
        avformat_close_input(&d->fmt);
        free(d);
        return NULL;
    }

    for (unsigned i = 0; i < d->fmt->nb_streams; i++) {
        AVStream* st = d->fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            if ((st->disposition & AV_DISPOSITION_ATTACHED_PIC) && d->video_track_count > 0)
                continue;
            if (d->video_track_count < FF_MAX_TRACKS)
                d->video_streams[d->video_track_count++] = (int)i;
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            if (d->audio_track_count < FF_MAX_TRACKS)
                d->audio_streams[d->audio_track_count++] = (int)i;
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            if (d->sub_track_count < FF_MAX_TRACKS)
                d->sub_streams[d->sub_track_count++] = (int)i;
        }
    }

    int best_v = av_find_best_stream(d->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (best_v >= 0 && !(d->fmt->streams[best_v]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
        for (int t = 0; t < d->video_track_count; t++) {
            if (d->video_streams[t] == best_v) { open_video_decoder(d, t); break; }
        }
    } else {
        for (int t = 0; t < d->video_track_count; t++) {
            if (!(d->fmt->streams[d->video_streams[t]]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
                open_video_decoder(d, t);
                break;
            }
        }
    }

    int best_a = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (best_a >= 0) {
        for (int t = 0; t < d->audio_track_count; t++) {
            if (d->audio_streams[t] == best_a) { open_audio_decoder(d, t); break; }
        }
    } else if (d->audio_track_count > 0) {
        open_audio_decoder(d, 0);
    }

    if (d->sub_track_count > 0) {
        open_sub_decoder(d, 0);
    }

    if (!d->vdec && !d->adec) {
        av_frame_free(&d->vframe);
        av_frame_free(&d->sw_frame);
        av_frame_free(&d->vf_frame);
        av_frame_free(&d->aframe);
        av_frame_free(&d->af_frame);
        avformat_close_input(&d->fmt);
        free(d);
        return NULL;
    }

    if (d->fmt->duration != AV_NOPTS_VALUE && d->fmt->duration > 0)
        d->duration_sec = (double)d->fmt->duration / (double)AV_TIME_BASE;

    if (out_info) {
        out_info->has_video = d->vdec ? 1 : 0;
        out_info->has_audio = d->adec ? 1 : 0;
        out_info->video_w = (uint32_t)d->video_w;
        out_info->video_h = (uint32_t)d->video_h;
        out_info->audio_rate = (uint32_t)d->audio_rate;
        out_info->audio_channels = (uint32_t)d->audio_channels;
        out_info->video_track_count = (uint32_t)d->video_track_count;
        out_info->audio_track_count = (uint32_t)d->audio_track_count;
        out_info->video_fps = d->video_fps;
        out_info->duration_sec = d->duration_sec;
    }
    return d;
}

void ff_close(FFDecoder* d) {
    if (!d) return;
    pq_clear(&d->vq);
    pq_clear(&d->aq);
    free_vf_graph(d);
    free_af_graph(d);
    if (d->sws) sws_freeContext(d->sws);
    if (d->swr) swr_free(&d->swr);
    if (d->sdec) avcodec_free_context(&d->sdec);
    if (d->sdec2) avcodec_free_context(&d->sdec2);
    if (d->ext_adec) avcodec_free_context(&d->ext_adec);
    if (d->ext_swr) swr_free(&d->ext_swr);
    if (d->ext_afmt) avformat_close_input(&d->ext_afmt);
    if (d->ext_vdec) avcodec_free_context(&d->ext_vdec);
    if (d->ext_vfmt) avformat_close_input(&d->ext_vfmt);
    if (d->vdec) avcodec_free_context(&d->vdec);
    if (d->adec) avcodec_free_context(&d->adec);
    if (d->hw_device_ctx) av_buffer_unref(&d->hw_device_ctx);
    av_frame_free(&d->vframe);
    av_frame_free(&d->sw_frame);
    av_frame_free(&d->vf_frame);
    av_frame_free(&d->aframe);
    av_frame_free(&d->af_frame);
    EnterCriticalSection(&d->last_frame_lock);
    av_frame_free(&d->last_video_frame);
    LeaveCriticalSection(&d->last_frame_lock);
    if (d->custom_stream && d->fmt) d->fmt->pb = NULL;
    if (d->fmt) avformat_close_input(&d->fmt);
    if (d->custom_stream) stream_close_avio(d->custom_stream);
    if (d->temp_concat_file[0]) {
        wchar_t wt[1024];
        if (MultiByteToWideChar(CP_UTF8, 0, d->temp_concat_file, -1, wt, 1024)) DeleteFileW(wt);
    }
    if (d->audio_out_buf) free(d->audio_out_buf);
    DeleteCriticalSection(&d->last_frame_lock);
    free(d);
}

void ff_attach_osc(FFDecoder* d, OscState* osc, void* player_ctx) {
    if (!d) return;
    d->osc = osc;
    d->osc_player_ctx = player_ctx;
}

void ff_attach_audio_ex(FFDecoder* d, AudioExCtx* ax) {
    if (!d) return;
    d->audio_ex = ax;
}

int ff_discnav_cmd(FFDecoder* d, const char* cmd) {
    return (d && d->custom_stream) ? stream_discnav_cmd(d->custom_stream, cmd) : -1;
}

AVFrame* ff_clone_last_video_frame(FFDecoder* d) {
    if (!d) return NULL;
    AVFrame* out = NULL;
    EnterCriticalSection(&d->last_frame_lock);
    if (d->last_video_frame && d->last_video_frame->width > 0) {
        out = av_frame_clone(d->last_video_frame);
    }
    LeaveCriticalSection(&d->last_frame_lock);
    return out;
}

const AVCodecParameters* ff_get_audio_codecpar(FFDecoder* d) {
    if (!d || !d->fmt || d->astream_idx < 0) return NULL;
    return d->fmt->streams[d->astream_idx]->codecpar;
}

int ff_test_spdif_first_packet(FFDecoder* d, uint8_t* out_buf, int out_cap) {
    if (!d || !d->fmt || d->astream_idx < 0 || !out_buf || out_cap <= 0) return -1;
    AVStream* ast = d->fmt->streams[d->astream_idx];
    while (d->aq.count == 0 && !d->demux_eof) {
        if (demux_one_packet(d) <= 0) break;
    }
    if (!d->aq.head || !d->aq.head->pkt) return -1;
    return audio_ex_spdif_encapsulate(ast->codecpar, d->aq.head->pkt, out_buf, out_cap);
}

int64_t ff_get_file_size(FFDecoder* d) {
    if (!d || !d->fmt || !d->fmt->pb) return -1;
    return avio_size(d->fmt->pb);
}

int64_t ff_get_stream_pos(FFDecoder* d) {
    if (!d || !d->fmt || !d->fmt->pb) return 0;
    return avio_tell(d->fmt->pb);
}

int64_t ff_get_video_bitrate(FFDecoder* d) {
    if (!d || !d->fmt || d->vstream_idx < 0) return 0;
    AVCodecParameters* par = d->fmt->streams[d->vstream_idx]->codecpar;
    return par->bit_rate > 0 ? par->bit_rate : d->fmt->bit_rate;
}

int64_t ff_get_audio_bitrate(FFDecoder* d) {
    if (!d || !d->fmt || d->astream_idx < 0) return 0;
    return d->fmt->streams[d->astream_idx]->codecpar->bit_rate;
}

const char* ff_get_video_pixfmt_name(FFDecoder* d) {
    if (!d || !d->vdec) return "";
    const char* n = av_get_pix_fmt_name(d->vdec->pix_fmt);
    return n ? n : "";
}

const char* ff_get_video_colormatrix(FFDecoder* d) {
    if (!d || !d->vdec) return "auto";
    const char* n = av_color_space_name(d->vdec->colorspace);
    return n ? n : "auto";
}

const char* ff_get_video_primaries(FFDecoder* d) {
    if (!d || !d->vdec) return "auto";
    const char* n = av_color_primaries_name(d->vdec->color_primaries);
    return n ? n : "auto";
}

const char* ff_get_video_trc(FFDecoder* d) {
    if (!d || !d->vdec) return "auto";
    const char* n = av_color_transfer_name(d->vdec->color_trc);
    return n ? n : "auto";
}

const char* ff_get_audio_fmt_name(FFDecoder* d) {
    if (!d || !d->adec) return "";
    const char* n = av_get_sample_fmt_name(d->adec->sample_fmt);
    return n ? n : "";
}

double ff_get_demuxer_cache_duration(FFDecoder* d) {
    if (!d) return 0.0;
    double fps = d->video_fps > 1.0 ? d->video_fps : 30.0;
    return (double)d->vq.count / fps;
}

void ff_attach_sub_osd(FFDecoder* d, SubOsdCtx* s) {
    if (!d) return;
    d->sub_osd = s;
    if (!s || !d->fmt) return;
    /* Extract embedded MKV font attachments (.ttf/.otf/.ttc) directly into libass! */
    for (unsigned i = 0; i < d->fmt->nb_streams; i++) {
        AVStream* st = d->fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_ATTACHMENT &&
            st->codecpar->extradata && st->codecpar->extradata_size > 0) {
            AVDictionaryEntry* fn = av_dict_get(st->metadata, "filename", NULL, 0);
            const char* name = (fn && fn->value) ? fn->value : "embedded.ttf";
            sub_osd_add_font(s, name, (const char*)st->codecpar->extradata, st->codecpar->extradata_size);
        }
    }
    /* Pass embedded subtitle ASS codec_private if already open */
    if (d->sstream_idx >= 0) {
        AVStream* sst = d->fmt->streams[d->sstream_idx];
        if (sst->codecpar->extradata && sst->codecpar->extradata_size > 0) {
            sub_osd_init_embedded_ass(s, (const char*)sst->codecpar->extradata, sst->codecpar->extradata_size);
        }
    }
}

int ff_set_hwdec(FFDecoder* d, int mode) {
    if (!d) return -1;
    d->hwdec_mode = mode;
    if (d->cur_video_track >= 0) {
        return open_video_decoder(d, d->cur_video_track);
    }
    return 0;
}

int ff_get_hwdec_active(FFDecoder* d) {
    return (d && d->hwdec_active) ? 1 : 0;
}

const char* ff_get_hwdec_current(FFDecoder* d) {
    return (d && d->hwdec_active && d->hwdec_current[0]) ? d->hwdec_current : "no";
}

int ff_get_hdr_mode(FFDecoder* d) {
    return d ? d->hdr_mode : 0;
}

int ff_get_video_bit_depth(FFDecoder* d) {
    return d ? d->video_bit_depth : 8;
}

void ff_get_hdr_meta(FFDecoder* d, double* min_luma, double* max_luma, double* max_cll, double* max_fall,
                     int* has_dovi, int* dovi_profile) {
    if (!d) return;
    if (min_luma)     *min_luma     = d->hdr_min_luma;
    if (max_luma)     *max_luma     = d->hdr_max_luma;
    if (max_cll)      *max_cll      = d->hdr_max_cll;
    if (max_fall)     *max_fall     = d->hdr_max_fall;
    if (has_dovi)     *has_dovi     = d->hdr_has_dovi;
    if (dovi_profile) *dovi_profile = d->hdr_dovi_profile;
}

int ff_select_sub2_track(FFDecoder* d, int track_idx) {
    if (!d) return -1;
    return open_sub2_decoder(d, track_idx);
}
int ff_get_cur_sub2_track(FFDecoder* d) { return d ? d->cur_sub2_track : -1; }

int ff_add_external_audio(FFDecoder* d, const char* utf8_path) {
    if (!d || !utf8_path || !*utf8_path) return -1;
    if (d->ext_adec) avcodec_free_context(&d->ext_adec);
    if (d->ext_swr)  swr_free(&d->ext_swr);
    if (d->ext_afmt) avformat_close_input(&d->ext_afmt);
    d->ext_astream_idx = -1; d->ext_a_active = 0;

    AVFormatContext* f = NULL;
    if (avformat_open_input(&f, utf8_path, NULL, NULL) < 0 || avformat_find_stream_info(f, NULL) < 0) {
        if (f) avformat_close_input(&f);
        return -1;
    }
    int ai = av_find_best_stream(f, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (ai < 0) { avformat_close_input(&f); return -1; }
    AVStream* st = f->streams[ai];
    const AVCodec* dec = avcodec_find_decoder(st->codecpar->codec_id);
    AVCodecContext* ac = dec ? avcodec_alloc_context3(dec) : NULL;
    if (!ac || avcodec_parameters_to_context(ac, st->codecpar) < 0 || avcodec_open2(ac, dec, NULL) < 0) {
        if (ac) avcodec_free_context(&ac);
        avformat_close_input(&f);
        return -1;
    }
    int sr = d->audio_rate > 0 ? d->audio_rate : (ac->sample_rate > 0 ? ac->sample_rate : 48000);
    int ch = d->audio_channels > 0 ? d->audio_channels : (ac->ch_layout.nb_channels > 0 ? ac->ch_layout.nb_channels : 2);
    AVChannelLayout in_l = ac->ch_layout;
    AVChannelLayout fb_l = {0};
    if (in_l.nb_channels <= 0) { av_channel_layout_default(&fb_l, ch); in_l = fb_l; }
    AVChannelLayout out_l = {0};
    av_channel_layout_default(&out_l, ch);
    SwrContext* swr = NULL;
    if (swr_alloc_set_opts2(&swr, &out_l, AV_SAMPLE_FMT_FLT, sr,
                            &in_l, ac->sample_fmt, ac->sample_rate > 0 ? ac->sample_rate : sr,
                            0, NULL) < 0 || !swr || swr_init(swr) < 0) {
        if (swr) swr_free(&swr);
        av_channel_layout_uninit(&out_l);
        if (fb_l.nb_channels) av_channel_layout_uninit(&fb_l);
        avcodec_free_context(&ac); avformat_close_input(&f);
        return -1;
    }
    av_channel_layout_uninit(&out_l);
    if (fb_l.nb_channels) av_channel_layout_uninit(&fb_l);

    d->ext_afmt = f; d->ext_adec = ac; d->ext_swr = swr;
    d->ext_astream_idx = ai; d->ext_a_active = 1;
    if (d->audio_rate <= 0) d->audio_rate = sr;
    if (d->audio_channels <= 0) d->audio_channels = ch;
    strncpy(d->ext_a_path, utf8_path, sizeof(d->ext_a_path) - 1);
    return 0;
}

int ff_add_external_video(FFDecoder* d, const char* utf8_path) {
    if (!d || !utf8_path || !*utf8_path) return -1;
    if (d->ext_vdec) avcodec_free_context(&d->ext_vdec);
    if (d->ext_vfmt) avformat_close_input(&d->ext_vfmt);
    d->ext_vstream_idx = -1; d->ext_v_active = 0;

    AVFormatContext* f = NULL;
    if (avformat_open_input(&f, utf8_path, NULL, NULL) < 0 || avformat_find_stream_info(f, NULL) < 0) {
        if (f) avformat_close_input(&f);
        return -1;
    }
    int vi = av_find_best_stream(f, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (vi < 0) { avformat_close_input(&f); return -1; }
    AVStream* st = f->streams[vi];
    const AVCodec* dec = avcodec_find_decoder(st->codecpar->codec_id);
    AVCodecContext* vc = dec ? avcodec_alloc_context3(dec) : NULL;
    if (!vc || avcodec_parameters_to_context(vc, st->codecpar) < 0 || avcodec_open2(vc, dec, NULL) < 0) {
        if (vc) avcodec_free_context(&vc);
        avformat_close_input(&f);
        return -1;
    }
    d->ext_vfmt = f; d->ext_vdec = vc; d->ext_vstream_idx = vi; d->ext_v_active = 1;
    strncpy(d->ext_v_path, utf8_path, sizeof(d->ext_v_path) - 1);
    return 0;
}

int ff_has_external_audio(FFDecoder* d) { return (d && d->ext_a_active) ? 1 : 0; }
int ff_has_external_video(FFDecoder* d) { return (d && d->ext_v_active) ? 1 : 0; }

int ff_set_vf(FFDecoder* d, const char* vf_str);
int ff_set_af(FFDecoder* d, const char* af_str);

/* Parse mpv --lavfi-complex="[vid1]hflip[vo];[aid1]volume=0.5[ao]" into vf + af graphs! */
int ff_set_lavfi_complex(FFDecoder* d, const char* expr) {
    if (!d) return -1;
    if (!expr || !*expr) { ff_set_vf(d, ""); ff_set_af(d, ""); return 0; }
    char copy[1024]; strncpy(copy, expr, sizeof(copy) - 1); copy[sizeof(copy) - 1] = '\0';
    char vf_out[512] = {0}, af_out[512] = {0};
    char* p = copy;
    while (*p) {
        char* sc = strchr(p, ';');
        if (sc) *sc = '\0';
        while (*p == ' ') p++;
        int is_vid = (strstr(p, "[vid") != NULL || strstr(p, "[vo]") != NULL);
        int is_aud = (strstr(p, "[aid") != NULL || strstr(p, "[ao]") != NULL);
        /* Strip leading [vid1]/[aid1] and trailing [vo]/[ao] pad labels */
        char cleaned[512] = {0};
        const char* s = p;
        if (*s == '[') { const char* rb = strchr(s, ']'); if (rb) s = rb + 1; }
        strncpy(cleaned, s, sizeof(cleaned) - 1);
        char* lb = strrchr(cleaned, '[');
        if (lb && strchr(lb, ']')) *lb = '\0';
        if (cleaned[0]) {
            if (is_aud && !is_vid) {
                if (af_out[0]) strcat(af_out, ",");
                strncat(af_out, cleaned, sizeof(af_out) - strlen(af_out) - 1);
            } else {
                if (vf_out[0]) strcat(vf_out, ",");
                strncat(vf_out, cleaned, sizeof(vf_out) - strlen(vf_out) - 1);
            }
        }
        if (!sc) break;
        p = sc + 1;
    }
    if (vf_out[0]) ff_set_vf(d, vf_out);
    if (af_out[0]) ff_set_af(d, af_out);
    return 0;
}

int ff_set_vf(FFDecoder* d, const char* vf_str) {
    if (!d) return -1;
    if (!vf_str || !*vf_str) {
        d->vf_desc[0] = '\0';
        free_vf_graph(d);
        return 0;
    }
    /* Strip optional "lavfi=[" ... "]" wrapper used in mpv */
    const char* s = vf_str;
    if (strncmp(s, "lavfi=[", 7) == 0) s += 7;
    strncpy(d->vf_desc, s, sizeof(d->vf_desc) - 1);
    d->vf_desc[sizeof(d->vf_desc) - 1] = '\0';
    size_t len = strlen(d->vf_desc);
    if (len > 0 && d->vf_desc[len - 1] == ']') d->vf_desc[len - 1] = '\0';
    free_vf_graph(d);
    return 0;
}

int ff_set_af(FFDecoder* d, const char* af_str) {
    if (!d) return -1;
    if (!af_str || !*af_str) {
        d->af_desc[0] = '\0';
        free_af_graph(d);
        return 0;
    }
    const char* s = af_str;
    if (strncmp(s, "lavfi=[", 7) == 0) s += 7;
    strncpy(d->af_desc, s, sizeof(d->af_desc) - 1);
    d->af_desc[sizeof(d->af_desc) - 1] = '\0';
    size_t len = strlen(d->af_desc);
    if (len > 0 && d->af_desc[len - 1] == ']') d->af_desc[len - 1] = '\0';
    free_af_graph(d);
    return 0;
}

int ff_seek(FFDecoder* d, double target_sec) {
    if (!d || !d->fmt) return -1;
    if (target_sec < 0.0) target_sec = 0.0;
    if (d->duration_sec > 0.0 && target_sec > d->duration_sec)
        target_sec = d->duration_sec;

    int64_t ts = (int64_t)(target_sec * (double)AV_TIME_BASE);
    if (d->fmt->start_time != AV_NOPTS_VALUE) ts += d->fmt->start_time;

    pq_clear(&d->vq);
    pq_clear(&d->aq);
    if (d->sub_osd) sub_osd_clear_embedded(d->sub_osd);

    if (av_seek_frame(d->fmt, -1, ts, AVSEEK_FLAG_BACKWARD) < 0) {
        if (avformat_seek_file(d->fmt, -1, INT64_MIN, ts, ts, 0) < 0)
            return -1;
    }

    if (d->vdec) avcodec_flush_buffers(d->vdec);
    if (d->adec) avcodec_flush_buffers(d->adec);
    if (d->sdec) avcodec_flush_buffers(d->sdec);
    if (d->sdec2) avcodec_flush_buffers(d->sdec2);
    if (d->ext_afmt && d->ext_adec) {
        av_seek_frame(d->ext_afmt, -1, (int64_t)(target_sec * (double)AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(d->ext_adec);
    }
    if (d->ext_vfmt && d->ext_vdec) {
        av_seek_frame(d->ext_vfmt, -1, (int64_t)(target_sec * (double)AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(d->ext_vdec);
    }
    free_vf_graph(d);
    free_af_graph(d);
    d->demux_eof = 0;
    d->video_eof = 0;
    d->audio_eof = 0;
    return 0;
}

int ff_select_video_track(FFDecoder* d, int track_idx, FFMediaInfo* out_info) {
    if (!d) return -1;
    pq_clear(&d->vq);
    int rc = open_video_decoder(d, track_idx);
    if (rc == 0 && out_info) {
        out_info->has_video = d->vdec ? 1 : 0;
        out_info->video_w = (uint32_t)d->video_w;
        out_info->video_h = (uint32_t)d->video_h;
        out_info->video_fps = d->video_fps;
    }
    return rc;
}

int ff_select_audio_track(FFDecoder* d, int track_idx, FFMediaInfo* out_info) {
    if (!d) return -1;
    pq_clear(&d->aq);
    int rc = open_audio_decoder(d, track_idx);
    if (rc == 0 && out_info) {
        out_info->has_audio = d->adec ? 1 : 0;
        out_info->audio_rate = (uint32_t)d->audio_rate;
        out_info->audio_channels = (uint32_t)d->audio_channels;
    }
    return rc;
}

int ff_select_sub_track(FFDecoder* d, int track_idx) {
    if (!d) return -1;
    return open_sub_decoder(d, track_idx);
}

int ff_get_sub_track_count(FFDecoder* d) { return d ? d->sub_track_count : 0; }
int ff_get_cur_sub_track(FFDecoder* d)   { return d ? d->cur_sub_track : -1; }

/* Chapters, Metadata & Track Inspection */
int ff_get_chapter_count(FFDecoder* d) {
    return (d && d->fmt) ? (int)d->fmt->nb_chapters : 0;
}

int ff_get_chapter_info(FFDecoder* d, int idx, double* out_start, double* out_end,
                        char* title_buf, int title_sz) {
    if (!d || !d->fmt || idx < 0 || idx >= (int)d->fmt->nb_chapters) return -1;
    AVChapter* ch = d->fmt->chapters[idx];
    double tb = av_q2d(ch->time_base);
    if (out_start) *out_start = (double)ch->start * tb;
    if (out_end)   *out_end   = (double)ch->end * tb;
    if (title_buf && title_sz > 0) {
        AVDictionaryEntry* e = av_dict_get(ch->metadata, "title", NULL, 0);
        if (e && e->value) {
            strncpy(title_buf, e->value, (size_t)title_sz - 1);
            title_buf[title_sz - 1] = '\0';
        } else {
            snprintf(title_buf, (size_t)title_sz, "Chapter %d", idx + 1);
        }
    }
    return 0;
}

int ff_get_metadata_count(FFDecoder* d) {
    return (d && d->fmt && d->fmt->metadata) ? av_dict_count(d->fmt->metadata) : 0;
}

int ff_get_metadata_entry(FFDecoder* d, int idx, char* key_buf, int ksz, char* val_buf, int vsz) {
    if (!d || !d->fmt || !d->fmt->metadata || idx < 0) return -1;
    const AVDictionaryEntry* e = NULL;
    int cur = 0;
    while ((e = av_dict_iterate(d->fmt->metadata, e)) != NULL) {
        if (cur == idx) {
            if (key_buf && ksz > 0) { strncpy(key_buf, e->key, (size_t)ksz - 1); key_buf[ksz-1] = '\0'; }
            if (val_buf && vsz > 0) { strncpy(val_buf, e->value, (size_t)vsz - 1); val_buf[vsz-1] = '\0'; }
            return 0;
        }
        cur++;
    }
    return -1;
}

int ff_get_metadata_value(FFDecoder* d, const char* key, char* val_buf, int vsz) {
    if (!d || !d->fmt || !key || !val_buf || vsz <= 0) return -1;
    AVDictionaryEntry* e = av_dict_get(d->fmt->metadata, key, NULL, 0);
    if (!e || !e->value) return -1;
    strncpy(val_buf, e->value, (size_t)vsz - 1);
    val_buf[vsz - 1] = '\0';
    return 0;
}

const char* ff_get_format_name(FFDecoder* d) {
    return (d && d->fmt && d->fmt->iformat && d->fmt->iformat->name) ? d->fmt->iformat->name : "";
}

const char* ff_get_video_codec_name(FFDecoder* d) {
    return (d && d->vdec && d->vdec->codec && d->vdec->codec->name) ? d->vdec->codec->name : "";
}

const char* ff_get_audio_codec_name(FFDecoder* d) {
    return (d && d->adec && d->adec->codec && d->adec->codec->name) ? d->adec->codec->name : "";
}

int ff_get_track_info(FFDecoder* d, int type, int idx,
                      char* lang_buf, int lsz, char* title_buf, int tsz, char* codec_buf, int csz) {
    if (!d || !d->fmt || idx < 0) return -1;
    int si = -1;
    if (type == 0 && idx < d->video_track_count) si = d->video_streams[idx];
    else if (type == 1 && idx < d->audio_track_count) si = d->audio_streams[idx];
    else if (type == 2 && idx < d->sub_track_count) si = d->sub_streams[idx];
    if (si < 0) return -1;

    AVStream* st = d->fmt->streams[si];
    AVDictionaryEntry* el = av_dict_get(st->metadata, "language", NULL, 0);
    AVDictionaryEntry* et = av_dict_get(st->metadata, "title", NULL, 0);
    const char* cname = avcodec_get_name(st->codecpar->codec_id);
    if (lang_buf && lsz > 0) { strncpy(lang_buf, (el && el->value) ? el->value : "und", (size_t)lsz - 1); lang_buf[lsz-1] = '\0'; }
    if (title_buf && tsz > 0) { strncpy(title_buf, (et && et->value) ? et->value : "", (size_t)tsz - 1); title_buf[tsz-1] = '\0'; }
    if (codec_buf && csz > 0) { strncpy(codec_buf, cname ? cname : "", (size_t)csz - 1); codec_buf[csz-1] = '\0'; }
    return 0;
}

/*
 * Decodes next video frame (D3D11VA HW or CPU -> optional libavfilter vf -> BGRA32 -> Subtitle/OSD composite)
 */
int ff_read_video_bgra(FFDecoder* d, uint8_t* dst_bgra, int dst_stride, double* out_pts) {
    if (!d || !d->vdec || !dst_bgra) return 0;
    if (d->video_eof) return 0;

    AVStream* st = d->fmt->streams[d->vstream_idx];
    int sent_flush = 0;

    for (;;) {
        int r = avcodec_receive_frame(d->vdec, d->vframe);
        if (r == 0) {
            AVFrame* src = d->vframe;
            int is_zero_copy_d3d11 = (d->hwdec_active && src->format == AV_PIX_FMT_D3D11 &&
                                      d->shared_d3d11_dev != NULL && !d->vf_desc[0]);

            /* Propagate stream-level HDR10 Mastering Display / MaxCLL side-data if frame lacks them */
            if (!av_frame_get_side_data(src, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA)) {
                const AVPacketSideData* psd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                                      st->codecpar->nb_coded_side_data,
                                                                      AV_PKT_DATA_MASTERING_DISPLAY_METADATA);
                if (psd && psd->size >= sizeof(AVMasteringDisplayMetadata)) {
                    AVFrameSideData* fsd = av_frame_new_side_data(src, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA, psd->size);
                    if (fsd) memcpy(fsd->data, psd->data, psd->size);
                }
            }
            if (!av_frame_get_side_data(src, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL)) {
                const AVPacketSideData* psd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                                      st->codecpar->nb_coded_side_data,
                                                                      AV_PKT_DATA_CONTENT_LIGHT_LEVEL);
                if (psd && psd->size >= sizeof(AVContentLightMetadata)) {
                    AVFrameSideData* fsd = av_frame_new_side_data(src, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL, psd->size);
                    if (fsd) memcpy(fsd->data, psd->data, psd->size);
                }
            }

            /* Transfer HW surface (D3D11VA/DXVA2/CUDA/Vulkan) to native 10-bit P010 / NV12 system memory */
            if (d->hwdec_active && src->format == d->hw_pix_fmt) {
                av_frame_unref(d->sw_frame);
                if (av_hwframe_transfer_data(d->sw_frame, src, 0) >= 0) {
                    av_frame_copy_props(d->sw_frame, src);
                    src = d->sw_frame;
                }
            }

            /* Extract live per-frame bit depth & HDR10 / HLG / Dolby Vision side-data telemetry */
            const AVPixFmtDescriptor* desc = av_pix_fmt_desc_get((enum AVPixelFormat)src->format);
            if (desc && desc->nb_components > 0) d->video_bit_depth = desc->comp[0].depth;

            if (src->color_trc == AVCOL_TRC_SMPTE2084 && d->hdr_mode < 1) d->hdr_mode = 1;
            else if (src->color_trc == AVCOL_TRC_ARIB_STD_B67 && d->hdr_mode < 2) d->hdr_mode = 2;

            const AVFrameSideData* sd_mdm = av_frame_get_side_data(src, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
            if (sd_mdm && sd_mdm->size >= sizeof(AVMasteringDisplayMetadata)) {
                const AVMasteringDisplayMetadata* mdm = (const AVMasteringDisplayMetadata*)sd_mdm->data;
                if (mdm->has_luminance) {
                    if (mdm->max_luminance.den > 0) d->hdr_max_luma = av_q2d(mdm->max_luminance);
                    if (mdm->min_luminance.den > 0) d->hdr_min_luma = av_q2d(mdm->min_luminance);
                }
            }
            const AVFrameSideData* sd_cll = av_frame_get_side_data(src, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
            if (sd_cll && sd_cll->size >= sizeof(AVContentLightMetadata)) {
                const AVContentLightMetadata* cll = (const AVContentLightMetadata*)sd_cll->data;
                if (cll->MaxCLL > 0)  d->hdr_max_cll  = (double)cll->MaxCLL;
                if (cll->MaxFALL > 0) d->hdr_max_fall = (double)cll->MaxFALL;
            }
            const AVFrameSideData* sd_dovi = av_frame_get_side_data(src, AV_FRAME_DATA_DOVI_METADATA);
            if (sd_dovi || av_frame_get_side_data(src, AV_FRAME_DATA_DOVI_RPU_BUFFER)) {
                d->hdr_has_dovi = 1;
                d->hdr_mode = 3;
            }

            /* Optional libavfilter video filter chain (yadif, unsharp, crop, lavfi-complex, ...) */
            if (d->vf_desc[0]) {
                if (!d->vf_graph || d->vf_src_w != src->width || d->vf_src_h != src->height || d->vf_src_fmt != src->format) {
                    rebuild_vf_graph(d, src->width, src->height, (enum AVPixelFormat)src->format);
                }
                if (d->vf_graph && d->vf_src && d->vf_sink) {
                    if (av_buffersrc_add_frame_flags(d->vf_src, src, AV_BUFFERSRC_FLAG_KEEP_REF) >= 0) {
                        av_frame_unref(d->vf_frame);
                        if (av_buffersink_get_frame(d->vf_sink, d->vf_frame) >= 0) {
                            src = d->vf_frame;
                        }
                    }
                }
            }

            /* Store Zero-Copy D3D11VA OR native 10-bit P010/YUV420P10 + HDR/DoVi AVFrame for libplacebo! */
            if (d->last_video_frame) {
                EnterCriticalSection(&d->last_frame_lock);
                av_frame_unref(d->last_video_frame);
                av_frame_ref(d->last_video_frame, is_zero_copy_d3d11 ? d->vframe : src);
                LeaveCriticalSection(&d->last_frame_lock);
            }

            int64_t pts = src->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE) pts = d->vframe->best_effort_timestamp;
            double pts_sec = 0.0;
            if (pts != AV_NOPTS_VALUE) {
                int64_t start = (st->start_time != AV_NOPTS_VALUE) ? st->start_time : 0;
                pts_sec = (double)(pts - start) * av_q2d(st->time_base);
                if (pts_sec < 0.0) pts_sec = 0.0;
            }
            if (out_pts) *out_pts = pts_sec;

            d->sws = sws_getCachedContext(
                d->sws,
                src->width, src->height, (enum AVPixelFormat)src->format,
                d->video_w, d->video_h, AV_PIX_FMT_BGRA,
                SWS_BILINEAR, NULL, NULL, NULL
            );
            if (!d->sws) {
                av_frame_unref(d->vframe);
                return -1;
            }
            uint8_t* dst_planes[4] = { dst_bgra, NULL, NULL, NULL };
            int dst_lines[4] = { dst_stride, 0, 0, 0 };
            sws_scale(d->sws,
                      (const uint8_t* const*)src->data, src->linesize,
                      0, src->height,
                      dst_planes, dst_lines);

            /* Composite active subtitles (external SRT/ASS/VTT or embedded text/PGS/VobSub) & OSD! */
            if (d->sub_osd) {
                sub_osd_composite_bgra(d->sub_osd, dst_bgra, d->video_w, d->video_h, dst_stride, pts_sec);
            }
            /* Composite Pro-OSC, Page-2 Frame-Time Graph & Live Console when active! */
            if (d->osc && d->osc_player_ctx) {
                osc_stats_record_frame(d->osc);
                if (d->osc->enabled || d->osc->stats.page == 2 || d->osc->console.visible) {
                    int st_code = pp_get_state(d->osc_player_ctx);
                    osc_composite_bgra(d->osc, dst_bgra, d->video_w, d->video_h,
                                       pts_sec, pp_get_duration(d->osc_player_ctx),
                                       st_code == 2 /* paused */,
                                       pp_get_volume(d->osc_player_ctx),
                                       pp_get_mute(d->osc_player_ctx));
                }
            }

            av_frame_unref(d->vframe);
            av_frame_unref(d->sw_frame);
            av_frame_unref(d->vf_frame);
            return 1;
        }
        if (r == AVERROR_EOF) {
            d->video_eof = 1;
            return 0;
        }
        if (r != AVERROR(EAGAIN)) return -1;

        while (d->vq.count == 0 && !d->demux_eof) {
            if (demux_one_packet(d) <= 0) break;
        }
        AVPacket* pkt = pq_pop(&d->vq);
        if (pkt) {
            avcodec_send_packet(d->vdec, pkt);
            av_packet_free(&pkt);
        } else {
            if (!sent_flush) {
                avcodec_send_packet(d->vdec, NULL);
                sent_flush = 1;
            } else {
                d->video_eof = 1;
                return 0;
            }
        }
    }
}

/*
 * Decodes next audio frame -> optional libavfilter af chain (EQ/compressor/loudnorm) -> Float32 PCM
 */
int ff_read_audio_f32(FFDecoder* d, float** out_ptr, double* out_pts) {
    if (!d || !out_ptr) return 0;

    /* If external audio-add track is active, decode & resample directly from ext_afmt! */
    if (d->ext_a_active && d->ext_afmt && d->ext_adec && d->ext_swr) {
        AVPacket* epkt = av_packet_alloc();
        AVStream* est = d->ext_afmt->streams[d->ext_astream_idx];
        int got_frames = 0;
        for (;;) {
            int r = avcodec_receive_frame(d->ext_adec, d->aframe);
            if (r == 0) {
                if (out_pts && d->aframe->best_effort_timestamp != AV_NOPTS_VALUE) {
                    *out_pts = (double)d->aframe->best_effort_timestamp * av_q2d(est->time_base);
                }
                int max_out = (int)swr_get_out_samples(d->ext_swr, d->aframe->nb_samples) + 64;
                if (max_out > d->audio_out_cap_frames) {
                    float* nb = (float*)realloc(d->audio_out_buf, (size_t)max_out * (size_t)d->audio_channels * sizeof(float));
                    if (nb) { d->audio_out_buf = nb; d->audio_out_cap_frames = max_out; }
                }
                if (d->audio_out_buf) {
                    uint8_t* op[1] = { (uint8_t*)d->audio_out_buf };
                    got_frames = swr_convert(d->ext_swr, op, max_out, (const uint8_t**)d->aframe->extended_data, d->aframe->nb_samples);
                }
                av_frame_unref(d->aframe);
                if (got_frames > 0) { av_packet_free(&epkt); *out_ptr = d->audio_out_buf; return got_frames; }
                continue;
            }
            if (r == AVERROR_EOF || !epkt) break;
            int rr = av_read_frame(d->ext_afmt, epkt);
            if (rr < 0) { avcodec_send_packet(d->ext_adec, NULL); break; }
            if (epkt->stream_index == d->ext_astream_idx) avcodec_send_packet(d->ext_adec, epkt);
            av_packet_unref(epkt);
        }
        av_packet_free(&epkt);
        return 0;
    }

    if (!d->adec || !d->swr) return 0;
    if (d->audio_eof) return 0;

    AVStream* st = d->fmt->streams[d->astream_idx];
    int sent_flush = 0;

    for (;;) {
        int r = avcodec_receive_frame(d->adec, d->aframe);
        if (r == 0) {
            AVFrame* src = d->aframe;

            /* Optional libavfilter audio filter chain (equalizer, acompressor, loudnorm, bass, treble, ...) */
            if (d->af_desc[0]) {
                if (!d->af_graph || d->af_src_rate != src->sample_rate ||
                    d->af_src_fmt != src->format || d->af_src_ch != src->ch_layout.nb_channels) {
                    rebuild_af_graph(d, src->sample_rate, (enum AVSampleFormat)src->format, &src->ch_layout);
                }
                if (d->af_graph && d->af_src && d->af_sink) {
                    if (av_buffersrc_add_frame_flags(d->af_src, src, AV_BUFFERSRC_FLAG_KEEP_REF) >= 0) {
                        av_frame_unref(d->af_frame);
                        if (av_buffersink_get_frame(d->af_sink, d->af_frame) >= 0) {
                            src = d->af_frame;
                            /* Re-init swr if filter changed output format/sample_rate/channels */
                            if (src->format != d->adec->sample_fmt || src->sample_rate != d->audio_rate) {
                                AVChannelLayout out_l = {0};
                                av_channel_layout_default(&out_l, d->audio_channels);
                                SwrContext* nswr = NULL;
                                if (swr_alloc_set_opts2(&nswr, &out_l, AV_SAMPLE_FMT_FLT, d->audio_rate,
                                                        &src->ch_layout, (enum AVSampleFormat)src->format, src->sample_rate,
                                                        0, NULL) >= 0 && nswr && swr_init(nswr) >= 0) {
                                    swr_free(&d->swr);
                                    d->swr = nswr;
                                } else if (nswr) {
                                    swr_free(&nswr);
                                }
                                av_channel_layout_uninit(&out_l);
                            }
                        }
                    }
                }
            }

            int64_t pts = src->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE) pts = d->aframe->best_effort_timestamp;
            double pts_sec = 0.0;
            if (pts != AV_NOPTS_VALUE) {
                int64_t start = (st->start_time != AV_NOPTS_VALUE) ? st->start_time : 0;
                pts_sec = (double)(pts - start) * av_q2d(st->time_base);
                if (pts_sec < 0.0) pts_sec = 0.0;
            }
            if (out_pts) *out_pts = pts_sec;

            int max_out = (int)swr_get_out_samples(d->swr, src->nb_samples) + 64;
            if (max_out > d->audio_out_cap_frames) {
                float* nb = (float*)realloc(d->audio_out_buf, (size_t)max_out * (size_t)d->audio_channels * sizeof(float));
                if (!nb) {
                    av_frame_unref(d->aframe);
                    av_frame_unref(d->af_frame);
                    return -1;
                }
                d->audio_out_buf = nb;
                d->audio_out_cap_frames = max_out;
            }

            uint8_t* out_planes[1] = { (uint8_t*)d->audio_out_buf };
            int got = swr_convert(d->swr,
                                  out_planes, max_out,
                                  (const uint8_t**)src->extended_data, src->nb_samples);
            av_frame_unref(d->aframe);
            av_frame_unref(d->af_frame);
            if (got > 0) {
                *out_ptr = d->audio_out_buf;
                return got;
            }
            continue;
        }
        if (r == AVERROR_EOF) {
            d->audio_eof = 1;
            return 0;
        }
        if (r != AVERROR(EAGAIN)) return -1;

        while (d->aq.count == 0 && !d->demux_eof) {
            if (demux_one_packet(d) <= 0) break;
        }
        AVPacket* pkt = pq_pop(&d->aq);
        if (pkt) {
            avcodec_send_packet(d->adec, pkt);
            av_packet_free(&pkt);
        } else {
            if (!sent_flush) {
                avcodec_send_packet(d->adec, NULL);
                sent_flush = 1;
            } else {
                d->audio_eof = 1;
                return 0;
            }
        }
    }
}
