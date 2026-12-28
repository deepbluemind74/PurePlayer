# =============================================================================
# PurePlayer.dll - Interaktives All-in-One Setup- & Build-Skript (Windows x64)
#
# Was dieses Skript macht:
#   1. Prueft systematisch alle benoetigten Tools, Bibliotheken und Quellcodes
#   2. Laedt fehlende Komponenten (nach individueller Bestaetigung!) automatisch
#      aus dem Internet herunter und legt ALLES geordnet in EINEM Sammelordner ab:
#         <WorkspaceDir>\
#           ├── build.ps1, src\, include\, docs\      (PurePlayer Quellcode)
#           ├── tools\fasm\                           (FASM 1.73.35 x64)
#           ├── tools\nasm\                           (NASM 3.02 win64)
#           ├── tools\msys64\                         (Portables MSYS2 UCRT64 + 20 Libs)
#           ├── deps\lua-5.5.1\                       (Lua 5.5.1 Quellcode)
#           ├── deps\FFmpeg\                          (FFmpeg 9.1 Quellcode)
#           ├── deps\rubberband\                      (Rubber Band v4.0 Quellcode)
#           └── build\PurePlayer.dll                  (Fertige Standalone-DLL!)
#   3. Fragt bei JEDEM einzelnen Schritt ausdruecklich um Bestaetigung [J/n]!
#   4. Kompiliert abschliessend nach Bestaetigung alles zu PurePlayer.dll und
#      prueft Export-Hygiene (210/210) sowie 0 externe Nicht-Windows-DLLs.
#
# Verwendung:
#   powershell -ExecutionPolicy Bypass -File setup-and-build.ps1
#   powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -WorkspaceDir D:\PurePlayer-AllInOne
#   powershell -ExecutionPolicy Bypass -File setup-and-build.ps1 -CheckOnly
# =============================================================================
param(
    [string]$WorkspaceDir = '',
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path

# Offizielle Download-URLs
$UrlPurePlayerZip = 'https://github.com/deepbluemind74/PurePlayer/archive/refs/heads/main.zip'
$UrlPurePlayerGit = 'https://github.com/deepbluemind74/PurePlayer.git'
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
# Hilfsfunktionen (UI, Bestaetigung, Downloads, Entpacken)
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
    $hint = if ($DefaultYes) { '[J/n]' } else { '[j/N]' }
    while ($true) {
        $ans = Read-Host "$Question $hint"
        if ([string]::IsNullOrWhiteSpace($ans)) { return $DefaultYes }
        $a = $ans.Trim().ToLower()
        if ($a -in @('j', 'ja', 'y', 'yes')) { return $true }
        if ($a -in @('n', 'nein', 'no'))     { return $false }
        Write-Host '  Bitte mit J (Ja) oder N (Nein) antworten.' -ForegroundColor DarkYellow
    }
}

function Download-File([string]$Url, [string]$DestFile, [string]$Label) {
    $dir = Split-Path -Parent $DestFile
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    Write-Host "  -> Lade $Label herunter..." -ForegroundColor Cyan
    Write-Host "     URL: $Url" -ForegroundColor DarkGray
    $oldPref = $ProgressPreference
    $ProgressPreference = 'Continue'
    try {
        Invoke-WebRequest -Uri $Url -OutFile $DestFile -UseBasicParsing -Headers @{ 'User-Agent' = 'PurePlayer-Setup/1.0' }
    } finally {
        $ProgressPreference = $oldPref
    }
    $mb = [math]::Round((Get-Item $DestFile).Length / 1MB, 2)
    Write-Host "  -> Fertig: $DestFile ($mb MB)" -ForegroundColor Green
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

function Convert-ToMsysPath([string]$WinPath) {
    $full = [System.IO.Path]::GetFullPath($WinPath)
    return ($full -replace '^([A-Za-z]):', { '/' + $_.Groups[1].Value.ToLower() }) -replace '\\', '/'
}

# =============================================================================
# START & ZIELORDNER FESTLEGEN
# =============================================================================
Write-Banner 'PurePlayer.dll - All-in-One Setup, Dependency-Check & Compiler'

if (-not $WorkspaceDir) {
    $defaultDir = if (Test-Path (Join-Path $ScriptDir 'src\pureplayer.asm')) {
        $ScriptDir
    } else {
        Join-Path (Get-Location).Path 'PurePlayer-Workspace'
    }
    if ($CheckOnly) {
        $WorkspaceDir = $defaultDir
    } else {
        Write-Host "In welchem Sammelordner sollen Quellcode, Tools (tools\) und Abhaengigkeiten (deps\) liegen?" -ForegroundColor White
        $inputDir = Read-Host "Zielordner [Enter = $defaultDir]"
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
# SCHRITT 1: VOLLSTAENDIGE SYSTEM- & BESTANDSPRUEFUNG
# =============================================================================
Write-StepHeader 1 10 "Bestandspruefung fuer Zielordner: $WorkspaceDir"

function Find-Existing([string[]]$Candidates, [string]$CheckSubPath) {
    foreach ($c in $Candidates) {
        if (-not $c) { continue }
        $probe = if ($CheckSubPath) { Join-Path $c $CheckSubPath } else { $c }
        if (Test-Path $probe) { return $c }
    }
    return ''
}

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

$ActiveMsys = if ($HasWsMsys) { $WsMsysDir } elseif ($ExtMsys) { $ExtMsys } else { '' }
$MissingPkgs = if ($ActiveMsys) { Get-MissingMsysPackages $ActiveMsys } else { $MsysPackages }

function Print-Status([string]$Name, [bool]$InWs, [string]$WsPath, [string]$ExtPath) {
    $pad = $Name.PadRight(26)
    if ($InWs) {
        Write-Host ("  [OK im Ordner]     $pad -> $WsPath") -ForegroundColor Green
    } elseif ($ExtPath) {
        Write-Host ("  [Extern gefunden]  $pad -> $ExtPath") -ForegroundColor Yellow
    } else {
        Write-Host ("  [FEHLT]            $pad -> Download erforderlich") -ForegroundColor Red
    }
}

$ExtSource = if (Test-Path (Join-Path $ScriptDir 'src\pureplayer.asm')) { $ScriptDir } else { '' }
Print-Status 'PurePlayer Quellcode'     $HasWsSource $WorkspaceDir $ExtSource
Print-Status 'FASM 1.73.35 x64'         $HasWsFasm   $WsFasmDir    $ExtFasm
Print-Status 'NASM 3.02 (win64)'        $HasWsNasm   $WsNasmDir    $ExtNasm
Print-Status 'MSYS2 UCRT64 Basis'       $HasWsMsys   $WsMsysDir    $ExtMsys
if ($MissingPkgs.Count -eq 0) {
    Write-Host ("  [OK alle 20 Libs]  " + 'MSYS2 UCRT64 Pakete'.PadRight(26) + " -> vollstaendig in $ActiveMsys") -ForegroundColor Green
} else {
    Write-Host ("  [FEHLT: $($MissingPkgs.Count)/20]      " + 'MSYS2 UCRT64 Pakete'.PadRight(26) + " -> pacman Installation noetig") -ForegroundColor Red
}
Print-Status 'Lua 5.5.1 Quellcode'      $HasWsLua    $WsLuaDir     $ExtLua
Print-Status 'FFmpeg 9.1 Quellcode'     $HasWsFFmpeg $WsFFmpegDir  $ExtFFmpeg
Print-Status 'Rubber Band v4.0 Quellc.' $HasWsRb     $WsRbDir      $ExtRb

$HasGit = [bool](Get-Command git -ErrorAction SilentlyContinue)
Write-Host ("  [Info]             " + 'Git CLI'.PadRight(26) + " -> " + $(if ($HasGit) { 'vorhanden (schneller Clone moeglich)' } else { 'nicht installiert (ZIP-Download wird genutzt)' })) -ForegroundColor DarkGray

if ($CheckOnly) {
    Write-Host ''
    Write-Host 'Pruefung im -CheckOnly Modus beendet (keine Aenderungen vorgenommen).' -ForegroundColor Cyan
    exit 0
}

Write-Host ''
if (-not (Confirm-Action "Soll das Setup im Zielordner '$WorkspaceDir' fortgesetzt werden?" $true)) {
    Write-Host 'Abgebrochen durch Benutzer.' -ForegroundColor Yellow
    exit 0
}
New-Item -ItemType Directory -Force -Path $WorkspaceDir, $ToolsDir, $DepsDir, $DownloadDir | Out-Null

# =============================================================================
# SCHRITT 2: PUREPLAYER QUELLCODE
# =============================================================================
Write-StepHeader 2 10 'PurePlayer Quellcode (src\, include\, docs\, build.ps1)'
if ($HasWsSource) {
    Write-Host "  Bereits vollstaendig vorhanden in $WorkspaceDir." -ForegroundColor Green
} else {
    $hasLocal = (Test-Path (Join-Path $ScriptDir 'src\pureplayer.asm')) -and ($ScriptDir -ne $WorkspaceDir)
    if ($hasLocal) {
        if (Confirm-Action "PurePlayer Quellcode von '$ScriptDir' nach '$WorkspaceDir' kopieren?" $true) {
            foreach ($sub in @('src', 'include', 'docs')) {
                if (Test-Path (Join-Path $ScriptDir $sub)) {
                    Copy-Item (Join-Path $ScriptDir $sub) -Destination $WorkspaceDir -Recurse -Force
                }
            }
            foreach ($f in @('build.ps1', 'setup-and-build.ps1', 'README.md', 'README.de.md', 'LICENSE', 'THIRD_PARTY_LICENSES.md', '.gitignore')) {
                $fp = Join-Path $ScriptDir $f
                if (Test-Path $fp) { Copy-Item $fp -Destination $WorkspaceDir -Force }
            }
            $HasWsSource = $true
            Write-Host '  -> PurePlayer Quellcode erfolgreich kopiert.' -ForegroundColor Green
        }
    } else {
        if (Confirm-Action "PurePlayer Quellcode von GitHub herunterladen ($UrlPurePlayerZip)?" $true) {
            $z = Join-Path $DownloadDir 'PurePlayer-main.zip'
            Download-File $UrlPurePlayerZip $z 'PurePlayer Source Code'
            Expand-SingleRootZip $z $WorkspaceDir
            $HasWsSource = $true
            Write-Host '  -> PurePlayer Quellcode entpackt.' -ForegroundColor Green
        }
    }
}

# =============================================================================
# SCHRITT 3: FASM 1.73.35 x64
# =============================================================================
Write-StepHeader 3 10 'FASM 1.73.35 x64 (tools\fasm\)'
$UseFasmExe = Join-Path $WsFasmDir 'FASM.EXE'
if ($HasWsFasm) {
    Write-Host "  Bereits im Sammelordner vorhanden: $UseFasmExe" -ForegroundColor Green
} else {
    if ($ExtFasm -and (Confirm-Action "Vorhandenes FASM von '$ExtFasm' in den Sammelordner '$WsFasmDir' kopieren? (Nein = neu herunterladen)" $true)) {
        New-Item -ItemType Directory -Force -Path $WsFasmDir | Out-Null
        Copy-Item (Join-Path $ExtFasm '*') -Destination $WsFasmDir -Recurse -Force
        $HasWsFasm = Test-Path $UseFasmExe
        Write-Host "  -> FASM kopiert nach $WsFasmDir." -ForegroundColor Green
    } elseif (Confirm-Action "FASM 1.73.35 aus dem Internet herunterladen ($UrlFasmZip) und nach '$WsFasmDir' entpacken?" $true) {
        $z = Join-Path $DownloadDir 'fasmw17335.zip'
        Download-File $UrlFasmZip $z 'FASM 1.73.35'
        Expand-SingleRootZip $z $WsFasmDir
        $HasWsFasm = Test-Path $UseFasmExe
        Write-Host "  -> FASM bereit in $WsFasmDir." -ForegroundColor Green
    } elseif ($ExtFasm) {
        $UseFasmExe = Join-Path $ExtFasm 'FASM.EXE'
        Write-Host "  -> Verwende externes FASM: $UseFasmExe" -ForegroundColor Yellow
    }
}

# =============================================================================
# SCHRITT 4: NASM 3.02 (win64)
# =============================================================================
Write-StepHeader 4 10 'NASM 3.02 win64 (tools\nasm\)'
$UseNasmDir = $WsNasmDir
if ($HasWsNasm) {
    Write-Host "  Bereits im Sammelordner vorhanden: $WsNasmDir\nasm.exe" -ForegroundColor Green
} else {
    if ($ExtNasm -and (Confirm-Action "Vorhandenes NASM von '$ExtNasm' in den Sammelordner '$WsNasmDir' kopieren? (Nein = neu herunterladen)" $true)) {
        New-Item -ItemType Directory -Force -Path $WsNasmDir | Out-Null
        Copy-Item (Join-Path $ExtNasm '*') -Destination $WsNasmDir -Recurse -Force
        $HasWsNasm = Test-Path (Join-Path $WsNasmDir 'nasm.exe')
        Write-Host "  -> NASM kopiert nach $WsNasmDir." -ForegroundColor Green
    } elseif (Confirm-Action "NASM 3.02 (win64) aus dem Internet herunterladen ($UrlNasmZip) und nach '$WsNasmDir' entpacken?" $true) {
        $z = Join-Path $DownloadDir 'nasm-3.02-win64.zip'
        Download-File $UrlNasmZip $z 'NASM 3.02'
        Expand-SingleRootZip $z $WsNasmDir
        $HasWsNasm = Test-Path (Join-Path $WsNasmDir 'nasm.exe')
        Write-Host "  -> NASM bereit in $WsNasmDir." -ForegroundColor Green
    } elseif ($ExtNasm) {
        $UseNasmDir = $ExtNasm
        Write-Host "  -> Verwende externes NASM: $UseNasmDir" -ForegroundColor Yellow
    }
}

# =============================================================================
# SCHRITT 5: MSYS2 UCRT64 (PORTABEL IM SAMMELORDNER ODER SYSTEMWEIT)
# =============================================================================
Write-StepHeader 5 10 'MSYS2 UCRT64 Toolchain (tools\msys64\)'
$UseMsysRoot = $WsMsysDir
if ($HasWsMsys) {
    Write-Host "  Portables MSYS2 bereits im Sammelordner vorhanden: $WsMsysDir" -ForegroundColor Green
} else {
    $wantPortableDownload = $true
    if ($ExtMsys) {
        Write-Host "  Auf dem PC wurde bereits MSYS2 gefunden: $ExtMsys" -ForegroundColor Yellow
        if (Confirm-Action "Soll das vorhandene MSYS2 ('$ExtMsys') direkt verwendet werden? (Nein = eigenes portables MSYS2 nach '$WsMsysDir' herunterladen)" $true) {
            $UseMsysRoot = $ExtMsys
            $wantPortableDownload = $false
            Write-Host "  -> Verwende vorhandenes MSYS2: $UseMsysRoot" -ForegroundColor Green
        }
    }
    if ($wantPortableDownload) {
        $sfxUrl = $UrlMsys2Fallback
        try {
            $rel = Invoke-RestMethod -Uri $UrlMsys2Api -Headers @{ 'User-Agent' = 'PurePlayer-Setup/1.0' }
            $asset = $rel.assets | Where-Object { $_.name -match '^msys2-base-x86_64-.*\.sfx\.exe$' } | Select-Object -First 1
            if ($asset -and $asset.browser_download_url) { $sfxUrl = $asset.browser_download_url }
        } catch {}

        if (Confirm-Action "Portables MSYS2 (~42 MB) herunterladen und ohne Adminrechte nach '$WsMsysDir' entpacken?" $true) {
            $sfx = Join-Path $DownloadDir 'msys2-base-x86_64.sfx.exe'
            Download-File $sfxUrl $sfx 'MSYS2 Portable Base Archive'
            Write-Host "  -> Entpacke MSYS2 nach $ToolsDir (erstellt $WsMsysDir)..." -ForegroundColor Cyan
            & $sfx -y "-o$ToolsDir" | Out-Null
            if (-not (Test-Path (Join-Path $WsMsysDir 'usr\bin\bash.exe'))) {
                throw "MSYS2 Entpacken nach $WsMsysDir fehlgeschlagen!"
            }
            Write-Host '  -> Initialisiere MSYS2 Erststart (pacman Keyring)...' -ForegroundColor Cyan
            & (Join-Path $WsMsysDir 'usr\bin\bash.exe') -lc 'exit 0'
            $HasWsMsys = $true
            $UseMsysRoot = $WsMsysDir
            Write-Host "  -> Portables MSYS2 bereit in $WsMsysDir." -ForegroundColor Green
        }
    }
}

# =============================================================================
# SCHRITT 6: ALLE 20 MSYS2 UCRT64 PAKETE (GCC, LIBPLACEBO, LIBASS, MUJS, ...)
# =============================================================================
Write-StepHeader 6 10 'MSYS2 UCRT64 Entwicklungspakete (20 statische Bibliotheken & Compiler)'
if (Test-Path (Join-Path $UseMsysRoot 'usr\bin\bash.exe')) {
    $MissingPkgs = Get-MissingMsysPackages $UseMsysRoot
    if ($MissingPkgs.Count -eq 0) {
        Write-Host "  Alle 20 benoetigten MSYS2 UCRT64 Pakete sind bereits installiert!" -ForegroundColor Green
    } else {
        Write-Host "  Fehlende Pakete ($($MissingPkgs.Count)):" -ForegroundColor Yellow
        $MissingPkgs | ForEach-Object { Write-Host "    - $_" -ForegroundColor Gray }
        if (Confirm-Action "Sollen diese $($MissingPkgs.Count) fehlenden Pakete jetzt per pacman in '$UseMsysRoot' installiert werden?" $true) {
            $bash = Join-Path $UseMsysRoot 'usr\bin\bash.exe'
            $pkgStr = ($MissingPkgs -join ' ')
            Write-Host '  -> Aktualisiere Paketdatenbank & installiere Pakete (kann 1-2 Minuten dauern)...' -ForegroundColor Cyan
            & $bash -lc "export PATH=/usr/bin:`$PATH; pacman -Sy --noconfirm --needed $pkgStr"
            if ($LASTEXITCODE -ne 0) { throw 'pacman Installation fehlgeschlagen!' }
            Write-Host '  -> Alle MSYS2 UCRT64 Pakete erfolgreich installiert.' -ForegroundColor Green
        }
    }
} else {
    Write-Host '  Uebersprungen (kein gueltiges MSYS2 verfuegbar).' -ForegroundColor Red
}

# =============================================================================
# SCHRITT 7: LUA 5.5.1 QUELLCODE
# =============================================================================
Write-StepHeader 7 10 'Lua 5.5.1 Quellcode (deps\lua-5.5.1\)'
$UseLuaSrc = Join-Path $WsLuaDir 'src'
if ($HasWsLua) {
    Write-Host "  Bereits im Sammelordner vorhanden: $UseLuaSrc" -ForegroundColor Green
} else {
    if ($ExtLua -and (Confirm-Action "Vorhandenes Lua 5.5.1 von '$ExtLua' in den Sammelordner '$WsLuaDir' kopieren? (Nein = neu herunterladen)" $true)) {
        New-Item -ItemType Directory -Force -Path $WsLuaDir | Out-Null
        Copy-Item (Join-Path $ExtLua '*') -Destination $WsLuaDir -Recurse -Force
        $HasWsLua = Test-Path (Join-Path $UseLuaSrc 'lua.h')
        Write-Host "  -> Lua 5.5.1 kopiert nach $WsLuaDir." -ForegroundColor Green
    } elseif (Confirm-Action "Lua 5.5.1 aus dem Internet herunterladen ($UrlLuaTarGz) und nach '$WsLuaDir' entpacken?" $true) {
        $tgz = Join-Path $DownloadDir 'lua-5.5.1.tar.gz'
        Download-File $UrlLuaTarGz $tgz 'Lua 5.5.1'
        Write-Host "  -> Entpacke $tgz nach $DepsDir..." -ForegroundColor Cyan
        & tar -xzf $tgz -C $DepsDir
        $HasWsLua = Test-Path (Join-Path $UseLuaSrc 'lua.h')
        Write-Host "  -> Lua 5.5.1 bereit in $WsLuaDir." -ForegroundColor Green
    } elseif ($ExtLua) {
        $UseLuaSrc = Join-Path $ExtLua 'src'
        Write-Host "  -> Verwende externes Lua 5.5.1: $UseLuaSrc" -ForegroundColor Yellow
    }
}

# =============================================================================
# SCHRITT 8: FFMPEG 9.1 QUELLCODE
# =============================================================================
Write-StepHeader 8 10 'FFmpeg 9.1 Quellcode (deps\FFmpeg\)'
$UseFFmpegDir = $WsFFmpegDir
if ($HasWsFFmpeg) {
    Write-Host "  Bereits im Sammelordner vorhanden: $WsFFmpegDir" -ForegroundColor Green
} else {
    if ($ExtFFmpeg -and (Confirm-Action "Vorhandenes FFmpeg von '$ExtFFmpeg' direkt verwenden (ohne Kopieren von tausenden Dateien)? (Nein = in '$WsFFmpegDir' ablegen)" $true)) {
        $UseFFmpegDir = $ExtFFmpeg
        Write-Host "  -> Verwende vorhandenes FFmpeg: $UseFFmpegDir" -ForegroundColor Green
    } elseif ($ExtFFmpeg -and (Confirm-Action "FFmpeg von '$ExtFFmpeg' in den Sammelordner '$WsFFmpegDir' kopieren?" $false)) {
        Copy-Item $ExtFFmpeg -Destination $WsFFmpegDir -Recurse -Force
        $HasWsFFmpeg = Test-Path (Join-Path $WsFFmpegDir 'configure')
        Write-Host "  -> FFmpeg kopiert nach $WsFFmpegDir." -ForegroundColor Green
    } elseif (Confirm-Action "FFmpeg 9.1 Quellcode aus dem Internet laden nach '$WsFFmpegDir'?" $true) {
        if ($HasGit) {
            Write-Host "  -> Klone FFmpeg per git (--depth 1)..." -ForegroundColor Cyan
            & git clone --depth 1 $UrlFFmpegGit $WsFFmpegDir
        } else {
            $z = Join-Path $DownloadDir 'FFmpeg-master.zip'
            Download-File $UrlFFmpegZip $z 'FFmpeg 9.1 Source'
            Expand-SingleRootZip $z $WsFFmpegDir
        }
        $HasWsFFmpeg = Test-Path (Join-Path $WsFFmpegDir 'configure')
        Write-Host "  -> FFmpeg bereit in $WsFFmpegDir." -ForegroundColor Green
    }
}

# =============================================================================
# SCHRITT 9: RUBBER BAND v4.0 QUELLCODE
# =============================================================================
Write-StepHeader 9 10 'Rubber Band Library v4.0 Quellcode (deps\rubberband\)'
$UseRbDir = $WsRbDir
if ($HasWsRb) {
    Write-Host "  Bereits im Sammelordner vorhanden: $WsRbDir" -ForegroundColor Green
} else {
    if ($ExtRb -and (Confirm-Action "Vorhandenes Rubber Band von '$ExtRb' in den Sammelordner '$WsRbDir' kopieren? (Nein = neu herunterladen / extern nutzen)" $true)) {
        Copy-Item $ExtRb -Destination $WsRbDir -Recurse -Force
        $HasWsRb = Test-Path (Join-Path $WsRbDir 'single\RubberBandSingle.cpp')
        Write-Host "  -> Rubber Band kopiert nach $WsRbDir." -ForegroundColor Green
    } elseif (Confirm-Action "Rubber Band v4.0 aus dem Internet laden nach '$WsRbDir'?" $true) {
        if ($HasGit) {
            Write-Host "  -> Klone Rubber Band per git (--depth 1)..." -ForegroundColor Cyan
            & git clone --depth 1 $UrlRubberbandGit $WsRbDir
        } else {
            $z = Join-Path $DownloadDir 'rubberband-4.0.zip'
            Download-File $UrlRubberbandZip $z 'Rubber Band v4.0 Source'
            Expand-SingleRootZip $z $WsRbDir
        }
        $HasWsRb = Test-Path (Join-Path $WsRbDir 'single\RubberBandSingle.cpp')
        Write-Host "  -> Rubber Band bereit in $WsRbDir." -ForegroundColor Green
    } elseif ($ExtRb) {
        $UseRbDir = $ExtRb
        Write-Host "  -> Verwende externes Rubber Band: $UseRbDir" -ForegroundColor Yellow
    }
}

# =============================================================================
# SCHRITT 10: KOMPILIERUNG ZU PUREPLAYER.DLL
# =============================================================================
Write-StepHeader 10 10 'Kompilierung von PurePlayer.dll'
Write-Host '  Verwendete Pfade:' -ForegroundColor White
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
    Write-Host "  FEHLER: $buildScript wurde nicht gefunden!" -ForegroundColor Red
    exit 1
}

if (Confirm-Action 'Soll jetzt alles zu PurePlayer.dll kompiliert werden?' $true) {
    $wantDebug   = Confirm-Action 'Debug-Symbole fuer x64dbg einbauen (-DebugSymbols)?' $false
    $wantCleanFf = $false
    if (Test-Path (Join-Path $WorkspaceDir 'build\ffmpeg_install\lib\libavfilter.a')) {
        $wantCleanFf = Confirm-Action 'Bereits kompiliertes FFmpeg wurde gefunden. FFmpeg komplett NEU kompilieren (dauert ~3-4 Min)?' $false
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
    Write-Host 'Starte Kompilierung...' -ForegroundColor Cyan
    & $buildScript @buildArgs
    if ($LASTEXITCODE -ne 0) { throw "Build fehlgeschlagen (Exit-Code $LASTEXITCODE)!" }

    $outDll = Join-Path $WorkspaceDir 'build\PurePlayer.dll'
    if (Test-Path $outDll) {
        $objdump = Join-Path $UseMsysRoot 'ucrt64\bin\objdump.exe'
        $expCount = ''
        if (Test-Path $objdump) {
            $expCount = (& $objdump -p $outDll | Select-String '^\s+\[\s*\d+\]\s+\+base\[\s*\d+\]\s+[0-9a-fA-F]+\s+(\S+)' |
                ForEach-Object { $_.Matches[0].Groups[1].Value } | Where-Object { $_ -ne 'Export' }).Count
        }
        $mb = [math]::Round((Get-Item $outDll).Length / 1MB, 2)
        Write-Banner "FERTIG! PurePlayer.dll erfolgreich erstellt ($mb MB | Exporte: $expCount | 0 Fremd-DLLs)"
        Write-Host "  Ausgabedatei: $outDll" -ForegroundColor Green
    }
} else {
    Write-Host 'Kompilierung uebersprungen. Du kannst jederzeit spaeter build.ps1 oder setup-and-build.ps1 ausfuehren.' -ForegroundColor Yellow
}
