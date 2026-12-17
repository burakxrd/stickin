# Removes the USB key credential provider.
#
# Run through Uninstall.cmd (it asks for administrator rights). Removes the
# stored USB login records of all users, the registration and the DLL. The
# note that a restore point was made stays, so a reinstall does not make
# another one.

$ErrorActionPreference = 'Stop'
# Load PowerShell's own modules only. As administrator, a module folder that
# the user controls (Documents, or a PSModulePath they set) must not be used.
$env:PSModulePath = Join-Path $PSHOME 'Modules'

$Here        = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProductName = 'StickIn'
$DllName     = 'StickIn.dll'
$OldDllName  = 'SampleV2CredentialProvider.dll'   # name used by builds before the rename
$Clsids      = @('{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}', '{5fd3d285-0dd9-4362-8855-e0abaacd4af6}')
$StateKey    = 'HKLM:\SOFTWARE\StickIn'
$CpRoot      = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers'
$ClsidRoot   = 'HKLM:\SOFTWARE\Classes\CLSID'
$LogKey      = 'HKLM:\SYSTEM\CurrentControlSet\Services\EventLog\StickIn'
# Folders from Windows itself, not from environment variables: this script runs
# as administrator, and a program running as the user can change the user's
# environment variables (SystemRoot, ProgramData) to point at a folder it controls.
$System32    = [Environment]::SystemDirectory
$ProgramData = [Environment]::GetFolderPath('CommonApplicationData')

# Text language: HKLM\SOFTWARE\StickIn\Language ("tr" or "en"), else the Windows language.
# StickInKey.exe changes it (menu [3] or --language auto|en|tr).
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
    $title = T 'StickIn uninstall' 'Takgir kaldırma'
    Write-Host $title -ForegroundColor White
    Write-Host ('-' * $title.Length)

    $answer = (Read-Host (T 'Remove USB key login from this PC? [y/N]' 'USB anahtarla giriş bu bilgisayardan kaldırılsın mı? [e/H]')).Trim().ToLowerInvariant()
    if ($answer -notin @('y', 'yes', 'e', 'evet')) {
        Write-Host (T 'Nothing was changed.' 'Hiçbir şey değiştirilmedi.')
        exit 1
    }

    Write-Step (T 'Stored passwords' 'Saklanan parolalar')
    $tool = Join-Path $Here 'StickInKey.exe'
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
    if (Test-Path -LiteralPath "$StateKey\Blocked") { Remove-Item -LiteralPath "$StateKey\Blocked" -Recurse -Force }
    # The list of enrolled accounts goes once every record is gone; if some
    # could not be removed, it stays so a later --remove-all still finds them.
    if ($removedAll -and (Test-Path -LiteralPath "$StateKey\Enrolled")) { Remove-Item -LiteralPath "$StateKey\Enrolled" -Recurse -Force }
    Remove-ItemProperty -LiteralPath $StateKey -Name Trace -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $LogKey) {
        # The log goes with the DLL that holds its messages.
        & (Join-Path $System32 'cmd.exe') /d /c "`"$(Join-Path $System32 'wevtutil.exe')`" cl StickIn >nul 2>&1"
        Remove-Item -LiteralPath $LogKey -Recurse -Force
    }
    Write-Ok (T 'The sign-in option is removed.' 'Oturum açma seçeneği kaldırıldı.')

    Write-Step (T 'Files' 'Dosyalar')
    $target = Join-Path $System32 $DllName
    $oldDll = Join-Path $System32 $OldDllName
    foreach ($file in @($target, "$target.old", $oldDll)) {
        if (Test-Path -LiteralPath $file) {
            try {
                Remove-Item -LiteralPath $file -Force
            } catch {
                Write-Warn ((T "{0} is in use; it is no longer registered and can be deleted after a restart." "{0} kullanımda; artık kayıtlı değil, yeniden başlattıktan sonra silinebilir.") -f $file)
            }
        }
    }
    Remove-TraceDir
    Write-Ok (T 'Done. The winlogin.key file on your USB stick is now useless; you can delete it.' 'Bitti. USB bellekteki winlogin.key dosyası artık işe yaramaz, silebilirsiniz.')
    exit 0
} catch {
    Write-Host ''
    Write-Host ((T "Uninstall failed: {0}" "Kaldırma başarısız: {0}") -f $_.Exception.Message) -ForegroundColor Red
    exit 1
}
