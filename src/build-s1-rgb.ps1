param([string]$Qt = "$PSScriptRoot\..\build\qt-dev")
$ErrorActionPreference='Stop'
Set-Location "$PSScriptRoot\.."
if(Get-Process -Name "Bambu Scan" -ErrorAction SilentlyContinue|Where-Object {$_.Path -eq "$PWD\app-s1\Bambu Scan.exe"}){throw 'S1 test running'}
$vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
& "$Qt\bin\moc.exe" "-I$Qt\include" "-I$Qt\include\QtCore" "-I$Qt\include\QtGui" -DQT_NO_DEBUG -DWIN32 src\scan_rgb.cpp -o build\s1-screen\scan_rgb.moc
if($LASTEXITCODE){throw 'moc failed'}
$flags = "/Ibuild\s1-screen /I""$Qt\include"" /I""$Qt\include\QtCore"" /I""$Qt\include\QtGui"" /I""$Qt\include\QtWidgets"" /DQT_NO_DEBUG /DQT_CORE_LIB /DQT_GUI_LIB /DQT_WIDGETS_LIB"
$libs="/LIBPATH:""$Qt\lib"" Qt6Core.lib Qt6Gui.lib Qt6Widgets.lib"
& cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /utf-8 /std:c++17 /permissive- /Zc:__cplusplus /O2 /EHsc /MD /LD $flags src\scan_rgb.cpp /Fobuild\s1-screen\scan_rgb.obj /link $libs /OUT:build\s1-screen\scanrgb.dll /IMPLIB:build\s1-screen\scanrgb.lib && cl /nologo /utf-8 /std:c++17 /permissive- /Zc:__cplusplus /O2 /EHsc /MD $flags tests\scan_rgb_probe.cpp /Fobuild\s1-screen\probe.obj /Febuild\s1-screen\scan-rgb-probe.exe /link $libs"
if($LASTEXITCODE){throw 'RGB test build failed'}
Copy-Item -LiteralPath build\s1-screen\scanrgb.dll -Destination app-s1\plugins\generic
