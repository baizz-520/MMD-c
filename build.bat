@echo off
setlocal
cd /d "%~dp0"
set "ZIG_EXE="
if not "%~1"=="" set "ZIG_EXE=%~1"
if not defined ZIG_EXE if defined MMDC_ZIG set "ZIG_EXE=%MMDC_ZIG%"
if not defined ZIG_EXE (
  where zig >nul 2>nul
  if not errorlevel 1 set "ZIG_EXE=zig"
)
if not defined ZIG_EXE if exist "%LOCALAPPDATA%\Tools\zig-windows-x86_64-0.13.0\zig.exe" set "ZIG_EXE=%LOCALAPPDATA%\Tools\zig-windows-x86_64-0.13.0\zig.exe"
if not defined ZIG_EXE (
  echo [mmdc-c] Zig 0.13+ was not found. Put zig.exe on PATH or run: build.bat "C:\path\to\zig.exe"
  exit /b 1
)
if not exist "bin" mkdir "bin"
echo [mmdc-c] Pure C11 compiler: %ZIG_EXE%
"%ZIG_EXE%" cc -std=c11 -O2 -DNDEBUG -DUNICODE -D_UNICODE -I src -I third_party ^
  src\mmdc_common.c src\mmdc_pmx.c src\mmdc_vmd.c src\mmdc_motion.c src\mmdc_rig.c src\mmdc_skin.c ^
  src\mmdc_physics.c src\mmdc_animator.c src\mmdc_gl.c src\mmdc_renderer.c src\mmdc_pack.c src\mmdc_selftest.c src\mmdc_main.c ^
  -lopengl32 -lgdi32 -luser32 -lshell32 -lcomdlg32 -o bin\mmdc-c.exe
if errorlevel 1 (
  echo [mmdc-c] Build failed. Close a running mmdc-c.exe before rebuilding.
  exit /b 1
)
echo [mmdc-c] Built bin\mmdc-c.exe (pure C11)
"%ZIG_EXE%" cc -std=c11 -O2 -DNDEBUG -DUNICODE -D_UNICODE -I src -I third_party ^
  src\mmdc_pack_tool.c src\mmdc_pack.c src\mmdc_pmx.c src\mmdc_common.c -lshell32 -o bin\mmdc-pack.exe
if errorlevel 1 (
  echo [mmdc-c] Pack tool build failed.
  exit /b 1
)
echo [mmdc-c] Built bin\mmdc-pack.exe (pure C11 single-file pack tool)
exit /b 0
