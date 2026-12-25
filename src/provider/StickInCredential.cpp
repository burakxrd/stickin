//
// CStickInCredential: one USB key tile for one enrolled user.
//
// Based on the Microsoft SampleV2CredentialProvider (Copyright (c) Microsoft
// Corporation), reduced to what the USB key login needs.
//
// This file is UTF-8; the project builds with /utf-8.

#ifndef WIN32_NO_STATUS
#include <ntstatus.h>
#define WIN32_NO_STATUS
#endif
#include <unknwn.h>
#include <sddl.h>
#include "StickInCredential.h"
#include "../shared/AutoSignIn.h"
#include "../shared/EventLog.h"
#include "../shared/Lang.h"
#include "guid.h"
#include "Trace.h"

namespace
{
    // How recent user input must be for a SetSelected call to count as the
    // user lifting the lock screen curtain.
    constexpr DWORD kCurtainInputWindowMs = 2000;
    // Input this soon after LogonUI attached is still the Win+L that locked
    // the screen (the keys being let go), not the curtain being lifted.
    constexpr DWORD kLockKeysSettleMs = 500;

    DWORD LastInputTick()
    {
        LASTINPUTINFO lii = { sizeof(lii) };
        return GetLastInputInfo(&lii) ? lii.dwTime : 0;
    }

    using lang::Tx;

    PCWSTR StatusMessage(HRESULT hrKey)
    {
        switch (hrKey)
        {
        case S_OK:
            return autosignin::IsOn()
                ? Tx(L"USB key ready.", L"USB anahtar hazır.")
                : Tx(L"USB key ready. Press the arrow or ENTER to sign in.",
                     L"USB anahtar hazır. Girmek için oka ya da ENTER'a basın.");
        case usbkey::E_USBKEY_NO_DEVICE:
            return Tx(L"No USB key found. Plug it in, or use your PIN or password under \"Sign-in options\".",
                      L"USB anahtar algılanmadı. Anahtarı takın veya \"Oturum açma seçenekleri\"nden PIN veya parolayla girin.");
        case usbkey::E_USBKEY_NOT_RESPONDING:
            return Tx(L"A USB drive is not responding. Unplug it and plug it in again, or use your PIN or password under "
                      L"\"Sign-in options\".",
                      L"Bir USB sürücü yanıt vermiyor. Çıkarıp yeniden takın veya \"Oturum açma seçenekleri\"nden PIN veya "
                      L"parolayla girin.");
        case usbkey::E_USBKEY_BAD_FILE:
            return Tx(L"The key file on the USB stick is damaged. Create it again with StickInKey.",
                      L"USB'deki anahtar dosyası bozuk. StickInKey ile yeniden oluşturun.");
        case usbkey::E_USBKEY_OTHER_USER:
            return Tx(L"This USB key belongs to another user.",
                      L"Bu USB anahtar başka bir kullanıcıya ait.");
        case usbkey::E_USBKEY_NO_SERIAL:
            return Tx(L"Could not read the serial number of this USB stick.",
                      L"Bu USB belleğin seri numarası okunamadı.");
        case usbkey::E_USBKEY_NOT_ENROLLED:
            return Tx(L"This user has no USB key on this PC.",
                      L"Bu bilgisayarda bu kullanıcı için USB anahtar kaydı yok.");
        case usbkey::E_USBKEY_MISMATCH:
            return Tx(L"This USB key does not match the record on this PC (a copy or an old key).",
                      L"USB anahtar bu bilgisayardaki kayıtla eşleşmiyor (kopya veya eski anahtar).");
        case S_FALSE: // key usable, but the last attempt failed
            return Tx(L"The last sign-in attempt failed. Press \"Sign in\" to try again, or unplug and replug the USB key.",
                      L"Son giriş denemesi başarısız oldu. Tekrar denemek için \"Giriş\"e basın veya USB'yi çıkarıp takın.");
        case usbkey::E_USBKEY_UNSUPPORTED_ACCOUNT:
            return Tx(L"This is a domain, work or school account. The USB key works only with local and Microsoft "
                      L"accounts; use your PIN or password under \"Sign-in options\".",
                      L"Bu hesap etki alanı, iş veya okul hesabı. USB anahtar sadece yerel ve Microsoft hesaplarıyla "
                      L"çalışır; \"Oturum açma seçenekleri\"nden PIN veya parolayla girin.");
        case usbkey::E_USBKEY_BLOCKED:
            return Tx(L"Windows rejected the password on this key (it may have changed). The key is turned off so "
                      L"the account is not locked. Create it again with StickInKey.",
                      L"Bu anahtardaki parola reddedildi (parola değişmiş olabilir). Hesabın kilitlenmemesi için "
                      L"anahtar devre dışı. StickInKey ile yeniden kaydedin.");
        default:
            return Tx(L"Could not read the USB key.", L"USB anahtar okunamadı.");
        }
    }

    // Why Windows refused the last logon from the key, and what the user can
    // do. Only states Windows itself shows to anyone who types the right
    // password; nothing about the key or the stored password.
    PCWSTR FailureMessage(NTSTATUS ntsStatus, NTSTATUS ntsSubstatus)
    {
        NTSTATUS nts = (ntsStatus == STATUS_ACCOUNT_RESTRICTION && ntsSubstatus != STATUS_SUCCESS) ? ntsSubstatus : ntsStatus;
        switch (nts)
        {
        case STATUS_PASSWORD_MUST_CHANGE:
        case STATUS_PASSWORD_EXPIRED:
            return Tx(L"Windows wants a new password for this account, and the USB key cannot change it. Choose the "
                      L"password icon under \"Sign-in options\" and type your current password; Windows then asks for "
                      L"a new one. After that, create the USB key again with StickInKey.",
                      L"Windows bu hesap için yeni bir parola istiyor; USB anahtar parolayı değiştiremez. \"Oturum açma "
                      L"seçenekleri\"nden parola simgesini seçip şu anki parolanızı yazın, Windows yeni parolayı "
                      L"soracak. Sonra USB anahtarı StickInKey ile yeniden oluşturun.");
        case STATUS_ACCOUNT_LOCKED_OUT:
            return Tx(L"The account is locked for a while after too many wrong passwords. When the lock ends, unplug "
                      L"and replug the USB key or press \"Sign in\".",
                      L"Çok fazla yanlış parola denendiği için hesap bir süreliğine kilitlendi. Kilit kalkınca USB'yi "
                      L"çıkarıp takın veya \"Giriş\"e basın.");
        case STATUS_ACCOUNT_DISABLED:
            return Tx(L"This account is turned off. An administrator has to turn it on again.",
                      L"Bu hesap devre dışı bırakılmış. Bir yöneticinin hesabı yeniden açması gerekiyor.");
        case STATUS_ACCOUNT_EXPIRED:
            return Tx(L"This account has expired. An administrator has to extend it.",
                      L"Bu hesabın kullanım süresi dolmuş. Bir yöneticinin süreyi uzatması gerekiyor.");
        case STATUS_INVALID_LOGON_HOURS:
            return Tx(L"This account cannot sign in at this time (set by an administrator).",
                      L"Bu hesap şu saatte oturum açamaz (yönetici kısıtlaması).");
        case STATUS_INVALID_WORKSTATION:
        case STATUS_LOGON_TYPE_NOT_GRANTED:
            return Tx(L"This account is not allowed to sign in on this PC (set by an administrator).",
                      L"Bu hesabın bu bilgisayarda oturum açma izni yok (yönetici kısıtlaması).");
        default:
            return StatusMessage(S_FALSE);
        }
    }

    // Whether ReportResult should show FailureMessage in a dialog. Not for an
    // expired password (LogonUI shows its own dialog for it) and not for a
    // status we have no text for (LogonUI's own message says more than ours).
    bool ShowFailureDialog(NTSTATUS ntsStatus, NTSTATUS ntsSubstatus)
    {
        NTSTATUS nts = (ntsStatus == STATUS_ACCOUNT_RESTRICTION && ntsSubstatus != STATUS_SUCCESS) ? ntsSubstatus : ntsStatus;
        return nts != STATUS_PASSWORD_MUST_CHANGE && nts != STATUS_PASSWORD_EXPIRED &&
               FailureMessage(ntsStatus, ntsSubstatus) != StatusMessage(S_FALSE);
    }
}

CStickInCredential::CStickInCredential():
    _cRef(1),
    _cpus(CPUS_INVALID),
    _pszUserSid(nullptr),
    _pszQualifiedUserName(nullptr),
    _pCredProvCredentialEvents(nullptr),
    _fIsLocalUser(false),
    _fRecordSubmitted(false),
    _ntsLastFailure(STATUS_SUCCESS),
    _ntsLastFailureSub(STATUS_SUCCESS),
    _fMemBlocked(false),
    _fSupportedAccount(false),
    _fMicrosoftAccount(false),
    _pAutoLogonSink(nullptr),
    _dwInputAtAdvise(0),
    _dwAdviseTick(0),
    _hrLoggedKey(S_OK)
{
    DllAddRef();

    ZeroMemory(_rgCredProvFieldDescriptors, sizeof(_rgCredProvFieldDescriptors));
    ZeroMemory(_rgFieldStatePairs, sizeof(_rgFieldStatePairs));
    ZeroMemory(_rgFieldStrings, sizeof(_rgFieldStrings));
    ZeroMemory(_rgbSubmittedRecordId, sizeof(_rgbSubmittedRecordId));
    ZeroMemory(_rgbMemBlockedId, sizeof(_rgbMemBlockedId));
    _szLogName[0] = L'\0';
}

CStickInCredential::~CStickInCredential()
{
    for (DWORD i = 0; i < ARRAYSIZE(_rgFieldStrings); i++)
    {
        CoTaskMemFree(_rgFieldStrings[i]);
        CoTaskMemFree(_rgCredProvFieldDescriptors[i].pszLabel);
    }
    CoTaskMemFree(_pszUserSid);
    CoTaskMemFree(_pszQualifiedUserName);
    if (_pCredProvCredentialEvents)
    {
        _pCredProvCredentialEvents->Release();
    }
    DllRelease();
}

HRESULT CStickInCredential::Initialize(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
                                      _In_ CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR const *rgcpfd,
                                      _In_ FIELD_STATE_PAIR const *rgfsp,
                                      _In_ ICredentialProviderUser *pcpUser)
{
    HRESULT hr = S_OK;
    _cpus = cpus;
    // LogonUI may select the tile before it calls Advise.
    _TakeInputBaseline();

    GUID guidProvider;
    if (SUCCEEDED(pcpUser->GetProviderID(&guidProvider)))
    {
        _fIsLocalUser = (guidProvider == Identity_LocalUserProvider);
    }

    for (DWORD i = 0; SUCCEEDED(hr) && i < ARRAYSIZE(_rgCredProvFieldDescriptors); i++)
    {
        _rgFieldStatePairs[i] = rgfsp[i];
        hr = FieldDescriptorCopy(rgcpfd[i], &_rgCredProvFieldDescriptors[i]);
    }

    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(Tx(L"StickIn USB key", L"StickIn USB anahtar"), &_rgFieldStrings[SFI_LABEL]);
    }
    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(Tx(L"Sign in with USB key", L"USB anahtarla giriş"), &_rgFieldStrings[SFI_LARGE_TEXT]);
    }
    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(StatusMessage(usbkey::E_USBKEY_NO_DEVICE), &_rgFieldStrings[SFI_STATUS_TEXT]);
    }
    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(Tx(L"Sign in", L"Giriş"), &_rgFieldStrings[SFI_SUBMIT_BUTTON]);
    }
    if (SUCCEEDED(hr))
    {
        hr = pcpUser->GetStringValue(PKEY_Identity_QualifiedUserName, &_pszQualifiedUserName);
    }
    if (SUCCEEDED(hr))
    {
        hr = pcpUser->GetSid(&_pszUserSid);
    }
    if (SUCCEEDED(hr))
    {
        // Local accounts, and local accounts linked to a Microsoft account.
        // Domain and work/school accounts are refused. LogonUI lists a
        // Microsoft account under the Microsoft identity provider, a plain
        // local account under the local one; anything else is refused too.
        usbkey::AccountKind kind = usbkey::GetAccountKind(_pszUserSid);
        _fMicrosoftAccount = !_fIsLocalUser && kind == usbkey::AccountKind::MicrosoftAccount &&
                             _wcsnicmp(_pszQualifiedUserName, L"MicrosoftAccount\\", 17) == 0;
        _fSupportedAccount = (_fIsLocalUser && kind == usbkey::AccountKind::Local) || _fMicrosoftAccount;
        Trace(L"C account supported=%d msa=%d localProvider=%d", _fSupportedAccount ? 1 : 0,
              _fMicrosoftAccount ? 1 : 0, _fIsLocalUser ? 1 : 0);

        // Name for the event log: COMPUTER\user, never a Microsoft account's
        // e-mail address.
        _SetLogName();
    }
    return hr;
}

HRESULT CStickInCredential::Advise(_In_ ICredentialProviderCredentialEvents *pcpce)
{
    Trace(L"C Advise");
    _TakeInputBaseline();
    if (_pCredProvCredentialEvents != nullptr)
    {
        _pCredProvCredentialEvents->Release();
        _pCredProvCredentialEvents = nullptr;
    }
    return pcpce->QueryInterface(IID_PPV_ARGS(&_pCredProvCredentialEvents));
}

void CStickInCredential::_TakeInputBaseline()
{
    _dwInputAtAdvise = LastInputTick();
    _dwAdviseTick = GetTickCount();
}

HRESULT CStickInCredential::UnAdvise()
{
    Trace(L"C UnAdvise");
    if (_pCredProvCredentialEvents)
    {
        _pCredProvCredentialEvents->Release();
    }
    _pCredProvCredentialEvents = nullptr;
    return S_OK;
}

void CStickInCredential::_SetStatus(_In_ PCWSTR pszStatus)
{
    if (_rgFieldStrings[SFI_STATUS_TEXT] && wcscmp(_rgFieldStrings[SFI_STATUS_TEXT], pszStatus) == 0)
    {
        return;
    }
    PWSTR pszNew = nullptr;
    if (SUCCEEDED(SHStrDupW(pszStatus, &pszNew)))
    {
        CoTaskMemFree(_rgFieldStrings[SFI_STATUS_TEXT]);
        _rgFieldStrings[SFI_STATUS_TEXT] = pszNew;
        if (_pCredProvCredentialEvents)
        {
            _pCredProvCredentialEvents->SetFieldString(this, SFI_STATUS_TEXT, pszNew);
        }
    }
}

// Opens the key for this user. Optionally returns the record id and the
// password (caller frees it with usbkey::FreePassword).
HRESULT CStickInCredential::_CheckKey(_Out_writes_bytes_opt_(usbkey::kRecordIdBytes) BYTE* pRecordId,
                                     _Outptr_opt_result_maybenull_ PWSTR* ppszPassword)
{
    if (ppszPassword)
    {
        *ppszPassword = nullptr;
    }
    if (_pszUserSid == nullptr)
    {
        return E_UNEXPECTED;
    }
    if (!_fSupportedAccount)
    {
        return usbkey::E_USBKEY_UNSUPPORTED_ACCOUNT;
    }

    PWSTR pszPassword = nullptr;
    BYTE recordId[usbkey::kRecordIdBytes] = {};
    HRESULT hr = usbkey::UnlockPassword(_pszUserSid, &pszPassword, recordId);
    if (SUCCEEDED(hr) && _fMemBlocked && memcmp(recordId, _rgbMemBlockedId, sizeof(recordId)) == 0)
    {
        hr = usbkey::E_USBKEY_BLOCKED;
    }
    if (SUCCEEDED(hr))
    {
        if (pRecordId)
        {
            CopyMemory(pRecordId, recordId, sizeof(recordId));
        }
        if (ppszPassword)
        {
            *ppszPassword = pszPassword;
            pszPassword = nullptr;
        }
    }
    usbkey::FreePassword(pszPassword);
    SecureZeroMemory(recordId, sizeof(recordId));
    return hr;
}

// COMPUTER\user of this tile's SID, or the SID itself.
void CStickInCredential::_SetLogName()
{
    StringCchCopyW(_szLogName, ARRAYSIZE(_szLogName), _pszUserSid);
    PSID pSid = nullptr;
    if (ConvertStringSidToSidW(_pszUserSid, &pSid))
    {
        WCHAR szName[UNLEN + 1];
        WCHAR szDomain[DNLEN + 1];
        DWORD cchName = ARRAYSIZE(szName);
        DWORD cchDomain = ARRAYSIZE(szDomain);
        SID_NAME_USE use;
        if (LookupAccountSidW(nullptr, pSid, szName, &cchName, szDomain, &cchDomain, &use))
        {
            StringCchPrintfW(_szLogName, ARRAYSIZE(_szLogName), L"%s\\%s", szDomain, szName);
        }
        LocalFree(pSid);
    }
}

// Logs a key that was refused, once per change of state: a copy left
// plugged in is logged once, not on every status refresh.
void CStickInCredential::_LogKeyState(HRESULT hrKey)
{
    // A drive that does not answer says nothing new about the key.
    if (hrKey == _hrLoggedKey || hrKey == usbkey::E_USBKEY_NOT_RESPONDING)
    {
        return;
    }
    _hrLoggedKey = hrKey;
    if (hrKey == usbkey::E_USBKEY_MISMATCH)
    {
        eventlog::Report(MSG_KEY_MISMATCH, _pszUserSid, _szLogName);
    }
    else if (hrKey == usbkey::E_USBKEY_BAD_FILE)
    {
        eventlog::Report(MSG_KEY_DAMAGED, _pszUserSid, _szLogName);
    }
}

HRESULT CStickInCredential::RefreshStatus()
{
    HRESULT hrKey = _CheckKey(nullptr, nullptr);
    _LogKeyState(hrKey);
    Trace(L"C RefreshStatus hr=0x%08lX suppress=%d", static_cast<unsigned long>(hrKey), _retry.IsSuppressed() ? 1 : 0);
    _SetStatus((SUCCEEDED(hrKey) && _retry.IsSuppressed()) ? FailureMessage(_ntsLastFailure, _ntsLastFailureSub)
                                                          : StatusMessage(hrKey));
    return hrKey;
}

void CStickInCredential::OnKeyInserted(DWORD dwDriveMask)
{
    // Not suppressed: nothing to lift, no need to read the sticks.
    if (!_retry.IsSuppressed() || _pszUserSid == nullptr)
    {
        return;
    }
    // Another user's stick, a copy or a made-up key file with this SID does
    // not open the record, so it leaves the failure in place.
    HRESULT hr = usbkey::CheckKeyOnDrives(_pszUserSid, dwDriveMask);
    Trace(L"C OnKeyInserted mask=0x%lx own=0x%08lX", dwDriveMask, static_cast<unsigned long>(hr));
    if (_retry.OnInsert(SUCCEEDED(hr)))
    {
        _ntsLastFailure = STATUS_SUCCESS;
        _ntsLastFailureSub = STATUS_SUCCESS;
    }
}

bool CStickInCredential::CanAutoLogon()
{
    return SUCCEEDED(RefreshStatus()) && !_retry.IsSuppressed();
}

// LogonUI selects the tile once behind the lock screen curtain and again when
// the user lifts the curtain. When unlocking it ignores pbAutoLogon from
// SetSelected (seen on Windows 11 26300 and Windows 10 19045), but at boot
// it honours it at once, before the curtain is lifted. So SetSelected never asks for autologon
// itself. When the selection follows fresh user input (the curtain being
// lifted, or the user picking this tile) we ask the provider to re-enumerate
// and autologon from GetCredentialCount, which LogonUI honours in both cases.
// Input from before LogonUI attached, or in the first kLockKeysSettleMs after
// it (the Win+L itself, its keys being let go), does not count.
HRESULT CStickInCredential::SetSelected(_Out_ BOOL* pbAutoLogon)
{
    *pbAutoLogon = FALSE;
    bool fCanAutoLogon = CanAutoLogon();

    DWORD dwInput = LastInputTick();
    bool fUserLifted = dwInput != 0 && dwInput != _dwInputAtAdvise &&
                       (dwInput - _dwAdviseTick) >= kLockKeysSettleMs &&
                       (dwInput - _dwAdviseTick) < 0x80000000 &&
                       (GetTickCount() - dwInput) < kCurtainInputWindowMs;
    // With automatic sign-in off, the tile waits for its button.
    if (fCanAutoLogon && fUserLifted && _pAutoLogonSink && autosignin::IsOn())
    {
        _pAutoLogonSink->RequestAutoLogon();
    }
    Trace(L"C SetSelected canAutoLogon=%d userLifted=%d", fCanAutoLogon ? 1 : 0, fUserLifted ? 1 : 0);
    return S_OK;
}

HRESULT CStickInCredential::SetDeselected()
{
    Trace(L"C SetDeselected");
    return S_OK;
}

HRESULT CStickInCredential::GetFieldState(DWORD dwFieldID,
                                         _Out_ CREDENTIAL_PROVIDER_FIELD_STATE *pcpfs,
                                         _Out_ CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE *pcpfis)
{
    if (dwFieldID < ARRAYSIZE(_rgFieldStatePairs))
    {
        *pcpfs = _rgFieldStatePairs[dwFieldID].cpfs;
        *pcpfis = _rgFieldStatePairs[dwFieldID].cpfis;
        return S_OK;
    }
    return E_INVALIDARG;
}

HRESULT CStickInCredential::GetStringValue(DWORD dwFieldID, _Outptr_result_nullonfailure_ PWSTR *ppwsz)
{
    *ppwsz = nullptr;
    if (dwFieldID < ARRAYSIZE(_rgFieldStrings) && _rgFieldStrings[dwFieldID] != nullptr)
    {
        return SHStrDupW(_rgFieldStrings[dwFieldID], ppwsz);
    }
    return E_INVALIDARG;
}

HRESULT CStickInCredential::GetBitmapValue(DWORD dwFieldID, _Outptr_result_nullonfailure_ HBITMAP *phbmp)
{
    *phbmp = nullptr;
    if (SFI_TILEIMAGE != dwFieldID)
    {
        return E_INVALIDARG;
    }
    HBITMAP hbmp = LoadBitmap(HINST_THISDLL, MAKEINTRESOURCE(IDB_TILE_IMAGE));
    if (hbmp == nullptr)
    {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    *phbmp = hbmp;
    return S_OK;
}

HRESULT CStickInCredential::GetSubmitButtonValue(DWORD dwFieldID, _Out_ DWORD* pdwAdjacentTo)
{
    if (SFI_SUBMIT_BUTTON == dwFieldID)
    {
        *pdwAdjacentTo = SFI_LARGE_TEXT;
        return S_OK;
    }
    return E_INVALIDARG;
}

// The tile has no edit, checkbox, combobox or command link fields.
HRESULT CStickInCredential::SetStringValue(DWORD, _In_ PCWSTR)
{
    return E_NOTIMPL;
}

HRESULT CStickInCredential::GetCheckboxValue(DWORD, _Out_ BOOL *pbChecked, _Outptr_result_nullonfailure_ PWSTR *ppwszLabel)
{
    *pbChecked = FALSE;
    *ppwszLabel = nullptr;
    return E_NOTIMPL;
}

HRESULT CStickInCredential::SetCheckboxValue(DWORD, BOOL)
{
    return E_NOTIMPL;
}

HRESULT CStickInCredential::GetComboBoxValueCount(DWORD, _Out_ DWORD *pcItems, _Deref_out_range_(<, *pcItems) _Out_ DWORD *pdwSelectedItem)
{
    *pcItems = 0;
    *pdwSelectedItem = 0;
    return E_NOTIMPL;
}

HRESULT CStickInCredential::GetComboBoxValueAt(DWORD, DWORD, _Outptr_result_nullonfailure_ PWSTR *ppwszItem)
{
    *ppwszItem = nullptr;
    return E_NOTIMPL;
}

HRESULT CStickInCredential::SetComboBoxSelectedValue(DWORD, DWORD)
{
    return E_NOTIMPL;
}

HRESULT CStickInCredential::CommandLinkClicked(DWORD)
{
    return E_NOTIMPL;
}

HRESULT CStickInCredential::GetSerialization(_Out_ CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* pcpgsr,
    _Out_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* pcpcs,
    _Outptr_result_maybenull_ PWSTR* ppwszOptionalStatusText,
    _Out_ CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon)
{
    *pcpgsr = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
    *ppwszOptionalStatusText = nullptr;
    *pcpsiOptionalStatusIcon = CPSI_NONE;
    ZeroMemory(pcpcs, sizeof(*pcpcs));
    _fRecordSubmitted = false;

    if (_pszUserSid == nullptr || _pszQualifiedUserName == nullptr)
    {
        return E_UNEXPECTED;
    }

    PWSTR pwzPassword = nullptr;
    BYTE recordId[usbkey::kRecordIdBytes] = {};
    HRESULT hrKey = _CheckKey(recordId, &pwzPassword);
    Trace(L"C GetSerialization key hr=0x%08lX", static_cast<unsigned long>(hrKey));
    _LogKeyState(hrKey);
    _SetStatus(StatusMessage(hrKey));
    if (FAILED(hrKey))
    {
        // Not a logon failure: tell the user why and stay on the tile.
        SHStrDupW(StatusMessage(hrKey), ppwszOptionalStatusText);
        *pcpsiOptionalStatusIcon = CPSI_ERROR;
        return S_OK;
    }

    HRESULT hr;
    // Only local and Microsoft accounts get here (_CheckKey refuses the rest).
    PWSTR pwzProtectedPassword = nullptr;
    hr = ProtectIfNecessaryAndCopyPassword(pwzPassword, _cpus, &pwzProtectedPassword);
    if (SUCCEEDED(hr) && !_fMicrosoftAccount)
    {
        // Local account: KERB_INTERACTIVE_UNLOCK_LOGON for COMPUTER\user.
        PWSTR pszDomain;
        PWSTR pszUsername;
        hr = SplitDomainAndUsername(_pszQualifiedUserName, &pszDomain, &pszUsername);
        if (SUCCEEDED(hr))
        {
            KERB_INTERACTIVE_UNLOCK_LOGON kiul;
            hr = KerbInteractiveUnlockLogonInit(pszDomain, pszUsername, pwzProtectedPassword, _cpus, &kiul);
            if (SUCCEEDED(hr))
            {
                hr = KerbInteractiveUnlockLogonPack(kiul, &pcpcs->rgbSerialization, &pcpcs->cbSerialization);
            }
            CoTaskMemFree(pszDomain);
            CoTaskMemFree(pszUsername);
        }
    }
    else if (SUCCEEDED(hr))
    {
        // Microsoft account: identity provider credentials for
        // MicrosoftAccount\<e-mail>, as in Microsoft's credential provider sample.
        // CRED_PACK_PROTECTED_CREDENTIALS protects the password itself.
        hr = _PackIdentityProviderCredentials(pwzPassword, pcpcs);
    }
    usbkey::FreePassword(pwzProtectedPassword);
    Trace(L"C serialize %s hr=0x%08lX", _fMicrosoftAccount ? L"msa" : L"local", static_cast<unsigned long>(hr));

    if (SUCCEEDED(hr))
    {
        ULONG ulAuthPackage;
        hr = RetrieveNegotiateAuthPackage(&ulAuthPackage);
        if (SUCCEEDED(hr))
        {
            pcpcs->ulAuthenticationPackage = ulAuthPackage;
            pcpcs->clsidCredentialProvider = CLSID_StickIn;
            *pcpgsr = CPGSR_RETURN_CREDENTIAL_FINISHED;
            _fRecordSubmitted = true;
            CopyMemory(_rgbSubmittedRecordId, recordId, sizeof(recordId));
        }
    }

    if (FAILED(hr))
    {
        if (pcpcs->rgbSerialization)
        {
            SecureZeroMemory(pcpcs->rgbSerialization, pcpcs->cbSerialization);
            CoTaskMemFree(pcpcs->rgbSerialization);
        }
        pcpcs->rgbSerialization = nullptr;
        pcpcs->cbSerialization = 0;
        *pcpgsr = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
    }

    usbkey::FreePassword(pwzPassword);
    SecureZeroMemory(recordId, sizeof(recordId));
    Trace(L"C GetSerialization hr=0x%08lX response=%d", static_cast<unsigned long>(hr), static_cast<int>(*pcpgsr));
    return hr;
}

// Packs MicrosoftAccount\<e-mail> and the password with
// CredPackAuthenticationBuffer into pcpcs->rgbSerialization.
HRESULT CStickInCredential::_PackIdentityProviderCredentials(_In_ PCWSTR pwzPlainPassword,
                                                            _Inout_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* pcpcs)
{
    const DWORD dwFlags = CRED_PACK_PROTECTED_CREDENTIALS | CRED_PACK_ID_PROVIDER_CREDENTIALS;
    PWSTR pwzPassword = const_cast<PWSTR>(pwzPlainPassword);
    DWORD cb = 0;
    if (CredPackAuthenticationBufferW(dwFlags, _pszQualifiedUserName, pwzPassword, nullptr, &cb) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER)
    {
        return E_UNEXPECTED;
    }
    BYTE* pb = static_cast<BYTE*>(CoTaskMemAlloc(cb));
    if (pb == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    if (!CredPackAuthenticationBufferW(dwFlags, _pszQualifiedUserName, pwzPassword, pb, &cb))
    {
        HRESULT hr = HRESULT_FROM_WIN32(GetLastError());
        SecureZeroMemory(pb, cb);
        CoTaskMemFree(pb);
        return FAILED(hr) ? hr : E_FAIL;
    }
    pcpcs->rgbSerialization = pb;
    pcpcs->cbSerialization = cb;
    return S_OK;
}

HRESULT CStickInCredential::ReportResult(NTSTATUS ntsStatus,
                                        NTSTATUS ntsSubstatus,
                                        _Outptr_result_maybenull_ PWSTR *ppwszOptionalStatusText,
                                        _Out_ CREDENTIAL_PROVIDER_STATUS_ICON *pcpsiOptionalStatusIcon)
{
    Trace(L"C ReportResult status=0x%08lX sub=0x%08lX", static_cast<unsigned long>(ntsStatus), static_cast<unsigned long>(ntsSubstatus));
    *ppwszOptionalStatusText = nullptr;
    *pcpsiOptionalStatusIcon = CPSI_NONE;

    bool fSubmitted = _fRecordSubmitted;
    _fRecordSubmitted = false;

    // A Microsoft account may report a wrong password as STATUS_WRONG_PASSWORD.
    bool fWrongPassword = ntsStatus == STATUS_LOGON_FAILURE || ntsStatus == STATUS_WRONG_PASSWORD;

    // Whatever the reason, do not auto-submit again until this user's own
    // key is replugged. Event 102 only for the first failure since then: a
    // press of the tile's button that fails the same way is not logged again.
    bool fFailure = fSubmitted && ntsStatus != STATUS_SUCCESS;
    bool fLogFailure = fFailure && _retry.OnFailure();

    if (fSubmitted)
    {
        if (ntsStatus == STATUS_SUCCESS)
        {
            eventlog::Report(MSG_KEY_LOGON, _pszUserSid, _szLogName);
        }
        else if (fWrongPassword)
        {
            eventlog::Report(MSG_KEY_BLOCKED, _pszUserSid, _szLogName);
        }
        else if (fLogFailure)
        {
            WCHAR szStatus[16];
            StringCchPrintfW(szStatus, ARRAYSIZE(szStatus), L"0x%08lX", static_cast<unsigned long>(ntsStatus));
            eventlog::Report(MSG_KEY_LOGON_FAILED, _pszUserSid, _szLogName, szStatus);
        }
        else
        {
            Trace(L"C ReportResult same failure again: event 102 already logged for this plug-in");
        }
    }

    if (fFailure)
    {
        _ntsLastFailure = ntsStatus;
        _ntsLastFailureSub = ntsSubstatus;
    }

    // A wrong password from the key: block this record so it is never sent
    // again. Without this, autologon would retry the stale password and the
    // lockout policy would lock the account. The in-memory block covers a
    // failed registry write.
    if (fSubmitted && fWrongPassword && _pszUserSid)
    {
        _fMemBlocked = true;
        CopyMemory(_rgbMemBlockedId, _rgbSubmittedRecordId, sizeof(_rgbMemBlockedId));
        usbkey::BlockRecord(_pszUserSid, _rgbSubmittedRecordId);
        SecureZeroMemory(_rgbSubmittedRecordId, sizeof(_rgbSubmittedRecordId));
        PCWSTR pszMessage = StatusMessage(usbkey::E_USBKEY_BLOCKED);
        _SetStatus(pszMessage);
        if (SUCCEEDED(SHStrDupW(pszMessage, ppwszOptionalStatusText)))
        {
            *pcpsiOptionalStatusIcon = CPSI_ERROR;
        }
        return S_OK;
    }

    if (fSubmitted && ntsStatus != STATUS_SUCCESS)
    {
        PCWSTR pszMessage = FailureMessage(ntsStatus, ntsSubstatus);
        _SetStatus(pszMessage);
        if (ShowFailureDialog(ntsStatus, ntsSubstatus) && SUCCEEDED(SHStrDupW(pszMessage, ppwszOptionalStatusText)))
        {
            *pcpsiOptionalStatusIcon = CPSI_WARNING;
        }
    }
    return S_OK;
}

HRESULT CStickInCredential::GetUserSid(_Outptr_result_nullonfailure_ PWSTR *ppszSid)
{
    *ppszSid = nullptr;
    if (_pszUserSid != nullptr)
    {
        return SHStrDupW(_pszUserSid, ppszSid);
    }
    return E_UNEXPECTED;
}
