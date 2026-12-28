# Detailed Build Guide – Compiling `PurePlayer.dll` (Windows x64)

> **Language:** **English** | [Deutsch](de/BUILD.md)

This guide walks through every step required to compile **`PurePlayer.dll`** from source into **one single standalone 64-bit Windows DLL** (~59.8 MB, **0 external non-Windows DLL dependencies**, **exact 210/210 clean PE exports**).

> **Fastest Option — Interactive All-in-One Setup & Build Wizard (`setup-and-build.ps1`):**
> Don't want to download tools manually? Run our interactive bilingual wizard (`English` / `Deutsch`). It audits what is already installed, asks for confirmation (`[Y/n]`) before downloading any missing tool or source tree into ONE unified folder (`tools\` + `deps\`), and compiles `PurePlayer.dll` on confirmation:
> ```powershell
> # Interactive wizard (English):
> powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang en
>
> # Into a brand-new self-contained folder:
> powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang en -WorkspaceDir D:\PurePlayer-AllInOne
>
> # Read-only dependency check (no downloads or changes):
> powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang en -CheckOnly
> ```

---

## 1. System Requirements

- **OS**: Windows 10 or Windows 11 (64-bit / x64)
- **PowerShell**: Windows PowerShell 5.1+ (built into Windows)
- **Disk Space**: ~4 GB free (for MSYS2 UCRT64, FFmpeg build objects, and static libraries)
- **RAM**: 8 GB+ recommended (FFmpeg parallel compilation uses all CPU cores)

---

## 2. Install Required Toolchains

### 2.1 MSYS2 (UCRT64 Environment)
1. Download and install **MSYS2** from https://www.msys2.org/ into the default path `C:\msys64`.
2. Open the **MSYS2 UCRT64** terminal (`C:\msys64\ucrt64.exe`) and update the package database:
   ```bash
   pacman -Syu
   ```
3. Install GCC, Make, pkg-config, and all required static libraries in one command:
   ```bash
   pacman -S --needed \
     mingw-w64-ucrt-x86_64-gcc \
     mingw-w64-ucrt-x86_64-make \
     mingw-w64-ucrt-x86_64-pkgconf \
     mingw-w64-ucrt-x86_64-dav1d \
     mingw-w64-ucrt-x86_64-libplacebo \
     mingw-w64-ucrt-x86_64-shaderc \
     mingw-w64-ucrt-x86_64-spirv-cross \
     mingw-w64-ucrt-x86_64-spirv-tools \
     mingw-w64-ucrt-x86_64-glslang \
     mingw-w64-ucrt-x86_64-libdovi \
     mingw-w64-ucrt-x86_64-libass \
     mingw-w64-ucrt-x86_64-lcms2 \
     mingw-w64-ucrt-x86_64-libbluray \
     mingw-w64-ucrt-x86_64-libdvdnav \
     mingw-w64-ucrt-x86_64-libdvdread \
     mingw-w64-ucrt-x86_64-libdvdcss \
     mingw-w64-ucrt-x86_64-libarchive \
     mingw-w64-ucrt-x86_64-mujs \
     mingw-w64-ucrt-x86_64-ffnvcodec-headers \
     mingw-w64-ucrt-x86_64-vulkan-headers
   ```
   > **Note**: `ffnvcodec-headers` and `vulkan-headers` are header-only packages. `PurePlayer.dll` loads `vulkan-1.dll` and NVIDIA `nvcuda.dll`/`nvcuvid.dll` dynamically at runtime so there are **zero** static vendor DLL dependencies.

### 2.2 flat assembler (FASM 1.73.35)
1. Download **FASM for Windows** (`fasmw17335.zip`) from https://flatassembler.net/.
2. Extract it to:
   ```text
   D:\Assembler\fasmw17335\FASM.EXE
   ```

### 2.3 NASM 3.02 (for FFmpeg AVX2/AVX-512 SIMD)
1. Download **NASM 3.02 (win64)** from https://www.nasm.us/.
2. Extract it so `nasm.exe` is located at:
   ```text
   D:\Assembler\nasm-3.02\nasm.exe
   ```

---

## 3. Obtain Upstream Source Trees

The PurePlayer Git repository intentionally excludes large third-party source trees. Place them in the following locations (or adjust the paths at the top of `build.ps1`):

### 3.1 Clone PurePlayer
```powershell
git clone https://github.com/deepbluemind74/PurePlayer.git D:\Assembler\PurePlayer
```

### 3.2 FFmpeg 9.1 Source Tree
Clone or extract FFmpeg into `D:\Assembler\PurePlayer\FFmpeg` (must contain `FFmpeg\configure`):
```powershell
git clone --depth 1 https://git.ffmpeg.org/ffmpeg.git D:\Assembler\PurePlayer\FFmpeg
```

### 3.3 Rubber Band Library v4.0 Source Tree
Clone or extract Rubber Band v4.0 into `D:\Assembler\PurePlayer\rubberband` (must contain `rubberband\single\RubberBandSingle.cpp`):
```powershell
git clone --depth 1 https://github.com/breakfastquay/rubberband.git D:\Assembler\PurePlayer\rubberband
```

### 3.4 Lua 5.5.1 Source Tree
Download Lua 5.5.1 from https://www.lua.org/download.html and extract it so `lua.h` is at:
```text
D:\Assembler\lua-5.5.1\src\lua.h
```

### Expected Directory Layout
```text
D:\Assembler\
├── fasmw17335\FASM.EXE
├── nasm-3.02\nasm.exe
├── lua-5.5.1\src\lua.h
└── PurePlayer\
    ├── build.ps1
    ├── src\
    ├── include\
    ├── docs\
    ├── FFmpeg\configure
    └── rubberband\single\RubberBandSingle.cpp
```
> **Custom Paths**: If you installed FASM, NASM, Lua, or MSYS2 in different folders, simply edit lines 28–32 of `build.ps1` (`$FasmExe`, `$NasmDir`, `$LuaSrcDir`, `$GxxDir`, `$MsysInc`).

---

## 4. Compile `PurePlayer.dll`

Open PowerShell in `D:\Assembler\PurePlayer`:

### Standard Release Build
```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```
Output: `D:\Assembler\PurePlayer\build\PurePlayer.dll` (~59.8 MB).

### Build Script Parameters

| Parameter | Description |
| :--- | :--- |
| *(none)* | Fast incremental build using cached `ffmpeg_install`, `liblua55.a`, and `rubberband_r3.obj` (~15–20 seconds). |
| `-OutDir <path>` | Writes all intermediate objects and `PurePlayer.dll` into `<path>` instead of `build\`. |
| `-RebuildFFmpeg` | Forces a full reconfigure and static rebuild of FFmpeg 9.1 (~3–4 minutes). |
| `-RebuildRubberband` | Recompiles `RubberBandSingle.cpp` (`-O3 -std=c++17`). |
| `-RebuildLua` | Recompiles `liblua55.a` from `D:\Assembler\lua-5.5.1\src`. |
| `-DebugSymbols` | Keeps DWARF debug symbols (`-g`, skips `-s` strip) for debugging in **x64dbg** or **gdb**. |

### Example: Clean Full Rebuild into a Custom Directory
```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -OutDir D:\Out\PurePlayer -RebuildFFmpeg -RebuildRubberband -RebuildLua
```

---

## 5. What `build.ps1` Does Internally (6-Stage Pipeline)

1. **`[0/6]` Static FFmpeg 9.1 Build** (cached in `build\ffmpeg_install`):
   - Configures FFmpeg with `--enable-static --disable-shared`, NASM 3.02 AVX2/AVX-512 SIMD, `libdav1d` (AV1), `libbluray`, `libavfilter`, `schannel` (native Windows TLS), `spdif` muxer, built-in encoders/muxers for `--o=...`, and all 4 HWDEC backends (`d3d11va`, `dxva2`, `ffnvcodec`/`nvdec`/`cuvid`, `vulkan`).
2. **`[1/6]` Static Lua 5.5.1 Archive** (`build\liblua55.a`):
   - Compiles all Lua 5.5.1 C sources (excluding `lua.c`/`luac.c`) and archives them with `ar rcs`.
3. **`[2/6]` FASM 1.73.35 x64 Assembly** (`build\pureplayer_asm.obj`):
   - Assembles `src\pureplayer.asm` (`format MS64 COFF`) including `equates.inc`, `shaders.inc`, `ff_decoder.asm`, `audio_wasapi.asm`, `video_d3d11.asm`, and `player_core.asm`.
4. **`[3/6]` C Subsystem Compilation**:
   - Compiles all 11 C modules (`sub_osd.c`, `icc_lut.c`, `placebo_renderer.c`, `audio_ex.c`, `stream_sources.c`, `power_features.c`, `lua_engine.c`, `js_engine.c`, `encoder_o.c`, `ff_decoder.c`, `mpv_full.c`) with `gcc -O2 -DNDEBUG`.
5. **`[4/6]` Rubber Band v4.0 R3 ("Finer")**:
   - Compiles `rubberband\single\RubberBandSingle.cpp` with `g++ -O3 -DNDEBUG -DRUBBERBAND_STATIC -std=c++17`.
6. **`[5/6]` Export Hygiene & Zero-Dependency Static Linking**:
   - Strips `.drectve` sections from static MSYS2 archives (`libplacebo.a`, `libdvdnav.a`, `libdvdread.a`, `libdvdcss.a`, `libbluray.a`, `libdav1d.a`) into `build\clean_libs\` using `objcopy --remove-section=.drectve`.
   - Links with `-static-libgcc -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,-Bstatic -Wl,--start-group ... -Wl,--end-group -Wl,-Bdynamic <Windows OS libs>`.
   - Automatically audits `objdump -p PurePlayer.dll` and **fails the build** if any external non-Windows DLL dependency is detected.

---

## 6. Verifying the Compiled DLL

After building, you can verify imports and exact export count manually:

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"

# 1. Verify ONLY standard Windows OS DLLs are imported:
objdump -p build\PurePlayer.dll | Select-String 'DLL Name:'

# 2. Verify exact 210/210 exports (0 stray symbols):
(objdump -p build\PurePlayer.dll | Select-String '^\s+\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-fA-F]+\s+(\S+)' |
  ForEach-Object { $_.Matches[0].Groups[1].Value } | Where-Object { $_ -ne 'Export' }).Count
```
Expected output: **`210`**.

---

## 7. Troubleshooting

- **`FASM not found` / `MSYS2 UCRT64 g++ not found`**: Check paths at the top of `build.ps1`. Make sure you installed the **UCRT64** packages (`mingw-w64-ucrt-x86_64-*`), not `mingw64`.
- **FFmpeg configure fails with `libdav1d not found` or `libbluray not found`**: Re-run the `pacman -S --needed ...` command in Section 2.1 inside the **MSYS2 UCRT64** shell.
- **Linker error `cannot find -lmujs`**: Install `mingw-w64-ucrt-x86_64-mujs` via `pacman`.
- **Debugging in x64dbg**: Build with `-DebugSymbols`, load your host executable in `x64dbg`, and set breakpoints on `PurePlayer.dll` exports (`pp_create`, `mpv_create`, etc.).
