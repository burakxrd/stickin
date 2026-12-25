# Installs, updates and uninstalls StickIn with the setup program and checks
# what is left. For CI and throwaway VMs only: it changes this PC's sign-in
# options. Run as administrator in Windows PowerShell.

param(
    [Parameter(Mandatory)][string]$Setup,
    [Parameter(Mandatory)][string]$PackageDir,
    [string]$LogDir = "$PWD\setup-logs"
)

$ErrorActionPreference = 'Stop'
$clsid  = '{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}'
$cp     = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\$clsid"
$cls    = "HKLM:\SOFTWARE\Classes\CLSID\$clsid"
$log    = 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\StickIn'
$state  = 'HKLM:\SOFTWARE\StickIn'
$app    = "$env:ProgramFiles\StickIn"
$dll    = "$env:SystemRoot\System32\StickIn.dll"
$off    = "$env:SystemRoot\stickin-off.cmd"
$uninst = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{A84E3C57-0B6D-4F0E-9C5B-7E1D52F6A913}_is1'
$quiet  = '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'
New-Item -ItemType Directory -Force $LogDir | Out-Null

$script:failed = 0
function Check([bool]$Ok, [string]$Name) {
    Write-Host ("{0}  {1}" -f $(if ($Ok) { 'ok  ' } else { 'FAIL' }), $Name)
    if (-not $Ok) { $script:failed++ }
}
function Invoke-Program([string]$File, [string[]]$Arguments, [string]$Name) {
    # -Wait also waits for the copy of itself that the uninstaller starts.
    $p = Start-Process -FilePath $File -ArgumentList ($quiet + $Arguments + "/LOG=`"$LogDir\$Name.log`"") -Wait -PassThru
    Write-Host "-- $Name`: exit code $($p.ExitCode)"
    return $p.ExitCode
}
function OldDlls { @(Get-ChildItem "$env:SystemRoot\System32" -Filter 'StickIn.dll.*old' -Force) }
function Test-Installed([string]$When) {
    Check (Test-Path $cp) "$When`: sign-in option registered"
    Check ((Get-ItemProperty "$cls\InprocServer32" -ErrorAction SilentlyContinue).'(default)' -eq $dll) "$When`: registration points to System32"
    Check ((Test-Path $dll) -and (Get-FileHash $dll).Hash -eq (Get-FileHash "$PackageDir\StickIn.dll").Hash) "$When`: System32 has the package's DLL"
    Check (Test-Path $log) "$When`: event log registered"
    Check (Test-Path "$app\StickInKey.exe") "$When`: key tool in Program Files"
    Check (Test-Path $off) "$When`: recovery command in the Windows folder"
    Check (Test-Path $uninst) "$When`: in the list of installed apps"
}
function Test-Removed([string]$When) {
    Check (-not (Test-Path $cp)) "$When`: sign-in option gone"
    Check (-not (Test-Path $cls)) "$When`: class gone"
    Check (-not (Test-Path $log)) "$When`: event log gone"
    Check (-not (Test-Path $dll)) "$When`: no StickIn.dll in System32"
    Check (-not (Test-Path $app)) "$When`: Program Files folder gone"
    Check (-not (Test-Path $off)) "$When`: recovery command gone"
    Check (-not (Test-Path $uninst)) "$When`: not in the list of installed apps"
}

Test-Removed 'before'

# Windows Server has no System Restore, so the restore point fails. Without
# somebody to say "install anyway", nothing may be installed.
if ((Get-CimInstance Win32_OperatingSystem).ProductType -ne 1) {
    Check ((Invoke-Program $Setup @() 'no-restore-point') -ne 0) 'failed restore point: setup reports an error'
    Test-Removed 'failed restore point'
}

Check ((Invoke-Program $Setup @('/MERGETASKS="!restorepoint"') 'install') -eq 0) 'install: exit code 0'
Test-Installed 'install'

# The recovery command, on a Windows that is not running: a small copy of the
# registry keys in a folder of its own. The running Windows must not change.
$fake = Join-Path $env:TEMP 'stickin off test\Windows\'
$src  = 'HKLM\SOFTWARE\StickInOffTest'
$rel  = 'Microsoft\Windows\CurrentVersion\Authentication\Credential Providers'
$other = '{00000000-0000-0000-0000-000000000001}'
$hive = "${fake}System32\config\SOFTWARE"
New-Item -ItemType Directory -Force "${fake}System32\config" | Out-Null
Copy-Item $off $fake
reg.exe add "$src\$rel\$clsid" /ve /d StickIn /f | Out-Null
reg.exe add "$src\$rel\$other" /ve /d Other /f | Out-Null
reg.exe save $src $hive /y | Out-Null
reg.exe delete $src /f | Out-Null
foreach ($run in 'first run', 'second run') {
    & "${fake}stickin-off.cmd" /quiet
    Check ($LASTEXITCODE -eq 0) "recovery offline, $run`: exit code 0"
}
reg.exe load HKLM\STICKIN_CHECK $hive | Out-Null
Check (-not (Test-Path "Registry::HKEY_LOCAL_MACHINE\STICKIN_CHECK\$rel\$clsid")) 'recovery offline: sign-in option gone'
Check (Test-Path "Registry::HKEY_LOCAL_MACHINE\STICKIN_CHECK\$rel\$other") 'recovery offline: other sign-in options stay'
[GC]::Collect(); [GC]::WaitForPendingFinalizers()
reg.exe unload HKLM\STICKIN_CHECK | Out-Null
Check (-not (Test-Path 'Registry::HKEY_LOCAL_MACHINE\STICKIN_OFFLINE')) 'recovery offline: registry file closed again'
Check (Test-Path $cp) 'recovery offline: the running Windows is untouched'
Remove-Item $hive -Force
& "${fake}stickin-off.cmd" /quiet
Check ($LASTEXITCODE -eq 1) 'recovery without a registry file: reports an error'

# And on the running Windows. The update below registers StickIn again.
& $off /quiet
Check ($LASTEXITCODE -eq 0) 'recovery online: exit code 0'
Check (-not (Test-Path $cp)) 'recovery online: sign-in option gone'
Check (Test-Path $dll) 'recovery online: nothing else removed'

# The sign-in screen holds the DLL during an update. A second process does here.
$hold = @"
Add-Type -Namespace W -Name K -MemberDefinition '[DllImport("kernel32", CharSet=CharSet.Unicode)] public static extern System.IntPtr LoadLibraryW(string p);'
[W.K]::LoadLibraryW('$dll') | Out-Null
Start-Sleep 900
"@
$holder = Start-Process "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -PassThru -WindowStyle Hidden -ArgumentList '-NoProfile', '-EncodedCommand',
    ([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($hold)))
try {
    $loaded = $false
    for ($i = 0; $i -lt 60 -and -not $loaded; $i++) {
        Start-Sleep -Milliseconds 500
        $loaded = @((Get-Process -Id $holder.Id).Modules | Where-Object { $_.FileName -eq $dll }).Count -gt 0
    }
    Check $loaded 'the DLL is in use'

    Check ((Invoke-Program $Setup @('/MERGETASKS="!restorepoint"') 'update') -eq 0) 'update with the DLL in use: exit code 0'
    Test-Installed 'update'
    Check ((OldDlls).Count -eq 1) 'update: the DLL in use was set aside'

    # A failed removal must leave the app in place: it needs the key tool to
    # remove the stored passwords later. Without the tool the script says so.
    Rename-Item "$app\StickInKey.exe" 'StickInKey.away'
    Check ((Invoke-Program "$app\unins000.exe" @() 'uninstall-fails') -ne 0) 'uninstall without the key tool: reports an error'
    Check ((Test-Path $uninst) -and (Test-Path "$app\uninstall.ps1")) 'uninstall without the key tool: can be tried again'
    Rename-Item "$app\StickInKey.away" 'StickInKey.exe'

    # Put it back, then remove it while the old DLL is still in use.
    Check ((Invoke-Program $Setup @('/MERGETASKS="!restorepoint"') 'reinstall') -eq 0) 'reinstall: exit code 0'
    Test-Installed 'reinstall'
    Check ((Invoke-Program "$app\unins000.exe" @() 'uninstall') -eq 0) 'uninstall: exit code 0'
    Test-Removed 'uninstall'
    Check (-not (Test-Path "$state\Enrolled") -and -not (Test-Path "$state\Blocked")) 'uninstall: no list of accounts left'
    $pending = @((Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -ErrorAction SilentlyContinue).PendingFileRenameOperations)
    foreach ($old in OldDlls) {
        Check (@($pending | Where-Object { $_ -like "*$($old.Name)" }).Count -gt 0) "uninstall: $($old.Name) goes at the next restart"
    }
    Check (@($pending | Where-Object { $_ -like '*\StickIn.dll' }).Count -eq 0) 'uninstall: a later StickIn.dll is not marked for deletion'
} finally {
    Stop-Process -Id $holder.Id -Force -ErrorAction SilentlyContinue
}

if ($script:failed) {
    Get-ChildItem $LogDir -Filter *.log | ForEach-Object { Write-Host "===== $($_.Name)"; Get-Content $_.FullName -Tail 60 }
    throw "$script:failed check(s) failed"
}
Write-Host 'All setup checks passed.'
