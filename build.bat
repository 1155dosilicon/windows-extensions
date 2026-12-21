@echo off
rem Compila os monitores (cpu, gpu, ram, disco e rede) com o MSVC e monta o pacote de instalacao:
rem   build\                       executaveis compilados
rem   dist\Monitores-<versao>\     pasta pronta para instalar (Instalar.cmd)
rem   dist\Monitores-<versao>.zip  a mesma pasta compactada
setlocal
cd /d "%~dp0"
set /p VERSION=<VERSION
for /f "tokens=1-3 delims=." %%a in ("%VERSION%") do (
    set "VER_MAJOR=%%a"
    set "VER_MINOR=%%b"
    set "VER_PATCH=%%c"
)
set "PKG=dist\Monitores-%VERSION%"
rem build-anvil.bat compila com o Clang do Anvil e chama este modo so para montar o pacote
if /i "%~1"=="--so-pacote" goto :pacote

where cl >nul 2>nul && goto :have_cl
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto :no_cl
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
where cl >nul 2>nul && goto :have_cl
:no_cl
echo MSVC nao encontrado. Instale o Visual Studio Build Tools.
exit /b 1
:have_cl

if not exist build mkdir build
rem /GL + /LTCG: otimizacao do programa inteiro (inline entre mon.c e o monitor)
set CFLAGS=/nologo /O2 /GL /Gw /W4 /std:c17 /utf-8 /DUNICODE /D_UNICODE /DNDEBUG /MT /Fobuild\
set LFLAGS=/SUBSYSTEM:WINDOWS /LTCG
set LIBS=user32.lib gdi32.lib shell32.lib advapi32.lib pdh.lib dwmapi.lib

rem Gera o icone de cilindro (.ico -> .res) de cada monitor, na mesma cor do DESC
cl /nologo /O2 /W4 /std:c17 /utf-8 /DNDEBUG /MT /Fobuild\ src\common\mkicon.c /Fe:build\mkicon.exe ^
   /link ole32.lib windowscodecs.lib || exit /b 1
call :mkres gpu-monitor  FF0303 "Monitor de GPU"   || exit /b 1
call :mkres cpu-monitor  0040FF "Monitor de CPU"   || exit /b 1
call :mkres ram-monitor  A900FF "Monitor de RAM"   || exit /b 1
call :mkres disk-monitor 00FF05 "Monitor de Disco" || exit /b 1
call :mkres net-monitor  E1F207 "Monitor de Rede"  || exit /b 1

cl %CFLAGS% src\gpu-monitor\gpu.c src\gpu-monitor\adl.c src\gpu-monitor\nv.c src\common\mon.c build\gpu-monitor.res /Fe:build\gpu-monitor.exe ^
   /link %LFLAGS% %LIBS% dxgi.lib dxguid.lib || exit /b 1

cl %CFLAGS% src\cpu-monitor\cpu.c src\cpu-monitor\msr.c src\common\mon.c build\cpu-monitor.res /Fe:build\cpu-monitor.exe ^
   /link %LFLAGS% %LIBS% powrprof.lib || exit /b 1

cl %CFLAGS% src\ram-monitor\ram.c src\common\mon.c build\ram-monitor.res /Fe:build\ram-monitor.exe ^
   /link %LFLAGS% %LIBS% || exit /b 1

cl %CFLAGS% src\disk-monitor\disk.c src\common\mon.c build\disk-monitor.res /Fe:build\disk-monitor.exe ^
   /link %LFLAGS% %LIBS% || exit /b 1

cl %CFLAGS% src\net-monitor\net.c src\common\mon.c build\net-monitor.res /Fe:build\net-monitor.exe ^
   /link %LFLAGS% %LIBS% iphlpapi.lib || exit /b 1

copy /y third_party\IntelMSR\IntelMSR.bin build\ >nul
del build\*.obj build\*.res build\*.ico build\mkicon.exe 2>nul

:pacote
if exist "%PKG%" rmdir /s /q "%PKG%"
mkdir "%PKG%" || exit /b 1
copy /y build\gpu-monitor.exe "%PKG%\" >nul || exit /b 1
copy /y build\cpu-monitor.exe "%PKG%\" >nul || exit /b 1
copy /y build\ram-monitor.exe "%PKG%\" >nul || exit /b 1
copy /y build\disk-monitor.exe "%PKG%\" >nul || exit /b 1
copy /y build\net-monitor.exe "%PKG%\" >nul || exit /b 1
copy /y build\IntelMSR.bin    "%PKG%\" >nul || exit /b 1
copy /y third_party\IntelMSR\COPYING "%PKG%\IntelMSR-LICENCA.txt" >nul || exit /b 1
copy /y installer\* "%PKG%\" >nul || exit /b 1
copy /y VERSION "%PKG%\" >nul || exit /b 1
powershell -NoProfile -Command "Compress-Archive -Path '%PKG%' -DestinationPath '%PKG%.zip' -Force" || exit /b 1

echo.
echo OK: %PKG%\   (rode Instalar.cmd)
echo     %PKG%.zip
exit /b 0

:mkres
build\mkicon.exe "build\%~1.ico" %~2 || exit /b 1
rc /nologo /i build "/dICON_FILE=\"%~1.ico\"" "/dAPP_DESC=\"%~3\"" "/dAPP_ORIG=\"%~1.exe\"" "/dAPP_VER_STR=\"%VERSION%\"" /dVER_MAJOR=%VER_MAJOR% /dVER_MINOR=%VER_MINOR% /dVER_PATCH=%VER_PATCH% /fo "build\%~1.res" src\common\app.rc || exit /b 1
exit /b 0
