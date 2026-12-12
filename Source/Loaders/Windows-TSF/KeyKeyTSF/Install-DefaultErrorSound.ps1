# Run as the installer's elevated step. This is not a custom-sound importer.
$ErrorActionPreference = 'Stop'
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Installing the default sound requires administrator authorization.'
}
function Assert-SafePath([string]$path) {
    $current = [IO.Path]::GetFullPath($path)
    while ($current) {
        if ((Test-Path -LiteralPath $current) -and
            ((Get-Item -LiteralPath $current -Force).Attributes -band 0x400)) {
            throw "Refusing reparse path: $current"
        }
        $current = Split-Path -Parent $current
    }
}
$base = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
    [Microsoft.Win32.RegistryHive]::LocalMachine, [Microsoft.Win32.RegistryView]::Registry64)
$key = $base.OpenSubKey('SOFTWARE\Microsoft\Windows\CurrentVersion')
try { $programFiles = [string]$key.GetValue('ProgramFilesDir') }
finally { if ($key) { $key.Dispose() }; $base.Dispose() }
if (-not $programFiles -or -not [IO.Path]::IsPathRooted($programFiles)) {
    throw 'The native Program Files directory is unavailable.'
}
$source = Join-Path ([Environment]::GetFolderPath('Windows')) 'Media\Windows Critical Stop.wav'
$directory = Join-Path $programFiles 'OpenTPM\soundeffect'
$target = Join-Path $directory 'Windows Critical Stop.wav'
foreach ($path in @($programFiles, $source, $directory, $target)) { Assert-SafePath $path }
$sourceSize = (Get-Item -LiteralPath $source).Length
if ($sourceSize -lt 12 -or $sourceSize -gt 4MB) {
    throw 'The local Windows default sound has an unsupported size.'
}
$bytes = [IO.File]::ReadAllBytes($source)
if ($bytes.Length -lt 12 -or $bytes.Length -gt 4MB -or
    [Text.Encoding]::ASCII.GetString($bytes, 0, 4) -ne 'RIFF' -or
    [Text.Encoding]::ASCII.GetString($bytes, 8, 4) -ne 'WAVE') {
    throw 'The local Windows default sound is not a supported WAVE file.'
}
if (Test-Path -LiteralPath $target) {
    if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne
        (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash) {
        throw 'An existing default sound differs; refusing to overwrite it.'
    }
} else {
    if (-not (Test-Path -LiteralPath $directory)) {
        New-Item -ItemType Directory -Path $directory | Out-Null
    }
    Assert-SafePath $directory
    [IO.File]::Copy($source, $target, $false)
}
if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne
    (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash) {
    throw 'The installed default sound does not match the local Windows source.'
}
[pscustomobject]@{
    Status = 'DEFAULT_SOUND_INSTALLED'; Target = $target
    Hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    SourcePreserved = $true; PermissionsNotRelaxed = $true
} | ConvertTo-Json
