@echo off
rem GbDyn.exe with the C# compiler that comes with Windows (.NET Framework 4)
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
"%CSC%" /nologo /target:winexe /optimize+ /out:GbDyn.exe /r:System.Windows.Forms.dll /r:System.Drawing.dll GbDynCore.cs GbDynForm.cs
