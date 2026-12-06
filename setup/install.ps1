# Installs StickIn, the USB key sign-in option.
#
# Run through Install.cmd (it asks for administrator rights). Steps:
#   1. Creates a System Restore point, once per PC: a later install or update
#      sees the note in the registry and does not try again.
#   2. Copies the provider DLL to System32 and registers it.
#   3. Offers to create a USB key with StickInKey.exe.

$ErrorActionPreference = 'Stop'

$Here        = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProductName = 'StickIn'
$DllName     = 'StickIn.dll'
$OldDllName  = 'SampleV2CredentialProvider.dll'   # name used by builds before the rename
$Clsid       = '{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}'
$OldClsid    = '{5fd3d285-0dd9-4362-8855-e0abaacd4af6}'   # earlier builds used the sample's CLSID
$StateKey    = 'HKLM:\SOFTWARE\StickIn'
$SrKey       = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\SystemRestore'
$CpRoot      = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers'
$ClsidRoot   = 'HKLM:\SOFTWARE\Classes\CLSID'

function Write-Step([string]$Text) { Write-Host ''; Write-Host "== $Text" -ForegroundColor Cyan }
function Write-Ok([string]$Text)   { Write-Host "   $Text" -ForegroundColor Green }
function Write-Warn([string]$Text) { Write-Host "   $Text" -ForegroundColor Yellow }
function Write-Info([string]$Text) { Write-Host "   $Text" }

# Yes/no question; Enter takes the default.
function Ask([string]$Question, [bool]$Default) {
    $hint = if ($Default) { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $answer = (Read-Host "   $Question $hint").Trim().ToLowerInvariant()
        if ($answer -eq '') { return $Default }
        if ($answer -in @('y', 'yes', 'e', 'evet')) { return $true }
        if ($answer -in @('n', 'no', 'h', 'hayir')) { return $false }
    }
}

function Test-SystemRestoreOn {
    $v = (Get-ItemProperty -LiteralPath $SrKey -Name RPSessionInterval -ErrorAction SilentlyContinue).RPSessionInterval
    return ($null -ne $v -and $v -ge 1)
}

# Creates the restore point unless one was made before. Returns $false if
# the user chose to stop.
function New-RestorePointOnce {
    Write-Step 'Restore point'

    $done = Get-ItemProperty -LiteralPath $StateKey -Name RestorePointCreated -ErrorAction SilentlyContinue
    if ($done) {
        Write-Ok "A restore point was already created on $($done.RestorePointCreated). Not creating another."
        return $true
    }

    Write-Info 'A sign-in component runs on the lock screen. If anything goes wrong, a restore point'
    Write-Info 'lets you undo the install from the Windows recovery screen.'

    if (-not (Test-SystemRestoreOn)) {
        Write-Warn "System Restore is turned off on this PC."
        if (-not (Ask "Turn on System Restore for drive $env:SystemDrive and create a restore point?" $true)) {
            return (Ask 'Install without a restore point?' $false)
        }
        try {
            Enable-ComputerRestore -Drive "$env:SystemDrive\"
            Write-Ok "System Restore turned on for $env:SystemDrive."
        } catch {
            Write-Warn "Could not turn on System Restore: $($_.Exception.Message)"
            return (Ask 'Install without a restore point?' $false)
        }
    }

    # Windows makes at most one restore point per 24 hours by default and
    # silently skips the rest. Lift that limit for this one call.
    $description = "Before installing $ProductName"
    $oldFrequency = (Get-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -ErrorAction SilentlyContinue).SystemRestorePointCreationFrequency
    $failure = $null
    try {
        Set-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -Value 0 -Type DWord
        Write-Info 'Creating the restore point. This can take a minute...'
        Checkpoint-Computer -Description $description -RestorePointType APPLICATION_INSTALL -WarningAction SilentlyContinue
    } catch {
        $failure = $_.Exception.Message
    } finally {
        if ($null -ne $oldFrequency) {
            Set-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -Value $oldFrequency -Type DWord
        } else {
            Remove-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -ErrorAction SilentlyContinue
        }
    }

    # Trust only a restore point that is really there.
    $point = Get-ComputerRestorePoint -ErrorAction SilentlyContinue |
             Where-Object { $_.Description -eq $description } |
             Select-Object -Last 1
    if ($point) {
        if (-not (Test-Path -LiteralPath $StateKey)) { New-Item -Path $StateKey | Out-Null }
        $created = Get-Date -Format 'yyyy-MM-dd HH:mm'
        Set-ItemProperty -LiteralPath $StateKey -Name RestorePointCreated -Value $created
        Set-ItemProperty -LiteralPath $StateKey -Name RestorePointSequence -Value ([int]$point.SequenceNumber) -Type DWord
        Write-Ok "Restore point created: `"$description`" ($created)."
        return $true
    }

    if ($failure) { Write-Warn "Could not create a restore point: $failure" }
    else          { Write-Warn 'Windows did not create a restore point.' }
    return (Ask 'Install without a restore point?' $false)
}

function Install-Provider {
    Write-Step 'Install'

    $source = Join-Path $Here $DllName
    $target = Join-Path $env:SystemRoot "System32\$DllName"
    if (-not (Test-Path -LiteralPath $source)) { throw "$DllName is missing next to this script." }

    Remove-Item -LiteralPath "$target.old" -Force -ErrorAction SilentlyContinue
    try {
        Copy-Item -LiteralPath $source -Destination $target -Force
    } catch {
        # The sign-in screen may still hold the old DLL; a loaded DLL can be renamed.
        Rename-Item -LiteralPath $target -NewName "$DllName.old"
        Copy-Item -LiteralPath $source -Destination $target -Force
    }
    Write-Ok "Copied $DllName to $env:SystemRoot\System32."

    foreach ($old in @("$CpRoot\$OldClsid", "$ClsidRoot\$OldClsid")) {
        if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
    }
    $oldDll = Join-Path $env:SystemRoot "System32\$OldDllName"
    if (Test-Path -LiteralPath $oldDll) {
        # Not registered any more; if the sign-in screen still holds it, it goes after a restart.
        Remove-Item -LiteralPath $oldDll -Force -ErrorAction SilentlyContinue
    }

    $cp = "$CpRoot\$Clsid"
    $cls = "$ClsidRoot\$Clsid"
    New-Item -Path $cp -Force | Out-Null
    Set-ItemProperty -LiteralPath $cp -Name '(default)' -Value 'StickIn'
    New-Item -Path "$cls\InprocServer32" -Force | Out-Null
    Set-ItemProperty -LiteralPath $cls -Name '(default)' -Value 'StickIn'
    Set-ItemProperty -LiteralPath "$cls\InprocServer32" -Name '(default)' -Value $target
    Set-ItemProperty -LiteralPath "$cls\InprocServer32" -Name 'ThreadingModel' -Value 'Apartment'
    Write-Ok 'Registered the sign-in option.'
}

try {
    Write-Host "$ProductName setup" -ForegroundColor White
    Write-Host ('-' * ("$ProductName setup".Length))

    if (-not [Environment]::Is64BitOperatingSystem) {
        throw 'This build is for 64-bit Windows only.'
    }

    if (-not (New-RestorePointOnce)) {
        Write-Host ''
        Write-Host 'Nothing was installed.'
        exit 1
    }

    Install-Provider

    Write-Step 'USB key'
    if (Ask 'Create a USB key now?' $true) {
        & (Join-Path $Here 'StickInKey.exe')
    } else {
        Write-Info 'You can do it later with StickInKey.exe.'
    }

    Write-Step 'Done'
    Write-Info 'Lock the PC (Win+L) to try it. With the key plugged in, lifting the lock screen signs you in.'
    Write-Info 'Without the key, use "Sign-in options" for your PIN or password as before.'
    Write-Info 'To remove: run Uninstall.cmd.'
    exit 0
} catch {
    Write-Host ''
    Write-Host "Setup failed: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
