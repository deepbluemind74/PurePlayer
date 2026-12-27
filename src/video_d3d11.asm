; =============================================================================
; PurePlayer.dll - Direct3D 11 Video Renderer & Screenshot Module (FASM x64)
; Hardware-accelerated BGRA32 rendering with aspect-ratio letterboxing,
; bilinear filtering, live Video EQ (brightness/contrast/saturation/gamma/flip),
; WARP software fallback, and 32-bit BMP screenshot export.
; =============================================================================

; -----------------------------------------------------------------------------
; video_shutdown(rcx = PLAYER_CTX*)
; Releases all D3D11 / DXGI COM interfaces.
; -----------------------------------------------------------------------------
video_shutdown:
    push rbx
    sub rsp, 32
    mov rbx, rcx

    COM_RELEASE [rbx + CTX_D3D_LUT_SRV]
    COM_RELEASE [rbx + CTX_D3D_LUT_TEX]
    COM_RELEASE [rbx + CTX_D3D_SRV]
    COM_RELEASE [rbx + CTX_D3D_TEX]
    COM_RELEASE [rbx + CTX_D3D_CB]
    COM_RELEASE [rbx + CTX_D3D_SAMPLER]
    COM_RELEASE [rbx + CTX_D3D_PS]
    COM_RELEASE [rbx + CTX_D3D_VS]
    COM_RELEASE [rbx + CTX_D3D_RTV]
    COM_RELEASE [rbx + CTX_D3D_SWAPCHAIN]
    COM_RELEASE [rbx + CTX_D3D_CTX]
    COM_RELEASE [rbx + CTX_D3D_DEVICE]

    mov dword [rbx + CTX_TEX_W], 0
    mov dword [rbx + CTX_TEX_H], 0

    add rsp, 32
    pop rbx
    ret

; -----------------------------------------------------------------------------
; video_create_rtv_clean(rcx = PLAYER_CTX*) -> eax (0=OK, <0=err)
; Creates ID3D11RenderTargetView from swapchain backbuffer 0.
; -----------------------------------------------------------------------------
video_create_rtv_clean:
    push rbx
    push rsi
    sub rsp, 56
    ; 2 pushes + 56 -> (16 + 56 + 8) = 80 (16-byte aligned!)
    ; [rsp+32] = ID3D11Texture2D* backbuf
    mov rbx, rcx
    mov qword [rsp+32], 0

    mov rcx, [rbx + CTX_D3D_SWAPCHAIN]
    test rcx, rcx
    jz .fail
    xor edx, edx
    lea r8, [IID_ID3D11Texture2D_val]
    lea r9, [rsp+32]
    mov rax, [rcx]
    call qword [rax + VT_IDXGISwapChain_GetBuffer]
    test eax, eax
    js .fail

    mov rcx, [rbx + CTX_D3D_DEVICE]
    mov rdx, [rsp+32]
    xor r8d, r8d
    lea r9, [rbx + CTX_D3D_RTV]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreateRenderTargetView]
    mov esi, eax
    COM_RELEASE [rsp+32]
    test esi, esi
    js .fail

    xor eax, eax
    add rsp, 56
    pop rsi
    pop rbx
    ret
.fail:
    mov eax, MPV_ERROR_VO_INIT_FAILED
    add rsp, 56
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; video_init_d3d(rcx = PLAYER_CTX*) -> eax (0=OK, <0=err)
; Initializes D3D11 device, swapchain, RTV, VS/PS shaders, sampler, constant buffer.
; -----------------------------------------------------------------------------
video_init_d3d:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 240
    ; 5 pushes + 240 -> (40 + 240 + 8) = 288 (16-byte aligned!)
    ; Stack layout:
    ; [rsp+0..95]    = call args (up to 12 args for D3D11CreateDeviceAndSwapChain!)
    ; [rsp+96..111]  = RECT (16 bytes)
    ; [rsp+112..183] = DXGI_SWAP_CHAIN_DESC (72 bytes)
    ; [rsp+184..235] = D3D11_SAMPLER_DESC (52 bytes) / D3D11_BUFFER_DESC (24 bytes)

    mov rbx, rcx
    cmp qword [rbx + CTX_HWND], 0
    je .ok_headless

    cmp qword [rbx + CTX_D3D_DEVICE], 0
    jne .ok_headless

    ; GetClientRect(hwnd, &rc)
    mov rcx, [rbx + CTX_HWND]
    lea rdx, [rsp+96]
    call GetClientRect
    mov eax, [rsp+104]              ; right
    sub eax, [rsp+96]               ; - left
    cmp eax, 1
    jge .w_ok
    mov eax, 640
.w_ok:
    mov [rbx + CTX_WIN_W], eax

    mov eax, [rsp+108]              ; bottom
    sub eax, [rsp+100]              ; - top
    cmp eax, 1
    jge .h_ok
    mov eax, 360
.h_ok:
    mov [rbx + CTX_WIN_H], eax

    ; Zero DXGI_SWAP_CHAIN_DESC (72 bytes at rsp+112)
    lea rdi, [rsp+112]
    xor eax, eax
    mov ecx, 9
    rep stosq

    mov eax, [rbx + CTX_WIN_W]
    mov [rsp+112 + 0], eax                              ; BufferDesc.Width
    mov eax, [rbx + CTX_WIN_H]
    mov [rsp+112 + 4], eax                              ; BufferDesc.Height
    mov dword [rsp+112 + 16], DXGI_FORMAT_B8G8R8A8_UNORM ; BufferDesc.Format
    mov dword [rsp+112 + 28], 1                         ; SampleDesc.Count = 1
    mov dword [rsp+112 + 36], DXGI_USAGE_RENDER_TARGET_OUTPUT
    mov dword [rsp+112 + 40], 2                         ; BufferCount = 2
    mov rax, [rbx + CTX_HWND]
    mov [rsp+112 + 48], rax                             ; OutputWindow
    mov dword [rsp+112 + 56], 1                         ; Windowed = TRUE
    mov dword [rsp+112 + 60], DXGI_SWAP_EFFECT_DISCARD  ; SwapEffect = DISCARD

    ; Try D3D_DRIVER_TYPE_HARDWARE first, fallback to WARP
    mov r12d, D3D_DRIVER_TYPE_HARDWARE
.try_d3d:
    xor ecx, ecx                                        ; pAdapter = NULL
    mov edx, r12d                                       ; DriverType
    xor r8d, r8d                                        ; Software = NULL
    xor r9d, r9d                                        ; Flags = 0
    mov qword [rsp+32], 0                               ; pFeatureLevels = NULL
    mov dword [rsp+40], 0                               ; FeatureLevels = 0
    mov dword [rsp+48], D3D11_SDK_VERSION               ; SDKVersion = 7
    lea rax, [rsp+112]
    mov [rsp+56], rax                                   ; pSwapChainDesc
    lea rax, [rbx + CTX_D3D_SWAPCHAIN]
    mov [rsp+64], rax                                   ; ppSwapChain
    lea rax, [rbx + CTX_D3D_DEVICE]
    mov [rsp+72], rax                                   ; ppDevice
    mov qword [rsp+80], 0                               ; pFeatureLevel = NULL
    lea rax, [rbx + CTX_D3D_CTX]
    mov [rsp+88], rax                                   ; ppImmediateContext
    call D3D11CreateDeviceAndSwapChain
    test eax, eax
    jns .d3d_ok

    cmp r12d, D3D_DRIVER_TYPE_WARP
    je .fail
    mov r12d, D3D_DRIVER_TYPE_WARP
    jmp .try_d3d

.d3d_ok:
    ; Create RenderTargetView
    mov rcx, rbx
    call video_create_rtv_clean
    test eax, eax
    js .fail

    ; Create Vertex Shader from embedded DXBC
    mov rcx, [rbx + CTX_D3D_DEVICE]
    lea rdx, [vs_dxbc]
    mov r8d, VS_DXBC_SIZE
    xor r9d, r9d
    lea rax, [rbx + CTX_D3D_VS]
    mov [rsp+32], rax
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreateVertexShader]
    test eax, eax
    js .fail

    ; Create Pixel Shader from embedded DXBC
    mov rcx, [rbx + CTX_D3D_DEVICE]
    lea rdx, [ps_dxbc]
    mov r8d, PS_DXBC_SIZE
    xor r9d, r9d
    lea rax, [rbx + CTX_D3D_PS]
    mov [rsp+32], rax
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreatePixelShader]
    test eax, eax
    js .fail

    ; Create Bilinear SamplerState (D3D11_SAMPLER_DESC = 52 bytes at rsp+184)
    lea rdi, [rsp+184]
    xor eax, eax
    mov ecx, 13
    rep stosd
    mov dword [rsp+184 + 0], D3D11_FILTER_MIN_MAG_MIP_LINEAR
    mov dword [rsp+184 + 4], D3D11_TEXTURE_ADDRESS_CLAMP    ; AddressU
    mov dword [rsp+184 + 8], D3D11_TEXTURE_ADDRESS_CLAMP    ; AddressV
    mov dword [rsp+184 + 12], D3D11_TEXTURE_ADDRESS_CLAMP   ; AddressW
    mov dword [rsp+184 + 24], D3D11_COMPARISON_NEVER        ; ComparisonFunc
    mov eax, [flt_max_lod]
    mov [rsp+184 + 48], eax                                 ; MaxLOD = FLT_MAX

    mov rcx, [rbx + CTX_D3D_DEVICE]
    lea rdx, [rsp+184]
    lea r8, [rbx + CTX_D3D_SAMPLER]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreateSamplerState]
    test eax, eax
    js .fail

    ; Create Constant Buffer (D3D11_BUFFER_DESC = 24 bytes at rsp+184, ByteWidth = 64 for Next-Gen GPU Shader)
    mov dword [rsp+184 + 0], 64                             ; ByteWidth = 64
    mov dword [rsp+184 + 4], D3D11_USAGE_DYNAMIC            ; Usage = DYNAMIC
    mov dword [rsp+184 + 8], D3D11_BIND_CONSTANT_BUFFER     ; BindFlags
    mov dword [rsp+184 + 12], D3D11_CPU_ACCESS_WRITE        ; CPUAccessFlags
    mov dword [rsp+184 + 16], 0                             ; MiscFlags
    mov dword [rsp+184 + 20], 0                             ; StructureByteStride

    mov rcx, [rbx + CTX_D3D_DEVICE]
    lea rdx, [rsp+184]
    xor r8d, r8d                                            ; pInitialData = NULL
    lea r9, [rbx + CTX_D3D_CB]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreateBuffer]
    test eax, eax
    js .fail

.ok_headless:
    xor eax, eax
    add rsp, 240
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

.fail:
    mov rcx, rbx
    call video_shutdown
    mov eax, MPV_ERROR_VO_INIT_FAILED
    add rsp, 240
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; video_ensure_texture(rcx = PLAYER_CTX*, edx = width, r8d = height) -> eax
; Creates or recreates dynamic BGRA32 texture + SRV matching video dimensions.
; -----------------------------------------------------------------------------
video_ensure_texture:
    push rbx
    push rsi
    push rdi
    sub rsp, 96
    ; 3 pushes + 96 -> (24 + 96 + 8) = 128 (16-byte aligned!)
    ; [rsp+48..91] = D3D11_TEXTURE2D_DESC (44 bytes)

    mov rbx, rcx
    mov esi, edx
    mov edi, r8d

    cmp qword [rbx + CTX_D3D_DEVICE], 0
    je .fail
    cmp qword [rbx + CTX_D3D_TEX], 0
    je .recreate
    cmp [rbx + CTX_TEX_W], esi
    jne .recreate
    cmp [rbx + CTX_TEX_H], edi
    jne .recreate
    xor eax, eax
    jmp .done

.recreate:
    COM_RELEASE [rbx + CTX_D3D_LUT_SRV]
    COM_RELEASE [rbx + CTX_D3D_LUT_TEX]
    COM_RELEASE [rbx + CTX_D3D_SRV]
    COM_RELEASE [rbx + CTX_D3D_TEX]

    mov dword [rsp+48 + 0], esi                             ; Width
    mov dword [rsp+48 + 4], edi                             ; Height
    mov dword [rsp+48 + 8], 1                               ; MipLevels
    mov dword [rsp+48 + 12], 1                              ; ArraySize
    mov dword [rsp+48 + 16], DXGI_FORMAT_B8G8R8A8_UNORM     ; Format
    mov dword [rsp+48 + 20], 1                              ; SampleDesc.Count
    mov dword [rsp+48 + 24], 0                              ; SampleDesc.Quality
    mov dword [rsp+48 + 28], D3D11_USAGE_DYNAMIC            ; Usage
    mov dword [rsp+48 + 32], D3D11_BIND_SHADER_RESOURCE     ; BindFlags
    mov dword [rsp+48 + 36], D3D11_CPU_ACCESS_WRITE         ; CPUAccessFlags
    mov dword [rsp+48 + 40], 0                              ; MiscFlags

    mov rcx, [rbx + CTX_D3D_DEVICE]
    lea rdx, [rsp+48]
    xor r8d, r8d
    lea r9, [rbx + CTX_D3D_TEX]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreateTexture2D]
    test eax, eax
    js .fail

    mov rcx, [rbx + CTX_D3D_DEVICE]
    mov rdx, [rbx + CTX_D3D_TEX]
    xor r8d, r8d                                            ; pDesc = NULL (default SRV)
    lea r9, [rbx + CTX_D3D_SRV]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11Device_CreateShaderResourceView]
    test eax, eax
    js .fail

    mov [rbx + CTX_TEX_W], esi
    mov [rbx + CTX_TEX_H], edi
    xor eax, eax
    jmp .done

.fail:
    mov eax, -1
.done:
    add rsp, 96
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; video_handle_resize(rcx = PLAYER_CTX*)
; Resizes DXGI swapchain buffers and recreates RTV when CTX_RESIZE_PENDING != 0.
; -----------------------------------------------------------------------------
video_handle_resize:
    push rbx
    sub rsp, 48
    mov rbx, rcx

    cmp dword [rbx + CTX_RESIZE_PENDING], 0
    je .done
    mov dword [rbx + CTX_RESIZE_PENDING], 0

    cmp qword [rbx + CTX_D3D_SWAPCHAIN], 0
    je .done

    ; Unbind RTV
    mov rcx, [rbx + CTX_D3D_CTX]
    xor edx, edx
    xor r8d, r8d
    xor r9d, r9d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_OMSetRenderTargets]

    COM_RELEASE [rbx + CTX_D3D_RTV]

    ; ResizeBuffers(0, win_w, win_h, DXGI_FORMAT_B8G8R8A8_UNORM, 0)
    mov rcx, [rbx + CTX_D3D_SWAPCHAIN]
    xor edx, edx
    mov r8d, [rbx + CTX_WIN_W]
    mov r9d, [rbx + CTX_WIN_H]
    mov dword [rsp+32], DXGI_FORMAT_B8G8R8A8_UNORM
    mov dword [rsp+40], 0
    mov rax, [rcx]
    call qword [rax + VT_IDXGISwapChain_ResizeBuffers]
    test eax, eax
    js .done

    mov rcx, rbx
    call video_create_rtv_clean
    mov dword [rbx + CTX_VIDEO_REPAINT], 1

.done:
    add rsp, 48
    pop rbx
    ret

; -----------------------------------------------------------------------------
; video_render_last_frame(rcx = PLAYER_CTX*)
; Uploads CTX_LAST_FRAME_BUF to D3D11 texture, updates EQ constant buffer,
; computes aspect-ratio viewport, renders fullscreen triangle, and presents!
; -----------------------------------------------------------------------------
video_render_last_frame:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 112
    ; 7 pushes + 112 -> (56 + 112 + 8) = 176 (16-byte aligned!)
    ; [rsp+48..63] = D3D11_MAPPED_SUBRESOURCE (16 bytes: +48 pData, +56 RowPitch, +60 DepthPitch)
    ; [rsp+64..87] = D3D11_VIEWPORT (24 bytes: 6 floats: TopLeftX, TopLeftY, W, H, MinD, MaxD)

    mov rbx, rcx
    cmp qword [rbx + CTX_HWND], 0
    je .done
    cmp dword [rbx + CTX_HAS_LAST_FRAME], 0
    je .done

    ; Try libplacebo (Vulkan/D3D11 + Zero-Copy D3D11VA + GLSL Shaders + Dolby Vision + ICC) first!
    mov rcx, rbx
    mov rdx, [rbx + CTX_LAST_FRAME_BUF]
    mov r8d, [rbx + CTX_VIDEO_W]
    mov r9d, [rbx + CTX_VIDEO_H]
    call ext_placebo_present
    test eax, eax
    jz .done

    ; Fallback: Lazy-init FASM D3D11 shader pipeline if libplacebo swapchain wasn't used
    cmp qword [rbx + CTX_D3D_DEVICE], 0
    jne .has_dev
    mov rcx, rbx
    call video_init_d3d
    test eax, eax
    js .done
.has_dev:

    ; Handle pending resize
    mov rcx, rbx
    call video_handle_resize

    cmp qword [rbx + CTX_D3D_RTV], 0
    je .done

    mov r12d, [rbx + CTX_VIDEO_W]
    mov r13d, [rbx + CTX_VIDEO_H]
    mov rcx, rbx
    mov edx, r12d
    mov r8d, r13d
    call video_ensure_texture
    test eax, eax
    js .done

    mov r14, [rbx + CTX_D3D_CTX]

    ; 1. Map & upload BGRA32 pixels into dynamic texture
    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_TEX]
    xor r8d, r8d                                ; Subresource = 0
    mov r9d, D3D11_MAP_WRITE_DISCARD
    mov dword [rsp+32], 0                       ; MapFlags = 0
    lea rax, [rsp+48]
    mov [rsp+40], rax                           ; pMappedResource
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_Map]
    test eax, eax
    js .done

    mov rsi, [rbx + CTX_LAST_FRAME_BUF]
    mov rdi, [rsp+48]                           ; dst pData
    mov r15d, [rbx + CTX_LAST_FRAME_STRIDE]     ; src stride (W * 4)
    mov r10d, [rsp+56]                          ; dst RowPitch
    mov r11d, r13d                              ; height rows
.copy_tex_rows:
    push rsi
    push rdi
    mov ecx, r15d
    shr ecx, 3
    rep movsq
    mov ecx, r15d
    and ecx, 7
    rep movsb
    pop rdi
    pop rsi
    add rsi, r15
    add rdi, r10
    dec r11d
    jnz .copy_tex_rows

    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_TEX]
    xor r8d, r8d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_Unmap]

    ; 1b. Upload pending ICC 3D-LUT to D3D11 Texture3D (slot t1) if queued
    cmp dword [rbx + CTX_ICC_UPLOAD_PENDING], 0
    je .no_icc_up
    mov dword [rbx + CTX_ICC_UPLOAD_PENDING], 0
    mov r9, [rbx + CTX_ICC_LUT_CPU]
    test r9, r9
    jz .no_icc_up
    mov rcx, [rbx + CTX_D3D_DEVICE]
    lea rdx, [rbx + CTX_D3D_LUT_TEX]
    lea r8, [rbx + CTX_D3D_LUT_SRV]
    call icc_upload_d3d11_lut
    test eax, eax
    js .no_icc_up
    mov eax, [flt_pos1_0]
    mov [rbx + CTX_GPU_USE_ICC], eax
.no_icc_up:

    ; 2. Map & upload 64-byte Next-Gen GPU Shader Constant Buffer (EQ + HDR + Rotate + Bicubic + Deband + Dither + ICC)
    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_CB]
    xor r8d, r8d
    mov r9d, D3D11_MAP_WRITE_DISCARD
    mov dword [rsp+32], 0
    lea rax, [rsp+48]
    mov [rsp+40], rax
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_Map]
    test eax, eax
    js .skip_cb

    mov rdi, [rsp+48]
    lea rsi, [rbx + CTX_EQ_BRIGHTNESS]
    mov ecx, 4
    rep movsq
    ; Next 32 bytes at [rdi+0..31]: hdr_peak, scale_mode, deband, dither, tex_w, tex_h, use_icc, pad0
    mov eax, [flt_pos1_0]
    mov dword [rdi + 0], eax                    ; hdr_peak = 1.0f
    mov eax, [rbx + CTX_GPU_SCALE_MODE]
    mov dword [rdi + 4], eax                    ; scale_mode (0=bilinear, 1=Catmull-Rom bicubic)
    mov eax, [rbx + CTX_GPU_DEBAND]
    mov dword [rdi + 8], eax                    ; deband
    mov eax, [rbx + CTX_GPU_DITHER]
    mov dword [rdi + 12], eax                   ; dither
    cvtsi2ss xmm0, r12d
    movss dword [rdi + 16], xmm0                ; tex_w
    cvtsi2ss xmm0, r13d
    movss dword [rdi + 20], xmm0                ; tex_h
    mov eax, [rbx + CTX_GPU_USE_ICC]
    mov dword [rdi + 24], eax                   ; use_icc
    mov dword [rdi + 28], 0                     ; pad0

    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_CB]
    xor r8d, r8d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_Unmap]
.skip_cb:

    ; 3. Clear backbuffer to black (for letterboxing/pillarboxing)
    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_RTV]
    lea r8, [clear_black_rgba]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_ClearRenderTargetView]

    ; 4. Compute aspect-ratio-preserving D3D11_VIEWPORT at [rsp+64..87]
    mov eax, [rbx + CTX_WIN_W]
    cvtsi2ss xmm0, eax                          ; win_w
    mov eax, [rbx + CTX_WIN_H]
    cvtsi2ss xmm1, eax                          ; win_h

    cmp dword [rbx + CTX_KEEP_ASPECT], 0
    je .vp_stretch

    cvtsi2ss xmm2, r12d                         ; vid_w
    cvtsi2ss xmm3, r13d                         ; vid_h
    movss xmm4, xmm0
    divss xmm4, xmm1                            ; win_aspect = win_w / win_h
    movss xmm5, xmm2
    divss xmm5, xmm3                            ; vid_aspect = vid_w / vid_h

    ucomiss xmm4, xmm5
    ja .pillarbox

    ; Letterbox: full width, scaled height = win_w / vid_aspect
    movss xmm2, xmm0                            ; vp_w = win_w
    movss xmm3, xmm0
    divss xmm3, xmm5                            ; vp_h = win_w / vid_aspect
    xorps xmm4, xmm4                            ; vp_x = 0
    movss xmm5, xmm1
    subss xmm5, xmm3
    mulss xmm5, [flt_0_5]                       ; vp_y = (win_h - vp_h) * 0.5
    jmp .vp_store

.pillarbox:
    ; Pillarbox: full height, scaled width = win_h * vid_aspect
    movss xmm3, xmm1                            ; vp_h = win_h
    movss xmm2, xmm1
    mulss xmm2, xmm5                            ; vp_w = win_h * vid_aspect
    movss xmm4, xmm0
    subss xmm4, xmm2
    mulss xmm4, [flt_0_5]                       ; vp_x = (win_w - vp_w) * 0.5
    xorps xmm5, xmm5                            ; vp_y = 0
    jmp .vp_store

.vp_stretch:
    xorps xmm4, xmm4                            ; vp_x = 0
    xorps xmm5, xmm5                            ; vp_y = 0
    movss xmm2, xmm0                            ; vp_w = win_w
    movss xmm3, xmm1                            ; vp_h = win_h

.vp_store:
    movss [rsp+64 + 0], xmm4                    ; TopLeftX
    movss [rsp+64 + 4], xmm5                    ; TopLeftY
    movss [rsp+64 + 8], xmm2                    ; Width
    movss [rsp+64 + 12], xmm3                   ; Height
    xor eax, eax
    mov [rsp+64 + 16], eax                      ; MinDepth = 0.0
    mov eax, [flt_pos1_0]
    mov [rsp+64 + 20], eax                      ; MaxDepth = 1.0

    ; 5. Bind pipeline & draw fullscreen triangle
    mov rcx, r14
    mov edx, 1
    lea r8, [rbx + CTX_D3D_RTV]
    xor r9d, r9d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_OMSetRenderTargets]

    mov rcx, r14
    mov edx, 1
    lea r8, [rsp+64]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_RSSetViewports]

    mov rcx, r14
    xor edx, edx
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_IASetInputLayout]

    mov rcx, r14
    mov edx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_IASetPrimitiveTopology]

    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_VS]
    xor r8d, r8d
    xor r9d, r9d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_VSSetShader]

    mov rcx, r14
    mov rdx, [rbx + CTX_D3D_PS]
    xor r8d, r8d
    xor r9d, r9d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_PSSetShader]

    mov rcx, r14
    xor edx, edx
    mov r8d, 1
    lea r9, [rbx + CTX_D3D_SRV]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_PSSetShaderResources]

    ; Bind optional ICC 3D-LUT SRV to register t1
    cmp qword [rbx + CTX_D3D_LUT_SRV], 0
    je .no_lut_bind
    mov rcx, r14
    mov edx, 1
    mov r8d, 1
    lea r9, [rbx + CTX_D3D_LUT_SRV]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_PSSetShaderResources]
.no_lut_bind:

    mov rcx, r14
    xor edx, edx
    mov r8d, 1
    lea r9, [rbx + CTX_D3D_SAMPLER]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_PSSetSamplers]

    mov rcx, r14
    xor edx, edx
    mov r8d, 1
    lea r9, [rbx + CTX_D3D_CB]
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_PSSetConstantBuffers]

    ; Draw(3, 0)
    mov rcx, r14
    mov edx, 3
    xor r8d, r8d
    mov rax, [rcx]
    call qword [rax + VT_ID3D11DeviceContext_Draw]

    ; Present(0, 0) - immediate present so playback clock controls exact cadence
    mov rcx, [rbx + CTX_D3D_SWAPCHAIN]
    xor edx, edx
    xor r8d, r8d
    mov rax, [rcx]
    call qword [rax + VT_IDXGISwapChain_Present]

.done:
    add rsp, 112
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

; -----------------------------------------------------------------------------
; video_save_bmp(rcx = PLAYER_CTX*, rdx = const char* utf8_path) -> eax (0=OK, <0=err)
; Writes latest decoded BGRA32 video frame to a 32-bit Windows BMP file.
; -----------------------------------------------------------------------------
video_save_bmp:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    sub rsp, 1280
    ; 5 pushes + 1280 -> aligned!
    ; [rsp+64..117]   = 54-byte BMP header (14 BITMAPFILEHEADER + 40 BITMAPINFOHEADER)
    ; [rsp+120..124]  = DWORD written
    ; [rsp+128..1151] = wchar_t path_w[512]

    mov rbx, rcx
    mov r12, rdx
    cmp dword [rbx + CTX_HAS_LAST_FRAME], 0
    je .fail
    test r12, r12
    jz .fail

    ; Convert UTF-8 path -> UTF-16LE
    mov ecx, CP_UTF8
    xor edx, edx
    mov r8, r12
    mov r9d, -1
    lea rax, [rsp+128]
    mov [rsp+32], rax
    mov dword [rsp+40], 512
    call MultiByteToWideChar
    test eax, eax
    jz .fail

    ; CreateFileW(path_w, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)
    lea rcx, [rsp+128]
    mov edx, GENERIC_WRITE
    xor r8d, r8d
    xor r9d, r9d
    mov dword [rsp+32], CREATE_ALWAYS
    mov dword [rsp+40], FILE_ATTRIBUTE_NORMAL
    mov qword [rsp+48], 0
    call CreateFileW
    cmp rax, INVALID_HANDLE_VALUE
    je .fail
    mov r13, rax                                ; hFile

    ; Build 54-byte BMP header at [rsp+64]
    lea rdi, [rsp+64]
    xor eax, eax
    mov ecx, 54
    rep stosb

    mov esi, [rbx + CTX_VIDEO_W]
    mov edi, [rbx + CTX_VIDEO_H]
    mov eax, esi
    imul eax, edi
    shl eax, 2                                  ; pixel_bytes = W * H * 4
    mov r12d, eax

    ; BITMAPFILEHEADER (14 bytes at rsp+64)
    mov word [rsp+64 + 0], 0x4D42               ; 'BM'
    lea ecx, [r12d + 54]
    mov dword [rsp+64 + 2], ecx                 ; bfSize
    mov dword [rsp+64 + 10], 54                 ; bfOffBits

    ; BITMAPINFOHEADER (40 bytes at rsp+78)
    mov dword [rsp+78 + 0], 40                  ; biSize
    mov dword [rsp+78 + 4], esi                 ; biWidth
    mov eax, edi
    neg eax
    mov dword [rsp+78 + 8], eax                 ; biHeight = -H (top-down BGRA!)
    mov word [rsp+78 + 12], 1                   ; biPlanes = 1
    mov word [rsp+78 + 14], 32                  ; biBitCount = 32
    mov dword [rsp+78 + 16], 0                  ; biCompression = BI_RGB
    mov dword [rsp+78 + 20], r12d               ; biSizeImage

    ; Write 54-byte header
    mov rcx, r13
    lea rdx, [rsp+64]
    mov r8d, 54
    lea r9, [rsp+120]
    mov qword [rsp+32], 0
    call WriteFile

    ; Write pixel data
    mov rcx, r13
    mov rdx, [rbx + CTX_LAST_FRAME_BUF]
    mov r8d, r12d
    lea r9, [rsp+120]
    mov qword [rsp+32], 0
    call WriteFile

    mov rcx, r13
    call CloseHandle

    xor eax, eax
    add rsp, 1280
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

.fail:
    mov eax, MPV_ERROR_GENERIC
    add rsp, 1280
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret
