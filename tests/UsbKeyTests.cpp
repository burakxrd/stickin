// Tests for src/shared: account type detection, key file format, the
// encrypted LSA record (bound to the stick serial and the user's SID) and
// the language and automatic sign-in settings.
//
// Runs on a Windows machine as administrator (CI runners are). It creates a
// temporary local user and LSA record and removes them at the end. Folders
// under %TEMP% stand in for USB sticks, with made-up hardware serials.
//
// Not covered here: a local account linked to a Microsoft account. That needs
// a real Microsoft account and cannot be set up on a CI runner.
//
// Exit code 0 when every test passes.

#include <windows.h>
#include <lm.h>
#include <sddl.h>
#include <stdio.h>
#include <wchar.h>
#include <strsafe.h>

#include "../src/shared/AutoSignIn.h"
#include "../src/shared/DriveKind.h"
#include "../src/shared/InsertGate.h"
#include "../src/shared/KeyWatch.h"
#include "../src/shared/Lang.h"
#include "../src/shared/RetryGate.h"
#include "../src/shared/StickScan.h"
#include "../src/shared/UsbKey.h"

#pragma comment(lib, "netapi32.lib")
#pragma comment(lib, "advapi32.lib")

namespace
{
    int g_failed = 0;
    int g_passed = 0;

    void Check(bool fOk, PCWSTR pszName)
    {
        wprintf(L"%s  %s\n", fOk ? L"PASS" : L"FAIL", pszName);
        fOk ? g_passed++ : g_failed++;
    }

    void CheckHr(HRESULT hrGot, HRESULT hrWant, PCWSTR pszName)
    {
        if (hrGot != hrWant)
        {
            wprintf(L"      got 0x%08lX, want 0x%08lX\n",
                    static_cast<unsigned long>(hrGot), static_cast<unsigned long>(hrWant));
        }
        Check(hrGot == hrWant, pszName);
    }

    // Which drives the key tool offers, and which it warns about. Types are
    // GetDriveTypeW values: 2 removable, 3 fixed, 4 network, 5 CD.
    void TestDriveKind()
    {
        using usbkey::ClassifyDrive;
        using usbkey::DriveKind;
        Check(ClassifyDrive(false, 2, true, true) == DriveKind::UsbStick, L"drive kind: removable USB stick");
        Check(ClassifyDrive(false, 3, true, true) == DriveKind::UsbStick, L"drive kind: USB disk that Windows calls fixed");
        Check(ClassifyDrive(false, 2, true, false) == DriveKind::RemovableNotUsb, L"drive kind: built-in card reader gets a warning");
        Check(ClassifyDrive(false, 2, false, false) == DriveKind::RemovableNotUsb, L"drive kind: removable with unknown bus gets a warning");
        Check(ClassifyDrive(false, 2, false, true) == DriveKind::RemovableNotUsb, L"drive kind: a failed query is not trusted as USB");
        Check(ClassifyDrive(false, 3, true, false) == DriveKind::NotKeyDrive, L"drive kind: internal disk is not offered");
        Check(ClassifyDrive(false, 3, false, false) == DriveKind::NotKeyDrive, L"drive kind: fixed disk with unknown bus is not offered");
        Check(ClassifyDrive(true, 2, true, true) == DriveKind::NotKeyDrive, L"drive kind: the Windows drive is never offered");
        Check(ClassifyDrive(true, 3, true, true) == DriveKind::NotKeyDrive, L"drive kind: Windows on a USB disk is never offered");
        Check(ClassifyDrive(false, 4, true, true) == DriveKind::NotKeyDrive, L"drive kind: network drive is not offered");
        Check(ClassifyDrive(false, 5, true, true) == DriveKind::NotKeyDrive, L"drive kind: CD drive is not offered");
    }

    // After a failed logon from the key: only the user's own stick turns
    // autologon back on, and event 102 is logged once per plug-in.
    void TestRetryGate()
    {
        usbkey::RetryGate gate;
        Check(!gate.IsSuppressed(), L"retry gate: autologon allowed at first");
        Check(!gate.OnInsert(true), L"retry gate: plug-in without a failure changes nothing");
        Check(gate.OnFailure(), L"retry gate: first failure is logged");
        Check(gate.IsSuppressed(), L"retry gate: a failure turns autologon off");
        Check(!gate.OnFailure(), L"retry gate: a manual retry that fails again is not logged again");
        Check(!gate.OnInsert(false), L"retry gate: another user's stick or a copy does not turn autologon on");
        Check(gate.IsSuppressed(), L"retry gate: still off after a foreign stick");
        Check(!gate.OnFailure(), L"retry gate: no new log after a foreign stick");
        Check(gate.OnInsert(true), L"retry gate: own stick turns autologon on again");
        Check(!gate.IsSuppressed(), L"retry gate: on after the own stick");
        Check(gate.OnFailure(), L"retry gate: next failure after the own stick is logged");
        Check(!gate.OnFailure(), L"retry gate: and only once");
    }

    // A stick that shows up right after start-up or a sleep must not count
    // as plugged in; one plugged in later does. Times are made up.
    void TestInsertGate()
    {
        using usbkey::InsertGate;
        const unsigned long long kHour = 3600000;
        InsertGate gate;
        unsigned long long awake = 50000, tick = 90000;
        gate.Start(awake, tick);
        Check(!gate.IsOpen(awake), L"insert gate: closed at start-up");
        Check(!gate.IsOpen(awake + InsertGate::kGraceMs - 1), L"insert gate: closed just before the grace ends");

        // Ordinary passes with a little clock drift: no sleep seen.
        bool fJump = false;
        for (int i = 0; i < 100; i++)
        {
            awake += 5000;
            tick += 5000 + (i % 3) * 16;
            if (gate.Tick(awake, tick))
            {
                fJump = true;
            }
        }
        Check(!fJump, L"insert gate: clock drift is not a sleep");
        Check(gate.IsOpen(awake), L"insert gate: open after the grace");

        // Sleep: the awake clock stands still, the tick count moves an hour.
        tick += kHour;
        awake += 100;
        tick += 100;
        Check(gate.Tick(awake, tick), L"insert gate: sleep is noticed");
        Check(!gate.IsOpen(awake + 1000), L"insert gate: closed right after waking");
        Check(gate.IsOpen(awake + InsertGate::kGraceMs), L"insert gate: open again after the grace");

        // A short hibernation (47 s, as measured in the Win11 VM), then a
        // pass whose clocks are a second apart: only the first closes it.
        InsertGate gate2;
        gate2.Start(1000, 1000);
        Check(!gate2.Tick(30000, 30000), L"insert gate: steady clocks are not a sleep");
        Check(gate2.Tick(31000, 31000 + 47000), L"insert gate: a short hibernation is noticed");
        Check(!gate2.Tick(60000, 60000 + 47000 + 1200), L"insert gate: a 1.2 s step is not a sleep");
        Check(gate2.IsOpen(31000 + InsertGate::kGraceMs), L"insert gate: open again after the grace");
    }

    // What the watcher makes of drives that answer late or not at all.
    void TestKeyWatch()
    {
        using usbkey::KeyWatch;
        const unsigned long E = 1u << 4, F = 1u << 5;

        KeyWatch w;
        w.Update(E, 0, false);
        KeyWatch::Change c = w.Update(E, 0, true);
        Check(!c.fRefresh && !c.dwInserted, L"key watch: a stick that was there at the start is not plugged in");
        c = w.Update(E | F, 0, true);
        Check(c.fKeysChanged && c.dwInserted == F, L"key watch: a second stick is plugged in");
        c = w.Update(E, 0, true);
        Check(c.fKeysChanged && !c.dwAdded, L"key watch: a stick is pulled out");
        c = w.Update(E | F, 0, false);
        Check(c.dwAdded == F && !c.dwInserted, L"key watch: gate closed, a new stick waits for the curtain");

        // A stick that does not answer for a moment must not sign in when it is back.
        KeyWatch slow;
        slow.Update(E, 0, false);
        c = slow.Update(0, E, true);
        Check(!c.fRefresh && slow.Keys() == E, L"key watch: a silent drive is not a pulled stick");
        c = slow.Update(E, 0, true);
        Check(c.fRefresh && !c.fKeysChanged && !c.dwInserted, L"key watch: back again: refresh the tiles, no sign-in");
        slow.Update(0, E, true);
        c = slow.Update(0, 0, true);
        Check(c.fKeysChanged && slow.Keys() == 0, L"key watch: silent, then pulled out");
        c = slow.Update(E, 0, true);
        Check(c.dwInserted == E, L"key watch: and plugged in again");

        // Silent since start-up or wake, answers long after the gate opened.
        KeyWatch late;
        late.Update(0, E, false);
        late.Update(0, E, true);
        c = late.Update(E, 0, true);
        Check(c.dwAdded == E && !c.dwInserted, L"key watch: silent since the gate was closed: waits for the curtain");

        // Plugged in with the gate open, slow to answer: still a plug-in.
        KeyWatch fresh;
        fresh.Update(0, 0, false);
        fresh.Update(0, E, true);
        c = fresh.Update(E, 0, true);
        Check(c.dwInserted == E, L"key watch: a slow new stick is plugged in");

        // The same, but the PC slept while the drive was silent.
        KeyWatch slept;
        slept.Update(0, 0, false);
        slept.Update(0, E, true);
        slept.Update(0, E, false);
        c = slept.Update(E, 0, true);
        Check(!c.dwInserted, L"key watch: slept while the drive was silent: waits for the curtain");
    }

    // Stands in for the drives: E holds a key, H hangs until g_hRelease.
    HANDLE g_hRelease = nullptr;
    volatile LONG g_cHung = 0;

    void FakeDrive(WCHAR chLetter, bool fReadKey, usbkey::StickRead* pRead)
    {
        if (chLetter == L'H')
        {
            InterlockedIncrement(&g_cHung);
            WaitForSingleObject(g_hRelease, 60000);
        }
        pRead->fHasKeyFile = chLetter == L'E' || chLetter == L'H';
        pRead->drive.szRoot[0] = chLetter;
        if (fReadKey)
        {
            pRead->hrKey = S_OK;
        }
    }

    // One hung drive: the wait is limited, the other drives still answer.
    void TestStickScan()
    {
        const DWORD D = 1u << 3, E = 1u << 4, H = 1u << 7;
        g_hRelease = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        HANDLE hCancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        usbkey::StickScan scan;

        usbkey::ScanDrives(D | E, FakeDrive, true, 5000, nullptr, &scan);
        Check(scan.dwKeys == E && scan.dwUnknown == 0 && scan.cSticks == 1 && scan.sticks[0].hrKey == S_OK,
              L"scan: healthy drives are read");
        usbkey::ScanDrives(E, FakeDrive, false, 5000, nullptr, &scan);
        Check(scan.dwKeys == E && scan.sticks[0].hrKey == E_PENDING, L"scan: the key is read only when asked for");

        // Cancelled: returns at once and does not hold it against the drive.
        SetEvent(hCancel);
        ULONGLONG t = GetTickCount64();
        usbkey::ScanDrives(H, FakeDrive, true, 30000, hCancel, &scan);
        Check(scan.fCancelled && GetTickCount64() - t < 5000, L"scan: cancel ends the wait");

        t = GetTickCount64();
        usbkey::ScanDrives(D | E | H, FakeDrive, true, 300, nullptr, &scan);
        ULONGLONG took = GetTickCount64() - t;
        Check(took >= 250 && took < 5000, L"scan: a hung drive holds the caller only for the limit");
        Check(scan.dwKeys == E && scan.dwUnknown == H, L"scan: the other stick is read, the hung drive is reported");
        const LONG cHung = g_cHung;

        t = GetTickCount64();
        usbkey::ScanDrives(E | H, FakeDrive, true, 30000, nullptr, &scan);
        Check(GetTickCount64() - t < 10000 && scan.dwKeys == E && scan.dwUnknown == H,
              L"scan: the next scan does not wait for it again");
        Check(g_cHung == cHung, L"scan: and starts no second thread for it");

        SetEvent(g_hRelease);
        bool fBack = false;
        for (int i = 0; i < 100 && !fBack; i++)
        {
            usbkey::ScanDrives(H, FakeDrive, true, 5000, nullptr, &scan);
            fBack = scan.dwKeys == H && scan.dwUnknown == 0;
            Sleep(fBack ? 0 : 50);
        }
        Check(fBack, L"scan: a drive that answers again is read again");
        CloseHandle(hCancel);
        // g_hRelease stays open: a fake drive's thread may still be leaving it.
    }

    // The language setting round-trips and wins over the Windows language.
    // Restores whatever was set before.
    void TestLanguage()
    {
        lang::Setting before = lang::GetSetting();

        CheckHr(lang::SetSetting(lang::Setting::Turkish), S_OK, L"language: set Turkish");
        Check(lang::GetSetting() == lang::Setting::Turkish && lang::IsTurkish(), L"language: Turkish is used");
        Check(wcscmp(lang::Tx(L"a", L"b"), L"b") == 0, L"language: Tx picks Turkish");

        CheckHr(lang::SetSetting(lang::Setting::English), S_OK, L"language: set English");
        Check(lang::GetSetting() == lang::Setting::English && !lang::IsTurkish(), L"language: English is used");

        CheckHr(lang::SetSetting(lang::Setting::Auto), S_OK, L"language: set Auto");
        Check(lang::GetSetting() == lang::Setting::Auto, L"language: Auto deletes the value");
        Check(lang::IsTurkish() == (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH),
              L"language: Auto follows Windows");
        CheckHr(lang::SetSetting(lang::Setting::Auto), S_OK, L"language: Auto twice is fine");

        lang::SetSetting(before);
    }

    // Automatic sign-in is on unless the value is 0. Leaves the setting as it was.
    void TestAutoSignIn()
    {
        bool fBefore = autosignin::IsOn();
        DWORD dw = 0;
        DWORD cb = sizeof(dw);
        bool fHadValue = RegGetValueW(HKEY_LOCAL_MACHINE, autosignin::kKey, autosignin::kValue,
                                      RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &dw, &cb) == ERROR_SUCCESS;

        CheckHr(autosignin::Set(false), S_OK, L"auto sign-in: turn off");
        Check(!autosignin::IsOn(), L"auto sign-in: off is read back");
        CheckHr(autosignin::Set(true), S_OK, L"auto sign-in: turn on");
        Check(autosignin::IsOn(), L"auto sign-in: on is read back");
        RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, autosignin::kKey, autosignin::kValue);
        Check(autosignin::IsOn(), L"auto sign-in: on when never set");

        if (fHadValue)
        {
            autosignin::Set(fBefore);
        }
    }

    constexpr wchar_t kTestUser[] = L"ucp_test_user";
    constexpr wchar_t kTestUserPassword[] = L"Qz7#kLm9!vRw2$Nx"; // must not contain parts of the user name (complexity policy)

    // Creates the temporary local user and returns its SID string.
    bool CreateTestUser(PWSTR pszSid, size_t cchSid)
    {
        NetUserDel(nullptr, kTestUser); // leftover from an aborted run

        USER_INFO_1 ui = {};
        ui.usri1_name = const_cast<PWSTR>(kTestUser);
        ui.usri1_password = const_cast<PWSTR>(kTestUserPassword);
        ui.usri1_priv = USER_PRIV_USER;
        ui.usri1_flags = UF_SCRIPT | UF_DONT_EXPIRE_PASSWD;
        DWORD dwParm = 0;
        NET_API_STATUS st = NetUserAdd(nullptr, 1, reinterpret_cast<LPBYTE>(&ui), &dwParm);
        if (st != NERR_Success)
        {
            wprintf(L"NetUserAdd failed: %lu (run as administrator)\n", st);
            return false;
        }

        BYTE sid[SECURITY_MAX_SID_SIZE];
        DWORD cbSid = sizeof(sid);
        WCHAR szDomain[256];
        DWORD cchDomain = ARRAYSIZE(szDomain);
        SID_NAME_USE use;
        PWSTR pszSidString = nullptr;
        if (!LookupAccountNameW(nullptr, kTestUser, sid, &cbSid, szDomain, &cchDomain, &use) ||
            !ConvertSidToStringSidW(sid, &pszSidString))
        {
            wprintf(L"Could not resolve the test user: %lu\n", GetLastError());
            return false;
        }
        HRESULT hr = StringCchCopyW(pszSid, cchSid, pszSidString);
        LocalFree(pszSidString);
        return SUCCEEDED(hr);
    }

    // A folder that plays the part of a USB stick.
    struct FakeStick
    {
        usbkey::UsbDrive drive;

        bool Create(PCWSTR pszBase, PCWSTR pszName, PCWSTR pszSerial)
        {
            ZeroMemory(&drive, sizeof(drive));
            if (FAILED(StringCchPrintfW(drive.szRoot, ARRAYSIZE(drive.szRoot), L"%s%s\\", pszBase, pszName)) ||
                FAILED(StringCchCopyW(drive.szSerial, ARRAYSIZE(drive.szSerial), pszSerial)))
            {
                return false;
            }
            return CreateDirectoryW(drive.szRoot, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
        }

        void Path(PWSTR pszPath, size_t cchPath) const
        {
            StringCchPrintfW(pszPath, cchPath, L"%s%s", drive.szRoot, usbkey::kKeyFileName);
        }

        void Remove() const
        {
            WCHAR szPath[MAX_PATH];
            Path(szPath, ARRAYSIZE(szPath));
            DeleteFileW(szPath);
            usbkey::DiscardKeyFileTemp(drive.szRoot);
            RemoveDirectoryW(drive.szRoot);
        }
    };

    HRESULT WriteKey(const FakeStick& stick, const usbkey::KeyFile& key)
    {
        HRESULT hr = usbkey::WriteKeyFileTemp(stick.drive.szRoot, key);
        if (SUCCEEDED(hr))
        {
            hr = usbkey::CommitKeyFile(stick.drive.szRoot);
        }
        return hr;
    }

    bool WriteRaw(const FakeStick& stick, const void* pData, DWORD cb)
    {
        WCHAR szPath[MAX_PATH];
        stick.Path(szPath, ARRAYSIZE(szPath));
        HANDLE h = CreateFileW(szPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        DWORD cbWritten = 0;
        bool fOk = WriteFile(h, pData, cb, &cbWritten, nullptr) && cbWritten == cb;
        CloseHandle(h);
        return fOk;
    }

    // A v2 key file holding the given SID characters and an all-zero token.
    bool WriteRawKey(const FakeStick& stick, const WCHAR* pSid, WORD cchSid)
    {
        BYTE buf[1024] = { 'U', 'C', 'P', 'K', 2 };
        DWORD cb = 5;
        CopyMemory(buf + cb, &cchSid, sizeof(cchSid));
        cb += sizeof(cchSid);
        CopyMemory(buf + cb, pSid, cchSid * sizeof(WCHAR));
        cb += static_cast<DWORD>(cchSid * sizeof(WCHAR));
        cb += 32; // token
        return WriteRaw(stick, buf, cb);
    }

    // True if the key's DACL is protected and lets no ordinary user in.
    bool IsPrivateKey(PCWSTR pszPath)
    {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, pszPath, 0, READ_CONTROL | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS)
        {
            return false;
        }
        static BYTE sd[4096];
        DWORD cb = sizeof(sd);
        LSTATUS ls = RegGetKeySecurity(hKey, DACL_SECURITY_INFORMATION, sd, &cb);
        RegCloseKey(hKey);
        PWSTR pszSddl = nullptr;
        if (ls != ERROR_SUCCESS ||
            !ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &pszSddl, nullptr))
        {
            return false;
        }
        bool fPrivate = wcsncmp(pszSddl, L"D:P", 3) == 0 &&
                        wcsstr(pszSddl, L";BU)") == nullptr &&
                        wcsstr(pszSddl, L";AU)") == nullptr &&
                        wcsstr(pszSddl, L";WD)") == nullptr;
        LocalFree(pszSddl);
        return fPrivate;
    }

    // True if the file's ACL is protected and gives nothing to Users,
    // Authenticated Users or Everyone.
    bool IsPrivateFile(PCWSTR pszPath)
    {
        static BYTE sd[4096];
        DWORD cb = 0;
        PWSTR pszSddl = nullptr;
        if (!GetFileSecurityW(pszPath, DACL_SECURITY_INFORMATION, sd, sizeof(sd), &cb) ||
            !ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &pszSddl, nullptr))
        {
            return false;
        }
        bool fPrivate = wcsncmp(pszSddl, L"D:P", 3) == 0 &&
                        wcsstr(pszSddl, L";BU)") == nullptr &&
                        wcsstr(pszSddl, L";AU)") == nullptr &&
                        wcsstr(pszSddl, L";WD)") == nullptr;
        LocalFree(pszSddl);
        return fPrivate;
    }

    // True if the Blocked list has an entry for this SID.
    bool HasBlockEntry(PCWSTR pszSid)
    {
        return RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\StickIn\\Blocked", pszSid, RRF_RT_ANY | RRF_SUBKEY_WOW6464KEY,
                            nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }

    // Unlocks from the given sticks and compares the password.
    HRESULT Unlock(PCWSTR pszSid, const usbkey::UsbDrive* pDrives, DWORD cDrives,
                   PCWSTR pszWant, BYTE* pRecordId = nullptr)
    {
        PWSTR pszPassword = nullptr;
        HRESULT hr = usbkey::UnlockPasswordFrom(pszSid, pDrives, cDrives, &pszPassword, pRecordId);
        if (SUCCEEDED(hr) && (pszPassword == nullptr || wcscmp(pszPassword, pszWant) != 0))
        {
            hr = E_FAIL; // opened, but to the wrong password
        }
        usbkey::FreePassword(pszPassword);
        return hr;
    }

    void TestAccountKinds(PCWSTR pszUserSid)
    {
        wprintf(L"\n-- account kinds\n");
        Check(usbkey::GetAccountKind(pszUserSid) == usbkey::AccountKind::Local,
              L"new local user is Local");
        Check(usbkey::GetAccountKind(L"S-1-5-18") == usbkey::AccountKind::NotUser,
              L"LocalSystem is NotUser");
        Check(usbkey::GetAccountKind(L"S-1-5-32-544") == usbkey::AccountKind::NotUser,
              L"Administrators group is NotUser");
        Check(usbkey::GetAccountKind(L"S-1-12-1-1111111111-2222222222-3333333333-4444444444") == usbkey::AccountKind::Organization,
              L"Entra ID SID is Organization");
        Check(usbkey::GetAccountKind(L"S-1-5-21-1-2-3-424242") == usbkey::AccountKind::Unknown,
              L"unknown SID is Unknown");
        Check(usbkey::GetAccountKind(L"not a sid") == usbkey::AccountKind::Unknown,
              L"malformed SID is Unknown");
        Check(usbkey::GetAccountKind(L"") == usbkey::AccountKind::Unknown,
              L"empty SID is Unknown");
    }

    void TestKeyFile(PCWSTR pszBase, PCWSTR pszSid)
    {
        wprintf(L"\n-- key file\n");
        FakeStick stick;
        if (!stick.Create(pszBase, L"keyfile", L"SERIAL-KF"))
        {
            Check(false, L"create fake stick");
            return;
        }

        usbkey::KeyFile key;
        usbkey::KeyFile read;
        CheckHr(usbkey::NewKey(pszSid, &key), S_OK, L"NewKey");
        CheckHr(WriteKey(stick, key), S_OK, L"write and commit key file");
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), S_OK, L"read key file back");
        Check(wcscmp(read.szSid, pszSid) == 0 && memcmp(read.token, key.token, sizeof(key.token)) == 0,
              L"key file round trip keeps SID and token");
        WCHAR szKeyPath[MAX_PATH];
        StringCchPrintfW(szKeyPath, ARRAYSIZE(szKeyPath), L"%s%s", stick.drive.szRoot, usbkey::kKeyFileName);
        Check(IsPrivateFile(szKeyPath), L"on NTFS only SYSTEM and Administrators can read the key file");

        usbkey::KeyFile key2;
        usbkey::NewKey(pszSid, &key2);
        Check(memcmp(key.token, key2.token, sizeof(key.token)) != 0, L"each NewKey has a fresh token");

        const BYTE truncated[] = { 'U', 'C', 'P', 'K', 2, 5, 0 };
        WriteRaw(stick, truncated, sizeof(truncated));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_BAD_FILE, L"truncated key file is BAD_FILE");

        const BYTE wrongMagic[64] = { 'X', 'X', 'X', 'X', 2 };
        WriteRaw(stick, wrongMagic, sizeof(wrongMagic));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_BAD_FILE, L"wrong magic is BAD_FILE");

        static BYTE huge[4096] = { 'U', 'C', 'P', 'K', 2 };
        WriteRaw(stick, huge, sizeof(huge));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_BAD_FILE, L"oversized key file is BAD_FILE");

        // The SID text on the stick must be a plain SID.
        const WCHAR szPlain[] = L"S-1-5-21-1-2-3-1001";
        WriteRawKey(stick, szPlain, static_cast<WORD>(ARRAYSIZE(szPlain) - 1));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), S_OK, L"plain SID in key file is read");
        const WCHAR szEscape[] = L"S-1-5-21-1-2-3-1001\x1b[2J";
        WriteRawKey(stick, szEscape, static_cast<WORD>(ARRAYSIZE(szEscape) - 1));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_BAD_FILE, L"SID with control characters is BAD_FILE");
        const WCHAR szHidden[] = L"S-1-5-21-1-2-3-1001\0junk";
        WriteRawKey(stick, szHidden, static_cast<WORD>(ARRAYSIZE(szHidden) - 1));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_BAD_FILE, L"SID with text after a NUL is BAD_FILE");
        const WCHAR szAlias[] = L"BA";
        WriteRawKey(stick, szAlias, static_cast<WORD>(ARRAYSIZE(szAlias) - 1));
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_BAD_FILE, L"SDDL alias as SID is BAD_FILE");

        stick.Remove();
        CheckHr(usbkey::ReadKeyFile(stick.drive.szRoot, &read), usbkey::E_USBKEY_NO_DEVICE, L"missing key file is NO_DEVICE");
    }

    // True if StoreRecord noted pszSid for the uninstaller.
    bool IsNoted(PCWSTR pszSid)
    {
        usbkey::EnrolledSid sids[64];
        DWORD c = usbkey::ListEnrolledSids(sids, ARRAYSIZE(sids));
        for (DWORD i = 0; i < c; i++)
        {
            if (_wcsicmp(sids[i].szSid, pszSid) == 0)
            {
                return true;
            }
        }
        return false;
    }

    void TestRecord(PCWSTR pszBase, PCWSTR pszSid)
    {
        wprintf(L"\n-- encrypted record\n");
        FakeStick a, b, other;
        if (!a.Create(pszBase, L"stickA", L"SERIAL-A") ||
            !b.Create(pszBase, L"stickB", L"SERIAL-B") ||
            !other.Create(pszBase, L"stickOther", L"SERIAL-O"))
        {
            Check(false, L"create fake sticks");
            return;
        }
        const PCWSTR pszPassword = L"Pässwörd with ünïcode 42!";

        usbkey::DeleteRecord(pszSid);
        Check(!usbkey::IsEnrolled(pszSid), L"not enrolled before StoreRecord");

        usbkey::KeyFile key;
        usbkey::NewKey(pszSid, &key);
        WriteKey(a, key);
        CheckHr(Unlock(pszSid, &a.drive, 1, pszPassword), usbkey::E_USBKEY_NOT_ENROLLED, L"key file without record is NOT_ENROLLED");

        CheckHr(usbkey::StoreRecord(key, a.drive.szSerial, pszPassword), S_OK, L"StoreRecord");
        Check(usbkey::IsEnrolled(pszSid), L"enrolled after StoreRecord");
        Check(IsNoted(pszSid), L"StoreRecord notes the SID for the uninstaller");
        Check(IsPrivateKey(L"SOFTWARE\\StickIn\\Enrolled"), L"only SYSTEM and Administrators can read the Enrolled list");

        BYTE recordId[usbkey::kRecordIdBytes] = {};
        CheckHr(Unlock(pszSid, &a.drive, 1, pszPassword, recordId), S_OK, L"original stick opens the record");
        CheckHr(Unlock(pszSid, nullptr, 0, pszPassword), usbkey::E_USBKEY_NO_DEVICE, L"no sticks is NO_DEVICE");
        CheckHr(Unlock(pszSid, &other.drive, 1, pszPassword), usbkey::E_USBKEY_NO_DEVICE, L"stick without key file is NO_DEVICE");

        // Copy of the key file on a stick with another serial.
        WriteKey(b, key);
        CheckHr(Unlock(pszSid, &b.drive, 1, pszPassword), usbkey::E_USBKEY_MISMATCH, L"copy on another stick is MISMATCH");

        usbkey::UsbDrive copyThenOriginal[] = { b.drive, a.drive };
        CheckHr(Unlock(pszSid, copyThenOriginal, 2, pszPassword), S_OK, L"copy plugged in before the original still opens");

        usbkey::UsbDrive noSerial = a.drive;
        noSerial.szSerial[0] = L'\0';
        CheckHr(Unlock(pszSid, &noSerial, 1, pszPassword), usbkey::E_USBKEY_NO_SERIAL, L"stick without serial is NO_SERIAL");

        // Key file made for somebody else.
        usbkey::KeyFile otherKey;
        usbkey::NewKey(L"S-1-5-21-1-2-3-999", &otherKey);
        WriteKey(other, otherKey);
        CheckHr(Unlock(pszSid, &other.drive, 1, pszPassword), usbkey::E_USBKEY_OTHER_USER, L"key of another user is OTHER_USER");
        usbkey::UsbDrive otherThenOriginal[] = { other.drive, a.drive };
        CheckHr(Unlock(pszSid, otherThenOriginal, 2, pszPassword), S_OK, L"another user's stick next to ours still opens");

        // Which plugged-in stick counts as this user's own after a failed logon.
        CheckHr(usbkey::CheckKeyFrom(pszSid, &a.drive, 1), S_OK, L"CheckKeyFrom: own stick");
        CheckHr(usbkey::CheckKeyFrom(pszSid, &b.drive, 1), usbkey::E_USBKEY_MISMATCH, L"CheckKeyFrom: copy is not own");
        CheckHr(usbkey::CheckKeyFrom(pszSid, &other.drive, 1), usbkey::E_USBKEY_OTHER_USER, L"CheckKeyFrom: another user's stick is not own");
        usbkey::RetryGate gate;
        gate.OnFailure();
        gate.OnInsert(SUCCEEDED(usbkey::CheckKeyFrom(pszSid, &other.drive, 1)));
        gate.OnInsert(SUCCEEDED(usbkey::CheckKeyFrom(pszSid, &b.drive, 1)));
        Check(gate.IsSuppressed(), L"retry gate: another user's stick and a copy keep autologon off");
        gate.OnInsert(SUCCEEDED(usbkey::CheckKeyFrom(pszSid, &a.drive, 1)));
        Check(!gate.IsSuppressed(), L"retry gate: own stick turns autologon on");

        // Wrong-password protection.
        CheckHr(usbkey::BlockRecord(pszSid, recordId), S_OK, L"BlockRecord");
        Check(IsPrivateKey(L"SOFTWARE\\StickIn\\Blocked"), L"only SYSTEM and Administrators can read the Blocked list");
        CheckHr(Unlock(pszSid, &a.drive, 1, pszPassword), usbkey::E_USBKEY_BLOCKED, L"blocked record is BLOCKED");

        // Re-provisioning: new key and record, block cleared, old key dead.
        usbkey::KeyFile newKey;
        usbkey::NewKey(pszSid, &newKey);
        CheckHr(usbkey::StoreRecord(newKey, a.drive.szSerial, L"new password"), S_OK, L"re-provision StoreRecord");
        CheckHr(Unlock(pszSid, &a.drive, 1, L"new password"), usbkey::E_USBKEY_MISMATCH,
                L"old key file does not open the new record");
        WriteKey(a, newKey);
        CheckHr(Unlock(pszSid, &a.drive, 1, L"new password"), S_OK, L"new key opens, block cleared");

        // Password limits.
        WCHAR szLong[usbkey::kMaxPasswordChars + 2];
        for (size_t i = 0; i < ARRAYSIZE(szLong) - 1; i++)
        {
            szLong[i] = L'x';
        }
        szLong[ARRAYSIZE(szLong) - 1] = L'\0';
        CheckHr(usbkey::StoreRecord(newKey, a.drive.szSerial, szLong), E_INVALIDARG, L"password over the limit is refused");
        CheckHr(usbkey::StoreRecord(newKey, a.drive.szSerial, L""), E_INVALIDARG, L"empty password is refused");
        szLong[usbkey::kMaxPasswordChars] = L'\0';
        CheckHr(usbkey::StoreRecord(newKey, a.drive.szSerial, szLong), S_OK, L"password at the limit is stored");
        CheckHr(Unlock(pszSid, &a.drive, 1, szLong), S_OK, L"password at the limit round trips");

        CheckHr(usbkey::BlockRecord(pszSid, recordId), S_OK, L"BlockRecord before DeleteRecord");
        CheckHr(usbkey::DeleteRecord(pszSid), S_OK, L"DeleteRecord");
        Check(!HasBlockEntry(pszSid), L"DeleteRecord clears the block once the record is gone");
        Check(!usbkey::IsEnrolled(pszSid), L"not enrolled after DeleteRecord");
        Check(!IsNoted(pszSid), L"DeleteRecord drops the note");
        CheckHr(Unlock(pszSid, &a.drive, 1, szLong), usbkey::E_USBKEY_NOT_ENROLLED, L"deleted record is NOT_ENROLLED");

        usbkey::ClearBlock(pszSid);
        a.Remove();
        b.Remove();
        other.Remove();
    }
}

int wmain()
{
    WCHAR szTemp[MAX_PATH];
    WCHAR szBase[MAX_PATH];
    if (!GetTempPathW(ARRAYSIZE(szTemp), szTemp) ||
        FAILED(StringCchPrintfW(szBase, ARRAYSIZE(szBase), L"%sucp-tests-%lu\\", szTemp, GetCurrentProcessId())) ||
        !CreateDirectoryW(szBase, nullptr))
    {
        wprintf(L"Could not create the test folder.\n");
        return 2;
    }

    WCHAR szSid[usbkey::kMaxSidChars];
    if (!CreateTestUser(szSid, ARRAYSIZE(szSid)))
    {
        RemoveDirectoryW(szBase);
        return 2;
    }
    wprintf(L"test user %s  SID %s\n", kTestUser, szSid);

    TestDriveKind();
    TestRetryGate();
    TestInsertGate();
    TestKeyWatch();
    TestStickScan();
    TestLanguage();
    TestAutoSignIn();
    TestAccountKinds(szSid);
    TestKeyFile(szBase, szSid);
    TestRecord(szBase, szSid);

    usbkey::DeleteRecord(szSid);
    usbkey::ClearBlock(szSid);
    NetUserDel(nullptr, kTestUser);
    RemoveDirectoryW(szBase);

    wprintf(L"\n%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
