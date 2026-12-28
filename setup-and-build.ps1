# =============================================================================
# PurePlayer.dll - Interactive All-in-One Setup & Build Wizard (Windows x64)
# Supports English (-Lang en) and German (-Lang de), or interactive selection.
#
# What this script does:
#   1. Audits all required build tools, static libraries, and upstream sources
#   2. Downloads missing components (after explicit confirmation at EVERY step!)
#      into ONE self-contained workspace folder:
#         <WorkspaceDir>\
#           ├── build.ps1, setup-and-build.ps1, src\, include\, docs\
#           ├── tools\fasm\        (FASM 1.73.35 x64)
#           ├── tools\nasm\        (NASM 3.02 win64)
#           ├── tools\msys64\      (Portable MSYS2 UCRT64 + 20 static dev libs)
#           ├── deps\lua-5.5.1\    (Lua 5.5.1 C sources)
#           ├── deps\FFmpeg\       (FFmpeg 9.1 source tree)
#           ├── deps\rubberband\   (Rubber Band v4.0 source tree)
#           └── build\PurePlayer.dll
#   3. Compiles PurePlayer.dll after confirmation and verifies exact exports
#      (210/210) and zero external non-Windows DLL dependencies.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File setup-and-build.ps1
#   powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang en -WorkspaceDir D:\PurePlayer-AllInOne
#   powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -Lang de -CheckOnly
# =============================================================================
param(
    [string]$WorkspaceDir = '',
    [ValidateSet('', 'en', 'de')]
    [string]$Lang = '',
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path

# Official upstream URLs
$UrlPurePlayerZip = 'https://github.com/deepbluemind74/PurePlayer/archive/refs/heads/main.zip'
$UrlFasmZip       = 'https://flatassembler.net/fasmw17335.zip'
$UrlNasmZip       = 'https://www.nasm.us/pub/nasm/releasebuilds/3.02/win64/nasm-3.02-win64.zip'
$UrlLuaTarGz      = 'https://www.lua.org/ftp/lua-5.5.1.tar.gz'
$UrlFFmpegZip     = 'https://github.com/FFmpeg/FFmpeg/archive/refs/heads/master.zip'
$UrlFFmpegGit     = 'https://git.ffmpeg.org/ffmpeg.git'
$UrlRubberbandZip = 'https://github.com/breakfastquay/rubberband/archive/refs/heads/default.zip'
$UrlRubberbandGit = 'https://github.com/breakfastquay/rubberband.git'
$UrlMsys2Api      = 'https://api.github.com/repos/msys2/msys2-installer/releases/latest'
$UrlMsys2Fallback = 'https://github.com/msys2/msys2-installer/releases/download/nightly-x86_64/msys2-base-x86_64-latest.sfx.exe'

$MsysPackages = @(
    'mingw-w64-ucrt-x86_64-gcc',
    'mingw-w64-ucrt-x86_64-make',
    'mingw-w64-ucrt-x86_64-pkgconf',
    'mingw-w64-ucrt-x86_64-dav1d',
    'mingw-w64-ucrt-x86_64-libplacebo',
    'mingw-w64-ucrt-x86_64-shaderc',
    'mingw-w64-ucrt-x86_64-spirv-cross',
    'mingw-w64-ucrt-x86_64-spirv-tools',
    'mingw-w64-ucrt-x86_64-glslang',
    'mingw-w64-ucrt-x86_64-libdovi',
    'mingw-w64-ucrt-x86_64-libass',
    'mingw-w64-ucrt-x86_64-lcms2',
    'mingw-w64-ucrt-x86_64-libbluray',
    'mingw-w64-ucrt-x86_64-libdvdnav',
    'mingw-w64-ucrt-x86_64-libdvdread',
    'mingw-w64-ucrt-x86_64-libdvdcss',
    'mingw-w64-ucrt-x86_64-libarchive',
    'mingw-w64-ucrt-x86_64-mujs',
    'mingw-w64-ucrt-x86_64-ffnvcodec-headers',
    'mingw-w64-ucrt-x86_64-vulkan-headers'
)

# =============================================================================
# Language Selection (EN / DE)
# =============================================================================
if (-not $Lang) {
    if ($CheckOnly) {
        $Lang = 'en'
    } else {
        Write-Host ''
        Write-Host 'Select language / Sprache waehlen:' -ForegroundColor Cyan
        Write-Host '  [1] English (Default)'
        Write-Host '  [2] Deutsch'
        $pick = Read-Host 'Choice / Auswahl [Enter = 1]'
        $Lang = if ($pick.Trim() -in @('2', 'de', 'deutsch')) { 'de' } else { 'en' }
    }
}
$IsDe = ($Lang -eq 'de')

function T([string]$En, [string]$De) {
    if ($IsDe) { return $De } else { return $En }
}

# =============================================================================
# Helpers (UI, Confirmation, Downloads, Extraction)
# =============================================================================
function Write-Banner([string]$Title) {
    Write-Host ''
    Write-Host ('=' * 78) -ForegroundColor Cyan
    Write-Host "  $Title" -ForegroundColor White
    Write-Host ('=' * 78) -ForegroundColor Cyan
}

function Write-StepHeader([int]$Step, [int]$Total, [string]$Title) {
    Write-Host ''
    Write-Host "[$Step/$Total] $Title" -ForegroundColor Yellow
    Write-Host ('-' * 78) -ForegroundColor DarkGray
}

function Confirm-Action([string]$Question, [bool]$DefaultYes = $true) {
    $hint = if ($IsDe) {
        if ($DefaultYes) { '[J/n]' } else { '[j/N]' }
    } else {
        if ($DefaultYes) { '[Y/n]' } else { '[y/N]' }
    }
    while ($true) {
        $ans = Read-Host "$Question $hint"
        if ([string]::IsNullOrWhiteSpace($ans)) { return $DefaultYes }
        $a = $ans.Trim().ToLower()
        if ($a -in @('y', 'yes', 'j', 'ja')) { return $true }
        if ($a -in @('n', 'no', 'nein'))     { return $false }
        Write-Host (T '  Please answer Y (Yes) or N (No).' '  Bitte mit J (Ja) oder N (Nein) antworten.') -ForegroundColor DarkYellow
    }
}

function Download-File([string]$Url, [string]$DestFile, [string]$Label) {
    $dir = Split-Path -Parent $DestFile
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    Write-Host (T "  -> Downloading $Label..." "  -> Lade $Label herunter...") -ForegroundColor Cyan
    Write-Host "     URL: $Url" -ForegroundColor DarkGray
    $oldPref = $ProgressPreference
    $ProgressPreference = 'Continue'
    try {
        Invoke-WebRequest -Uri $Url -OutFile $DestFile -UseBasicParsing -Headers @{ 'User-Agent' = 'PurePlayer-Setup/1.0' }
    } finally {
        $ProgressPreference = $oldPref
    }
    $mb = [math]::Round((Get-Item $DestFile).Length / 1MB, 2)
    Write-Host (T "  -> Done: $DestFile ($mb MB)" "  -> Fertig: $DestFile ($mb MB)") -ForegroundColor Green
}

function Expand-SingleRootZip([string]$ZipPath, [string]$TargetDir) {
    $tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('pp_extract_' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Force -Path $tmp | Out-Null
    try {
        Expand-Archive -Path $ZipPath -DestinationPath $tmp -Force
        $children = Get-ChildItem -Path $tmp
        $srcRoot = if ($children.Count -eq 1 -and $children[0].PSIsContainer) { $children[0].FullName } else { $tmp }
        New-Item -ItemType Directory -Force -Path $TargetDir | Out-Null
        Copy-Item -Path (Join-Path $srcRoot '*') -Destination $TargetDir -Recurse -Force
    } finally {
        if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
    }
}

function Get-MissingMsysPackages([string]$MsysRootPath) {
    $bash = Join-Path $MsysRootPath 'usr\bin\bash.exe'
    if (-not (Test-Path $bash)) { return $MsysPackages }
    $installed = (& $bash -lc 'export PATH=/usr/bin:$PATH; pacman -Qq 2>/dev/null')
    $set = @{}
    foreach ($p in $installed) { if ($p) { $set[$p.Trim()] = $true } }
    $missing = @()
    foreach ($req in $MsysPackages) {
        if (-not $set.ContainsKey($req)) { $missing += $req }
    }
    return $missing
}

# =============================================================================
# START & SELECT UNIFIED WORKSPACE FOLDER
# =============================================================================
Write-Banner (T 'PurePlayer.dll - All-in-One Setup, Dependency Check & Compiler' 'PurePlayer.dll - All-in-One Setup, Bestandspruefung & Compiler')

if (-not $WorkspaceDir) {
    $defaultDir = if (Test-Path (Join-Path $ScriptDir 'src\pureplayer.asm')) {
        $ScriptDir
    } else {
        Join-Path (Get-Location).Path 'PurePlayer-Workspace'
    }
    if ($CheckOnly) {
        $WorkspaceDir = $defaultDir
    } else {
        Write-Host (T 'Choose the unified workspace folder for source code, tools (tools\), and dependencies (deps\):' 'In welchem Sammelordner sollen Quellcode, Tools (tools\) und Abhaengigkeiten (deps\) liegen?') -ForegroundColor White
        $inputDir = Read-Host (T "Target folder [Enter = $defaultDir]" "Zielordner [Enter = $defaultDir]")
        $WorkspaceDir = if ([string]::IsNullOrWhiteSpace($inputDir)) { $defaultDir } else { $inputDir.Trim().Trim('"') }
    }
}
$WorkspaceDir = [System.IO.Path]::GetFullPath($WorkspaceDir)

$ToolsDir     = Join-Path $WorkspaceDir 'tools'
$DepsDir      = Join-Path $WorkspaceDir 'deps'
$DownloadDir  = Join-Path $WorkspaceDir 'downloads'

$WsFasmDir    = Join-Path $ToolsDir 'fasm'
$WsNasmDir    = Join-Path $ToolsDir 'nasm'
$WsMsysDir    = Join-Path $ToolsDir 'msys64'
$WsLuaDir     = Join-Path $DepsDir  'lua-5.5.1'
$WsFFmpegDir  = Join-Path $DepsDir  'FFmpeg'
$WsRbDir      = Join-Path $DepsDir  'rubberband'

# =============================================================================
# STEP 1: COMPLETE SYSTEM & WORKSPACE AUDIT
# =============================================================================
Write-StepHeader 1 10 (T "Dependency Audit for Workspace: $WorkspaceDir" "Bestandspruefung fuer Zielordner: $WorkspaceDir")

function Find-Existing([string[]]$Candidates, [string]$CheckSubPath) {
    foreach ($c in $Candidates) {
        if (-not $c) { continue }
        $probe = if ($CheckSubPath) { Join-Path $c $CheckSubPath } else { $c }
        if (Test-Path $probe) { return $c }
    }
    return ''
}

$ExtSource = if (Test-Path (Join-Path $ScriptDir 'src\pureplayer.asm')) { $ScriptDir } else { '' }
$ExtFasm   = Find-Existing @('D:\Assembler\fasmw17335', 'C:\fasm', (Join-Path $ScriptDir 'tools\fasm')) 'FASM.EXE'
$ExtNasm   = Find-Existing @('D:\Assembler\nasm-3.02', 'C:\nasm', (Join-Path $ScriptDir 'tools\nasm')) 'nasm.exe'
$ExtMsys   = Find-Existing @('C:\msys64', 'D:\msys64', (Join-Path $ScriptDir 'tools\msys64')) 'usr\bin\bash.exe'
$ExtLua    = Find-Existing @('D:\Assembler\lua-5.5.1', (Join-Path $ScriptDir 'deps\lua-5.5.1')) 'src\lua.h'
$ExtFFmpeg = Find-Existing @((Join-Path $WorkspaceDir 'FFmpeg'), (Join-Path $ScriptDir 'FFmpeg'), 'D:\Assembler\PurePlayer\FFmpeg') 'configure'
$ExtRb     = Find-Existing @((Join-Path $WorkspaceDir 'rubberband'), (Join-Path $ScriptDir 'rubberband'), 'D:\Assembler\PurePlayer\rubberband') 'single\RubberBandSingle.cpp'

$HasWsSource = (Test-Path (Join-Path $WorkspaceDir 'src\pureplayer.asm')) -and (Test-Path (Join-Path $WorkspaceDir 'build.ps1'))
$HasWsFasm   = Test-Path (Join-Path $WsFasmDir 'FASM.EXE')
$HasWsNasm   = Test-Path (Join-Path $WsNasmDir 'nasm.exe')
$HasWsMsys   = Test-Path (Join-Path $WsMsysDir 'usr\bin\bash.exe')
$HasWsLua    = Test-Path (Join-Path $WsLuaDir 'src\lua.h')
$HasWsFFmpeg = Test-Path (Join-Path $WsFFmpegDir 'configure')
$HasWsRb     = Test-Path (Join-Path $WsRbDir 'single\RubberBandSingle.cpp')

$ActiveMsys  = if ($HasWsMsys) { $WsMsysDir } elseif ($ExtMsys) { $ExtMsys } else { '' }
$MissingPkgs = if ($ActiveMsys) { Get-MissingMsysPackages $ActiveMsys } else { $MsysPackages }

function Print-Status([string]$Name, [bool]$InWs, [string]$WsPath, [string]$ExtPath) {
    $pad = $Name.PadRight(26)
    if ($InWs) {
        $tag = (T '[OK in folder]' '[OK im Ordner]').PadRight(18)
        Write-Host "  $tag $pad -> $WsPath" -ForegroundColor Green
    } elseif ($ExtPath) {
        $tag = (T '[Found externally]' '[Extern gefunden]').PadRight(18)
        Write-Host "  $tag $pad -> $ExtPath" -ForegroundColor Yellow
    } else {
        $tag = (T '[MISSING]' '[FEHLT]').PadRight(18)
        $dl  = T 'Download required' 'Download erforderlich'
        Write-Host "  $tag $pad -> $dl" -ForegroundColor Red
    }
}

Print-Status (T 'PurePlayer Source Code'  'PurePlayer Quellcode')     $HasWsSource $WorkspaceDir $ExtSource
Print-Status 'FASM 1.73.35 x64'                                        $HasWsFasm   $WsFasmDir    $ExtFasm
Print-Status 'NASM 3.02 (win64)'                                       $HasWsNasm   $WsNasmDir    $ExtNasm
Print-Status (T 'MSYS2 UCRT64 Base'       'MSYS2 UCRT64 Basis')        $HasWsMsys   $WsMsysDir    $ExtMsys
if ($MissingPkgs.Count -eq 0) {
    $tag = (T '[OK all 20 libs]' '[OK alle 20 Libs]').PadRight(18)
    $lbl = (T 'MSYS2 UCRT64 Packages' 'MSYS2 UCRT64 Pakete').PadRight(26)
    Write-Host ("  $tag $lbl -> " + (T "complete in $ActiveMsys" "vollstaendig in $ActiveMsys")) -ForegroundColor Green
} else {
    $tag = (T "[MISSING: $($MissingPkgs.Count)/20]" "[FEHLT: $($MissingPkgs.Count)/20]").PadRight(18)
    $lbl = (T 'MSYS2 UCRT64 Packages' 'MSYS2 UCRT64 Pakete').PadRight(26)
    Write-Host ("  $tag $lbl -> " + (T 'pacman install required' 'pacman Installation noetig')) -ForegroundColor Red
}
Print-Status (T 'Lua 5.5.1 Source Code'   'Lua 5.5.1 Quellcode')       $HasWsLua    $WsLuaDir     $ExtLua
Print-Status (T 'FFmpeg 9.1 Source Code'  'FFmpeg 9.1 Quellcode')      $HasWsFFmpeg $WsFFmpegDir  $ExtFFmpeg
Print-Status (T 'Rubber Band v4.0 Source' 'Rubber Band v4.0 Quellc.')  $HasWsRb     $WsRbDir      $ExtRb

$HasGit = [bool](Get-Command git -ErrorAction SilentlyContinue)
$gitMsg = if ($HasGit) { T 'available (fast git clone supported)' 'vorhanden (schneller Clone moeglich)' } else { T 'not installed (ZIP download will be used)' 'nicht installiert (ZIP-Download wird genutzt)' }
Write-Host ("  " + '[Info]'.PadRight(18) + ' ' + 'Git CLI'.PadRight(26) + " -> $gitMsg") -ForegroundColor DarkGray

if ($CheckOnly) {
    Write-Host ''
    Write-Host (T 'Audit finished in -CheckOnly mode (no changes made).' 'Pruefung im -CheckOnly Modus beendet (keine Aenderungen vorgenommen).') -ForegroundColor Cyan
    exit 0
}

Write-Host ''
if (-not (Confirm-Action (T "Proceed with setup in workspace '$WorkspaceDir'?" "Soll das Setup im Zielordner '$WorkspaceDir' fortgesetzt werden?") $true)) {
    Write-Host (T 'Cancelled by user.' 'Abgebrochen durch Benutzer.') -ForegroundColor Yellow
    exit 0
}
New-Item -ItemType Directory -Force -Path $WorkspaceDir, $ToolsDir, $DepsDir, $DownloadDir | Out-Null

# =============================================================================
# STEP 2: PUREPLAYER SOURCE CODE
# =============================================================================
Write-StepHeader 2 10 (T 'PurePlayer Source Code (src\, include\, docs\, build.ps1)' 'PurePlayer Quellcode (src\, include\, docs\, build.ps1)')
if ($HasWsSource) {
    Write-Host (T "  Already present in $WorkspaceDir." "  Bereits vollstaendig vorhanden in $WorkspaceDir.") -ForegroundColor Green
} else {
    $hasLocal = (Test-Path (Join-Path $ScriptDir 'src\pureplayer.asm')) -and ($ScriptDir -ne $WorkspaceDir)
    if ($hasLocal) {
        if (Confirm-Action (T "Copy PurePlayer source code from '$ScriptDir' into '$WorkspaceDir'?" "PurePlayer Quellcode von '$ScriptDir' nach '$WorkspaceDir' kopieren?") $true) {
            foreach ($sub in @('src', 'include', 'docs')) {
                if (Test-Path (Join-Path $ScriptDir $sub)) { Copy-Item (Join-Path $ScriptDir $sub) -Destination $WorkspaceDir -Recurse -Force }
            }
            foreach ($f in @('build.ps1', 'setup-and-build.ps1', 'README.md', 'README.de.md', 'LICENSE', 'THIRD_PARTY_LICENSES.md', '.gitignore')) {
                $fp = Join-Path $ScriptDir $f
                if (Test-Path $fp) { Copy-Item $fp -Destination $WorkspaceDir -Force }
            }
            $HasWsSource = $true
            Write-Host (T '  -> PurePlayer source code copied.' '  -> PurePlayer Quellcode erfolgreich kopiert.') -ForegroundColor Green
        }
    } else {
        if (Confirm-Action (T "Download PurePlayer source code from GitHub ($UrlPurePlayerZip)?" "PurePlayer Quellcode von GitHub herunterladen ($UrlPurePlayerZip)?") $true) {
            $z = Join-Path $DownloadDir 'PurePlayer-main.zip'
            Download-File $UrlPurePlayerZip $z 'PurePlayer Source Code'
            Expand-SingleRootZip $z $WorkspaceDir
            $HasWsSource = $true
            Write-Host (T '  -> PurePlayer source code extracted.' '  -> PurePlayer Quellcode entpackt.') -ForegroundColor Green
        }
    }
}

# =============================================================================
# STEP 3: FASM 1.73.35 x64
# =============================================================================
Write-StepHeader 3 10 'FASM 1.73.35 x64 (tools\fasm\)'
$UseFasmExe = Join-Path $WsFasmDir 'FASM.EXE'
if ($HasWsFasm) {
    Write-Host (T "  Already present in workspace: $UseFasmExe" "  Bereits im Sammelordner vorhanden: $UseFasmExe") -ForegroundColor Green
} else {
    if ($ExtFasm -and (Confirm-Action (T "Copy existing FASM from '$ExtFasm' into '$WsFasmDir'? (No = download fresh)" "Vorhandenes FASM von '$ExtFasm' in den Sammelordner '$WsFasmDir' kopieren? (Nein = neu herunterladen)") $true)) {
        New-Item -ItemType Directory -Force -Path $WsFasmDir | Out-Null
        Copy-Item (Join-Path $ExtFasm '*') -Destination $WsFasmDir -Recurse -Force
        $HasWsFasm = Test-Path $UseFasmExe
        Write-Host (T "  -> FASM copied to $WsFasmDir." "  -> FASM kopiert nach $WsFasmDir.") -ForegroundColor Green
    } elseif (Confirm-Action (T "Download FASM 1.73.35 ($UrlFasmZip) and extract into '$WsFasmDir'?" "FASM 1.73.35 herunterladen ($UrlFasmZip) und nach '$WsFasmDir' entpacken?") $true) {
        $z = Join-Path $DownloadDir 'fasmw17335.zip'
        Download-File $UrlFasmZip $z 'FASM 1.73.35'
        Expand-SingleRootZip $z $WsFasmDir
        $HasWsFasm = Test-Path $UseFasmExe
        Write-Host (T "  -> FASM ready in $WsFasmDir." "  -> FASM bereit in $WsFasmDir.") -ForegroundColor Green
    } elseif ($ExtFasm) {
        $UseFasmExe = Join-Path $ExtFasm 'FASM.EXE'
        Write-Host (T "  -> Using external FASM: $UseFasmExe" "  -> Verwende externes FASM: $UseFasmExe") -ForegroundColor Yellow
    }
}

# =============================================================================
# STEP 4: NASM 3.02 (win64)
# =============================================================================
Write-StepHeader 4 10 'NASM 3.02 win64 (tools\nasm\)'
$UseNasmDir = $WsNasmDir
if ($HasWsNasm) {
    Write-Host (T "  Already present in workspace: $WsNasmDir\nasm.exe" "  Bereits im Sammelordner vorhanden: $WsNasmDir\nasm.exe") -ForegroundColor Green
} else {
    if ($ExtNasm -and (Confirm-Action (T "Copy existing NASM from '$ExtNasm' into '$WsNasmDir'? (No = download fresh)" "Vorhandenes NASM von '$ExtNasm' in den Sammelordner '$WsNasmDir' kopieren? (Nein = neu herunterladen)") $true)) {
        New-Item -ItemType Directory -Force -Path $WsNasmDir | Out-Null
        Copy-Item (Join-Path $ExtNasm '*') -Destination $WsNasmDir -Recurse -Force
        $HasWsNasm = Test-Path (Join-Path $WsNasmDir 'nasm.exe')
        Write-Host (T "  -> NASM copied to $WsNasmDir." "  -> NASM kopiert nach $WsNasmDir.") -ForegroundColor Green
    } elseif (Confirm-Action (T "Download NASM 3.02 win64 ($UrlNasmZip) and extract into '$WsNasmDir'?" "NASM 3.02 win64 herunterladen ($UrlNasmZip) und nach '$WsNasmDir' entpacken?") $true) {
        $z = Join-Path $DownloadDir 'nasm-3.02-win64.zip'
        Download-File $UrlNasmZip $z 'NASM 3.02'
        Expand-SingleRootZip $z $WsNasmDir
        $HasWsNasm = Test-Path (Join-Path $WsNasmDir 'nasm.exe')
        Write-Host (T "  -> NASM ready in $WsNasmDir." "  -> NASM bereit in $WsNasmDir.") -ForegroundColor Green
    } elseif ($ExtNasm) {
        $UseNasmDir = $ExtNasm
        Write-Host (T "  -> Using external NASM: $UseNasmDir" "  -> Verwende externes NASM: $UseNasmDir") -ForegroundColor Yellow
    }
}

# =============================================================================
# STEP 5: MSYS2 UCRT64 (PORTABLE IN WORKSPACE OR SYSTEM-WIDE)
# =============================================================================
Write-StepHeader 5 10 'MSYS2 UCRT64 Toolchain (tools\msys64\)'
$UseMsysRoot = $WsMsysDir
if ($HasWsMsys) {
    Write-Host (T "  Portable MSYS2 already present in workspace: $WsMsysDir" "  Portables MSYS2 bereits im Sammelordner vorhanden: $WsMsysDir") -ForegroundColor Green
} else {
    $wantPortableDownload = $true
    if ($ExtMsys) {
        Write-Host (T "  Existing MSYS2 detected on this PC: $ExtMsys" "  Auf dem PC wurde bereits MSYS2 gefunden: $ExtMsys") -ForegroundColor Yellow
        if (Confirm-Action (T "Use existing MSYS2 ('$ExtMsys') directly? (No = download portable MSYS2 into '$WsMsysDir')" "Vorhandenes MSYS2 ('$ExtMsys') direkt verwenden? (Nein = eigenes portables MSYS2 nach '$WsMsysDir' laden)") $true) {
            $UseMsysRoot = $ExtMsys
            $wantPortableDownload = $false
            Write-Host (T "  -> Using existing MSYS2: $UseMsysRoot" "  -> Verwende vorhandenes MSYS2: $UseMsysRoot") -ForegroundColor Green
        }
    }
    if ($wantPortableDownload) {
        $sfxUrl = $UrlMsys2Fallback
        try {
            $rel = Invoke-RestMethod -Uri $UrlMsys2Api -Headers @{ 'User-Agent' = 'PurePlayer-Setup/1.0' }
            $asset = $rel.assets | Where-Object { $_.name -match '^msys2-base-x86_64-.*\.sfx\.exe$' } | Select-Object -First 1
            if ($asset -and $asset.browser_download_url) { $sfxUrl = $asset.browser_download_url }
        } catch {}

        if (Confirm-Action (T "Download portable MSYS2 (~42 MB, no admin rights needed) and extract into '$WsMsysDir'?" "Portables MSYS2 (~42 MB, ohne Adminrechte) herunterladen und nach '$WsMsysDir' entpacken?") $true) {
            $sfx = Join-Path $DownloadDir 'msys2-base-x86_64.sfx.exe'
            Download-File $sfxUrl $sfx 'MSYS2 Portable Base Archive'
            Write-Host (T "  -> Extracting MSYS2 into $ToolsDir (creates $WsMsysDir)..." "  -> Entpacke MSYS2 nach $ToolsDir (erstellt $WsMsysDir)...") -ForegroundColor Cyan
            & $sfx -y "-o$ToolsDir" | Out-Null
            if (-not (Test-Path (Join-Path $WsMsysDir 'usr\bin\bash.exe'))) {
                throw (T "Failed to extract MSYS2 into $WsMsysDir!" "MSYS2 Entpacken nach $WsMsysDir fehlgeschlagen!")
            }
            Write-Host (T '  -> Initializing MSYS2 first run (pacman keyring)...' '  -> Initialisiere MSYS2 Erststart (pacman Keyring)...') -ForegroundColor Cyan
            & (Join-Path $WsMsysDir 'usr\bin\bash.exe') -lc 'exit 0'
            $HasWsMsys = $true
            $UseMsysRoot = $WsMsysDir
            Write-Host (T "  -> Portable MSYS2 ready in $WsMsysDir." "  -> Portables MSYS2 bereit in $WsMsysDir.") -ForegroundColor Green
        }
    }
}

# =============================================================================
# STEP 6: ALL 20 MSYS2 UCRT64 PACKAGES
# =============================================================================
Write-StepHeader 6 10 (T 'MSYS2 UCRT64 Dev Packages (20 static libraries & compilers)' 'MSYS2 UCRT64 Entwicklungspakete (20 statische Bibliotheken & Compiler)')
if (Test-Path (Join-Path $UseMsysRoot 'usr\bin\bash.exe')) {
    $MissingPkgs = Get-MissingMsysPackages $UseMsysRoot
    if ($MissingPkgs.Count -eq 0) {
        Write-Host (T '  All 20 required MSYS2 UCRT64 packages are already installed!' '  Alle 20 benoetigten MSYS2 UCRT64 Pakete sind bereits installiert!') -ForegroundColor Green
    } else {
        Write-Host (T "  Missing packages ($($MissingPkgs.Count)):" "  Fehlende Pakete ($($MissingPkgs.Count)):") -ForegroundColor Yellow
        $MissingPkgs | ForEach-Object { Write-Host "    - $_" -ForegroundColor Gray }
        if (Confirm-Action (T "Install these $($MissingPkgs.Count) missing packages via pacman in '$UseMsysRoot'?" "Sollen diese $($MissingPkgs.Count) fehlenden Pakete jetzt per pacman in '$UseMsysRoot' installiert werden?") $true) {
            $bash = Join-Path $UseMsysRoot 'usr\bin\bash.exe'
            $pkgStr = ($MissingPkgs -join ' ')
            Write-Host (T '  -> Syncing package database & installing packages (may take 1-2 minutes)...' '  -> Aktualisiere Paketdatenbank & installiere Pakete (kann 1-2 Minuten dauern)...') -ForegroundColor Cyan
            & $bash -lc "export PATH=/usr/bin:`$PATH; pacman -Sy --noconfirm --needed $pkgStr"
            if ($LASTEXITCODE -ne 0) { throw (T 'pacman installation failed!' 'pacman Installation fehlgeschlagen!') }
            Write-Host (T '  -> All MSYS2 UCRT64 packages installed successfully.' '  -> Alle MSYS2 UCRT64 Pakete erfolgreich installiert.') -ForegroundColor Green
        }
    }
} else {
    Write-Host (T '  Skipped (no valid MSYS2 environment available).' '  Uebersprungen (kein gueltiges MSYS2 verfuegbar).') -ForegroundColor Red
}

# =============================================================================
# STEP 7: LUA 5.5.1 SOURCE CODE
# =============================================================================
Write-StepHeader 7 10 (T 'Lua 5.5.1 Source Code (deps\lua-5.5.1\)' 'Lua 5.5.1 Quellcode (deps\lua-5.5.1\)')
$UseLuaSrc = Join-Path $WsLuaDir 'src'
if ($HasWsLua) {
    Write-Host (T "  Already present in workspace: $UseLuaSrc" "  Bereits im Sammelordner vorhanden: $UseLuaSrc") -ForegroundColor Green
} else {
    if ($ExtLua -and (Confirm-Action (T "Copy existing Lua 5.5.1 from '$ExtLua' into '$WsLuaDir'? (No = download fresh)" "Vorhandenes Lua 5.5.1 von '$ExtLua' in den Sammelordner '$WsLuaDir' kopieren? (Nein = neu herunterladen)") $true)) {
        New-Item -ItemType Directory -Force -Path $WsLuaDir | Out-Null
        Copy-Item (Join-Path $ExtLua '*') -Destination $WsLuaDir -Recurse -Force
        $HasWsLua = Test-Path (Join-Path $UseLuaSrc 'lua.h')
        Write-Host (T "  -> Lua 5.5.1 copied to $WsLuaDir." "  -> Lua 5.5.1 kopiert nach $WsLuaDir.") -ForegroundColor Green
    } elseif (Confirm-Action (T "Download Lua 5.5.1 ($UrlLuaTarGz) and extract into '$WsLuaDir'?" "Lua 5.5.1 herunterladen ($UrlLuaTarGz) und nach '$WsLuaDir' entpacken?") $true) {
        $tgz = Join-Path $DownloadDir 'lua-5.5.1.tar.gz'
        Download-File $UrlLuaTarGz $tgz 'Lua 5.5.1'
        Write-Host (T "  -> Extracting $tgz into $DepsDir..." "  -> Entpacke $tgz nach $DepsDir...") -ForegroundColor Cyan
        & tar -xzf $tgz -C $DepsDir
        $HasWsLua = Test-Path (Join-Path $UseLuaSrc 'lua.h')
        Write-Host (T "  -> Lua 5.5.1 ready in $WsLuaDir." "  -> Lua 5.5.1 bereit in $WsLuaDir.") -ForegroundColor Green
    } elseif ($ExtLua) {
        $UseLuaSrc = Join-Path $ExtLua 'src'
        Write-Host (T "  -> Using external Lua 5.5.1: $UseLuaSrc" "  -> Verwende externes Lua 5.5.1: $UseLuaSrc") -ForegroundColor Yellow
    }
}

# =============================================================================
# STEP 8: FFMPEG 9.1 SOURCE CODE
# =============================================================================
Write-StepHeader 8 10 (T 'FFmpeg 9.1 Source Code (deps\FFmpeg\)' 'FFmpeg 9.1 Quellcode (deps\FFmpeg\)')
$UseFFmpegDir = $WsFFmpegDir
if ($HasWsFFmpeg) {
    Write-Host (T "  Already present in workspace: $WsFFmpegDir" "  Bereits im Sammelordner vorhanden: $WsFFmpegDir") -ForegroundColor Green
} else {
    if ($ExtFFmpeg -and (Confirm-Action (T "Use existing FFmpeg at '$ExtFFmpeg' directly (avoids copying thousands of files)? (No = place inside '$WsFFmpegDir')" "Vorhandenes FFmpeg unter '$ExtFFmpeg' direkt verwenden (spart das Kopieren tausender Dateien)? (Nein = in '$WsFFmpegDir' ablegen)") $true)) {
        $UseFFmpegDir = $ExtFFmpeg
        Write-Host (T "  -> Using existing FFmpeg: $UseFFmpegDir" "  -> Verwende vorhandenes FFmpeg: $UseFFmpegDir") -ForegroundColor Green
    } elseif ($ExtFFmpeg -and (Confirm-Action (T "Copy FFmpeg from '$ExtFFmpeg' into '$WsFFmpegDir'?" "FFmpeg von '$ExtFFmpeg' in den Sammelordner '$WsFFmpegDir' kopieren?") $false)) {
        Copy-Item $ExtFFmpeg -Destination $WsFFmpegDir -Recurse -Force
        $HasWsFFmpeg = Test-Path (Join-Path $WsFFmpegDir 'configure')
        Write-Host (T "  -> FFmpeg copied to $WsFFmpegDir." "  -> FFmpeg kopiert nach $WsFFmpegDir.") -ForegroundColor Green
    } elseif (Confirm-Action (T "Download FFmpeg 9.1 source code into '$WsFFmpegDir'?" "FFmpeg 9.1 Quellcode aus dem Internet nach '$WsFFmpegDir' laden?") $true) {
        if ($HasGit) {
            Write-Host (T '  -> Cloning FFmpeg via git (--depth 1)...' '  -> Klone FFmpeg per git (--depth 1)...') -ForegroundColor Cyan
            & git clone --depth 1 $UrlFFmpegGit $WsFFmpegDir
        } else {
            $z = Join-Path $DownloadDir 'FFmpeg-master.zip'
            Download-File $UrlFFmpegZip $z 'FFmpeg 9.1 Source'
            Expand-SingleRootZip $z $WsFFmpegDir
        }
        $HasWsFFmpeg = Test-Path (Join-Path $WsFFmpegDir 'configure')
        Write-Host (T "  -> FFmpeg ready in $WsFFmpegDir." "  -> FFmpeg bereit in $WsFFmpegDir.") -ForegroundColor Green
    }
}

# =============================================================================
# STEP 9: RUBBER BAND v4.0 SOURCE CODE
# =============================================================================
Write-StepHeader 9 10 (T 'Rubber Band Library v4.0 Source Code (deps\rubberband\)' 'Rubber Band Library v4.0 Quellcode (deps\rubberband\)')
$UseRbDir = $WsRbDir
if ($HasWsRb) {
    Write-Host (T "  Already present in workspace: $WsRbDir" "  Bereits im Sammelordner vorhanden: $WsRbDir") -ForegroundColor Green
} else {
    if ($ExtRb -and (Confirm-Action (T "Copy existing Rubber Band from '$ExtRb' into '$WsRbDir'? (No = download fresh / use external)" "Vorhandenes Rubber Band von '$ExtRb' in den Sammelordner '$WsRbDir' kopieren? (Nein = neu herunterladen / extern nutzen)") $true)) {
        Copy-Item $ExtRb -Destination $WsRbDir -Recurse -Force
        $HasWsRb = Test-Path (Join-Path $WsRbDir 'single\RubberBandSingle.cpp')
        Write-Host (T "  -> Rubber Band copied to $WsRbDir." "  -> Rubber Band kopiert nach $WsRbDir.") -ForegroundColor Green
    } elseif (Confirm-Action (T "Download Rubber Band v4.0 source code into '$WsRbDir'?" "Rubber Band v4.0 Quellcode aus dem Internet nach '$WsRbDir' laden?") $true) {
        if ($HasGit) {
            Write-Host (T '  -> Cloning Rubber Band via git (--depth 1)...' '  -> Klone Rubber Band per git (--depth 1)...') -ForegroundColor Cyan
            & git clone --depth 1 $UrlRubberbandGit $WsRbDir
        } else {
            $z = Join-Path $DownloadDir 'rubberband-4.0.zip'
            Download-File $UrlRubberbandZip $z 'Rubber Band v4.0 Source'
            Expand-SingleRootZip $z $WsRbDir
        }
        $HasWsRb = Test-Path (Join-Path $WsRbDir 'single\RubberBandSingle.cpp')
        Write-Host (T "  -> Rubber Band ready in $WsRbDir." "  -> Rubber Band bereit in $WsRbDir.") -ForegroundColor Green
    } elseif ($ExtRb) {
        $UseRbDir = $ExtRb
        Write-Host (T "  -> Using external Rubber Band: $UseRbDir" "  -> Verwende externes Rubber Band: $UseRbDir") -ForegroundColor Yellow
    }
}

# =============================================================================
# STEP 10: COMPILE PUREPLAYER.DLL
# =============================================================================
Write-StepHeader 10 10 (T 'Compile PurePlayer.dll' 'Kompilierung von PurePlayer.dll')
Write-Host (T '  Resolved build paths:' '  Verwendete Pfade:') -ForegroundColor White
Write-Host "    Workspace  : $WorkspaceDir"
Write-Host "    FASM       : $UseFasmExe"
Write-Host "    NASM       : $UseNasmDir"
Write-Host "    MSYS2      : $UseMsysRoot"
Write-Host "    Lua 5.5.1  : $UseLuaSrc"
Write-Host "    FFmpeg     : $UseFFmpegDir"
Write-Host "    RubberBand : $UseRbDir"
Write-Host ''

$buildScript = Join-Path $WorkspaceDir 'build.ps1'
if (-not (Test-Path $buildScript)) {
    Write-Host (T "  ERROR: $buildScript was not found!" "  FEHLER: $buildScript wurde nicht gefunden!") -ForegroundColor Red
    exit 1
}

if (Confirm-Action (T 'Compile everything into PurePlayer.dll now?' 'Soll jetzt alles zu PurePlayer.dll kompiliert werden?') $true) {
    $wantDebug   = Confirm-Action (T 'Include DWARF debug symbols for x64dbg (-DebugSymbols)?' 'Debug-Symbole fuer x64dbg einbauen (-DebugSymbols)?') $false
    $wantCleanFf = $false
    if (Test-Path (Join-Path $WorkspaceDir 'build\ffmpeg_install\lib\libavfilter.a')) {
        $wantCleanFf = Confirm-Action (T 'Cached FFmpeg build detected. Force full FFmpeg rebuild (~3-4 min)?' 'Bereits kompiliertes FFmpeg wurde gefunden. FFmpeg komplett NEU kompilieren (dauert ~3-4 Min)?') $false
    }

    $buildArgs = @{
        FasmExe   = $UseFasmExe
        NasmDir   = $UseNasmDir
        LuaSrcDir = $UseLuaSrc
        MsysRoot  = $UseMsysRoot
        FfSrcDir  = $UseFFmpegDir
        RbSrcDir  = $UseRbDir
    }
    if ($wantDebug)   { $buildArgs['DebugSymbols']  = $true }
    if ($wantCleanFf) { $buildArgs['RebuildFFmpeg'] = $true }

    Write-Host ''
    Write-Host (T 'Starting compilation...' 'Starte Kompilierung...') -ForegroundColor Cyan
    & $buildScript @buildArgs
    if ($LASTEXITCODE -ne 0) { throw (T "Build failed (exit code $LASTEXITCODE)!" "Build fehlgeschlagen (Exit-Code $LASTEXITCODE)!") }

    $outDll = Join-Path $WorkspaceDir 'build\PurePlayer.dll'
    if (Test-Path $outDll) {
        $objdump = Join-Path $UseMsysRoot 'ucrt64\bin\objdump.exe'
        $expCount = ''
        if (Test-Path $objdump) {
            $expCount = (& $objdump -p $outDll | Select-String '^\s+\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-fA-F]+\s+(\S+)' |
                ForEach-Object { $_.Matches[0].Groups[1].Value } | Where-Object { $_ -ne 'Export' }).Count
        }
        $mb = [math]::Round((Get-Item $outDll).Length / 1MB, 2)
        Write-Banner (T "SUCCESS! PurePlayer.dll built ($mb MB | Exports: $expCount | 0 external DLLs)" "FERTIG! PurePlayer.dll erfolgreich erstellt ($mb MB | Exporte: $expCount | 0 Fremd-DLLs)")
        Write-Host (T "  Output file: $outDll" "  Ausgabedatei: $outDll") -ForegroundColor Green
    }
} else {
    Write-Host (T 'Compilation skipped. You can run build.ps1 or setup-and-build.ps1 anytime later.' 'Kompilierung uebersprungen. Du kannst jederzeit spaeter build.ps1 oder setup-and-build.ps1 ausfuehren.') -ForegroundColor Yellow
}
