@echo off
rem Compila os monitores com o Clang do Anvil (llvm-mingw, UCRT), sem Visual Studio
rem nem Windows SDK, e monta o mesmo pacote do build.bat:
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

where clang >nul 2>nul || if exist "%LOCALAPPDATA%\anvil\bin\clang.exe" set "PATH=%LOCALAPPDATA%\anvil\bin;%PATH%"
where clang >nul 2>nul || goto :no_anvil
where windres >nul 2>nul || goto :no_anvil
goto :have_anvil
:no_anvil
echo Anvil nao encontrado (clang e windres). Instale o Anvil ou ponha %%LOCALAPPDATA%%\anvil\bin no PATH.
exit /b 1
:have_anvil

if not exist build mkdir build
rem Equivalentes do build.bat: /O2 /GL /Gw -> -O2 -flto + secoes por funcao/dado;
rem /MT -> -static; /W4 -> -Wall -Wextra (sem o aviso de {0} parcial, que o MSVC nao da)
set CFLAGS=-std=c17 -O2 -flto -ffunction-sections -fdata-sections -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -DNDEBUG
set LFLAGS=-municode -mwindows -static -s -Wl,--gc-sections
set LIBS=-luser32 -lgdi32 -lshell32 -ladvapi32 -lpdh -ldwmapi

rem Gera o icone de cilindro (.ico -> recurso) de cada monitor, na mesma cor do DESC
clang -std=c17 -O2 -Wall -Wextra -DNDEBUG -static src\common\mkicon.c -o build\mkicon.exe -lole32 -lwindowscodecs || exit /b 1
call :mkres gpu-monitor  FF0303 "Monitor de GPU"   || exit /b 1
call :mkres cpu-monitor  0040FF "Monitor de CPU"   || exit /b 1
call :mkres ram-monitor  A900FF "Monitor de RAM"   || exit /b 1
call :mkres disk-monitor 00FF05 "Monitor de Disco" || exit /b 1
call :mkres net-monitor  E1F207 "Monitor de Rede"  || exit /b 1

clang %CFLAGS% src\gpu-monitor\gpu.c src\gpu-monitor\adl.c src\gpu-monitor\nv.c src\common\mon.c build\gpu-monitor.res.o ^
   -o build\gpu-monitor.exe %LFLAGS% %LIBS% -ldxgi -ldxguid || exit /b 1

clang %CFLAGS% src\cpu-monitor\cpu.c src\cpu-monitor\msr.c src\common\mon.c build\cpu-monitor.res.o ^
   -o build\cpu-monitor.exe %LFLAGS% %LIBS% -lpowrprof || exit /b 1

clang %CFLAGS% src\ram-monitor\ram.c src\common\mon.c build\ram-monitor.res.o ^
   -o build\ram-monitor.exe %LFLAGS% %LIBS% || exit /b 1

clang %CFLAGS% src\disk-monitor\disk.c src\common\mon.c build\disk-monitor.res.o ^
   -o build\disk-monitor.exe %LFLAGS% %LIBS% || exit /b 1

clang %CFLAGS% src\net-monitor\net.c src\common\mon.c build\net-monitor.res.o ^
   -o build\net-monitor.exe %LFLAGS% %LIBS% -liphlpapi || exit /b 1

copy /y third_party\IntelMSR\IntelMSR.bin build\ >nul
del build\*.res.o build\*.rc build\*.ico build\mkicon.exe 2>nul

rem ---- pacote: a lista de arquivos fica so no build.bat
call "%~dp0build.bat" --so-pacote
exit /b %errorlevel%

:mkres
rem O windres nao aceita bem aspas em -D pela linha do cmd: as definicoes vao num .rc
rem que inclui o src\common\app.rc
build\mkicon.exe "build\%~1.ico" %~2 || exit /b 1
> "build\%~1.rc" (
    echo #define ICON_FILE "%~1.ico"
    echo #define APP_DESC "%~3"
    echo #define APP_ORIG "%~1.exe"
    echo #define APP_VER_STR "%VERSION%"
    echo #define VER_MAJOR %VER_MAJOR%
    echo #define VER_MINOR %VER_MINOR%
    echo #define VER_PATCH %VER_PATCH%
    echo #include "../src/common/app.rc"
)
windres -I build -O coff -i "build\%~1.rc" -o "build\%~1.res.o" || exit /b 1
exit /b 0
