//
// CSampleProvider: shows a USB key tile for each user enrolled with the
// provisioning tool and watches for the key being plugged in.
//
// Based on the Microsoft SampleV2CredentialProvider (Copyright (c) Microsoft
// Corporation).

#pragma once

#include "helpers.h"
#include <windows.h>
#include <strsafe.h>
#include <new>

#include "CSampleCredential.h"

class CSampleProvider : public ICredentialProvider,
    public ICredentialProviderSetUserArray
{
public:
    // IUnknown. Atomic: the USB watcher thread holds a reference too.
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

    IFACEMETHODIMP QueryInterface(_In_ REFIID riid, _COM_Outptr_ void** ppv)
    {
        static const QITAB qit[] =
        {
            QITABENT(CSampleProvider, ICredentialProvider),
            QITABENT(CSampleProvider, ICredentialProviderSetUserArray),
            {0},
        };
        return QISearch(this, qit, riid, ppv);
    }

public:
    IFACEMETHODIMP SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD dwFlags);
    IFACEMETHODIMP SetSerialization(_In_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION const* pcpcs);

    IFACEMETHODIMP Advise(_In_ ICredentialProviderEvents* pcpe, _In_ UINT_PTR upAdviseContext);
    IFACEMETHODIMP UnAdvise();

    IFACEMETHODIMP GetFieldDescriptorCount(_Out_ DWORD* pdwCount);
    IFACEMETHODIMP GetFieldDescriptorAt(DWORD dwIndex, _Outptr_result_nullonfailure_ CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** ppcpfd);

    IFACEMETHODIMP GetCredentialCount(_Out_ DWORD* pdwCount,
        _Out_ DWORD* pdwDefault,
        _Out_ BOOL* pbAutoLogonWithDefault);
    IFACEMETHODIMP GetCredentialAt(DWORD dwIndex,
        _Outptr_result_nullonfailure_ ICredentialProviderCredential** ppcpc);

    IFACEMETHODIMP SetUserArray(_In_ ICredentialProviderUserArray* users);

    friend HRESULT CSample_CreateInstance(_In_ REFIID riid, _Outptr_ void** ppv);

protected:
    CSampleProvider();
    __override ~CSampleProvider();

private:
    static constexpr DWORD kMaxCredentials = 8;

    void _ReleaseEnumeratedCredentials();
    HRESULT _EnumerateCredentials();
    void _StopWorker();

    static DWORD WINAPI _ThreadProc(LPVOID lpParameter);

private:
    long                                _cRef;
    CSampleCredential*                  _rgpCredentials[kMaxCredentials];
    DWORD                               _cCredentials;
    bool                                _fRecreateEnumeratedCredentials;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO  _cpus;
    ICredentialProviderUserArray*       _pCredProviderUserArray;

    // USB watcher thread. It owns its own references (see _ThreadProc), so
    // the provider can stop waiting for it without use-after-free.
    HANDLE                              _hWorkerThread;
    HANDLE                              _hWorkerStop;

    // Set by the watcher when a key is plugged in while LogonUI is showing;
    // consumed by GetCredentialCount to log on once without a click.
    volatile LONG                       _fKeyInserted;
};
