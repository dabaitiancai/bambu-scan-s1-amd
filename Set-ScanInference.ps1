param([ValidateSet('MIGraphX','Original','Status')][string]$Backend='Status')
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
$app=Join-Path $root 'app'
$dir=Join-Path $root 'runtime\mgx'
$target=Join-Path $app 'nvinfer_10.dll'
$original=Join-Path $app 'bambu_nvinfer.dll'
$proxy=Join-Path $dir 'scan-proxy.dll'
$originalHash='477656F5D9C8D4DD70D07C1FF3A28839D8A4F00F9E0781A6A9B83D58A29961A8'
$provider=(Get-Content -LiteralPath (Join-Path $dir 'provider.txt') -Encoding UTF8 -Raw).Trim()
function Test-ScanHash([string]$Path,[string]$Hash) {
    if(!(Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-FileHash -LiteralPath $Path).Hash -ne $Hash){throw "Unexpected file $Path"}
}
function Get-ScanBackend {
    $hash=(Get-FileHash -LiteralPath $target).Hash
    if($hash -eq $originalHash){return 'Original'}
    if($hash -eq (Get-FileHash -LiteralPath $proxy).Hash){return 'MIGraphX'}
    if((Test-Path -LiteralPath (Join-Path $dir 'installed.sha256')) -and $hash -eq (Get-Content -LiteralPath (Join-Path $dir 'installed.sha256') -First 1)){return 'Previous'}
    return 'Unknown'
}
$state=Get-ScanBackend
if($Backend -eq 'Status'){
    [pscustomobject]@{
        Backend=$state
        OriginalSaved=((Test-Path -LiteralPath $original) -and (Get-FileHash -LiteralPath $original).Hash -eq $originalHash)
        ProviderPresent=(Test-Path -LiteralPath (Join-Path $provider 'migraphx_c.dll'))
        WorkerPresent=(Test-Path -LiteralPath (Join-Path $dir 'scan-mgx.exe'))
        GraphCount=@(Get-ChildItem -LiteralPath $dir -Filter '*.mxr').Count
        Log=(Join-Path $dir 'mgx.log')
    }
    return
}
if($state -eq 'Unknown'){throw 'The private runtime changed. No files replaced.'}
if(Get-Process -Name 'Bambu Scan','Bambu Scan Preheat','scan-test' -ErrorAction SilentlyContinue|Where-Object {$_.Path -like "$root\*"}){throw 'Close the adapted Scan and tests first.'}
Test-ScanHash (Join-Path $app 'rc_super_resolution.dll') '8213A3A6FF02D489A8222088AC5DDB4FA582811438A6DD52E3A8246B6CB0E87C'
if($Backend -eq 'MIGraphX'){
    if(!(Test-Path -LiteralPath (Join-Path $provider 'migraphx_c.dll'))){throw 'Missing pinned Windows ML AMD provider'}
    $manifest=Get-Content -LiteralPath (Join-Path $dir 'manifest.json') -Raw | ConvertFrom-Json
    if($manifest.files.PSObject.Properties.Name.Count -ne 8){throw 'Incomplete deployment manifest'}
    foreach($entry in $manifest.files.PSObject.Properties){Test-ScanHash (Join-Path $dir $entry.Name) $entry.Value}
    Test-ScanHash (Join-Path $app 'models\G1\image_HQ.model') 'AC74698137F45EFF449994C0246E75822BA9D720C281329B77F7DDC876C9E11D'
    Test-ScanHash (Join-Path $app 'models\G2\image_HQ.model') '2AD2428F33160E698EF2452E241E22DD6E61015E38F99EE8118582E5F6430374'
    if(!(Test-Path -LiteralPath $original)){
        Test-ScanHash $target $originalHash
        [IO.File]::Copy($target,$original,$false)
    }
    $source=$proxy
} else {
    if($state -eq 'Original'){Write-Output 'Original';return}
    $source=$original
}
Test-ScanHash $original $originalHash
$tmp=Join-Path $app ("scan-"+[guid]::NewGuid().ToString("N")+".tmp")
try {
    [IO.File]::Copy($source,$tmp,$false)
    Test-ScanHash $tmp (Get-FileHash -LiteralPath $source).Hash
    [IO.File]::Replace($tmp,$target,($tmp+'.bak'))
    if((Get-ScanBackend) -ne $Backend){throw 'Post-install check failed'}
    Remove-Item -LiteralPath ($tmp+'.bak')
} finally {
    if(Test-Path -LiteralPath $tmp){Remove-Item -LiteralPath $tmp}
}
if($Backend -eq 'MIGraphX'){(Get-FileHash -LiteralPath $proxy).Hash|Set-Content -LiteralPath (Join-Path $dir 'installed.sha256') -Encoding ascii}
Get-ScanBackend
