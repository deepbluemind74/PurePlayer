# PurePlayer.dll – Usage & Code Examples

All examples below depend on **one single file (`PurePlayer.dll`)** — no extra Codec, FFmpeg, Lua, or runtime DLLs are required alongside your application.

---

## 1. PureBasic 6.50 x64 – Complete Video/Audio Player with Rubber Band R3

Place this code next to `PurePlayer.dll` and include `include\PurePlayer.pbi`:

```purebasic
EnableExplicit
XIncludeFile "include\PurePlayer.pbi"

Enumeration
  #WinMain
  #VideoArea
  #BtnOpen
  #BtnPlayPause
  #BtnStep
  #BtnShot
  #SliderSeek
  #SliderSpeed
  #SliderPitch
  #TxtInfo
  #TimerUI
EndEnumeration

Global Player.i = 0
Global IsDraggingSeek.i = #False

Procedure UpdateInfoLabel()
  If Player
    Protected pos.d = PurePlayer::GetPosition(Player)
    Protected dur.d = PurePlayer::GetDuration(Player)
    Protected spd.d = PurePlayer::GetSpeed(Player)
    Protected pit.d = PurePlayer::GetPitchSemitones(Player)
    SetGadgetText(#TxtInfo,
      StrD(pos, 1) + "s / " + StrD(dur, 1) + "s  |  Speed: " + StrD(spd, 2) + "x  |  Pitch: " + StrD(pit, 1) + " st  |  RubberBand R" + Str(PurePlayer::GetRubberbandEngineVersion(Player)))
    If dur > 0.0 And Not IsDraggingSeek
      SetGadgetState(#SliderSeek, Int((pos / dur) * 1000.0))
    EndIf
  EndIf
EndProcedure

If Not PurePlayer::Init("PurePlayer.dll")
  MessageRequester("Error", "Could not load PurePlayer.dll!")
  End
EndIf

If OpenWindow(#WinMain, 100, 100, 960, 620, "PurePlayer (FASM + FFmpeg 9.1 + libplacebo + RubberBand R3)", #PB_Window_SystemMenu | #PB_Window_SizeGadget | #PB_Window_MinimizeGadget | #PB_Window_MaximizeGadget)
  ContainerGadget(#VideoArea, 0, 0, 960, 520) : CloseGadgetList()

  ButtonGadget(#BtnOpen,      10, 530,  90, 28, "Open...")
  ButtonGadget(#BtnPlayPause, 110, 530,  90, 28, "Play/Pause")
  ButtonGadget(#BtnStep,      210, 530,  80, 28, "+1 Frame")
  ButtonGadget(#BtnShot,      300, 530,  90, 28, "Screenshot")
  TextGadget(#TxtInfo,        405, 536, 545, 22, "Ready (RubberBand R3 Finer)")

  TrackBarGadget(#SliderSeek,  10, 565, 940, 22, 0, 1000)
  ; Speed: 25..300 -> 0.25x..3.00x (default 100 = 1.00x)
  TrackBarGadget(#SliderSpeed, 10, 592, 460, 22, 25, 300) : SetGadgetState(#SliderSpeed, 100)
  ; Pitch: 0..48 -> -24..+24 semitones (default 24 = 0.0 st)
  TrackBarGadget(#SliderPitch, 490, 592, 460, 22, 0, 48)  : SetGadgetState(#SliderPitch, 24)

  Player = PurePlayer::Create()
  PurePlayer::SetHwnd(Player, GadgetID(#VideoArea))
  AddWindowTimer(#WinMain, #TimerUI, 50)

  Repeat
    Select WaitWindowEvent()
      Case #PB_Event_CloseWindow
        Break

      Case #PB_Event_SizeWindow
        Protected ww.i = WindowWidth(#WinMain)
        Protected wh.i = WindowHeight(#WinMain)
        ResizeGadget(#VideoArea, 0, 0, ww, wh - 100)
        PurePlayer::Resize(Player, ww, wh - 100)
        ResizeGadget(#BtnOpen,      10, wh - 90, 90, 28)
        ResizeGadget(#BtnPlayPause, 110, wh - 90, 90, 28)
        ResizeGadget(#BtnStep,      210, wh - 90, 80, 28)
        ResizeGadget(#BtnShot,      300, wh - 90, 90, 28)
        ResizeGadget(#TxtInfo,      405, wh - 84, ww - 415, 22)
        ResizeGadget(#SliderSeek,   10, wh - 55, ww - 20, 22)
        ResizeGadget(#SliderSpeed,  10, wh - 28, (ww - 40) / 2, 22)
        ResizeGadget(#SliderPitch,  30 + (ww - 40) / 2, wh - 28, (ww - 40) / 2, 22)

      Case #PB_Event_Timer
        If EventTimer() = #TimerUI
          UpdateInfoLabel()
          While PurePlayer::PollEvent(Player) <> PurePlayer::#EVENT_NONE
            ; Handle events (e.g. #EVENT_END_FILE)
          Wend
        EndIf

      Case #PB_Event_Gadget
        Select EventGadget()
          Case #BtnOpen
            Protected f.s = OpenFileRequester("Open Media", "", "All Media|*.*", 0)
            If f <> ""
              PurePlayer::Load(Player, f)
            EndIf
          Case #BtnPlayPause
            PurePlayer::TogglePause(Player)
          Case #BtnStep
            PurePlayer::FrameStep(Player)
          Case #BtnShot
            PurePlayer::ScreenshotGpuBMP(Player, "screenshot.bmp")
          Case #SliderSeek
            Protected dur.d = PurePlayer::GetDuration(Player)
            If dur > 0.0
              PurePlayer::Seek(Player, (GetGadgetState(#SliderSeek) / 1000.0) * dur)
            EndIf
          Case #SliderSpeed
            PurePlayer::SetSpeed(Player, GetGadgetState(#SliderSpeed) / 100.0)
          Case #SliderPitch
            PurePlayer::SetPitchSemitones(Player, GetGadgetState(#SliderPitch) - 24.0)
        EndSelect
    EndSelect
  ForEver

  PurePlayer::Destroy(Player)
  PurePlayer::Free()
EndIf
```

---

## 2. PureBasic 6.50 x64 – Direct Rubber Band R3 Time-Stretching on Raw PCM

```purebasic
XIncludeFile "include\PurePlayer.pbi"

If PurePlayer::Init("PurePlayer.dll")
  ; 48 kHz Stereo, 0 = default R3 Finer + FormantPreserved + ChannelsTogether
  rb = PurePlayer::RbCreate(48000, 2, 0)
  PurePlayer::RbSetSpeed(rb, 0.75)           ; 25% slower, pitch preserved
  PurePlayer::RbSetPitchSemitones(rb, -3.0)  ; shift down 3 semitones

  ; Feed & retrieve interleaved Float32 buffers:
  ; PurePlayer::RbProcessInterleaved(rb, *inFloatBuf, frameCount, isFinal)
  ; While PurePlayer::RbAvailable(rb) > 0
  ;   got = PurePlayer::RbRetrieveInterleaved(rb, *outFloatBuf, maxFrames)
  ; Wend

  PurePlayer::RbDestroy(rb)
  PurePlayer::Free()
EndIf
```

---

## 3. C / C++ – Native `pp_*`, `libmpv` Drop-In & `--o=` Transcoding

### A) `libmpv`-Compatible Control (`mpv_*`)
```c
#include "include/PurePlayer.h"

int main(void) {
    PP_Handle mpv = mpv_create();
    mpv_initialize(mpv);
    mpv_set_property_string(mpv, "hwdec", "auto");
    mpv_set_property_string(mpv, "video-sync", "display-resample");
    mpv_set_property_string(mpv, "af", "rubberband=engine=finer:formant=preserved:channels=together");
    mpv_set_property_string(mpv, "speed", "0.85");
    mpv_set_property_string(mpv, "pitch-semitones", "2.0");
    mpv_command_string(mpv, "loadfile \"video.mkv\"");
    mpv_command_string(mpv, "seek 15.0 absolute");
    /* ... event loop ... */
    mpv_terminate_destroy(mpv);
    return 0;
}
```

### B) Transcoding / Encoding Mode (`--o=...`)
```c
mpv_set_property_string(mpv, "o", "clip_trimmed.mp4");
mpv_set_property_string(mpv, "ovc", "mpeg4");
mpv_set_property_string(mpv, "oac", "aac");
mpv_set_property_string(mpv, "start", "10.0");
mpv_set_property_string(mpv, "length", "5.0");
mpv_command_string(mpv, "loadfile \"input_hdr10.mkv\"");
```

---

## 4. FASM x64 – Direct Invocation from Assembly

```asm
format PE64 GUI 5.0
entry start

include 'D:\Assembler\fasmw17335\INCLUDE\win64a.inc'

section '.text' code readable executable
start:
    sub rsp, 40
    invoke LoadLibraryA, dll_name
    test rax, rax
    jz .exit
    mov rbx, rax

    invoke GetProcAddress, rbx, fn_create
    call rax
    mov rsi, rax                        ; rsi = PP_Handle

    invoke GetProcAddress, rbx, fn_set_speed
    mov rcx, rsi
    movsd xmm1, [speed_val]             ; 1.25x with RubberBand R3 Finer
    call rax

    invoke GetProcAddress, rbx, fn_load
    mov rcx, rsi
    lea rdx, [media_file]
    call rax

    invoke Sleep, 5000

    invoke GetProcAddress, rbx, fn_destroy
    mov rcx, rsi
    call rax

.exit:
    invoke ExitProcess, 0

section '.rdata' data readable
dll_name     db 'PurePlayer.dll',0
fn_create    db 'pp_create',0
fn_set_speed db 'pp_set_speed',0
fn_load      db 'pp_load',0
fn_destroy   db 'pp_destroy',0
media_file   db 'demo.mkv',0
align 8
speed_val    dq 1.25

section '.idata' import data readable
library kernel32,'KERNEL32.DLL'
import kernel32,\
    LoadLibraryA,'LoadLibraryA',\
    GetProcAddress,'GetProcAddress',\
    Sleep,'Sleep',\
    ExitProcess,'ExitProcess'
```

---

## 5. Embedded Lua 5.5.1 Scripting (with Lua 5.1 Compat Shim)

Load via `mpv.conf` (`script=my_script.lua`), `mpv_command_string(ctx, "load-script \"my_script.lua\"")`, or `pp_lua_load_file`:

```lua
local mp = require 'mp'
local msg = require 'mp.msg'

mp.register_event("file-loaded", function()
    local title = mp.get_property("media-title", "")
    local chapters = mp.get_property_native("chapter-list")
    mp.osd_message("Loaded: " .. title .. " (" .. #chapters .. " chapters)", 2.5)
    mp.set_property_number("speed", 1.15) -- uses RubberBand R3 Finer
end)

mp.register_script_message("transpose", function(semitones)
    mp.set_property("pitch-semitones", semitones)
    msg.info("Pitch shifted to " .. tostring(semitones) .. " semitones")
end)
```

---

## 6. Embedded JavaScript (Static MuJS 1.3.9)

Load any `.js` file via `load-script "my_plugin.js"` or `pp_js_load_file`:

```javascript
mp.register_event("file-loaded", function() {
    var w = mp.get_property_number("width", 0);
    var h = mp.get_property_number("height", 0);
    mp.osd_message("MuJS loaded video: " + w + "x" + h, 2.0);
});

mp.register_script_message("set-vol", function(v) {
    mp.set_property_number("volume", Number(v));
});
```

---

## 7. Native Windows C-Plugin (`.dll`)

Compile with `gcc -O2 -shared my_plugin.c -o my_plugin.dll` and load with `load-script "my_plugin.dll"` or `pp_load_cplugin`:

```c
#include <windows.h>
#include <stdint.h>

typedef struct mpv_event { int event_id; int error; uint64_t reply_userdata; void* data; } mpv_event;

__declspec(dllexport) int mpv_open_cplugin(void* handle) {
    HMODULE hm = GetModuleHandleW(L"PurePlayer.dll");
    if (!hm) return -1;
    int (*set_prop)(void*, const char*, const char*) = (void*)GetProcAddress(hm, "mpv_set_property_string");
    mpv_event* (*wait_ev)(void*, double) = (void*)GetProcAddress(hm, "mpv_wait_event");

    set_prop(handle, "user-data/plugin_status", "active");
    for (;;) {
        mpv_event* ev = wait_ev(handle, 1.0);
        if (ev && ev->event_id == 1 /* MPV_EVENT_SHUTDOWN */) break;
    }
    return 0;
}
```
