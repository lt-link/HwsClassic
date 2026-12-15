@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Windows PowerShell 5.1 and .NET only. Keep all prior releases.
for %%I in ("%~dp0.") do set "HWS_ROOT=%%~fI"
rem Default: package, then refresh the sibling Git checkout.
set "HWS_SYNC_ONLY=0"
if /i "%~1"=="--sync-only" set "HWS_SYNC_ONLY=1"
if not "%~2"=="" goto usage
if not "%~1"=="" if "%HWS_SYNC_ONLY%"=="0" goto usage
for %%I in ("%HWS_ROOT%\..\github\HwsClassic") do set "HWS_GITHUB=%%~fI"
set "HWS_FILES="
set "HWS_VERSION="
set "HWS_STAGE="
where powershell.exe >nul 2>&1
if errorlevel 1 goto failed
for /f "tokens=2 delims==" %%V in ('findstr /b "PACKAGE_VERSION=" "%HWS_ROOT%\src\dkms.conf"') do set "HWS_VERSION=%%~V"
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; if ($env:HWS_VERSION -notmatch '^[0-9]+(\.[0-9]+)+$') {throw 'Bad DKMS version'}; $h=Get-Content -LiteralPath (Join-Path $env:HWS_ROOT 'src\classic.h'); if ($h -cnotcontains ('#define HWS_CLASSIC_VERSION '+[char]34+$env:HWS_VERSION+[char]34)) { throw 'classic.h and dkms.conf version mismatch' }"
if errorlevel 1 goto failed
if "%HWS_SYNC_ONLY%"=="1" (
 set "HWS_STAGE=%HWS_ROOT%"
 goto file_list
)
rem Date and time from a single local clock reading.
set "HWS_STAMP="
for /f %%T in ('powershell.exe -NoProfile -Command "Get-Date -Format yyyyMMdd-HHmmss"') do set "HWS_STAMP=%%T"
if not defined HWS_STAMP goto failed
set "HWS_OUT=%HWS_ROOT%\dist"
set "HWS_NAME=HwsClassic-%HWS_VERSION%-%HWS_STAMP:~0,8%"
if exist "%HWS_OUT%\%HWS_NAME%" goto dated
if exist "%HWS_OUT%\%HWS_NAME%.zip*" goto dated
goto stage
:dated
set "HWS_NAME=%HWS_NAME%-%HWS_STAMP:~9,6%"
:stage
set "HWS_STAGE=%HWS_OUT%\%HWS_NAME%"
set "HWS_ZIP=%HWS_STAGE%.zip"
if exist "%HWS_STAGE%" goto failed
if exist "%HWS_ZIP%*" goto failed
echo [HwsClassic] Staging "%HWS_STAGE%"
mkdir "%HWS_STAGE%"
if errorlevel 1 goto failed
for %%D in (scripts doc play tests src src\products src\products\ahd src\products\ahdX8 src\products\hws src\products\hwsuhdX1 src\products\HwsSDVideo) do (
 mkdir "%HWS_STAGE%\%%D"
 if errorlevel 1 goto failed
)
:file_list
rem Explicit list excludes logs, binaries, generated *.mod.c, backups and keys.
for %%F in (
 README.md quick_start.txt RelaseNote.txt COPYING make-package.bat doc\TEST_PLAN.md
 setup.sh build.sh load.sh test.sh install.sh dkms-install.sh repair.sh uninstall.sh Kylin-install.sh Kylin-uninstall.sh
 scripts\common.sh scripts\devices.sh scripts\check-environment.sh scripts\collect-log.sh
 scripts\hws-install.sh scripts\hws-dkms-install.sh scripts\hws-repair.sh scripts\hws-uninstall.sh
 scripts\hws-install-kylin.sh scripts\hws-install_Kylin.sh scripts\hws-uninstall_Kylin.sh scripts\kylin-load.sh
 tests\test-video.sh tests\test-camera.sh tests\test-audio.sh tests\test-all.sh tests\test-multiapp.sh play\play.sh play\play2.sh
 src\Makefile src\dkms.conf src\load.sh src\rmmod.sh src\classic.h src\classic_lifecycle.h src\classic_linein.h src\classic_linein_state.h src\classic_pci.c src\classic_novideo.c src\hws_compat.h src\hws_config.h src\classic_rate_types.h src\classic_rate.h src\classic_queue.h
 src\products\HwsSDVideo\hws.h src\products\HwsSDVideo\hws_video.c src\products\HwsSDVideo\sd_audio.h
 src\products\HwsSDVideo\sd_frames.h src\products\HwsSDVideo\sd_hw.h
) do (
 call :copy_file "%%F"
 if errorlevel 1 goto failed
)
for %%D in (ahd ahdX8 hws hwsuhdX1) do for %%F in (hws.h hws_video.c hws_reg.h) do (
 call :copy_file "src\products\%%D\%%F"
 if errorlevel 1 goto failed
)
if "%HWS_SYNC_ONLY%"=="1" goto sync_github
rem Write an LF manifest, then ZIP with Linux-compatible directory separators.
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; $root=$env:HWS_STAGE; $lines=foreach($f in (Get-ChildItem -LiteralPath $root -Recurse -File | Sort-Object FullName)) { if($f.Extension -eq '.sh' -or $f.Name -in 'Makefile','dkms.conf') { $b=[IO.File]::ReadAllBytes($f.FullName); if(($b -contains 13) -or ($b.Length -ge 3 -and $b[0] -eq 239 -and $b[1] -eq 187 -and $b[2] -eq 191)) { throw ('Expected LF without BOM: '+$f.FullName) } }; $rel=$f.FullName.Substring($root.Length+1).Replace('\','/'); [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes($f.FullName))).Replace('-','').ToLowerInvariant()+'  '+$rel }; [IO.File]::WriteAllText((Join-Path $root 'SHA256SUMS'),($lines -join [char]10)+[char]10,(New-Object Text.UTF8Encoding($false)))"
if errorlevel 1 goto failed
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.IO.Compression.FileSystem; $z=[IO.Compression.ZipFile]::Open($env:HWS_ZIP,'Create'); try { foreach ($f in (Get-ChildItem -LiteralPath $env:HWS_STAGE -File -Recurse | Sort-Object FullName)) { $rel=$f.FullName.Substring($env:HWS_OUT.Length+1).Replace('\','/'); [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($z,$f.FullName,$rel) } } finally { $z.Dispose() }; $p=$env:HWS_ZIP; $hash=[BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([IO.File]::ReadAllBytes($p))).Replace('-','').ToLowerInvariant(); [IO.File]::WriteAllText($p+'.sha256',$hash+'  '+[IO.Path]::GetFileName($p)+[char]10,(New-Object Text.UTF8Encoding($false)))"
if errorlevel 1 goto failed
echo [HwsClassic] Folder: "%HWS_STAGE%"
echo [HwsClassic] Archive: "%HWS_ZIP%"
echo [HwsClassic] SHA256: "%HWS_ZIP%.sha256"

:sync_github
rem Standalone releases can still package without the sibling Git workspace.
if not exist "%HWS_GITHUB%\.git" (
 echo [HwsClassic] Git sync skipped: no checkout at "%HWS_GITHUB%".
 if "%HWS_SYNC_ONLY%"=="1" exit /b 1
 if exist "%HWS_ROOT%\..\github\" exit /b 1
 exit /b 0
)
echo [HwsClassic] Updating local working copy "%HWS_GITHUB%"
rem Validate destinations first. Never mirror, delete, stage, commit or push.
powershell.exe -NoProfile -Command ^
 "$ErrorActionPreference='Stop'; $root=$env:HWS_GITHUB; $files=$env:HWS_FILES.Trim().Split(' '); $changed=0;" ^
 "foreach($part in @((Split-Path $root),$root)) { if ((Get-Item -Force -LiteralPath $part).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw ('Linked directory: '+$part)} };" ^
 " $sha=[Security.Cryptography.SHA256]::Create(); function FileHash($path) { [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($path))) };" ^
 "$plan=foreach($rel in $files) {" ^
 "  if($rel -notmatch '^[a-zA-Z0-9_.\\-]+$' -or $rel.Contains('..') -or [IO.Path]::IsPathRooted($rel)) {throw ('Invalid path: '+$rel)};" ^
 "  $src=Join-Path $env:HWS_STAGE $rel; $dst=$root;" ^
 "  foreach($part in $rel.Split('\')) { $dst=Join-Path $dst $part; if(Test-Path -LiteralPath $dst) { if((Get-Item -Force -LiteralPath $dst).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw ('Linked destination: '+$dst)} } };" ^
 "  if([IO.Directory]::Exists($dst)) {throw ('Expected file: '+$dst)};" ^
 "  $hash=(FileHash $src);" ^
 "  if(![IO.File]::Exists($dst) -or (FileHash $dst) -ne $hash) { [pscustomobject]@{Src=$src;Dst=$dst;Hash=$hash} }" ^
 "}; foreach($item in $plan) { [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($item.Dst)); [IO.File]::Copy($item.Src,$item.Dst,$true);" ^
 "  if((FileHash $item.Dst) -ne $item.Hash) {throw ('Copy verification failed: '+$item.Dst)}; $changed++ };" ^
 "Write-Host ('[HwsClassic] Git working copy: '+$files.Count+' checked, '+$changed+' updated. No Git operations performed.')"
if errorlevel 1 goto sync_failed
exit /b 0

:sync_failed
echo [HwsClassic] Local Git sync failed. Check the destination and rerun with --sync-only.
exit /b 1

:usage
echo Usage: make-package.bat [--sync-only]
exit /b 2

:copy_file
if not exist "%HWS_ROOT%\%~1" (
 echo [HwsClassic] Missing %~1
 exit /b 1
)
set "HWS_FILES=%HWS_FILES% %~1"
if "%HWS_SYNC_ONLY%"=="1" exit /b 0
copy /b "%HWS_ROOT%\%~1" "%HWS_STAGE%\%~1" >nul
exit /b %errorlevel%

:failed
echo [HwsClassic] Packaging failed. Existing releases and any incomplete staging files are retained.
exit /b 1
