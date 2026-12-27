@echo off
setlocal
set "SRC=%~dp0"
set "OUT=%SRC%build"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSWHERE_OUT=%TEMP%\tm_ds_vsdir_test.txt"
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%VSWHERE_OUT%" 2>nul
set "VSDIR="
set /p VSDIR=<"%VSWHERE_OUT%"
del "%VSWHERE_OUT%" >nul 2>nul
if not defined VSDIR (
  echo Visual Studio C++ build tools not found.
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
if errorlevel 1 exit /b 1
if not exist "%OUT%\test" mkdir "%OUT%\test"
cd /d "%OUT%\test"
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX ^
  "%SRC%test_api.cpp" "%SRC%DeepSeekApi.cpp" "%SRC%DeepSeekAuth.cpp" ^
  /Fe:"%OUT%\test_api.exe" /link /NOLOGO winhttp.lib ws2_32.lib bcrypt.lib shell32.lib
if errorlevel 1 exit /b 1
"%OUT%\test_api.exe" %*
