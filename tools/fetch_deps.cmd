@echo off
rem Downloads the official mbedTLS 2.16.12 release into deps\ (the last mbedTLS that compiles as C89, which the
rem Xbox 360 SDK's C compiler needs) and checks its SHA-256.
setlocal
set "DEPS=%~dp0..\deps"
if not exist "%DEPS%" mkdir "%DEPS%"
set "TGZ=%DEPS%\mbedtls-2.16.12.tar.gz"
if not exist "%TGZ%" curl -sSL -o "%TGZ%" https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/mbedtls-2.16.12.tar.gz
powershell -NoProfile -Command "if ((Get-FileHash '%TGZ%').Hash -ne '0AFB4A4CE5B771F2FB86DAEE786362FBE48285F05B73CD205F46A224EC031783') { Write-Error 'mbedTLS checksum mismatch'; exit 1 }"
if errorlevel 1 exit /b 1
tar xzf "%TGZ%" -C "%DEPS%"
echo mbedTLS 2.16.12 in %DEPS%\mbedtls-mbedtls-2.16.12
