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
//   Not in the first seconds after the screen appears or after a sleep:
//   Windows announces sticks again on wake and may mount them late at
//   start-up, with nobody at the machine (see InsertGate.h). Such a stick
//   waits for the curtain like one that was already there.
// * Automatic sign-in turned off (AutoSignIn.h): neither of the two above
//   signs in. The tile is selected and waits for its button or Enter.
// * No key / wrong key / blocked key: the tile stays and its status line
//   says why; the normal password tile is still available.

#include <initguid.h>
#include <windows.h>
#include <cfgmgr32.h>
#include "StickInProvider.h"
#include "StickInCredential.h"
#include "guid.h"
#include "Trace.h"
#include "../shared/AutoSignIn.h"
#include "../shared/InsertGate.h"
#include "../shared/KeyWatch.h"
#include "../shared/StickScan.h"

#pragma comment(lib, "cfgmgr32.lib")

namespace
{
    // The watcher sleeps until Windows reports a volume arriving or leaving,
    // then looks often for a while: the drive letter and file system can
    // come some seconds after the volume. A slow poll covers a missed event.
    constexpr DWORD kBurstIntervalMs = 250;
    constexpr DWORD kBurstLengthMs = 10000;
    constexpr DWORD kIdlePollMs = 5000;
    constexpr DWORD kNoNotificationPollMs = 500; // when the PnP registration fails
    constexpr DWORD kStopWaitMs = 3000;

    // Clocks for InsertGate, in milliseconds. The awake clock
    // (QueryUnbiasedInterruptTime) stops while the machine sleeps or
    // hibernates; the interrupt time (QueryInterruptTime) keeps running. Both
    // come from the same counter, so their difference is exactly the time
    // slept since start-up. GetTickCount64 is only a fallback: it is updated
    // by the timer interrupt and was seen seconds off in a VM under USB load.
    struct GateClocks
    {
        ULONGLONG awakeMs;
        ULONGLONG runningMs;
    };

    using QueryInterruptTimeFn = VOID (WINAPI*)(PULONGLONG);

    QueryInterruptTimeFn GetQueryInterruptTime()
    {
        // Windows 10 and later, in kernelbase.dll (not in kernel32.lib).
        HMODULE h = GetModuleHandleW(L"kernelbase.dll");
        return h ? reinterpret_cast<QueryInterruptTimeFn>(GetProcAddress(h, "QueryInterruptTime")) : nullptr;
    }

    ULONGLONG AwakeMs()
    {
        ULONGLONG ull = 0;
        return QueryUnbiasedInterruptTime(&ull) ? ull / 10000 : GetTickCount64();
    }

    // Reads both clocks between two reads of the awake clock and tries again
    // if the thread was held up in between (seen on a busy one-CPU VM), so
    // the two values belong together.
    GateClocks ReadGateClocks(QueryInterruptTimeFn pfnQueryInterruptTime)
    {
        GateClocks c = {};
        for (int i = 0; i < 5; i++)
        {
            ULONGLONG ullAwake1 = 0;
            ULONGLONG ullAwake2 = 0;
            ULONGLONG ullRunning = 0;
            if (!QueryUnbiasedInterruptTime(&ullAwake1))
            {
                break;
            }
            if (pfnQueryInterruptTime)
            {
                pfnQueryInterruptTime(&ullRunning);
            }
            else
            {
                ullRunning = GetTickCount64() * 10000;
            }
            QueryUnbiasedInterruptTime(&ullAwake2);
            c.awakeMs = ullAwake1 / 10000;
            c.runningMs = ullRunning / 10000;
            if (ullAwake2 - ullAwake1 < 100000) // 10 ms
            {
                break;
            }
        }
        if (c.awakeMs == 0)
        {
            c.awakeMs = GetTickCount64();
            c.runningMs = c.awakeMs;
        }
        return c;
    }

    // GUID_DEVINTERFACE_VOLUME. Not taken from ntddstor.h: with initguid.h
    // that header defines its GUIDs twice.
    constexpr GUID kVolumeInterface = { 0x53f5630d, 0xb6bf, 0x11d0, { 0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b } };

    // Runs on a system thread pool thread; only signals the watcher.
    DWORD CALLBACK OnVolumeChange(HCMNOTIFICATION, PVOID pContext, CM_NOTIFY_ACTION action,
                                  PCM_NOTIFY_EVENT_DATA, DWORD)
    {
        if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL)
        {
            SetEvent(static_cast<HANDLE>(pContext));
        }
        return ERROR_SUCCESS;
    }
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

// True if this LogonUI serves a remote desktop session rather than the
// physical console, or the console is being shadowed over remote desktop.
// (Third-party remote control tools that drive the console itself cannot be
// told apart from the person at the PC; see the README.)
static bool IsRemoteSession()
{
    if (GetSystemMetrics(SM_REMOTESESSION) != 0 || GetSystemMetrics(SM_REMOTECONTROL) != 0)
    {
        return true;
    }
    DWORD dwSession = 0;
    return ProcessIdToSessionId(GetCurrentProcessId(), &dwSession) &&
           dwSession != WTSGetActiveConsoleSessionId();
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
        // The key is a stick in this PC, so it only signs in the person at
        // this PC. A remote desktop logon screen sees the same drives and
        // would otherwise sign in whoever is connecting while the owner's
        // stick is plugged in at the desk.
        if (IsRemoteSession())
        {
            Trace(L"P SetUsageScenario remote session, not offered");
            return E_NOTIMPL;
        }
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
    pShared->dwInsertedMask = 0;
    pShared->pEvents = pcpe;
    pShared->upAdviseContext = upAdviseContext;
    pShared->fAutoLogonRequested = 0;
    pShared->hStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    pShared->hWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    pShared->hDevice = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (pShared->hStop == nullptr || pShared->hWake == nullptr || pShared->hDevice == nullptr)
    {
        HANDLE rgEvents[] = { pShared->hStop, pShared->hWake, pShared->hDevice };
        for (HANDLE h : rgEvents)
        {
            if (h)
            {
                CloseHandle(h);
            }
        }
        delete pShared;
        return S_OK; // the tile works without the watcher; only live updates are lost
    }
    pcpe->AddRef();

    // Pin the DLL here, on LogonUI's thread, so it cannot unload before the
    // new thread has even started. The thread drops the pin as it exits.
    pShared->hModule = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(&_ThreadProc), &pShared->hModule);

    InterlockedIncrement(&pShared->cRef); // the thread's reference
    _hWorkerThread = CreateThread(nullptr, 0, _ThreadProc, pShared, 0, nullptr);
    if (_hWorkerThread == nullptr)
    {
        if (pShared->hModule)
        {
            FreeLibrary(pShared->hModule);
            pShared->hModule = nullptr;
        }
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
        CloseHandle(pShared->hDevice);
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
    // else: the thread is busy, most likely in a call to LogonUI (a hung drive
    // does not hold it, see StickScan.h). It may still call the events sink
    // once, so its reference is deliberately leaked rather than released
    // under it.
    // pEvents is left set: the thread may read it at any point.
    _ReleaseShared(_pWorker);
    _pWorker = nullptr;
}

// The watcher thread touches only the WorkerShared block, never the provider.
DWORD WINAPI CStickInProvider::_ThreadProc(LPVOID lpParameter)
{
    WorkerShared* pShared = static_cast<WorkerShared*>(lpParameter);
    ICredentialProviderEvents* pEvents = pShared->pEvents;

    // Advise pinned the DLL for this thread; the pin is dropped on exit.
    HMODULE hSelf = pShared->hModule;

    // Volume arrival and removal events. The callback gets the event handle,
    // which lives as long as this thread's reference to the shared block;
    // CM_Unregister_Notification below waits for running callbacks.
    CM_NOTIFY_FILTER filter = {};
    filter.cbSize = sizeof(filter);
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    filter.u.DeviceInterface.ClassGuid = kVolumeInterface;
    HCMNOTIFICATION hNotify = nullptr;
    CONFIGRET cr = CM_Register_Notification(&filter, pShared->hDevice, OnVolumeChange, &hNotify);
    if (cr != CR_SUCCESS)
    {
        hNotify = nullptr;
    }
    Trace(L"W volume notification cr=%lu", static_cast<unsigned long>(cr));

    // Sticks that appear right after start-up or a sleep do not count as
    // plugged in (no one-shot logon); see InsertGate.h.
    usbkey::InsertGate gate;
    QueryInterruptTimeFn pfnQueryInterruptTime = GetQueryInterruptTime();
    GateClocks clocks = ReadGateClocks(pfnQueryInterruptTime);
    gate.Start(clocks.awakeMs, clocks.runningMs);

    // The scan gives up on a drive that hangs and stops at once on hStop.
    usbkey::StickScan scan;
    usbkey::KeyWatch watch;
    usbkey::FindKeyDrives(pShared->hStop, &scan);
    watch.Update(scan.dwKeys, scan.dwUnknown, false);
    DWORD dwLoggedUnknown = scan.dwUnknown;
    Trace(L"W start key drives 0x%lx, not responding 0x%lx", scan.dwKeys, scan.dwUnknown);
    DWORD dwBurstStart = 0;
    bool fBurst = false;
    HANDLE rgh[] = { pShared->hStop, pShared->hWake, pShared->hDevice };
    for (;;)
    {
        if (fBurst && GetTickCount() - dwBurstStart >= kBurstLengthMs)
        {
            fBurst = false;
        }
        DWORD dwTimeout = fBurst ? kBurstIntervalMs : (hNotify ? kIdlePollMs : kNoNotificationPollMs);
        DWORD dwWait = WaitForMultipleObjects(ARRAYSIZE(rgh), rgh, FALSE, dwTimeout);
        clocks = ReadGateClocks(pfnQueryInterruptTime);
        if (gate.Tick(clocks.awakeMs, clocks.runningMs))
        {
            Trace(L"W woke from sleep: new sticks wait for the curtain (awake=%llu running=%llu)",
                  clocks.awakeMs, clocks.runningMs);
        }
        if (dwWait == WAIT_OBJECT_0 + 1)
        {
            // A tile asked for autologon (curtain lifted): re-enumerate now.
            Trace(L"W wake: CredentialsChanged");
            pEvents->CredentialsChanged(pShared->upAdviseContext);
            continue;
        }
        if (dwWait == WAIT_OBJECT_0 + 2)
        {
            Trace(L"W volume event");
            fBurst = true;
            dwBurstStart = GetTickCount();
            // Check right away too: the letter is often there already.
        }
        else if (dwWait != WAIT_TIMEOUT)
        {
            break; // stop requested (or wait failed)
        }
        // Watch the set of key sticks, not just "any": a second stick
        // (e.g. the original next to a copy) must count as an insertion.
        usbkey::FindKeyDrives(pShared->hStop, &scan);
        if (scan.fCancelled)
        {
            break;
        }
        // The scan can take a while: notice a sleep that began during it.
        clocks = ReadGateClocks(pfnQueryInterruptTime);
        if (gate.Tick(clocks.awakeMs, clocks.runningMs))
        {
            Trace(L"W woke from sleep during a scan: new sticks wait for the curtain");
        }
        if (scan.dwUnknown != dwLoggedUnknown)
        {
            dwLoggedUnknown = scan.dwUnknown;
            Trace(L"W drives not responding 0x%lx", scan.dwUnknown);
        }
        const usbkey::KeyWatch::Change change = watch.Update(scan.dwKeys, scan.dwUnknown, gate.IsOpen(clocks.awakeMs));
        if (change.fRefresh)
        {
            Trace(L"W key drives 0x%lx %s", watch.Keys(),
                  change.dwInserted ? L"(added)"
                  : change.dwAdded  ? L"(added after start-up or wake: waits for the curtain)"
                  : change.fKeysChanged ? L"(removed)" : L"(responding again)");
            if (change.fKeysChanged)
            {
                InterlockedExchange(&pShared->dwInsertedMask, static_cast<LONG>(change.dwInserted));
            }
            if (WaitForSingleObject(pShared->hStop, 0) == WAIT_TIMEOUT)
            {
                pEvents->CredentialsChanged(pShared->upAdviseContext);
            }
        }
    }

    if (hNotify)
    {
        CM_Unregister_Notification(hNotify);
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
    DWORD dwInserted = _pWorker != nullptr ? static_cast<DWORD>(InterlockedExchange(&_pWorker->dwInsertedMask, 0)) : 0;
    bool fJustInserted = dwInserted != 0;
    bool fRequested = _pWorker != nullptr && InterlockedExchange(&_pWorker->fAutoLogonRequested, 0) != 0;

    // Default to the tile whose user the plugged-in key belongs to.
    DWORD dwDefault = 0;
    bool fCanAutoLogon = false;
    for (DWORD i = 0; i < _cCredentials; i++)
    {
        if (fJustInserted)
        {
            _rgpCredentials[i]->OnKeyInserted(dwInserted);
        }
        if (_rgpCredentials[i]->CanAutoLogon() && !fCanAutoLogon)
        {
            dwDefault = i;
            fCanAutoLogon = true;
        }
    }

    *pdwCount = _cCredentials;
    *pdwDefault = dwDefault;
    bool fAutoOn = autosignin::IsOn();
    *pbAutoLogonWithDefault = ((fJustInserted || fRequested) && fCanAutoLogon && fAutoOn) ? TRUE : FALSE;
    Trace(L"P GetCredentialCount count=%lu default=%lu autologon=%d justInserted=%d requested=%d setting=%d",
          *pdwCount, *pdwDefault, *pbAutoLogonWithDefault, fJustInserted ? 1 : 0, fRequested ? 1 : 0, fAutoOn ? 1 : 0);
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
    users->AddRef(); // before the Release below, in case it is the same array
    if (_pCredProviderUserArray)
    {
        _pCredProviderUserArray->Release();
    }
    _pCredProviderUserArray = users;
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
