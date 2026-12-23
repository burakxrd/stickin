//
// CStickInProvider: shows a USB key tile for each user enrolled with the
// provisioning tool and watches for the key being plugged in.
//
// Based on the Microsoft SampleV2CredentialProvider (Copyright (c) Microsoft
// Corporation).

#pragma once

#include "helpers.h"
#include <windows.h>
#include <strsafe.h>
#include <new>

#include "StickInCredential.h"

class CStickInProvider : public ICredentialProvider,
    public ICredentialProviderSetUserArray,
    public IAutoLogonSink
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

    IFACEMETHODIMP QueryInterface(_In_ REFIID riid, _COM_Outptr_ void** ppv)
    {
        static const QITAB qit[] =
        {
            QITABENT(CStickInProvider, ICredentialProvider),
            QITABENT(CStickInProvider, ICredentialProviderSetUserArray),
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

    // IAutoLogonSink
    void RequestAutoLogon() override;

    friend HRESULT StickIn_CreateInstance(_In_ REFIID riid, _Outptr_ void** ppv);

protected:
    CStickInProvider();
    __override ~CStickInProvider();

private:
    static constexpr DWORD kMaxCredentials = 8;

    // State shared with the USB watcher thread. Refcounted on its own so the
    // thread never holds a reference to the provider (no cycle, and the
    // provider is always destroyed on LogonUI's thread).
    struct WorkerShared
    {
        volatile LONG               cRef;
        volatile LONG               dwInsertedMask; // drive letters of sticks just plugged in (bit n = 'A'+n),
                                                    // consumed by GetCredentialCount
        volatile LONG               fAutoLogonRequested; // set by a tile after the curtain is lifted
        HANDLE                      hStop;
        HANDLE                      hWake;          // asks the thread to send CredentialsChanged now
        HANDLE                      hDevice;        // a volume arrived or left (set by the PnP callback)
        ICredentialProviderEvents*  pEvents;        // reference owned by the provider
        UINT_PTR                    upAdviseContext;
        HMODULE                     hModule;        // DLL pin taken by Advise, dropped by the thread
    };
    static void _ReleaseShared(WorkerShared* pShared);

    void _ReleaseEnumeratedCredentials();
    HRESULT _EnumerateCredentials();
    void _StopWorker();

    static DWORD WINAPI _ThreadProc(LPVOID lpParameter);

private:
    long                                _cRef;
    CStickInCredential*                  _rgpCredentials[kMaxCredentials];
    DWORD                               _cCredentials;
    bool                                _fRecreateEnumeratedCredentials;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO  _cpus;
    ICredentialProviderUserArray*       _pCredProviderUserArray;

    HANDLE                              _hWorkerThread;
    WorkerShared*                       _pWorker;
};
