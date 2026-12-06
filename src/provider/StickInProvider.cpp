//
// CStickInProvider: shows a USB key tile for each user enrolled with the
// provisioning tool and watches for the key being plugged in.
//
// Based on the Microsoft SampleV2CredentialProvider (Copyright (c) Microsoft
// Corporation).
//
// Logon behaviour
// ---------------
// * Key already plugged in when the lock screen / logon screen appears:
//   nothing happens behind the curtain. When the user lifts the curtain our
//   tile is selected and CStickInCredential::SetSelected asks for autologon,
//   so the session opens without pressing Enter.
// * Key plugged in while LogonUI is showing: logs on at once (one shot).
// * No key / wrong key / blocked key: the tile stays and its status line
//   says why; the normal password tile is still available.

#include <initguid.h>
#include "StickInProvider.h"
#include "StickInCredential.h"
#include "guid.h"
#include "Trace.h"

namespace
{
    constexpr DWORD kPollIntervalMs = 500;
    constexpr DWORD kStopWaitMs = 3000;
}

CStickInProvider::CStickInProvider() :
    _cRef(1),
    _cCredentials(0),
    _fRecreateEnumeratedCredentials(false),
    _cpus(CPUS_LOGON),
    _pCredProviderUserArray(nullptr),
    _hWorkerThread(nullptr),
    _pWorker(nullptr)
{
    ZeroMemory(_rgpCredentials, sizeof(_rgpCredentials));
    DllAddRef();
}

CStickInProvider::~CStickInProvider()
{
    _StopWorker();
    _ReleaseEnumeratedCredentials();
    if (_pCredProviderUserArray != nullptr)
    {
        _pCredProviderUserArray->Release();
        _pCredProviderUserArray = nullptr;
    }
    DllRelease();
}

HRESULT CStickInProvider::SetUsageScenario(
    CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
    DWORD /*dwFlags*/)
{
    Trace(L"P SetUsageScenario cpus=%d", static_cast<int>(cpus));
    switch (cpus)
    {
    case CPUS_LOGON:
    case CPUS_UNLOCK_WORKSTATION:
        _cpus = cpus;
        _fRecreateEnumeratedCredentials = true;
        return S_OK;

    case CPUS_CHANGE_PASSWORD:
    case CPUS_CREDUI:
        return E_NOTIMPL;

    default:
        return E_INVALIDARG;
    }
}

HRESULT CStickInProvider::SetSerialization(_In_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION const* /*pcpcs*/)
{
    return E_NOTIMPL;
}

HRESULT CStickInProvider::Advise(
    _In_ ICredentialProviderEvents* pcpe,
    _In_ UINT_PTR upAdviseContext)
{
    Trace(L"P Advise");
    // A second Advise without UnAdvise: stop the old watcher first.
    _StopWorker();

    WorkerShared* pShared = new(std::nothrow) WorkerShared();
    if (pShared == nullptr)
    {
        return E_OUTOFMEMORY;
    }
    pShared->cRef = 1; // the provider's reference
    pShared->fKeyInserted = 0;
    pShared->pEvents = pcpe;
    pShared->upAdviseContext = upAdviseContext;
    pShared->fAutoLogonRequested = 0;
    pShared->hStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    pShared->hWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (pShared->hStop == nullptr || pShared->hWake == nullptr)
    {
        if (pShared->hStop)
        {
            CloseHandle(pShared->hStop);
        }
        if (pShared->hWake)
        {
            CloseHandle(pShared->hWake);
        }
        delete pShared;
        return S_OK; // the tile works without the watcher; only live updates are lost
    }
    pcpe->AddRef();

    InterlockedIncrement(&pShared->cRef); // the thread's reference
    _hWorkerThread = CreateThread(nullptr, 0, _ThreadProc, pShared, 0, nullptr);
    if (_hWorkerThread == nullptr)
    {
        InterlockedDecrement(&pShared->cRef);
        pcpe->Release();
        pShared->pEvents = nullptr;
        _ReleaseShared(pShared);
        return S_OK;
    }
    _pWorker = pShared;
    return S_OK;
}

void CStickInProvider::_ReleaseShared(WorkerShared* pShared)
{
    if (InterlockedDecrement(&pShared->cRef) == 0)
    {
        CloseHandle(pShared->hStop);
        CloseHandle(pShared->hWake);
        delete pShared;
    }
}

void CStickInProvider::RequestAutoLogon()
{
    if (_pWorker != nullptr)
    {
        Trace(L"P RequestAutoLogon");
        InterlockedExchange(&_pWorker->fAutoLogonRequested, 1);
        SetEvent(_pWorker->hWake);
    }
}

HRESULT CStickInProvider::UnAdvise()
{
    Trace(L"P UnAdvise");
    _StopWorker();
    return S_OK;
}

void CStickInProvider::_StopWorker()
{
    if (_pWorker == nullptr)
    {
        return;
    }
    SetEvent(_pWorker->hStop);
    DWORD dwWait = WaitForSingleObject(_hWorkerThread, kStopWaitMs);
    CloseHandle(_hWorkerThread);
    _hWorkerThread = nullptr;

    if (dwWait == WAIT_OBJECT_0)
    {
        // Thread is gone: release LogonUI's events sink here, on LogonUI's thread.
        _pWorker->pEvents->Release();
    }
    // else: a hung drive keeps the thread busy. It may still call the events
    // sink once, so its reference is deliberately leaked rather than released
    // under it. The thread exits on its own once the drive call returns.
    // pEvents is left set: the thread may read it at any point.
    _ReleaseShared(_pWorker);
    _pWorker = nullptr;
}

// The watcher thread touches only the WorkerShared block, never the provider.
DWORD WINAPI CStickInProvider::_ThreadProc(LPVOID lpParameter)
{
    WorkerShared* pShared = static_cast<WorkerShared*>(lpParameter);
    ICredentialProviderEvents* pEvents = pShared->pEvents;

    // Pin the DLL so it cannot unload while this thread still runs its code.
    HMODULE hSelf = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(&_ThreadProc), &hSelf);

    DWORD dwWasMask = usbkey::KeyDriveMask();
    HANDLE rgh[] = { pShared->hStop, pShared->hWake };
    for (;;)
    {
        DWORD dwWait = WaitForMultipleObjects(ARRAYSIZE(rgh), rgh, FALSE, kPollIntervalMs);
        if (dwWait == WAIT_OBJECT_0 + 1)
        {
            // A tile asked for autologon (curtain lifted): re-enumerate now.
            Trace(L"W wake: CredentialsChanged");
            pEvents->CredentialsChanged(pShared->upAdviseContext);
            continue;
        }
        if (dwWait != WAIT_TIMEOUT)
        {
            break; // stop requested (or wait failed)
        }
        // Watch the set of key sticks, not just "any": a second stick
        // (e.g. the original next to a copy) must count as an insertion.
        DWORD dwMask = usbkey::KeyDriveMask();
        if (dwMask != dwWasMask)
        {
            bool fAdded = (dwMask & ~dwWasMask) != 0;
            dwWasMask = dwMask;
            Trace(L"W key drives 0x%lx %s", dwMask, fAdded ? L"(added)" : L"(removed)");
            InterlockedExchange(&pShared->fKeyInserted, fAdded ? 1 : 0);
            if (WaitForSingleObject(pShared->hStop, 0) == WAIT_TIMEOUT)
            {
                pEvents->CredentialsChanged(pShared->upAdviseContext);
            }
        }
    }

    _ReleaseShared(pShared);

    if (hSelf)
    {
        FreeLibraryAndExitThread(hSelf, 0);
    }
    return 0;
}

HRESULT CStickInProvider::GetFieldDescriptorCount(_Out_ DWORD* pdwCount)
{
    *pdwCount = SFI_NUM_FIELDS;
    return S_OK;
}

HRESULT CStickInProvider::GetFieldDescriptorAt(
    DWORD dwIndex,
    _Outptr_result_nullonfailure_ CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** ppcpfd)
{
    *ppcpfd = nullptr;
    if (dwIndex < SFI_NUM_FIELDS)
    {
        return FieldDescriptorCoAllocCopy(s_rgCredProvFieldDescriptors[dwIndex], ppcpfd);
    }
    return E_INVALIDARG;
}

HRESULT CStickInProvider::GetCredentialCount(
    _Out_ DWORD* pdwCount,
    _Out_ DWORD* pdwDefault,
    _Out_ BOOL* pbAutoLogonWithDefault)
{
    *pdwCount = 0;
    *pdwDefault = CREDENTIAL_PROVIDER_NO_DEFAULT;
    *pbAutoLogonWithDefault = FALSE;

    if (_fRecreateEnumeratedCredentials)
    {
        _fRecreateEnumeratedCredentials = false;
        _ReleaseEnumeratedCredentials();
        _EnumerateCredentials();
    }

    if (_cCredentials == 0)
    {
        Trace(L"P GetCredentialCount count=0");
        return S_OK;
    }

    // Autologon here would skip the lock screen curtain, so only do it when
    // the key was just plugged in. A key that was already there is handled
    // by SetSelected once the curtain is lifted.
    bool fJustInserted = _pWorker != nullptr && InterlockedExchange(&_pWorker->fKeyInserted, 0) != 0;
    bool fRequested = _pWorker != nullptr && InterlockedExchange(&_pWorker->fAutoLogonRequested, 0) != 0;

    // Default to the tile whose user the plugged-in key belongs to.
    DWORD dwDefault = 0;
    bool fCanAutoLogon = false;
    for (DWORD i = 0; i < _cCredentials; i++)
    {
        if (fJustInserted)
        {
            _rgpCredentials[i]->OnKeyInserted();
        }
        if (_rgpCredentials[i]->CanAutoLogon() && !fCanAutoLogon)
        {
            dwDefault = i;
            fCanAutoLogon = true;
        }
    }

    *pdwCount = _cCredentials;
    *pdwDefault = dwDefault;
    *pbAutoLogonWithDefault = ((fJustInserted || fRequested) && fCanAutoLogon) ? TRUE : FALSE;
    Trace(L"P GetCredentialCount count=%lu default=%lu autologon=%d justInserted=%d requested=%d",
          *pdwCount, *pdwDefault, *pbAutoLogonWithDefault, fJustInserted ? 1 : 0, fRequested ? 1 : 0);
    return S_OK;
}

HRESULT CStickInProvider::GetCredentialAt(
    DWORD dwIndex,
    _Outptr_result_nullonfailure_ ICredentialProviderCredential** ppcpc)
{
    Trace(L"P GetCredentialAt %lu", dwIndex);
    *ppcpc = nullptr;
    if (dwIndex < _cCredentials && _rgpCredentials[dwIndex] != nullptr)
    {
        return _rgpCredentials[dwIndex]->QueryInterface(IID_PPV_ARGS(ppcpc));
    }
    return E_INVALIDARG;
}

HRESULT CStickInProvider::SetUserArray(_In_ ICredentialProviderUserArray* users)
{
    Trace(L"P SetUserArray");
    if (_pCredProviderUserArray)
    {
        _pCredProviderUserArray->Release();
    }
    _pCredProviderUserArray = users;
    _pCredProviderUserArray->AddRef();
    _fRecreateEnumeratedCredentials = true;
    return S_OK;
}

void CStickInProvider::_ReleaseEnumeratedCredentials()
{
    for (DWORD i = 0; i < _cCredentials; i++)
    {
        if (_rgpCredentials[i] != nullptr)
        {
            // LogonUI may still hold the tile; it must not call back into us.
            _rgpCredentials[i]->SetAutoLogonSink(nullptr);
            _rgpCredentials[i]->Release();
            _rgpCredentials[i] = nullptr;
        }
    }
    _cCredentials = 0;
}

// Creates a tile only for users that were enrolled with the provisioning
// tool (an LSA record exists for their SID).
HRESULT CStickInProvider::_EnumerateCredentials()
{
    if (_pCredProviderUserArray == nullptr)
    {
        return S_FALSE;
    }

    DWORD dwUserCount = 0;
    HRESULT hr = _pCredProviderUserArray->GetCount(&dwUserCount);
    for (DWORD i = 0; SUCCEEDED(hr) && i < dwUserCount && _cCredentials < kMaxCredentials; i++)
    {
        ICredentialProviderUser* pCredUser = nullptr;
        if (FAILED(_pCredProviderUserArray->GetAt(i, &pCredUser)))
        {
            continue;
        }

        PWSTR pszSid = nullptr;
        bool fEnrolled = SUCCEEDED(pCredUser->GetSid(&pszSid)) && pszSid && usbkey::IsEnrolled(pszSid);
        Trace(L"P user %lu sid=%s enrolled=%d", i, pszSid ? pszSid : L"?", fEnrolled ? 1 : 0);
        if (fEnrolled)
        {
            CStickInCredential* pCredential = new(std::nothrow) CStickInCredential();
            if (pCredential == nullptr)
            {
                hr = E_OUTOFMEMORY;
            }
            else if (SUCCEEDED(pCredential->Initialize(_cpus, s_rgCredProvFieldDescriptors, s_rgFieldStatePairs, pCredUser)))
            {
                pCredential->SetAutoLogonSink(this);
                _rgpCredentials[_cCredentials++] = pCredential;
            }
            else
            {
                pCredential->Release();
            }
        }
        CoTaskMemFree(pszSid);
        pCredUser->Release();
    }
    return hr;
}

HRESULT StickIn_CreateInstance(_In_ REFIID riid, _Outptr_ void** ppv)
{
    HRESULT hr;
    CStickInProvider* pProvider = new(std::nothrow) CStickInProvider();
    if (pProvider)
    {
        hr = pProvider->QueryInterface(riid, ppv);
        pProvider->Release();
    }
    else
    {
        hr = E_OUTOFMEMORY;
    }
    return hr;
}
