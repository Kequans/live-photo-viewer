@echo off
setlocal
rem Run in a Visual Studio x64 Native Tools prompt with .NET SDK 8 or newer.
set "src=%~dp0"
set "build=%TEMP%\ShikuangBuild-%RANDOM%-%RANDOM%"
mkdir "%build%\components" || exit /b 1
pushd "%build%" || exit /b 1
cl /nologo /O2 /MT /W4 /utf-8 /std:c11 /LD /D_WIN32_WINNT=0x0A00 "%src%viewer.c" "%src%browser.c" "%src%motion.c" "%src%frames.c" "%src%animation.c" /Fe:"%build%\components\ViewerCore.dll" /link /DYNAMICBASE /NXCOMPAT user32.lib gdi32.lib gdiplus.lib kernel32.lib ole32.lib comdlg32.lib shell32.lib shlwapi.lib mfplay.lib mfplat.lib mfuuid.lib uuid.lib windowscodecs.lib advapi32.lib
if errorlevel 1 goto failed
dotnet build "%src%..\AntdUI\src\AntdUI\AntdUI.csproj" -c Release -p:TargetFrameworks=net46 "-p:BaseIntermediateOutputPath=%build%\antd-obj/" -o "%build%\components"
if errorlevel 1 goto failed
dotnet build "%src%desktop\ShikuangViewer.csproj" -c Release "-p:Components=%build%\components" "-p:BaseIntermediateOutputPath=%build%\viewer-obj/" -o "%build%\publish"
if errorlevel 1 goto failed
if not exist "%src%..\dist" mkdir "%src%..\dist"
copy /y "%build%\publish\ShikuangViewer.exe" "%src%..\dist\ShikuangViewer.exe" >nul || goto failed
copy /y "%build%\publish\ShikuangViewer.exe" "%src%..\ShikuangViewer.exe" >nul || goto failed
popd
rmdir /s /q "%build%"
exit /b 0
:failed
popd
echo Build failed. Intermediate files are in "%build%".
exit /b 1
