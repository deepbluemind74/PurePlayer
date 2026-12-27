/*
 * PurePlayer.dll - WASAPI Exclusive Mode (Bit-Perfect PCM) & HDMI Passthrough
 * Bitstreaming (IEC 61937 AC3 / E-AC3 / DTS / DTS-HD / TrueHD via FFmpeg spdif)
 */
#ifndef PUREPLAYER_AUDIO_EX_H
#define PUREPLAYER_AUDIO_EX_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AudioExCtx AudioExCtx;
typedef struct AVCodecParameters AVCodecParameters;
typedef struct AVPacket AVPacket;

AudioExCtx* audio_ex_create(void);
void        audio_ex_destroy(AudioExCtx* ax);

/* Options */
void        audio_ex_set_exclusive(AudioExCtx* ax, int enable);
int         audio_ex_get_exclusive(AudioExCtx* ax);
void        audio_ex_set_spdif(AudioExCtx* ax, const char* codecs_csv); /* e.g. "ac3,eac3,dts,dts-hd,truehd" */
const char* audio_ex_get_spdif(AudioExCtx* ax);

/* Query active status */
int         audio_ex_is_exclusive_active(AudioExCtx* ax);
int         audio_ex_is_passthrough_active(AudioExCtx* ax);
int         audio_ex_codec_wants_spdif(AudioExCtx* ax, int av_codec_id);

/* Open/Close WASAPI Exclusive PCM or HDMI IEC-61937 Passthrough */
int         audio_ex_open_pcm(AudioExCtx* ax, int sample_rate, int channels);
int         audio_ex_open_spdif(AudioExCtx* ax, const AVCodecParameters* par);
void        audio_ex_close(AudioExCtx* ax);
void        audio_ex_start(AudioExCtx* ax);
void        audio_ex_stop(AudioExCtx* ax);
void        audio_ex_reset(AudioExCtx* ax);

/* Write audio data */
int         audio_ex_write_pcm_float(AudioExCtx* ax, const float* interleaved, int frames);
int         audio_ex_write_spdif_packet(AudioExCtx* ax, const AVPacket* pkt);

/* Pure IEC 61937 packetizer (works even without HDMI AVR hardware, for testing & capture) */
int         audio_ex_spdif_encapsulate(const AVCodecParameters* par, const AVPacket* pkt,
                                       uint8_t* out_buf, int out_cap);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_AUDIO_EX_H */
