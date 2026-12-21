# Build the private S1 CPU viewer from the local S1 installation and a verified Mesa package.
# Run in PowerShell 7. No system DLLs, driver settings or existing app-s1 files are changed.
[CmdletBinding()]
param([string]$Archive="$PSScriptRoot\..\build\tdr\mesa-verified.7z",[switch]$CheckOnly)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
    $app=Join-Path $PWD 'app-s1-safe'
    $expected=@{
        'opengl32.dll'='3DEE2306041540295002B30BB483EF6F48E34560426CE4D0EB56775E7C81FB87'
        'libgallium_wgl.dll'='147042AA7180B59697A026632C6E69F0A041A74D041A68332D281F787435F4CF'
    }
    if((Get-FileHash -LiteralPath $Archive).Hash -ne 'C84F03AB5732298821E9D72C9D459F5301A1F1A98CE9A195F0E5FABFC8056D08'){throw 'Expected unmodified mesa3d-26.3.2-release-msvc.7z'}
    foreach($file in 'Bambu Scan.exe','SKEncoderOriginal.dll','SKEncoder.dll','plugins\generic\scanrgb.dll','cudart64_12.dll'){
        if(!(Test-Path -LiteralPath "app-s1\$file" -PathType Leaf)){throw "Missing app-s1\$file"}
    }
    if(!$CheckOnly){
        if(Get-Process -Name 'Bambu Scan','Bambu Scan Preheat' -ErrorAction SilentlyContinue | Where-Object {$_.Path -like "$app\*"}){throw 'Exit the compatibility viewer before rebuilding'}
        if(Get-ChildItem -LiteralPath .\app-s1 -Recurse -Force -Attributes ReparsePoint){throw 'Unexpected link under app-s1'}
        if(Test-Path -LiteralPath $app) {
            if(!(Test-Path -LiteralPath "$app\SKEncoderOriginal.dll") -or ((Get-Item -LiteralPath $app).Attributes -band [IO.FileAttributes]::ReparsePoint) -or (Get-ChildItem -LiteralPath $app -Recurse -Force -Attributes ReparsePoint)){throw 'Unexpected app-s1-safe directory'}
        }
        Get-Command 7z.exe -ErrorAction Stop | Out-Null
        $vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        $vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
        if(!(Test-Path -LiteralPath $vc)){throw 'MSVC x64 missing'}
        New-Item -ItemType Directory -Path 'build\tdr','tests\audit\s1-live' -Force | Out-Null
        & cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /std:c++17 /utf-8 /DS1_SCREEN_TEST /DS1_SOFTWARE_VIEW /O2 /MT /EHsc src\launcher.cpp /Fobuild\tdr\launcher.obj /Febuild\tdr\BambuScan-S1-Safe.exe /link /SUBSYSTEM:WINDOWS"
        if($LASTEXITCODE){throw 'Launcher build failed'}
        New-Item -ItemType Directory -Force -Path $app | Out-Null
        Get-ChildItem -LiteralPath .\app-s1 -Force | ForEach-Object {Copy-Item -LiteralPath $_.FullName -Destination $app -Force -Recurse}
        & 7z.exe e -y "-o$app" "$Archive" 'x64\opengl32.dll' 'x64\libgallium_wgl.dll'
        if($LASTEXITCODE){throw 'Mesa extraction failed'}
    }
    foreach($key in $expected.Keys){
        if((Get-FileHash -LiteralPath "$app\$key").Hash -ne $expected[$key]){throw "Unexpected Mesa binary: $key"}
    }
    foreach($file in 'Bambu Scan.exe','SKEncoderOriginal.dll','SKEncoder.dll','plugins\generic\scanrgb.dll','cudart64_12.dll','avcodec-61.dll','s1_avcodec61.dll'){
        if((Get-FileHash -LiteralPath "app-s1\$file").Hash -ne (Get-FileHash -LiteralPath "$app\$file").Hash){throw "Different S1 binary: $file"}
    }
    if(!$CheckOnly){
        Copy-Item -LiteralPath 'build\tdr\BambuScan-S1-Safe.exe' -Destination $PWD -Force
    }
    if(!(Test-Path -LiteralPath 'BambuScan-S1-Safe.exe' -PathType Leaf)){throw 'Missing launcher'}
    'PASS private S1 viewer package and core S1 components'
} finally {
    Pop-Location
}
