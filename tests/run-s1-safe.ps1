#requires -Version 7.0
# Run the copy under the private output directory in a fresh pwsh process.
param([ValidateRange(0,3600)][int]$IdleSeconds=0,[string]$Python="python")
$ErrorActionPreference='Stop'
Set-Location "$PSScriptRoot\.."
if (!(Test-Path -LiteralPath 'config.json')) { throw 'Run the tests inside a completed private build' }
$cfg=Get-Content -Raw -LiteralPath config.json | ConvertFrom-Json
$Python=(Get-Command $Python -CommandType Application | Select-Object -First 1).Source
Get-Command ffmpeg.exe,ffprobe.exe -ErrorAction Stop | Out-Null
if ($env:PYTHONOPTIMIZE -or $env:BAMBU_S1_TEST_AMF -or $env:BAMBU_S1_TEST_SOFTWARE -or $env:BAMBU_HIP_SDK_ONLY) {
    throw 'Start a clean shell without Python optimization or backend overrides'
}
& $Python -c "import numpy,struct,sys; sys.exit(0 if __debug__ and struct.calcsize('P')==8 and sys.version_info>=(3,9) else 1)"
if ($LASTEXITCODE) { throw 'Use x64 Python 3.9+ with NumPy and assertions enabled' }
& .\src\build-s1-safe.ps1 -CheckOnly
$check=Start-Process -FilePath "$PWD\BambuScan-S1-Safe.exe" -ArgumentList '--check' -WindowStyle Hidden -PassThru -Wait
if ($check.ExitCode -ne 0) { throw "Preheat exit code $($check.ExitCode)" }
'PASS S1 preheat'
$target='tests\audit\tdr'
New-Item -ItemType Directory -Force -Path $target | Out-Null
$vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
$Qt=$cfg.Qt
$flags = "/I""$Qt\include"" /I""$Qt\include\QtCore"" /I""$Qt\include\QtGui"" /I""$Qt\include\QtWidgets"" /DQT_NO_DEBUG /DQT_CORE_LIB /DQT_GUI_LIB /DQT_WIDGETS_LIB"
$libs="/LIBPATH:""$Qt\lib"" Qt6Core.lib Qt6Gui.lib Qt6Widgets.lib"
$app="$PWD\app-s1-safe"
$env:PATH="$app;$env:PATH"
$env:GALLIUM_DRIVER='llvmpipe'
$env:LP_NUM_THREADS='6'
$env:QT_OPENGL='software'
$env:QT_OPENGL_DLL="$app\opengl32.dll"
$env:QT_PLUGIN_PATH="$app\plugins"
$env:QSG_RHI_PREFER_SOFTWARE_RENDERER='1'
$env:HIP_PATH="$PWD\runtime\hip-driver"
$env:PATH="$env:HIP_PATH\bin;$($cfg.Sdk)\bin;$env:PATH"

$env:BAMBU_NATIVE_OPS='0'
$env:PYTHONIOENCODING='utf-8'
$env:BAMBU_AMD_LOG="$PWD\$target\worker-graphics.log"
$zluda="$PWD\runtime\zluda\zluda.exe"
function Invoke-ViewerTest([string]$FileName,[string]$Program,[string[]]$Arguments){
    & $Program @Arguments *> "$target\$FileName"
    $status=$LASTEXITCODE
    Get-Content -Encoding utf8 "$target\$FileName" -Tail 3
    if($status){throw "Exit $status in $FileName"}
    if(Select-String -LiteralPath "$target\$FileName" -Pattern '^LIMIT |^FAIL |^FAILED ' -Quiet){
        throw "Incomplete check in $FileName"
    }
}
New-Item -ItemType Directory -Force -Path 'build\coverage-s1' | Out-Null
$qtCompile="cl /nologo /utf-8 /std:c++17 /permissive- /Zc:__cplusplus /O2 /EHsc /MD $flags"
$compile=@(
    'cl /nologo /O2 /std:c++17 /MT /EHsc tests\frames.cpp /Fobuild\tdr\frames.obj /Feapp-s1-safe\frame-check.exe'
    "$qtCompile tests\s1_viewer_stress.cpp /Fobuild\tdr\viewer.obj /Feapp-s1-safe\viewer-probe.exe /link $libs"
    "$qtCompile tests\s1_depth_preview.cpp /Fobuild\coverage-s1\depth.obj /Febuild\coverage-s1\scan-rgb-probe.exe /link $libs"
    "$qtCompile /Ibuild tests\gpu-panel-negative.cpp /Fobuild\tdr\negative.obj /Febuild\tdr\negative.exe /link $libs Advapi32.lib Setupapi.lib"
) -join ' && '
& cmd.exe /d /c "call ""$vc"" >nul && $compile"
if($LASTEXITCODE){throw 'Cannot build probes'}
Invoke-ViewerTest 'panel.log' "$PWD\build\tdr\negative.exe" @()
foreach ($name in @('edge','worker-repeat')){
    Invoke-ViewerTest "safe-$name.log" $zluda @('--',"$app\frame-check.exe","--$name")
}
$viewlog=if($IdleSeconds){'viewer-idle.log'}else{'viewer-probe.log'}
Invoke-ViewerTest $viewlog "$app\viewer-probe.exe" @("$IdleSeconds")
Invoke-ViewerTest 'safe-3mf.log' $Python @('tests\s1_safe_3mf.py')
# The RGB probe is built by build-s1-rgb.ps1 alongside the Qt plugin.
Invoke-ViewerTest 'safe-preview.log' $Python @('tests\s1_safe_preview.py')
foreach($rate in 16,60){
    Invoke-ViewerTest "rejoin-$rate.log" $Python @('tests\s1_encoder.py','--safe','--width','640','--height','960','--cloud','--paced','--rejoin','--fps',"$rate",'--frames','75')
}
foreach ($backend in 'zluda','native','hybrid') {
    $env:BAMBU_NATIVE_OPS=if($backend -eq 'hybrid'){'1'}else{'0'}
    foreach ($suffix in 'default','random') {
        $tag="numeric-$backend-$suffix"
        $env:BAMBU_AMD_LOG="$PWD\$target\$tag-ops.log"
        [IO.File]::WriteAllText($env:BAMBU_AMD_LOG,'')
        $options=@('-u',"$PWD\tests\vendor-numeric.py")
        if ($suffix -eq 'random') { $options+='--random' }
        if ($backend -eq 'native') {
            Invoke-ViewerTest "$tag.log" $Python ($options+'--native')
        } else {
            Invoke-ViewerTest "$tag.log" $zluda (@('--',$Python)+$options)
        }
        if (!(Select-String -LiteralPath "$target\$tag.log" -Pattern '^PASS 23 outputs 622592' -Quiet)) {
            throw "Missing numeric results for $tag"
        }
    }
}
$env:BAMBU_NATIVE_OPS='0'
if ($cfg.MIGraphX) {
    New-Item -ItemType Directory -Path build\mgx-live -Force | Out-Null
    Copy-Item -LiteralPath build\mgx-test\scan-test.exe -Destination build\mgx-live
    $env:PATH="$PWD\app;$env:PATH"
    $env:BAMBU_MGX_TRACE='1'
    Invoke-ViewerTest 'mgx-worker.log' $Python @('tests\mgx_worker_check.py')
    Invoke-ViewerTest 'mgx.log' $zluda @('--',"$PWD\build\mgx-live\scan-test.exe",'all')
    if (!(Select-String -LiteralPath "$target\mgx.log" -Pattern '^PASS all' -Quiet)) { throw 'MIGraphX test incomplete' }
    Invoke-ViewerTest 'mgx-compare.log' $Python @('tests\mgx_worker_check.py','--compare')
} else {
    'SKIP optional MIGraphX (stock inference backend)'
}
'PASS S1 private viewer offline suite (decoded prefixes only)'
