[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$PackageRoot)
$ErrorActionPreference = 'Stop'
$package = [IO.Path]::GetFullPath($PackageRoot)
$plan = [ordered]@{}
foreach ($file in Get-ChildItem -LiteralPath $package -File -Recurse) {
    $relative = $file.FullName.Substring($package.Length + 1)
    if ($relative -in @('removal-files.txt', 'upgrade-files.txt')) { continue }
    if ($relative.StartsWith('runtime\', [StringComparison]::OrdinalIgnoreCase)) { $relative = $relative.Substring(8) }
    if ($relative -match '[\t\r\n]' -or $relative.Split('\') -contains '..' -or $plan.Contains($relative)) {
        throw 'Invalid or duplicated upgrade destination.'
    }
    $plan[$relative] = (Get-FileHash -LiteralPath $file.FullName).Hash
}
$plan['OpenTPM.ico'] = (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'Assets\OpenTPM.ico')).Hash
$lines = @($plan.Keys | Sort-Object | ForEach-Object { $plan[$_] + "`t" + $_ })
[IO.File]::WriteAllLines((Join-Path $package 'upgrade-files.txt'), $lines, [Text.UTF8Encoding]::new($false))
