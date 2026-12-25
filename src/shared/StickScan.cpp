#include "StickScan.h"

#include <new>

namespace
{
    using namespace usbkey;

    // Who finishes with a read first: its thread or the caller that waits.
    enum : LONG
    {
        kRunning,
        kDone,       // the thread finished in time
        kLate,       // the caller gave up; counted in g_cLate
        kDetached,   // the caller was cancelled; the drive is not to blame
    };

    struct DriveRead
    {
        volatile LONG cRef;     // the caller and the thread
        volatile LONG state;
        HANDLE        hDone;
        HMODULE       hModule;  // DLL pin, dropped by the thread
        ReadDriveFn   pfnRead;
        WCHAR         chLetter;
        bool          fReadKey;
        StickRead     read;
    };

    // Calls that missed their limit and have not returned yet, per letter.
    volatile LONG g_cLate[kMaxDriveLetters];

    void ReleaseRead(DriveRead* p)
    {
        if (InterlockedDecrement(&p->cRef) == 0)
        {
            CloseHandle(p->hDone);
            SecureZeroMemory(&p->read, sizeof(p->read)); // may hold the key's token
            delete p;
        }
    }

    DWORD WINAPI ReadThread(LPVOID pv)
    {
        DriveRead* p = static_cast<DriveRead*>(pv);
        HMODULE hSelf = p->hModule;
        p->pfnRead(p->chLetter, p->fReadKey, &p->read);
        if (InterlockedCompareExchange(&p->state, kDone, kRunning) == kLate)
        {
            InterlockedDecrement(&g_cLate[p->chLetter - L'A']);
        }
        SetEvent(p->hDone);
        ReleaseRead(p);
        if (hSelf)
        {
            FreeLibraryAndExitThread(hSelf, 0);
        }
        return 0;
    }

    DriveRead* StartRead(WCHAR chLetter, ReadDriveFn pfnRead, bool fReadKey)
    {
        DriveRead* p = new(std::nothrow) DriveRead();
        if (p == nullptr)
        {
            return nullptr;
        }
        p->cRef = 1;
        p->state = kRunning;
        p->pfnRead = pfnRead;
        p->chLetter = chLetter;
        p->fReadKey = fReadKey;
        p->read.hrKey = E_PENDING;
        p->hDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (p->hDone == nullptr)
        {
            delete p;
            return nullptr;
        }
        // The thread may outlive the caller by far: keep the DLL loaded for it.
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                reinterpret_cast<LPCWSTR>(&ReadThread), &p->hModule))
        {
            p->hModule = nullptr;
            ReleaseRead(p);
            return nullptr;
        }
        InterlockedIncrement(&p->cRef);
        HANDLE hThread = CreateThread(nullptr, 0, ReadThread, p, 0, nullptr);
        if (hThread == nullptr)
        {
            FreeLibrary(p->hModule);
            InterlockedDecrement(&p->cRef);
            ReleaseRead(p);
            return nullptr;
        }
        CloseHandle(hThread);
        return p;
    }

    // Stops waiting for a read. Returns false if it finished after all.
    bool GiveUp(DriveRead* p, bool fLate)
    {
        if (InterlockedCompareExchange(&p->state, kDone, kDone) == kDone)
        {
            return false; // the usual case; g_cLate must not move even briefly
        }
        volatile LONG* pcLate = &g_cLate[p->chLetter - L'A'];
        if (fLate)
        {
            InterlockedIncrement(pcLate); // before the state, which lets the thread take it back
        }
        if (InterlockedCompareExchange(&p->state, fLate ? kLate : kDetached, kRunning) == kRunning)
        {
            return true;
        }
        if (fLate)
        {
            InterlockedDecrement(pcLate);
        }
        return false;
    }
}

namespace usbkey
{

void ScanDrives(DWORD dwLetters, _In_ ReadDriveFn pfnRead, bool fReadKey, DWORD dwTimeoutMs,
                _In_opt_ HANDLE hCancel, _Inout_ StickScan* pScan)
{
    SecureZeroMemory(pScan->sticks, sizeof(pScan->sticks));
    pScan->cSticks = 0;
    pScan->dwKeys = 0;
    pScan->dwUnknown = 0;
    pScan->fCancelled = false;

    DriveRead* reads[kMaxDriveLetters] = {};
    for (DWORD i = 0; i < kMaxDriveLetters; i++)
    {
        const DWORD bit = 1u << i;
        if (!(dwLetters & bit))
        {
            continue;
        }
        if (InterlockedCompareExchange(&g_cLate[i], 0, 0) == 0)
        {
            reads[i] = StartRead(static_cast<WCHAR>(L'A' + i), pfnRead, fReadKey);
        }
        if (reads[i] == nullptr)
        {
            pScan->dwUnknown |= bit;
        }
    }

    const ULONGLONG ullStart = GetTickCount64();
    for (DWORD i = 0; i < kMaxDriveLetters; i++)
    {
        DriveRead* p = reads[i];
        if (p == nullptr)
        {
            continue;
        }
        if (!pScan->fCancelled)
        {
            const ULONGLONG ullPast = GetTickCount64() - ullStart;
            const DWORD dwLeft = ullPast < dwTimeoutMs ? static_cast<DWORD>(dwTimeoutMs - ullPast) : 0;
            HANDLE rgh[] = { p->hDone, hCancel };
            const DWORD dwWait = WaitForMultipleObjects(hCancel ? 2 : 1, rgh, FALSE, dwLeft);
            pScan->fCancelled = dwWait == WAIT_OBJECT_0 + 1;
        }
        if (GiveUp(p, !pScan->fCancelled))
        {
            pScan->dwUnknown |= 1u << i;
        }
        else if (p->read.fHasKeyFile)
        {
            pScan->dwKeys |= 1u << i;
            pScan->sticks[pScan->cSticks++] = p->read;
        }
        ReleaseRead(p);
    }
}

} // namespace usbkey
