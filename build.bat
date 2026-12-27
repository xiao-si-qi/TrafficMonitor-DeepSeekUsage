@echo off
setlocal enabledelayedexpansion
set "SRC=%~dp0"
set "OUT=%SRC%build"
if "%~1"=="" (
  call "%~f0" x64
  if errorlevel 1 exit /b 1
  call "%~f0" x86
  if errorlevel 1 exit /b 1
  exit /b 0
)
set "ARCH=%~1"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSWHERE_OUT=%TEMP%\tm_ds_vsdir_%ARCH%.txt"
"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > "%VSWHERE_OUT%" 2>nul
set "VSDIR="
set /p VSDIR=<"%VSWHERE_OUT%"
del "%VSWHERE_OUT%" >nul 2>nul
if not defined VSDIR (
  echo Visual Studio C++ build tools not found.
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" %ARCH% >nul
if errorlevel 1 exit /b 1
if not exist "%OUT%\obj_%ARCH%" mkdir "%OUT%\obj_%ARCH%"
cd /d "%OUT%\obj_%ARCH%"
rc /nologo /fo "%OUT%\obj_%ARCH%\DeepSeekUsage.res" "%SRC%DeepSeekUsage.rc"
if errorlevel 1 exit /b 1
cl /nologo /O2 /MT /EHsc /std:c++17 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /LD ^
  "%SRC%Plugin.cpp" "%SRC%DeepSeekApi.cpp" "%SRC%DeepSeekAuth.cpp" "%SRC%OptionsDlg.cpp" "%SRC%dllmain.cpp" ^
  /Fe:"%OUT%\DeepSeekUsage_%ARCH%.dll" ^
  /link /NOLOGO winhttp.lib ws2_32.lib bcrypt.lib shell32.lib user32.lib advapi32.lib "%OUT%\obj_%ARCH%\DeepSeekUsage.res"
if errorlevel 1 exit /b 1
echo Built %OUT%\DeepSeekUsage_%ARCH%.dll
exit /b 0
