[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$PackageRoot)
$ErrorActionPreference='Stop'
$package=[IO.Path]::GetFullPath($PackageRoot)
$paths=@('OpenTPM-Uninstall.exe','OpenTPM-InputMethods.exe','OpenTPM.ico','effect\Windows Critical Stop.wav')
foreach($file in Get-ChildItem -LiteralPath $package -Recurse -File) {
    $relative=$file.FullName.Substring($package.Length+1)
    if($relative -in @('removal-files.txt','upgrade-files.txt')) {continue}
    if($relative.StartsWith('runtime\',[StringComparison]::OrdinalIgnoreCase)) {$relative=$relative.Substring(8)}
    if($relative -match '["{}''\r\n]' -or $relative.Split('\') -contains '..') {throw 'Unsafe package filename.'}
    $paths+=$relative
}
[IO.File]::WriteAllLines((Join-Path $package 'removal-files.txt'),@($paths | Sort-Object -Unique),[Text.UTF8Encoding]::new($false))
