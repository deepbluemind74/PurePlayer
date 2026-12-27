# Third-Party Licenses & Notices

`PurePlayer.dll` is a single standalone Windows x64 DLL that statically links open-source multimedia, GPU rendering, subtitle, audio DSP, archive, optical disc, and scripting libraries. Because the combined statically linked binary includes components under **GPL-2.0-or-later**, **GPL-3.0-or-later** (`lcms2_fast_float`), and **Apache-2.0** (`shaderc`, `SPIRV-Tools`, `SPIRV-Cross`, `OpenSSL`), the combined binary `PurePlayer.dll` is distributed under the **GNU General Public License v3.0 or later (`GPL-3.0-or-later`)** — see [LICENSE](LICENSE).

---

## Statically Linked Runtime Libraries

| Component | Version | License (SPDX) | Project URL |
| :--- | :--- | :--- | :--- |
| **FFmpeg** (`libavformat`, `libavcodec`, `libavfilter`, `libavutil`, `libswscale`, `libswresample`) | 9.1 (LGPL build) | `LGPL-2.1-or-later` | https://ffmpeg.org/ |
| **Rubber Band Library** (v4.0 R3 "Finer" Engine) | 4.0 | `GPL-2.0-or-later` | https://breakfastquay.com/rubberband/ |
| **libplacebo** | 7.360.1 | `LGPL-2.1-or-later` | https://code.videolan.org/videolan/libplacebo |
| **shaderc** | 2026.2 | `Apache-2.0` | https://github.com/google/shaderc |
| **SPIRV-Cross** | 1.4.350.0 | `Apache-2.0` | https://github.com/KhronosGroup/SPIRV-Cross |
| **SPIRV-Tools** | 1.4.350.0 | `Apache-2.0` | https://www.khronos.org/vulkan/ |
| **glslang** | 16.2.0 | `BSD-3-Clause` | https://github.com/KhronosGroup/glslang |
| **libdovi** (Dolby Vision RPU Parser) | 3.3.2 | `MIT` | https://github.com/quietvoid/dovi_tool |
| **dav1d** (AV1 Decoder) | 1.5.3 | `BSD-2-Clause` | https://code.videolan.org/videolan/dav1d |
| **libass** | 0.17.4 | `ISC` | https://github.com/libass/libass |
| **FreeType** | 2.14.3 | `GPL-2.0-or-later OR FTL` | https://www.freetype.org/ |
| **HarfBuzz** | 14.2.0 | `MIT` | https://harfbuzz.github.io/ |
| **FriBidi** | 1.0.16 | `LGPL-2.1-or-later` | https://github.com/fribidi/fribidi |
| **libunibreak** | 7.0 | `Zlib` | https://github.com/adah1972/libunibreak |
| **Fontconfig** | 2.18.0 | MIT-like (Fontconfig License) | https://wiki.freedesktop.org/www/Software/fontconfig/ |
| **Graphite2** | 1.3.14 | `LGPL-2.1-or-later` | https://github.com/silnrsi/graphite |
| **libpng** | 1.6.58 | `libpng-2.0` | http://www.libpng.org/pub/png/libpng.html |
| **Brotli** | 1.2.0 | `MIT` | https://github.com/google/brotli |
| **Expat** | 2.8.1 | `MIT` | https://libexpat.github.io/ |
| **GLib** | 2.88.1 | `LGPL-2.1-or-later` | https://gitlab.gnome.org/GNOME/glib |
| **PCRE2** | 10.47 | `BSD-3-Clause` | https://pcre.org/ |
| **LittleCMS2 (`lcms2` + `lcms2_fast_float`)** | 2.19.1 | `MIT` (`lcms2`) / `GPL-3.0-or-later` (`fast_float`) | https://www.littlecms.com/color-engine/ |
| **libbluray** | 1.4.1 | `LGPL-2.1-or-later` | https://www.videolan.org/developers/libbluray.html |
| **libxml2** | 2.15.3 | `MIT` | https://gitlab.gnome.org/GNOME/libxml2 |
| **libdvdnav** | 7.0.0 | `GPL-2.0-or-later` | https://www.videolan.org/developers/libdvdnav.html |
| **libdvdread** | 7.0.1 | `GPL-2.0-or-later` | https://www.videolan.org/developers/libdvdnav.html |
| **libdvdcss** | 1.5.0 | `GPL-2.0-or-later` | https://www.videolan.org/developers/libdvdcss.html |
| **libarchive** | 3.8.7 | `BSD-2-Clause` | https://www.libarchive.org/ |
| **XZ Utils (`liblzma`)** | 5.8.3 | `0BSD AND LGPL-2.1-or-later AND GPL-2.0-or-later` | https://tukaani.org/xz |
| **Zstandard (`libzstd`)** | 1.5.7 | `BSD-3-Clause OR GPL-2.0-or-later` | https://facebook.github.io/zstd/ |
| **LZ4** | 1.10.0 | `BSD-2-Clause` | https://lz4.github.io/lz4/ |
| **libb2 (BLAKE2)** | 0.98.1 | `CC0-1.0` | https://blake2.net/ |
| **OpenSSL** (`libcrypto`, `libssl`) | 3.6.2 | `Apache-2.0` | https://openssl-library.org |
| **zlib** | 1.3.2 | `Zlib` | https://www.zlib.net/ |
| **bzip2** | 1.0.8 | `bzip2-1.0.6` | https://sourceware.org/bzip2/ |
| **Lua** | 5.5.1 | `MIT` | https://www.lua.org/ |
| **MuJS** | 1.3.9 | `ISC` | https://mujs.com/ |
| **MinGW-w64 / GCC Runtime (`libgcc`, `libstdc++`, `winpthreads`)** | GCC 16 / UCRT64 | `GPL-3.0-or-later WITH GCC-exception-3.1` / `MIT` | https://www.mingw-w64.org/ |

---

## API Specifications & Build-Time Tools

| Component | Version | License | Role |
| :--- | :--- | :--- | :--- |
| **mpv C API Specification (`client.h`, `render.h`, `render_gl.h`, `render_d3d11.h`, `stream_cb.h`)** | API 2.7 (`libmpv-2.dll`) | `ISC` (headers) / `GPL-2.0-or-later` (mpv) | ABI parity reference (54/54 exports) |
| **flat assembler (FASM)** | 1.73.35 | BSD-like (FASM License) | x64 COFF assembler for PurePlayer core |
| **NASM** | 3.02 | `BSD-2-Clause` | AVX2/AVX-512 SIMD assembler for FFmpeg |
| **nv-codec-headers (`ffnvcodec`)** | 13.0.19.0 | `MIT` | Dynamic runtime loader headers for NVDEC/CUDA |
| **Vulkan-Headers** | 1.4.350.0 | `Apache-2.0` | Dynamic runtime loader headers for Vulkan / Vulkan Video |

---

## License Compliance Notes

1. **Source Availability**: When distributing compiled `PurePlayer.dll` binaries under `GPL-3.0-or-later`, you must provide or offer the corresponding complete source code (including build scripts) in accordance with Section 6 of the GNU GPLv3.
2. **Patent & Notice Preservation**: Attribution notices for Apache-2.0, MIT, BSD, ISC, and Zlib components listed above must be preserved in binary distributions (for example, by shipping this `THIRD_PARTY_LICENSES.md` and `LICENSE` alongside `PurePlayer.dll`).
3. **Commercial Licensing Option for Rubber Band**: Rubber Band Library is dual-licensed under `GPL-2.0-or-later` and a commercial license from Breakfast Quay. Other GPL components (`libdvdnav`, `libdvdread`, `libdvdcss`, `lcms2_fast_float`) would also need to be omitted or replaced if building a non-GPL variant.
