; =============================================================================
; PurePlayer.dll - Main FASM x64 Assembly Unit (format MS64 COFF)
; Assembled with D:\Assembler\fasmw17335\FASM.EXE and linked statically with
; Rubber Band v4.0 R3 ("Finer") into ONE SINGLE zero-dependency DLL.
; =============================================================================
format MS64 COFF

include 'equates.inc'

; --- Public Exports ---
public pp_get_version
public pp_create
public pp_destroy
public pp_set_hwnd
public pp_resize
public pp_load
public pp_play
public pp_pause
public pp_toggle_pause
public pp_stop
public pp_seek
public pp_seek_relative
public pp_frame_step
public pp_frame_back_step

public pp_set_speed
public pp_get_speed
public pp_set_pitch_scale
public pp_get_pitch_scale
public pp_set_pitch_semitones
public pp_get_pitch_semitones
public pp_set_pitch_correction
public pp_get_pitch_correction
public pp_set_formant_scale
public pp_get_formant_scale
public pp_set_rubberband_options
public pp_get_rubberband_options
public pp_get_rubberband_engine_version

public pp_set_volume
public pp_get_volume
public pp_set_mute
public pp_get_mute
public pp_set_audio_delay
public pp_get_audio_delay
public pp_set_loop
public pp_get_loop
public pp_set_ab_loop
public pp_set_audio_track
public pp_set_video_track
public pp_get_track_counts

public pp_set_keep_aspect
public pp_set_video_eq
public pp_set_video_flip
public pp_get_video_size
public pp_get_video_fps
public pp_get_audio_info
public pp_get_video_frame
public pp_screenshot_bmp

public pp_get_position
public pp_get_duration
public pp_get_state
public pp_poll_event
public pp_get_last_error

public pp_rb_create
public pp_rb_destroy
public pp_rb_reset
public pp_rb_set_speed
public pp_rb_set_pitch_scale
public pp_rb_set_pitch_semitones
public pp_rb_set_formant_scale
public pp_rb_process_interleaved
public pp_rb_available
public pp_rb_retrieve_interleaved
public pp_rb_get_latency
public pp_rb_get_engine_version

public mpv_client_api_version
public mpv_error_string
public mpv_free
public mpv_create
public mpv_initialize
public mpv_get_time_ns
public mpv_get_time_us

public pp_internal_get_ff
public pp_internal_get_ext
public pp_internal_set_ext
public pp_internal_set_hdr_rotate
public pp_internal_request_repaint
public pp_internal_parse_rb_af
public pp_internal_get_client_id
public pp_internal_get_path
public pp_internal_get_ab_loop
public pp_internal_get_eq
public pp_internal_get_keep_aspect
public pp_internal_get_cur_tracks
public pp_internal_set_gpu_flags
public pp_internal_set_icc_lut

; --- ICC 3D-LUT D3D11 uploader (src/icc_lut.c) ---
extrn icc_upload_d3d11_lut

; --- Extended libmpv/Playlist/Subtitle/OSD/Placebo/Power hooks (src/mpv_full.c) ---
extrn ext_create
extrn ext_before_destroy
extrn ext_destroy
extrn ext_prepare_load
extrn ext_post_load
extrn ext_on_set_hwnd
extrn ext_on_resize
extrn ext_placebo_present
extrn ext_on_media_opened
extrn ext_on_event
extrn ext_on_new_video_frame
extrn ext_try_playlist_advance
extrn ext_poll_observers

; --- Windows System API Imports (linked via MinGW import libs) ---
extrn GetProcessHeap
extrn HeapAlloc
extrn HeapFree
extrn InitializeCriticalSection
extrn DeleteCriticalSection
extrn EnterCriticalSection
extrn LeaveCriticalSection
extrn CreateEventW
extrn SetEvent
extrn WaitForSingleObject
extrn CreateThread
extrn CloseHandle
extrn Sleep
extrn QueryPerformanceCounter
extrn QueryPerformanceFrequency
extrn MultiByteToWideChar
extrn CreateFileW
extrn WriteFile

extrn GetClientRect
extrn timeBeginPeriod
extrn CoInitializeEx
extrn CoUninitialize
extrn CoCreateInstance

extrn D3D11CreateDeviceAndSwapChain

; --- Static FFmpeg 9.1 Decoder Bridge ---
extrn ff_open
extrn ff_close
extrn ff_seek
extrn ff_select_video_track
extrn ff_select_audio_track
extrn ff_read_video_bgra
extrn ff_read_audio_f32

; --- UCRT Math & String Functions ---
extrn pow
extrn log2
extrn strcmp
extrn strcpy
extrn strstr
extrn strtod
extrn strtoll
extrn snprintf
extrn _strdup
extrn free

; --- Embedded Static Rubber Band v4.0 R3 ("Finer") / R2 ("Faster") C-API ---
extrn rubberband_new
extrn rubberband_delete
extrn rubberband_reset
extrn rubberband_get_engine_version
extrn rubberband_set_time_ratio
extrn rubberband_set_pitch_scale
extrn rubberband_set_formant_scale
extrn rubberband_get_latency
extrn rubberband_set_max_process_size
extrn rubberband_process
extrn rubberband_available
extrn rubberband_retrieve

; =============================================================================
; Code Section
; =============================================================================
section '.text' code readable executable align 16

include 'ff_decoder.asm'
include 'audio_wasapi.asm'
include 'video_d3d11.asm'
include 'player_core.asm'

; =============================================================================
; Read-Only Data Section (GUIDs, Constants, Shaders, Strings)
; =============================================================================
section '.rdata' data readable align 16

; Floating point constants
dbl_abs_mask            dq 0x7FFFFFFFFFFFFFFF, 0
dbl_0_01                dq 0.01
dbl_0_02                dq 0.02
dbl_0_03                dq 0.03
dbl_0_05                dq 0.05
dbl_0_08                dq 0.08
dbl_0_1                 dq 0.1
dbl_0_15                dq 0.15
dbl_1_0                 dq 1.0
dbl_1_5                 dq 1.5
dbl_2_0                 dq 2.0
dbl_8_0                 dq 8.0
dbl_10_0                dq 10.0
dbl_12_0                dq 12.0
dbl_30_0                dq 30.0
dbl_100_0               dq 100.0
dbl_200_0               dq 200.0
dbl_1000_0              dq 1000.0
dbl_1000000             dq 1000000.0
dbl_10000000            dq 10000000.0
dbl_1000000000          dq 1000000000.0
dbl_neg1_0              dq -1.0
dbl_neg24_0             dq -24.0
dbl_pos24_0             dq 24.0

flt_neg1_0              dd -1.0
flt_pos1_0              dd 1.0
flt_0_1                 dd 0.1
flt_0_5                 dd 0.5
flt_4_0                 dd 4.0
flt_max_lod             dd 0x7F7FFFFF               ; FLT_MAX
clear_black_rgba        dd 0.0, 0.0, 0.0, 1.0

; Verified Windows Media Foundation, WASAPI, DXGI & D3D11 GUIDs
align 16
GUID_MF_MT_MAJOR_TYPE                         db 0x8E,0xA1,0xEB,0x48,0xC9,0xF8,0x87,0x46,0xBF,0x11,0x0A,0x74,0xC9,0xF9,0x6A,0x8F
GUID_MF_MT_SUBTYPE                            db 0x9A,0x4C,0xE3,0xF7,0xE8,0x42,0x14,0x47,0xB7,0x4B,0xCB,0x29,0xD7,0x2C,0x35,0xE5
GUID_MF_MT_FRAME_SIZE                         db 0x3D,0xC3,0x52,0x16,0xB2,0xD6,0x12,0x40,0xB8,0x34,0x72,0x03,0x08,0x49,0xA3,0x7D
GUID_MF_MT_FRAME_RATE                         db 0xE8,0xA2,0x59,0xC4,0x2C,0x3D,0x44,0x4E,0xB1,0x32,0xFE,0xE5,0x15,0x6C,0x7B,0xB0
GUID_MF_MT_DEFAULT_STRIDE                     db 0x48,0x4E,0x4B,0x64,0x02,0x1E,0x16,0x45,0xB0,0xEB,0xC0,0x1C,0xA9,0xD4,0x9A,0xC6
GUID_MF_MT_AUDIO_NUM_CHANNELS                 db 0xF5,0x8B,0xE4,0x37,0x5E,0x64,0x5B,0x4C,0x89,0xDE,0xAD,0xA9,0xE2,0x9B,0x69,0x6A
GUID_MF_MT_AUDIO_SAMPLES_PER_SECOND           db 0xE7,0xEA,0xAE,0x5F,0x90,0x02,0x31,0x4C,0x9E,0x8A,0xC5,0x34,0xF6,0x8D,0x9D,0xBA
GUID_MF_PD_DURATION                           db 0x33,0x0D,0x99,0x6C,0x8E,0xBB,0x7A,0x47,0x85,0x98,0x0D,0x5D,0x96,0xFC,0xD8,0x8A
GUID_MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING db 0x3D,0x4F,0x39,0xFB,0xF1,0xCC,0xEE,0x42,0xBB,0xB3,0xF9,0xB8,0x45,0xD5,0x68,0x1D
GUID_MFMediaType_Video                        db 0x76,0x69,0x64,0x73,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71
GUID_MFMediaType_Audio                        db 0x61,0x75,0x64,0x73,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71
GUID_MFVideoFormat_RGB32                      db 0x16,0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71
GUID_MFAudioFormat_Float                      db 0x03,0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x80,0x00,0x00,0xAA,0x00,0x38,0x9B,0x71
GUID_TIME_FORMAT_NONE                         db 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
CLSID_MMDeviceEnumerator_val                  db 0x95,0x03,0xDE,0xBC,0x2F,0xE5,0x7C,0x46,0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E
IID_IMMDeviceEnumerator_val                   db 0xD2,0x64,0x56,0xA9,0x14,0x96,0x35,0x4F,0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6
IID_IAudioClient_val                          db 0x4C,0xAD,0xB9,0x1C,0xFA,0xDB,0x32,0x4C,0xB1,0x78,0xC2,0xF5,0x68,0xA7,0x03,0xB2
IID_IAudioRenderClient_val                    db 0xFC,0xAC,0x94,0xF2,0x46,0x31,0x83,0x44,0xA7,0xBF,0xAD,0xDC,0xA7,0xC2,0x60,0xE2
IID_ID3D11Texture2D_val                       db 0xF2,0xAA,0x15,0x6F,0x08,0xD2,0x89,0x4E,0x9A,0xB4,0x48,0x95,0x35,0xD3,0x4F,0x9C

; Precompiled D3D11 DXBC Shaders (VS fullscreen triangle + PS Video EQ)
align 16
include 'shaders.inc'

; Strings for mpv_* properties, commands & RubberBand AF parser
str_client_name         db 'pureplayer',0
str_empty               db 0
str_yes                 db 'yes',0
str_no                  db 'no',0
str_inf                 db 'inf',0
str_absolute            db 'absolute',0
str_abs_pct             db 'absolute-percent',0
fmt_lld                 db '%lld',0
fmt_g                   db '%.6g',0

prop_wid                db 'wid',0
prop_pause              db 'pause',0
prop_speed              db 'speed',0
prop_pitch              db 'pitch',0
prop_pitch_semitones    db 'pitch-semitones',0
prop_pitch_corr         db 'audio-pitch-correction',0
prop_volume             db 'volume',0
prop_mute               db 'mute',0
prop_time_pos           db 'time-pos',0
prop_duration           db 'duration',0
prop_percent_pos        db 'percent-pos',0
prop_audio_delay        db 'audio-delay',0
prop_loop_file          db 'loop-file',0
prop_ab_a               db 'ab-loop-a',0
prop_ab_b               db 'ab-loop-b',0
prop_keepaspect         db 'keepaspect',0
prop_af                 db 'af',0
prop_brightness         db 'brightness',0
prop_contrast           db 'contrast',0
prop_saturation         db 'saturation',0
prop_gamma              db 'gamma',0
prop_fps                db 'container-fps',0
prop_eof                db 'eof-reached',0
prop_idle               db 'idle-active',0
prop_width              db 'width',0
prop_height             db 'height',0
prop_vpw                db 'video-params/w',0
prop_vph                db 'video-params/h',0
prop_asr                db 'audio-params/samplerate',0
prop_ach                db 'audio-params/channel-count',0

cmd_loadfile            db 'loadfile',0
cmd_stop                db 'stop',0
cmd_seek                db 'seek',0
cmd_fstep               db 'frame-step',0
cmd_fbstep              db 'frame-back-step',0
cmd_cycle               db 'cycle',0
cmd_set                 db 'set',0
cmd_add                 db 'add',0
cmd_multiply            db 'multiply',0
cmd_ss_file             db 'screenshot-to-file',0
cmd_quit                db 'quit',0

tok_engine_finer        db 'engine=finer',0
tok_engine_faster       db 'engine=faster',0
tok_formant_pres        db 'formant=preserved',0
tok_formant_shf         db 'formant=shifted',0
tok_chan_tog            db 'channels=together',0
tok_chan_apart          db 'channels=apart',0
tok_trans_crisp         db 'transients=crisp',0
tok_trans_mixed         db 'transients=mixed',0
tok_trans_smooth        db 'transients=smooth',0
tok_pitch_qual          db 'pitch=quality',0
tok_pitch_spd           db 'pitch=speed',0
tok_pitch_con           db 'pitch=consistency',0
tok_phase_ind           db 'phase=independent',0
tok_phase_lam           db 'phase=laminar',0
tok_win_short           db 'window=short',0
tok_win_long            db 'window=long',0
tok_win_std             db 'window=standard',0
tok_smooth_on           db 'smoothing=on',0
tok_smooth_off          db 'smoothing=off',0
tok_det_perc            db 'detector=percussive',0
tok_det_soft            db 'detector=soft',0
tok_det_comp            db 'detector=compound',0
tok_pitch_scale         db 'pitch-scale=',0

err_str_0               db 'success',0
err_str_1               db 'event queue full',0
err_str_2               db 'memory allocation failed',0
err_str_3               db 'core not initialized',0
err_str_4               db 'invalid parameter',0
err_str_5               db 'option not found',0
err_str_6               db 'unsupported format for option',0
err_str_7               db 'error setting option',0
err_str_8               db 'property not found',0
err_str_9               db 'unsupported format for property',0
err_str_10              db 'property unavailable',0
err_str_11              db 'error accessing property',0
err_str_12              db 'error running command',0
err_str_13              db 'loading failed',0
err_str_14              db 'audio output initialization failed',0
err_str_15              db 'video output initialization failed',0
err_str_16              db 'nothing to play',0
err_str_17              db 'unrecognized file format',0
err_str_18              db 'unsupported system requirements',0
err_str_19              db 'not implemented',0
err_str_20              db 'something happened',0
err_str_unknown         db 'unknown error',0

align 8
mpv_err_table:
    dq err_str_0, err_str_1, err_str_2, err_str_3, err_str_4
    dq err_str_5, err_str_6, err_str_7, err_str_8, err_str_9
    dq err_str_10, err_str_11, err_str_12, err_str_13, err_str_14
    dq err_str_15, err_str_16, err_str_17, err_str_18, err_str_19
    dq err_str_20

; =============================================================================
; Writable Data Section
; =============================================================================
section '.data' data readable writeable align 8
g_mf_started            dd 0
g_pad                   dd 0
g_next_client_id        dq 0
