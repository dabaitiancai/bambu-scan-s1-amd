param([string]$Qt = "$PSScriptRoot\..\build\qt-dev")
# Build only the isolated S1 screen test. Do not install anything in app or Program Files.
$ErrorActionPreference="Stop"
Set-Location "$PSScriptRoot\.."
$target=Join-Path $PWD "app-s1"
if (Get-Process -Name "Bambu Scan" -ErrorAction SilentlyContinue |Where-Object {$_.Path -eq "$target\Bambu Scan.exe"}) {throw 'S1 test is running'}
if((Get-FileHash app\SKEncoder.dll).Hash -ne "2ED60698BAEEAD197338D2CD2DD9E272EDC09D507D14237759B951178E8BBD4B"){throw "Unknown SKEncoder build"}
if((Test-Path $target) -and (!(Test-Path "$target\SKEncoderOriginal.dll") -or ((Get-Item $target).Attributes -band [IO.FileAttributes]::ReparsePoint))){throw "Unexpected target"}
$vs=& "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vc="$vs\VC\Auxiliary\Build\vcvars64.bat"
if(!(Test-Path $vc)){throw 'MSVC x64 not found'}
New-Item -ItemType Directory -Force -Path 'build\s1-screen','tests\audit\s1-live'|Out-Null
$bin=Get-ChildItem "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" |Sort-Object FullName -Descending|Select-Object -First 1
$exports=@('LIBRARY SKEncoder','EXPORTS')
foreach($line in (& $bin.FullName /exports app\SKEncoder.dll)){
    if($line -match '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)'){
        $idx=$Matches[1]; $name=$Matches[2]
        if($name -in 'SKEncoderCreateBestType','SKEncoderCreate','SKEncoderOpen','SKEncoderSendNv12Frame','SKEncoderGetPacket'){
            $exports+="  $name @$idx"
        } else {$exports+="  $name=SKEncoderOriginal.$name @$idx"}
    }
}
if($exports.Count -ne 13){throw 'Unexpected API'}
$exports |Select-Object -Skip 2| ForEach-Object { '#pragma comment(linker, "/EXPORT:' + $_.Trim().Replace(" @",",@") + '")' } |Set-Content -Encoding ascii build\s1-screen\exports.h
& cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /LD /Ibuild\s1-screen /FIexports.h src\s1_encoder.cpp /Fobuild\s1-screen\encoder.obj /link /OUT:build\s1-screen\SKEncoder.dll /IMPLIB:build\s1-screen\encoder.lib && cl /nologo /std:c++17 /utf-8 /DS1_SCREEN_TEST /O2 /MT /EHsc src\launcher.cpp /Fobuild\s1-screen\launcher.obj /Febuild\s1-screen\BambuScan-S1.exe /link /SUBSYSTEM:WINDOWS"
if($LASTEXITCODE){throw 'Compile failed'}
if((Get-FileHash app\avcodec-61.dll).Hash -ne "22DDCFCE93189AC733D10E38FA9143302B31E95B0E6D343B1415B5A89BA11C15" -or
    (Get-FileHash app\avutil-59.dll).Hash -ne "28D3F5C36BE69E7A3D9659D0BA39A5AA3193A35C9C388F03AC574BC102D99B42"){throw "Unknown FFmpeg build"}
$video=@()
foreach($line in (& $bin.FullName /exports app\avcodec-61.dll)){
    if($line -match '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]+\s+(\w+)$'){
        $idx=$Matches[1]; $name=$Matches[2]
        if($name -eq 'avcodec_open2'){$video+="$name,@$idx"}
        else {$video+="$name=s1_avcodec61.$name,@$idx"}
    }
}
if($video.Count -ne 168){throw "Unexpected FFmpeg API"}
$video |ForEach-Object { '#pragma comment(linker, "/EXPORT:' + $_ + '")' } |Set-Content -Encoding ascii build\s1-screen\video.h
& cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /LD /Ibuild\s1-screen /FIvideo.h src\s1_video_options.cpp /Fobuild\s1-screen\video.obj /link /OUT:build\s1-screen\avcodec-61.dll /IMPLIB:build\s1-screen\video.lib"
if($LASTEXITCODE){throw 'Video option adapter compile failed'}
if(Get-ChildItem -LiteralPath .\app -Recurse -Attributes ReparsePoint){throw 'Unexpected reparse points'}
New-Item -ItemType Directory -Path $target -Force | Out-Null
Copy-Item -LiteralPath .\app\SKEncoder.dll -Destination "$target\SKEncoderOriginal.dll"
Copy-Item -LiteralPath .\app\avcodec-61.dll -Destination "$target\s1_avcodec61.dll"
Get-ChildItem -LiteralPath .\app -Force |Where-Object {$_.Name -notin 'SKEncoder.dll','avcodec-61.dll'} |ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination $target -Recurse -Force
}
Copy-Item -LiteralPath build\s1-screen\SKEncoder.dll -Destination $target
Copy-Item -LiteralPath build\s1-screen\avcodec-61.dll -Destination $target
Copy-Item -LiteralPath build\s1-screen\BambuScan-S1.exe -Destination $PWD
& .\src\build-s1-rgb.ps1 -Qt $Qt
Write-Output "S1 return video test ready for offline checks"
