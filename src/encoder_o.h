/*
 * PurePlayer.dll - FFmpeg Encoding / Transcoding Mode (--o=... / ovc / oac / of)
 * Supports transcoding media files (with optional vf/af filters and start/length trim)
 * into MP4, MKV, WebM, MOV, AVI, WAV, FLAC, ADTS, MPEG-TS, OGG.
 */
#ifndef PUREPLAYER_ENCODER_O_H
#define PUREPLAYER_ENCODER_O_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EncodeOptions {
    const char* out_path;
    const char* format;       /* optional container override e.g. "mp4","matroska","wav" */
    const char* vcodec;       /* optional e.g. "mpeg4","mjpeg","png","ffv1","copy","none" */
    const char* acodec;       /* optional e.g. "aac","flac","pcm_s16le","opus","copy","none" */
    const char* vf_desc;      /* optional libavfilter video filter chain */
    const char* af_desc;      /* optional libavfilter audio filter chain */
    int         video_bitrate; /* bps, 0 = auto (2 Mbps) */
    int         audio_bitrate; /* bps, 0 = auto (192 kbps) */
    double      start_sec;    /* >= 0 */
    double      length_sec;   /* > 0 to trim duration, <= 0 for full */
} EncodeOptions;

/* Transcode utf8_in_path -> opts->out_path. Returns 0 on success, <0 on error. */
int pp_encode_run(const char* utf8_in_path, const EncodeOptions* opts,
                  char* err_buf, int err_buf_sz);

#ifdef __cplusplus
}
#endif

#endif /* PUREPLAYER_ENCODER_O_H */
