/*
 * PurePlayer.dll - WASAPI Exclusive Mode (Bit-Perfect PCM) & HDMI Passthrough
 * Bitstreaming (IEC 61937 AC3 / E-AC3 / DTS / DTS-HD / TrueHD via FFmpeg spdif)
 */

#define COBJMACROS
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>

#include "audio_ex.h"

/* Standard KSDATAFORMAT_SUBTYPE_IEC61937_* GUIDs */
static const GUID PP_SUBTYPE_IEEE_FLOAT =
    { 0x00000003, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID PP_SUBTYPE_PCM =
    { 0x00000001, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID PP_SUBTYPE_IEC61937_AC3 =
    { 0x00000092, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID PP_SUBTYPE_IEC61937_DTS =
    { 0x00000008, 0x0000, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID PP_SUBTYPE_IEC61937_EAC3 =
    { 0x0000000a, 0x0cea, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID PP_SUBTYPE_IEC61937_DTS_HD =
    { 0x0000000b, 0x0cea, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };
static const GUID PP_SUBTYPE_IEC61937_TRUEHD =
    { 0x0000000c, 0x0cea, 0x0010, { 0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71 } };

static const CLSID PP_CLSID_MMDeviceEnumerator =
    { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E } };
static const IID PP_IID_IMMDeviceEnumerator =
    { 0xA95664D2, 0x9614, 0x4F35, { 0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6 } };
static const IID PP_IID_IAudioClient =
    { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1,0x78,0xC2,0xF5,0x68,0xA7,0x03,0xB2 } };
static const IID PP_IID_IAudioRenderClient =
    { 0xF294ACFC, 0x3146, 0x4483, { 0xA7,0xBF,0xAD,0xDC,0xA7,0xC2,0x60,0xE2 } };

typedef struct SpdifMemBuf {
    uint8_t* data;
    int      size;
    int      cap;
} SpdifMemBuf;

static int spdif_mem_write(void* opaque, const uint8_t* buf, int buf_size) {
    SpdifMemBuf* m = (SpdifMemBuf*)opaque;
    if (!m || buf_size <= 0) return 0;
    if (m->size + buf_size > m->cap) {
        int ncap = (m->cap ? m->cap * 2 : 65536);
        while (ncap < m->size + buf_size) ncap *= 2;
        uint8_t* nd = (uint8_t*)realloc(m->data, (size_t)ncap);
        if (!nd) return AVERROR(ENOMEM);
        m->data = nd;
        m->cap = ncap;
    }
    memcpy(m->data + m->size, buf, (size_t)buf_size);
    m->size += buf_size;
    return buf_size;
}

struct AudioExCtx {
    CRITICAL_SECTION   lock;
    int                want_exclusive;
    char               spdif_codecs[128];

    int                exclusive_active;
    int                passthrough_active;
    int                started;

    IMMDeviceEnumerator* mm_enum;
    IMMDevice*           mm_dev;
    IAudioClient*        client;
    IAudioRenderClient*  render;
    HANDLE               ev_handle;
    UINT32               buf_frames;
    int                  sample_rate;
    int                  channels;
    int                  out_fmt; /* 0=float32, 1=s32, 2=s16, 3=spdif_bytes */
    int                  frame_bytes;

    /* FFmpeg IEC 61937 SPDIF muxer for HDMI bitstreaming */
    AVFormatContext*     spdif_fmt;
    AVIOContext*         spdif_avio;
    uint8_t*             spdif_avio_buf;
    SpdifMemBuf          spdif_out;
};

AudioExCtx* audio_ex_create(void) {
    AudioExCtx* ax = (AudioExCtx*)calloc(1, sizeof(AudioExCtx));
    if (!ax) return NULL;
    InitializeCriticalSection(&ax->lock);
    return ax;
}

void audio_ex_destroy(AudioExCtx* ax) {
    if (!ax) return;
    audio_ex_close(ax);
    free(ax->spdif_out.data);
    DeleteCriticalSection(&ax->lock);
    free(ax);
}

void audio_ex_set_exclusive(AudioExCtx* ax, int enable) { if (ax) ax->want_exclusive = enable ? 1 : 0; }
int  audio_ex_get_exclusive(AudioExCtx* ax) { return ax ? ax->want_exclusive : 0; }

void audio_ex_set_spdif(AudioExCtx* ax, const char* codecs_csv) {
    if (!ax) return;
    strncpy(ax->spdif_codecs, codecs_csv ? codecs_csv : "", sizeof(ax->spdif_codecs) - 1);
    ax->spdif_codecs[sizeof(ax->spdif_codecs) - 1] = '\0';
}
const char* audio_ex_get_spdif(AudioExCtx* ax) { return ax ? ax->spdif_codecs : ""; }

int audio_ex_is_exclusive_active(AudioExCtx* ax)   { return ax ? ax->exclusive_active : 0; }
int audio_ex_is_passthrough_active(AudioExCtx* ax) { return ax ? ax->passthrough_active : 0; }

static int csv_has_token(const char* csv, const char* tok) {
    if (!csv || !*csv || !tok) return 0;
    size_t tl = strlen(tok);
    const char* p = csv;
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        const char* s = p;
        while (*p && *p != ',' && *p != ' ') p++;
        size_t len = (size_t)(p - s);
        if (len == tl && _strnicmp(s, tok, tl) == 0) return 1;
    }
    return 0;
}

int audio_ex_codec_wants_spdif(AudioExCtx* ax, int av_codec_id) {
    if (!ax || !ax->spdif_codecs[0]) return 0;
    if (csv_has_token(ax->spdif_codecs, "all")) {
        return (av_codec_id == AV_CODEC_ID_AC3 || av_codec_id == AV_CODEC_ID_EAC3 ||
                av_codec_id == AV_CODEC_ID_DTS || av_codec_id == AV_CODEC_ID_TRUEHD);
    }
    switch (av_codec_id) {
        case AV_CODEC_ID_AC3:    return csv_has_token(ax->spdif_codecs, "ac3");
        case AV_CODEC_ID_EAC3:   return csv_has_token(ax->spdif_codecs, "eac3");
        case AV_CODEC_ID_DTS:    return csv_has_token(ax->spdif_codecs, "dts") || csv_has_token(ax->spdif_codecs, "dts-hd");
        case AV_CODEC_ID_TRUEHD: return csv_has_token(ax->spdif_codecs, "truehd") || csv_has_token(ax->spdif_codecs, "mlp");
        default: return 0;
    }
}

static void close_locked(AudioExCtx* ax) {
    if (ax->client && ax->started) {
        IAudioClient_Stop(ax->client);
    }
    ax->started = 0;
    if (ax->render)  { IAudioRenderClient_Release(ax->render); ax->render = NULL; }
    if (ax->client)  { IAudioClient_Release(ax->client); ax->client = NULL; }
    if (ax->mm_dev)  { IMMDevice_Release(ax->mm_dev); ax->mm_dev = NULL; }
    if (ax->mm_enum) { IMMDeviceEnumerator_Release(ax->mm_enum); ax->mm_enum = NULL; }
    if (ax->ev_handle) { CloseHandle(ax->ev_handle); ax->ev_handle = NULL; }

    if (ax->spdif_fmt) {
        av_write_trailer(ax->spdif_fmt);
        ax->spdif_fmt->pb = NULL;
        avformat_free_context(ax->spdif_fmt);
        ax->spdif_fmt = NULL;
    }
    if (ax->spdif_avio) {
        av_freep(&ax->spdif_avio->buffer);
        avio_context_free(&ax->spdif_avio);
        ax->spdif_avio_buf = NULL;
    }
    ax->spdif_out.size = 0;
    ax->exclusive_active = 0;
    ax->passthrough_active = 0;
}

void audio_ex_close(AudioExCtx* ax) {
    if (!ax) return;
    EnterCriticalSection(&ax->lock);
    close_locked(ax);
    LeaveCriticalSection(&ax->lock);
}

static int acquire_default_client(AudioExCtx* ax) {
    HRESULT hr = CoCreateInstance(&PP_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                  &PP_IID_IMMDeviceEnumerator, (void**)&ax->mm_enum);
    if (FAILED(hr) || !ax->mm_enum) return -1;
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(ax->mm_enum, eRender, eConsole, &ax->mm_dev);
    if (FAILED(hr) || !ax->mm_dev) return -1;
    hr = IMMDevice_Activate(ax->mm_dev, &PP_IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&ax->client);
    if (FAILED(hr) || !ax->client) return -1;
    return 0;
}

static DWORD channel_mask_for(int ch) {
    switch (ch) {
        case 1: return SPEAKER_FRONT_CENTER;
        case 2: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        case 6: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                       SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;
        case 8: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                       SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT |
                       SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT;
        default: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    }
}

static int init_exclusive_with_wfx(AudioExCtx* ax, const WAVEFORMATEXTENSIBLE* wfx) {
    HRESULT hr = IAudioClient_IsFormatSupported(ax->client, AUDCLNT_SHAREMODE_EXCLUSIVE,
                                                (const WAVEFORMATEX*)wfx, NULL);
    if (hr != S_OK) return -1;

    REFERENCE_TIME def_per = 0, min_per = 0;
    IAudioClient_GetDevicePeriod(ax->client, &def_per, &min_per);
    if (def_per <= 0) def_per = 100000; /* 10ms */

    hr = IAudioClient_Initialize(ax->client, AUDCLNT_SHAREMODE_EXCLUSIVE,
                                 0, def_per * 4, def_per * 4,
                                 (const WAVEFORMATEX*)wfx, NULL);
    if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
        UINT32 aligned = 0;
        IAudioClient_GetBufferSize(ax->client, &aligned);
        REFERENCE_TIME hns = (REFERENCE_TIME)((10000000.0 * aligned / wfx->Format.nSamplesPerSec) + 0.5);
        IAudioClient_Release(ax->client); ax->client = NULL;
        if (FAILED(IMMDevice_Activate(ax->mm_dev, &PP_IID_IAudioClient, CLSCTX_ALL, NULL, (void**)&ax->client))) return -1;
        hr = IAudioClient_Initialize(ax->client, AUDCLNT_SHAREMODE_EXCLUSIVE, 0, hns, hns,
                                     (const WAVEFORMATEX*)wfx, NULL);
    }
    if (FAILED(hr)) return -1;

    if (FAILED(IAudioClient_GetBufferSize(ax->client, &ax->buf_frames))) return -1;
    if (FAILED(IAudioClient_GetService(ax->client, &PP_IID_IAudioRenderClient, (void**)&ax->render))) return -1;
    ax->frame_bytes = wfx->Format.nBlockAlign;
    return 0;
}

int audio_ex_open_pcm(AudioExCtx* ax, int sample_rate, int channels) {
    if (!ax || sample_rate <= 0 || channels <= 0) return -1;
    EnterCriticalSection(&ax->lock);
    close_locked(ax);
    if (!ax->want_exclusive) { LeaveCriticalSection(&ax->lock); return -1; }

    if (acquire_default_client(ax) < 0) { close_locked(ax); LeaveCriticalSection(&ax->lock); return -1; }

    /* Try Float32 -> S32 (24-bit padded) -> S16 bit-perfect in order */
    const int try_fmts[3] = { 0, 1, 2 };
    int ok = 0;
    for (int i = 0; i < 3; i++) {
        WAVEFORMATEXTENSIBLE wfx;
        memset(&wfx, 0, sizeof(wfx));
        wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wfx.Format.nChannels = (WORD)channels;
        wfx.Format.nSamplesPerSec = (DWORD)sample_rate;
        wfx.Format.wBitsPerSample = (try_fmts[i] == 2) ? 16 : 32;
        wfx.Format.nBlockAlign = (WORD)(channels * (wfx.Format.wBitsPerSample / 8));
        wfx.Format.nAvgBytesPerSec = sample_rate * wfx.Format.nBlockAlign;
        wfx.Format.cbSize = 22;
        wfx.Samples.wValidBitsPerSample = (try_fmts[i] == 1) ? 24 : wfx.Format.wBitsPerSample;
        wfx.dwChannelMask = channel_mask_for(channels);
        wfx.SubFormat = (try_fmts[i] == 0) ? PP_SUBTYPE_IEEE_FLOAT : PP_SUBTYPE_PCM;

        if (init_exclusive_with_wfx(ax, &wfx) == 0) {
            ax->out_fmt = try_fmts[i];
            ax->sample_rate = sample_rate;
            ax->channels = channels;
            ax->exclusive_active = 1;
            ok = 1;
            break;
        }
    }

    if (!ok) close_locked(ax);
    LeaveCriticalSection(&ax->lock);
    return ok ? 0 : -1;
}

static int init_spdif_muxer(AudioExCtx* ax, const AVCodecParameters* par) {
    if (avformat_alloc_output_context2(&ax->spdif_fmt, NULL, "spdif", NULL) < 0 || !ax->spdif_fmt) return -1;
    AVStream* st = avformat_new_stream(ax->spdif_fmt, NULL);
    if (!st || avcodec_parameters_copy(st->codecpar, par) < 0) return -1;

    ax->spdif_avio_buf = (uint8_t*)av_malloc(65536);
    ax->spdif_avio = avio_alloc_context(ax->spdif_avio_buf, 65536, 1, &ax->spdif_out,
                                        NULL, spdif_mem_write, NULL);
    if (!ax->spdif_avio) return -1;
    ax->spdif_fmt->pb = ax->spdif_avio;
    ax->spdif_fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_write_header(ax->spdif_fmt, NULL) < 0) return -1;
    return 0;
}

int audio_ex_open_spdif(AudioExCtx* ax, const AVCodecParameters* par) {
    if (!ax || !par || !audio_ex_codec_wants_spdif(ax, par->codec_id)) return -1;
    EnterCriticalSection(&ax->lock);
    close_locked(ax);

    if (acquire_default_client(ax) < 0) { close_locked(ax); LeaveCriticalSection(&ax->lock); return -1; }

    WAVEFORMATEXTENSIBLE wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.wBitsPerSample = 16;
    wfx.Format.cbSize = 22;
    wfx.Samples.wValidBitsPerSample = 16;

    if (par->codec_id == AV_CODEC_ID_TRUEHD) {
        wfx.Format.nChannels = 8;
        wfx.Format.nSamplesPerSec = 192000;
        wfx.dwChannelMask = channel_mask_for(8);
        wfx.SubFormat = PP_SUBTYPE_IEC61937_TRUEHD;
    } else if (par->codec_id == AV_CODEC_ID_EAC3) {
        wfx.Format.nChannels = 2;
        wfx.Format.nSamplesPerSec = (par->sample_rate > 0 ? par->sample_rate : 48000) * 4;
        wfx.dwChannelMask = channel_mask_for(2);
        wfx.SubFormat = PP_SUBTYPE_IEC61937_EAC3;
    } else if (par->codec_id == AV_CODEC_ID_DTS) {
        wfx.Format.nChannels = 2;
        wfx.Format.nSamplesPerSec = par->sample_rate > 0 ? par->sample_rate : 48000;
        wfx.dwChannelMask = channel_mask_for(2);
        wfx.SubFormat = csv_has_token(ax->spdif_codecs, "dts-hd") ? PP_SUBTYPE_IEC61937_DTS_HD : PP_SUBTYPE_IEC61937_DTS;
    } else {
        /* AC3 */
        wfx.Format.nChannels = 2;
        wfx.Format.nSamplesPerSec = par->sample_rate > 0 ? par->sample_rate : 48000;
        wfx.dwChannelMask = channel_mask_for(2);
        wfx.SubFormat = PP_SUBTYPE_IEC61937_AC3;
    }
    wfx.Format.nBlockAlign = (WORD)(wfx.Format.nChannels * 2);
    wfx.Format.nAvgBytesPerSec = wfx.Format.nSamplesPerSec * wfx.Format.nBlockAlign;

    if (init_exclusive_with_wfx(ax, &wfx) < 0 || init_spdif_muxer(ax, par) < 0) {
        close_locked(ax);
        LeaveCriticalSection(&ax->lock);
        return -1;
    }

    ax->out_fmt = 3;
    ax->sample_rate = (int)wfx.Format.nSamplesPerSec;
    ax->channels = (int)wfx.Format.nChannels;
    ax->exclusive_active = 1;
    ax->passthrough_active = 1;
    LeaveCriticalSection(&ax->lock);
    return 0;
}

void audio_ex_start(AudioExCtx* ax) {
    if (!ax) return;
    EnterCriticalSection(&ax->lock);
    if (ax->client && !ax->started) {
        IAudioClient_Start(ax->client);
        ax->started = 1;
    }
    LeaveCriticalSection(&ax->lock);
}

void audio_ex_stop(AudioExCtx* ax) {
    if (!ax) return;
    EnterCriticalSection(&ax->lock);
    if (ax->client && ax->started) {
        IAudioClient_Stop(ax->client);
        ax->started = 0;
    }
    LeaveCriticalSection(&ax->lock);
}

void audio_ex_reset(AudioExCtx* ax) {
    if (!ax) return;
    EnterCriticalSection(&ax->lock);
    if (ax->client) {
        IAudioClient_Stop(ax->client);
        ax->started = 0;
        IAudioClient_Reset(ax->client);
    }
    ax->spdif_out.size = 0;
    LeaveCriticalSection(&ax->lock);
}

int audio_ex_write_pcm_float(AudioExCtx* ax, const float* interleaved, int frames) {
    if (!ax || !interleaved || frames <= 0) return 0;
    EnterCriticalSection(&ax->lock);
    if (!ax->client || !ax->render || ax->passthrough_active) {
        LeaveCriticalSection(&ax->lock);
        return -1;
    }
    UINT32 padding = 0;
    if (FAILED(IAudioClient_GetCurrentPadding(ax->client, &padding))) {
        LeaveCriticalSection(&ax->lock);
        return -1;
    }
    UINT32 avail = (ax->buf_frames > padding) ? (ax->buf_frames - padding) : 0;
    UINT32 to_write = (UINT32)frames < avail ? (UINT32)frames : avail;
    if (to_write == 0) { LeaveCriticalSection(&ax->lock); return 0; }

    BYTE* dst = NULL;
    if (FAILED(IAudioRenderClient_GetBuffer(ax->render, to_write, &dst)) || !dst) {
        LeaveCriticalSection(&ax->lock);
        return 0;
    }
    size_t samples = (size_t)to_write * (size_t)ax->channels;
    if (ax->out_fmt == 0) {
        memcpy(dst, interleaved, samples * sizeof(float));
    } else if (ax->out_fmt == 1) {
        int32_t* o = (int32_t*)dst;
        for (size_t i = 0; i < samples; i++) {
            float v = interleaved[i];
            if (v > 1.0f) v = 1.0f; else if (v < -1.0f) v = -1.0f;
            o[i] = (int32_t)(v * 2147483392.0f);
        }
    } else {
        int16_t* o = (int16_t*)dst;
        for (size_t i = 0; i < samples; i++) {
            float v = interleaved[i];
            if (v > 1.0f) v = 1.0f; else if (v < -1.0f) v = -1.0f;
            o[i] = (int16_t)(v * 32767.0f);
        }
    }
    IAudioRenderClient_ReleaseBuffer(ax->render, to_write, 0);
    if (!ax->started) { IAudioClient_Start(ax->client); ax->started = 1; }
    LeaveCriticalSection(&ax->lock);
    return (int)to_write;
}

int audio_ex_write_spdif_packet(AudioExCtx* ax, const AVPacket* pkt) {
    if (!ax || !pkt) return -1;
    EnterCriticalSection(&ax->lock);
    if (!ax->passthrough_active || !ax->spdif_fmt || !ax->client || !ax->render) {
        LeaveCriticalSection(&ax->lock);
        return -1;
    }
    ax->spdif_out.size = 0;
    AVPacket tmp = *pkt;
    tmp.stream_index = 0;
    if (av_write_frame(ax->spdif_fmt, &tmp) < 0) { LeaveCriticalSection(&ax->lock); return -1; }
    avio_flush(ax->spdif_avio);

    int total_bytes = ax->spdif_out.size;
    int offset = 0;
    while (offset + ax->frame_bytes <= total_bytes) {
        UINT32 padding = 0;
        if (FAILED(IAudioClient_GetCurrentPadding(ax->client, &padding))) break;
        UINT32 avail = (ax->buf_frames > padding) ? (ax->buf_frames - padding) : 0;
        UINT32 need = (UINT32)((total_bytes - offset) / ax->frame_bytes);
        if (avail == 0) { Sleep(2); continue; }
        UINT32 n = need < avail ? need : avail;
        BYTE* dst = NULL;
        if (SUCCEEDED(IAudioRenderClient_GetBuffer(ax->render, n, &dst)) && dst) {
            memcpy(dst, ax->spdif_out.data + offset, (size_t)n * (size_t)ax->frame_bytes);
            IAudioRenderClient_ReleaseBuffer(ax->render, n, 0);
            offset += (int)n * ax->frame_bytes;
            if (!ax->started) { IAudioClient_Start(ax->client); ax->started = 1; }
        } else break;
    }
    LeaveCriticalSection(&ax->lock);
    return offset;
}

int audio_ex_spdif_encapsulate(const AVCodecParameters* par, const AVPacket* pkt,
                               uint8_t* out_buf, int out_cap)
{
    if (!par || !pkt || !out_buf || out_cap <= 0) return -1;
    AVFormatContext* fmt = NULL;
    if (avformat_alloc_output_context2(&fmt, NULL, "spdif", NULL) < 0 || !fmt) return -1;
    AVStream* st = avformat_new_stream(fmt, NULL);
    if (!st || avcodec_parameters_copy(st->codecpar, par) < 0) {
        avformat_free_context(fmt);
        return -1;
    }
    SpdifMemBuf mb = {0};
    uint8_t* iobuf = (uint8_t*)av_malloc(65536);
    AVIOContext* avio = avio_alloc_context(iobuf, 65536, 1, &mb, NULL, spdif_mem_write, NULL);
    fmt->pb = avio;
    fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

    int res = -1;
    if (avformat_write_header(fmt, NULL) >= 0) {
        AVPacket tmp = *pkt;
        tmp.stream_index = 0;
        if (av_write_frame(fmt, &tmp) >= 0) {
            avio_flush(avio);
            int n = mb.size < out_cap ? mb.size : out_cap;
            if (n > 0) memcpy(out_buf, mb.data, (size_t)n);
            res = n;
        }
        av_write_trailer(fmt);
    }
    fmt->pb = NULL;
    avformat_free_context(fmt);
    av_freep(&avio->buffer);
    avio_context_free(&avio);
    free(mb.data);
    return res;
}
