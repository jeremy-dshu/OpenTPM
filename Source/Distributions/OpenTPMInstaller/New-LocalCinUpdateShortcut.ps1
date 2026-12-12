[CmdletBinding(SupportsShouldProcess=$true)]
param(
    [Parameter(Mandatory=$true)][string]$InstallDirectory,
    [string]$ProgramsDirectory = [Environment]::GetFolderPath('CommonPrograms'),
    [string]$GroupName = 'OpenTPM'
)
$ErrorActionPreference='Stop'
if([string]::IsNullOrWhiteSpace($GroupName) -or $GroupName -in @('.','..') -or
   $GroupName.IndexOfAny([IO.Path]::GetInvalidFileNameChars()) -ge 0) {
    throw 'Start menu group must be a single folder name'
}
$install=(Resolve-Path -LiteralPath $InstallDirectory).ProviderPath
$target=Join-Path $install 'Cininput.exe'
if(-not (Test-Path -LiteralPath $target -PathType Leaf)) {throw 'Cininput.exe is missing'}
function AssertNoReparseAncestors([string]$path) {
    $candidate=[IO.Path]::GetFullPath($path)
    while(-not (Test-Path -LiteralPath $candidate)) {
        $candidate=Split-Path -Parent $candidate
        if([string]::IsNullOrEmpty($candidate)) {throw 'No existing path ancestor'}
    }
    $item=Get-Item -LiteralPath $candidate -Force
    while($null -ne $item) {
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {throw 'Reparse paths are not allowed'}
        $item=if($item -is [IO.FileInfo]) {$item.Directory} else {$item.Parent}
    }
}
if([string]::IsNullOrWhiteSpace($ProgramsDirectory)) {throw 'Programs directory is missing'}
$group=Join-Path ([IO.Path]::GetFullPath($ProgramsDirectory)) $GroupName
$link=Join-Path $group '由檔案更新.cin.lnk'
foreach($candidate in @($install,$target,$link)) {AssertNoReparseAncestors $candidate}
$shell=New-Object -ComObject WScript.Shell
try {
    if(Test-Path -LiteralPath $link) {
        $existing=$shell.CreateShortcut($link)
        try {
            if($existing.TargetPath -ne $target -or $existing.Arguments -ne '/update') {
                throw 'A different shortcut already exists; it was not overwritten'
            }
        } finally {[Runtime.InteropServices.Marshal]::ReleaseComObject($existing) | Out-Null}
        Write-Output "Shortcut already matches: $link"
        return
    }
    if($PSCmdlet.ShouldProcess($link,'Create OpenTPM local dictionary update shortcut')) {
        New-Item -ItemType Directory -Path $group -Force | Out-Null
        $shortcut=$shell.CreateShortcut($link)
        $shortcut.TargetPath=$target
        $shortcut.Arguments='/update'
        $shortcut.WorkingDirectory=$install
        $shortcut.Description='更新輕鬆詞庫或全字庫倉頡，不變更通用輸入'
        $shortcut.IconLocation=$target+',0'
        $shortcut.Save()
        [Runtime.InteropServices.Marshal]::ReleaseComObject($shortcut) | Out-Null
        $verified=$shell.CreateShortcut($link)
        try {
            if($verified.TargetPath -ne $target -or $verified.Arguments -ne '/update') {
                throw 'Shortcut verification failed'
            }
        } finally {[Runtime.InteropServices.Marshal]::ReleaseComObject($verified) | Out-Null}
        [pscustomobject]@{Shortcut=$link;Target=$target;Arguments='/update';Group=$GroupName}
    }
} finally {[Runtime.InteropServices.Marshal]::ReleaseComObject($shell) | Out-Null}
