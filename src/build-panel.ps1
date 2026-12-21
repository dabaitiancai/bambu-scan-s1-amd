param([string]$Qt = "$PSScriptRoot\..\build\qt-dev", [switch]$StageOnly)
$ErrorActionPreference = 'Stop'
Set-Location "$PSScriptRoot\.."
$Qt = (Resolve-Path -LiteralPath $Qt).Path
$vs = & "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vc = "$vs\VC\Auxiliary\Build\vcvars64.bat"
if (!(Test-Path $vc)) {throw 'MSVC x64 not found'}
if ((Get-Item app\Qt6Core.dll).VersionInfo.FileVersion -ne '6.8.3.0') {throw 'Check Qt version before rebuilding'}
New-Item -ItemType Directory -Force -Path build,app\plugins\generic | Out-Null
& "$Qt\bin\moc.exe" "-I$Qt\include" "-I$Qt\include\QtCore" "-I$Qt\include\QtGui" -DQT_NO_DEBUG -DWIN32 src\gpu_panel.cpp -o build\gpu_panel.moc
if ($LASTEXITCODE) { throw 'moc failed' }
$flags = "/Ibuild /I""$Qt\include"" /I""$Qt\include\QtCore"" /I""$Qt\include\QtGui"" /I""$Qt\include\QtWidgets"" /DQT_NO_DEBUG /DQT_CORE_LIB /DQT_GUI_LIB /DQT_WIDGETS_LIB"
& cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /utf-8 /std:c++17 /permissive- /Zc:__cplusplus /O2 /EHsc /MD /LD $flags src\gpu_panel.cpp /Fobuild\gpu_panel.obj /link /LIBPATH:""$Qt\lib"" Qt6Core.lib Qt6Gui.lib Qt6Widgets.lib Advapi32.lib Setupapi.lib /OUT:build\scanamd.dll /IMPLIB:build\scanamd.lib && cl /nologo /utf-8 /std:c++17 /O2 /EHsc /MT src\launcher.cpp /Fobuild\launcher.obj /Febuild\BambuScan-9060XT.exe /link /SUBSYSTEM:WINDOWS"
if ($LASTEXITCODE) { throw 'Build failed' }
if ($StageOnly) { return }
if(Get-Process -Name 'Bambu Scan' -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq "$PWD\app\Bambu Scan.exe" -and $_.Modules.ModuleName -contains 'scanamd.dll' }) {
    throw 'Close the adapted app before replacing the loaded plugin.'
}
Copy-Item -LiteralPath build\scanamd.dll -Destination app\plugins\generic\scanamd.dll
Copy-Item -LiteralPath build\BambuScan-9060XT.exe -Destination .\BambuScan-9060XT.exe
