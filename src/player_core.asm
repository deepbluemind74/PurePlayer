; =============================================================================
; PurePlayer.dll - Playback Core, Worker Thread, A/V Sync, Events & mpv API
; Written in FASM x64
; =============================================================================

; -----------------------------------------------------------------------------
; ev_push(rcx = PLAYER_CTX*, edx = event_id)
; Pushes an event into CTX_EV_QUEUE (caller holds CTX_CS_LOCK or safe context).
; Invokes optional mpv wakeup callback if registered.
; -----------------------------------------------------------------------------
ev_push:
    push rbx
    sub rsp, 32
    mov rbx, rcx

    mov eax, [rbx + CTX_EV_COUNT]
    cmp eax, EVENT_QUEUE_CAP
    jae .skip_push
    mov r8d, [rbx + CTX_EV_TAIL]
    mov [rbx + CTX_EV_QUEUE + r8*4], edx
    inc r8d
    and r8d, (EVENT_QUEUE_CAP - 1)
    mov [rbx + CTX_EV_TAIL], r8d
    inc eax
    mov [rbx + CTX_EV_COUNT], eax
.skip_push:
    ; Forward event to rich libmpv event queue & observers
    mov rcx, rbx
    call ext_on_event
    mov rax, [rbx + CTX_WAKEUP_CB]
    test rax, rax
    jz .done
    mov rcx, [rbx + CTX_WAKEUP_UD]
    call rax
.done:
    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; player_decode_and_show_one_video_frame(rcx = PLAYER_CTX*) -> eax (1=shown, 0=none)
; Reads next FFmpeg BGRA32 video frame, swaps zero-copy into last_frame_buf, renders to D3D11.
; -----------------------------------------------------------------------------
player_decode_and_show_one_video_frame:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    xor eax, eax
    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .done

    mov rcx, rbx
    call dec_read_next_video_to_pending
    cmp eax, 1
    jne .no_frame

    mov rcx, rbx
    call dec_commit_pending_video
    movsd xmm0, [rbx + CTX_VIDEO_PTS_SEC]
    movsd [rbx + CTX_POSITION_SEC], xmm0

    mov rcx, rbx
    call video_render_last_frame
    mov rcx, rbx
    call ext_on_new_video_frame
    mov eax, 1
    jmp .done

.no_frame:
    xor eax, eax
.done:
    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; player_hr_seek_preroll(rcx = PLAYER_CTX*, xmm1 = double target_sec)
; Performs mpv-style frame-accurate HR-seek after FFmpeg av_seek_frame:
; skips decoded video frames & audio frames from preceding keyframe up to target_sec,
; displays the exact target video frame, and aligns audio stream right at target_sec!
; -----------------------------------------------------------------------------
player_hr_seek_preroll:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 80
    ; 5 pushes + 80 -> aligned!
    ; [rsp+32] = float* audio_ptr
    ; [rsp+40] = double cur_pts
    ; [rsp+48] = double target_sec
    ; [rsp+56] = int got_any_vframe

    mov rbx, rcx
    movsd [rsp+48], xmm1
    mov dword [rsp+56], 0

    ; 1. Fast-forward video from preceding keyframe to exact target_sec
    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .do_audio_preroll

    xor r12d, r12d                      ; safety cap = 600 frames
.v_skip_loop:
    cmp r12d, 600
    jae .v_skip_done
    mov rcx, rbx
    call dec_read_next_video_to_pending
    cmp eax, 1
    jne .v_skip_done

    mov rcx, rbx
    call dec_commit_pending_video
    mov dword [rsp+56], 1
    inc r12d

    ; Check if video_pts >= target_sec - 0.02
    movsd xmm0, [rbx + CTX_VIDEO_PTS_SEC]
    movsd xmm1, [rsp+48]
    subsd xmm1, [dbl_0_02]
    ucomisd xmm0, xmm1
    jb .v_skip_loop

.v_skip_done:
    cmp dword [rsp+56], 0
    je .do_audio_preroll
    mov rcx, rbx
    call video_render_last_frame

.do_audio_preroll:
    ; 2. Fast-forward audio packets from preceding keyframe to target_sec - 0.03
    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .finish_preroll

    movsd xmm1, [rsp+48]
    subsd xmm1, [dbl_0_03]
    xorpd xmm2, xmm2
    ucomisd xmm1, xmm2
    jbe .finish_preroll

    xor r12d, r12d                      ; safety cap = 600 audio frames
.a_skip_loop:
    cmp r12d, 600
    jae .finish_preroll
    mov qword [rsp+32], 0
    mov rcx, [rbx + CTX_MF_READER]
    lea rdx, [rsp+32]
    lea r8, [rsp+40]
    call ff_read_audio_f32
    test eax, eax
    jle .finish_preroll
    mov r13d, eax                       ; got_frames
    inc r12d

    movsd xmm0, [rsp+40]
    movsd xmm1, [rsp+48]
    subsd xmm1, [dbl_0_03]
    ucomisd xmm0, xmm1
    jb .a_skip_loop

    ; Feed first in-range audio frame into RubberBand R3!
    mov rcx, rbx
    mov rdx, [rsp+32]
    mov r8d, r13d
    movsd xmm3, [rsp+40]
    call audio_feed_f32_buffer

.finish_preroll:
    movsd xmm0, [rsp+48]
    movsd [rbx + CTX_POSITION_SEC], xmm0
    add rsp, 80
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; player_worker_thread(rcx = PLAYER_CTX*) -> eax = 0
; Dedicated playback loop: handles seeks, frame-steps, RubberBand R3 audio pump,
; WASAPI output, A/V sync, D3D11 frame presentation, A-B loop & file loop.
; -----------------------------------------------------------------------------
player_worker_thread:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 80
    ; 5 pushes + 80 -> (40 + 80 + 8) = 128 (16-byte aligned!)
    ; [rsp+32] = IMFSample* tmp_sample
    ; [rsp+40] = double tmp_pts
    ; [rsp+48] = int64 now_qpc

    mov rbx, rcx

    ; Initialize COM MTA on worker thread
    xor ecx, ecx
    mov edx, COINIT_MULTITHREADED
    call CoInitializeEx

    lea rcx, [rbx + CTX_LAST_QPC]
    call QueryPerformanceCounter

.main_loop:
    cmp dword [rbx + CTX_QUIT_FLAG], 0
    jne .exit_thread

    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection

    ; --- 1. Handle pending seek ---
    cmp dword [rbx + CTX_SEEK_PENDING], 0
    je .no_seek
    mov dword [rbx + CTX_SEEK_PENDING], 0
    mov rcx, rbx
    movsd xmm1, [rbx + CTX_SEEK_TARGET_SEC]
    call mf_seek_media
    test eax, eax
    js .seek_done
    mov rcx, rbx
    call audio_reset
    mov rcx, rbx
    movsd xmm1, [rbx + CTX_SEEK_TARGET_SEC]
    call player_hr_seek_preroll
    lea rcx, [rbx + CTX_LAST_QPC]
    call QueryPerformanceCounter
    mov rcx, rbx
    mov edx, MPV_EVENT_SEEK
    call ev_push
    mov rcx, rbx
    mov edx, MPV_EVENT_PLAYBACK_RESTART
    call ev_push
.seek_done:
.no_seek:

    ; --- 2. Handle frame-step (+1 / -1) ---
    mov eax, [rbx + CTX_FRAME_STEP_REQ]
    test eax, eax
    jz .no_fstep
    mov dword [rbx + CTX_FRAME_STEP_REQ], 0
    mov dword [rbx + CTX_STATE], PP_STATE_PAUSED
    mov r12d, eax
    mov rcx, rbx
    mov edx, 1
    call audio_pause_wasapi

    cmp r12d, 0
    jl .step_back
    ; Forward 1 frame
    mov dword [rbx + CTX_HAS_PENDING_VFRAME], 0
    mov rcx, rbx
    call player_decode_and_show_one_video_frame
    jmp .no_fstep

.step_back:
    ; Backward ~1.5 frame durations with exact HR-seek
    movsd xmm0, [dbl_1_5]
    divsd xmm0, [rbx + CTX_VIDEO_FPS]
    movsd xmm1, [rbx + CTX_POSITION_SEC]
    subsd xmm1, xmm0
    xorpd xmm2, xmm2
    maxsd xmm1, xmm2
    movsd [rsp+40], xmm1
    mov rcx, rbx
    call mf_seek_media
    mov rcx, rbx
    call audio_reset
    mov rcx, rbx
    movsd xmm1, [rsp+40]
    call player_hr_seek_preroll
.no_fstep:

    ; --- 3. Handle resize / EQ repaint even when paused ---
    mov eax, [rbx + CTX_RESIZE_PENDING]
    or eax, [rbx + CTX_VIDEO_REPAINT]
    jz .no_repaint
    mov dword [rbx + CTX_VIDEO_REPAINT], 0
    mov rcx, rbx
    call video_render_last_frame
.no_repaint:

    ; --- 4. If not PLAYING, sleep on wake event ---
    cmp dword [rbx + CTX_STATE], PP_STATE_PLAYING
    jne .wait_idle

    ; --- 5. Advance wall clock (QPC * speed) ---
    lea rcx, [rsp+48]
    call QueryPerformanceCounter
    mov rax, [rsp+48]
    mov rdx, rax
    sub rax, [rbx + CTX_LAST_QPC]
    mov [rbx + CTX_LAST_QPC], rdx
    test rax, rax
    jle .clock_done

    cvtsi2sd xmm0, rax
    cvtsi2sd xmm1, qword [rbx + CTX_QPC_FREQ]
    divsd xmm0, xmm1                    ; dt_wall
    minsd xmm0, [dbl_0_1]               ; clamp <= 100ms
    mulsd xmm0, [rbx + CTX_SPEED]       ; dt_media = dt_wall * speed
    addsd xmm0, [rbx + CTX_POSITION_SEC]
    movsd [rbx + CTX_POSITION_SEC], xmm0
.clock_done:

    ; --- 6. Audio pump (Static FFmpeg -> RubberBand R3 -> Ring -> WASAPI) ---
    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .after_audio

    xor r12d, r12d                      ; max 6 audio reads per iteration
.audio_read_loop:
    cmp dword [rbx + CTX_AUDIO_EOF], 0
    jne .audio_flush
    cmp dword [rbx + CTX_AUDIO_RING_COUNT], 8192
    jae .audio_flush
    cmp r12d, 6
    jae .audio_flush

    mov qword [rsp+32], 0
    mov rcx, [rbx + CTX_MF_READER]
    lea rdx, [rsp+32]
    lea r8, [rsp+40]
    call ff_read_audio_f32
    test eax, eax
    jg .got_audio_chunk
    jz .hit_audio_eof
    jmp .audio_flush
.hit_audio_eof:
    mov dword [rbx + CTX_AUDIO_EOF], 1
    jmp .audio_flush
.got_audio_chunk:
    mov r8d, eax
    mov rcx, rbx
    mov rdx, [rsp+32]
    movsd xmm3, [rsp+40]
    call audio_feed_f32_buffer
    inc r12d
    jmp .audio_read_loop

.audio_flush:
    mov rcx, rbx
    call audio_flush_to_wasapi

    ; Audio-master A/V sync: pull position_sec toward audio_pts_sec when active
    cmp dword [rbx + CTX_NO_AUDIO_OUT], 0
    jne .after_audio
    cmp dword [rbx + CTX_AUDIO_HAS_CLOCK], 0
    je .after_audio
    cmp dword [rbx + CTX_AUDIO_EOF], 0
    jne .after_audio

    movsd xmm0, [rbx + CTX_AUDIO_PTS_SEC]
    movsd xmm1, [rbx + CTX_POSITION_SEC]
    movsd xmm2, xmm0
    subsd xmm2, xmm1                    ; diff = audio_pts - pos
    ; abs(diff)
    movsd xmm3, xmm2
    andpd xmm3, dqword [dbl_abs_mask]
    ucomisd xmm3, [dbl_0_08]
    ja .snap_clock
    ; Gentle proportional sync: pos += diff * 0.15
    mulsd xmm2, [dbl_0_15]
    addsd xmm1, xmm2
    movsd [rbx + CTX_POSITION_SEC], xmm1
    jmp .after_audio
.snap_clock:
    movsd [rbx + CTX_POSITION_SEC], xmm0
.after_audio:

    ; --- 7. A-B Loop check ---
    movsd xmm0, [rbx + CTX_AB_LOOP_A]
    xorpd xmm2, xmm2
    ucomisd xmm0, xmm2
    jb .no_ab_loop
    movsd xmm1, [rbx + CTX_AB_LOOP_B]
    ucomisd xmm1, xmm0
    jbe .no_ab_loop
    movsd xmm3, [rbx + CTX_POSITION_SEC]
    ucomisd xmm3, xmm1
    jb .no_ab_loop
    ; Hit B -> loop back to A!
    movsd [rbx + CTX_SEEK_TARGET_SEC], xmm0
    mov dword [rbx + CTX_SEEK_PENDING], 1
    jmp .end_tick
.no_ab_loop:

    ; --- 8. Video pump (Static FFmpeg -> Zero-copy swap -> D3D11) ---
    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .after_video

    xor r12d, r12d                      ; max 3 catch-up frames per tick
.video_pump:
    cmp r12d, 3
    jae .after_video

    cmp dword [rbx + CTX_HAS_PENDING_VFRAME], 0
    jne .have_vsample
    cmp dword [rbx + CTX_VIDEO_EOF], 0
    jne .after_video

    mov rcx, rbx
    call dec_read_next_video_to_pending
    cmp eax, 1
    jne .after_video

.have_vsample:
    movsd xmm0, [rbx + CTX_PENDING_VPTS]
    ucomisd xmm0, [rbx + CTX_POSITION_SEC]
    ja .after_video                     ; wait until clock catches up to frame PTS

    ; Time to present this frame (zero-copy swap)!
    mov rcx, rbx
    call dec_commit_pending_video
    movsd xmm0, [rbx + CTX_VIDEO_PTS_SEC]

    ; Only render to D3D11 if we're within 150ms of current position
    movsd xmm1, [rbx + CTX_POSITION_SEC]
    subsd xmm1, xmm0
    ucomisd xmm1, [dbl_0_15]
    ja .skip_render_catchup

    mov rcx, rbx
    call video_render_last_frame
    mov rcx, rbx
    call ext_on_new_video_frame
    jmp .after_video

.skip_render_catchup:
    inc r12d
    jmp .video_pump
.after_video:

    ; --- 9. EOF & File Loop detection ---
    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .audio_done_chk
    cmp dword [rbx + CTX_AUDIO_EOF], 0
    je .end_tick
    cmp dword [rbx + CTX_AUDIO_RING_COUNT], 0
    jne .end_tick
.audio_done_chk:
    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .both_eof
    cmp dword [rbx + CTX_VIDEO_EOF], 0
    je .end_tick
    cmp dword [rbx + CTX_HAS_PENDING_VFRAME], 0
    jne .end_tick

.both_eof:
    mov eax, [rbx + CTX_LOOP_FILE]
    test eax, eax
    jz .enter_eof
    cmp eax, 0
    jl .do_loop_inf
    dec eax
    mov [rbx + CTX_LOOP_FILE], eax
.do_loop_inf:
    xor eax, eax
    mov qword [rbx + CTX_SEEK_TARGET_SEC], rax
    mov dword [rbx + CTX_SEEK_PENDING], 1
    jmp .end_tick

.enter_eof:
    ; Check if playlist has a next item to auto-advance
    mov rcx, rbx
    call ext_try_playlist_advance
    test eax, eax
    jnz .end_tick
    mov dword [rbx + CTX_STATE], PP_STATE_EOF
    mov rcx, rbx
    mov edx, 1
    call audio_pause_wasapi
    mov rcx, rbx
    mov edx, MPV_EVENT_END_FILE
    call ev_push

.end_tick:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection

    ; Poll observed properties lightly (~25 Hz)
    inc dword [rbx + CTX_OBS_TICK]
    cmp dword [rbx + CTX_OBS_TICK], 10
    jb .skip_obs
    mov dword [rbx + CTX_OBS_TICK], 0
    mov rcx, rbx
    call ext_poll_observers
.skip_obs:

    mov ecx, 4                          ; 4ms tick (~250Hz)
    call Sleep
    jmp .main_loop

.wait_idle:
    lea rcx, [rbx + CTX_LAST_QPC]
    call QueryPerformanceCounter
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection

    mov rcx, [rbx + CTX_WAKE_EVENT]
    mov edx, 15
    call WaitForSingleObject
    jmp .main_loop

.exit_thread:
    call CoUninitialize
    xor eax, eax
    add rsp, 80
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; =============================================================================
; Exported PurePlayer Native API (pp_*)
; =============================================================================

; pp_get_version() -> eax (0x00010000 = 1.0.0)
pp_get_version:
    mov eax, PP_VERSION_INT
    ret

; pp_create() -> rax (PLAYER_CTX* or NULL)
pp_create:
    push rbx
    sub rsp, 48

    ; Global timeBeginPeriod(1) once
    cmp dword [g_mf_started], 0
    jne .mf_ok
    mov dword [g_mf_started], 1
    mov ecx, 1
    call timeBeginPeriod
.mf_ok:

    ; Allocate PLAYER_CTX zero-initialized
    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, SIZEOF_PLAYER_CTX
    call HeapAlloc
    test rax, rax
    jz .fail
    mov rbx, rax

    ; Initialize CRITICAL_SECTION
    lea rcx, [rbx + CTX_CS_LOCK]
    call InitializeCriticalSection

    ; Create auto-reset wake event
    xor ecx, ecx
    xor edx, edx
    xor r8d, r8d
    xor r9d, r9d
    call CreateEventW
    mov [rbx + CTX_WAKE_EVENT], rax

    ; QueryPerformanceFrequency
    lea rcx, [rbx + CTX_QPC_FREQ]
    call QueryPerformanceFrequency

    ; Monotonic client ID
    mov rax, 1
    lock xadd [g_next_client_id], rax
    inc rax
    mov [rbx + CTX_CLIENT_ID], rax

    ; Default parameters (exact mpv + RubberBand R3 Finer defaults!)
    mov dword [rbx + CTX_INITIALIZED], 1
    mov dword [rbx + CTX_STATE], PP_STATE_IDLE
    mov dword [rbx + CTX_KEEP_ASPECT], 1
    mov dword [rbx + CTX_RB_OPTIONS], RB_DEFAULT_OPTIONS
    mov dword [rbx + CTX_PITCH_CORRECTION], 1
    mov dword [rbx + CTX_CUR_AUDIO_TRACK], -1
    mov dword [rbx + CTX_CUR_VIDEO_TRACK], -1

    movsd xmm0, [dbl_1_0]
    movsd [rbx + CTX_SPEED], xmm0
    movsd [rbx + CTX_PITCH_SCALE], xmm0
    movsd xmm0, [dbl_100_0]
    movsd [rbx + CTX_VOLUME], xmm0
    movsd xmm0, [dbl_neg1_0]
    movsd [rbx + CTX_AB_LOOP_A], xmm0
    movsd [rbx + CTX_AB_LOOP_B], xmm0

    ; Video EQ & GPU Shader defaults: contrast=1, sat=1, gamma=1, Catmull-Rom bicubic=1, Bayer dither=1
    mov eax, [flt_pos1_0]
    mov [rbx + CTX_EQ_CONTRAST], eax
    mov [rbx + CTX_EQ_SATURATION], eax
    mov [rbx + CTX_EQ_GAMMA], eax
    mov [rbx + CTX_GPU_SCALE_MODE], eax
    mov [rbx + CTX_GPU_DITHER], eax

    ; Client name = "pureplayer"
    lea rcx, [rbx + CTX_CLIENT_NAME]
    lea rdx, [str_client_name]
    call strcpy

    ; Initialize extended libmpv/Playlist/Subtitle/OSD state
    mov rcx, rbx
    call ext_create

    ; Launch worker thread
    xor ecx, ecx
    xor edx, edx
    lea r8, [player_worker_thread]
    mov r9, rbx
    mov dword [rsp+32], 0
    mov qword [rsp+40], 0
    call CreateThread
    mov [rbx + CTX_WORKER_THREAD], rax

    mov rax, rbx
    add rsp, 48
    pop rbx
    ret

.fail:
    xor eax, eax
    add rsp, 48
    pop rbx
    ret

; pp_destroy(rcx = PLAYER_CTX*)
pp_destroy:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .done

    ; Save watch-later & detach HWND/OSC before shutting down media
    mov rcx, rbx
    call ext_before_destroy

    ; Signal worker thread to quit and wake it
    mov dword [rbx + CTX_QUIT_FLAG], 1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    test rcx, rcx
    jz .no_ev
    call SetEvent
.no_ev:

    mov rcx, [rbx + CTX_WORKER_THREAD]
    test rcx, rcx
    jz .no_thr
    mov edx, 5000
    call WaitForSingleObject
    mov rcx, [rbx + CTX_WORKER_THREAD]
    call CloseHandle
    mov qword [rbx + CTX_WORKER_THREAD], 0
.no_thr:

    mov rcx, [rbx + CTX_WAKE_EVENT]
    test rcx, rcx
    jz .no_ev_close
    call CloseHandle
    mov qword [rbx + CTX_WAKE_EVENT], 0
.no_ev_close:

    mov rcx, rbx
    call audio_shutdown
    mov rcx, rbx
    call video_shutdown
    mov rcx, rbx
    call mf_close_media

    ; Destroy extended libmpv/Playlist/Subtitle/OSD state
    mov rcx, rbx
    call ext_destroy

    ; Free double-buffered video frame buffers
    mov r8, [rbx + CTX_LAST_FRAME_BUF]
    test r8, r8
    jz .no_lfb
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, [rbx + CTX_LAST_FRAME_BUF]
    call HeapFree
.no_lfb:
    mov r8, [rbx + CTX_PENDING_VSAMPLE]
    test r8, r8
    jz .no_pfb
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, [rbx + CTX_PENDING_VSAMPLE]
    call HeapFree
.no_pfb:

    lea rcx, [rbx + CTX_CS_LOCK]
    call DeleteCriticalSection

    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, rbx
    call HeapFree

.done:
    add rsp, 32
    pop rbx
    ret

; pp_set_hwnd(rcx = PLAYER_CTX*, rdx = HWND) -> eax
pp_set_hwnd:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx
    mov rsi, rdx
    test rbx, rbx
    jz .err

    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection

    cmp [rbx + CTX_HWND], rsi
    je .same
    mov rcx, rbx
    call video_shutdown
    mov [rbx + CTX_HWND], rsi
    mov rcx, rbx
    mov rdx, rsi
    call ext_on_set_hwnd
    test rsi, rsi
    jz .same
    test eax, eax
    jz .hwnd_ok
    mov rcx, rbx
    call video_init_d3d
.hwnd_ok:
    mov dword [rbx + CTX_VIDEO_REPAINT], 1
.same:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 40
    pop rsi
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 40
    pop rsi
    pop rbx
    ret

; pp_resize(rcx = PLAYER_CTX*, edx = width, r8d = height) -> eax
pp_resize:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    cmp edx, 1
    jl .ok
    cmp r8d, 1
    jl .ok
    mov [rbx + CTX_WIN_W], edx
    mov [rbx + CTX_WIN_H], r8d
    mov dword [rbx + CTX_RESIZE_PENDING], 1
    mov rcx, rbx
    call ext_on_resize
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
.ok:
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_load(rcx = PLAYER_CTX*, rdx = const char* utf8_path) -> eax
; Opens media synchronously (so duration/video/audio info are immediately ready),
; initializes RubberBand R3 & WASAPI, shows first frame, and starts playback!
pp_load:
    push rbx
    push rsi
    push rdi
    sub rsp, 48
    mov rbx, rcx
    mov rsi, rdx
    test rbx, rbx
    jz .err

    ; Run blocking on_load hooks + stream-open-filename rewrite + set FFmpeg open context (BEFORE lock!)
    mov rcx, rbx
    mov rdx, rsi
    call ext_prepare_load
    test rax, rax
    jz .keep_rsi
    mov rsi, rax
.keep_rsi:

    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection

    ; Stop current playback
    mov dword [rbx + CTX_STATE], PP_STATE_STOPPED
    mov dword [rbx + CTX_SEEK_PENDING], 0
    mov dword [rbx + CTX_FRAME_STEP_REQ], 0
    mov rcx, rbx
    call audio_shutdown

    ; Open media via Media Foundation
    mov rcx, rbx
    mov rdx, rsi
    call mf_open_media
    mov edi, eax
    test edi, edi
    js .unlock_ret

    ; Attach Subtitle/OSD + apply saved hwdec/vf/af/HDR/rotate options
    mov rcx, rbx
    call ext_on_media_opened

    mov rcx, rbx
    mov edx, MPV_EVENT_START_FILE
    call ev_push

    ; Init WASAPI + RubberBand R3 if media has audio
    mov rcx, rbx
    call audio_init

    ; If HWND is set and libplacebo swapchain is not active, init fallback D3D11
    cmp qword [rbx + CTX_HWND], 0
    je .no_d3d
    mov rcx, rbx
    mov rdx, [rbx + CTX_HWND]
    call ext_on_set_hwnd
    test eax, eax
    jz .no_d3d
    mov rcx, rbx
    call video_init_d3d
.no_d3d:

    ; Decode and render first video frame immediately
    mov rcx, rbx
    call player_decode_and_show_one_video_frame

    ; Reset playback clock & enter PLAYING
    xor eax, eax
    mov qword [rbx + CTX_POSITION_SEC], rax
    lea rcx, [rbx + CTX_LAST_QPC]
    call QueryPerformanceCounter
    mov dword [rbx + CTX_STATE], PP_STATE_PLAYING

    mov rcx, rbx
    mov edx, MPV_EVENT_FILE_LOADED
    call ev_push
    mov rcx, rbx
    mov edx, MPV_EVENT_VIDEO_RECONFIG
    call ev_push
    mov rcx, rbx
    mov edx, MPV_EVENT_AUDIO_RECONFIG
    call ev_push
    xor edi, edi

.unlock_ret:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    test edi, edi
    js .load_done
    mov rcx, rbx
    call ext_post_load
.load_done:
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    mov eax, edi
    add rsp, 48
    pop rdi
    pop rsi
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 48
    pop rdi
    pop rsi
    pop rbx
    ret

; pp_play(rcx = PLAYER_CTX*) -> eax
pp_play:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    cmp qword [rbx + CTX_MF_READER], 0
    je .unlock
    cmp dword [rbx + CTX_STATE], PP_STATE_EOF
    jne .not_eof
    ; Replay from 0 on play after EOF
    xor eax, eax
    mov qword [rbx + CTX_SEEK_TARGET_SEC], rax
    mov dword [rbx + CTX_SEEK_PENDING], 1
.not_eof:
    mov dword [rbx + CTX_STATE], PP_STATE_PLAYING
    lea rcx, [rbx + CTX_LAST_QPC]
    call QueryPerformanceCounter
    mov rcx, rbx
    xor edx, edx
    call audio_pause_wasapi
.unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_pause(rcx = PLAYER_CTX*) -> eax
pp_pause:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    cmp dword [rbx + CTX_STATE], PP_STATE_PLAYING
    jne .unlock
    mov dword [rbx + CTX_STATE], PP_STATE_PAUSED
    mov rcx, rbx
    mov edx, 1
    call audio_pause_wasapi
.unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_toggle_pause(rcx = PLAYER_CTX*) -> eax
pp_toggle_pause:
    test rcx, rcx
    jz .err
    cmp dword [rcx + CTX_STATE], PP_STATE_PLAYING
    je pp_pause
    jmp pp_play
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

; pp_stop(rcx = PLAYER_CTX*) -> eax
pp_stop:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    mov dword [rbx + CTX_STATE], PP_STATE_STOPPED
    mov rcx, rbx
    call audio_shutdown
    mov rcx, rbx
    call mf_close_media
    mov rcx, rbx
    mov edx, MPV_EVENT_END_FILE
    call ev_push
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_seek(rcx = PLAYER_CTX*, xmm1 = double seconds) -> eax
pp_seek:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    test rbx, rbx
    jz .err
    movsd [rsp+32], xmm1
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    movsd xmm1, [rsp+32]
    xorpd xmm0, xmm0
    maxsd xmm1, xmm0
    movsd [rbx + CTX_SEEK_TARGET_SEC], xmm1
    mov dword [rbx + CTX_SEEK_PENDING], 1
    cmp dword [rbx + CTX_STATE], PP_STATE_EOF
    jne .unlock
    mov dword [rbx + CTX_STATE], PP_STATE_PLAYING
.unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 48
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 48
    pop rbx
    ret

; pp_seek_relative(rcx = PLAYER_CTX*, xmm1 = double delta_sec) -> eax
pp_seek_relative:
    test rcx, rcx
    jz .err
    addsd xmm1, [rcx + CTX_POSITION_SEC]
    jmp pp_seek
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

; pp_frame_step(rcx = PLAYER_CTX*) -> eax
pp_frame_step:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    mov dword [rbx + CTX_FRAME_STEP_REQ], 1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_frame_back_step(rcx = PLAYER_CTX*) -> eax
pp_frame_back_step:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    mov dword [rbx + CTX_FRAME_STEP_REQ], -1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; =============================================================================
; RubberBand R3 Speed / Pitch / Formant / Options API
; =============================================================================

; pp_set_speed(rcx = PLAYER_CTX*, xmm1 = double speed [0.05..10.0]) -> eax
pp_set_speed:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    test rbx, rbx
    jz .err
    maxsd xmm1, [dbl_0_05]
    minsd xmm1, [dbl_10_0]
    movsd [rsp+32], xmm1
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    movsd xmm1, [rsp+32]
    movsd [rbx + CTX_SPEED], xmm1
    mov rcx, rbx
    call audio_apply_rb_params
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 48
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 48
    pop rbx
    ret

pp_get_speed:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_SPEED]
.done:
    ret

; pp_set_pitch_scale(rcx = PLAYER_CTX*, xmm1 = double scale [0.05..8.0]) -> eax
pp_set_pitch_scale:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    test rbx, rbx
    jz .err
    maxsd xmm1, [dbl_0_05]
    minsd xmm1, [dbl_8_0]
    movsd [rsp+32], xmm1
    ; Compute semitones = 12.0 * log2(scale)
    movsd xmm0, xmm1
    call log2
    mulsd xmm0, [dbl_12_0]
    movsd [rsp+40], xmm0

    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    movsd xmm0, [rsp+32]
    movsd [rbx + CTX_PITCH_SCALE], xmm0
    movsd xmm0, [rsp+40]
    movsd [rbx + CTX_PITCH_SEMITONES], xmm0
    mov rcx, rbx
    call audio_apply_rb_params
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 48
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 48
    pop rbx
    ret

pp_get_pitch_scale:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_PITCH_SCALE]
.done:
    ret

; pp_set_pitch_semitones(rcx = PLAYER_CTX*, xmm1 = double semitones [-24.0..+24.0]) -> eax
pp_set_pitch_semitones:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    test rbx, rbx
    jz .err
    maxsd xmm1, [dbl_neg24_0]
    minsd xmm1, [dbl_pos24_0]
    movsd [rsp+32], xmm1
    divsd xmm1, [dbl_12_0]
    movsd xmm0, [dbl_2_0]
    call pow
    movsd [rsp+40], xmm0

    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    movsd xmm0, [rsp+40]
    movsd [rbx + CTX_PITCH_SCALE], xmm0
    movsd xmm0, [rsp+32]
    movsd [rbx + CTX_PITCH_SEMITONES], xmm0
    mov rcx, rbx
    call audio_apply_rb_params
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 48
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 48
    pop rbx
    ret

pp_get_pitch_semitones:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_PITCH_SEMITONES]
.done:
    ret

; pp_set_pitch_correction(rcx = PLAYER_CTX*, edx = int enable) -> eax
pp_set_pitch_correction:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx
    mov esi, edx
    test rbx, rbx
    jz .err
    xor eax, eax
    test esi, esi
    setne al
    mov esi, eax
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    mov [rbx + CTX_PITCH_CORRECTION], esi
    mov rcx, rbx
    call audio_apply_rb_params
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 40
    pop rsi
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 40
    pop rsi
    pop rbx
    ret

pp_get_pitch_correction:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_PITCH_CORRECTION]
.done:
    ret

; pp_set_formant_scale(rcx = PLAYER_CTX*, xmm1 = double scale) -> eax
pp_set_formant_scale:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    test rbx, rbx
    jz .err
    movsd [rsp+32], xmm1
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    movsd xmm1, [rsp+32]
    movsd [rbx + CTX_FORMANT_SCALE], xmm1
    mov rcx, rbx
    call audio_apply_rb_params
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 48
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 48
    pop rbx
    ret

pp_get_formant_scale:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_FORMANT_SCALE]
.done:
    ret

; pp_set_rubberband_options(rcx = PLAYER_CTX*, edx = int options_bitmask) -> eax
pp_set_rubberband_options:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx
    mov esi, edx
    test rbx, rbx
    jz .err
    or esi, RB_OPT_PROCESS_REALTIME
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    mov [rbx + CTX_RB_OPTIONS], esi
    mov dword [rbx + CTX_RB_RECREATE_REQ], 1
    cmp qword [rbx + CTX_RB_STATE], 0
    je .unlock
    mov rcx, rbx
    call audio_recreate_rubberband
.unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 40
    pop rsi
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 40
    pop rsi
    pop rbx
    ret

pp_get_rubberband_options:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_RB_OPTIONS]
.done:
    ret

; pp_get_rubberband_engine_version(rcx = PLAYER_CTX*) -> eax (3=R3 Finer, 2=R2 Faster)
pp_get_rubberband_engine_version:
    sub rsp, 40
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rax, [rcx + CTX_RB_STATE]
    test rax, rax
    jz .from_opts
    mov rcx, rax
    call rubberband_get_engine_version
    jmp .done
.from_opts:
    mov eax, 2
    test dword [rcx + CTX_RB_OPTIONS], RB_OPT_ENGINE_FINER
    jz .done
    mov eax, 3
.done:
    add rsp, 40
    ret

; =============================================================================
; Volume, Mute, Audio Delay, Loop, A-B Loop, Tracks
; =============================================================================

pp_set_volume:
    test rcx, rcx
    jz .err
    xorpd xmm0, xmm0
    maxsd xmm1, xmm0
    minsd xmm1, [dbl_200_0]
    movsd [rcx + CTX_VOLUME], xmm1
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

pp_get_volume:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_VOLUME]
.done:
    ret

pp_set_mute:
    test rcx, rcx
    jz .err
    xor eax, eax
    test edx, edx
    setne al
    mov [rcx + CTX_MUTE], eax
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

pp_get_mute:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_MUTE]
.done:
    ret

pp_set_audio_delay:
    test rcx, rcx
    jz .err
    movsd [rcx + CTX_AUDIO_DELAY], xmm1
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

pp_get_audio_delay:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_AUDIO_DELAY]
.done:
    ret

pp_set_loop:
    test rcx, rcx
    jz .err
    mov [rcx + CTX_LOOP_FILE], edx
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

pp_get_loop:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_LOOP_FILE]
.done:
    ret

; pp_set_ab_loop(rcx = PLAYER_CTX*, xmm1 = double a_sec, xmm2 = double b_sec)
pp_set_ab_loop:
    test rcx, rcx
    jz .err
    movsd [rcx + CTX_AB_LOOP_A], xmm1
    movsd [rcx + CTX_AB_LOOP_B], xmm2
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

; pp_set_audio_track(rcx = PLAYER_CTX*, edx = track_idx 0..N-1 or -1 to disable) -> eax
pp_set_audio_track:
    push rbx
    push rsi
    sub rsp, 88
    ; [rsp+32..79] = FFMediaInfo (48 bytes)
    mov rbx, rcx
    mov esi, edx
    test rbx, rbx
    jz .err
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    cmp qword [rbx + CTX_MF_READER], 0
    je .fail_unlock

    mov rcx, rbx
    call audio_shutdown

    mov rcx, [rbx + CTX_MF_READER]
    mov edx, esi
    lea r8, [rsp+32]
    call ff_select_audio_track
    test eax, eax
    js .fail_unlock

    mov eax, [rsp+32 + FFI_HAS_AUDIO]
    mov [rbx + CTX_HAS_AUDIO], eax
    mov eax, [rsp+32 + FFI_AUDIO_RATE]
    mov [rbx + CTX_AUDIO_RATE], eax
    mov eax, [rsp+32 + FFI_AUDIO_CHANNELS]
    mov [rbx + CTX_AUDIO_CHANNELS], eax
    mov [rbx + CTX_CUR_AUDIO_TRACK], esi

    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .ok_unlock
    mov rcx, rbx
    call audio_init
    movsd xmm0, [rbx + CTX_POSITION_SEC]
    movsd [rbx + CTX_SEEK_TARGET_SEC], xmm0
    mov dword [rbx + CTX_SEEK_PENDING], 1
.ok_unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 88
    pop rsi
    pop rbx
    ret
.fail_unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 88
    pop rsi
    pop rbx
    ret

; pp_set_video_track(rcx = PLAYER_CTX*, edx = track_idx 0..N-1 or -1) -> eax
pp_set_video_track:
    push rbx
    push rsi
    sub rsp, 88
    ; [rsp+32..79] = FFMediaInfo (48 bytes)
    mov rbx, rcx
    mov esi, edx
    test rbx, rbx
    jz .err
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    cmp qword [rbx + CTX_MF_READER], 0
    je .fail_unlock

    mov rcx, [rbx + CTX_MF_READER]
    mov edx, esi
    lea r8, [rsp+32]
    call ff_select_video_track
    test eax, eax
    js .fail_unlock

    mov eax, [rsp+32 + FFI_HAS_VIDEO]
    mov [rbx + CTX_HAS_VIDEO], eax
    mov eax, [rsp+32 + FFI_VIDEO_W]
    mov [rbx + CTX_VIDEO_W], eax
    shl eax, 2
    mov [rbx + CTX_VIDEO_STRIDE], eax
    mov eax, [rsp+32 + FFI_VIDEO_H]
    mov [rbx + CTX_VIDEO_H], eax
    movsd xmm0, [rsp+32 + FFI_VIDEO_FPS]
    movsd [rbx + CTX_VIDEO_FPS], xmm0
    mov [rbx + CTX_CUR_VIDEO_TRACK], esi
    mov dword [rbx + CTX_HAS_PENDING_VFRAME], 0

    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .ok_unlock
    mov rcx, rbx
    call dec_ensure_video_bufs
    movsd xmm0, [rbx + CTX_POSITION_SEC]
    movsd [rbx + CTX_SEEK_TARGET_SEC], xmm0
    mov dword [rbx + CTX_SEEK_PENDING], 1
.ok_unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    xor eax, eax
    add rsp, 88
    pop rsi
    pop rbx
    ret
.fail_unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 88
    pop rsi
    pop rbx
    ret

; pp_get_track_counts(rcx = PLAYER_CTX*, rdx = int* out_video, r8 = int* out_audio) -> eax
pp_get_track_counts:
    test rcx, rcx
    jz .err
    test rdx, rdx
    jz .no_v
    mov eax, [rcx + CTX_VIDEO_TRACK_COUNT]
    mov [rdx], eax
.no_v:
    test r8, r8
    jz .no_a
    mov eax, [rcx + CTX_AUDIO_TRACK_COUNT]
    mov [r8], eax
.no_a:
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

; =============================================================================
; Video Equalizer, Aspect Ratio, Info, Raw Frame & Screenshot
; =============================================================================

pp_set_keep_aspect:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    xor eax, eax
    test edx, edx
    setne al
    mov [rbx + CTX_KEEP_ASPECT], eax
    mov dword [rbx + CTX_VIDEO_REPAINT], 1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_set_video_eq(rcx=ctx, xmm1=float brightness[-1..1], xmm2=float contrast[0..2],
;                 xmm3=float saturation[0..2], [rsp+40]=float gamma[0.1..4])
pp_set_video_eq:
    push rbx
    sub rsp, 32
    ; Stack before push: [rsp+40] was arg5 (gamma). After push+sub 32: [rsp+32+8+40] = [rsp+80]!
    mov rbx, rcx
    test rbx, rbx
    jz .err
    movss [rbx + CTX_EQ_BRIGHTNESS], xmm1
    movss [rbx + CTX_EQ_CONTRAST], xmm2
    movss [rbx + CTX_EQ_SATURATION], xmm3
    movss xmm0, [rsp+80]
    maxss xmm0, [flt_0_1]
    minss xmm0, [flt_4_0]
    movss [rbx + CTX_EQ_GAMMA], xmm0
    mov dword [rbx + CTX_VIDEO_REPAINT], 1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_set_video_flip(rcx = ctx, edx = flip_x, r8d = flip_y)
pp_set_video_flip:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .err
    xor eax, eax
    test edx, edx
    jz .fx0
    mov eax, [flt_pos1_0]
.fx0:
    mov [rbx + CTX_EQ_FLIP_X], eax
    xor eax, eax
    test r8d, r8d
    jz .fy0
    mov eax, [flt_pos1_0]
.fy0:
    mov [rbx + CTX_EQ_FLIP_Y], eax
    mov dword [rbx + CTX_VIDEO_REPAINT], 1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    call SetEvent
    xor eax, eax
    add rsp, 32
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 32
    pop rbx
    ret

; pp_get_video_size(rcx = ctx, rdx = int* out_w, r8 = int* out_h) -> eax
pp_get_video_size:
    test rcx, rcx
    jz .err
    test rdx, rdx
    jz .no_w
    mov eax, [rcx + CTX_VIDEO_W]
    mov [rdx], eax
.no_w:
    test r8, r8
    jz .no_h
    mov eax, [rcx + CTX_VIDEO_H]
    mov [r8], eax
.no_h:
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

pp_get_video_fps:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_VIDEO_FPS]
.done:
    ret

; pp_get_audio_info(rcx = ctx, rdx = int* out_rate, r8 = int* out_channels) -> eax
pp_get_audio_info:
    test rcx, rcx
    jz .err
    test rdx, rdx
    jz .no_r
    mov eax, [rcx + CTX_AUDIO_RATE]
    mov [rdx], eax
.no_r:
    test r8, r8
    jz .no_c
    mov eax, [rcx + CTX_AUDIO_CHANNELS]
    mov [r8], eax
.no_c:
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

; pp_get_video_frame(rcx = ctx, rdx = void* dst_bgra, r8d = dst_bytes) -> eax (bytes copied or <0)
pp_get_video_frame:
    push rbx
    push rsi
    push rdi
    sub rsp, 32
    mov rbx, rcx
    mov rdi, rdx
    mov esi, r8d
    test rbx, rbx
    jz .err
    test rdi, rdi
    jz .err

    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    cmp dword [rbx + CTX_HAS_LAST_FRAME], 0
    je .no_frame
    mov eax, [rbx + CTX_LAST_FRAME_STRIDE]
    imul eax, [rbx + CTX_VIDEO_H]
    cmp esi, eax
    jb .no_frame
    mov ecx, eax
    mov rsi, [rbx + CTX_LAST_FRAME_BUF]
    push rax
    rep movsb
    pop rax
    mov esi, eax
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    mov eax, esi
    add rsp, 32
    pop rdi
    pop rsi
    pop rbx
    ret
.no_frame:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
.err:
    mov eax, -1
    add rsp, 32
    pop rdi
    pop rsi
    pop rbx
    ret

; pp_screenshot_bmp(rcx = ctx, rdx = const char* utf8_path) -> eax
pp_screenshot_bmp:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx
    mov rsi, rdx
    test rbx, rbx
    jz .err
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    mov rcx, rbx
    mov rdx, rsi
    call video_save_bmp
    mov esi, eax
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
    mov eax, esi
    add rsp, 40
    pop rsi
    pop rbx
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    add rsp, 40
    pop rsi
    pop rbx
    ret

; =============================================================================
; State / Clock / Events / Last Error
; =============================================================================

pp_get_position:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_POSITION_SEC]
.done:
    ret

pp_get_duration:
    xorpd xmm0, xmm0
    test rcx, rcx
    jz .done
    movsd xmm0, [rcx + CTX_DURATION_SEC]
.done:
    ret

pp_get_state:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_STATE]
.done:
    ret

pp_get_last_error:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_LAST_ERROR]
.done:
    ret

; pp_poll_event(rcx = PLAYER_CTX*) -> eax (MPV_EVENT_* or 0)
pp_poll_event:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx
    xor esi, esi
    test rbx, rbx
    jz .done
    lea rcx, [rbx + CTX_CS_LOCK]
    call EnterCriticalSection
    mov eax, [rbx + CTX_EV_COUNT]
    test eax, eax
    jz .unlock
    mov edx, [rbx + CTX_EV_HEAD]
    mov esi, [rbx + CTX_EV_QUEUE + rdx*4]
    inc edx
    and edx, (EVENT_QUEUE_CAP - 1)
    mov [rbx + CTX_EV_HEAD], edx
    dec eax
    mov [rbx + CTX_EV_COUNT], eax
.unlock:
    lea rcx, [rbx + CTX_CS_LOCK]
    call LeaveCriticalSection
.done:
    mov eax, esi
    add rsp, 40
    pop rsi
    pop rbx
    ret

; =============================================================================
; libmpv-Compatible Client API Subset (mpv_*)
; Supports rubberband AF option parsing, properties, commands & event loop!
; =============================================================================

mpv_client_api_version:
    mov eax, MPV_CLIENT_API_VERSION_VAL
    ret

mpv_free:
    sub rsp, 40
    test rcx, rcx
    jz .done
    call free
.done:
    add rsp, 40
    ret

mpv_client_name:
    lea rax, [str_client_name]
    test rcx, rcx
    jz .done
    lea rax, [rcx + CTX_CLIENT_NAME]
.done:
    ret

mpv_client_id:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rax, [rcx + CTX_CLIENT_ID]
.done:
    ret

mpv_error_string:
    ; ecx = error code (0..-20)
    neg ecx
    cmp ecx, 20
    ja .unknown
    lea rax, [mpv_err_table]
    mov rax, [rax + rcx*8]
    ret
.unknown:
    lea rax, [err_str_unknown]
    ret

mpv_create:
    jmp pp_create

mpv_initialize:
    test rcx, rcx
    jz .err
    mov dword [rcx + CTX_INITIALIZED], 1
    xor eax, eax
    ret
.err:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    ret

mpv_destroy:
mpv_terminate_destroy:
    jmp pp_destroy

mpv_get_time_us:
    sub rsp, 56
    lea rcx, [rsp+32]
    call QueryPerformanceCounter
    lea rcx, [rsp+40]
    call QueryPerformanceFrequency
    mov rax, [rsp+32]
    cvtsi2sd xmm0, rax
    mulsd xmm0, [dbl_1000000]
    mov rax, [rsp+40]
    cvtsi2sd xmm1, rax
    divsd xmm0, xmm1
    cvttsd2si rax, xmm0
    add rsp, 56
    ret

mpv_get_time_ns:
    sub rsp, 56
    lea rcx, [rsp+32]
    call QueryPerformanceCounter
    lea rcx, [rsp+40]
    call QueryPerformanceFrequency
    mov rax, [rsp+32]
    cvtsi2sd xmm0, rax
    mulsd xmm0, [dbl_1000000000]
    mov rax, [rsp+40]
    cvtsi2sd xmm1, rax
    divsd xmm0, xmm1
    cvttsd2si rax, xmm0
    add rsp, 56
    ret

; -----------------------------------------------------------------------------
; Helper: parse_rubberband_af_string(rcx = PLAYER_CTX*, rdx = const char* af_str)
; Parses mpv-style "rubberband=engine=finer:formant=preserved:pitch-scale=1.25:..."
; Supports ALL af_rubberband.c options!
; -----------------------------------------------------------------------------
parse_rubberband_af_string:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 64
    ; 5 pushes + 64 -> aligned!

    mov rbx, rcx
    mov r12, rdx
    mov r13d, [rbx + CTX_RB_OPTIONS]

    ; Check "engine=finer" / "engine=faster"
    mov rcx, r12
    lea rdx, [tok_engine_finer]
    call strstr
    test rax, rax
    jz .chk_efast
    and r13d, not RB_OPT_ENGINE_FINER
    or r13d, RB_OPT_ENGINE_FINER
.chk_efast:
    mov rcx, r12
    lea rdx, [tok_engine_faster]
    call strstr
    test rax, rax
    jz .chk_fpres
    and r13d, not RB_OPT_ENGINE_FINER
.chk_fpres:
    ; formant=preserved / formant=shifted
    mov rcx, r12
    lea rdx, [tok_formant_pres]
    call strstr
    test rax, rax
    jz .chk_fshf
    or r13d, RB_OPT_FORMANT_PRESERVED
.chk_fshf:
    mov rcx, r12
    lea rdx, [tok_formant_shf]
    call strstr
    test rax, rax
    jz .chk_ctog
    and r13d, not RB_OPT_FORMANT_PRESERVED
.chk_ctog:
    ; channels=together / channels=apart
    mov rcx, r12
    lea rdx, [tok_chan_tog]
    call strstr
    test rax, rax
    jz .chk_cap
    or r13d, RB_OPT_CHANNELS_TOGETHER
.chk_cap:
    mov rcx, r12
    lea rdx, [tok_chan_apart]
    call strstr
    test rax, rax
    jz .chk_tcrisp
    and r13d, not RB_OPT_CHANNELS_TOGETHER
.chk_tcrisp:
    ; transients=crisp / mixed / smooth
    mov rcx, r12
    lea rdx, [tok_trans_crisp]
    call strstr
    test rax, rax
    jz .chk_tmix
    and r13d, not 0x300
.chk_tmix:
    mov rcx, r12
    lea rdx, [tok_trans_mixed]
    call strstr
    test rax, rax
    jz .chk_tsm
    and r13d, not 0x300
    or r13d, RB_OPT_TRANSIENTS_MIXED
.chk_tsm:
    mov rcx, r12
    lea rdx, [tok_trans_smooth]
    call strstr
    test rax, rax
    jz .chk_pqual
    and r13d, not 0x300
    or r13d, RB_OPT_TRANSIENTS_SMOOTH
.chk_pqual:
    ; pitch=quality / speed / consistency
    mov rcx, r12
    lea rdx, [tok_pitch_qual]
    call strstr
    test rax, rax
    jz .chk_pspd
    and r13d, not 0x06000000
    or r13d, RB_OPT_PITCH_HIGH_QUALITY
.chk_pspd:
    mov rcx, r12
    lea rdx, [tok_pitch_spd]
    call strstr
    test rax, rax
    jz .chk_pcon
    and r13d, not 0x06000000
.chk_pcon:
    mov rcx, r12
    lea rdx, [tok_pitch_con]
    call strstr
    test rax, rax
    jz .chk_phase
    and r13d, not 0x06000000
    or r13d, RB_OPT_PITCH_HIGH_CONSIST
.chk_phase:
    ; phase=laminar / independent
    mov rcx, r12
    lea rdx, [tok_phase_ind]
    call strstr
    test rax, rax
    jz .chk_plam
    or r13d, RB_OPT_PHASE_INDEPENDENT
.chk_plam:
    mov rcx, r12
    lea rdx, [tok_phase_lam]
    call strstr
    test rax, rax
    jz .chk_win
    and r13d, not RB_OPT_PHASE_INDEPENDENT
.chk_win:
    ; window=short / long / standard
    mov rcx, r12
    lea rdx, [tok_win_short]
    call strstr
    test rax, rax
    jz .chk_wlong
    and r13d, not 0x300000
    or r13d, RB_OPT_WINDOW_SHORT
.chk_wlong:
    mov rcx, r12
    lea rdx, [tok_win_long]
    call strstr
    test rax, rax
    jz .chk_wstd
    and r13d, not 0x300000
    or r13d, RB_OPT_WINDOW_LONG
.chk_wstd:
    mov rcx, r12
    lea rdx, [tok_win_std]
    call strstr
    test rax, rax
    jz .chk_smooth
    and r13d, not 0x300000
.chk_smooth:
    mov rcx, r12
    lea rdx, [tok_smooth_on]
    call strstr
    test rax, rax
    jz .chk_smoff
    or r13d, RB_OPT_SMOOTHING_ON
.chk_smoff:
    mov rcx, r12
    lea rdx, [tok_smooth_off]
    call strstr
    test rax, rax
    jz .chk_det
    and r13d, not RB_OPT_SMOOTHING_ON
.chk_det:
    ; detector=compound / percussive / soft
    mov rcx, r12
    lea rdx, [tok_det_perc]
    call strstr
    test rax, rax
    jz .chk_dsoft
    and r13d, not 0xC00
    or r13d, RB_OPT_DETECTOR_PERCUSSIVE
.chk_dsoft:
    mov rcx, r12
    lea rdx, [tok_det_soft]
    call strstr
    test rax, rax
    jz .chk_dcomp
    and r13d, not 0xC00
    or r13d, RB_OPT_DETECTOR_SOFT
.chk_dcomp:
    mov rcx, r12
    lea rdx, [tok_det_comp]
    call strstr
    test rax, rax
    jz .apply_opts
    and r13d, not 0xC00

.apply_opts:
    mov rcx, rbx
    mov edx, r13d
    call pp_set_rubberband_options

    ; Check pitch-scale=<double>
    mov rcx, r12
    lea rdx, [tok_pitch_scale]
    call strstr
    test rax, rax
    jz .done
    lea rcx, [rax + 12]                 ; skip "pitch-scale="
    xor edx, edx
    call strtod
    movsd xmm1, xmm0
    mov rcx, rbx
    call pp_set_pitch_scale

.done:
    xor eax, eax
    add rsp, 64
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret


; =============================================================================
; Internal FASM Accessors called by mpv_full.c (full libmpv-2.dll parity layer)
; =============================================================================

pp_internal_get_ff:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rax, [rcx + CTX_MF_READER]
.done:
    ret

pp_internal_get_ext:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rax, [rcx + CTX_EXT_PTR]
.done:
    ret

pp_internal_set_ext:
    test rcx, rcx
    jz .done
    mov [rcx + CTX_EXT_PTR], rdx
.done:
    ret

; pp_internal_set_hdr_rotate(rcx = ctx, xmm1 = float hdr_mode, xmm2 = float rotate_steps)
pp_internal_set_hdr_rotate:
    test rcx, rcx
    jz .done
    movss [rcx + CTX_EQ_HDR_MODE], xmm1
    movss [rcx + CTX_EQ_ROTATE_STEPS], xmm2
.done:
    ret

pp_internal_request_repaint:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .done
    mov dword [rbx + CTX_VIDEO_REPAINT], 1
    mov rcx, [rbx + CTX_WAKE_EVENT]
    test rcx, rcx
    jz .done
    call SetEvent
.done:
    add rsp, 32
    pop rbx
    ret

pp_internal_parse_rb_af:
    jmp parse_rubberband_af_string

pp_internal_get_client_id:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rax, [rcx + CTX_CLIENT_ID]
.done:
    ret

pp_internal_get_path:
    lea rax, [str_empty]
    test rcx, rcx
    jz .done
    lea rax, [rcx + CTX_PATH_UTF8]
.done:
    ret

pp_internal_get_ab_loop:
    test rcx, rcx
    jz .done
    test rdx, rdx
    jz .no_a
    movsd xmm0, [rcx + CTX_AB_LOOP_A]
    movsd [rdx], xmm0
.no_a:
    test r8, r8
    jz .done
    movsd xmm0, [rcx + CTX_AB_LOOP_B]
    movsd [r8], xmm0
.done:
    ret

; pp_internal_get_eq(rcx=ctx, rdx=float* b, r8=float* c, r9=float* s, [rsp+40]=float* g)
pp_internal_get_eq:
    test rcx, rcx
    jz .done
    test rdx, rdx
    jz .no_b
    mov eax, [rcx + CTX_EQ_BRIGHTNESS]
    mov [rdx], eax
.no_b:
    test r8, r8
    jz .no_c
    mov eax, [rcx + CTX_EQ_CONTRAST]
    mov [r8], eax
.no_c:
    test r9, r9
    jz .no_s
    mov eax, [rcx + CTX_EQ_SATURATION]
    mov [r9], eax
.no_s:
    mov rax, [rsp+40]
    test rax, rax
    jz .done
    mov edx, [rcx + CTX_EQ_GAMMA]
    mov [rax], edx
.done:
    ret

pp_internal_get_keep_aspect:
    xor eax, eax
    test rcx, rcx
    jz .done
    mov eax, [rcx + CTX_KEEP_ASPECT]
.done:
    ret

pp_internal_get_cur_tracks:
    xor eax, eax
    test rcx, rcx
    jz .done
    test rdx, rdx
    jz .no_v
    mov eax, [rcx + CTX_CUR_VIDEO_TRACK]
    mov [rdx], eax
.no_v:
    test r8, r8
    jz .done
    mov eax, [rcx + CTX_CUR_AUDIO_TRACK]
    mov [r8], eax
.done:
    xor eax, eax
    ret

; pp_internal_set_gpu_flags(rcx=ctx, xmm1=float scale_mode, xmm2=float deband, xmm3=float dither)
pp_internal_set_gpu_flags:
    test rcx, rcx
    jz .done
    movss [rcx + CTX_GPU_SCALE_MODE], xmm1
    movss [rcx + CTX_GPU_DEBAND], xmm2
    movss [rcx + CTX_GPU_DITHER], xmm3
.done:
    ret

; pp_internal_set_icc_lut(rcx=ctx, rdx=uint8_t* lut_rgba_or_null)
pp_internal_set_icc_lut:
    test rcx, rcx
    jz .done
    mov [rcx + CTX_ICC_LUT_CPU], rdx
    test rdx, rdx
    jz .disable_icc
    mov dword [rcx + CTX_ICC_UPLOAD_PENDING], 1
    ret
.disable_icc:
    mov dword [rcx + CTX_ICC_UPLOAD_PENDING], 0
    mov dword [rcx + CTX_GPU_USE_ICC], 0
.done:
    ret
