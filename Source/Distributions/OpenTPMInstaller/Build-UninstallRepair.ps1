[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PackageRoot,
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [Parameter(Mandatory=$true)][string]$InnoCompiler
)
$ErrorActionPreference='Stop'
$package=[IO.Path]::GetFullPath($PackageRoot)
$output=[IO.Path]::GetFullPath($OutputDirectory)
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if(-not $output.StartsWith((Join-Path $sourceRoot 'artifacts\OpenTPM\'),[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Use an output directory under source/artifacts/OpenTPM.'
}
New-Item -ItemType Directory -Path $output -Force | Out-Null
$entries=Join-Path $output 'repair-files.iss'
$paths=@(Get-Content -LiteralPath (Join-Path $package 'removal-files.txt') -Encoding utf8)
$directories=@('')
$lines=@('procedure CheckLegacyFiles;','begin')
foreach($relative in $paths) {
    if([IO.Path]::IsPathRooted($relative) -or $relative -match '["{}'':\r\n]' -or $relative.Split('\') -contains '..') {throw 'Unsafe package filename.'}
    $lines+="  CheckLegacyFile('$relative');"
    $directory=Split-Path -Parent $relative
    while($directory) {$directories+=$directory; $directory=Split-Path -Parent $directory}
}
$lines+=@('end;','','procedure QueueLegacyFiles;','begin')
foreach($relative in $paths) {$lines+="  QueueLegacyFile('$relative');"}
foreach($directory in @($directories | Sort-Object -Unique | Sort-Object Length -Descending)) {
    $lines+="  QueueLegacyDirectory('$directory');"
}
$lines+='end;'
$lines | Set-Content -LiteralPath $entries -Encoding utf8
$helperHash=(Get-FileHash -LiteralPath (Join-Path $package 'OpenTPMUserSetup.exe') -Algorithm SHA256).Hash
& $InnoCompiler "/DPackageRoot=$package" "/DHelperSHA256=$helperHash" "/DRepairEntries=$entries" "/DRepairOutput=$output" (Join-Path $PSScriptRoot 'OpenTPM-Repair-Uninstall.iss')
if($LASTEXITCODE -ne 0) {throw 'Uninstall repair compilation failed.'}
