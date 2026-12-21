param([string]$Sdk="$env:LOCALAPPDATA\AMD\ROCm\7.2")
$ErrorActionPreference='Stop'
$oldHip=$env:HIP_PATH
$oldPath=$env:PATH
Push-Location "$PSScriptRoot\.."
try {
    $env:HIP_PATH=$Sdk
    $env:PATH="$Sdk\bin;$env:PATH"
    $vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
    if(!(Test-Path $vc) -or !(Test-Path "$Sdk\bin\hipcc.exe")){throw 'Requires MSVC x64 and HIP SDK 7.2'}
    New-Item -ItemType Directory -Force -Path build | Out-Null
    & cmd.exe /d /c "call ""$vc"" >nul && ""$Sdk\bin\hipcc.exe"" -std=c++17 -O3 -ffp-contract=off --offload-arch=gfx1200 --shared src\scan-native.hip -o build\scan-native.dll && dumpbin /dependents build\scan-native.dll > tests\audit\scan-native-deps.txt"
    if($LASTEXITCODE){throw 'Native build failed'}
    Write-Output 'Staged in build\scan-native.dll. Test before deploying to app.'
} finally {
    $env:HIP_PATH=$oldHip
    $env:PATH=$oldPath
    Pop-Location
}
