@echo off
rem Builds gfn360.xex with the Xbox 360 SDK's command line tools (same setup as hiddriver360's build.cmd).
rem The Jul12 TechPreview compiler is used because it ships its own CRT headers and libraries.
rem mbedTLS is built from the official 2.16.12 release in deps\ (see tools\fetch_deps.cmd), compiled as C89.
setlocal
if "%XDK%"=="" set "XDK=D:\XDK\full\XDK"
set "TP=%XDK%\TechPreview\Jul12Compiler"
set "PATH=%TP%\bin\win32;%XDK%\bin\win32;%PATH%"
set "INCLUDE=%TP%\include\xbox;%XDK%\include\xbox"
set "LIB=%TP%\lib\xbox;%XDK%\lib\xbox"

set "ROOT=%~dp0"
set "SRC=%ROOT%src"
set "MBED=%ROOT%deps\mbedtls-mbedtls-2.16.12"
set "OUT=%ROOT%build"
if not exist "%MBED%\library\ssl_tls.c" (echo mbedTLS missing, run tools\fetch_deps.cmd & goto :fail)
if not exist "%OUT%\mbedtls" mkdir "%OUT%\mbedtls"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"

set "CFLAGS=/nologo /c /Ox /Oi /GF /Gy /GS- /MT /W1 /Zi /D NDEBUG /D _XBOX /D _MBCS"
set "MBEDDEFS=/D MBEDTLS_USER_CONFIG_FILE=\"mbedtls_user_config.h\" /I "%MBED%\include" /I "%SRC%" /I "%SRC%\shim""

rem mbedTLS only gets rebuilt when its library is missing
if exist "%OUT%\mbedtls.lib" goto :app
echo Building mbedTLS
cl %CFLAGS% /TC %MBEDDEFS% /Fo"%OUT%\mbedtls\\" /Fd"%OUT%\mbedtls\mbedtls.pdb" "%MBED%\library\*.c"
if errorlevel 1 goto :fail
lib /nologo /OUT:"%OUT%\mbedtls.lib" "%OUT%\mbedtls\*.obj"
if errorlevel 1 goto :fail

:app
echo Building gfn360
cl %CFLAGS% /TP /EHsc %MBEDDEFS% /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\gfn360.pdb" "%SRC%\*.cpp"
if errorlevel 1 goto :fail

rem /XEX:NO stops link from running imagexex itself, it needs xex.xml for the InsecureSockets privilege
link /nologo /XEX:NO /DEBUG /RELEASE /OPT:REF /OPT:ICF /OUT:"%OUT%\gfn360.exe" /PDB:"%OUT%\gfn360.pdb" ^
   "%OUT%\obj\*.obj" "%OUT%\mbedtls.lib" ^
   xapilib.lib xboxkrnl.lib xnet.lib d3d9.lib d3dx9.lib xgraphics.lib xinput2.lib
if errorlevel 1 goto :fail

imagexex /nologo /CONFIG:"%ROOT%xex.xml" /IN:"%OUT%\gfn360.exe" /OUT:"%OUT%\gfn360.xex"
if errorlevel 1 goto :fail

rem imagexex encrypts with the devkit key, retail consoles need the retail key
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%tools\xex-retail.ps1" "%OUT%\gfn360.xex"
if errorlevel 1 goto :fail

echo.
echo Built %OUT%\gfn360.xex
exit /b 0

:fail
echo.
echo BUILD FAILED
exit /b 1
