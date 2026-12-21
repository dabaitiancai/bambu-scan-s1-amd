param([Parameter(Mandatory)][string]$Cache,[string]$Python="python")
$ErrorActionPreference='Stop'
Set-Location "$PSScriptRoot\..\.."
if(Get-Process -Name scan-test,scan-mgx,'Bambu Scan' -ErrorAction SilentlyContinue|Where-Object {$_.Path -like "$PWD\*"}){throw 'Close the private copy before rebuilding'}
$vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
$cu="C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.4"
& $Python src\mgx\prepare.py $Cache
if($LASTEXITCODE){throw 'Model staging failed'}
$flags='/nologo /O2 /EHsc /std:c++17 /MD /utf-8 /Ibuild\trt108 /Ibuild\mgx-test /I"'+$cu+'\include" /wd4996'
foreach($item in @(
    @('worker','/Febuild\mgx-test\scan-mgx.exe'),
    @('proxy','/LD /Febuild\mgx-test\nvinfer_10.dll /FIexports.inc'),
    @('test','/Febuild\mgx-test\scan-test.exe')
)){
    $name=$item[0];$extra=$item[1]
    & cmd.exe /d /c "call ""$vc"" >nul && cl $flags src\mgx\$name.cpp /Fobuild\mgx-test\$name.obj $extra"
    if($LASTEXITCODE){throw "Build failed $name"}
}
Copy-Item -LiteralPath 'build\mgx-test\nvinfer_10.dll' -Destination 'runtime\mgx\scan-proxy.dll'
Copy-Item -LiteralPath 'build\mgx-test\scan-mgx.exe' -Destination 'runtime\mgx\scan-mgx.exe'
$hashes=[ordered]@{}
foreach($file in Get-ChildItem runtime\mgx\*.mxr,runtime\mgx\scan-proxy.dll,runtime\mgx\scan-mgx.exe){$hashes[$file.Name]=(Get-FileHash -LiteralPath $file.FullName).Hash}
[ordered]@{version='01.00.00.50';files=$hashes}|ConvertTo-Json |Set-Content runtime\mgx\manifest.json -Encoding ascii
Write-Output 'Staged. Use Set-ScanInference.ps1 MIGraphX to activate.'
