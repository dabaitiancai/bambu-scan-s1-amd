#requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Qt,
    [Parameter(Mandatory)][string]$ZludaArchive,
    [Parameter(Mandatory)][string]$MesaArchive,
    [string]$Scan = "$env:ProgramFiles\Bambu Scan\Bambu Scan",
    [string]$Sdk = $env:HIP_PATH,
    [string]$OutputDirectory = "$PSScriptRoot\.local",
    [string]$MgxCache,
    [string]$Provider,
    [string]$TensorRTInclude,
    [string]$Python = 'python',
    [switch]$CheckOnly
)
$ErrorActionPreference = 'Stop'
if (!$IsWindows -or ![Environment]::Is64BitProcess) { throw 'Run in x64 PowerShell 7 on Windows' }

function Resolve-InputPath([string]$File) {
    if (!$File) { throw 'Required input path is empty' }
    (Resolve-Path -LiteralPath $File -ErrorAction Stop).ProviderPath
}
function Confirm-Hash([string]$File,[string]$Expected) {
    if ((Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -ne $Expected) {
        throw "Unsupported file (SHA-256 mismatch): $File"
    }
}

$Scan = Resolve-InputPath $Scan
$Qt = Resolve-InputPath $Qt
$Sdk = Resolve-InputPath $Sdk
$MesaArchive = Resolve-InputPath $MesaArchive
$ZludaArchive = Resolve-InputPath $ZludaArchive
$work = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
if (Test-Path -LiteralPath $work) { throw "Choose a NEW output directory: $work" }
if ($work.StartsWith(($Scan.TrimEnd('\')+'\'),[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Output directory cannot be inside the installed application'
}
if ($work.Length -gt 150 -or $work -match '[;%!]' ) { throw 'Use a short output path without ; % or !' }
if (((Get-Item -LiteralPath $Scan).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
    (Get-ChildItem -LiteralPath $Scan -Recurse -Force -Attributes ReparsePoint)) {
    throw 'Unexpected link under Scan'
}
$stock = @{
    'Bambu Scan.exe' = '99B983298A85A84D74A65D975EBFAF810DC5BE1B6AB7A29F7007C69B4B72C8C1'
    'Bambu Scan Preheat.exe' = 'A50C79B88FAF75B5530B3BFE4BA566CA160A143D0198312E963687BA5FA02BD4'
    'cudart64_12.dll' = '73C673DE328E6F5847555BF9E4ABA1FBA212B07C3E093BEFA0CE17317940D649'
    'lz4.dll' = '24F94998B7C69D8648440A78402D698FCAA59CBF68C67CA94E6CF13487CC33F0'
    'SKEncoder.dll' = '2ED60698BAEEAD197338D2CD2DD9E272EDC09D507D14237759B951178E8BBD4B'
    'avcodec-61.dll' = '22DDCFCE93189AC733D10E38FA9143302B31E95B0E6D343B1415B5A89BA11C15'
    'avutil-59.dll' = '28D3F5C36BE69E7A3D9659D0BA39A5AA3193A35C9C388F03AC574BC102D99B42'
    'nvinfer_10.dll' = '477656F5D9C8D4DD70D07C1FF3A28839D8A4F00F9E0781A6A9B83D58A29961A8'
}
foreach ($name in $stock.Keys) { Confirm-Hash "$Scan\$name" $stock[$name] }
Confirm-Hash $ZludaArchive 'AC2AB1B6797482C57502900665A07DE8DBE68D50FC077533D6DF2322ECE11149'
Confirm-Hash $MesaArchive 'C84F03AB5732298821E9D72C9D459F5301A1F1A98CE9A195F0E5FABFC8056D08'
$driver = "$env:SystemRoot\System32"
$hipFiles = 'amdhip64_7.dll','amd_comgr_3.dll'
foreach ($name in $hipFiles) { Resolve-InputPath "$driver\$name" | Out-Null }
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
Get-Command 7z.exe -ErrorAction Stop | Out-Null
foreach ($file in "$vs\VC\Auxiliary\Build\vcvars64.bat","$Sdk\bin\hipcc.exe","$Sdk\bin\rocblas.dll",
                  "$Qt\bin\moc.exe","$Qt\lib\Qt6Widgets.lib","$Qt\include\QtCore\qglobal.h") {
    Resolve-InputPath $file | Out-Null
}
if ((Get-Item -LiteralPath "$Scan\Qt6Core.dll").VersionInfo.FileVersion -ne '6.8.3.0' -or
    (& "$Qt\bin\moc.exe" -v 2>&1 | Out-String) -notmatch '6\.8\.3\b') { throw 'Expected MSVC Qt 6.8.3' }
if ($MgxCache -or $Provider -or $TensorRTInclude) {
    $MgxCache = Resolve-InputPath $MgxCache
    $Provider = Resolve-InputPath $Provider
    $TensorRTInclude = Resolve-InputPath $TensorRTInclude
    $Python = (Get-Command $Python -CommandType Application | Select-Object -First 1).Source
    & $Python -c 'import pefile'
    if ($LASTEXITCODE) { throw 'MIGraphX build needs Python with pefile' }
    Resolve-InputPath "$Provider\migraphx_c.dll" | Out-Null
    Resolve-InputPath "$TensorRTInclude\NvInferImpl.h" | Out-Null
    Resolve-InputPath "$env:ProgramFiles\NVIDIA GPU Computing Toolkit\CUDA\v12.4\include\cuda_runtime_api.h" | Out-Null
    $cache = Get-Content -LiteralPath "$PSScriptRoot\src\mgx\cache.json" -Raw | ConvertFrom-Json -AsHashtable
    foreach ($key in $cache.Keys) { Confirm-Hash "$MgxCache\$key.mxr" $cache[$key] }
}
'PASS build input checks'
if ($CheckOnly) { return }

New-Item -ItemType Directory -Path $work | Out-Null
Push-Location -LiteralPath $work
try {
    New-Item -ItemType Directory -Path 'build\tdr','runtime\hip-driver\bin','tests\audit','app' | Out-Null
    Copy-Item -LiteralPath "$PSScriptRoot\src" -Destination . -Recurse
    Get-ChildItem -LiteralPath "$PSScriptRoot\tests" -File | Where-Object { $_.Extension -in '.cpp','.py','.ps1','.json' } |
        Copy-Item -Destination tests
    Copy-Item -LiteralPath $MesaArchive -Destination build\tdr\mesa-verified.7z
    & 7z.exe x -y -oruntime $ZludaArchive
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath 'runtime\zluda\zluda.exe')) { throw 'ZLUDA extraction failed' }
    foreach ($name in $hipFiles) { Copy-Item -LiteralPath "$driver\$name" -Destination runtime\hip-driver\bin }
    Get-ChildItem -LiteralPath $Scan -Force | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination app -Recurse
    }
    foreach ($name in $stock.Keys) { Confirm-Hash "app\$name" $stock[$name] }
    Copy-Item -LiteralPath app\cudart64_12.dll -Destination app\bambu_cudart.dll
    & .\src\build.ps1
    & .\src\build.ps1 -StageOnly -TestMode
    & .\src\build-panel.ps1 -Qt $Qt
    & .\src\build-native.ps1 -Sdk $Sdk
    Copy-Item -LiteralPath build\scan-native.dll -Destination app
    Copy-Item -LiteralPath build\scan-native.dll -Destination build\blue-test
    if ($MgxCache) {
        Copy-Item -LiteralPath "$PSScriptRoot\Set-ScanInference.ps1" -Destination .
        New-Item -ItemType Directory -Path 'build\trt108','runtime\mgx' | Out-Null
        Get-ChildItem -LiteralPath $TensorRTInclude -File -Filter '*.h' | Copy-Item -Destination build\trt108
        Set-Content -LiteralPath runtime\mgx\provider.txt -Value $Provider -Encoding utf8NoBOM -NoNewline
        & .\src\mgx\build.ps1 -Cache $MgxCache -Python $Python
        & .\Set-ScanInference.ps1 MIGraphX
    }
    & .\src\build-s1-screen.ps1 -Qt $Qt
    & .\src\build-s1-safe.ps1
    @{Qt=$Qt; Sdk=$Sdk; MIGraphX=[bool]$MgxCache} | ConvertTo-Json | Set-Content -LiteralPath config.json
    "Private build complete: $work\BambuScan-S1-Safe.exe"
} finally {
    Pop-Location
}
