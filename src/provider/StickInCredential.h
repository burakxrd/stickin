//
// CStickInCredential: one USB key tile for one enrolled user.
//
// Based on the Microsoft SampleV2CredentialProvider (Copyright (c) Microsoft
// Corporation), reduced to what the USB key login needs.

#pragma once

#include <windows.h>
#include <lmcons.h>
#include <strsafe.h>
#include <shlguid.h>
#include <propkey.h>
#include "common.h"
#include "dll.h"
#include "resource.h"
#include "../shared/UsbKey.h"

// Implemented by the provider: asks LogonUI to re-enumerate and log on.
struct IAutoLogonSink
{
    virtual void RequestAutoLogon() = 0;
};

class CStickInCredential : public ICredentialProviderCredential2
{
public:
    // IUnknown
    IFACEMETHODIMP_(ULONG) AddRef()
    {
        return InterlockedIncrement(&_cRef);
    }

    IFACEMETHODIMP_(ULONG) Release()
    {
        long cRef = InterlockedDecrement(&_cRef);
        if (!cRef)
        {
            delete this;
        }
        return cRef;
    }

    IFACEMETHODIMP QueryInterface(_In_ REFIID riid, _COM_Outptr_ void **ppv)
    {
        static const QITAB qit[] =
        {
            QITABENT(CStickInCredential, ICredentialProviderCredential),
            QITABENT(CStickInCredential, ICredentialProviderCredential2),
            {0},
        };
        return QISearch(this, qit, riid, ppv);
    }

public:
    // ICredentialProviderCredential
    IFACEMETHODIMP Advise(_In_ ICredentialProviderCredentialEvents *pcpce);
    IFACEMETHODIMP UnAdvise();

    IFACEMETHODIMP SetSelected(_Out_ BOOL *pbAutoLogon);
    IFACEMETHODIMP SetDeselected();

    IFACEMETHODIMP GetFieldState(DWORD dwFieldID,
                                 _Out_ CREDENTIAL_PROVIDER_FIELD_STATE *pcpfs,
                                 _Out_ CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE *pcpfis);

    IFACEMETHODIMP GetStringValue(DWORD dwFieldID, _Outptr_result_nullonfailure_ PWSTR *ppwsz);
    IFACEMETHODIMP GetBitmapValue(DWORD dwFieldID, _Outptr_result_nullonfailure_ HBITMAP *phbmp);
    IFACEMETHODIMP GetCheckboxValue(DWORD dwFieldID, _Out_ BOOL *pbChecked, _Outptr_result_nullonfailure_ PWSTR *ppwszLabel);
    IFACEMETHODIMP GetComboBoxValueCount(DWORD dwFieldID, _Out_ DWORD *pcItems, _Deref_out_range_(<, *pcItems) _Out_ DWORD *pdwSelectedItem);
    IFACEMETHODIMP GetComboBoxValueAt(DWORD dwFieldID, DWORD dwItem, _Outptr_result_nullonfailure_ PWSTR *ppwszItem);
    IFACEMETHODIMP GetSubmitButtonValue(DWORD dwFieldID, _Out_ DWORD *pdwAdjacentTo);

    IFACEMETHODIMP SetStringValue(DWORD dwFieldID, _In_ PCWSTR pwz);
    IFACEMETHODIMP SetCheckboxValue(DWORD dwFieldID, BOOL bChecked);
    IFACEMETHODIMP SetComboBoxSelectedValue(DWORD dwFieldID, DWORD dwSelectedItem);
    IFACEMETHODIMP CommandLinkClicked(DWORD dwFieldID);

    IFACEMETHODIMP GetSerialization(_Out_ CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE *pcpgsr,
                                    _Out_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION *pcpcs,
                                    _Outptr_result_maybenull_ PWSTR *ppwszOptionalStatusText,
                                    _Out_ CREDENTIAL_PROVIDER_STATUS_ICON *pcpsiOptionalStatusIcon);
    IFACEMETHODIMP ReportResult(NTSTATUS ntsStatus,
                                NTSTATUS ntsSubstatus,
                                _Outptr_result_maybenull_ PWSTR *ppwszOptionalStatusText,
                                _Out_ CREDENTIAL_PROVIDER_STATUS_ICON *pcpsiOptionalStatusIcon);

    // ICredentialProviderCredential2
    IFACEMETHODIMP GetUserSid(_Outptr_result_nullonfailure_ PWSTR *ppszSid);

public:
    HRESULT Initialize(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
                       _In_ CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR const *rgcpfd,
                       _In_ FIELD_STATE_PAIR const *rgfsp,
                       _In_ ICredentialProviderUser *pcpUser);
    CStickInCredential();

    // Checks the USB key for this user and updates the status line.
    // Returns S_OK when the key is usable, a usbkey::E_USBKEY_* otherwise.
    HRESULT RefreshStatus();

    // True if the key is usable and no earlier attempt in this LogonUI
    // session failed (see _fSuppressAutoLogon).
    bool CanAutoLogon();

    // Sticks were just plugged in (drive letter mask). If one opens this
    // user's own record, that is a deliberate retry: allow autologon again.
    void OnKeyInserted(DWORD dwDriveMask);

    // The provider that owns this tile, or null once it lets go of it.
    void SetAutoLogonSink(_In_opt_ IAutoLogonSink* pSink) { _pAutoLogonSink = pSink; }

    PCWSTR UserSid() const { return _pszUserSid; }

private:
    virtual ~CStickInCredential();
    void _SetStatus(_In_ PCWSTR pszStatus);
    void _LogKeyState(HRESULT hrKey);
    void _SetLogName();
    HRESULT _PackIdentityProviderCredentials(_In_ PCWSTR pwzPlainPassword,
                                             _Inout_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* pcpcs);
    HRESULT _CheckKey(_Out_writes_bytes_opt_(usbkey::kRecordIdBytes) BYTE* pRecordId, _Outptr_opt_result_maybenull_ PWSTR* ppszPassword);

    long                                    _cRef;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO      _cpus;
    CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR    _rgCredProvFieldDescriptors[SFI_NUM_FIELDS];
    FIELD_STATE_PAIR                        _rgFieldStatePairs[SFI_NUM_FIELDS];
    PWSTR                                   _rgFieldStrings[SFI_NUM_FIELDS];
    PWSTR                                   _pszUserSid;
    PWSTR                                   _pszQualifiedUserName;
    ICredentialProviderCredentialEvents2*   _pCredProvCredentialEvents;
    bool                                    _fIsLocalUser;

    // Set by GetSerialization, consumed by ReportResult: the record that was
    // just submitted, so a wrong-password result can block it.
    bool                                    _fRecordSubmitted;
    BYTE                                    _rgbSubmittedRecordId[usbkey::kRecordIdBytes];

    // Any failed attempt turns autologon off until this user's own stick is
    // replugged, so a locked/disabled/restricted account is not resubmitted
    // in a loop, and plugging in some other stick with a key file does not
    // start another attempt.
    bool                                    _fSuppressAutoLogon;
    // Why the last logon from the key failed, for the status text (reset with
    // _fSuppressAutoLogon when the key is replugged).
    NTSTATUS                                _ntsLastFailure;
    NTSTATUS                                _ntsLastFailureSub;

    // In-memory copy of the wrong-password block, in case the registry
    // write in usbkey::BlockRecord fails.
    bool                                    _fMemBlocked;
    bool                                    _fSupportedAccount; // local or Microsoft account, see usbkey::GetAccountKind
    bool                                    _fMicrosoftAccount; // logs on as MicrosoftAccount\<e-mail>
    BYTE                                    _rgbMemBlockedId[usbkey::kRecordIdBytes];

    IAutoLogonSink*                         _pAutoLogonSink;
    // Session input time when the tile was made and when LogonUI attached
    // to it, and the tick count then. Input after this (a key, click or
    // swipe) is what lifts the lock screen curtain; see SetSelected.
    DWORD                                   _dwInputAtAdvise;
    DWORD                                   _dwAdviseTick;
    void _TakeInputBaseline();

    // Last key state written to the event log (see _LogKeyState).
    HRESULT                                 _hrLoggedKey;
    // COMPUTER\user for event log entries (never a Microsoft account e-mail).
    WCHAR                                   _szLogName[DNLEN + UNLEN + 2];
};
