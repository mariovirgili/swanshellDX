@echo off
rem GB2WSC with the C# compiler that comes with Windows (.NET Framework 4, 64-bit: unicorn.dll is)
setlocal
cd /d "%~dp0"
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" (
  echo 64-bit csc.exe not found. Install or enable .NET Framework 4.x.
  pause
  exit /b 1
)
"%CSC%" /nologo /optimize+ /platform:x64 /target:winexe /out:Gb2Wsc.exe /r:System.Windows.Forms.dll /r:System.Drawing.dll Gb2WscCore.cs Gb2WscForm.cs ..\gbdyn\GbDynCore.cs
if errorlevel 1 goto fail
echo Build OK: Gb2Wsc.exe
if not exist unicorn.dll echo WARNING: unicorn.dll missing beside Gb2Wsc.exe
pause
exit /b 0
:fail
echo Build FAILED
pause
exit /b 1
