; =============================================================================
; PurePlayer.dll - FASM x64 Wrapper for Static FFmpeg 9.1 Decoder
; Calls statically linked ff_open / ff_close / ff_seek / ff_read_video_bgra /
; ff_read_audio_f32 / ff_select_video_track / ff_select_audio_track.
; Zero-copy double-buffered BGRA32 video frame management!
; =============================================================================

; FFMediaInfo struct offsets (48 bytes)
FFI_HAS_VIDEO       equ 0
FFI_HAS_AUDIO       equ 4
FFI_VIDEO_W         equ 8
FFI_VIDEO_H         equ 12
FFI_AUDIO_RATE      equ 16
FFI_AUDIO_CHANNELS  equ 20
FFI_VTRACK_COUNT    equ 24
FFI_ATRACK_COUNT    equ 28
FFI_VIDEO_FPS       equ 32
FFI_DURATION_SEC    equ 40

; -----------------------------------------------------------------------------
; dec_ensure_video_bufs(rcx = PLAYER_CTX*) -> eax (0=OK, <0=err)
; Allocates CTX_LAST_FRAME_BUF and CTX_PENDING_VBUF for W * H * 4 bytes.
; -----------------------------------------------------------------------------
dec_ensure_video_bufs:
    push rbx
    push rsi
    sub rsp, 40
    mov rbx, rcx

    mov eax, [rbx + CTX_VIDEO_W]
    mov ecx, [rbx + CTX_VIDEO_H]
    test eax, eax
    jz .ok
    test ecx, ecx
    jz .ok

    shl eax, 2
    mov [rbx + CTX_LAST_FRAME_STRIDE], eax
    imul eax, ecx
    mov esi, eax                        ; needed bytes

    cmp esi, [rbx + CTX_LAST_FRAME_CAP]
    jbe .ok

    ; Free old buffers if present
    mov r8, [rbx + CTX_LAST_FRAME_BUF]
    test r8, r8
    jz .no_free1
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, [rbx + CTX_LAST_FRAME_BUF]
    call HeapFree
    mov qword [rbx + CTX_LAST_FRAME_BUF], 0
.no_free1:

    mov r8, [rbx + CTX_PENDING_VSAMPLE]
    test r8, r8
    jz .no_free2
    call GetProcessHeap
    mov rcx, rax
    xor edx, edx
    mov r8, [rbx + CTX_PENDING_VSAMPLE]
    call HeapFree
    mov qword [rbx + CTX_PENDING_VSAMPLE], 0
.no_free2:
    mov dword [rbx + CTX_LAST_FRAME_CAP], 0

    ; Alloc buffer 1 (CTX_LAST_FRAME_BUF)
    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, esi
    call HeapAlloc
    test rax, rax
    jz .fail
    mov [rbx + CTX_LAST_FRAME_BUF], rax

    ; Alloc buffer 2 (CTX_PENDING_VSAMPLE = pending BGRA buffer!)
    call GetProcessHeap
    mov rcx, rax
    mov edx, HEAP_ZERO_MEMORY
    mov r8d, esi
    call HeapAlloc
    test rax, rax
    jz .fail
    mov [rbx + CTX_PENDING_VSAMPLE], rax

    mov [rbx + CTX_LAST_FRAME_CAP], esi
.ok:
    xor eax, eax
    add rsp, 40
    pop rsi
    pop rbx
    ret
.fail:
    mov eax, MPV_ERROR_NOMEM
    add rsp, 40
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; mf_close_media(rcx = PLAYER_CTX*)
; Closes static FFmpeg decoder and resets media metadata.
; -----------------------------------------------------------------------------
mf_close_media:
    push rbx
    sub rsp, 32
    mov rbx, rcx

    mov rcx, [rbx + CTX_MF_READER]
    test rcx, rcx
    jz .no_ff
    mov qword [rbx + CTX_MF_READER], 0
    call ff_close
.no_ff:

    mov dword [rbx + CTX_HAS_VIDEO], 0
    mov dword [rbx + CTX_HAS_AUDIO], 0
    mov dword [rbx + CTX_VIDEO_W], 0
    mov dword [rbx + CTX_VIDEO_H], 0
    mov dword [rbx + CTX_VIDEO_STRIDE], 0
    mov dword [rbx + CTX_AUDIO_RATE], 0
    mov dword [rbx + CTX_AUDIO_CHANNELS], 0
    mov dword [rbx + CTX_AUDIO_EOF], 0
    mov dword [rbx + CTX_VIDEO_EOF], 0
    mov dword [rbx + CTX_AUDIO_TRACK_COUNT], 0
    mov dword [rbx + CTX_VIDEO_TRACK_COUNT], 0
    mov dword [rbx + CTX_CUR_AUDIO_TRACK], -1
    mov dword [rbx + CTX_CUR_VIDEO_TRACK], -1
    mov dword [rbx + CTX_HAS_LAST_FRAME], 0
    mov dword [rbx + CTX_HAS_PENDING_VFRAME], 0
    xor eax, eax
    mov qword [rbx + CTX_DURATION_SEC], rax
    mov qword [rbx + CTX_POSITION_SEC], rax
    mov qword [rbx + CTX_VIDEO_PTS_SEC], rax
    mov qword [rbx + CTX_AUDIO_PTS_SEC], rax
    mov qword [rbx + CTX_AUDIO_FED_PTS_SEC], rax
    mov dword [rbx + CTX_AUDIO_HAS_CLOCK], 0

    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; mf_open_media(rcx = PLAYER_CTX*, rdx = const char* utf8_path) -> eax
; Opens ANY media format/stream via static FFmpeg 9.1 decoder!
; -----------------------------------------------------------------------------
mf_open_media:
    push rbx
    push rsi
    push rdi
    sub rsp, 96
    ; 3 pushes + 96 -> (24 + 96 + 8) = 128 (16-byte aligned!)
    ; [rsp+32..79] = FFMediaInfo (48 bytes)

    mov rbx, rcx
    mov rsi, rdx

    mov rcx, rbx
    call mf_close_media

    test rsi, rsi
    jz .err_param
    cmp byte [rsi], 0
    je .err_param

    ; Copy UTF-8 path
    lea rdi, [rbx + CTX_PATH_UTF8]
    mov rcx, rsi
    mov r8d, 1023
.cp_u8:
    mov al, [rcx]
    mov [rdi], al
    inc rcx
    inc rdi
    test al, al
    jz .u8_ok
    dec r8d
    jnz .cp_u8
    mov byte [rdi], 0
.u8_ok:

    ; Zero FFMediaInfo
    lea rdi, [rsp+32]
    xor eax, eax
    mov ecx, 6
    rep stosq

    ; ff_open(utf8_path, &info)
    lea rcx, [rbx + CTX_PATH_UTF8]
    lea rdx, [rsp+32]
    call ff_open
    test rax, rax
    jz .err_load
    mov [rbx + CTX_MF_READER], rax

    ; Populate PLAYER_CTX from FFMediaInfo
    mov eax, [rsp+32 + FFI_HAS_VIDEO]
    mov [rbx + CTX_HAS_VIDEO], eax
    mov eax, [rsp+32 + FFI_HAS_AUDIO]
    mov [rbx + CTX_HAS_AUDIO], eax
    mov eax, [rsp+32 + FFI_VIDEO_W]
    mov [rbx + CTX_VIDEO_W], eax
    shl eax, 2
    mov [rbx + CTX_VIDEO_STRIDE], eax
    mov eax, [rsp+32 + FFI_VIDEO_H]
    mov [rbx + CTX_VIDEO_H], eax
    mov eax, [rsp+32 + FFI_AUDIO_RATE]
    mov [rbx + CTX_AUDIO_RATE], eax
    mov eax, [rsp+32 + FFI_AUDIO_CHANNELS]
    mov [rbx + CTX_AUDIO_CHANNELS], eax
    mov eax, [rsp+32 + FFI_VTRACK_COUNT]
    mov [rbx + CTX_VIDEO_TRACK_COUNT], eax
    mov eax, [rsp+32 + FFI_ATRACK_COUNT]
    mov [rbx + CTX_AUDIO_TRACK_COUNT], eax
    movsd xmm0, [rsp+32 + FFI_VIDEO_FPS]
    movsd [rbx + CTX_VIDEO_FPS], xmm0
    movsd xmm0, [rsp+32 + FFI_DURATION_SEC]
    movsd [rbx + CTX_DURATION_SEC], xmm0

    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .no_v
    mov dword [rbx + CTX_CUR_VIDEO_TRACK], 0
    mov rcx, rbx
    call dec_ensure_video_bufs
    test eax, eax
    js .err_load
.no_v:
    cmp dword [rbx + CTX_HAS_AUDIO], 0
    je .no_a
    mov dword [rbx + CTX_CUR_AUDIO_TRACK], 0
.no_a:

    mov dword [rbx + CTX_LAST_ERROR], 0
    xor eax, eax
    add rsp, 96
    pop rdi
    pop rsi
    pop rbx
    ret

.err_param:
    mov eax, MPV_ERROR_INVALID_PARAMETER
    mov [rbx + CTX_LAST_ERROR], eax
    jmp .ret_err
.err_load:
    mov eax, MPV_ERROR_LOADING_FAILED
    mov [rbx + CTX_LAST_ERROR], eax
.ret_err:
    add rsp, 96
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; mf_seek_media(rcx = PLAYER_CTX*, xmm1 = double target_sec) -> eax
; Seeks FFmpeg demuxer & flushes codecs.
; -----------------------------------------------------------------------------
mf_seek_media:
    push rbx
    sub rsp, 48
    mov rbx, rcx
    mov rax, [rbx + CTX_MF_READER]
    test rax, rax
    jz .fail

    xorpd xmm0, xmm0
    maxsd xmm1, xmm0
    movsd xmm2, [rbx + CTX_DURATION_SEC]
    ucomisd xmm2, xmm0
    jbe .no_hi
    minsd xmm1, xmm2
.no_hi:
    movsd [rsp+32], xmm1

    mov rcx, rax
    call ff_seek
    test eax, eax
    js .fail

    mov dword [rbx + CTX_HAS_PENDING_VFRAME], 0
    mov dword [rbx + CTX_AUDIO_EOF], 0
    mov dword [rbx + CTX_VIDEO_EOF], 0
    movsd xmm1, [rsp+32]
    movsd [rbx + CTX_POSITION_SEC], xmm1
    movsd [rbx + CTX_VIDEO_PTS_SEC], xmm1
    movsd [rbx + CTX_AUDIO_PTS_SEC], xmm1
    movsd [rbx + CTX_AUDIO_FED_PTS_SEC], xmm1
    mov dword [rbx + CTX_AUDIO_HAS_CLOCK], 0

    xor eax, eax
    add rsp, 48
    pop rbx
    ret
.fail:
    mov eax, MPV_ERROR_GENERIC
    add rsp, 48
    pop rbx
    ret

; -----------------------------------------------------------------------------
; dec_read_next_video_to_pending(rcx = PLAYER_CTX*) -> eax (1=got, 0=EOF, <0=err)
; Decodes next video frame directly into CTX_PENDING_VSAMPLE (BGRA32 buffer).
; -----------------------------------------------------------------------------
dec_read_next_video_to_pending:
    push rbx
    sub rsp, 32
    mov rbx, rcx
    cmp dword [rbx + CTX_HAS_VIDEO], 0
    je .eof
    cmp dword [rbx + CTX_VIDEO_EOF], 0
    jne .eof

    mov rcx, [rbx + CTX_MF_READER]
    mov rdx, [rbx + CTX_PENDING_VSAMPLE]
    mov r8d, [rbx + CTX_LAST_FRAME_STRIDE]
    lea r9, [rbx + CTX_PENDING_VPTS]
    call ff_read_video_bgra
    cmp eax, 1
    je .got
    test eax, eax
    jz .hit_eof
    add rsp, 32
    pop rbx
    ret
.got:
    mov dword [rbx + CTX_HAS_PENDING_VFRAME], 1
    mov eax, 1
    add rsp, 32
    pop rbx
    ret
.hit_eof:
    mov dword [rbx + CTX_VIDEO_EOF], 1
.eof:
    xor eax, eax
    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; dec_commit_pending_video(rcx = PLAYER_CTX*)
; Zero-copy pointer swap: CTX_PENDING_VSAMPLE <-> CTX_LAST_FRAME_BUF!
; -----------------------------------------------------------------------------
dec_commit_pending_video:
    mov rax, [rcx + CTX_LAST_FRAME_BUF]
    mov rdx, [rcx + CTX_PENDING_VSAMPLE]
    mov [rcx + CTX_LAST_FRAME_BUF], rdx
    mov [rcx + CTX_PENDING_VSAMPLE], rax
    mov dword [rcx + CTX_HAS_LAST_FRAME], 1
    mov dword [rcx + CTX_HAS_PENDING_VFRAME], 0
    movsd xmm0, [rcx + CTX_PENDING_VPTS]
    movsd [rcx + CTX_VIDEO_PTS_SEC], xmm0
    ret
