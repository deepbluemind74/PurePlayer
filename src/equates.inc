; =============================================================================
; PurePlayer.dll - FASM x64 Equates, Structs, COM Vtables & Constants
; Single-DLL Multimedia Engine (Media Foundation + D3D11 + WASAPI + RubberBand R3)
; =============================================================================

; Version
PP_VERSION_MAJOR    equ 1
PP_VERSION_MINOR    equ 0
PP_VERSION_PATCH    equ 0
PP_VERSION_INT      equ ((PP_VERSION_MAJOR shl 16) or (PP_VERSION_MINOR shl 8) or PP_VERSION_PATCH)

; Playback states
PP_STATE_IDLE       equ 0
PP_STATE_PLAYING    equ 1
PP_STATE_PAUSED     equ 2
PP_STATE_EOF        equ 3
PP_STATE_STOPPED    equ 4

; Events (matching mpv_event_id values!)
MPV_EVENT_NONE              equ 0
MPV_EVENT_SHUTDOWN          equ 1
MPV_EVENT_START_FILE        equ 6
MPV_EVENT_END_FILE          equ 7
MPV_EVENT_FILE_LOADED       equ 8
MPV_EVENT_IDLE              equ 11
MPV_EVENT_TICK              equ 14
MPV_EVENT_VIDEO_RECONFIG    equ 17
MPV_EVENT_AUDIO_RECONFIG    equ 18
MPV_EVENT_SEEK              equ 20
MPV_EVENT_PLAYBACK_RESTART  equ 21

; mpv_format
MPV_FORMAT_NONE             equ 0
MPV_FORMAT_STRING           equ 1
MPV_FORMAT_OSD_STRING       equ 2
MPV_FORMAT_FLAG             equ 3
MPV_FORMAT_INT64            equ 4
MPV_FORMAT_DOUBLE           equ 5

; mpv_error
MPV_ERROR_SUCCESS           equ 0
MPV_ERROR_EVENT_QUEUE_FULL  equ -1
MPV_ERROR_NOMEM             equ -2
MPV_ERROR_UNINITIALIZED     equ -3
MPV_ERROR_INVALID_PARAMETER equ -4
MPV_ERROR_OPTION_NOT_FOUND  equ -5
MPV_ERROR_OPTION_FORMAT     equ -6
MPV_ERROR_OPTION_ERROR      equ -7
MPV_ERROR_PROPERTY_NOT_FOUND equ -8
MPV_ERROR_PROPERTY_FORMAT   equ -9
MPV_ERROR_PROPERTY_UNAVAILABLE equ -10
MPV_ERROR_PROPERTY_ERROR    equ -11
MPV_ERROR_COMMAND           equ -12
MPV_ERROR_LOADING_FAILED    equ -13
MPV_ERROR_AO_INIT_FAILED    equ -14
MPV_ERROR_VO_INIT_FAILED    equ -15
MPV_ERROR_NOTHING_TO_PLAY   equ -16
MPV_ERROR_UNKNOWN_FORMAT    equ -17
MPV_ERROR_UNSUPPORTED       equ -18
MPV_ERROR_NOT_IMPLEMENTED   equ -19
MPV_ERROR_GENERIC           equ -20

MPV_CLIENT_API_VERSION_VAL  equ ((2 shl 16) or 7)

; RubberBand Options (exact rubberband-c.h flags)
RB_OPT_PROCESS_OFFLINE      equ 0x00000000
RB_OPT_PROCESS_REALTIME     equ 0x00000001
RB_OPT_TRANSIENTS_CRISP     equ 0x00000000
RB_OPT_TRANSIENTS_MIXED     equ 0x00000100
RB_OPT_TRANSIENTS_SMOOTH    equ 0x00000200
RB_OPT_DETECTOR_COMPOUND    equ 0x00000000
RB_OPT_DETECTOR_PERCUSSIVE  equ 0x00000400
RB_OPT_DETECTOR_SOFT        equ 0x00000800
RB_OPT_PHASE_LAMINAR        equ 0x00000000
RB_OPT_PHASE_INDEPENDENT    equ 0x00002000
RB_OPT_WINDOW_STANDARD      equ 0x00000000
RB_OPT_WINDOW_SHORT         equ 0x00100000
RB_OPT_WINDOW_LONG          equ 0x00200000
RB_OPT_SMOOTHING_OFF        equ 0x00000000
RB_OPT_SMOOTHING_ON         equ 0x00800000
RB_OPT_FORMANT_SHIFTED      equ 0x00000000
RB_OPT_FORMANT_PRESERVED    equ 0x01000000
RB_OPT_PITCH_HIGH_SPEED     equ 0x00000000
RB_OPT_PITCH_HIGH_QUALITY   equ 0x02000000
RB_OPT_PITCH_HIGH_CONSIST   equ 0x04000000
RB_OPT_CHANNELS_APART       equ 0x00000000
RB_OPT_CHANNELS_TOGETHER    equ 0x10000000
RB_OPT_ENGINE_FASTER        equ 0x00000000
RB_OPT_ENGINE_FINER         equ 0x20000000

; Default highest quality real-time RubberBand options (matching mpv af_rubberband.c R3 defaults)
RB_DEFAULT_OPTIONS          equ (RB_OPT_PROCESS_REALTIME or RB_OPT_ENGINE_FINER or RB_OPT_CHANNELS_TOGETHER or RB_OPT_PITCH_HIGH_CONSIST or RB_OPT_FORMANT_PRESERVED or RB_OPT_TRANSIENTS_MIXED)

; Windows constants
HEAP_ZERO_MEMORY            equ 0x00000008
COINIT_MULTITHREADED        equ 0x0
CLSCTX_ALL                  equ 0x17
CP_UTF8                     equ 65001
INFINITE                    equ 0xFFFFFFFF
WAIT_OBJECT_0               equ 0
GENERIC_WRITE               equ 0x40000000
CREATE_ALWAYS               equ 2
FILE_ATTRIBUTE_NORMAL       equ 0x80
INVALID_HANDLE_VALUE        equ -1

; Media Foundation constants
MF_VERSION_VAL              equ 0x20070
MFSTARTUP_FULL              equ 0
MF_SOURCE_READER_ALL_STREAMS        equ 0xFFFFFFFE
MF_SOURCE_READER_ANY_STREAM         equ 0xFFFFFFFE
MF_SOURCE_READER_FIRST_AUDIO_STREAM equ 0xFFFFFFFD
MF_SOURCE_READER_FIRST_VIDEO_STREAM equ 0xFFFFFFFC
MF_SOURCE_READER_MEDIASOURCE        equ 0xFFFFFFFF
MF_SOURCE_READERF_ERROR             equ 0x00000001
MF_SOURCE_READERF_ENDOFSTREAM       equ 0x00000002
MF_SOURCE_READERF_NEWSTREAM         equ 0x00000004
MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED equ 0x00000020
VT_I8                       equ 20
VT_UI8                      equ 21

; WASAPI constants
eRender                     equ 0
eConsole                    equ 0
AUDCLNT_SHAREMODE_SHARED    equ 0
AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM       equ 0x80000000
AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY  equ 0x08000000
AUDCLNT_INIT_FLAGS          equ (AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM or AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY)
WAVE_FORMAT_IEEE_FLOAT      equ 3

; Direct3D 11 / DXGI constants
D3D_DRIVER_TYPE_HARDWARE    equ 1
D3D_DRIVER_TYPE_WARP        equ 5
D3D11_SDK_VERSION           equ 7
DXGI_FORMAT_B8G8R8A8_UNORM  equ 87
DXGI_USAGE_RENDER_TARGET_OUTPUT equ 0x20
DXGI_SWAP_EFFECT_DISCARD    equ 0
D3D11_USAGE_DYNAMIC         equ 2
D3D11_BIND_SHADER_RESOURCE  equ 0x08
D3D11_BIND_CONSTANT_BUFFER  equ 0x04
D3D11_CPU_ACCESS_WRITE      equ 0x10000
D3D11_MAP_WRITE_DISCARD     equ 4
D3D11_FILTER_MIN_MAG_MIP_LINEAR equ 0x15
D3D11_TEXTURE_ADDRESS_CLAMP equ 3
D3D11_COMPARISON_NEVER      equ 1
D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST equ 4

; Verified COM Vtable byte offsets (extracted directly from MinGW Windows SDK headers)
VT_IUnknown_Release                         equ 16
VT_IMFAttributes_GetUINT32                  equ 56
VT_IMFAttributes_GetUINT64                  equ 64
VT_IMFAttributes_SetUINT32                  equ 168
VT_IMFAttributes_SetGUID                    equ 192
VT_IMFSourceReader_GetStreamSelection       equ 24
VT_IMFSourceReader_SetStreamSelection       equ 32
VT_IMFSourceReader_GetNativeMediaType       equ 40
VT_IMFSourceReader_GetCurrentMediaType      equ 48
VT_IMFSourceReader_SetCurrentMediaType      equ 56
VT_IMFSourceReader_SetCurrentPosition       equ 64
VT_IMFSourceReader_ReadSample               equ 72
VT_IMFSourceReader_Flush                    equ 80
VT_IMFSourceReader_GetPresentationAttribute equ 96
VT_IMFSample_GetSampleTime                  equ 280
VT_IMFSample_GetSampleDuration              equ 296
VT_IMFSample_ConvertToContiguousBuffer      equ 328
VT_IMFMediaBuffer_Lock                      equ 24
VT_IMFMediaBuffer_Unlock                    equ 32
VT_IMFMediaBuffer_GetCurrentLength          equ 40
VT_IMMDeviceEnumerator_GetDefaultAudioEndpoint equ 32
VT_IMMDevice_Activate                       equ 24
VT_IAudioClient_Initialize                  equ 24
VT_IAudioClient_GetBufferSize               equ 32
VT_IAudioClient_GetCurrentPadding           equ 48
VT_IAudioClient_GetMixFormat                equ 64
VT_IAudioClient_Start                       equ 80
VT_IAudioClient_Stop                        equ 88
VT_IAudioClient_Reset                       equ 96
VT_IAudioClient_GetService                  equ 112
VT_IAudioRenderClient_GetBuffer             equ 24
VT_IAudioRenderClient_ReleaseBuffer         equ 32
VT_IDXGISwapChain_Present                   equ 64
VT_IDXGISwapChain_GetBuffer                 equ 72
VT_IDXGISwapChain_ResizeBuffers             equ 104
VT_ID3D11Device_CreateBuffer                equ 24
VT_ID3D11Device_CreateTexture2D             equ 40
VT_ID3D11Device_CreateShaderResourceView    equ 56
VT_ID3D11Device_CreateRenderTargetView      equ 72
VT_ID3D11Device_CreateVertexShader          equ 96
VT_ID3D11Device_CreatePixelShader           equ 120
VT_ID3D11Device_CreateSamplerState          equ 184
VT_ID3D11DeviceContext_VSSetShader          equ 88
VT_ID3D11DeviceContext_PSSetShader          equ 72
VT_ID3D11DeviceContext_PSSetShaderResources equ 64
VT_ID3D11DeviceContext_PSSetSamplers        equ 80
VT_ID3D11DeviceContext_PSSetConstantBuffers equ 128
VT_ID3D11DeviceContext_IASetPrimitiveTopology equ 192
VT_ID3D11DeviceContext_IASetInputLayout     equ 136
VT_ID3D11DeviceContext_OMSetRenderTargets   equ 264
VT_ID3D11DeviceContext_RSSetViewports       equ 352
VT_ID3D11DeviceContext_ClearRenderTargetView equ 400
VT_ID3D11DeviceContext_Draw                 equ 104
VT_ID3D11DeviceContext_Map                  equ 112
VT_ID3D11DeviceContext_Unmap                equ 120
VT_ID3D11DeviceContext_Flush                equ 888

; Audio buffer constants
MAX_AUDIO_CHANNELS      equ 8
RB_CHUNK_FRAMES         equ 2048
AUDIO_RING_FRAMES       equ 65536
EVENT_QUEUE_CAP         equ 64

; =============================================================================
; PLAYER_CTX Structure Offsets (all 8-byte aligned where needed)
; =============================================================================
CTX_CS_LOCK             equ 0       ; 40 bytes (CRITICAL_SECTION)
CTX_WORKER_THREAD       equ 40      ; 8  HANDLE
CTX_WAKE_EVENT          equ 48      ; 8  HANDLE
CTX_CLIENT_ID           equ 56      ; 8  int64
CTX_STATE               equ 64      ; 4  int32 (PP_STATE_*)
CTX_QUIT_FLAG           equ 68      ; 4  int32
CTX_INITIALIZED         equ 72      ; 4  int32
CTX_LAST_ERROR          equ 76      ; 4  int32

; Window & Direct3D 11
CTX_HWND                equ 80      ; 8  HWND
CTX_WIN_W               equ 88      ; 4  uint32
CTX_WIN_H               equ 92      ; 4  uint32
CTX_RESIZE_PENDING      equ 96      ; 4  int32
CTX_KEEP_ASPECT         equ 100     ; 4  int32 (default 1)
CTX_D3D_DEVICE          equ 104     ; 8  ID3D11Device*
CTX_D3D_CTX             equ 112     ; 8  ID3D11DeviceContext*
CTX_D3D_SWAPCHAIN       equ 120     ; 8  IDXGISwapChain*
CTX_D3D_RTV             equ 128     ; 8  ID3D11RenderTargetView*
CTX_D3D_VS              equ 136     ; 8  ID3D11VertexShader*
CTX_D3D_PS              equ 144     ; 8  ID3D11PixelShader*
CTX_D3D_SAMPLER         equ 152     ; 8  ID3D11SamplerState*
CTX_D3D_CB              equ 160     ; 8  ID3D11Buffer*
CTX_D3D_TEX             equ 168     ; 8  ID3D11Texture2D*
CTX_D3D_SRV             equ 176     ; 8  ID3D11ShaderResourceView*
CTX_TEX_W               equ 184     ; 4  uint32
CTX_TEX_H               equ 188     ; 4  uint32

; Video Equalizer + HDR Tone-Mapping + Rotation (32 bytes here + hdr_peak uploaded as 48-byte cbuffer)
CTX_EQ_BRIGHTNESS       equ 192     ; 4  float (0.0)
CTX_EQ_CONTRAST         equ 196     ; 4  float (1.0)
CTX_EQ_SATURATION       equ 200     ; 4  float (1.0)
CTX_EQ_GAMMA            equ 204     ; 4  float (1.0)
CTX_EQ_FLIP_X           equ 208     ; 4  float (0.0)
CTX_EQ_FLIP_Y           equ 212     ; 4  float (0.0)
CTX_EQ_HDR_MODE         equ 216     ; 4  float (0.0=SDR, 1.0=PQ, 2.0=HLG)
CTX_EQ_ROTATE_STEPS     equ 220     ; 4  float (0/1/2/3 * 90 deg)

; Cached last video frame (BGRA32) for pause repaint / screenshot / pp_get_video_frame
CTX_LAST_FRAME_BUF      equ 224     ; 8  void*
CTX_LAST_FRAME_CAP      equ 232     ; 4  uint32
CTX_LAST_FRAME_STRIDE   equ 236     ; 4  uint32
CTX_HAS_LAST_FRAME      equ 240     ; 4  int32
CTX_VIDEO_REPAINT       equ 244     ; 4  int32

; Media Foundation Decoder
CTX_MF_READER           equ 248     ; 8  IMFSourceReader*
CTX_HAS_VIDEO           equ 256     ; 4  int32
CTX_HAS_AUDIO           equ 260     ; 4  int32
CTX_VIDEO_STREAM_IDX    equ 264     ; 4  uint32
CTX_AUDIO_STREAM_IDX    equ 268     ; 4  uint32
CTX_VIDEO_W             equ 272     ; 4  uint32
CTX_VIDEO_H             equ 276     ; 4  uint32
CTX_VIDEO_STRIDE        equ 280     ; 4  int32 (can be negative for bottom-up RGB32!)
CTX_VIDEO_FPS_NUM       equ 284     ; 4  uint32
CTX_VIDEO_FPS_DEN       equ 288     ; 4  uint32
CTX_AUDIO_RATE          equ 292     ; 4  uint32
CTX_AUDIO_CHANNELS      equ 296     ; 4  uint32
CTX_AUDIO_EOF           equ 300     ; 4  int32
CTX_VIDEO_EOF           equ 304     ; 4  int32
CTX_AUDIO_TRACK_COUNT   equ 308     ; 4  uint32
CTX_VIDEO_TRACK_COUNT   equ 312     ; 4  uint32
CTX_CUR_AUDIO_TRACK     equ 316     ; 4  int32
CTX_CUR_VIDEO_TRACK     equ 320     ; 4  int32
CTX_HAS_PENDING_VFRAME  equ 324     ; 4  int32 (1 if CTX_PENDING_VSAMPLE holds a decoded BGRA frame)
CTX_VIDEO_FPS           equ 328     ; 8  double
CTX_DURATION_SEC        equ 336     ; 8  double
CTX_POSITION_SEC        equ 344     ; 8  double
CTX_VIDEO_PTS_SEC       equ 352     ; 8  double
CTX_AUDIO_PTS_SEC       equ 360     ; 8  double
CTX_PENDING_VSAMPLE     equ 368     ; 8  IMFSample*
CTX_PENDING_VPTS        equ 376     ; 8  double

; WASAPI + RubberBand R3 Audio Engine
CTX_MM_ENUM             equ 384     ; 8  IMMDeviceEnumerator*
CTX_MM_DEV              equ 392     ; 8  IMMDevice*
CTX_AUDIO_CLIENT        equ 400     ; 8  IAudioClient*
CTX_AUDIO_RENDER        equ 408     ; 8  IAudioRenderClient*
CTX_WASAPI_BUF_FRAMES   equ 416     ; 4  uint32
CTX_WASAPI_STARTED      equ 420     ; 4  int32
CTX_RB_STATE            equ 424     ; 8  RubberBandState
CTX_RB_OPTIONS          equ 432     ; 4  int32
CTX_RB_RECREATE_REQ     equ 436     ; 4  int32
CTX_SPEED               equ 440     ; 8  double (default 1.0)
CTX_PITCH_SCALE         equ 448     ; 8  double (default 1.0)
CTX_PITCH_SEMITONES     equ 456     ; 8  double (default 0.0)
CTX_FORMANT_SCALE       equ 464     ; 8  double (default 0.0 = auto)
CTX_VOLUME              equ 472     ; 8  double (default 100.0)
CTX_AUDIO_DELAY         equ 480     ; 8  double (default 0.0)
CTX_PITCH_CORRECTION    equ 488     ; 4  int32 (default 1)
CTX_MUTE                equ 492     ; 4  int32 (default 0)
CTX_RB_PLANAR_MEM       equ 496     ; 8  float* contiguous buffer for 8 in + 8 out channels
CTX_RB_IN_PTRS          equ 504     ; 64 (8 * 8 bytes) float* array
CTX_RB_OUT_PTRS         equ 568     ; 64 (8 * 8 bytes) float* array
CTX_AUDIO_RING_BUF      equ 632     ; 8  float* interleaved ring buffer
CTX_AUDIO_RING_CAP      equ 640     ; 4  uint32 (frames)
CTX_AUDIO_RING_R        equ 644     ; 4  uint32 (read frame idx)
CTX_AUDIO_RING_W        equ 648     ; 4  uint32 (write frame idx)
CTX_AUDIO_RING_COUNT    equ 652     ; 4  uint32 (frames in ring)
CTX_AUDIO_FED_PTS_SEC   equ 656     ; 8  double (PTS at end of last decoded MF audio packet)
CTX_AUDIO_HAS_CLOCK     equ 664     ; 4  int32
CTX_NO_AUDIO_OUT        equ 668     ; 4  int32 (set 1 if WASAPI unavailable/headless)

; Playback control & A-B Loop & Clock
CTX_SEEK_PENDING        equ 672     ; 4  int32
CTX_FRAME_STEP_REQ      equ 676     ; 4  int32 (+1 / -1)
CTX_SEEK_TARGET_SEC     equ 680     ; 8  double
CTX_LOOP_FILE           equ 688     ; 4  int32 (0=off, -1=inf, >0=count)
CTX_REOPEN_AUDIO        equ 692     ; 4  int32
CTX_AB_LOOP_A           equ 696     ; 8  double (<0 = unset)
CTX_AB_LOOP_B           equ 704     ; 8  double (<0 = unset)
CTX_QPC_FREQ            equ 712     ; 8  int64
CTX_LAST_QPC            equ 720     ; 8  int64
CTX_WAKEUP_CB           equ 728     ; 8  void (*cb)(void*)
CTX_WAKEUP_UD           equ 736     ; 8  void*

; Event queue
CTX_EV_HEAD             equ 744     ; 4  uint32
CTX_EV_TAIL             equ 748     ; 4  uint32
CTX_EV_COUNT            equ 752     ; 4  uint32
CTX_PADDING1            equ 756     ; 4
CTX_EV_QUEUE            equ 760     ; 256 (64 * 4 bytes event_id)
CTX_CUR_MPV_EVENT       equ 1016    ; 24 bytes: { dd event_id; dd error; dq reply_userdata; dq data; }
CTX_CLIENT_NAME         equ 1040    ; 32 bytes ("pureplayer")

; Audio/Video track stream index tables (up to 16 each)
CTX_VIDEO_STREAMS       equ 1072    ; 64 (16 * 4 bytes)
CTX_AUDIO_STREAMS       equ 1136    ; 64 (16 * 4 bytes)

; File path buffers
CTX_PATH_UTF8           equ 1200    ; 1024 bytes
CTX_PATH_UTF16          equ 2224    ; 2048 bytes

; Extended libmpv/Playlist/Subtitle/OSD state pointer, GPU shader extras & ICC 3D-LUT
CTX_EXT_PTR             equ 4272    ; 8  PlayerExt*
CTX_OBS_TICK            equ 4280    ; 4  uint32
CTX_GPU_SCALE_MODE      equ 4284    ; 4  float (0.0=bilinear, 1.0=Catmull-Rom bicubic)
CTX_GPU_DEBAND          equ 4288    ; 4  float (0.0=off, 1.0=on)
CTX_GPU_DITHER          equ 4292    ; 4  float (0.0=off, 1.0=Bayer 4x4)
CTX_GPU_USE_ICC         equ 4296    ; 4  float (0.0=off, 1.0=3D-LUT active)
CTX_ICC_UPLOAD_PENDING  equ 4300    ; 4  int32 (1=upload CTX_ICC_LUT_CPU to D3D11 Texture3D)
CTX_ICC_LUT_CPU         equ 4304    ; 8  uint8_t* (33x33x33x4 RGBA8 CPU LUT buffer)
CTX_D3D_LUT_TEX         equ 4312    ; 8  ID3D11Texture3D*
CTX_D3D_LUT_SRV         equ 4320    ; 8  ID3D11ShaderResourceView*

; Total PLAYER_CTX size
SIZEOF_PLAYER_CTX       equ 4352

; =============================================================================
; Direct RubberBand R3 Wrapper Context (for offline / custom PCM processing)
; =============================================================================
RBW_STATE               equ 0       ; 8  RubberBandState
RBW_RATE                equ 8       ; 4  uint32
RBW_CHANNELS            equ 12      ; 4  uint32
RBW_OPTIONS             equ 16      ; 4  int32
RBW_PAD                 equ 20      ; 4
RBW_SPEED               equ 24      ; 8  double
RBW_PITCH_SCALE         equ 32      ; 8  double
RBW_PLANAR_MEM          equ 40      ; 8  float*
RBW_IN_PTRS             equ 48      ; 64 (8 * 8)
RBW_OUT_PTRS            equ 112     ; 64 (8 * 8)
SIZEOF_RBW_CTX          equ 184

; =============================================================================
; Helper Macro for Safe COM Release
; =============================================================================
macro COM_RELEASE reg_or_mem {
    local .skip
    mov rcx, reg_or_mem
    test rcx, rcx
    jz .skip
    mov qword reg_or_mem, 0
    mov rax, [rcx]
    call qword [rax + VT_IUnknown_Release]
.skip:
}
