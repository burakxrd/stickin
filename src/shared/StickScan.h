//
// StickScan: reads all drives at once, each on its own thread, and waits
// only a limited time for the answers.
//
// The sign-in screen checks the key on LogonUI's own thread. A broken or
// very slow USB drive can hold a file call for seconds or for ever, and the
// whole sign-in screen, password box included, would hang with it. Here the
// call hangs a spare thread instead, and only that drive is reported as not
// answering; the others are read as usual.
//
// Every scan reads the drives afresh. Nothing is remembered between scans,
// so a stick that has been pulled out can never sign anyone in.

#pragma once

#include <windows.h>
#include "UsbKey.h"

namespace usbkey
{
    constexpr DWORD kMaxDriveLetters = 26;

    // What one drive answered.
    struct StickRead
    {
        bool     fHasKeyFile;  // a USB or removable drive with a key file
        UsbDrive drive;
        HRESULT  hrKey;        // result of ReadKeyFile; E_PENDING if not asked for
        KeyFile  key;          // valid if hrKey is S_OK
    };

    struct StickScan
    {
        StickScan() = default;
        ~StickScan() { SecureZeroMemory(sticks, sizeof(sticks)); }
        StickScan(const StickScan&) = delete;
        StickScan& operator=(const StickScan&) = delete;

        DWORD     cSticks = 0;     // drives with a key file, in letter order
        StickRead sticks[kMaxDriveLetters] = {};
        DWORD     dwKeys = 0;      // their letters (bit n = 'A'+n)
        DWORD     dwUnknown = 0;   // drives that did not answer in time
        bool      fCancelled = false; // hCancel was set; the rest is not complete
    };

    // Reads one drive. Runs on its own thread and may block.
    using ReadDriveFn = void (*)(WCHAR chLetter, bool fReadKey, _Inout_ StickRead* pRead);

    // Runs pfnRead for every letter in dwLetters and waits at most dwTimeoutMs
    // in total. A drive that missed the limit is left alone (reported in
    // dwUnknown at once, without waiting) until its call returns, so a hung
    // drive costs the caller the wait once, and at most a few threads.
    // hCancel (optional) ends the wait early.
    void ScanDrives(DWORD dwLetters, _In_ ReadDriveFn pfnRead, bool fReadKey, DWORD dwTimeoutMs,
                    _In_opt_ HANDLE hCancel, _Inout_ StickScan* pScan);
}
