@echo off
setlocal
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%vswhere%" exit /b 1
for /f "usebackq tokens=*" %%i in (`"%vswhere%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vs=%%i"
if not defined vs exit /b 1
call "%vs%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
set "root=%~dp0"
set "out=%TEMP%\InkStudio-%RANDOM%-%RANDOM%"
mkdir "%out%" || exit /b 1
cd /d "%out%" || exit /b 1
set "lesson="
set "entry=src\main.cpp"
set "subsystem=WINDOWS"
if /i "%~1"=="test" (
  set "entry=tests\handwriting.cpp"
  set "lesson=/DNO_SYSTEM_CLIPBOARD"
  set "subsystem=CONSOLE"
)
if /i "%~1"=="audit" (
  set "entry=tests\audit.cpp"
  set "lesson=/DNO_SYSTEM_CLIPBOARD"
  set "subsystem=CONSOLE"
)
if /i "%~1"=="review" (
  set "entry=tests\review.cpp"
  set "subsystem=CONSOLE"
)
if /i "%~1"=="lesson" (
  set "entry=tests\lesson.cpp"
  set "subsystem=CONSOLE"
  set "lesson=/DLESSON_TEST"
  python -I "%root%tests\fixture.py" || exit /b 1
)
if /i "%~1"=="ai" (
  set "entry=tests\ai.cpp"
  set "subsystem=CONSOLE"
  set "lesson=/DAI_TEST /DLESSON_TEST"
)
set "units="
if "%subsystem%"=="WINDOWS" set units="%root%src\app_shortcuts.cpp" "%root%src\app_agent.cpp" "%root%src\app_writer.cpp" "%root%src\app_window.cpp" "%root%src\app_tutorial.cpp" "%root%src\app_documents.cpp" "%root%src\app_classroom.cpp" "%root%src\app_edits.cpp" "%root%src\app_tools.cpp" "%root%src\app_pages.cpp" "%root%src\app_export.cpp" "%root%src\app_input.cpp" "%root%src\app_messages.cpp"
rc /nologo /fo "pdf.res" /i "%root%src" "%root%src\pdf.rc" || exit /b 1
cl %lesson% /nologo /I"%root%src" /std:c++20 /MP /O2 /W4 /EHsc /utf-8 /DUNICODE /D_UNICODE ^
  %units% "%root%%entry%" "%root%src\ink_engine.cpp" "%root%src\renderer.cpp" "%root%src\pdf_io.cpp" "%root%src\storage.cpp" ^
  "%root%src\pdf_writer.cpp" "%root%src\pdf_job.cpp" "%root%src\ai_client.cpp" "%root%src\ai_panel.cpp" pdf.res /Fe:InkStudio.exe ^
  /link /MANIFEST:EMBED /MANIFESTINPUT:"%root%src\longpath.manifest" /SUBSYSTEM:%subsystem% user32.lib gdi32.lib d3d11.lib dxgi.lib d2d1.lib dcomp.lib dwrite.lib windowscodecs.lib comdlg32.lib shell32.lib ole32.lib windowsapp.lib crypt32.lib advapi32.lib version.lib "%root%src\WebView2LoaderStatic.lib"
if errorlevel 1 exit /b 1
if "%subsystem%"=="CONSOLE" (
  echo Test output: %out%
  if /i "%~1"=="ai" (
    python -I "%root%tests\ai_fixture.py" || exit /b 1
  ) else (
    InkStudio.exe || exit /b 1
  )
  if errorlevel 1 exit /b 1
  if /i "%~1"=="lesson" (
    python -I "%root%tests\fixture.py" check || exit /b 1
  )
  exit /b 0
)
copy /y InkStudio.exe "%root%InkStudio.exe" >nul
if errorlevel 1 exit /b 1
echo Build succeeded: %root%InkStudio.exe
