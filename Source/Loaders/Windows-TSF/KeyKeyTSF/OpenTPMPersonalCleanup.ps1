# Embedded in the original-user helper AND the logon task. The task survives
# deletion of the helper; its last step can be retried without any files.
$env:PSModulePath = $PSHOME + '\Modules'
function Get-CleanupRoot {
    Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'o_tpm-cleanup'
}
function Get-CleanupSid {
    [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
}
function Assert-CleanupPath([string]$Path, [bool]$Directory) {
    $item = Get-Item -LiteralPath $Path -Force -ErrorAction Stop
    if ([bool]$item.PSIsContainer -ne $Directory -or
        ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Unsafe cleanup path.' }
    $parent = [IO.Path]::GetDirectoryName($item.FullName.TrimEnd('\'))
    while ($parent) {
        $entry = Get-Item -LiteralPath $parent -Force -ErrorAction Stop
        if (-not $entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Unsafe cleanup ancestor.'
        }
        $next = [IO.Path]::GetDirectoryName($parent.TrimEnd('\'))
        if ($next -eq $parent) { break }
        $parent = $next
    }
}
function Test-CleanupAbsent([string]$Path) {
    try { $null = Get-Item -LiteralPath $Path -Force -ErrorAction Stop; return $false }
    catch [Management.Automation.ItemNotFoundException] { return $true }
}
function Test-CleanupSettingsAbsent {
    foreach ($view in @([Microsoft.Win32.RegistryView]::Registry32, [Microsoft.Win32.RegistryView]::Registry64)) {
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser, $view)
        try {
            $key = $base.OpenSubKey('Software\OpenTPM')
            if ($null -ne $key) { $key.Dispose(); return $false }
        } finally { $base.Dispose() }
    }
    return $true
}
function Get-CleanupTask([string]$Name) {
    @(Get-ScheduledTask -TaskPath '\' -ErrorAction Stop | Where-Object { $_.TaskName -ceq $Name })
}
function Resolve-CleanupSid([string]$Account) {
    if ($Account.StartsWith('S-1-')) { return (New-Object Security.Principal.SecurityIdentifier($Account)).Value }
    return (New-Object Security.Principal.NTAccount($Account)).Translate([Security.Principal.SecurityIdentifier]).Value
}
function Assert-CleanupTask($Task, [string]$Sid, [string]$HelperHash, [bool]$RequireEnabled) {
    $description = 'OpenTPM personal cleanup 1.11:' + $Sid + ':' + $HelperHash
    $powerShell = Join-Path ([Environment]::SystemDirectory) 'WindowsPowerShell\v1.0\powershell.exe'
    if ($Task.Description -cne $description -or (Resolve-CleanupSid $Task.Principal.UserId) -cne $Sid -or
        [string]$Task.Principal.RunLevel -notin @('Limited','0') -or
        [string]$Task.Principal.LogonType -notin @('Interactive','3') -or
        @($Task.Actions).Count -ne 1 -or $Task.Actions[0].Execute -ine $powerShell -or
        -not $Task.Actions[0].Arguments.StartsWith('-NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand ')) {
        throw 'Cleanup task is not owned by this removal transaction.'
    }
    if ($RequireEnabled -and (-not $Task.Settings.Enabled -or @($Task.Triggers).Count -ne 1 -or
        -not $Task.Triggers[0].Enabled -or (Resolve-CleanupSid $Task.Triggers[0].UserId) -cne $Sid)) {
        throw 'Cleanup retry is disabled or has a different logon trigger.'
    }
}
function Invoke-CleanupHelper([string]$Helper) {
    & $Helper /purge-personal | Out-Null
    return $LASTEXITCODE
}
function Invoke-PersonalCleanup([string]$Mode, [string]$Sid, [string]$HelperHash) {
    $ErrorActionPreference = 'Stop'
    $lock = $null
    $held = $false
    try {
        if ($Mode -notin @('Run','Cancel') -or $Sid -cne (Get-CleanupSid) -or $HelperHash -notmatch '^[A-F0-9]{64}$') {
            throw 'Wrong cleanup identity.'
        }
        $principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
        if ($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Cleanup must not be elevated.' }
        $lock = New-Object Threading.Mutex($false, ('Local\OpenTPM-PersonalCleanup-' + $Sid))
        try { $held = $lock.WaitOne(0) } catch [Threading.AbandonedMutexException] { $held = $true }
        if (-not $held) { throw 'Another cleanup is running.' }
        $root = Get-CleanupRoot
        $parent = Split-Path -Parent $root
        Assert-CleanupPath $parent $true
        $name = 'OpenTPM-PersonalCleanup-6FECF2A5-' + $Sid
        $tasks = @(Get-CleanupTask $name)
        if ($tasks.Count -gt 1) { throw 'Ambiguous cleanup task.' }
        if ($tasks.Count -eq 1) { Assert-CleanupTask $tasks[0] $Sid $HelperHash ($Mode -eq 'Run') }
        $helper = Join-Path $root 'OpenTPMUserSetup.exe'
        if (-not (Test-CleanupAbsent $root)) {
            Assert-CleanupPath $root $true
            foreach ($entry in @(Get-ChildItem -LiteralPath $root -Force)) {
                if ($entry.FullName -ine $helper) { throw 'Unrecognized continuation file.' }
            }
        }
        if (-not (Test-CleanupAbsent $helper)) {
            Assert-CleanupPath $helper $false
            if ((Get-FileHash -LiteralPath $helper -Algorithm SHA256).Hash -cne $HelperHash) { throw 'Cleanup helper changed.' }
        }
        if ($Mode -eq 'Run') {
            if (-not (Test-CleanupAbsent $helper)) {
                $code = Invoke-CleanupHelper $helper
                if ($code -ne 0) {
                    if ($code -in @(3010,4101,4103) -and $tasks.Count -eq 1) { return $code }
                    return 1603
                }
            }
            # Also covers an interruption after helper deletion. No success
            # from Test-Path: access denied must remain an error, not absence.
            foreach ($leaf in @('o_tpm','OpenTPM')) {
                if (-not (Test-CleanupAbsent (Join-Path $parent $leaf))) { throw 'Personal data still exists.' }
            }
            foreach ($entry in (Get-ChildItem -LiteralPath $parent -Filter '.o_tpm-migration-*' -Directory -Force -ErrorAction Stop)) {
                if ($entry.Name -cmatch '^\.o_tpm-migration-[0-9A-F]{32}\z') {
                    Write-Warning 'Review the possible legacy migration directory in LocalAppData before retrying.'
                    if ($tasks.Count -eq 1) { return 4103 }
                    return 1603
                }
            }
            if (-not (Test-CleanupSettingsAbsent)) { throw 'Personal settings still exist.' }
        }
        if (-not (Test-CleanupAbsent $helper)) {
            Assert-CleanupPath $helper $false
            [IO.File]::Delete($helper)
            if (-not (Test-CleanupAbsent $helper)) { throw 'Cleanup helper remains.' }
        }
        if (-not (Test-CleanupAbsent $root)) { [IO.Directory]::Delete($root, $false) }
        if (-not (Test-CleanupAbsent $root)) { throw 'Cleanup directory remains.' }
        # Last: the task itself contains all continuation code, so a crash
        # after deleting the last file still leaves a functioning retry.
        if ($tasks.Count -eq 1) { Unregister-ScheduledTask -TaskPath '\' -TaskName $name -Confirm:$false -ErrorAction Stop }
        if (@(Get-CleanupTask $name).Count -ne 0) { throw 'Cleanup task remains.' }
        return 0
    } catch {
        Write-Warning ('OpenTPM personal cleanup incomplete: ' + $_.Exception.Message)
        return 1603
    } finally {
        if ($held) { $lock.ReleaseMutex() }
        if ($null -ne $lock) { $lock.Dispose() }
    }
}
