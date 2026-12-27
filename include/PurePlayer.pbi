; =============================================================================
; PurePlayer.pbi - PureBasic 6.50 x64 Include for PurePlayer.dll
; Full libmpv-2.dll Parity + FASM x64 + FFmpeg 9.1 (lavfi/D3D11VA) + RubberBand R3
; =============================================================================

DeclareModule PurePlayer
  ; Playback states
  #STATE_IDLE       = 0
  #STATE_PLAYING    = 1
  #STATE_PAUSED     = 2
  #STATE_EOF        = 3
  #STATE_STOPPED    = 4

  ; Events (exact libmpv mpv_event_id values)
  #EVENT_NONE               = 0
  #EVENT_SHUTDOWN           = 1
  #EVENT_LOG_MESSAGE        = 2
  #EVENT_GET_PROPERTY_REPLY = 3
  #EVENT_SET_PROPERTY_REPLY = 4
  #EVENT_COMMAND_REPLY      = 5
  #EVENT_START_FILE         = 6
  #EVENT_END_FILE           = 7
  #EVENT_FILE_LOADED        = 8
  #EVENT_VIDEO_RECONFIG     = 17
  #EVENT_AUDIO_RECONFIG     = 18
  #EVENT_SEEK               = 20
  #EVENT_PLAYBACK_RESTART   = 21
  #EVENT_PROPERTY_CHANGE    = 22
  #EVENT_HOOK               = 25

  ; RubberBand v4.0 Options
  #RB_PROCESS_OFFLINE     = $00000000
  #RB_PROCESS_REALTIME    = $00000001
  #RB_TRANSIENTS_CRISP    = $00000000
  #RB_TRANSIENTS_MIXED    = $00000100
  #RB_TRANSIENTS_SMOOTH   = $00000200
  #RB_DETECTOR_COMPOUND   = $00000000
  #RB_DETECTOR_PERCUSSIVE = $00000400
  #RB_DETECTOR_SOFT       = $00000800
  #RB_PHASE_LAMINAR       = $00000000
  #RB_PHASE_INDEPENDENT   = $00002000
  #RB_WINDOW_STANDARD     = $00000000
  #RB_WINDOW_SHORT        = $00100000
  #RB_WINDOW_LONG         = $00200000
  #RB_SMOOTHING_OFF       = $00000000
  #RB_SMOOTHING_ON        = $00800000
  #RB_FORMANT_SHIFTED     = $00000000
  #RB_FORMANT_PRESERVED   = $01000000
  #RB_PITCH_HIGH_SPEED    = $00000000
  #RB_PITCH_HIGH_QUALITY  = $02000000
  #RB_PITCH_HIGH_CONSIST  = $04000000
  #RB_CHANNELS_APART      = $00000000
  #RB_CHANNELS_TOGETHER   = $10000000
  #RB_ENGINE_FASTER       = $00000000
  #RB_ENGINE_FINER        = $20000000
  #RB_DEFAULT_OPTIONS     = $35000101

  PrototypeC.l ProtoGetVersion()
  PrototypeC.i ProtoCreate()
  PrototypeC   ProtoDestroy(ctx.i)
  PrototypeC.l ProtoSetHwnd(ctx.i, hwnd.i)
  PrototypeC.l ProtoResize(ctx.i, w.l, h.l)
  PrototypeC.l ProtoStr1(ctx.i, utf8Str.p-utf8)
  PrototypeC.l ProtoStrInt(ctx.i, utf8Str.p-utf8, val.l)
  PrototypeC.l ProtoCtxOnly(ctx.i)
  PrototypeC.l ProtoSetDouble(ctx.i, val.d)
  PrototypeC.d ProtoGetDouble(ctx.i)
  PrototypeC.l ProtoSetInt(ctx.i, val.l)
  PrototypeC.l ProtoGetInt(ctx.i)
  PrototypeC.l ProtoSetABLoop(ctx.i, aSec.d, bSec.d)
  PrototypeC.l ProtoGetTwoInt(ctx.i, *a, *b)
  PrototypeC.l ProtoSetVideoEQ(ctx.i, brightness.f, contrast.f, saturation.f, gamma.f)
  PrototypeC.l ProtoSetVideoFlip(ctx.i, flipX.l, flipY.l)
  PrototypeC.l ProtoSetGpuOptions(ctx.i, scaleMode.l, deband.l, dither.l)
  PrototypeC.l ProtoSetTscale(ctx.i, tscaleName.p-utf8, enableInterp.l)
  PrototypeC.l ProtoOscMouse(ctx.i, msg.l, x.l, y.l, vw.l, vh.l, wheelDelta.l)
  PrototypeC.l ProtoSpdifTest(ctx.i, *outBuf, outCap.l)
  PrototypeC.l ProtoMpvStreamCbAddRo(ctx.i, protocol.p-utf8, *userData, *openFn)
  PrototypeC.l ProtoGetVideoFrame(ctx.i, *dst, dstBytes.l)
  PrototypeC.i ProtoGetPtr(ctx.i)
  PrototypeC.l ProtoChapterInfo(ctx.i, idx.l, *outStart, *outEnd, *titleBuf, titleSz.l)
  PrototypeC.l ProtoMetadata(ctx.i, key.p-utf8, *valBuf, valSz.l)
  PrototypeC.l ProtoTrackInfo(ctx.i, trackType.l, idx.l, *langBuf, lsz.l, *titleBuf, tsz.l, *codecBuf, csz.l)

  ; Direct RubberBand R3 Interleaved
  PrototypeC.i ProtoRbCreate(rate.l, channels.l, options.l)
  PrototypeC   ProtoRbDestroy(rb.i)
  PrototypeC   ProtoRbReset(rb.i)
  PrototypeC   ProtoRbSetDouble(rb.i, val.d)
  PrototypeC   ProtoRbProcess(rb.i, *inPcm, frames.l, finalBlock.l)
  PrototypeC.l ProtoRbRetrieve(rb.i, *outPcm, maxFrames.l)
  PrototypeC.l ProtoRbGetInt(rb.i)

  ; libmpv compatible
  PrototypeC.i ProtoMpvCreateClient(ctx.i, name.p-utf8)
  PrototypeC.l ProtoMpvSetPropStr(ctx.i, name.p-utf8, val.p-utf8)
  PrototypeC.i ProtoMpvGetPropStr(ctx.i, name.p-utf8)
  PrototypeC.l ProtoMpvCmdStr(ctx.i, cmd.p-utf8)
  PrototypeC.l ProtoMpvObserve(ctx.i, userdata.q, name.p-utf8, format.l)
  PrototypeC.l ProtoMpvUnobserve(ctx.i, userdata.q)
  PrototypeC.l ProtoMpvHookAdd(ctx.i, userdata.q, name.p-utf8, priority.l)
  PrototypeC.l ProtoMpvHookContinue(ctx.i, id.q)
  PrototypeC.i ProtoMpvWaitEvent(ctx.i, timeout.d)
  PrototypeC   ProtoMpvWaitAsync(ctx.i)
  PrototypeC   ProtoMpvFree(*ptr)

  Global Lib.i
  Global GetVersion.ProtoGetVersion
  Global Create.ProtoCreate
  Global Destroy.ProtoDestroy
  Global SetHwnd.ProtoSetHwnd
  Global Resize.ProtoResize
  Global Load.ProtoStr1
  Global Play.ProtoCtxOnly
  Global Pause.ProtoCtxOnly
  Global TogglePause.ProtoCtxOnly
  Global Stop.ProtoCtxOnly
  Global Seek.ProtoSetDouble
  Global SeekRelative.ProtoSetDouble
  Global FrameStep.ProtoCtxOnly
  Global FrameBackStep.ProtoCtxOnly

  Global SetSpeed.ProtoSetDouble
  Global GetSpeed.ProtoGetDouble
  Global SetPitchScale.ProtoSetDouble
  Global GetPitchScale.ProtoGetDouble
  Global SetPitchSemitones.ProtoSetDouble
  Global GetPitchSemitones.ProtoGetDouble
  Global SetPitchCorrection.ProtoSetInt
  Global GetPitchCorrection.ProtoGetInt
  Global SetFormantScale.ProtoSetDouble
  Global GetFormantScale.ProtoGetDouble
  Global SetRubberbandOptions.ProtoSetInt
  Global GetRubberbandOptions.ProtoGetInt
  Global GetRubberbandEngineVersion.ProtoGetInt

  Global SetVolume.ProtoSetDouble
  Global GetVolume.ProtoGetDouble
  Global SetMute.ProtoSetInt
  Global GetMute.ProtoGetInt
  Global SetAudioDelay.ProtoSetDouble
  Global GetAudioDelay.ProtoGetDouble
  Global SetLoop.ProtoSetInt
  Global GetLoop.ProtoGetInt
  Global SetABLoop.ProtoSetABLoop
  Global SetAudioTrack.ProtoSetInt
  Global SetVideoTrack.ProtoSetInt
  Global GetTrackCounts.ProtoGetTwoInt

  Global SetKeepAspect.ProtoSetInt
  Global SetVideoEQ.ProtoSetVideoEQ
  Global SetVideoFlip.ProtoSetVideoFlip
  Global SetVideoRotate.ProtoSetInt
  Global GetHdrMode.ProtoGetInt
  Global SetHwdec.ProtoSetInt
  Global GetHwdecActive.ProtoGetInt
  Global SetGpuOptions.ProtoSetGpuOptions
  Global SetGpuApi.ProtoStr1
  Global GetGpuApi.ProtoGetPtr
  Global SetGlslShaders.ProtoStr1
  Global SetTscale.ProtoSetTscale
  Global SetLutFile.ProtoStr1
  Global SetGpuCacheDir.ProtoStr1
  Global SetIccProfile.ProtoStr1
  Global SetStatsVisible.ProtoSetInt
  Global SetStatsPage.ProtoSetInt
  Global ConsoleToggle.ProtoCtxOnly
  Global ConsoleInput.ProtoStr1
  Global SetOscEnabled.ProtoSetInt
  Global OscMouse.ProtoOscMouse
  Global SetAutoload.ProtoSetInt
  Global ScreenshotGpuBMP.ProtoStr1
  Global SetAudioExclusive.ProtoSetInt
  Global SetAudioSpdif.ProtoStr1
  Global SpdifTestPacket.ProtoSpdifTest
  Global SetIpcServer.ProtoStr1
  Global LoadInputConf.ProtoStr1
  Global SendKey.ProtoStr1
  Global Discnav.ProtoStr1
  Global SetVF.ProtoStr1
  Global SetAF.ProtoStr1
  Global GetVideoSize.ProtoGetTwoInt
  Global GetVideoFPS.ProtoGetDouble
  Global GetAudioInfo.ProtoGetTwoInt
  Global GetVideoFrame.ProtoGetVideoFrame
  Global ScreenshotBMP.ProtoStr1

  Global SubAdd.ProtoStr1
  Global SetSubTrack.ProtoSetInt
  Global GetSubTrackCount.ProtoGetInt
  Global SetSubVisibility.ProtoSetInt
  Global SetSubDelay.ProtoSetDouble
  Global SetSubScale.ProtoSetDouble
  Global SetSubPos.ProtoSetDouble
  Global SetSubColor.ProtoSetInt
  Global OsdShowText.ProtoStrInt
  Global SetOsdLevel.ProtoSetInt

  Global GetChapterCount.ProtoGetInt
  Global GetChapterInfo.ProtoChapterInfo
  Global SeekChapter.ProtoSetInt
  Global GetMetadata.ProtoMetadata
  Global GetTrackInfo.ProtoTrackInfo

  Global PlaylistClear.ProtoCtxOnly
  Global PlaylistAdd.ProtoStr1
  Global PlaylistCount.ProtoGetInt
  Global PlaylistGetPos.ProtoGetInt
  Global PlaylistSetPos.ProtoSetInt
  Global PlaylistNext.ProtoCtxOnly
  Global PlaylistPrev.ProtoCtxOnly
  Global PlaylistRemove.ProtoSetInt
  Global PlaylistLoadM3U.ProtoStrInt

  Global LuaLoadFile.ProtoStr1
  Global LuaEval.ProtoStr1
  Global LuaGetLastError.ProtoGetPtr
  Global JsLoadFile.ProtoStr1
  Global JsEval.ProtoStr1
  Global JsGetLastError.ProtoGetPtr
  Global LoadCPlugin.ProtoStr1
  Global AudioAdd.ProtoStr1
  Global VideoAdd.ProtoStr1
  Global SubReload.ProtoCtxOnly
  Global SetSecondarySub.ProtoSetInt
  Global SetLavfiComplex.ProtoStr1

  Global GetPosition.ProtoGetDouble
  Global GetDuration.ProtoGetDouble
  Global GetState.ProtoGetInt
  Global PollEvent.ProtoGetInt
  Global GetLastError.ProtoGetInt

  Global RbCreate.ProtoRbCreate
  Global RbDestroy.ProtoRbDestroy
  Global RbReset.ProtoRbReset
  Global RbSetSpeed.ProtoRbSetDouble
  Global RbSetPitchScale.ProtoRbSetDouble
  Global RbSetPitchSemitones.ProtoRbSetDouble
  Global RbSetFormantScale.ProtoRbSetDouble
  Global RbProcessInterleaved.ProtoRbProcess
  Global RbAvailable.ProtoRbGetInt
  Global RbRetrieveInterleaved.ProtoRbRetrieve
  Global RbGetLatency.ProtoRbGetInt
  Global RbGetEngineVersion.ProtoRbGetInt

  Global MpvStreamCbAddRo.ProtoMpvStreamCbAddRo
  Global MpvCreateClient.ProtoMpvCreateClient
  Global MpvCreateWeakClient.ProtoMpvCreateClient
  Global MpvLoadConfigFile.ProtoStr1
  Global MpvSetPropertyString.ProtoMpvSetPropStr
  Global MpvDelProperty.ProtoStr1
  Global MpvGetPropertyString.ProtoMpvGetPropStr
  Global MpvGetPropertyOsdString.ProtoMpvGetPropStr
  Global MpvCommandString.ProtoMpvCmdStr
  Global MpvObserveProperty.ProtoMpvObserve
  Global MpvUnobserveProperty.ProtoMpvUnobserve
  Global MpvHookAdd.ProtoMpvHookAdd
  Global MpvHookContinue.ProtoMpvHookContinue
  Global MpvWaitAsyncRequests.ProtoMpvWaitAsync
  Global MpvWaitEvent.ProtoMpvWaitEvent
  Global MpvRequestLogMessages.ProtoStr1
  Global MpvFree.ProtoMpvFree

  Declare.i Init(dllPath.s = "PurePlayer.dll")
  Declare   Free()
EndDeclareModule

Module PurePlayer
  Procedure.i Init(dllPath.s = "PurePlayer.dll")
    If Lib : ProcedureReturn #True : EndIf
    Lib = OpenLibrary(#PB_Any, dllPath)
    If Not Lib : ProcedureReturn #False : EndIf

    GetVersion                 = GetFunction(Lib, "pp_get_version")
    Create                     = GetFunction(Lib, "pp_create")
    Destroy                    = GetFunction(Lib, "pp_destroy")
    SetHwnd                    = GetFunction(Lib, "pp_set_hwnd")
    Resize                     = GetFunction(Lib, "pp_resize")
    Load                       = GetFunction(Lib, "pp_load")
    Play                       = GetFunction(Lib, "pp_play")
    Pause                      = GetFunction(Lib, "pp_pause")
    TogglePause                = GetFunction(Lib, "pp_toggle_pause")
    Stop                       = GetFunction(Lib, "pp_stop")
    Seek                       = GetFunction(Lib, "pp_seek")
    SeekRelative               = GetFunction(Lib, "pp_seek_relative")
    FrameStep                  = GetFunction(Lib, "pp_frame_step")
    FrameBackStep              = GetFunction(Lib, "pp_frame_back_step")
    SetSpeed                   = GetFunction(Lib, "pp_set_speed")
    GetSpeed                   = GetFunction(Lib, "pp_get_speed")
    SetPitchScale              = GetFunction(Lib, "pp_set_pitch_scale")
    GetPitchScale              = GetFunction(Lib, "pp_get_pitch_scale")
    SetPitchSemitones          = GetFunction(Lib, "pp_set_pitch_semitones")
    GetPitchSemitones          = GetFunction(Lib, "pp_get_pitch_semitones")
    SetPitchCorrection         = GetFunction(Lib, "pp_set_pitch_correction")
    GetPitchCorrection         = GetFunction(Lib, "pp_get_pitch_correction")
    SetFormantScale            = GetFunction(Lib, "pp_set_formant_scale")
    GetFormantScale            = GetFunction(Lib, "pp_get_formant_scale")
    SetRubberbandOptions       = GetFunction(Lib, "pp_set_rubberband_options")
    GetRubberbandOptions       = GetFunction(Lib, "pp_get_rubberband_options")
    GetRubberbandEngineVersion = GetFunction(Lib, "pp_get_rubberband_engine_version")
    SetVolume                  = GetFunction(Lib, "pp_set_volume")
    GetVolume                  = GetFunction(Lib, "pp_get_volume")
    SetMute                    = GetFunction(Lib, "pp_set_mute")
    GetMute                    = GetFunction(Lib, "pp_get_mute")
    SetAudioDelay              = GetFunction(Lib, "pp_set_audio_delay")
    GetAudioDelay              = GetFunction(Lib, "pp_get_audio_delay")
    SetLoop                    = GetFunction(Lib, "pp_set_loop")
    GetLoop                    = GetFunction(Lib, "pp_get_loop")
    SetABLoop                  = GetFunction(Lib, "pp_set_ab_loop")
    SetAudioTrack              = GetFunction(Lib, "pp_set_audio_track")
    SetVideoTrack              = GetFunction(Lib, "pp_set_video_track")
    GetTrackCounts             = GetFunction(Lib, "pp_get_track_counts")
    SetKeepAspect              = GetFunction(Lib, "pp_set_keep_aspect")
    SetVideoEQ                 = GetFunction(Lib, "pp_set_video_eq")
    SetVideoFlip               = GetFunction(Lib, "pp_set_video_flip")
    SetVideoRotate             = GetFunction(Lib, "pp_set_video_rotate")
    GetHdrMode                 = GetFunction(Lib, "pp_get_hdr_mode")
    SetHwdec                   = GetFunction(Lib, "pp_set_hwdec")
    GetHwdecActive             = GetFunction(Lib, "pp_get_hwdec_active")
    SetGpuOptions              = GetFunction(Lib, "pp_set_gpu_options")
    SetGpuApi                  = GetFunction(Lib, "pp_set_gpu_api")
    GetGpuApi                  = GetFunction(Lib, "pp_get_gpu_api")
    SetGlslShaders             = GetFunction(Lib, "pp_set_glsl_shaders")
    SetTscale                  = GetFunction(Lib, "pp_set_tscale")
    SetLutFile                 = GetFunction(Lib, "pp_set_lut_file")
    SetGpuCacheDir             = GetFunction(Lib, "pp_set_gpu_cache_dir")
    SetIccProfile              = GetFunction(Lib, "pp_set_icc_profile")
    SetStatsVisible            = GetFunction(Lib, "pp_set_stats_visible")
    SetStatsPage               = GetFunction(Lib, "pp_set_stats_page")
    ConsoleToggle              = GetFunction(Lib, "pp_console_toggle")
    ConsoleInput               = GetFunction(Lib, "pp_console_input")
    SetOscEnabled              = GetFunction(Lib, "pp_set_osc_enabled")
    OscMouse                   = GetFunction(Lib, "pp_osc_mouse")
    SetAutoload                = GetFunction(Lib, "pp_set_autoload")
    ScreenshotGpuBMP           = GetFunction(Lib, "pp_screenshot_gpu_bmp")
    SetAudioExclusive          = GetFunction(Lib, "pp_set_audio_exclusive")
    SetAudioSpdif              = GetFunction(Lib, "pp_set_audio_spdif")
    SpdifTestPacket            = GetFunction(Lib, "pp_spdif_test_packet")
    SetIpcServer               = GetFunction(Lib, "pp_set_ipc_server")
    LoadInputConf              = GetFunction(Lib, "pp_load_input_conf")
    SendKey                    = GetFunction(Lib, "pp_send_key")
    Discnav                    = GetFunction(Lib, "pp_discnav")
    SetVF                      = GetFunction(Lib, "pp_set_vf")
    SetAF                      = GetFunction(Lib, "pp_set_af")
    GetVideoSize               = GetFunction(Lib, "pp_get_video_size")
    GetVideoFPS                = GetFunction(Lib, "pp_get_video_fps")
    GetAudioInfo               = GetFunction(Lib, "pp_get_audio_info")
    GetVideoFrame              = GetFunction(Lib, "pp_get_video_frame")
    ScreenshotBMP              = GetFunction(Lib, "pp_screenshot_bmp")
    SubAdd                     = GetFunction(Lib, "pp_sub_add")
    SetSubTrack                = GetFunction(Lib, "pp_set_sub_track")
    GetSubTrackCount           = GetFunction(Lib, "pp_get_sub_track_count")
    SetSubVisibility           = GetFunction(Lib, "pp_set_sub_visibility")
    SetSubDelay                = GetFunction(Lib, "pp_set_sub_delay")
    SetSubScale                = GetFunction(Lib, "pp_set_sub_scale")
    SetSubPos                  = GetFunction(Lib, "pp_set_sub_pos")
    SetSubColor                = GetFunction(Lib, "pp_set_sub_color")
    OsdShowText                = GetFunction(Lib, "pp_osd_show_text")
    SetOsdLevel                = GetFunction(Lib, "pp_set_osd_level")
    GetChapterCount            = GetFunction(Lib, "pp_get_chapter_count")
    GetChapterInfo             = GetFunction(Lib, "pp_get_chapter_info")
    SeekChapter                = GetFunction(Lib, "pp_seek_chapter")
    GetMetadata                = GetFunction(Lib, "pp_get_metadata")
    GetTrackInfo               = GetFunction(Lib, "pp_get_track_info")
    PlaylistClear              = GetFunction(Lib, "pp_playlist_clear")
    PlaylistAdd                = GetFunction(Lib, "pp_playlist_add")
    PlaylistCount              = GetFunction(Lib, "pp_playlist_count")
    PlaylistGetPos             = GetFunction(Lib, "pp_playlist_get_pos")
    PlaylistSetPos             = GetFunction(Lib, "pp_playlist_set_pos")
    PlaylistNext               = GetFunction(Lib, "pp_playlist_next")
    PlaylistPrev               = GetFunction(Lib, "pp_playlist_prev")
    PlaylistRemove             = GetFunction(Lib, "pp_playlist_remove")
    PlaylistLoadM3U            = GetFunction(Lib, "pp_playlist_load_m3u")
    LuaLoadFile                = GetFunction(Lib, "pp_lua_load_file")
    LuaEval                    = GetFunction(Lib, "pp_lua_eval")
    LuaGetLastError            = GetFunction(Lib, "pp_lua_get_last_error")
    JsLoadFile                 = GetFunction(Lib, "pp_js_load_file")
    JsEval                     = GetFunction(Lib, "pp_js_eval")
    JsGetLastError             = GetFunction(Lib, "pp_js_get_last_error")
    LoadCPlugin                = GetFunction(Lib, "pp_load_cplugin")
    AudioAdd                   = GetFunction(Lib, "pp_audio_add")
    VideoAdd                   = GetFunction(Lib, "pp_video_add")
    SubReload                  = GetFunction(Lib, "pp_sub_reload")
    SetSecondarySub            = GetFunction(Lib, "pp_set_secondary_sub")
    SetLavfiComplex            = GetFunction(Lib, "pp_set_lavfi_complex")
    GetPosition                = GetFunction(Lib, "pp_get_position")
    GetDuration                = GetFunction(Lib, "pp_get_duration")
    GetState                   = GetFunction(Lib, "pp_get_state")
    PollEvent                  = GetFunction(Lib, "pp_poll_event")
    GetLastError               = GetFunction(Lib, "pp_get_last_error")

    RbCreate                   = GetFunction(Lib, "pp_rb_create")
    RbDestroy                  = GetFunction(Lib, "pp_rb_destroy")
    RbReset                    = GetFunction(Lib, "pp_rb_reset")
    RbSetSpeed                 = GetFunction(Lib, "pp_rb_set_speed")
    RbSetPitchScale            = GetFunction(Lib, "pp_rb_set_pitch_scale")
    RbSetPitchSemitones        = GetFunction(Lib, "pp_rb_set_pitch_semitones")
    RbSetFormantScale          = GetFunction(Lib, "pp_rb_set_formant_scale")
    RbProcessInterleaved       = GetFunction(Lib, "pp_rb_process_interleaved")
    RbAvailable                = GetFunction(Lib, "pp_rb_available")
    RbRetrieveInterleaved      = GetFunction(Lib, "pp_rb_retrieve_interleaved")
    RbGetLatency               = GetFunction(Lib, "pp_rb_get_latency")
    RbGetEngineVersion         = GetFunction(Lib, "pp_rb_get_engine_version")

    MpvStreamCbAddRo           = GetFunction(Lib, "mpv_stream_cb_add_ro")
    MpvCreateClient            = GetFunction(Lib, "mpv_create_client")
    MpvCreateWeakClient        = GetFunction(Lib, "mpv_create_weak_client")
    MpvLoadConfigFile          = GetFunction(Lib, "mpv_load_config_file")
    MpvSetPropertyString       = GetFunction(Lib, "mpv_set_property_string")
    MpvDelProperty             = GetFunction(Lib, "mpv_del_property")
    MpvGetPropertyString       = GetFunction(Lib, "mpv_get_property_string")
    MpvGetPropertyOsdString    = GetFunction(Lib, "mpv_get_property_osd_string")
    MpvCommandString           = GetFunction(Lib, "mpv_command_string")
    MpvObserveProperty         = GetFunction(Lib, "mpv_observe_property")
    MpvUnobserveProperty       = GetFunction(Lib, "mpv_unobserve_property")
    MpvHookAdd                 = GetFunction(Lib, "mpv_hook_add")
    MpvHookContinue            = GetFunction(Lib, "mpv_hook_continue")
    MpvWaitAsyncRequests       = GetFunction(Lib, "mpv_wait_async_requests")
    MpvWaitEvent               = GetFunction(Lib, "mpv_wait_event")
    MpvRequestLogMessages      = GetFunction(Lib, "mpv_request_log_messages")
    MpvFree                    = GetFunction(Lib, "mpv_free")

    ProcedureReturn #True
  EndProcedure

  Procedure Free()
    If Lib
      CloseLibrary(Lib)
      Lib = 0
    EndIf
  EndProcedure
EndModule
