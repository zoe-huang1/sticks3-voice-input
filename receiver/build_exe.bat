@echo off
setlocal
pushd "%~dp0"

set "CSC64=%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
set "CSC32=%SystemRoot%\Microsoft.NET\Framework\v4.0.30319\csc.exe"

if exist "%CSC64%" (
    set "CSC=%CSC64%"
) else if exist "%CSC32%" (
    set "CSC=%CSC32%"
) else (
    echo error: csc.exe was not found in the .NET Framework directory.
    popd
    exit /b 1
)

"%CSC%" /nologo /utf8output /codepage:65001 /target:winexe /out:VoiceStickReceiver.exe /reference:System.Windows.Forms.dll /reference:System.Drawing.dll launcher\VoiceStickReceiverLauncher.cs
set "EXIT_CODE=%ERRORLEVEL%"

popd
exit /b %EXIT_CODE%
