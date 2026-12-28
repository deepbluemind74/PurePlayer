# =============================================================================
# PurePlayer.dll Build Script (Windows x64)
# Assembles FASM 1.73.35 x64 core and statically links:
#   - FFmpeg 9.1 + libdav1d (AV1) + libbluray + spdif muxer + libavfilter + D3D11VA + NASM 3.02 SIMD
#   - libplacebo 7.360.1 (Vulkan dynamic + D3D11 + OpenGL + shaderc + spirv-cross + libdovi Dolby Vision)
#   - libass 0.17.4 (FreeType + HarfBuzz + FriBidi + DirectWrite + MKV Fonts)
#   - LittleCMS2 (lcms2) ICC 3D-LUT
#   - libarchive 3.8.7 (ZIP/RAR/7z/TAR) + libbluray 1.4.1 + libdvdnav 7.0.0 / libdvdread / libdvdcss
#   - WASAPI Shared (Rubber Band v4.0 R3 "Finer") + WASAPI Exclusive + HDMI IEC-61937 Bitstreaming
#   - Lua 5.5.1 Full mpv Scripting Engine (D:\Assembler\lua-5.5.1) + JSON-IPC + watch-later + input.conf + Auto-Profiles + OSC
#   - 100% Complete libmpv-2.dll API Parity (45/45 client.h + 8/8 render.h + 1/1 stream_cb.h = 54/54!)
# into ONE SINGLE zero-dependency PurePlayer.dll!
# =============================================================================
param(
    [switch]$DebugSymbols,
    [switch]$RebuildRubberband,
    [switch]$RebuildFFmpeg,
    [switch]$RebuildLua,
    [string]$OutDir    = '',
    [string]$FasmExe   = '',
    [string]$NasmDir   = '',
    [string]$LuaSrcDir = '',
    [string]$MsysRoot  = '',
    [string]$FfSrcDir  = '',
    [string]$RbSrcDir  = ''
)

$ErrorActionPreference = 'Stop'

function Convert-ToMsysPath([string]$WinPath) {
    $full = [System.IO.Path]::GetFullPath($WinPath)
    return ($full -replace '^([A-Za-z]):', { '/' + $_.Groups[1].Value.ToLower() }) -replace '\\', '/'
}

$Root      = Split-Path -Parent $MyInvocation.MyCommand.Path
$ParentDir = Split-Path -Parent $Root

# Auto-discover portable all-in-one workspace layout first (tools\ & deps\), then system/local defaults
if (-not $FasmExe) {
    $cands = @(
        (Join-Path $Root 'tools\fasm\FASM.EXE'),
        (Join-Path $Root 'tools\fasmw17335\FASM.EXE'),
        'D:\Assembler\fasmw17335\FASM.EXE'
    )
    $FasmExe = ($cands | Where-Object { Test-Path $_ } | Select-Object -First 1)
    if (-not $FasmExe) { $FasmExe = 'D:\Assembler\fasmw17335\FASM.EXE' }
}

if (-not $NasmDir) {
    $cands = @(
        (Join-Path $Root 'tools\nasm'),
        (Join-Path $Root 'tools\nasm-3.02'),
        'D:\Assembler\nasm-3.02'
    )
    $NasmDir = ($cands | Where-Object { Test-Path (Join-Path $_ 'nasm.exe') } | Select-Object -First 1)
    if (-not $NasmDir) { $NasmDir = 'D:\Assembler\nasm-3.02' }
}

if (-not $LuaSrcDir) {
    $cands = @(
        (Join-Path $Root 'deps\lua-5.5.1\src'),
        (Join-Path $Root 'lua-5.5.1\src'),
        'D:\Assembler\lua-5.5.1\src'
    )
    $LuaSrcDir = ($cands | Where-Object { Test-Path (Join-Path $_ 'lua.h') } | Select-Object -First 1)
    if (-not $LuaSrcDir) { $LuaSrcDir = 'D:\Assembler\lua-5.5.1\src' }
}

if (-not $MsysRoot) {
    $cands = @(
        (Join-Path $Root 'tools\msys64'),
        'C:\msys64'
    )
    $MsysRoot = ($cands | Where-Object { Test-Path (Join-Path $_ 'ucrt64\bin\g++.exe') } | Select-Object -First 1)
    if (-not $MsysRoot) { $MsysRoot = 'C:\msys64' }
}

$GxxDir  = Join-Path $MsysRoot 'ucrt64\bin'
$MsysInc = Join-Path $MsysRoot 'ucrt64\include'
$MsysLib = Join-Path $MsysRoot 'ucrt64\lib'
$MsysBash = Join-Path $MsysRoot 'usr\bin\bash.exe'

if (-not $FfSrcDir) {
    $cands = @(
        (Join-Path $Root 'deps\FFmpeg'),
        (Join-Path $Root 'FFmpeg'),
        (Join-Path $ParentDir 'FFmpeg')
    )
    $FfSrcDir = ($cands | Where-Object { Test-Path (Join-Path $_ 'configure') } | Select-Object -First 1)
    if (-not $FfSrcDir) { $FfSrcDir = Join-Path $Root 'FFmpeg' }
}

if (-not $RbSrcDir) {
    $cands = @(
        (Join-Path $Root 'deps\rubberband'),
        (Join-Path $Root 'rubberband'),
        (Join-Path $ParentDir 'rubberband')
    )
    $RbSrcDir = ($cands | Where-Object { Test-Path (Join-Path $_ 'single\RubberBandSingle.cpp') } | Select-Object -First 1)
    if (-not $RbSrcDir) { $RbSrcDir = Join-Path $Root 'rubberband' }
}

if (-not (Test-Path $FasmExe)) { throw "FASM not found at $FasmExe" }
if (-not (Test-Path (Join-Path $GxxDir 'g++.exe'))) { throw "MSYS2 UCRT64 g++ not found in $GxxDir" }
if (-not (Test-Path (Join-Path $LuaSrcDir 'lua.h'))) { throw "Lua 5.5.1 sources not found at $LuaSrcDir" }

$BuildDir = if ($OutDir) { $OutDir } else { Join-Path $Root 'build' }
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
$env:PATH = "$NasmDir;$GxxDir;$env:PATH"

$SrcDir     = Join-Path $Root 'src'
$RbSrc      = Join-Path $RbSrcDir 'single\RubberBandSingle.cpp'
$AsmObj     = Join-Path $BuildDir 'pureplayer_asm.obj'
$FfObj      = Join-Path $BuildDir 'ff_decoder.obj'
$SubObj     = Join-Path $BuildDir 'sub_osd.obj'
$IccObj     = Join-Path $BuildDir 'icc_lut.obj'
$PlaceboObj = Join-Path $BuildDir 'placebo_renderer.obj'
$AudioExObj = Join-Path $BuildDir 'audio_ex.obj'
$StreamObj  = Join-Path $BuildDir 'stream_sources.obj'
$PowerObj   = Join-Path $BuildDir 'power_features.obj'
$LuaEngObj  = Join-Path $BuildDir 'lua_engine.obj'
$JsEngObj   = Join-Path $BuildDir 'js_engine.obj'
$EncObj     = Join-Path $BuildDir 'encoder_o.obj'
$MpvObj     = Join-Path $BuildDir 'mpv_full.obj'
$RbObj      = Join-Path $BuildDir 'rubberband_r3.obj'
$LuaLib     = Join-Path $BuildDir 'liblua55.a'
$OutDll     = Join-Path $BuildDir 'PurePlayer.dll'
$DefFile    = Join-Path $SrcDir 'PurePlayer.def'

$LocalFfInst  = Join-Path $BuildDir 'ffmpeg_install'
$ParentFfInst = Join-Path $ParentDir 'build\ffmpeg_install'
if (-not $RebuildFFmpeg -and (Test-Path (Join-Path $LocalFfInst 'lib\libavfilter.a'))) {
    $FfInstDir = $LocalFfInst
} elseif (-not $RebuildFFmpeg -and (Test-Path (Join-Path $ParentFfInst 'lib\libavfilter.a'))) {
    $FfInstDir = $ParentFfInst
} else {
    $FfInstDir = $LocalFfInst
}
$FfIncDir = Join-Path $FfInstDir 'include'
$FfLibDir = Join-Path $FfInstDir 'lib'

if ($RebuildFFmpeg -or -not (Test-Path (Join-Path $FfLibDir 'libavfilter.a'))) {
    if (-not (Test-Path (Join-Path $FfSrcDir 'configure'))) { throw "FFmpeg sources not found at $FfSrcDir" }
    Write-Host '[0/6] Building static FFmpeg 9.1 (libdav1d + libbluray + spdif + libavfilter + Multi-HWDEC + Encoders + NASM 3.02)...'
    $ffBuildMsys = Convert-ToMsysPath $BuildDir
    $ffSrcMsys   = Convert-ToMsysPath $FfSrcDir
    $nasmMsys    = Convert-ToMsysPath $NasmDir
    $msysUcrtBin = Convert-ToMsysPath $GxxDir
    $msysUsrBin  = Convert-ToMsysPath (Join-Path $MsysRoot 'usr\bin')
    $msysPkgCfg  = Convert-ToMsysPath (Join-Path $MsysLib 'pkgconfig')
    $ffCmd = "export PATH=${nasmMsys}:${msysUcrtBin}:${msysUsrBin}:`$PATH; export PKG_CONFIG_PATH=${msysPkgCfg}; export MSYSTEM=UCRT64; mkdir -p $ffBuildMsys/ffmpeg_build $ffBuildMsys/ffmpeg_install && cd $ffBuildMsys/ffmpeg_build && $ffSrcMsys/configure --prefix=$ffBuildMsys/ffmpeg_install --arch=x86_64 --target-os=mingw32 --enable-static --disable-shared --disable-programs --disable-doc --disable-debug --disable-avdevice --enable-avfilter --disable-encoders --enable-encoder=mpeg4,mjpeg,png,ffv1,rawvideo,h264_nvenc,hevc_nvenc,aac,flac,pcm_s16le,pcm_f32le,opus,alac,srt,ass,subrip --disable-muxers --enable-muxer=spdif,mp4,matroska,webm,mov,avi,wav,flac,adts,mpegts,ogg,image2,rawvideo,null --disable-indevs --disable-outdevs --disable-autodetect --enable-w32threads --enable-zlib --enable-bzlib --enable-schannel --enable-d3d11va --enable-dxva2 --enable-ffnvcodec --enable-nvdec --enable-cuvid --enable-vulkan --enable-network --enable-libdav1d --enable-libbluray --extra-cflags='-O2 -DNDEBUG' && make -j`$(nproc) && make install"
    $ffCmd | & $MsysBash -s
    if ($LASTEXITCODE -ne 0) { throw 'FFmpeg static build failed!' }
}

if ($RebuildLua -or -not (Test-Path $LuaLib)) {
    Write-Host '[1/6] Compiling static Lua 5.5.1 library (D:\Assembler\lua-5.5.1)...'
    $luaObjDir = Join-Path $BuildDir 'lua_obj'
    New-Item -ItemType Directory -Force -Path $luaObjDir | Out-Null
    $luaObjs = @()
    foreach ($f in (Get-ChildItem $LuaSrcDir -Filter '*.c' | Where-Object { $_.Name -notin @('lua.c','luac.c') })) {
        $o = Join-Path $luaObjDir ($f.BaseName + '.o')
        & gcc -O2 -DNDEBUG -c $f.FullName -I $LuaSrcDir -o $o
        if ($LASTEXITCODE -ne 0) { throw "Lua compile failed: $($f.Name)" }
        $luaObjs += $o
    }
    if (Test-Path $LuaLib) { Remove-Item $LuaLib }
    & ar rcs $LuaLib @luaObjs
    if ($LASTEXITCODE -ne 0) { throw 'Lua archive failed!' }
} else {
    Write-Host '[1/6] Using cached liblua55.a'
}

Write-Host '[2/6] Assembling FASM x64 engine (src\pureplayer.asm)...'
& $FasmExe (Join-Path $SrcDir 'pureplayer.asm') $AsmObj
if ($LASTEXITCODE -ne 0) { throw 'FASM assembly failed!' }

Write-Host '[3/6] Compiling libplacebo, audio_ex, stream_sources, power_features, libass, lcms2, Lua 5.5.1, FFmpeg, and 54/54 libmpv...'
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'sub_osd.c')          -I $SrcDir -I $MsysInc -o $SubObj
if ($LASTEXITCODE -ne 0) { throw 'sub_osd.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'icc_lut.c')          -I $SrcDir -I $MsysInc -o $IccObj
if ($LASTEXITCODE -ne 0) { throw 'icc_lut.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'placebo_renderer.c') -I $SrcDir -I $FfIncDir -I $MsysInc -o $PlaceboObj
if ($LASTEXITCODE -ne 0) { throw 'placebo_renderer.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'audio_ex.c')         -I $SrcDir -I $FfIncDir -I $MsysInc -o $AudioExObj
if ($LASTEXITCODE -ne 0) { throw 'audio_ex.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'stream_sources.c')   -I $SrcDir -I $FfIncDir -I $MsysInc -o $StreamObj
if ($LASTEXITCODE -ne 0) { throw 'stream_sources.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'power_features.c')   -I $SrcDir -I $MsysInc -o $PowerObj
if ($LASTEXITCODE -ne 0) { throw 'power_features.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'lua_engine.c')       -I $SrcDir -I $LuaSrcDir -o $LuaEngObj
if ($LASTEXITCODE -ne 0) { throw 'lua_engine.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'js_engine.c')        -I $SrcDir -I $MsysInc -o $JsEngObj
if ($LASTEXITCODE -ne 0) { throw 'js_engine.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'encoder_o.c')        -I $SrcDir -I $FfIncDir -I $MsysInc -o $EncObj
if ($LASTEXITCODE -ne 0) { throw 'encoder_o.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'ff_decoder.c')       -I $SrcDir -I $FfIncDir -I $MsysInc -o $FfObj
if ($LASTEXITCODE -ne 0) { throw 'ff_decoder.c compilation failed!' }
& gcc -O2 -DNDEBUG -c (Join-Path $SrcDir 'mpv_full.c')         -I $SrcDir -I $FfIncDir -I $MsysInc -o $MpvObj
if ($LASTEXITCODE -ne 0) { throw 'mpv_full.c compilation failed!' }

if ($RebuildRubberband -or -not (Test-Path $RbObj)) {
    Write-Host '[4/6] Compiling Rubber Band v4.0 R3 (Finer) static object...'
    & g++ -O3 -DNDEBUG -DRUBBERBAND_STATIC -std=c++17 -c $RbSrc -I $RbSrcDir -o $RbObj
    if ($LASTEXITCODE -ne 0) { throw 'RubberBandSingle.cpp compilation failed!' }
} else {
    Write-Host '[4/6] Using cached rubberband_r3.obj'
}

$CleanLibDir = Join-Path $BuildDir 'clean_libs'
New-Item -ItemType Directory -Force -Path $CleanLibDir | Out-Null
foreach ($libName in @('libplacebo.a','libdvdnav.a','libdvdread.a','libdvdcss.a','libbluray.a','libdav1d.a')) {
    $srcLib = Join-Path $MsysLib $libName
    $dstLib = Join-Path $CleanLibDir $libName
    if ((Test-Path $srcLib) -and -not (Test-Path $dstLib)) {
        & objcopy --remove-section=.drectve $srcLib $dstLib
        if ($LASTEXITCODE -ne 0) { throw "objcopy strip .drectve failed: $libName" }
    }
}

Write-Host '[5/6] Linking ONE single standalone PurePlayer.dll (FASM + FFmpeg/dav1d + libplacebo/dovi + libass + bluray/dvdnav/archive + RubberBand R3 + Lua 5.5.1 + MuJS 1.3.9)...'
$LinkFlags = @(
    '-shared',
    '-o', $OutDll,
    $AsmObj,
    $FfObj,
    $SubObj,
    $IccObj,
    $PlaceboObj,
    $AudioExObj,
    $StreamObj,
    $PowerObj,
    $LuaEngObj,
    $JsEngObj,
    $EncObj,
    $MpvObj,
    $RbObj,
    $DefFile,
    "-L$CleanLibDir",
    "-L$FfLibDir",
    "-L$BuildDir",
    '-static-libgcc',
    '-static-libstdc++',
    '-Wl,--exclude-libs,ALL',
    '-Wl,-Bstatic',
    '-Wl,--start-group',
    '-lavfilter', '-lavformat', '-lavcodec', '-lswscale', '-lswresample', '-lavutil',
    '-ldav1d',
    '-lplacebo',
    '-lshaderc_combined', '-lshaderc', '-lglslang', '-lglslang-default-resource-limits',
    '-lSPIRV', '-lSPIRV-Tools-opt', '-lSPIRV-Tools',
    '-lspirv-cross-c', '-lspirv-cross-hlsl', '-lspirv-cross-glsl', '-lspirv-cross-msl',
    '-lspirv-cross-cpp', '-lspirv-cross-reflect', '-lspirv-cross-util', '-lspirv-cross-core',
    '-ldovi',
    '-lass', '-lfribidi', '-lunibreak', '-lfontconfig', '-lfreetype', '-lharfbuzz',
    '-lgraphite2', '-lpng16', '-lbrotlidec', '-lbrotlicommon', '-lexpat',
    '-lglib-2.0', '-lintl', '-liconv', '-lpcre2-8',
    '-llcms2', '-llcms2_fast_float',
    '-lbluray', '-lxml2',
    '-ldvdnav', '-ldvdread', '-ldvdcss',
    '-larchive', '-llzma', '-lzstd', '-llz4', '-lb2', '-lcrypto', '-lssl',
    '-llua55',
    '-lmujs',
    '-lz', '-lbz2',
    '-lstdc++', '-lwinpthread',
    '-Wl,--end-group',
    '-Wl,-Bdynamic',
    '-lkernel32', '-luser32', '-lgdi32', '-lole32', '-lwinmm', '-lshell32',
    '-ld3d11', '-ldxgi', '-lopengl32', '-ldwrite', '-lusp10', '-lrpcrt4',
    '-lws2_32', '-lsecur32', '-lbcrypt', '-lcrypt32', '-lncrypt', '-lshlwapi',
    '-loleaut32', '-luuid', '-lversion', '-luserenv', '-ldbghelp', '-lntdll'
)
if (-not $DebugSymbols) {
    $LinkFlags += '-s'
} else {
    $LinkFlags += '-g'
}

& g++ @LinkFlags
if ($LASTEXITCODE -ne 0) { throw 'DLL linking failed!' }

$DllInfo = Get-Item $OutDll
Write-Host ""
Write-Host "[6/6] SUCCESS: $($DllInfo.FullName) ($([Math]::Round($DllInfo.Length / 1MB, 2)) MB)"

Write-Host '=== Imported DLLs (must ONLY be standard Windows OS DLLs) ==='
$Imports = & objdump -p $OutDll | Select-String 'DLL Name:'
$Imports | ForEach-Object { Write-Host $_.Line.Trim() }

$Bad = $Imports | Where-Object { $_.Line -match 'libstdc|libgcc|winpthread|rubberband|avcodec|avformat|avfilter|avutil|swscale|swresample|zlib|libz|bz2|lua|mujs|dav1d|ass|freetype|harfbuzz|fribidi|fontconfig|lcms|glib|pcre|expat|png|brotli|graphite|iconv|intl|unibreak|placebo|shaderc|spirv|glslang|vulkan|dovi|bluray|dvd|archive|lzma|zstd|lz4|xml2|crypto|ssl|cuda|cuvid|nvenc|nvcuvid|mpr' }
if ($Bad) {
    throw "ERROR: External non-OS DLL dependency detected: $Bad"
}
Write-Host 'Verified: ZERO external non-Windows DLL dependencies!'
