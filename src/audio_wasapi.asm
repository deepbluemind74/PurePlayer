; =============================================================================
; PurePlayer.dll - WASAPI Audio Output & Rubber Band v4.0 R3 ("Finer") DSP
; Written in FASM x64, calling embedded static RubberBand v4.0 C-API directly.
; =============================================================================

; -----------------------------------------------------------------------------
; audio_shutdown(rcx = PLAYER_CTX*)
; Stops and releases WASAPI, RubberBand state, planar buffers, and ring buffer.
; -----------------------------------------------------------------------------
audio_shutdown:
    push rbx
    sub rsp, 32
    mov rbx, rcx

    ; Stop WASAPI if running
    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    test rcx, rcx
    jz .no_stop
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Stop]
.no_stop:
    mov dword [rbx + CTX_WASAPI_STARTED], 0

    COM_RELEASE [rbx + CTX_AUDIO_RENDER]
    COM_RELEASE [rbx + CTX_AUDIO_CLIENT]
    COM_RELEASE [rbx + CTX_MM_DEV]
    COM_RELEASE [rbx + CTX_MM_ENUM]

    ; Delete RubberBand state
    mov rcx, [rbx + CTX_RB_STATE]
    test rcx, rcx
    jz .no_rb
    mov qword [rbx + CTX_RB_STATE], 0
    call rubberband_delete
.no_rb:

    ; Free planar and ring buffers
    mov rcx, rbx
    call audio_free_buffers

    mov dword [rbx + CTX_AUDIO_RING_R], 0
    mov dword [rbx + CTX_AUDIO_RING_W], 0
    mov dword [rbx + CTX_AUDIO_RING_COUNT], 0
    mov dword [rbx + CTX_NO_AUDIO_OUT], 0

    add rsp, 32
    pop rbx
    ret

; Let's implement audio_free_buffers cleanly and call it from audio_shutdown!
audio_free_buffers:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx

    mov rsi, [rbx + CTX_RB_PLANAR_MEM]
    test rsi, rsi
    jz .skip_planar
    mov qword [rbx + CTX_RB_PLANAR_MEM], 0
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, rsi
    call HeapFree
.skip_planar:

    mov rsi, [rbx + CTX_AUDIO_RING_BUF]
    test rsi, rsi
    jz .skip_ring
    mov qword [rbx + CTX_AUDIO_RING_BUF], 0
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, rsi
    call HeapFree
.skip_ring:

    add rsp, 40
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_apply_rb_params(rcx = PLAYER_CTX*)
; Updates RubberBand time_ratio, pitch_scale, and formant_scale live.
; -----------------------------------------------------------------------------
audio_apply_rb_params:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    mov rcx, [rbx + CTX_RB_STATE]
    test rcx, rcx
    jz .done

    ; time_ratio = 1.0 / speed
    movsd xmm0, [dbl_1_0]
    divsd xmm0, [rbx + CTX_SPEED]
    movsd xmm1, xmm0
    call rubberband_set_time_ratio

    ; effective_pitch = pitch_scale (if pitch_correction != 0) else pitch_scale * speed
    movsd xmm1, [rbx + CTX_PITCH_SCALE]
    cmp dword [rbx + CTX_PITCH_CORRECTION], 0
    jne .pitch_ok
    mulsd xmm1, [rbx + CTX_SPEED]
.pitch_ok:
    ; Clamp pitch to [0.01, 100.0]
    maxsd xmm1, [dbl_0_01]
    minsd xmm1, [dbl_100_0]
    mov rcx, [rbx + CTX_RB_STATE]
    call rubberband_set_pitch_scale

    ; Formant scale if > 0.0
    movsd xmm1, [rbx + CTX_FORMANT_SCALE]
    xorpd xmm0, xmm0
    ucomisd xmm1, xmm0
    jbe .done
    mov rcx, [rbx + CTX_RB_STATE]
    call rubberband_set_formant_scale

.done:
    add rsp, 48
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_recreate_rubberband(rcx = PLAYER_CTX*) -> eax (0=OK, <0=err)
; Creates or recreates RubberBandState using current rate/channels/options.
; -----------------------------------------------------------------------------
audio_recreate_rubberband:
    push rbx
    sub rsp, 48
    mov rbx, rcx

    mov rcx, [rbx + CTX_RB_STATE]
    test rcx, rcx
    jz .create_new
    mov qword [rbx + CTX_RB_STATE], 0
    call rubberband_delete

.create_new:
    mov ecx, [rbx + CTX_AUDIO_RATE]
    mov edx, [rbx + CTX_AUDIO_CHANNELS]
    test ecx, ecx
    jz .fail
    test edx, edx
    jz .fail

    mov r8d, [rbx + CTX_RB_OPTIONS]
    or r8d, RB_OPT_PROCESS_REALTIME ; always realtime for playback

    ; arg4 (xmm3) = initialTimeRatio = 1.0 / speed
    movsd xmm3, [dbl_1_0]
    divsd xmm3, [rbx + CTX_SPEED]
    ; arg5 ([rsp+32]) = initialPitchScale
    movsd xmm0, [rbx + CTX_PITCH_SCALE]
    cmp dword [rbx + CTX_PITCH_CORRECTION], 0
    jne .p_ok
    mulsd xmm0, [rbx + CTX_SPEED]
.p_ok:
    movsd [rsp+32], xmm0
    call rubberband_new
    test rax, rax
    jz .fail
    mov [rbx + CTX_RB_STATE], rax

    ; Set max process size = RB_CHUNK_FRAMES
    mov rcx, rax
    mov edx, RB_CHUNK_FRAMES
    call rubberband_set_max_process_size

    ; Apply formant scale if set
    mov rcx, rbx
    call audio_apply_rb_params

    mov dword [rbx + CTX_RB_RECREATE_REQ], 0
    xor eax, eax
    add rsp, 48
    pop rbx
    ret

.fail:
    mov eax, MPV_ERROR_AO_INIT_FAILED
    add rsp, 48
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_init(rcx = PLAYER_CTX*) -> eax (0=OK, <0=err)
; Allocates planar & ring buffers, initializes RubberBand R3 & WASAPI shared mode.
; -----------------------------------------------------------------------------
audio_init:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 112
    ; 5 pushes + 112 -> (40 + 112 + 8) = 160 (16-byte aligned!)
    ; [rsp+64..81] = WAVEFORMATEX (18 bytes)

    mov rbx, rcx
    call audio_shutdown
    mov rcx, rbx
    call audio_free_buffers

    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .ok_no_audio

    mov r12d, [rbx + CTX_AUDIO_RATE]
    mov r13d, [rbx + CTX_AUDIO_CHANNELS]

    ; Allocate planar buffers: 16 * RB_CHUNK_FRAMES * 4 = 131072 bytes
    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, (16 * RB_CHUNK_FRAMES * 4)
    call HeapAlloc
    test rax, rax
    jz .fail_nomem
    mov [rbx + CTX_RB_PLANAR_MEM], rax

    ; Populate CTX_RB_IN_PTRS[0..7] and CTX_RB_OUT_PTRS[0..7]
    xor ecx, ecx
.init_ptrs:
    mov rdx, rax
    mov [rbx + CTX_RB_IN_PTRS + rcx*8], rdx
    add rax, (RB_CHUNK_FRAMES * 4)
    inc ecx
    cmp ecx, 8
    jb .init_ptrs

    xor ecx, ecx
.init_out_ptrs:
    mov rdx, rax
    mov [rbx + CTX_RB_OUT_PTRS + rcx*8], rdx
    add rax, (RB_CHUNK_FRAMES * 4)
    inc ecx
    cmp ecx, 8
    jb .init_out_ptrs

    ; Allocate interleaved float32 ring buffer: AUDIO_RING_FRAMES * channels * 4
    mov eax, AUDIO_RING_FRAMES
    imul eax, r13d
    shl eax, 2
    mov r8d, eax
    mov [rsp+96], r8d
    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, [rsp+96]
    call HeapAlloc
    test rax, rax
    jz .fail_nomem
    mov [rbx + CTX_AUDIO_RING_BUF], rax
    mov dword [rbx + CTX_AUDIO_RING_CAP], AUDIO_RING_FRAMES
    mov dword [rbx + CTX_AUDIO_RING_R], 0
    mov dword [rbx + CTX_AUDIO_RING_W], 0
    mov dword [rbx + CTX_AUDIO_RING_COUNT], 0

    ; Create RubberBand R3 engine
    mov rcx, rbx
    call audio_recreate_rubberband
    test eax, eax
    js .fail_rb

    ; Initialize WASAPI (best-effort: if no audio device, fallback gracefully to silent clock)
    mov dword [rbx + CTX_NO_AUDIO_OUT], 1

    ; CoCreateInstance(CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, IID_IMMDeviceEnumerator, &mm_enum)
    lea rcx, [CLSID_MMDeviceEnumerator_val]
    xor edx, edx
    mov r8d, CLSCTX_ALL
    lea r9, [IID_IMMDeviceEnumerator_val]
    lea rax, [rbx + CTX_MM_ENUM]
    mov [rsp+32], rax
    call CoCreateInstance
    test eax, eax
    js .wasapi_fallback

    ; GetDefaultAudioEndpoint(eRender, eConsole, &mm_dev)
    mov rcx, [rbx + CTX_MM_ENUM]
    mov edx, eRender
    mov r8d, eConsole
    lea r9, [rbx + CTX_MM_DEV]
    mov rax, [rcx]
    call qword [rax + VT_IMMDeviceEnumerator_GetDefaultAudioEndpoint]
    test eax, eax
    js .wasapi_fallback

    ; IMMDevice::Activate(IID_IAudioClient, CLSCTX_ALL, NULL, &audio_client)
    mov rcx, [rbx + CTX_MM_DEV]
    lea rdx, [IID_IAudioClient_val]
    mov r8d, CLSCTX_ALL
    xor r9d, r9d
    lea rax, [rbx + CTX_AUDIO_CLIENT]
    mov [rsp+32], rax
    mov rax, [rcx]
    call qword [rax + VT_IMMDevice_Activate]
    test eax, eax
    js .wasapi_fallback

    ; Build WAVEFORMATEX for IEEE Float32 at (rate, channels)
    mov word [rsp+64], WAVE_FORMAT_IEEE_FLOAT   ; wFormatTag = 3
    mov word [rsp+66], r13w                     ; nChannels
    mov dword [rsp+68], r12d                    ; nSamplesPerSec
    mov eax, r13d
    shl eax, 2                                  ; nBlockAlign = channels * 4
    mov word [rsp+76], ax
    imul eax, r12d                              ; nAvgBytesPerSec = rate * channels * 4
    mov dword [rsp+72], eax
    mov word [rsp+78], 32                       ; wBitsPerSample = 32
    mov word [rsp+80], 0                        ; cbSize = 0

    ; IAudioClient::Initialize(this, SHARED, AUTOCONVERTPCM|SRC_DEFAULT_QUALITY, 1000000, 0, &wfx, NULL)
    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    mov edx, AUDCLNT_SHAREMODE_SHARED
    mov r8d, AUDCLNT_INIT_FLAGS
    mov r9, 1000000                             ; 100 ms buffer in 100ns units
    mov qword [rsp+32], 0                       ; hnsPeriodicity = 0
    lea rax, [rsp+64]
    mov [rsp+40], rax                           ; pFormat = &wfx
    mov qword [rsp+48], 0                       ; AudioSessionGuid = NULL
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Initialize]
    test eax, eax
    js .wasapi_fallback

    ; GetBufferSize
    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    lea rdx, [rbx + CTX_WASAPI_BUF_FRAMES]
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_GetBufferSize]
    test eax, eax
    js .wasapi_fallback

    ; GetService(IID_IAudioRenderClient, &audio_render)
    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    lea rdx, [IID_IAudioRenderClient_val]
    lea r8, [rbx + CTX_AUDIO_RENDER]
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_GetService]
    test eax, eax
    js .wasapi_fallback

    mov dword [rbx + CTX_NO_AUDIO_OUT], 0
    jmp .ok_no_audio

.wasapi_fallback:
    ; Release partial WASAPI COM objects but keep RubberBand R3 alive!
    COM_RELEASE [rbx + CTX_AUDIO_RENDER]
    COM_RELEASE [rbx + CTX_AUDIO_CLIENT]
    COM_RELEASE [rbx + CTX_MM_DEV]
    COM_RELEASE [rbx + CTX_MM_ENUM]
    mov dword [rbx + CTX_NO_AUDIO_OUT], 1

.ok_no_audio:
    xor eax, eax
    add rsp, 112
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

.fail_rb:
    mov rcx, rbx
    call audio_free_buffers
    mov eax, MPV_ERROR_AO_INIT_FAILED
    add rsp, 112
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

.fail_nomem:
    mov eax, MPV_ERROR_NOMEM
    add rsp, 112
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_reset(rcx = PLAYER_CTX*)
; Resets RubberBand, WASAPI buffer, and ring buffer (used on seek/stop).
; -----------------------------------------------------------------------------
audio_reset:
    push rbx
    sub rsp, 32
    mov rbx, rcx

    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    test rcx, rcx
    jz .no_wasapi
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Stop]
    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Reset]
.no_wasapi:
    mov dword [rbx + CTX_WASAPI_STARTED], 0

    mov rcx, [rbx + CTX_RB_STATE]
    test rcx, rcx
    jz .no_rb
    call rubberband_reset
.no_rb:

    mov dword [rbx + CTX_AUDIO_RING_R], 0
    mov dword [rbx + CTX_AUDIO_RING_W], 0
    mov dword [rbx + CTX_AUDIO_RING_COUNT], 0
    mov dword [rbx + CTX_AUDIO_HAS_CLOCK], 0

    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_pause_wasapi(rcx = PLAYER_CTX*, edx = pause_flag)
; Stops WASAPI on pause, restarts on resume.
; -----------------------------------------------------------------------------
audio_pause_wasapi:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    mov rcx, [rbx + CTX_AUDIO_CLIENT]
    test rcx, rcx
    jz .done
    test edx, edx
    jz .resume
    cmp dword [rbx + CTX_WASAPI_STARTED], 0
    je .done
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Stop]
    mov dword [rbx + CTX_WASAPI_STARTED], 0
    jmp .done
.resume:
    cmp dword [rbx + CTX_WASAPI_STARTED], 0
    jne .done
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Start]
    mov dword [rbx + CTX_WASAPI_STARTED], 1
.done:
    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_drain_rb_to_ring(rcx = PLAYER_CTX*)
; Retrieves all available planar frames from RubberBand R3 and interleaves them
; into CTX_AUDIO_RING_BUF.
; -----------------------------------------------------------------------------
audio_drain_rb_to_ring:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 48
    ; 7 pushes + 48 -> aligned!

    mov rbx, rcx
    mov r12, [rbx + CTX_RB_STATE]
    test r12, r12
    jz .done
    mov r13d, [rbx + CTX_AUDIO_CHANNELS]

.drain_loop:
    ; Check ring free space
    mov eax, [rbx + CTX_AUDIO_RING_CAP]
    sub eax, [rbx + CTX_AUDIO_RING_COUNT]
    cmp eax, 64
    jb .done
    mov r14d, eax                   ; free_frames

    mov rcx, r12
    call rubberband_available
    test eax, eax
    jle .done

    ; chunk = min(avail, free_frames, RB_CHUNK_FRAMES)
    cmp eax, r14d
    jbe .c1
    mov eax, r14d
.c1:
    cmp eax, RB_CHUNK_FRAMES
    jbe .c2
    mov eax, RB_CHUNK_FRAMES
.c2:
    mov r14d, eax                   ; want_frames

    mov rcx, r12
    lea rdx, [rbx + CTX_RB_OUT_PTRS]
    mov r8d, r14d
    call rubberband_retrieve
    test eax, eax
    jz .done
    mov r14d, eax                   ; got_frames

    ; Interleave got_frames from CTX_RB_OUT_PTRS[0..ch-1] into CTX_AUDIO_RING_BUF
    mov r15d, [rbx + CTX_AUDIO_RING_W]
    mov r8d, [rbx + CTX_AUDIO_RING_CAP]
    mov r9, [rbx + CTX_AUDIO_RING_BUF]
    xor esi, esi                    ; frame i = 0..got_frames-1
.frame_loop:
    ; dst = ring_buf + (ring_w * channels) * 4
    mov eax, r15d
    imul eax, r13d
    lea rdi, [r9 + rax*4]

    xor ecx, ecx                    ; ch = 0..channels-1
.ch_loop:
    mov r10, [rbx + CTX_RB_OUT_PTRS + rcx*8]
    mov eax, [r10 + rsi*4]
    mov [rdi + rcx*4], eax
    inc ecx
    cmp ecx, r13d
    jb .ch_loop

    inc r15d
    cmp r15d, r8d
    jb .no_wrap
    xor r15d, r15d
.no_wrap:
    inc esi
    cmp esi, r14d
    jb .frame_loop

    mov [rbx + CTX_AUDIO_RING_W], r15d
    add [rbx + CTX_AUDIO_RING_COUNT], r14d
    jmp .drain_loop

.done:
    add rsp, 48
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_feed_f32_buffer(rcx = PLAYER_CTX*, rdx = const float* pcm, r8d = frames, xmm3 = double sample_pts)
; De-interleaves Float32 PCM -> RubberBand v4.0 R3 ("Finer") -> ring buffer.
; -----------------------------------------------------------------------------
audio_feed_f32_buffer:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 80
    ; 7 pushes + 80 -> aligned!
    ; [rsp+56] = double sample_pts
    ; [rsp+64] = uint32 remaining_frames
    ; [rsp+72] = const float* cur_src

    mov rbx, rcx
    mov [rsp+72], rdx
    mov [rsp+64], r8d
    movsd [rsp+56], xmm3

    test rdx, rdx
    jz .done
    test r8d, r8d
    jz .done

    ; Check if RubberBand needs recreation (e.g. engine changed R3 <-> R2)
    cmp dword [rbx + CTX_RB_RECREATE_REQ], 0
    je .rb_ok
    mov rcx, rbx
    call audio_recreate_rubberband
.rb_ok:

    mov rcx, [rbx + CTX_RB_STATE]
    test rcx, rcx
    jz .done

    mov r13d, [rbx + CTX_AUDIO_CHANNELS]
    mov eax, [rsp+64]

    ; Update CTX_AUDIO_FED_PTS_SEC = sample_pts + total_frames / audio_rate
    cvtsi2sd xmm0, rax
    mov ecx, [rbx + CTX_AUDIO_RATE]
    cvtsi2sd xmm1, rcx
    divsd xmm0, xmm1
    addsd xmm0, [rsp+56]
    movsd [rbx + CTX_AUDIO_FED_PTS_SEC], xmm0
    mov dword [rbx + CTX_AUDIO_HAS_CLOCK], 1

.chunk_loop:
    mov r14d, [rsp+64]
    test r14d, r14d
    jz .done
    cmp r14d, RB_CHUNK_FRAMES
    jbe .chunk_ok
    mov r14d, RB_CHUNK_FRAMES
.chunk_ok:

    ; De-interleave r14d frames from [rsp+72] into CTX_RB_IN_PTRS[0..ch-1]
    mov rsi, [rsp+72]
    xor edi, edi
.deint_frame:
    xor ecx, ecx
.deint_ch:
    mov r10, [rbx + CTX_RB_IN_PTRS + rcx*8]
    mov eax, [rsi + rcx*4]
    mov [r10 + rdi*4], eax
    inc ecx
    cmp ecx, r13d
    jb .deint_ch
    lea rsi, [rsi + r13*4]
    inc edi
    cmp edi, r14d
    jb .deint_frame

    mov [rsp+72], rsi
    sub [rsp+64], r14d

    ; rubberband_process(rb, &CTX_RB_IN_PTRS[0], r14d, 0)
    mov rcx, [rbx + CTX_RB_STATE]
    lea rdx, [rbx + CTX_RB_IN_PTRS]
    mov r8d, r14d
    xor r9d, r9d
    call rubberband_process

    ; Drain output into ring buffer
    mov rcx, rbx
    call audio_drain_rb_to_ring
    jmp .chunk_loop

.done:
    add rsp, 80
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; audio_flush_to_wasapi(rcx = PLAYER_CTX*) -> eax (frames written)
; Writes available ring frames into WASAPI with volume, mute, and soft-clipping.
; Also updates CTX_AUDIO_PTS_SEC for accurate A/V sync!
; -----------------------------------------------------------------------------
audio_flush_to_wasapi:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 64
    ; 7 pushes + 64 -> aligned!
    ; [rsp+32] = uint32 padding
    ; [rsp+40] = float* pDst

    mov rbx, rcx
    xor eax, eax
    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .done

    ; Drain any remaining RubberBand output first
    mov rcx, rbx
    call audio_drain_rb_to_ring

    cmp dword [rbx + CTX_NO_AUDIO_OUT], 0
    jne .headless_drain

    mov r12, [rbx + CTX_AUDIO_CLIENT]
    test r12, r12
    jz .done

    ; Query WASAPI current padding
    mov dword [rsp+32], 0
    mov rcx, r12
    lea rdx, [rsp+32]
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_GetCurrentPadding]
    test eax, eax
    js .done

    mov eax, [rbx + CTX_WASAPI_BUF_FRAMES]
    sub eax, [rsp+32]               ; avail_wasapi
    mov ecx, [rbx + CTX_AUDIO_RING_COUNT]
    cmp eax, ecx
    jbe .min_ok
    mov eax, ecx
.min_ok:
    mov r14d, eax                   ; to_write
    test r14d, r14d
    jz .update_clock

    ; IAudioRenderClient::GetBuffer(to_write, &pDst)
    mov qword [rsp+40], 0
    mov rcx, [rbx + CTX_AUDIO_RENDER]
    mov edx, r14d
    lea r8, [rsp+40]
    mov rax, [rcx]
    call qword [rax + VT_IAudioRenderClient_GetBuffer]
    test eax, eax
    js .update_clock

    ; Compute linear gain = mute ? 0.0f : (float)(volume / 100.0)
    xorps xmm5, xmm5
    cmp dword [rbx + CTX_MUTE], 0
    jne .gain_ready
    movsd xmm0, [rbx + CTX_VOLUME]
    divsd xmm0, [dbl_100_0]
    cvtsd2ss xmm5, xmm0
.gain_ready:
    movss xmm6, [flt_neg1_0]
    movss xmm7, [flt_pos1_0]

    mov rdi, [rsp+40]               ; dst float*
    mov r13d, [rbx + CTX_AUDIO_CHANNELS]
    mov r15d, [rbx + CTX_AUDIO_RING_R]
    mov r8d, [rbx + CTX_AUDIO_RING_CAP]
    mov r9, [rbx + CTX_AUDIO_RING_BUF]

    mov r10d, r14d                  ; frame count
.copy_frames:
    mov eax, r15d
    imul eax, r13d
    lea rsi, [r9 + rax*4]

    xor ecx, ecx
.copy_ch:
    movss xmm0, [rsi + rcx*4]
    mulss xmm0, xmm5                ; apply volume
    maxss xmm0, xmm6                ; clamp >= -1.0
    minss xmm0, xmm7                ; clamp <= +1.0
    movss [rdi + rcx*4], xmm0
    inc ecx
    cmp ecx, r13d
    jb .copy_ch

    lea rdi, [rdi + r13*4]
    inc r15d
    cmp r15d, r8d
    jb .no_rwrap
    xor r15d, r15d
.no_rwrap:
    dec r10d
    jnz .copy_frames

    mov [rbx + CTX_AUDIO_RING_R], r15d
    sub [rbx + CTX_AUDIO_RING_COUNT], r14d

    ; ReleaseBuffer(to_write, 0)
    mov rcx, [rbx + CTX_AUDIO_RENDER]
    mov edx, r14d
    xor r8d, r8d
    mov rax, [rcx]
    call qword [rax + VT_IAudioRenderClient_ReleaseBuffer]

    ; Start WASAPI if not already started
    cmp dword [rbx + CTX_WASAPI_STARTED], 0
    jne .update_clock
    mov rcx, r12
    mov rax, [rcx]
    call qword [rax + VT_IAudioClient_Start]
    mov dword [rbx + CTX_WASAPI_STARTED], 1

.update_clock:
    ; Compute exact speaker PTS:
    ; queued_out = rb_available + rb_latency + ring_count + wasapi_padding + r14d
    cmp dword [rbx + CTX_AUDIO_HAS_CLOCK], 0
    je .ret_written

    xor r15d, r15d
    mov rcx, [rbx + CTX_RB_STATE]
    test rcx, rcx
    jz .no_rb_q
    call rubberband_available
    test eax, eax
    js .no_av
    add r15d, eax
.no_av:
    mov rcx, [rbx + CTX_RB_STATE]
    call rubberband_get_latency
    add r15d, eax
.no_rb_q:
    add r15d, [rbx + CTX_AUDIO_RING_COUNT]
    add r15d, [rsp+32]              ; previous padding
    add r15d, r14d                  ; newly written frames

    cvtsi2sd xmm0, r15
    mov eax, [rbx + CTX_AUDIO_RATE]
    cvtsi2sd xmm1, rax
    divsd xmm0, xmm1                ; queued_wall_sec
    mulsd xmm0, [rbx + CTX_SPEED]   ; queued_media_sec

    movsd xmm2, [rbx + CTX_AUDIO_FED_PTS_SEC]
    subsd xmm2, xmm0
    addsd xmm2, [rbx + CTX_AUDIO_DELAY]
    xorpd xmm3, xmm3
    maxsd xmm2, xmm3
    movsd [rbx + CTX_AUDIO_PTS_SEC], xmm2

.ret_written:
    mov eax, r14d
    jmp .done

.headless_drain:
    ; No physical audio output device: keep ring bounded so decoder never stalls
    mov eax, [rbx + CTX_AUDIO_RING_COUNT]
    cmp eax, 8192
    jbe .done_zero
    sub eax, 4096
    add [rbx + CTX_AUDIO_RING_R], eax
    mov ecx, [rbx + CTX_AUDIO_RING_CAP]
    mov edx, [rbx + CTX_AUDIO_RING_R]
.mod_loop:
    cmp edx, ecx
    jb .mod_ok
    sub edx, ecx
    jmp .mod_loop
.mod_ok:
    mov [rbx + CTX_AUDIO_RING_R], edx
    sub [rbx + CTX_AUDIO_RING_COUNT], eax
.done_zero:
    xor eax, eax

.done:
    add rsp, 64
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; =============================================================================
; Direct Interleaved RubberBand v4.0 R3 Helper API (pp_rb_*)
; Lets PureBasic/C/FASM callers use RubberBand R3 directly on interleaved float32!
; =============================================================================

; pp_rb_create(ecx = sampleRate, edx = channels, r8d = options (0 -> RB_DEFAULT_OPTIONS)) -> rax (RBW_CTX*)
pp_rb_create:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 48
    ; 5 pushes + 48 -> aligned!

    mov r12d, ecx                   ; sampleRate
    mov r13d, edx                   ; channels
    mov esi, r8d                    ; options
    test esi, esi
    jnz .opt_ok
    mov esi, RB_DEFAULT_OPTIONS
.opt_ok:
    test r12d, r12d
    jz .fail
    cmp r13d, 1
    jb .fail
    cmp r13d, MAX_AUDIO_CHANNELS
    ja .fail

    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, SIZEOF_RBW_CTX
    call HeapAlloc
    test rax, rax
    jz .fail
    mov rbx, rax

    mov [rbx + RBW_RATE], r12d
    mov [rbx + RBW_CHANNELS], r13d
    mov [rbx + RBW_OPTIONS], esi
    movsd xmm0, [dbl_1_0]
    movsd [rbx + RBW_SPEED], xmm0
    movsd [rbx + RBW_PITCH_SCALE], xmm0

    ; Allocate planar buffers (16 * RB_CHUNK_FRAMES * 4)
    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, (16 * RB_CHUNK_FRAMES * 4)
    call HeapAlloc
    test rax, rax
    jz .fail_free
    mov [rbx + RBW_PLANAR_MEM], rax

    xor ecx, ecx
.p_in:
    mov [rbx + RBW_IN_PTRS + rcx*8], rax
    add rax, (RB_CHUNK_FRAMES * 4)
    inc ecx
    cmp ecx, 8
    jb .p_in
    xor ecx, ecx
.p_out:
    mov [rbx + RBW_OUT_PTRS + rcx*8], rax
    add rax, (RB_CHUNK_FRAMES * 4)
    inc ecx
    cmp ecx, 8
    jb .p_out

    ; rubberband_new(rate, channels, options, 1.0, 1.0)
    mov ecx, r12d
    mov edx, r13d
    mov r8d, esi
    movsd xmm3, [dbl_1_0]
    movsd xmm0, [dbl_1_0]
    movsd [rsp+32], xmm0
    call rubberband_new
    test rax, rax
    jz .fail_free_mem
    mov [rbx + RBW_STATE], rax

    mov rcx, rax
    mov edx, RB_CHUNK_FRAMES
    call rubberband_set_max_process_size

    mov rax, rbx
    add rsp, 48
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

.fail_free_mem:
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, [rbx + RBW_PLANAR_MEM]
    call HeapFree
.fail_free:
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, rbx
    call HeapFree
.fail:
    xor eax, eax
    add rsp, 48
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; pp_rb_destroy(rcx = RBW_CTX*)
pp_rb_destroy:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .done
    mov rcx, [rbx + RBW_STATE]
    test rcx, rcx
    jz .no_st
    call rubberband_delete
.no_st:
    mov r8, [rbx + RBW_PLANAR_MEM]
    test r8, r8
    jz .no_mem
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, [rbx + RBW_PLANAR_MEM]
    call HeapFree
.no_mem:
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, rbx
    call HeapFree
.done:
    add rsp, 32
    pop rbx
    ret

; pp_rb_reset(rcx = RBW_CTX*)
pp_rb_reset:
    sub rsp, 40
    test rcx, rcx
    jz .done
    mov rcx, [rcx + RBW_STATE]
    test rcx, rcx
    jz .done
    call rubberband_reset
.done:
    add rsp, 40
    ret

; pp_rb_set_speed(rcx = RBW_CTX*, xmm1 = double speed)
pp_rb_set_speed:
    sub rsp, 40
    test rcx, rcx
    jz .done
    maxsd xmm1, [dbl_0_05]
    minsd xmm1, [dbl_10_0]
    movsd [rcx + RBW_SPEED], xmm1
    movsd xmm0, [dbl_1_0]
    divsd xmm0, xmm1
    movsd xmm1, xmm0
    mov rcx, [rcx + RBW_STATE]
    call rubberband_set_time_ratio
.done:
    add rsp, 40
    ret

; pp_rb_set_pitch_scale(rcx = RBW_CTX*, xmm1 = double scale)
pp_rb_set_pitch_scale:
    sub rsp, 40
    test rcx, rcx
    jz .done
    maxsd xmm1, [dbl_0_01]
    minsd xmm1, [dbl_100_0]
    movsd [rcx + RBW_PITCH_SCALE], xmm1
    mov rcx, [rcx + RBW_STATE]
    call rubberband_set_pitch_scale
.done:
    add rsp, 40
    ret

; pp_rb_set_pitch_semitones(rcx = RBW_CTX*, xmm1 = double semitones)
pp_rb_set_pitch_semitones:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    test rbx, rbx
    jz .done
    ; scale = pow(2.0, semitones / 12.0)
    divsd xmm1, [dbl_12_0]
    movsd xmm0, [dbl_2_0]
    call pow
    movsd xmm1, xmm0
    mov rcx, rbx
    call pp_rb_set_pitch_scale
.done:
    add rsp, 32
    pop rbx
    ret

; pp_rb_set_formant_scale(rcx = RBW_CTX*, xmm1 = double scale)
pp_rb_set_formant_scale:
    sub rsp, 40
    test rcx, rcx
    jz .done
    mov rcx, [rcx + RBW_STATE]
    call rubberband_set_formant_scale
.done:
    add rsp, 40
    ret

; pp_rb_process_interleaved(rcx = RBW_CTX*, rdx = const float* in, r8d = frames, r9d = final)
pp_rb_process_interleaved:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 48
    mov rbx, rcx
    test rbx, rbx
    jz .done
    mov rsi, rdx                    ; src
    mov r14d, r8d                   ; remaining frames
    mov r15d, r9d                   ; final flag
    mov r13d, [rbx + RBW_CHANNELS]

    test r14d, r14d
    jnz .loop
    ; 0 frames with final=1 flush
    test r15d, r15d
    jz .done
    mov rcx, [rbx + RBW_STATE]
    lea rdx, [rbx + RBW_IN_PTRS]
    xor r8d, r8d
    mov r9d, 1
    call rubberband_process
    jmp .done

.loop:
    mov r12d, r14d
    cmp r12d, RB_CHUNK_FRAMES
    jbe .cnt_ok
    mov r12d, RB_CHUNK_FRAMES
.cnt_ok:
    xor edi, edi
.f_loop:
    xor ecx, ecx
.c_loop:
    mov r10, [rbx + RBW_IN_PTRS + rcx*8]
    mov eax, [rsi + rcx*4]
    mov [r10 + rdi*4], eax
    inc ecx
    cmp ecx, r13d
    jb .c_loop
    lea rsi, [rsi + r13*4]
    inc edi
    cmp edi, r12d
    jb .f_loop

    sub r14d, r12d
    xor r9d, r9d
    test r14d, r14d
    jnz .not_final
    mov r9d, r15d
.not_final:
    mov rcx, [rbx + RBW_STATE]
    lea rdx, [rbx + RBW_IN_PTRS]
    mov r8d, r12d
    call rubberband_process
    test r14d, r14d
    jnz .loop

.done:
    add rsp, 48
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; pp_rb_available(rcx = RBW_CTX*) -> eax
pp_rb_available:
    sub rsp, 40
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rcx, [rcx + RBW_STATE]
    call rubberband_available
.done:
    add rsp, 40
    ret

; pp_rb_retrieve_interleaved(rcx = RBW_CTX*, rdx = float* out, r8d = max_frames) -> eax (frames retrieved)
pp_rb_retrieve_interleaved:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 48
    xor eax, eax
    mov rbx, rcx
    test rbx, rbx
    jz .done
    mov rdi, rdx                    ; dst
    mov r14d, r8d                   ; remaining max_frames
    mov r13d, [rbx + RBW_CHANNELS]
    xor r15d, r15d                  ; total retrieved

.loop:
    test r14d, r14d
    jz .ret_total
    mov r12d, r14d
    cmp r12d, RB_CHUNK_FRAMES
    jbe .c_ok
    mov r12d, RB_CHUNK_FRAMES
.c_ok:
    mov rcx, [rbx + RBW_STATE]
    lea rdx, [rbx + RBW_OUT_PTRS]
    mov r8d, r12d
    call rubberband_retrieve
    test eax, eax
    jz .ret_total
    mov r12d, eax                   ; got

    xor esi, esi
.f_loop:
    xor ecx, ecx
.c_loop:
    mov r10, [rbx + RBW_OUT_PTRS + rcx*8]
    mov eax, [r10 + rsi*4]
    mov [rdi + rcx*4], eax
    inc ecx
    cmp ecx, r13d
    jb .c_loop
    lea rdi, [rdi + r13*4]
    inc esi
    cmp esi, r12d
    jb .f_loop

    add r15d, r12d
    sub r14d, r12d
    jmp .loop

.ret_total:
    mov eax, r15d
.done:
    add rsp, 48
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; pp_rb_get_latency(rcx = RBW_CTX*) -> eax
pp_rb_get_latency:
    sub rsp, 40
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rcx, [rcx + RBW_STATE]
    call rubberband_get_latency
.done:
    add rsp, 40
    ret

; pp_rb_get_engine_version(rcx = RBW_CTX*) -> eax (3 = R3 Finer, 2 = R2 Faster)
pp_rb_get_engine_version:
    sub rsp, 40
    xor eax, eax
    test rcx, rcx
    jz .done
    mov rcx, [rcx + RBW_STATE]
    call rubberband_get_engine_version
.done:
    add rsp, 40
    ret
