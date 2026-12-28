# Detaillierte Build-Anleitung – `PurePlayer.dll` selbst kompilieren (Windows x64)

> **Sprache:** [English](../BUILD.md) | **Deutsch**

Diese Anleitung erklärt Schritt für Schritt, wie du **`PurePlayer.dll`** komplett aus dem Quellcode in **eine einzige eigenständige 64-Bit-Windows-DLL** (~59,8 MB, **0 externe Nicht-Windows-DLLs**, **exakt 210/210 saubere PE-Exporte**) kompilierst.

> **Schnellster Weg — Interaktiver All-in-One Setup- & Build-Assistent (`setup-and-build.ps1`):**
> Du möchtest die Tools nicht einzeln manuell zusammensuchen? Starte das zweisprachige PowerShell-Skript (`Deutsch` / `English`). Es prüft deinen PC, fragt bei **jedem einzelnen Schritt** per `[J/n]` um Bestätigung, lädt fehlende Tools/Quellen geordnet in EINEN Sammelordner (`tools\` + `deps\`) und kompiliert danach auf Wunsch direkt `PurePlayer.dll`:
> ```powershell
> # Interaktiver Assistent (Deutsch):
> powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang de
>
> # Komplett in einen neuen All-in-One-Sammelordner:
> powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang de -WorkspaceDir D:\PurePlayer-AllInOne
>
> # Nur unverbindliche Bestandsprüfung (ohne Downloads oder Änderungen):
> powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang de -CheckOnly
> ```

---

## 1. Systemvoraussetzungen

- **Betriebssystem**: Windows 10 oder Windows 11 (64-Bit / x64)
- **PowerShell**: Windows PowerShell 5.1+ (standardmäßig in Windows enthalten)
- **Freier Speicherplatz**: ca. 4 GB (für MSYS2 UCRT64, FFmpeg-Build-Objekte und statische Bibliotheken)
- **RAM**: 8 GB+ empfohlen (FFmpeg kompiliert parallel auf allen CPU-Kernen)

---

## 2. Benötigte Toolchains installieren

### 2.1 MSYS2 (UCRT64-Umgebung)
1. Lade **MSYS2** von https://www.msys2.org/ herunter und installiere es im Standardpfad `C:\msys64`.
2. Öffne das **MSYS2 UCRT64**-Terminal (`C:\msys64\ucrt64.exe`) und aktualisiere die Paketdatenbank:
   ```bash
   pacman -Syu
   ```
3. Installiere GCC, Make, pkg-config und alle benötigten statischen Bibliotheken mit einem einzigen Befehl:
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
   > **Hinweis**: `ffnvcodec-headers` und `vulkan-headers` sind reine Header-Pakete. `PurePlayer.dll` lädt `vulkan-1.dll` und NVIDIA `nvcuda.dll`/`nvcuvid.dll` zur Laufzeit rein dynamisch — es entstehen **keine** statischen Hersteller-DLL-Abhängigkeiten.

### 2.2 flat assembler (FASM 1.73.35)
1. Lade **FASM für Windows** (`fasmw17335.zip`) von https://flatassembler.net/ herunter.
2. Entpacke es nach:
   ```text
   D:\Assembler\fasmw17335\FASM.EXE
   ```

### 2.3 NASM 3.02 (für FFmpeg AVX2/AVX-512 SIMD)
1. Lade **NASM 3.02 (win64)** von https://www.nasm.us/ herunter.
2. Entpacke es, sodass `nasm.exe` hier liegt:
   ```text
   D:\Assembler\nasm-3.02\nasm.exe
   ```

---

## 3. Externe Quellcode-Ordner bereitstellen

Das PurePlayer-Git-Repository enthält bewusst keine großen Drittanbieter-Quellcodebäume. Lege sie an folgenden Pfaden ab (oder passe die Pfade am Anfang von `build.ps1` an):

### 3.1 PurePlayer klonen
```powershell
git clone https://github.com/deepbluemind74/PurePlayer.git D:\Assembler\PurePlayer
```

### 3.2 FFmpeg 9.1 Quellcode
Klone oder entpacke FFmpeg nach `D:\Assembler\PurePlayer\FFmpeg` (muss `FFmpeg\configure` enthalten):
```powershell
git clone --depth 1 https://git.ffmpeg.org/ffmpeg.git D:\Assembler\PurePlayer\FFmpeg
```

### 3.3 Rubber Band Library v4.0 Quellcode
Klone oder entpacke Rubber Band v4.0 nach `D:\Assembler\PurePlayer\rubberband` (muss `rubberband\single\RubberBandSingle.cpp` enthalten):
```powershell
git clone --depth 1 https://github.com/breakfastquay/rubberband.git D:\Assembler\PurePlayer\rubberband
```

### 3.4 Lua 5.5.1 Quellcode
Lade Lua 5.5.1 von https://www.lua.org/download.html herunter und entpacke es so, dass `lua.h` hier liegt:
```text
D:\Assembler\lua-5.5.1\src\lua.h
```

### Erwartete Ordnerstruktur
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
> **Eigene Pfade**: Falls FASM, NASM, Lua oder MSYS2 bei dir in anderen Ordnern liegen, ändere einfach die Zeilen 28–32 in `build.ps1` (`$FasmExe`, `$NasmDir`, `$LuaSrcDir`, `$GxxDir`, `$MsysInc`).

---

## 4. `PurePlayer.dll` kompilieren

Öffne eine PowerShell in `D:\Assembler\PurePlayer`:

### Standard-Release-Build
```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```
Ergebnis: `D:\Assembler\PurePlayer\build\PurePlayer.dll` (~59,8 MB).

### Parameter von `build.ps1`

| Parameter | Beschreibung |
| :--- | :--- |
| *(ohne)* | Schneller inkrementeller Build mit zwischengespeichertem `ffmpeg_install`, `liblua55.a` und `rubberband_r3.obj` (~15–20 Sekunden). |
| `-OutDir <Pfad>` | Schreibt alle Zwischenobjekte und `PurePlayer.dll` in `<Pfad>` statt in `build\`. |
| `-RebuildFFmpeg` | Erzwingt ein komplettes Neukonfigurieren & statisches Neukompilieren von FFmpeg 9.1 (~3–4 Minuten). |
| `-RebuildRubberband` | Kompiliert `RubberBandSingle.cpp` (`-O3 -std=c++17`) neu. |
| `-RebuildLua` | Kompiliert `liblua55.a` aus `D:\Assembler\lua-5.5.1\src` neu. |
| `-DebugSymbols` | Behält DWARF-Debug-Symbole (`-g`, kein `-s`-Strip) zum Debuggen in **x64dbg** oder **gdb**. |

### Beispiel: Kompletter Clean-Rebuild in ein eigenes Ausgabeverzeichnis
```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -OutDir D:\Out\PurePlayer -RebuildFFmpeg -RebuildRubberband -RebuildLua
```

---

## 5. Was `build.ps1` intern ausführt (6-Stufen-Pipeline)

1. **`[0/6]` Statisches FFmpeg 9.1** (zwischengespeichert in `build\ffmpeg_install`):
   - Konfiguriert FFmpeg mit `--enable-static --disable-shared`, NASM 3.02 AVX2/AVX-512 SIMD, `libdav1d` (AV1), `libbluray`, `libavfilter`, `schannel` (natives Windows-TLS), `spdif`-Muxer, eingebauten Encodern/Muxern für `--o=...` sowie allen 4 HWDEC-Backends (`d3d11va`, `dxva2`, `ffnvcodec`/`nvdec`/`cuvid`, `vulkan`).
2. **`[1/6]` Statisches Lua 5.5.1** (`build\liblua55.a`):
   - Kompiliert alle Lua-5.5.1-C-Dateien (ohne `lua.c`/`luac.c`) und erstellt das statische Archiv via `ar rcs`.
3. **`[2/6]` FASM 1.73.35 x64 Assembler** (`build\pureplayer_asm.obj`):
   - Assembliert `src\pureplayer.asm` (`format MS64 COFF`) inkl. `equates.inc`, `shaders.inc`, `ff_decoder.asm`, `audio_wasapi.asm`, `video_d3d11.asm` und `player_core.asm`.
4. **`[3/6]` C-Subsysteme kompilieren**:
   - Kompiliert alle 11 C-Module (`sub_osd.c`, `icc_lut.c`, `placebo_renderer.c`, `audio_ex.c`, `stream_sources.c`, `power_features.c`, `lua_engine.c`, `js_engine.c`, `encoder_o.c`, `ff_decoder.c`, `mpv_full.c`) mit `gcc -O2 -DNDEBUG`.
5. **`[4/6]` Rubber Band v4.0 R3 („Finer“)**:
   - Kompiliert `rubberband\single\RubberBandSingle.cpp` mit `g++ -O3 -DNDEBUG -DRUBBERBAND_STATIC -std=c++17`.
6. **`[5/6]` Export-Hygiene & Zero-Dependency-Linking**:
   - Entfernt `.drectve`-Sektionen aus statischen MSYS2-Archiven (`libplacebo.a`, `libdvdnav.a`, `libdvdread.a`, `libdvdcss.a`, `libbluray.a`, `libdav1d.a`) nach `build\clean_libs\` mittels `objcopy --remove-section=.drectve`.
   - Linkt mit `-static-libgcc -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,-Bstatic -Wl,--start-group ... -Wl,--end-group -Wl,-Bdynamic <Windows OS Libs>`.
   - Prüft automatisch per `objdump -p PurePlayer.dll` und **bricht den Build ab**, falls eine externe Nicht-Windows-DLL-Abhängigkeit auftaucht.

---

## 6. Kompilierte DLL überprüfen

Nach dem Build kannst du Importe und die exakte Export-Anzahl manuell prüfen:

```powershell
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"

# 1. Prüfen, dass NUR Standard-Windows-OS-DLLs importiert werden:
objdump -p build\PurePlayer.dll | Select-String 'DLL Name:'

# 2. Prüfen, dass exakt 210/210 saubere Symbole exportiert werden:
(objdump -p build\PurePlayer.dll | Select-String '^\s+\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-fA-F]+\s+(\S+)' |
  ForEach-Object { $_.Matches[0].Groups[1].Value } | Where-Object { $_ -ne 'Export' }).Count
```
Erwartetes Ergebnis: **`210`**.

---

## 7. Fehlerbehebung (Troubleshooting)

- **`FASM not found` / `MSYS2 UCRT64 g++ not found`**: Pfade am Anfang von `build.ps1` prüfen. Wichtig: Es müssen die **UCRT64**-Pakete (`mingw-w64-ucrt-x86_64-*`) installiert sein, nicht `mingw64`.
- **FFmpeg-Configure meldet `libdav1d not found` oder `libbluray not found`**: Den `pacman -S --needed ...`-Befehl aus Abschnitt 2.1 im **MSYS2 UCRT64**-Terminal erneut ausführen.
- **Linker-Fehler `cannot find -lmujs`**: `mingw-w64-ucrt-x86_64-mujs` via `pacman` nachinstallieren.
- **Debuggen mit x64dbg**: Mit `-DebugSymbols` bauen, das Host-Programm in `x64dbg` laden und Breakpoints auf `PurePlayer.dll`-Exporte (`pp_create`, `mpv_create` usw.) setzen.
