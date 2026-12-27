/*
 * PurePlayer.dll - FFmpeg Encoding / Transcoding Mode (--o=... / ovc / oac / of)
 */

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
#include <libavutil/audio_fifo.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>

#include "encoder_o.h"

static void set_err(char* buf, int sz, const char* msg) {
    if (buf && sz > 0) { strncpy(buf, msg ? msg : "", (size_t)sz - 1); buf[sz - 1] = '\0'; }
}

static int flush_encoder_packets(AVCodecContext* enc, AVFormatContext* ofmt, AVStream* ost, AVPacket* pkt) {
    int rc = 0;
    while ((rc = avcodec_receive_packet(enc, pkt)) == 0) {
        pkt->stream_index = ost->index;
        av_packet_rescale_ts(pkt, enc->time_base, ost->time_base);
        int wr = av_interleaved_write_frame(ofmt, pkt);
        av_packet_unref(pkt);
        if (wr < 0) return wr;
    }
    return (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) ? 0 : rc;
}

static const AVCodec* pick_video_encoder(const char* req, const char* out_path) {
    if (req && *req) {
        if (_stricmp(req, "none") == 0 || _stricmp(req, "no") == 0) return NULL;
        const AVCodec* c = avcodec_find_encoder_by_name(req);
        if (c) return c;
    }
    /* Audio-only container extensions -> no video */
    size_t l = strlen(out_path);
    if ((l >= 4 && _stricmp(out_path + l - 4, ".wav") == 0) ||
        (l >= 5 && _stricmp(out_path + l - 5, ".flac") == 0) ||
        (l >= 4 && _stricmp(out_path + l - 4, ".aac") == 0) ||
        (l >= 4 && _stricmp(out_path + l - 4, ".ogg") == 0)) {
        return NULL;
    }
    const AVCodec* c = avcodec_find_encoder_by_name("mpeg4");
    if (!c) c = avcodec_find_encoder_by_name("mjpeg");
    if (!c) c = avcodec_find_encoder_by_name("ffv1");
    return c;
}

static const AVCodec* pick_audio_encoder(const char* req, const char* out_path) {
    if (req && *req) {
        if (_stricmp(req, "none") == 0 || _stricmp(req, "no") == 0) return NULL;
        const AVCodec* c = avcodec_find_encoder_by_name(req);
        if (c) return c;
    }
    size_t l = strlen(out_path);
    if (l >= 4 && _stricmp(out_path + l - 4, ".wav") == 0)  return avcodec_find_encoder_by_name("pcm_s16le");
    if (l >= 5 && _stricmp(out_path + l - 5, ".flac") == 0) return avcodec_find_encoder_by_name("flac");
    if (l >= 4 && _stricmp(out_path + l - 4, ".ogg") == 0)  return avcodec_find_encoder_by_name("opus");
    const AVCodec* c = avcodec_find_encoder_by_name("aac");
    if (!c) c = avcodec_find_encoder_by_name("flac");
    if (!c) c = avcodec_find_encoder_by_name("pcm_s16le");
    return c;
}

int pp_encode_run(const char* utf8_in_path, const EncodeOptions* opts, char* err_buf, int err_buf_sz) {
    if (!utf8_in_path || !*utf8_in_path || !opts || !opts->out_path || !*opts->out_path) {
        set_err(err_buf, err_buf_sz, "invalid encode arguments");
        return -4;
    }

    AVFormatContext* ifmt = NULL;
    AVFormatContext* ofmt = NULL;
    AVCodecContext *vdec = NULL, *adec = NULL, *venc = NULL, *aenc = NULL;
    struct SwsContext* sws = NULL;
    SwrContext* swr = NULL;
    AVAudioFifo* afifo = NULL;
    AVFilterGraph* vf_graph = NULL;
    AVFilterContext *vf_src = NULL, *vf_sink = NULL;
    AVFrame *dec_f = NULL, *filt_f = NULL, *enc_vf = NULL, *enc_af = NULL;
    AVPacket *in_pkt = NULL, *out_pkt = NULL;
    int ret = -1;

    if (avformat_open_input(&ifmt, utf8_in_path, NULL, NULL) < 0 ||
        avformat_find_stream_info(ifmt, NULL) < 0) {
        set_err(err_buf, err_buf_sz, "failed to open input media");
        goto cleanup;
    }

    int in_vidx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    int in_aidx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);

    if (avformat_alloc_output_context2(&ofmt, NULL, (opts->format && *opts->format) ? opts->format : NULL, opts->out_path) < 0 || !ofmt) {
        set_err(err_buf, err_buf_sz, "failed to allocate output muxer");
        goto cleanup;
    }

    AVStream *out_vst = NULL, *out_ast = NULL;
    int v_copy = (opts->vcodec && _stricmp(opts->vcodec, "copy") == 0);
    int a_copy = (opts->acodec && _stricmp(opts->acodec, "copy") == 0);

    /* Setup video stream */
    if (in_vidx >= 0) {
        AVStream* ist = ifmt->streams[in_vidx];
        const AVCodec* vc = v_copy ? NULL : pick_video_encoder(opts->vcodec, opts->out_path);
        if (v_copy || vc) {
            out_vst = avformat_new_stream(ofmt, NULL);
            if (!out_vst) { set_err(err_buf, err_buf_sz, "new video stream failed"); goto cleanup; }
            if (v_copy) {
                avcodec_parameters_copy(out_vst->codecpar, ist->codecpar);
                out_vst->codecpar->codec_tag = 0;
                out_vst->time_base = ist->time_base;
            } else {
                const AVCodec* dvc = avcodec_find_decoder(ist->codecpar->codec_id);
                vdec = dvc ? avcodec_alloc_context3(dvc) : NULL;
                if (!vdec || avcodec_parameters_to_context(vdec, ist->codecpar) < 0 || avcodec_open2(vdec, dvc, NULL) < 0) {
                    set_err(err_buf, err_buf_sz, "open video decoder failed"); goto cleanup;
                }
                venc = avcodec_alloc_context3(vc);
                if (!venc) goto cleanup;
                AVRational fr = av_guess_frame_rate(ifmt, ist, NULL);
                if (fr.num <= 0 || fr.den <= 0) fr = (AVRational){ 30, 1 };
                venc->width = vdec->width;
                venc->height = vdec->height;
                venc->pix_fmt = AV_PIX_FMT_YUV420P;
                if (vc->id == AV_CODEC_ID_MJPEG) venc->pix_fmt = AV_PIX_FMT_YUVJ420P;
                else if (vc->id == AV_CODEC_ID_PNG) venc->pix_fmt = AV_PIX_FMT_RGB24;
                venc->time_base = av_inv_q(fr);
                venc->framerate = fr;
                venc->bit_rate = opts->video_bitrate > 0 ? opts->video_bitrate : 2000000;
                venc->gop_size = 12;
                if (ofmt->oformat->flags & AVFMT_GLOBALHEADER) venc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                if (avcodec_open2(venc, vc, NULL) < 0) {
                    set_err(err_buf, err_buf_sz, "open video encoder failed"); goto cleanup;
                }
                avcodec_parameters_from_context(out_vst->codecpar, venc);
                out_vst->time_base = venc->time_base;
                out_vst->avg_frame_rate = fr;
            }
        }
    }

    /* Setup audio stream */
    if (in_aidx >= 0) {
        AVStream* ist = ifmt->streams[in_aidx];
        const AVCodec* ac = a_copy ? NULL : pick_audio_encoder(opts->acodec, opts->out_path);
        if (a_copy || ac) {
            out_ast = avformat_new_stream(ofmt, NULL);
            if (!out_ast) { set_err(err_buf, err_buf_sz, "new audio stream failed"); goto cleanup; }
            if (a_copy) {
                avcodec_parameters_copy(out_ast->codecpar, ist->codecpar);
                out_ast->codecpar->codec_tag = 0;
                out_ast->time_base = ist->time_base;
            } else {
                const AVCodec* dac = avcodec_find_decoder(ist->codecpar->codec_id);
                adec = dac ? avcodec_alloc_context3(dac) : NULL;
                if (!adec || avcodec_parameters_to_context(adec, ist->codecpar) < 0 || avcodec_open2(adec, dac, NULL) < 0) {
                    set_err(err_buf, err_buf_sz, "open audio decoder failed"); goto cleanup;
                }
                aenc = avcodec_alloc_context3(ac);
                if (!aenc) goto cleanup;
                aenc->sample_rate = adec->sample_rate > 0 ? adec->sample_rate : 48000;
                if (ac->id == AV_CODEC_ID_OPUS) aenc->sample_rate = 48000;
                av_channel_layout_default(&aenc->ch_layout, adec->ch_layout.nb_channels > 0 ? adec->ch_layout.nb_channels : 2);
                aenc->sample_fmt = (ac->id == AV_CODEC_ID_AAC || ac->id == AV_CODEC_ID_OPUS) ? AV_SAMPLE_FMT_FLTP : AV_SAMPLE_FMT_S16;
                if (ac->id == AV_CODEC_ID_OPUS) aenc->sample_fmt = AV_SAMPLE_FMT_FLT;
                aenc->bit_rate = opts->audio_bitrate > 0 ? opts->audio_bitrate : 192000;
                aenc->time_base = (AVRational){ 1, aenc->sample_rate };
                if (ofmt->oformat->flags & AVFMT_GLOBALHEADER) aenc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                if (avcodec_open2(aenc, ac, NULL) < 0) {
                    /* Fallback sample format */
                    aenc->sample_fmt = AV_SAMPLE_FMT_S16;
                    if (avcodec_open2(aenc, ac, NULL) < 0) {
                        set_err(err_buf, err_buf_sz, "open audio encoder failed"); goto cleanup;
                    }
                }
                avcodec_parameters_from_context(out_ast->codecpar, aenc);
                out_ast->time_base = aenc->time_base;

                AVChannelLayout in_cl = adec->ch_layout;
                AVChannelLayout fb_cl = {0};
                if (in_cl.nb_channels <= 0) { av_channel_layout_default(&fb_cl, 2); in_cl = fb_cl; }
                if (swr_alloc_set_opts2(&swr, &aenc->ch_layout, aenc->sample_fmt, aenc->sample_rate,
                                        &in_cl, adec->sample_fmt, adec->sample_rate > 0 ? adec->sample_rate : 48000,
                                        0, NULL) < 0 || !swr || swr_init(swr) < 0) {
                    if (fb_cl.nb_channels) av_channel_layout_uninit(&fb_cl);
                    set_err(err_buf, err_buf_sz, "swr init failed"); goto cleanup;
                }
                if (fb_cl.nb_channels) av_channel_layout_uninit(&fb_cl);
                afifo = av_audio_fifo_alloc(aenc->sample_fmt, aenc->ch_layout.nb_channels, 4096);
            }
        }
    }

    if (!out_vst && !out_ast) {
        set_err(err_buf, err_buf_sz, "no output streams configured");
        goto cleanup;
    }

    if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
        if (avio_open(&ofmt->pb, opts->out_path, AVIO_FLAG_WRITE) < 0) {
            set_err(err_buf, err_buf_sz, "cannot open output file for writing");
            goto cleanup;
        }
    }
    if (avformat_write_header(ofmt, NULL) < 0) {
        set_err(err_buf, err_buf_sz, "avformat_write_header failed");
        goto cleanup;
    }

    /* Optional start seek */
    if (opts->start_sec > 0.0) {
        int64_t ts = (int64_t)(opts->start_sec * (double)AV_TIME_BASE);
        av_seek_frame(ifmt, -1, ts, AVSEEK_FLAG_BACKWARD);
    }

    /* Optional vf filter graph */
    if (venc && vdec && opts->vf_desc && *opts->vf_desc) {
        vf_graph = avfilter_graph_alloc();
        const AVFilter* bsrc = avfilter_get_by_name("buffer");
        const AVFilter* bsnk = avfilter_get_by_name("buffersink");
        AVFilterInOut* outputs = avfilter_inout_alloc();
        AVFilterInOut* inputs  = avfilter_inout_alloc();
        char args[256];
        snprintf(args, sizeof(args), "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=1/1",
                 vdec->width, vdec->height, (int)vdec->pix_fmt,
                 venc->time_base.num, venc->time_base.den);
        if (avfilter_graph_create_filter(&vf_src, bsrc, "in", args, NULL, vf_graph) >= 0 &&
            avfilter_graph_create_filter(&vf_sink, bsnk, "out", NULL, NULL, vf_graph) >= 0) {
            outputs->name = av_strdup("in");  outputs->filter_ctx = vf_src;  outputs->pad_idx = 0; outputs->next = NULL;
            inputs->name  = av_strdup("out"); inputs->filter_ctx  = vf_sink; inputs->pad_idx  = 0; inputs->next  = NULL;
            if (avfilter_graph_parse_ptr(vf_graph, opts->vf_desc, &inputs, &outputs, NULL) < 0 ||
                avfilter_graph_config(vf_graph, NULL) < 0) {
                avfilter_graph_free(&vf_graph); vf_src = NULL; vf_sink = NULL;
            }
        }
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
    }

    dec_f  = av_frame_alloc();
    filt_f = av_frame_alloc();
    enc_vf = av_frame_alloc();
    enc_af = av_frame_alloc();
    in_pkt  = av_packet_alloc();
    out_pkt = av_packet_alloc();

    if (venc) {
        enc_vf->format = venc->pix_fmt;
        enc_vf->width  = venc->width;
        enc_vf->height = venc->height;
        av_frame_get_buffer(enc_vf, 32);
    }

    int64_t v_pts = 0;
    int64_t a_pts = 0;
    double max_end = (opts->length_sec > 0.0) ? ((opts->start_sec > 0.0 ? opts->start_sec : 0.0) + opts->length_sec) : 0.0;

    while (av_read_frame(ifmt, in_pkt) >= 0) {
        AVStream* ist = ifmt->streams[in_pkt->stream_index];
        double pkt_sec = (in_pkt->pts != AV_NOPTS_VALUE) ? (double)in_pkt->pts * av_q2d(ist->time_base) : 0.0;
        if (max_end > 0.0 && pkt_sec > max_end) {
            av_packet_unref(in_pkt);
            break;
        }

        if (in_pkt->stream_index == in_vidx && out_vst) {
            if (v_copy) {
                in_pkt->stream_index = out_vst->index;
                av_packet_rescale_ts(in_pkt, ist->time_base, out_vst->time_base);
                in_pkt->pos = -1;
                av_interleaved_write_frame(ofmt, in_pkt);
            } else if (vdec && venc) {
                if (avcodec_send_packet(vdec, in_pkt) >= 0) {
                    while (avcodec_receive_frame(vdec, dec_f) == 0) {
                        AVFrame* src = dec_f;
                        if (vf_graph && vf_src && vf_sink) {
                            if (av_buffersrc_add_frame_flags(vf_src, dec_f, AV_BUFFERSRC_FLAG_KEEP_REF) >= 0 &&
                                av_buffersink_get_frame(vf_sink, filt_f) >= 0) {
                                src = filt_f;
                            }
                        }
                        sws = sws_getCachedContext(sws, src->width, src->height, (enum AVPixelFormat)src->format,
                                                   venc->width, venc->height, venc->pix_fmt, SWS_BILINEAR, NULL, NULL, NULL);
                        if (sws) {
                            av_frame_make_writable(enc_vf);
                            sws_scale(sws, (const uint8_t* const*)src->data, src->linesize, 0, src->height, enc_vf->data, enc_vf->linesize);
                            enc_vf->pts = v_pts++;
                            if (avcodec_send_frame(venc, enc_vf) >= 0) {
                                flush_encoder_packets(venc, ofmt, out_vst, out_pkt);
                            }
                        }
                        av_frame_unref(filt_f);
                        av_frame_unref(dec_f);
                    }
                }
            }
        } else if (in_pkt->stream_index == in_aidx && out_ast) {
            if (a_copy) {
                in_pkt->stream_index = out_ast->index;
                av_packet_rescale_ts(in_pkt, ist->time_base, out_ast->time_base);
                in_pkt->pos = -1;
                av_interleaved_write_frame(ofmt, in_pkt);
            } else if (adec && aenc && swr && afifo) {
                if (avcodec_send_packet(adec, in_pkt) >= 0) {
                    while (avcodec_receive_frame(adec, dec_f) == 0) {
                        int out_n = (int)swr_get_out_samples(swr, dec_f->nb_samples) + 32;
                        uint8_t** conv = NULL;
                        int linesize = 0;
                        if (av_samples_alloc_array_and_samples(&conv, &linesize, aenc->ch_layout.nb_channels, out_n, aenc->sample_fmt, 0) >= 0) {
                            int got = swr_convert(swr, conv, out_n, (const uint8_t**)dec_f->extended_data, dec_f->nb_samples);
                            if (got > 0) av_audio_fifo_write(afifo, (void**)conv, got);
                            av_freep(&conv[0]);
                            av_freep(&conv);
                        }
                        av_frame_unref(dec_f);

                        int fsz = aenc->frame_size > 0 ? aenc->frame_size : 1024;
                        while (av_audio_fifo_size(afifo) >= fsz) {
                            av_frame_unref(enc_af);
                            enc_af->nb_samples = fsz;
                            enc_af->format = aenc->sample_fmt;
                            av_channel_layout_copy(&enc_af->ch_layout, &aenc->ch_layout);
                            enc_af->sample_rate = aenc->sample_rate;
                            av_frame_get_buffer(enc_af, 0);
                            av_audio_fifo_read(afifo, (void**)enc_af->data, fsz);
                            enc_af->pts = a_pts;
                            a_pts += fsz;
                            if (avcodec_send_frame(aenc, enc_af) >= 0) {
                                flush_encoder_packets(aenc, ofmt, out_ast, out_pkt);
                            }
                        }
                    }
                }
            }
        }
        av_packet_unref(in_pkt);
    }

    /* Flush encoders */
    if (venc && out_vst) {
        avcodec_send_frame(venc, NULL);
        flush_encoder_packets(venc, ofmt, out_vst, out_pkt);
    }
    if (aenc && out_ast) {
        if (afifo && av_audio_fifo_size(afifo) > 0) {
            int rem = av_audio_fifo_size(afifo);
            av_frame_unref(enc_af);
            enc_af->nb_samples = rem;
            enc_af->format = aenc->sample_fmt;
            av_channel_layout_copy(&enc_af->ch_layout, &aenc->ch_layout);
            enc_af->sample_rate = aenc->sample_rate;
            av_frame_get_buffer(enc_af, 0);
            av_audio_fifo_read(afifo, (void**)enc_af->data, rem);
            enc_af->pts = a_pts;
            a_pts += rem;
            if (avcodec_send_frame(aenc, enc_af) >= 0) flush_encoder_packets(aenc, ofmt, out_ast, out_pkt);
        }
        avcodec_send_frame(aenc, NULL);
        flush_encoder_packets(aenc, ofmt, out_ast, out_pkt);
    }

    av_write_trailer(ofmt);
    ret = 0;

cleanup:
    if (vf_graph) avfilter_graph_free(&vf_graph);
    if (sws) sws_freeContext(sws);
    if (swr) swr_free(&swr);
    if (afifo) av_audio_fifo_free(afifo);
    av_frame_free(&dec_f); av_frame_free(&filt_f); av_frame_free(&enc_vf); av_frame_free(&enc_af);
    av_packet_free(&in_pkt); av_packet_free(&out_pkt);
    if (vdec) avcodec_free_context(&vdec);
    if (adec) avcodec_free_context(&adec);
    if (venc) avcodec_free_context(&venc);
    if (aenc) avcodec_free_context(&aenc);
    if (ofmt) {
        if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);
        avformat_free_context(ofmt);
    }
    if (ifmt) avformat_close_input(&ifmt);
    return ret;
}
