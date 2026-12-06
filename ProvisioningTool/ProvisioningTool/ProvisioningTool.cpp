// USB Key Provisioning Tool
//
// Enrolls a user for the USB key credential provider: writes a random token
// to the chosen USB stick and stores the user's password, encrypted with a
// key bound to that token, the stick's hardware serial and the user's SID,
// as LSA private data on this machine. See shared/UsbKey.h.
//
// Must run elevated (the manifest asks for it): writing LSA private data
// needs administrator rights.

#include <windows.h>
#include <lm.h>
#include <shellapi.h>
#include <sddl.h>
#include <stdio.h>
#include <wchar.h>
#include <strsafe.h>

#include "../../shared/UsbKey.h"

namespace
{
    constexpr int kMaxPasswordTries = 3;

    // Reads one line from stdin without the newline. Returns false on EOF.
    bool ReadLine(_Out_writes_(cch) PWSTR psz, size_t cch)
    {
        if (!fgetws(psz, static_cast<int>(cch), stdin))
        {
            psz[0] = L'\0';
            return false;
        }
        size_t len = wcslen(psz);
        if (len > 0 && psz[len - 1] == L'\n')
        {
            psz[--len] = L'\0';
        }
        else
        {
            // Line longer than the buffer: drop the rest.
            wint_t c;
            while ((c = fgetwc(stdin)) != L'\n' && c != WEOF)
            {
            }
        }
        if (len > 0 && psz[len - 1] == L'\r')
        {
            psz[--len] = L'\0';
        }
        return true;
    }

    void WaitForEnter()
    {
        wprintf(L"\nPress ENTER to exit...");
        WCHAR sz[8];
        ReadLine(sz, ARRAYSIZE(sz));
    }

    bool IsElevated()
    {
        HANDLE hToken = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
        {
            return false;
        }
        TOKEN_ELEVATION elevation = {};
        DWORD cb = 0;
        BOOL ok = GetTokenInformation(hToken, TokenElevation, &elevation, sizeof(elevation), &cb);
        CloseHandle(hToken);
        return ok && elevation.TokenIsElevated;
    }

    // Reads a password with echo off. Rejects input longer than the buffer
    // instead of letting the rest spill into the next prompt.
    HRESULT ReadPassword(_Out_writes_(cch) PWSTR psz, DWORD cch)
    {
        psz[0] = L'\0';
        HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
        DWORD dwOldMode = 0;
        if (hIn == INVALID_HANDLE_VALUE || !GetConsoleMode(hIn, &dwOldMode))
        {
            return HRESULT_FROM_WIN32(GetLastError());
        }
        if (!SetConsoleMode(hIn, (dwOldMode & ~ENABLE_ECHO_INPUT) | ENABLE_LINE_INPUT))
        {
            return HRESULT_FROM_WIN32(GetLastError());
        }

        HRESULT hr = S_OK;
        DWORD dwRead = 0;
        if (!ReadConsoleW(hIn, psz, cch - 1, &dwRead, nullptr))
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
            dwRead = 0;
        }
        psz[dwRead] = L'\0';

        bool fComplete = dwRead > 0 && psz[dwRead - 1] == L'\n';
        if (SUCCEEDED(hr) && !fComplete)
        {
            // Too long: drain the rest of the line and fail.
            WCHAR szDrain[64];
            DWORD dwDrain = 0;
            while (ReadConsoleW(hIn, szDrain, ARRAYSIZE(szDrain), &dwDrain, nullptr) && dwDrain > 0 &&
                   szDrain[dwDrain - 1] != L'\n')
            {
            }
            SecureZeroMemory(szDrain, sizeof(szDrain));
            SecureZeroMemory(psz, cch * sizeof(WCHAR));
            hr = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        }
        else if (SUCCEEDED(hr))
        {
            size_t len = dwRead;
            while (len > 0 && (psz[len - 1] == L'\n' || psz[len - 1] == L'\r'))
            {
                psz[--len] = L'\0';
            }
        }

        SetConsoleMode(hIn, dwOldMode);
        wprintf(L"\n");
        return hr;
    }

    bool SelectUsbDrive(_Out_ usbkey::UsbDrive* pDrive)
    {
        usbkey::UsbDrive drives[26];
        DWORD cDrives = usbkey::EnumerateUsbDrives(drives, ARRAYSIZE(drives));
        if (cDrives == 0)
        {
            wprintf(L"ERROR: No USB drive found. Insert the USB stick and try again.\n");
            return false;
        }

        wprintf(L"\nUSB drives:\n");
        for (DWORD i = 0; i < cDrives; i++)
        {
            wprintf(L" [%lu] %s  serial: %s\n", i + 1, drives[i].szRoot,
                    drives[i].szSerial[0] ? drives[i].szSerial : L"(none)");
        }

        for (;;)
        {
            wprintf(L"Drive number (empty to cancel): ");
            WCHAR szLine[16];
            if (!ReadLine(szLine, ARRAYSIZE(szLine)) || szLine[0] == L'\0')
            {
                return false;
            }
            unsigned long n = wcstoul(szLine, nullptr, 10);
            if (n >= 1 && n <= cDrives)
            {
                *pDrive = drives[n - 1];
                if (pDrive->szSerial[0] == L'\0')
                {
                    wprintf(L"ERROR: This stick reports no hardware serial number, so the key\n"
                            L"cannot be bound to it. Use another USB stick.\n");
                    return false;
                }
                return true;
            }
            wprintf(L"Invalid selection.\n");
        }
    }

    // Asks for a user name (default: the user running the tool) and
    // resolves it to the account's own name, its domain (the computer name
    // for local accounts) and its SID string.
    bool SelectUser(_Out_writes_(cchUser) PWSTR pszUser, DWORD cchUser,
                    _Out_writes_(cchDomain) PWSTR pszDomain, DWORD cchDomain,
                    _Out_writes_(cchSid) PWSTR pszSid, DWORD cchSid)
    {
        WCHAR szDefault[256] = {};
        DWORD cchDefault = ARRAYSIZE(szDefault);
        if (!GetUserNameW(szDefault, &cchDefault))
        {
            szDefault[0] = L'\0';
        }

        wprintf(L"\nWindows user name [%s]: ", szDefault);
        if (!ReadLine(pszUser, cchUser))
        {
            return false;
        }
        if (pszUser[0] == L'\0')
        {
            StringCchCopyW(pszUser, cchUser, szDefault);
        }

        BYTE sidBuf[SECURITY_MAX_SID_SIZE];
        DWORD cbSid = sizeof(sidBuf);
        WCHAR szDomain[256];
        DWORD cchDomainLookup = ARRAYSIZE(szDomain);
        SID_NAME_USE use;
        if (!LookupAccountNameW(nullptr, pszUser, sidBuf, &cbSid, szDomain, &cchDomainLookup, &use))
        {
            wprintf(L"ERROR: User '%s' not found (error %lu).\n", pszUser, GetLastError());
            return false;
        }
        if (use != SidTypeUser)
        {
            wprintf(L"ERROR: '%s' is not a user account.\n", pszUser);
            return false;
        }

        PWSTR pszSidString = nullptr;
        if (!ConvertSidToStringSidW(sidBuf, &pszSidString))
        {
            wprintf(L"ERROR: Could not convert SID (error %lu).\n", GetLastError());
            return false;
        }
        HRESULT hr = StringCchCopyW(pszSid, cchSid, pszSidString);
        LocalFree(pszSidString);
        if (FAILED(hr))
        {
            return false;
        }

        // Canonical name and domain, also when the input was DOMAIN\user or a UPN.
        DWORD cchName = cchUser;
        DWORD cchDom = cchDomain;
        if (!LookupAccountSidW(nullptr, sidBuf, pszUser, &cchName, pszDomain, &cchDom, &use))
        {
            wprintf(L"ERROR: Could not resolve the account (error %lu).\n", GetLastError());
            return false;
        }
        wprintf(L"User: %s\\%s  SID: %s\n", pszDomain, pszUser, pszSid);
        return true;
    }

    bool AskYesNo(PCWSTR pszQuestion)
    {
        wprintf(L"%s [y/N]: ", pszQuestion);
        WCHAR sz[8];
        return ReadLine(sz, ARRAYSIZE(sz)) && (sz[0] == L'y' || sz[0] == L'Y');
    }

    // Only plain local accounts are supported; explains why anything else is refused.
    bool IsSupportedAccount(PCWSTR pszUser, PCWSTR pszSid)
    {
        switch (usbkey::GetAccountKind(pszSid))
        {
        case usbkey::AccountKind::Local:
            return true;
        case usbkey::AccountKind::MicrosoftAccount:
            // Converting is the user's decision and has no supported API:
            // only open the Windows page that does it.
            wprintf(L"\n'%s' signs in with a Microsoft account. USB key login works only with\n"
                    L"local accounts, because it needs a Windows password (many Microsoft accounts\n"
                    L"have none).\n\n"
                    L"To use it, switch this user to a local account in Settings:\n"
                    L"  Accounts > Your info > \"Sign in with a local account instead\".\n"
                    L"Windows asks for a new local password. Files and apps stay; OneDrive and\n"
                    L"settings sync stop until you sign in to them again. Then run this tool again.\n\n",
                    pszUser);
            if (AskYesNo(L"Open that Settings page now?"))
            {
                ShellExecuteW(nullptr, L"open", L"ms-settings:yourinfo", nullptr, nullptr, SW_SHOWNORMAL);
            }
            return false;
        case usbkey::AccountKind::Organization:
            wprintf(L"ERROR: '%s' is a domain or work/school (Entra ID) account.\n"
                    L"USB key login only supports local accounts of this PC.\n", pszUser);
            return false;
        case usbkey::AccountKind::NotUser:
            wprintf(L"ERROR: '%s' is not a user account.\n", pszUser);
            return false;
        default:
            wprintf(L"ERROR: Could not confirm that '%s' is a local account of this PC.\n", pszUser);
            return false;
        }
    }

    // Checks the password with Windows before it is stored, so a typo never
    // ends up on the key (a wrong key plus autologon could lock the account).
    // Returns S_OK, S_FALSE (wrong password) or a failure the user may override.
    HRESULT VerifyPassword(PCWSTR pszUser, PCWSTR pszDomain, PCWSTR pszPassword)
    {
        HANDLE hToken = nullptr;
        if (LogonUserW(pszUser, pszDomain, pszPassword, LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, &hToken))
        {
            CloseHandle(hToken);
            return S_OK;
        }
        DWORD dw = GetLastError();
        return (dw == ERROR_LOGON_FAILURE) ? S_FALSE : HRESULT_FROM_WIN32(dw);
    }

    // Reads and confirms the password, then checks it with Windows.
    // Password buffers: max length + CR + LF + terminator.
    constexpr DWORD kPasswordBufferChars = usbkey::kMaxPasswordChars + 3;

    bool GetVerifiedPassword(PCWSTR pszUser, PCWSTR pszDomain, _Out_writes_(cch) PWSTR pszPassword, DWORD cch)
    {
        WCHAR szConfirm[kPasswordBufferChars];
        bool fOk = false;

        for (int attempt = 0; attempt < kMaxPasswordTries && !fOk; attempt++)
        {
            wprintf(L"\nPassword of '%s' (not shown): ", pszUser);
            if (FAILED(ReadPassword(pszPassword, cch)))
            {
                wprintf(L"ERROR: Could not read the password (max %lu characters).\n", usbkey::kMaxPasswordChars);
                continue;
            }
            wprintf(L"Confirm password: ");
            if (FAILED(ReadPassword(szConfirm, ARRAYSIZE(szConfirm))))
            {
                wprintf(L"ERROR: Could not read the password.\n");
                continue;
            }
            if (wcscmp(pszPassword, szConfirm) != 0)
            {
                wprintf(L"ERROR: Passwords do not match.\n");
                continue;
            }
            if (pszPassword[0] == L'\0')
            {
                wprintf(L"ERROR: Password cannot be empty.\n");
                continue;
            }

            HRESULT hr = VerifyPassword(pszUser, pszDomain, pszPassword);
            if (hr == S_OK)
            {
                wprintf(L"Password verified with Windows.\n");
                fOk = true;
            }
            else if (hr == S_FALSE)
            {
                // Each wrong try counts toward the lockout threshold, so keep it short.
                wprintf(L"ERROR: Windows rejected this password.\n");
            }
            else
            {
                wprintf(L"WARNING: Could not verify the password with Windows (0x%08lX).\n", static_cast<unsigned long>(hr));
                fOk = AskYesNo(L"Store it without verification?");
            }
        }

        SecureZeroMemory(szConfirm, sizeof(szConfirm));
        if (!fOk)
        {
            SecureZeroMemory(pszPassword, cch * sizeof(WCHAR));
        }
        return fOk;
    }

    int Enroll()
    {
        usbkey::UsbDrive drive;
        if (!SelectUsbDrive(&drive))
        {
            return 1;
        }

        WCHAR szUser[256];
        WCHAR szDomain[256];
        WCHAR szSid[usbkey::kMaxSidChars];
        if (!SelectUser(szUser, ARRAYSIZE(szUser), szDomain, ARRAYSIZE(szDomain), szSid, ARRAYSIZE(szSid)))
        {
            return 1;
        }
        if (!IsSupportedAccount(szUser, szSid))
        {
            return 1;
        }

        // Do not silently take over a stick that holds another user's key.
        usbkey::KeyFile existing;
        if (SUCCEEDED(usbkey::ReadKeyFile(drive.szRoot, &existing)) &&
            CompareStringOrdinal(existing.szSid, -1, szSid, -1, TRUE) != CSTR_EQUAL)
        {
            WCHAR szOtherSid[usbkey::kMaxSidChars];
            StringCchCopyW(szOtherSid, ARRAYSIZE(szOtherSid), existing.szSid);
            SecureZeroMemory(&existing, sizeof(existing));
            wprintf(L"\nWARNING: This stick holds the key of another user (SID %s).\n"
                    L"Overwriting it stops that user's USB login.\n", szOtherSid);
            if (!AskYesNo(L"Overwrite?"))
            {
                return 1;
            }
            if (usbkey::IsEnrolled(szOtherSid) && AskYesNo(L"Also remove that user's USB login record on this PC?"))
            {
                usbkey::DeleteRecord(szOtherSid);
            }
        }
        SecureZeroMemory(&existing, sizeof(existing));

        WCHAR szPassword[kPasswordBufferChars];
        if (!GetVerifiedPassword(szUser, szDomain, szPassword, ARRAYSIZE(szPassword)))
        {
            wprintf(L"Nothing was changed.\n");
            return 1;
        }

        usbkey::KeyFile key;
        HRESULT hr = usbkey::NewKey(szSid, &key);
        if (SUCCEEDED(hr))
        {
            // Temp file first, then the LSA record, then rename. A failure
            // before the record is stored changes nothing. A failure of the
            // final rename leaves the new record with the old key file, so
            // the tool must be run again (it says so below).
            hr = usbkey::WriteKeyFileTemp(drive.szRoot, key);
            if (FAILED(hr))
            {
                wprintf(L"ERROR: Could not write to %s (0x%08lX).\n", drive.szRoot, static_cast<unsigned long>(hr));
            }
        }
        if (SUCCEEDED(hr))
        {
            hr = usbkey::StoreRecord(key, drive.szSerial, szPassword);
            if (FAILED(hr))
            {
                usbkey::DiscardKeyFileTemp(drive.szRoot);
                wprintf(L"ERROR: Could not store the record on this PC (0x%08lX).\n", static_cast<unsigned long>(hr));
            }
        }
        if (SUCCEEDED(hr))
        {
            hr = usbkey::CommitKeyFile(drive.szRoot);
            if (FAILED(hr))
            {
                wprintf(L"ERROR: The record is stored but the key file could not be finalized (0x%08lX).\n"
                        L"The old key on this stick no longer works. Run the tool again.\n", static_cast<unsigned long>(hr));
            }
        }

        SecureZeroMemory(szPassword, sizeof(szPassword));
        SecureZeroMemory(&key, sizeof(key));

        if (FAILED(hr))
        {
            return 1;
        }

        // Read back through the same path the credential provider uses.
        hr = usbkey::CheckKey(szSid);
        if (FAILED(hr))
        {
            wprintf(L"ERROR: Self-test failed (0x%08lX). Do not rely on this key.\n", static_cast<unsigned long>(hr));
            return 1;
        }

        wprintf(L"\nSUCCESS. The key on %s now unlocks '%s' on this PC.\n"
                L"Any older key for this user stops working.\n", drive.szRoot, szUser);
        return 0;
    }

    // Removes the USB login record (and any block) of every local user.
    // Used by the uninstaller; returns 0 if nothing failed.
    int RemoveAll()
    {
        int rc = 0;
        DWORD cRemoved = 0;
        WCHAR szComputer[MAX_COMPUTERNAME_LENGTH + 1];
        DWORD cchComputer = ARRAYSIZE(szComputer);
        if (!GetComputerNameW(szComputer, &cchComputer))
        {
            wprintf(L"ERROR: Could not read the computer name (%lu).\n", GetLastError());
            return 1;
        }
        DWORD hResume = 0;
        NET_API_STATUS st;
        do
        {
            USER_INFO_0* pUsers = nullptr;
            DWORD cRead = 0;
            DWORD cTotal = 0;
            st = NetUserEnum(nullptr, 0, FILTER_NORMAL_ACCOUNT, reinterpret_cast<LPBYTE*>(&pUsers),
                             MAX_PREFERRED_LENGTH, &cRead, &cTotal, &hResume);
            if ((st == NERR_Success || st == ERROR_MORE_DATA) && pUsers != nullptr)
            {
                for (DWORD i = 0; i < cRead; i++)
                {
                    // NetUserEnum has no level with the SID; look it up as
                    // COMPUTER\name so a domain account of the same name is not found.
                    WCHAR szQualified[MAX_COMPUTERNAME_LENGTH + 2 + UNLEN];
                    if (FAILED(StringCchPrintfW(szQualified, ARRAYSIZE(szQualified), L"%s\\%s",
                                                szComputer, pUsers[i].usri0_name)))
                    {
                        continue;
                    }
                    BYTE sid[SECURITY_MAX_SID_SIZE];
                    DWORD cbSid = sizeof(sid);
                    WCHAR szDomain[256];
                    DWORD cchDomain = ARRAYSIZE(szDomain);
                    SID_NAME_USE use;
                    PWSTR pszSid = nullptr;
                    if (!LookupAccountNameW(nullptr, szQualified, sid, &cbSid, szDomain, &cchDomain, &use) ||
                        !ConvertSidToStringSidW(sid, &pszSid))
                    {
                        continue;
                    }
                    if (usbkey::IsEnrolled(pszSid))
                    {
                        HRESULT hr = usbkey::DeleteRecord(pszSid);
                        if (SUCCEEDED(hr))
                        {
                            cRemoved++;
                            wprintf(L"Removed the USB key login of '%s'.\n", pUsers[i].usri0_name);
                        }
                        else
                        {
                            rc = 1;
                            wprintf(L"ERROR: Could not remove the record of '%s' (0x%08lX).\n",
                                    pUsers[i].usri0_name, static_cast<unsigned long>(hr));
                        }
                    }
                    usbkey::ClearBlock(pszSid);
                    LocalFree(pszSid);
                }
            }
            if (pUsers != nullptr)
            {
                NetApiBufferFree(pUsers);
            }
        } while (st == ERROR_MORE_DATA);

        if (st != NERR_Success)
        {
            wprintf(L"ERROR: Could not list the users of this PC (%lu).\n", st);
            return 1;
        }
        wprintf(L"%lu USB key login record(s) removed.\n", cRemoved);
        return rc;
    }

    int Remove()
    {
        WCHAR szUser[256];
        WCHAR szDomain[256];
        WCHAR szSid[usbkey::kMaxSidChars];
        if (!SelectUser(szUser, ARRAYSIZE(szUser), szDomain, ARRAYSIZE(szDomain), szSid, ARRAYSIZE(szSid)))
        {
            return 1;
        }
        if (!AskYesNo(L"Remove the USB key login for this user?"))
        {
            return 1;
        }
        HRESULT hr = usbkey::DeleteRecord(szSid);
        if (FAILED(hr))
        {
            wprintf(L"ERROR: Could not remove the record (0x%08lX).\n", static_cast<unsigned long>(hr));
            return 1;
        }
        wprintf(L"Removed. The USB key no longer works for '%s'.\n", szUser);
        return 0;
    }
}

int wmain(int argc, wchar_t** argv)
{
    // Non-interactive mode for the uninstaller.
    if (argc == 2 && _wcsicmp(argv[1], L"--remove-all") == 0)
    {
        if (!IsElevated())
        {
            wprintf(L"ERROR: Run this tool as administrator.\n");
            return 1;
        }
        return RemoveAll();
    }

    wprintf(L"USB Key Provisioning Tool\n");
    wprintf(L"-------------------------\n");

    if (!IsElevated())
    {
        wprintf(L"ERROR: Run this tool as administrator.\n");
        WaitForEnter();
        return 1;
    }

    wprintf(L" [1] Create / replace a USB key\n");
    wprintf(L" [2] Remove USB key login for a user\n");
    wprintf(L"Choice: ");

    WCHAR szChoice[8];
    int rc = 1;
    if (ReadLine(szChoice, ARRAYSIZE(szChoice)))
    {
        if (szChoice[0] == L'1')
        {
            rc = Enroll();
        }
        else if (szChoice[0] == L'2')
        {
            rc = Remove();
        }
    }

    WaitForEnter();
    return rc;
}
