# Removes the USB key credential provider.
#
# Run through Uninstall.cmd (it asks for administrator rights). Removes the
# stored USB login records of all users, the registration and the DLL. The
# note that a restore point was made stays, so a reinstall does not make
# another one.

$ErrorActionPreference = 'Stop'

$Here        = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProductName = 'StickIn'
$DllName     = 'StickIn.dll'
$OldDllName  = 'SampleV2CredentialProvider.dll'   # name used by builds before the rename
$Clsids      = @('{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}', '{5fd3d285-0dd9-4362-8855-e0abaacd4af6}')
$StateKey    = 'HKLM:\SOFTWARE\StickIn'
$CpRoot      = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers'
$ClsidRoot   = 'HKLM:\SOFTWARE\Classes\CLSID'

function Write-Step([string]$Text) { Write-Host ''; Write-Host "== $Text" -ForegroundColor Cyan }
function Write-Ok([string]$Text)   { Write-Host "   $Text" -ForegroundColor Green }
function Write-Warn([string]$Text) { Write-Host "   $Text" -ForegroundColor Yellow }

try {
    Write-Host "$ProductName uninstall" -ForegroundColor White
    Write-Host ('-' * ("$ProductName uninstall".Length))

    $answer = (Read-Host 'Remove USB key login from this PC? [y/N]').Trim().ToLowerInvariant()
    if ($answer -notin @('y', 'yes', 'e', 'evet')) {
        Write-Host 'Nothing was changed.'
        exit 1
    }

    Write-Step 'Stored passwords'
    $tool = Join-Path $Here 'StickInKey.exe'
    if (Test-Path -LiteralPath $tool) {
        & $tool --remove-all
        if ($LASTEXITCODE -ne 0) { Write-Warn 'Some records could not be removed (see above).' }
    } else {
        Write-Warn 'StickInKey.exe is missing next to this script; stored records were not removed.'
    }

    Write-Step 'Registration'
    foreach ($clsid in $Clsids) {
        foreach ($key in @("$CpRoot\$clsid", "$ClsidRoot\$clsid")) {
            if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
        }
    }
    if (Test-Path -LiteralPath "$StateKey\Blocked") { Remove-Item -LiteralPath "$StateKey\Blocked" -Recurse -Force }
    Remove-ItemProperty -LiteralPath $StateKey -Name Trace -ErrorAction SilentlyContinue
    Write-Ok 'The sign-in option is removed.'

    Write-Step 'Files'
    $target = Join-Path $env:SystemRoot "System32\$DllName"
    $oldDll = Join-Path $env:SystemRoot "System32\$OldDllName"
    foreach ($file in @($target, "$target.old", $oldDll)) {
        if (Test-Path -LiteralPath $file) {
            try {
                Remove-Item -LiteralPath $file -Force
            } catch {
                Write-Warn "$file is in use; it is no longer registered and can be deleted after a restart."
            }
        }
    }
    Remove-Item -LiteralPath (Join-Path $env:ProgramData 'StickIn') -Recurse -Force -ErrorAction SilentlyContinue
    Write-Ok 'Done. The winlogin.key file on your USB stick is now useless; you can delete it.'
    exit 0
} catch {
    Write-Host ''
    Write-Host "Uninstall failed: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
