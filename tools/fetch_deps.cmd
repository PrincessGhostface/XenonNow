@echo off
rem Downloads the official mbedTLS 2.28.10 LTS release into deps\, checks its SHA-256 (from the release notes) and
rem applies tools\mbedtls-2.28.10-c89.patch. The patch only moves C99 declarations to the top of their function,
rem because the Xbox 360 SDK's C compiler is C89. 2.28 is needed for DTLS-SRTP (WebRTC media keys).
setlocal
set "ROOT=%~dp0.."
set "DEPS=%ROOT%\deps"
if not exist "%DEPS%" mkdir "%DEPS%"
set "ARCHIVE=%DEPS%\mbedtls-2.28.10.tar.bz2"
if not exist "%ARCHIVE%" curl -sSL -o "%ARCHIVE%" https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-2.28.10/mbedtls-2.28.10.tar.bz2
powershell -NoProfile -Command "if ((Get-FileHash '%ARCHIVE%').Hash -ne '19E5B81FDAC0FE22009B9E2BDCD52D7DCAFBF62BC67FC59CF0A76B5B5540D149') { Write-Error 'mbedTLS checksum mismatch'; exit 1 }"
if errorlevel 1 exit /b 1
if exist "%DEPS%\mbedtls-2.28.10" rmdir /s /q "%DEPS%\mbedtls-2.28.10"
"%SystemRoot%\System32\tar.exe" xjf "%ARCHIVE%" -C "%DEPS%"
if errorlevel 1 exit /b 1
git -C "%ROOT%" apply -p1 --directory=deps/mbedtls-2.28.10 tools/mbedtls-2.28.10-c89.patch
if errorlevel 1 (echo Applying the C89 patch failed & exit /b 1)
echo mbedTLS 2.28.10 in %DEPS%\mbedtls-2.28.10

rem FFmpeg 1.2 converted to C89 with Xbox 360 threading, from XBMC-360 at a fixed commit: only libraries\ffmpeg is
rem checked out. tools\build_ffmpeg.py builds it. LGPL-2.1 (CONFIG_GPL is off).
set "XBMC=%DEPS%\XBMC-360"
set "XBMC_COMMIT=20658be9228c7d433300e498f4fd5804a052a275"
if exist "%XBMC%\libraries\ffmpeg\libavcodec\h264.c" goto :ffmpeg_done
if exist "%XBMC%" rmdir /s /q "%XBMC%"
git init -q "%XBMC%"
git -C "%XBMC%" remote add origin https://github.com/brentdc-nz/XBMC-360.git
git -C "%XBMC%" sparse-checkout set --no-cone /libraries/ffmpeg/
git -C "%XBMC%" fetch -q --depth 1 --filter=blob:none origin %XBMC_COMMIT%
if errorlevel 1 exit /b 1
git -C "%XBMC%" -c advice.detachedHead=false checkout -q FETCH_HEAD
if errorlevel 1 exit /b 1
rem Places new pthreads on hardware threads 4 and 5, so FFmpeg's decoder threads run in parallel
git -C "%XBMC%" apply "%ROOT%\tools\xbmc360-pthreads-affinity.patch"
if errorlevel 1 (echo Applying the pthreads patch failed & exit /b 1)
rem Lets gfn360 hand out each H.264 picture as soon as it is decoded instead of holding it back for B-frames
git -C "%XBMC%" apply "%ROOT%\tools\xbmc360-h264-never-reorder.patch"
if errorlevel 1 (echo Applying the H.264 reorder patch failed & exit /b 1)
rem Hooks gfn360's VMX128 motion compensation (vmx\*.c, built by tools\build_ffmpeg.py) into FFmpeg
git -C "%XBMC%" apply "%ROOT%\tools\xbmc360-h264-vmx.patch"
if errorlevel 1 (echo Applying the H.264 VMX patch failed & exit /b 1)
:ffmpeg_done
echo FFmpeg 1.2 (XBMC-360 %XBMC_COMMIT:~0,8%) in %XBMC%\libraries\ffmpeg

rem libopus 1.5.2 from Xiph.org (BSD-3), checksum from downloads.xiph.org/releases/opus/SHA256SUMS.txt. Decodes the
rem stream's sound. tools\opus-1.5.2-c89.patch moves two C99 declarations; tools\build_opus.py builds it.
set "OPUS_ARCHIVE=%DEPS%\opus-1.5.2.tar.gz"
if exist "%DEPS%\opus-1.5.2\src\opus_decoder.c" goto :opus_done
if not exist "%OPUS_ARCHIVE%" curl -sSL -o "%OPUS_ARCHIVE%" https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz
powershell -NoProfile -Command "if ((Get-FileHash '%OPUS_ARCHIVE%').Hash -ne '65C1D2F78B9F2FB20082C38CBE47C951AD5839345876E46941612EE87F9A7CE1') { Write-Error 'Opus checksum mismatch'; exit 1 }"
if errorlevel 1 exit /b 1
"%SystemRoot%\System32\tar.exe" xzf "%OPUS_ARCHIVE%" -C "%DEPS%"
if errorlevel 1 exit /b 1
git -C "%ROOT%" apply -p1 --directory=deps/opus-1.5.2 tools/opus-1.5.2-c89.patch
if errorlevel 1 (echo Applying the Opus C89 patch failed & exit /b 1)
:opus_done
echo libopus 1.5.2 in %DEPS%\opus-1.5.2
