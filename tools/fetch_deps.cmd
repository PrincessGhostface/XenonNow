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
