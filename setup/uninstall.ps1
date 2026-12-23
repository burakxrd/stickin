# Removes the USB key credential provider.
#
# Run through Uninstall.cmd (it asks for administrator rights). Removes the
# stored USB login records of all users, the registration and the DLL. The
# note that a restore point was made stays, so a reinstall does not make
# another one.
#
# The setup program's uninstaller (installer/StickIn.iss) runs it with -Quiet:
# no question. Exit codes: 0 done, 1 failed or cancelled, 2 the sign-in option
# is removed but some stored passwords are still there.

param([switch]$Quiet)

$ErrorActionPreference = 'Stop'
# The setup program reads this script's output as UTF-8.
if ($Quiet) { try { [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false } catch { } }
# Load PowerShell's own modules only. As administrator, a module folder that
# the user controls (Documents, or a PSModulePath they set) must not be used.
$env:PSModulePath = Join-Path $PSHOME 'Modules'

$Here        = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProductName = 'StickIn'
$DllName     = 'StickIn.dll'
$OldDllName  = 'SampleV2CredentialProvider.dll'   # name used by builds before the rename
$Clsids      = @('{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}', '{5fd3d285-0dd9-4362-8855-e0abaacd4af6}')
$StateKey    = 'HKLM:\SOFTWARE\StickIn'
$SrKey       = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\SystemRestore'
$CpRoot      = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers'
$ClsidRoot   = 'HKLM:\SOFTWARE\Classes\CLSID'
$LogKey      = 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\StickIn'
# Folders from Windows itself, not from environment variables: this script runs
# as administrator, and a program running as the user can change the user's
# environment variables (SystemRoot, ProgramData) to point at a folder it controls.
$System32    = [Environment]::SystemDirectory
$ProgramData = [Environment]::GetFolderPath('CommonApplicationData')

# Text language: HKLM\SOFTWARE\StickIn\Language ("tr" or "en"), else the Windows language.
# StickInKey.exe changes it (menu [4] or --language auto|en|tr).
$Lang = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\StickIn' -Name Language -ErrorAction SilentlyContinue).Language
$Turkish = if ($Lang -eq 'tr') { $true } elseif ($Lang -eq 'en') { $false } else { (Get-UICulture).TwoLetterISOLanguageName -eq 'tr' }
function T([string]$English, [string]$Turkish_) { if ($Turkish) { $Turkish_ } else { $English } }

function Write-Step([string]$Text) { Write-Host ''; Write-Host "== $Text" -ForegroundColor Cyan }
function Write-Ok([string]$Text)   { Write-Host "   $Text" -ForegroundColor Green }
function Write-Warn([string]$Text) { Write-Host "   $Text" -ForegroundColor Yellow }

# True if Path is a real folder (not a link) owned by SYSTEM or Administrators.
function Test-AdminOwned([string]$Path) {
    $i = Get-Item -LiteralPath $Path -Force -ErrorAction SilentlyContinue
    if ($null -eq $i -or ($i.Attributes -band [IO.FileAttributes]::ReparsePoint)) { return $false }
    $owner = (Get-Acl -LiteralPath $Path).GetOwner([Security.Principal.SecurityIdentifier]).Value
    return $owner -in 'S-1-5-18', 'S-1-5-32-544'
}

# Names of the accounts, other than SYSTEM, Administrators, TrustedInstaller
# and the account running this script, that could change or replace Path.
# This script runs as administrator and copies StickIn.dll into System32 and
# runs StickInKey.exe from its own folder: if another user can change those
# files while it runs (a folder under C:\, a shared folder, a FAT stick), that
# user's code would run as SYSTEM on the sign-in screen.
function Get-UntrustedWriters([string]$Path, [bool]$Ancestor = $false) {
    $trusted = @('S-1-5-18', 'S-1-5-32-544',
                 'S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464',
                 [Security.Principal.WindowsIdentity]::GetCurrent().User.Value)
    # Write data, append data / add folder, write extended attributes, delete
    # child, write attributes, delete, change permissions, take ownership,
    # GENERIC_WRITE, GENERIC_ALL. For a parent folder only the rights that let
    # someone rename or replace what is below it count.
    $mask = 0x50000000 -bor 0x2 -bor 0x4 -bor 0x10 -bor 0x40 -bor 0x100 -bor 0x10000 -bor 0x40000 -bor 0x80000
    if ($Ancestor) { $mask = 0x10000000 -bor 0x40 -bor 0x10000 -bor 0x40000 -bor 0x80000 }
    $names = @()
    try {
        $acl = Get-Acl -LiteralPath $Path
    } catch {
        return @((T 'unknown (the permissions could not be read)' 'bilinmiyor (izinler okunamadı)'))
    }
    $owner = $acl.GetOwner([Security.Principal.SecurityIdentifier])
    if ($null -eq $owner) { $names += (T 'unknown owner' 'bilinmeyen sahip') }
    elseif ($owner.Value -notin $trusted) { $names += $acl.Owner }
    foreach ($rule in $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
        if ($rule.AccessControlType -ne 'Allow') { continue }
        if ($rule.PropagationFlags -band [Security.AccessControl.PropagationFlags]::InheritOnly) { continue }
        if (([int64]$rule.FileSystemRights -band $mask) -eq 0) { continue }
        if ($rule.IdentityReference.Value -in $trusted) { continue }
        try { $names += $rule.IdentityReference.Translate([Security.Principal.NTAccount]).Value }
        catch { $names += $rule.IdentityReference.Value }
    }
    return @($names | Select-Object -Unique)
}

# Stops unless only this account and administrators can change the setup
# folder, the given files in it, and the folders above it.
function Assert-PackageFolderSafe([string[]]$Files) {
    $found = @()
    foreach ($p in @($Here) + @($Files | ForEach-Object { Join-Path $Here $_ })) {
        if (Test-Path -LiteralPath $p) { $found += Get-UntrustedWriters $p }
    }
    $parent = Split-Path -Parent $Here
    $previous = $Here
    while ($parent -and $parent -ne $previous) {
        $found += Get-UntrustedWriters $parent $true
        $previous = $parent
        $parent = Split-Path -Parent $parent
    }
    $found = @($found | Select-Object -Unique)
    if ($found.Count -gt 0) {
        throw ((T "Other accounts can change the files in {0} ({1}). Copy the StickIn folder into your own Downloads or Desktop folder and run it from there." "{0} içindeki dosyaları başka hesaplar da değiştirebilir ({1}). StickIn klasörünü kendi İndirilenler veya Masaüstü klasörünüze kopyalayıp oradan çalıştırın.") -f $Here, ($found -join ', '))
    }
}


# If the window was closed while the installer made its restore point, the
# restore point frequency it lifted is still 0: put the saved value back (see
# install.ps1).
function Restore-RestoreFrequency {
    $saved = (Get-ItemProperty -LiteralPath $StateKey -Name SavedRestoreFrequency -ErrorAction SilentlyContinue).SavedRestoreFrequency
    if ($null -eq $saved) { return }
    if ($saved -eq 'none') {
        Remove-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -ErrorAction SilentlyContinue
    } else {
        Set-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -Value ([int]$saved) -Type DWord
    }
    Remove-ItemProperty -LiteralPath $StateKey -Name SavedRestoreFrequency -ErrorAction SilentlyContinue
}

# Removes C:\ProgramData\StickIn without following links and without a
# recursive delete: if a standard user put folders or links in it, a
# recursive delete as administrator could be steered to other files halfway
# through. Only the trace file and the empty folder are removed.
function Remove-TraceDir {
    $dir = Join-Path $ProgramData 'StickIn'
    $item = Get-Item -LiteralPath $dir -Force -ErrorAction SilentlyContinue
    if ($null -eq $item) { return }
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        [IO.Directory]::Delete($dir, $false)   # removes the link only
        return
    }
    if (-not (Test-AdminOwned $dir)) {
        Write-Warn ((T '{0} was made by another user and was left as it is.' '{0} başka bir kullanıcı tarafından oluşturulmuş; olduğu gibi bırakıldı.') -f $dir)
        return
    }
    $log = Join-Path $dir 'trace.log'
    if (Test-Path -LiteralPath $log) { Remove-Item -LiteralPath $log -Force }
    try {
        [IO.Directory]::Delete($dir, $false)   # only if empty
    } catch {
        Write-Warn ((T '{0} is not empty and was left as it is.' '{0} boş değil; olduğu gibi bırakıldı.') -f $dir)
    }
}
try {
    $title = T 'StickIn uninstall' 'StickIn kaldırma'
    Write-Host $title -ForegroundColor White
    Write-Host ('-' * $title.Length)

    if (-not $Quiet) {
        $answer = (Read-Host (T 'Remove USB key login from this PC? [y/N]' 'USB anahtarla giriş bu bilgisayardan kaldırılsın mı? [e/H]')).Trim().ToLowerInvariant()
        if ($answer -notin @('y', 'yes', 'e', 'evet')) {
            Write-Host (T 'Nothing was changed.' 'Hiçbir şey değiştirilmedi.')
            exit 1
        }
    }

    Write-Step (T 'Stored passwords' 'Saklanan parolalar')
    $tool = Join-Path $Here 'StickInKey.exe'
    if (Test-Path -LiteralPath $tool) { Assert-PackageFolderSafe @('StickInKey.exe') }
    $removedAll = $false
    if (Test-Path -LiteralPath $tool) {
        & $tool --remove-all
        $removedAll = ($LASTEXITCODE -eq 0)
        if ($LASTEXITCODE -ne 0) { Write-Warn (T 'Some records could not be removed (see above).' 'Bazı kayıtlar silinemedi (yukarıya bakın).') }
    } else {
        Write-Warn (T 'StickInKey.exe is missing next to this script; stored records were not removed.' 'StickInKey.exe bu dosyanın yanında yok; saklanan kayıtlar silinmedi.')
    }

    Write-Step (T 'Registration' 'Kayıt')
    foreach ($clsid in $Clsids) {
        foreach ($key in @("$CpRoot\$clsid", "$ClsidRoot\$clsid")) {
            if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
        }
    }
    # The lists of enrolled and blocked accounts go once every record is gone;
    # if some could not be removed, they stay: a later --remove-all still finds
    # the records, and a record blocked after a wrong password stays blocked.
    if ($removedAll) {
        foreach ($list in @("$StateKey\Enrolled", "$StateKey\Blocked")) {
            if (Test-Path -LiteralPath $list) { Remove-Item -LiteralPath $list -Recurse -Force }
        }
    }
    Remove-ItemProperty -LiteralPath $StateKey -Name Trace -ErrorAction SilentlyContinue
    Restore-RestoreFrequency
    if (Test-Path -LiteralPath $LogKey) {
        # The log goes with the DLL that holds its messages.
        & (Join-Path $System32 'cmd.exe') /d /c "`"$(Join-Path $System32 'wevtutil.exe')`" cl StickIn >nul 2>&1"
        Remove-Item -LiteralPath $LogKey -Recurse -Force
    }
    Write-Ok (T 'The sign-in option is removed.' 'Oturum açma seçeneği kaldırıldı.')

    Write-Step (T 'Files' 'Dosyalar')
    $target = Join-Path $System32 $DllName
    $oldDll = Join-Path $System32 $OldDllName
    # StickIn.dll.old and StickIn.dll.<id>.old: DLLs set aside by updates.
    $setAside = @(Get-ChildItem -LiteralPath $System32 -Filter "$DllName.*old" -Force -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
    $recover = Join-Path ([Environment]::GetFolderPath('Windows')) 'stickin-off.cmd'
    foreach ($file in @($target, $oldDll, $recover) + $setAside) {
        if (Test-Path -LiteralPath $file) {
            try {
                Remove-Item -LiteralPath $file -Force
            } catch {
                Write-Warn ((T "{0} is in use; it is no longer registered and can be deleted after a restart." "{0} kullanımda; artık kayıtlı değil, yeniden başlattıktan sonra silinebilir.") -f $file)
            }
        }
    }
    Remove-TraceDir
    if ($removedAll) {
        Write-Ok (T 'Done. The winlogin.key file on your USB stick is now useless; you can delete it.' 'Bitti. USB bellekteki winlogin.key dosyası artık işe yaramaz, silebilirsiniz.')
        exit 0
    }
    Write-Warn (T 'The sign-in option is removed, but stored passwords are still on this PC. If StickIn is installed again, the USB key works again. Run "StickInKey.exe --remove-all" as administrator to remove them, or change the passwords.' 'Oturum açma seçeneği kaldırıldı ama saklanan parolalar hâlâ bu bilgisayarda. StickIn yeniden kurulursa USB anahtar yine çalışır. Silmek için yönetici olarak "StickInKey.exe --remove-all" çalıştırın veya parolaları değiştirin.')
    exit 2
} catch {
    Write-Host ''
    Write-Host ((T "Uninstall failed: {0}" "Kaldırma başarısız: {0}") -f $_.Exception.Message) -ForegroundColor Red
    exit 1
}
