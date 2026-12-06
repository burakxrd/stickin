//
// CSampleCredential: one USB key tile for one enrolled user.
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
#include "CSampleCredential.h"
#include "guid.h"
#include "Trace.h"

namespace
{
    // How recent user input must be for a SetSelected call to count as the
    // user lifting the lock screen curtain.
    constexpr DWORD kCurtainInputWindowMs = 2000;

    DWORD LastInputTick()
    {
        LASTINPUTINFO lii = { sizeof(lii) };
        return GetLastInputInfo(&lii) ? lii.dwTime : 0;
    }

    PCWSTR StatusMessage(HRESULT hrKey)
    {
        switch (hrKey)
        {
        case S_OK:
            return L"USB anahtar hazır.";
        case usbkey::E_USBKEY_NO_DEVICE:
            return L"USB anahtar algılanmadı. Anahtarı takın veya \"Oturum açma seçenekleri\"nden parolayla girin.";
        case usbkey::E_USBKEY_BAD_FILE:
            return L"USB'deki anahtar dosyası bozuk. ProvisioningTool ile yeniden oluşturun.";
        case usbkey::E_USBKEY_OTHER_USER:
            return L"Bu USB anahtar başka bir kullanıcıya ait.";
        case usbkey::E_USBKEY_NO_SERIAL:
            return L"Bu USB belleğin seri numarası okunamadı.";
        case usbkey::E_USBKEY_NOT_ENROLLED:
            return L"Bu bilgisayarda bu kullanıcı için USB anahtar kaydı yok.";
        case usbkey::E_USBKEY_MISMATCH:
            return L"USB anahtar bu bilgisayardaki kayıtla eşleşmiyor (kopya veya eski anahtar).";
        case S_FALSE: // key usable, but the last attempt failed
            return L"Son giriş denemesi başarısız oldu. Tekrar denemek için \"Giriş\"e basın veya USB'yi çıkarıp takın.";
        case usbkey::E_USBKEY_UNSUPPORTED_ACCOUNT:
            return L"Bu hesap iş veya okul hesabı. USB anahtar sadece yerel ve Microsoft hesaplarıyla çalışır; "
                   L"\"Oturum açma seçenekleri\"nden girin.";
        case usbkey::E_USBKEY_BLOCKED:
            return L"Bu anahtardaki parola reddedildi (parola değişmiş olabilir). Hesabın kilitlenmemesi için "
                   L"anahtar devre dışı. ProvisioningTool ile yeniden kaydedin.";
        default:
            return L"USB anahtar okunamadı.";
        }
    }
}

CSampleCredential::CSampleCredential():
    _cRef(1),
    _cpus(CPUS_INVALID),
    _pszUserSid(nullptr),
    _pszQualifiedUserName(nullptr),
    _pCredProvCredentialEvents(nullptr),
    _fIsLocalUser(false),
    _fRecordSubmitted(false),
    _fSuppressAutoLogon(false),
    _fMemBlocked(false),
    _fSupportedAccount(false),
    _fMicrosoftAccount(false),
    _pAutoLogonSink(nullptr),
    _dwInputAtAdvise(0)
{
    DllAddRef();

    ZeroMemory(_rgCredProvFieldDescriptors, sizeof(_rgCredProvFieldDescriptors));
    ZeroMemory(_rgFieldStatePairs, sizeof(_rgFieldStatePairs));
    ZeroMemory(_rgFieldStrings, sizeof(_rgFieldStrings));
    ZeroMemory(_rgbSubmittedRecordId, sizeof(_rgbSubmittedRecordId));
    ZeroMemory(_rgbMemBlockedId, sizeof(_rgbMemBlockedId));
}

CSampleCredential::~CSampleCredential()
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

HRESULT CSampleCredential::Initialize(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
                                      _In_ CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR const *rgcpfd,
                                      _In_ FIELD_STATE_PAIR const *rgfsp,
                                      _In_ ICredentialProviderUser *pcpUser)
{
    HRESULT hr = S_OK;
    _cpus = cpus;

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
        hr = SHStrDupW(L"USB Anahtar", &_rgFieldStrings[SFI_LABEL]);
    }
    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(L"USB Anahtar ile Giriş", &_rgFieldStrings[SFI_LARGE_TEXT]);
    }
    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(StatusMessage(usbkey::E_USBKEY_NO_DEVICE), &_rgFieldStrings[SFI_STATUS_TEXT]);
    }
    if (SUCCEEDED(hr))
    {
        hr = SHStrDupW(L"Giriş", &_rgFieldStrings[SFI_SUBMIT_BUTTON]);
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
        // Domain and work/school accounts are not supported (untested).
        usbkey::AccountKind kind = usbkey::GetAccountKind(_pszUserSid);
        _fMicrosoftAccount = kind == usbkey::AccountKind::MicrosoftAccount;
        _fSupportedAccount = (kind == usbkey::AccountKind::Local && _fIsLocalUser) || _fMicrosoftAccount;
        PCWSTR pszSep = wcschr(_pszQualifiedUserName, L'\\');
        Trace(L"C account supported=%d msa=%d localProvider=%d domainLen=%d", _fSupportedAccount ? 1 : 0,
              _fMicrosoftAccount ? 1 : 0, _fIsLocalUser ? 1 : 0,
              pszSep ? static_cast<int>(pszSep - _pszQualifiedUserName) : -1);
    }
    return hr;
}

HRESULT CSampleCredential::Advise(_In_ ICredentialProviderCredentialEvents *pcpce)
{
    Trace(L"C Advise");
    _dwInputAtAdvise = LastInputTick();
    if (_pCredProvCredentialEvents != nullptr)
    {
        _pCredProvCredentialEvents->Release();
        _pCredProvCredentialEvents = nullptr;
    }
    return pcpce->QueryInterface(IID_PPV_ARGS(&_pCredProvCredentialEvents));
}

HRESULT CSampleCredential::UnAdvise()
{
    Trace(L"C UnAdvise");
    if (_pCredProvCredentialEvents)
    {
        _pCredProvCredentialEvents->Release();
    }
    _pCredProvCredentialEvents = nullptr;
    return S_OK;
}

void CSampleCredential::_SetStatus(_In_ PCWSTR pszStatus)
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
HRESULT CSampleCredential::_CheckKey(_Out_writes_bytes_opt_(usbkey::kRecordIdBytes) BYTE* pRecordId,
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

HRESULT CSampleCredential::RefreshStatus()
{
    HRESULT hrKey = _CheckKey(nullptr, nullptr);
    Trace(L"C RefreshStatus hr=0x%08lX suppress=%d", static_cast<unsigned long>(hrKey), _fSuppressAutoLogon ? 1 : 0);
    _SetStatus(StatusMessage((SUCCEEDED(hrKey) && _fSuppressAutoLogon) ? S_FALSE : hrKey));
    return hrKey;
}

bool CSampleCredential::CanAutoLogon()
{
    return SUCCEEDED(RefreshStatus()) && !_fSuppressAutoLogon;
}

// LogonUI selects the tile once behind the lock screen curtain and again when
// the user lifts the curtain. When unlocking it ignores pbAutoLogon from
// SetSelected (seen on Windows 11 26300), but at boot it honours it at once,
// before the curtain is lifted. So SetSelected never asks for autologon
// itself. When the selection follows fresh user input (the curtain being
// lifted, or the user picking this tile) we ask the provider to re-enumerate
// and autologon from GetCredentialCount, which LogonUI honours in both cases.
// Input from before LogonUI attached (the Win+L itself) does not count.
HRESULT CSampleCredential::SetSelected(_Out_ BOOL* pbAutoLogon)
{
    *pbAutoLogon = FALSE;
    bool fCanAutoLogon = CanAutoLogon();

    DWORD dwInput = LastInputTick();
    bool fUserLifted = dwInput != 0 && dwInput != _dwInputAtAdvise &&
                       (GetTickCount() - dwInput) < kCurtainInputWindowMs;
    if (fCanAutoLogon && fUserLifted && _pAutoLogonSink)
    {
        _pAutoLogonSink->RequestAutoLogon();
    }
    Trace(L"C SetSelected canAutoLogon=%d userLifted=%d", fCanAutoLogon ? 1 : 0, fUserLifted ? 1 : 0);
    return S_OK;
}

HRESULT CSampleCredential::SetDeselected()
{
    Trace(L"C SetDeselected");
    return S_OK;
}

HRESULT CSampleCredential::GetFieldState(DWORD dwFieldID,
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

HRESULT CSampleCredential::GetStringValue(DWORD dwFieldID, _Outptr_result_nullonfailure_ PWSTR *ppwsz)
{
    *ppwsz = nullptr;
    if (dwFieldID < ARRAYSIZE(_rgFieldStrings) && _rgFieldStrings[dwFieldID] != nullptr)
    {
        return SHStrDupW(_rgFieldStrings[dwFieldID], ppwsz);
    }
    return E_INVALIDARG;
}

HRESULT CSampleCredential::GetBitmapValue(DWORD dwFieldID, _Outptr_result_nullonfailure_ HBITMAP *phbmp)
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

HRESULT CSampleCredential::GetSubmitButtonValue(DWORD dwFieldID, _Out_ DWORD* pdwAdjacentTo)
{
    if (SFI_SUBMIT_BUTTON == dwFieldID)
    {
        *pdwAdjacentTo = SFI_LARGE_TEXT;
        return S_OK;
    }
    return E_INVALIDARG;
}

// The tile has no edit, checkbox, combobox or command link fields.
HRESULT CSampleCredential::SetStringValue(DWORD, _In_ PCWSTR)
{
    return E_NOTIMPL;
}

HRESULT CSampleCredential::GetCheckboxValue(DWORD, _Out_ BOOL *pbChecked, _Outptr_result_nullonfailure_ PWSTR *ppwszLabel)
{
    *pbChecked = FALSE;
    *ppwszLabel = nullptr;
    return E_NOTIMPL;
}

HRESULT CSampleCredential::SetCheckboxValue(DWORD, BOOL)
{
    return E_NOTIMPL;
}

HRESULT CSampleCredential::GetComboBoxValueCount(DWORD, _Out_ DWORD *pcItems, _Deref_out_range_(<, *pcItems) _Out_ DWORD *pdwSelectedItem)
{
    *pcItems = 0;
    *pdwSelectedItem = 0;
    return E_NOTIMPL;
}

HRESULT CSampleCredential::GetComboBoxValueAt(DWORD, DWORD, _Outptr_result_nullonfailure_ PWSTR *ppwszItem)
{
    *ppwszItem = nullptr;
    return E_NOTIMPL;
}

HRESULT CSampleCredential::SetComboBoxSelectedValue(DWORD, DWORD)
{
    return E_NOTIMPL;
}

HRESULT CSampleCredential::CommandLinkClicked(DWORD)
{
    return E_NOTIMPL;
}

HRESULT CSampleCredential::GetSerialization(_Out_ CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* pcpgsr,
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
    _SetStatus(StatusMessage(hrKey));
    if (FAILED(hrKey))
    {
        // Not a logon failure: tell the user why and stay on the tile.
        SHStrDupW(StatusMessage(hrKey), ppwszOptionalStatusText);
        *pcpsiOptionalStatusIcon = CPSI_ERROR;
        return S_OK;
    }

    HRESULT hr;
    if (!_fMicrosoftAccount)
    {
        // Local account: KERB_INTERACTIVE_UNLOCK_LOGON for <computer>\<user>.
        Trace(L"C serialize kerb");
        PWSTR pwzProtectedPassword = nullptr;
        hr = ProtectIfNecessaryAndCopyPassword(pwzPassword, _cpus, &pwzProtectedPassword);
        if (SUCCEEDED(hr))
        {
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
            usbkey::FreePassword(pwzProtectedPassword);
        }
    }
    else
    {
        // Microsoft account: identity provider credentials for
        // MicrosoftAccount\<e-mail>, packed by CredPackAuthenticationBuffer.
        Trace(L"C serialize credpack");
        DWORD dwAuthFlags = CRED_PACK_PROTECTED_CREDENTIALS | CRED_PACK_ID_PROVIDER_CREDENTIALS;
        if (CredPackAuthenticationBufferW(dwAuthFlags, _pszQualifiedUserName, pwzPassword, nullptr, &pcpcs->cbSerialization))
        {
            hr = E_UNEXPECTED; // a null buffer cannot succeed
        }
        else if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
        }
        else
        {
            pcpcs->rgbSerialization = static_cast<byte*>(CoTaskMemAlloc(pcpcs->cbSerialization));
            if (pcpcs->rgbSerialization == nullptr)
            {
                hr = E_OUTOFMEMORY;
            }
            else if (CredPackAuthenticationBufferW(dwAuthFlags, _pszQualifiedUserName, pwzPassword,
                                                   pcpcs->rgbSerialization, &pcpcs->cbSerialization))
            {
                hr = S_OK;
            }
            else
            {
                hr = HRESULT_FROM_WIN32(GetLastError());
                if (SUCCEEDED(hr))
                {
                    hr = E_FAIL;
                }
            }
        }
    }

    if (SUCCEEDED(hr))
    {
        ULONG ulAuthPackage;
        hr = RetrieveNegotiateAuthPackage(&ulAuthPackage);
        if (SUCCEEDED(hr))
        {
            pcpcs->ulAuthenticationPackage = ulAuthPackage;
            pcpcs->clsidCredentialProvider = CLSID_CSample;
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

struct REPORT_RESULT_STATUS_INFO
{
    NTSTATUS ntsStatus;
    NTSTATUS ntsSubstatus;
    PCWSTR   pwzMessage;
    CREDENTIAL_PROVIDER_STATUS_ICON cpsi;
};

static const REPORT_RESULT_STATUS_INFO s_rgLogonStatusInfo[] =
{
    { STATUS_ACCOUNT_RESTRICTION, STATUS_ACCOUNT_DISABLED, L"Hesap devre dışı.", CPSI_WARNING },
    { STATUS_ACCOUNT_LOCKED_OUT,  STATUS_SUCCESS,          L"Hesap kilitlendi.", CPSI_ERROR   },
};

HRESULT CSampleCredential::ReportResult(NTSTATUS ntsStatus,
                                        NTSTATUS ntsSubstatus,
                                        _Outptr_result_maybenull_ PWSTR *ppwszOptionalStatusText,
                                        _Out_ CREDENTIAL_PROVIDER_STATUS_ICON *pcpsiOptionalStatusIcon)
{
    Trace(L"C ReportResult status=0x%08lX sub=0x%08lX", static_cast<unsigned long>(ntsStatus), static_cast<unsigned long>(ntsSubstatus));
    *ppwszOptionalStatusText = nullptr;
    *pcpsiOptionalStatusIcon = CPSI_NONE;

    bool fSubmitted = _fRecordSubmitted;
    _fRecordSubmitted = false;

    if (fSubmitted && ntsStatus != STATUS_SUCCESS)
    {
        // Whatever the reason, do not auto-submit again until the key is replugged.
        _fSuppressAutoLogon = true;
    }

    // A wrong password from the key: block this record so it is never sent
    // again. Without this, autologon would retry the stale password and the
    // lockout policy would lock the account. The in-memory block covers a
    // failed registry write.
    if (fSubmitted && ntsStatus == STATUS_LOGON_FAILURE && _pszUserSid)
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

    for (DWORD i = 0; i < ARRAYSIZE(s_rgLogonStatusInfo); i++)
    {
        if (s_rgLogonStatusInfo[i].ntsStatus == ntsStatus &&
            (s_rgLogonStatusInfo[i].ntsSubstatus == ntsSubstatus || s_rgLogonStatusInfo[i].ntsSubstatus == STATUS_SUCCESS))
        {
            if (SUCCEEDED(SHStrDupW(s_rgLogonStatusInfo[i].pwzMessage, ppwszOptionalStatusText)))
            {
                *pcpsiOptionalStatusIcon = s_rgLogonStatusInfo[i].cpsi;
            }
            break;
        }
    }
    return S_OK;
}

HRESULT CSampleCredential::GetUserSid(_Outptr_result_nullonfailure_ PWSTR *ppszSid)
{
    *ppszSid = nullptr;
    if (_pszUserSid != nullptr)
    {
        return SHStrDupW(_pszUserSid, ppszSid);
    }
    return E_UNEXPECTED;
}
