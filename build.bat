@echo off
rem Build LOVENEST.EXE with Open Watcom V2 (16-bit DOS, large model).
setlocal
call "%~dp0..\owsetenv.bat" >nul
if errorlevel 1 exit /b 1

if not exist "%~dp0build" mkdir "%~dp0build"
pushd "%~dp0build" || exit /b 1

wcl -bcl=dos -bt=dos -ml -0 -ox -fm=lovenest.map -fe=..\LOVENEST.EXE ^
 ..\src\lovenest.c ..\src\scene.c ..\src\title_scene.c ^
 ..\src\story_vm.c ..\src\story_text.c ..\src\scene_script.c ..\src\font_data.c ^
 ..\src\system.c ..\src\video.c ..\src\palette.c ..\src\overlay.c ^
 ..\src\bgm.c ..\src\sfx.c ..\src\pcm86.c ..\src\music.c ^
 ..\src\story_data.c ..\src\avatar_data.c ..\src\title_screen.c
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
