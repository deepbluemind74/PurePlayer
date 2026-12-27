# PurePlayer.dll – Anwendungs- und Codebeispiele

Alle folgenden Beispiele verwenden **ausschließlich die eine Datei `PurePlayer.dll`** — es müssen keine weiteren DLLs neben das Programm kopiert werden.

---

## 1. PureBasic 6.50 x64 – Vollständiger Video-/Audio-Player mit RubberBand R3

Speichere den Code neben `PurePlayer.dll` und binde `include\PurePlayer.pbi` ein:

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
  MessageRequester("Fehler", "PurePlayer.dll konnte nicht geladen werden!")
  End
EndIf

If OpenWindow(#WinMain, 100, 100, 960, 620, "PurePlayer (FASM + FFmpeg 9.1 + RubberBand R3)", #PB_Window_SystemMenu | #PB_Window_SizeGadget | #PB_Window_MinimizeGadget | #PB_Window_MaximizeGadget)
  ContainerGadget(#VideoArea, 0, 0, 960, 520) : CloseGadgetList()

  ButtonGadget(#BtnOpen,      10, 530,  90, 28, "Öffnen...")
  ButtonGadget(#BtnPlayPause, 110, 530,  90, 28, "Play/Pause")
  ButtonGadget(#BtnStep,      210, 530,  80, 28, "+1 Frame")
  ButtonGadget(#BtnShot,      300, 530,  90, 28, "Screenshot")
  TextGadget(#TxtInfo,        405, 536, 545, 22, "Bereit (RubberBand R3 Finer)")

  TrackBarGadget(#SliderSeek,  10, 565, 940, 22, 0, 1000)
  ; Speed: 25..300 -> 0.25x..3.00x (Standard 100 = 1.00x)
  TrackBarGadget(#SliderSpeed, 10, 592, 460, 22, 25, 300) : SetGadgetState(#SliderSpeed, 100)
  ; Pitch: 0..48 -> -24..+24 Halbtöne (Standard 24 = 0.0 st)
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
            ; Events bei Bedarf auswerten (z.B. #EVENT_END_FILE)
          Wend
        EndIf

      Case #PB_Event_Gadget
        Select EventGadget()
          Case #BtnOpen
            Protected f.s = OpenFileRequester("Medium öffnen", "", "Alle Medien|*.*", 0)
            If f <> ""
              PurePlayer::Load(Player, f)
            EndIf
          Case #BtnPlayPause
            PurePlayer::TogglePause(Player)
          Case #BtnStep
            PurePlayer::FrameStep(Player)
          Case #BtnShot
            PurePlayer::ScreenshotBMP(Player, "screenshot.bmp")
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

## 2. PureBasic 6.50 x64 – Direktes RubberBand-R3-Time-Stretching auf PCM-Puffern

```purebasic
XIncludeFile "include\PurePlayer.pbi"

If PurePlayer::Init("PurePlayer.dll")
  ; 48 kHz Stereo, 0 = Standard R3 Finer + FormantPreserved + ChannelsTogether
  rb = PurePlayer::RbCreate(48000, 2, 0)
  PurePlayer::RbSetSpeed(rb, 0.75)           ; 25% langsamer, Tonhöhe bleibt unverändert
  PurePlayer::RbSetPitchSemitones(rb, -3.0)  ; zusätzlich 3 Halbtöne tiefer

  ; Interleaved Float32-Blöcke einspeisen & auslesen:
  ; PurePlayer::RbProcessInterleaved(rb, *inFloatBuf, frameCount, isFinal)
  ; While PurePlayer::RbAvailable(rb) > 0
  ;   got = PurePlayer::RbRetrieveInterleaved(rb, *outFloatBuf, maxFrames)
  ; Wend

  PurePlayer::RbDestroy(rb)
  PurePlayer::Free()
EndIf
```

---

## 3. C / C++ – Native `pp_*`-API & `mpv_*`-Drop-in-API

### A) Native `pp_*`-API (dynamisch geladen)
```c
#include <windows.h>
#include <stdio.h>
#include "include/PurePlayer.h"

int main(void) {
    HMODULE dll = LoadLibraryA("PurePlayer.dll");
    if (!dll) return 1;

    PP_Handle (*fn_create)(void) = (void*)GetProcAddress(dll, "pp_create");
    void (*fn_destroy)(PP_Handle) = (void*)GetProcAddress(dll, "pp_destroy");
    int (*fn_load)(PP_Handle, const char*) = (void*)GetProcAddress(dll, "pp_load");
    int (*fn_speed)(PP_Handle, double) = (void*)GetProcAddress(dll, "pp_set_speed");
    int (*fn_pitch)(PP_Handle, double) = (void*)GetProcAddress(dll, "pp_set_pitch_semitones");
    double (*fn_dur)(PP_Handle) = (void*)GetProcAddress(dll, "pp_get_duration");

    PP_Handle ctx = fn_create();
    fn_speed(ctx, 1.25);          /* 1.25x Speed mit RubberBand R3 (Pitch bleibt) */
    fn_pitch(ctx, -2.0);          /* -2 Halbtöne mit Formant-Erhalt */
    if (fn_load(ctx, "song.flac") == 0) {
        printf("Dauer: %.2f s\n", fn_dur(ctx));
        Sleep(5000);
    }
    fn_destroy(ctx);
    FreeLibrary(dll);
    return 0;
}
```

### B) `libmpv`-kompatible Steuerung (`mpv_*`)
```c
mpv_handle* mpv = mpv_create();
mpv_initialize(mpv);
mpv_set_property_string(mpv, "af", "rubberband=engine=finer:formant=preserved:channels=together");
mpv_set_property_string(mpv, "speed", "0.85");
mpv_set_property_string(mpv, "pitch-semitones", "2.0");
mpv_command_string(mpv, "loadfile \"video.mkv\"");
mpv_command_string(mpv, "seek 15.0 absolute");
/* ... */
mpv_terminate_destroy(mpv);
```

---

## 4. FASM x64 – Direkter Aufruf aus eigenem Assembler-Programm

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
    movsd xmm1, [speed_val]             ; 1.25x mit RubberBand R3 Finer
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

## 5. Eingebettete Lua-5.5.1-Skripte (`mpv`-Plugin-kompatibel)

Beliebige `.lua`-Skripte können direkt per `mpv.conf` (`script=mein_plugin.lua`), per `mpv_command_string(ctx, "load-script \"mein_plugin.lua\"")` oder per `PurePlayer::LuaLoadFile(ctx, "mein_plugin.lua")` geladen werden:

```lua
local mp = require 'mp'
local msg = require 'mp.msg'

mp.register_event("file-loaded", function()
    local title = mp.get_property("media-title", "")
    local chapters = mp.get_property_native("chapter-list")
    mp.osd_message("Geladen: " .. title .. " (" .. #chapters .. " Kapitel)", 2.5)
    mp.set_property_number("speed", 1.15) -- nutzt RubberBand R3 Finer
end)

mp.register_script_message("transpose", function(semitones)
    mp.set_property("pitch-semitones", semitones)
    msg.info("Tonhöhe geändert auf " .. tostring(semitones) .. " Halbtöne")
end)
```
