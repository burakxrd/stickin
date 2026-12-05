//
// CSampleProvider: shows a USB key tile for each user enrolled with the
// provisioning tool and watches for the key being plugged in.
//
// Based on the Microsoft SampleV2CredentialProvider (Copyright (c) Microsoft
// Corporation).
//
// Logon behaviour
// ---------------
// * Key already plugged in when the lock screen / logon screen appears:
//   nothing happens behind the curtain. When the user lifts the curtain our
//   tile is selected and CSampleCredential::SetSelected asks for autologon,
//   so the session opens without pressing Enter.
// * Key plugged in while LogonUI is showing: logs on at once (one shot).
// * No key / wrong key / blocked key: the tile stays and its status line
//   says why; the normal password tile is still available.

#include <initguid.h>
#include "CSampleProvider.h"
#include "CSampleCredential.h"
#include "guid.h"

namespace
{
    constexpr DWORD kPollIntervalMs = 500;
    constexpr DWORD kStopWaitMs = 3000;

    struct WorkerContext
    {
        CSampleProvider*            pProvider;          // AddRef'd for the thread
        ICredentialProviderEvents*  pEvents;            // AddRef'd for the thread
        UINT_PTR                    upAdviseContext;
        HANDLE                      hStop;              // thread's own handle
        volatile LONG*              pfKeyInserted;      // lives in pProvider
    };

    bool IsKeyPresent()
    {
        usbkey::UsbDrive drive;
        return usbkey::FindKeyDrive(&drive);
    }
}

CSampleProvider::CSampleProvider() :
    _cRef(1),
    _cCredentials(0),
    _fRecreateEnumeratedCredentials(false),
    _cpus(CPUS_LOGON),
    _pCredProviderUserArray(nullptr),
    _hWorkerThread(nullptr),
    _hWorkerStop(nullptr),
    _fKeyInserted(0)
{
    ZeroMemory(_rgpCredentials, sizeof(_rgpCredentials));
    DllAddRef();
}

CSampleProvider::~CSampleProvider()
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

HRESULT CSampleProvider::SetUsageScenario(
    CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
    DWORD /*dwFlags*/)
{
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

HRESULT CSampleProvider::SetSerialization(_In_ CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION const* /*pcpcs*/)
{
    return E_NOTIMPL;
}

HRESULT CSampleProvider::Advise(
    _In_ ICredentialProviderEvents* pcpe,
    _In_ UINT_PTR upAdviseContext)
{
    // A second Advise without UnAdvise: stop the old watcher first.
    _StopWorker();
    InterlockedExchange(&_fKeyInserted, 0);

    WorkerContext* pCtx = new(std::nothrow) WorkerContext();
    if (pCtx == nullptr)
    {
        return E_OUTOFMEMORY;
    }

    HRESULT hr = S_OK;
    _hWorkerStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (_hWorkerStop == nullptr ||
        !DuplicateHandle(GetCurrentProcess(), _hWorkerStop, GetCurrentProcess(), &pCtx->hStop, 0, FALSE, DUPLICATE_SAME_ACCESS))
    {
        hr = HRESULT_FROM_WIN32(GetLastError());
    }

    if (SUCCEEDED(hr))
    {
        pCtx->pProvider = this;
        pCtx->pEvents = pcpe;
        pCtx->upAdviseContext = upAdviseContext;
        pCtx->pfKeyInserted = &_fKeyInserted;
        AddRef();
        pcpe->AddRef();

        _hWorkerThread = CreateThread(nullptr, 0, _ThreadProc, pCtx, 0, nullptr);
        if (_hWorkerThread == nullptr)
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
            pcpe->Release();
            Release();
        }
    }

    if (FAILED(hr))
    {
        if (pCtx->hStop)
        {
            CloseHandle(pCtx->hStop);
        }
        delete pCtx;
        if (_hWorkerStop)
        {
            CloseHandle(_hWorkerStop);
            _hWorkerStop = nullptr;
        }
        // The tile still works without the watcher; only live updates are lost.
        if (FAILED(hr) && hr != E_OUTOFMEMORY)
        {
            hr = S_OK;
        }
    }
    return hr;
}

HRESULT CSampleProvider::UnAdvise()
{
    _StopWorker();
    return S_OK;
}

void CSampleProvider::_StopWorker()
{
    if (_hWorkerThread != nullptr)
    {
        SetEvent(_hWorkerStop);
        // The thread holds its own references, so if a slow drive keeps it
        // busy past the timeout we can still go on safely.
        WaitForSingleObject(_hWorkerThread, kStopWaitMs);
        CloseHandle(_hWorkerThread);
        _hWorkerThread = nullptr;
    }
    if (_hWorkerStop != nullptr)
    {
        CloseHandle(_hWorkerStop);
        _hWorkerStop = nullptr;
    }
}

DWORD WINAPI CSampleProvider::_ThreadProc(LPVOID lpParameter)
{
    WorkerContext* pCtx = static_cast<WorkerContext*>(lpParameter);

    // Pin the DLL so it cannot unload while this thread still runs its code.
    HMODULE hSelf = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(&_ThreadProc), &hSelf);

    bool fWasPresent = IsKeyPresent();
    while (WaitForSingleObject(pCtx->hStop, kPollIntervalMs) == WAIT_TIMEOUT)
    {
        bool fIsPresent = IsKeyPresent();
        if (fIsPresent != fWasPresent)
        {
            fWasPresent = fIsPresent;
            InterlockedExchange(pCtx->pfKeyInserted, fIsPresent ? 1 : 0);
            if (WaitForSingleObject(pCtx->hStop, 0) == WAIT_TIMEOUT)
            {
                pCtx->pEvents->CredentialsChanged(pCtx->upAdviseContext);
            }
        }
    }

    CloseHandle(pCtx->hStop);
    pCtx->pEvents->Release();
    pCtx->pProvider->Release();
    delete pCtx;

    if (hSelf)
    {
        FreeLibraryAndExitThread(hSelf, 0);
    }
    return 0;
}

HRESULT CSampleProvider::GetFieldDescriptorCount(_Out_ DWORD* pdwCount)
{
    *pdwCount = SFI_NUM_FIELDS;
    return S_OK;
}

HRESULT CSampleProvider::GetFieldDescriptorAt(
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

HRESULT CSampleProvider::GetCredentialCount(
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
        return S_OK;
    }

    // Default to the tile whose user the plugged-in key belongs to.
    DWORD dwDefault = 0;
    bool fKeyUsable = false;
    for (DWORD i = 0; i < _cCredentials; i++)
    {
        if (SUCCEEDED(_rgpCredentials[i]->RefreshStatus()) && !fKeyUsable)
        {
            dwDefault = i;
            fKeyUsable = true;
        }
    }

    *pdwCount = _cCredentials;
    *pdwDefault = dwDefault;

    // Autologon here would skip the lock screen curtain, so only do it when
    // the key was just plugged in. A key that was already there is handled
    // by SetSelected once the curtain is lifted.
    bool fJustInserted = InterlockedExchange(&_fKeyInserted, 0) != 0;
    *pbAutoLogonWithDefault = (fJustInserted && fKeyUsable) ? TRUE : FALSE;
    return S_OK;
}

HRESULT CSampleProvider::GetCredentialAt(
    DWORD dwIndex,
    _Outptr_result_nullonfailure_ ICredentialProviderCredential** ppcpc)
{
    *ppcpc = nullptr;
    if (dwIndex < _cCredentials && _rgpCredentials[dwIndex] != nullptr)
    {
        return _rgpCredentials[dwIndex]->QueryInterface(IID_PPV_ARGS(ppcpc));
    }
    return E_INVALIDARG;
}

HRESULT CSampleProvider::SetUserArray(_In_ ICredentialProviderUserArray* users)
{
    if (_pCredProviderUserArray)
    {
        _pCredProviderUserArray->Release();
    }
    _pCredProviderUserArray = users;
    _pCredProviderUserArray->AddRef();
    _fRecreateEnumeratedCredentials = true;
    return S_OK;
}

void CSampleProvider::_ReleaseEnumeratedCredentials()
{
    for (DWORD i = 0; i < _cCredentials; i++)
    {
        if (_rgpCredentials[i] != nullptr)
        {
            _rgpCredentials[i]->Release();
            _rgpCredentials[i] = nullptr;
        }
    }
    _cCredentials = 0;
}

// Creates a tile only for users that were enrolled with the provisioning
// tool (an LSA record exists for their SID).
HRESULT CSampleProvider::_EnumerateCredentials()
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
        if (SUCCEEDED(pCredUser->GetSid(&pszSid)) && pszSid && usbkey::IsEnrolled(pszSid))
        {
            CSampleCredential* pCredential = new(std::nothrow) CSampleCredential();
            if (pCredential == nullptr)
            {
                hr = E_OUTOFMEMORY;
            }
            else if (SUCCEEDED(pCredential->Initialize(_cpus, s_rgCredProvFieldDescriptors, s_rgFieldStatePairs, pCredUser)))
            {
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

HRESULT CSample_CreateInstance(_In_ REFIID riid, _Outptr_ void** ppv)
{
    HRESULT hr;
    CSampleProvider* pProvider = new(std::nothrow) CSampleProvider();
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
