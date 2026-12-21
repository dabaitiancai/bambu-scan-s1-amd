param([switch]$TestMode,[switch]$StageOnly)
$flag=if($TestMode){"/DBRIDGE_TEST"}else{""}
$ErrorActionPreference='Stop'
Set-Location "$PSScriptRoot\.."
if(!$StageOnly -and (Get-Process -Name "Bambu Scan" -ErrorAction SilentlyContinue | Where-Object {$_.Path -eq "$PWD\app\Bambu Scan.exe"})){
    throw "Close the adapted app before rebuilding."
}
if((Get-FileHash ".\app\bambu_cudart.dll").Hash -ne "73C673DE328E6F5847555BF9E4ABA1FBA212B07C3E093BEFA0CE17317940D649"){
    throw "Expected Bambu Scan 01.00.00.50 with its bundled CUDA 12.4 runtime."
}
New-Item -ItemType Directory -Force -Path build | Out-Null
$out='app'
if($StageOnly){
    $out=if($TestMode){'build\blue-test'}else{'build\blue'}
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    Copy-Item -LiteralPath 'app\bambu_cudart.dll','app\lz4.dll' -Destination $out
}
$vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
if(!(Test-Path $vc)){throw 'MSVC x64 not found'}
$bin=Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" | Sort-Object FullName -Descending | Select-Object -First 1
$defs=@('LIBRARY cudart64_12','EXPORTS')
$src=Get-Content .\src\interop.cpp -Raw
$src+=Get-Content .\src\streams.h -Raw
foreach($line in (& $bin.FullName /exports .\app\bambu_cudart.dll)){
  if($line -match '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]+\s+(\w+)$'){
    $name=$Matches[2];$idx=$Matches[1]
    if($name -eq "__cudaRegisterFatBinary" -or $src.Contains("int $name(") -or $src.Contains("void $name(")){$defs+="$name,@$idx"}
    else {$defs+="$name=bambu_cudart.$name,@$idx"}
  }
}
if($defs.Count -ne 444){throw 'CUDA export table changed'}
$defs | Select-Object -Skip 2 | ForEach-Object { '#pragma comment(linker, "/EXPORT:' + $_ + '")' } | Set-Content -Encoding ascii build\exports.h
& cmd.exe /d /c "call ""$vc"" >nul && lib /nologo /machine:x64 /def:src\lz4.def /out:build\lz4.lib && cl $flag /nologo /std:c++17 /O2 /MT /EHsc /LD src\interop.cpp /Fobuild\interop.obj /Ibuild /FIexports.h /link build\lz4.lib /OUT:$out\cudart64_12.dll /IMPLIB:build\interop.lib"
if($LASTEXITCODE){throw 'build failed'}
if($StageOnly){return}

& cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /utf-8 /std:c++17 /O2 /EHsc /MT src\launcher.cpp /Fobuild\launcher.obj /FeBambuScan-9060XT.exe /link /SUBSYSTEM:WINDOWS"
if($LASTEXITCODE){throw 'launcher build failed'}
