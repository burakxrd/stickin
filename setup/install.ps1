# Installs StickIn, the USB key sign-in option.
#
# Run through Install.cmd (it asks for administrator rights). Steps:
#   1. Creates a System Restore point, once per PC: a later install or update
#      sees the note in the registry and does not try again.
#   2. Copies the provider DLL to System32 and registers it.
#   3. Offers to create a USB key with StickInKey.exe.
#
# The setup program (installer/StickIn.iss) runs it with -Quiet, one step at a
# time. -Quiet asks nothing: every question takes its default answer, so a
# failed restore point stops the step (exit code 1).

param(
    [switch]$Quiet,
    [ValidateSet('All', 'RestorePoint', 'Provider')]
    [string]$Step = 'All'
)

$ErrorActionPreference = 'Stop'
# The setup program reads this script's output as UTF-8.
if ($Quiet) { try { [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false } catch { } }
# Load PowerShell's own modules only. As administrator, a module folder that
# the user controls (Documents, or a PSModulePath they set) must not be used.
$env:PSModulePath = Join-Path $PSHOME 'Modules'

$Here        = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProductName = 'StickIn'
$DllName     = 'StickIn.dll'
$RecoverName = 'stickin-off.cmd'
$OldDllName  = 'SampleV2CredentialProvider.dll'   # name used by builds before the rename
$Clsid       = '{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}'
$OldClsid    = '{5fd3d285-0dd9-4362-8855-e0abaacd4af6}'   # earlier builds used the sample's CLSID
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
$WindowsDir  = [Environment]::GetFolderPath('Windows')
$SystemDrive = [IO.Path]::GetPathRoot($System32).TrimEnd('\')
# Who may use the StickIn event log: SYSTEM and Administrators read, write and
# clear (0x7); Event Log Readers read (0x1). Nobody else can read it or write
# fake events into it.
$LogSddl     = 'O:BAG:SYD:(A;;0x7;;;SY)(A;;0x7;;;BA)(A;;0x1;;;S-1-5-32-573)'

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
function Write-Info([string]$Text) { Write-Host "   $Text" }

# Yes/no question; Enter takes the default.
function Ask([string]$Question, [bool]$Default) {
    if ($Quiet) { return $Default }
    $hint = if ($Default) { T '[Y/n]' '[E/h]' } else { T '[y/N]' '[e/H]' }
    while ($true) {
        $answer = (Read-Host "   $Question $hint").Trim().ToLowerInvariant()
        if ($answer -eq '') { return $Default }
        if ($answer -in @('y', 'yes', 'e', 'evet')) { return $true }
        if ($answer -in @('n', 'no', 'h', 'hayir', 'hayır')) { return $false }
    }
}

function Test-SystemRestoreOn {
    $v = (Get-ItemProperty -LiteralPath $SrKey -Name RPSessionInterval -ErrorAction SilentlyContinue).RPSessionInterval
    return ($null -ne $v -and $v -ge 1)
}

# Puts SystemRestorePointCreationFrequency back to the value saved in
# HKLM\SOFTWARE\StickIn\SavedRestoreFrequency ("none": it was not set) and
# drops the note. The value is lifted only while the restore point is made; if
# the window was closed then, the finally block below did not run, and the
# next install (or uninstall) puts it back here.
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

# Creates the restore point unless one was made before. Returns $false if
# the user chose to stop.
function New-RestorePointOnce {
    Write-Step (T 'Restore point' 'Geri yükleme noktası')
    Restore-RestoreFrequency

    $done = Get-ItemProperty -LiteralPath $StateKey -Name RestorePointCreated -ErrorAction SilentlyContinue
    if ($done) {
        Write-Ok ((T "A restore point was already created on {0}. Not creating another." "Geri yükleme noktası {0} tarihinde zaten oluşturuldu. Yenisi oluşturulmuyor.") -f $done.RestorePointCreated)
        return $true
    }

    Write-Info (T 'A sign-in component runs on the lock screen. If anything goes wrong, a restore point' 'Kilit ekranında bir oturum açma bileşeni çalışacak. Bir sorun çıkarsa geri yükleme noktası')
    Write-Info (T 'lets you undo the install from the Windows recovery screen.' 'kurulumu Windows kurtarma ekranından geri almanızı sağlar.')

    if (-not (Test-SystemRestoreOn)) {
        Write-Warn (T "System Restore is turned off on this PC." "Bu bilgisayarda Sistem Geri Yükleme kapalı.")
        if (-not (Ask ((T "Turn on System Restore for drive {0} and create a restore point?" "{0} sürücüsü için Sistem Geri Yükleme açılıp geri yükleme noktası oluşturulsun mu?") -f $SystemDrive) $true)) {
            return (Ask (T 'Install without a restore point?' 'Geri yükleme noktası olmadan kurulsun mu?') $false)
        }
        try {
            Enable-ComputerRestore -Drive "$SystemDrive\"
            Write-Ok ((T "System Restore turned on for {0}." "{0} için Sistem Geri Yükleme açıldı.") -f $SystemDrive)
        } catch {
            Write-Warn ((T "Could not turn on System Restore: {0}" "Sistem Geri Yükleme açılamadı: {0}") -f $_.Exception.Message)
            return (Ask (T 'Install without a restore point?' 'Geri yükleme noktası olmadan kurulsun mu?') $false)
        }
    }

    # Windows makes at most one restore point per 24 hours by default and
    # silently skips the rest. Lift that limit for this one call.
    $description = T 'Before installing StickIn' 'StickIn kurulumundan önce'
    $oldFrequency = (Get-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -ErrorAction SilentlyContinue).SystemRestorePointCreationFrequency
    $failure = $null
    if (-not (Test-Path -LiteralPath $StateKey)) { New-Item -Path $StateKey | Out-Null }
    $savedValue = if ($null -ne $oldFrequency) { [string][int]$oldFrequency } else { 'none' }
    Set-ItemProperty -LiteralPath $StateKey -Name SavedRestoreFrequency -Value $savedValue
    try {
        Set-ItemProperty -LiteralPath $SrKey -Name SystemRestorePointCreationFrequency -Value 0 -Type DWord
        Write-Info (T 'Creating the restore point. This can take a minute...' 'Geri yükleme noktası oluşturuluyor. Bu bir dakika sürebilir...')
        Checkpoint-Computer -Description $description -RestorePointType APPLICATION_INSTALL -WarningAction SilentlyContinue
    } catch {
        $failure = $_.Exception.Message
    } finally {
        Restore-RestoreFrequency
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
        Write-Ok ((T "Restore point created: `"{0}`" ({1})." "Geri yükleme noktası oluşturuldu: `"{0}`" ({1}).") -f $description, $created)
        return $true
    }

    if ($failure) { Write-Warn ((T "Could not create a restore point: {0}" "Geri yükleme noktası oluşturulamadı: {0}") -f $failure) }
    else          { Write-Warn (T 'Windows did not create a restore point.' 'Windows geri yükleme noktası oluşturmadı.') }
    return (Ask (T 'Install without a restore point?' 'Geri yükleme noktası olmadan kurulsun mu?') $false)
}

# Deletes the DLLs earlier updates set aside; skips the ones still loaded.
function Remove-OldDlls {
    foreach ($f in @(Get-ChildItem -LiteralPath $System32 -Filter "$DllName.*old" -Force -ErrorAction SilentlyContinue)) {
        Remove-Item -LiteralPath $f.FullName -Force -ErrorAction SilentlyContinue
    }
}

function Install-Provider {
    Write-Step (T 'Install' 'Kurulum')

    $source = Join-Path $Here $DllName
    $target = Join-Path $System32 $DllName
    if (-not (Test-Path -LiteralPath $source)) { throw ((T "{0} is missing next to this script." "{0} bu dosyanın yanında yok.") -f $DllName) }

    # DLLs set aside by earlier updates (StickIn.dll.old, StickIn.dll.<id>.old).
    # One the sign-in screen still holds stays until a later install or uninstall.
    Remove-OldDlls
    try {
        Copy-Item -LiteralPath $source -Destination $target -Force
    } catch {
        # The sign-in screen may still hold the old DLL; a loaded DLL can be
        # renamed. A new name each time: an older .old may still be loaded too.
        Rename-Item -LiteralPath $target -NewName ("$DllName." + [Guid]::NewGuid().ToString('N') + '.old')
        Copy-Item -LiteralPath $source -Destination $target -Force
    }
    Write-Ok ((T "Copied {0} to {1}." "{0}, {1} klasörüne kopyalandı.") -f $DllName, $System32)

    # Before the registration: whoever needs the recovery command must have it.
    Copy-Item -LiteralPath (Join-Path $Here $RecoverName) -Destination (Join-Path $WindowsDir $RecoverName) -Force
    Write-Ok ((T "If the sign-in screen ever fails to open, type this in the recovery Command Prompt: {0}" "Giriş ekranı bir gün açılmazsa kurtarma Komut İstemi'ne şunu yazın: {0}") -f (Join-Path $WindowsDir 'stickin-off'))

    foreach ($old in @("$CpRoot\$OldClsid", "$ClsidRoot\$OldClsid")) {
        if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
    }
    $oldDll = Join-Path $System32 $OldDllName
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
    Write-Ok (T 'Registered the sign-in option.' 'Oturum açma seçeneği kaydedildi.')

    # Trace folder (used only when HKLM\SOFTWARE\StickIn\Trace=1): SYSTEM and
    # Administrators only. Created here so a standard user cannot create it
    # first; the provider refuses to write to it otherwise.
    $traceDir = Join-Path $ProgramData 'StickIn'
    $acl = New-Object System.Security.AccessControl.DirectorySecurity
    $acl.SetSecurityDescriptorSddlForm('O:BAG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)')
    $item = Get-Item -LiteralPath $traceDir -Force -ErrorAction SilentlyContinue
    if ($null -ne $item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        [IO.Directory]::Delete($traceDir, $false)   # removes the link only
        $item = $null
    }
    if ($null -ne $item -and -not (Test-AdminOwned $traceDir)) {
        # Made by another user. It is moved aside, never deleted: while an
        # administrator deletes inside it, that user could swap a subfolder
        # for a link and steer the delete to other files.
        $aside = 'StickIn.untrusted-' + [Guid]::NewGuid().ToString('N')
        try {
            Rename-Item -LiteralPath $traceDir -NewName $aside
            Write-Warn ((T 'Another user had made {0}; it was moved to {1}.' '{0} klasörünü başka bir kullanıcı oluşturmuştu; {1} adıyla kenara alındı.') -f $traceDir, $aside)
        } catch {
            Write-Warn ((T 'Could not move {0} aside: {1}' '{0} kenara alınamadı: {1}') -f $traceDir, $_.Exception.Message)
        }
    }
    # Created in one step together with its ACL, so there is no moment in
    # which another user could put something into it.
    [IO.Directory]::CreateDirectory($traceDir, $acl) | Out-Null
    if (Test-AdminOwned $traceDir) {
        Set-Acl -LiteralPath $traceDir -AclObject $acl
    } else {
        Write-Warn ((T 'The trace folder {0} is not owned by Administrators, so tracing stays off.' 'İzleme klasörü {0} yöneticilere ait değil; izleme kapalı kalır.') -f $traceDir)
    }

    # Own classic event log "StickIn" (Applications and Services Logs), with
    # the source "StickIn" whose messages are in the DLL.
    New-Item -Path "$LogKey\StickIn" -Force | Out-Null
    Set-ItemProperty -LiteralPath $LogKey -Name CustomSD -Value $LogSddl
    if ($null -eq (Get-ItemProperty -LiteralPath $LogKey -Name MaxSize -ErrorAction SilentlyContinue)) {
        Set-ItemProperty -LiteralPath $LogKey -Name MaxSize -Value 1048576 -Type DWord   # 1 MB, oldest events overwritten
        Set-ItemProperty -LiteralPath $LogKey -Name Retention -Value 0 -Type DWord
    }
    Set-ItemProperty -LiteralPath "$LogKey\StickIn" -Name EventMessageFile -Value "%SystemRoot%\System32\$DllName" -Type ExpandString
    Set-ItemProperty -LiteralPath "$LogKey\StickIn" -Name TypesSupported -Value 7 -Type DWord
    Write-Ok (T 'Registered the event log (Event Viewer: Applications and Services Logs > StickIn).' 'Olay günlüğü kaydedildi (Olay Görüntüleyicisi: Uygulama ve Hizmet Günlükleri > StickIn).')
}

try {
    $title = T 'StickIn setup' 'StickIn kurulumu'
    $dllPath = Join-Path $Here $DllName
    if (Test-Path -LiteralPath $dllPath) { $title += ' ' + (Get-Item -LiteralPath $dllPath).VersionInfo.ProductVersion }
    Write-Host $title -ForegroundColor White
    Write-Host ('-' * $title.Length)

    # The restore point step uses no other file of the package.
    if ($Step -ne 'RestorePoint') { Assert-PackageFolderSafe @($DllName, 'StickInKey.exe', $RecoverName) }

    if (-not [Environment]::Is64BitOperatingSystem) {
        throw (T 'This build is for 64-bit Windows only.' 'Bu sürüm sadece 64 bit Windows içindir.')
    }

    if ($Step -ne 'Provider' -and -not (New-RestorePointOnce)) {
        Write-Host ''
        Write-Host (T 'Nothing was installed.' 'Hiçbir şey kurulmadı.')
        exit 1
    }

    if ($Step -eq 'RestorePoint') { exit 0 }

    Install-Provider
    if ($Step -eq 'Provider') { exit 0 }

    Write-Step (T 'USB key' 'USB anahtar')
    if (Ask (T 'Create a USB key now?' 'Şimdi USB anahtar oluşturulsun mu?') $true) {
        & (Join-Path $Here 'StickInKey.exe')
    } else {
        Write-Info (T 'You can do it later with StickInKey.exe.' 'Daha sonra StickInKey.exe ile oluşturabilirsiniz.')
    }

    Write-Step (T 'Done' 'Bitti')
    Write-Info (T 'Lock the PC (Win+L) to try it. With the key plugged in, lifting the lock screen signs you in.' 'Denemek için bilgisayarı kilitleyin (Win+L). Anahtar takılıyken kilit ekranını kaldırmak oturumu açar.')
    Write-Info (T 'Without the key, use "Sign-in options" for your PIN or password as before.' 'Anahtar yoksa eskisi gibi "Oturum açma seçenekleri"nden PIN veya parolayla girin.')
    Write-Info (T 'Language: StickInKey.exe, option [4]. To remove: run Uninstall.cmd.' 'Dil: StickInKey.exe, [4] seçeneği. Kaldırmak için: Uninstall.cmd.')
    exit 0
} catch {
    Write-Host ''
    Write-Host ((T "Setup failed: {0}" "Kurulum başarısız: {0}") -f $_.Exception.Message) -ForegroundColor Red
    exit 1
}
