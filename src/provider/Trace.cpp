// See Trace.h.

#include "Trace.h"
#include <strsafe.h>
#include <stdarg.h>
#include <sddl.h>
#include <aclapi.h>
#include <shlobj.h>
#include <knownfolders.h>

namespace
{
    constexpr wchar_t kKey[]     = L"SOFTWARE\\StickIn";
    constexpr wchar_t kDirName[] = L"\\StickIn";
    constexpr wchar_t kFileName[] = L"\\trace.log";

    // -1 unknown, 0 off, 1 on. Read once per process.
    volatile LONG g_enabled = -1;

    bool IsEnabled()
    {
        LONG state = g_enabled;
        if (state < 0)
        {
            DWORD value = 0;
            DWORD cb = sizeof(value);
            state = (RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"Trace", RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,
                                  nullptr, &value, &cb) == ERROR_SUCCESS && value != 0) ? 1 : 0;
            InterlockedExchange(&g_enabled, state);
        }
        return state == 1;
    }

    // SYSTEM and Administrators only, not inherited from ProgramData (where
    // Users can create files and read them).
    constexpr wchar_t kDirSddl[] = L"O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";

    // The trace folder inside Windows' own ProgramData folder (the one the
    // installer protects), not a fixed C:\\ path: on a PC where Windows is on
    // another drive, C:\\ProgramData may belong to a standard user.
    bool GetTraceDir(_Out_writes_(cch) PWSTR pszDir, size_t cch)
    {
        PWSTR pszProgramData = nullptr;
        bool fOk = SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &pszProgramData)) &&
                   SUCCEEDED(StringCchPrintfW(pszDir, cch, L"%s%s", pszProgramData, kDirName));
        CoTaskMemFree(pszProgramData);
        return fOk;
    }

    // Opens the trace folder if it is a real directory that only SYSTEM and
    // Administrators control. LogonUI runs as SYSTEM: a folder a standard
    // user created first (or turned into a junction) could otherwise
    // redirect the write to any file. The handle is opened without
    // FILE_SHARE_DELETE, so while it is open the folder cannot be renamed
    // or replaced. Returns INVALID_HANDLE_VALUE if the folder is not safe.
    HANDLE OpenSafeTraceDir(_In_ PCWSTR pszDir)
    {
        SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(kDirSddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        {
            CreateDirectoryW(pszDir, &sa);
            LocalFree(sa.lpSecurityDescriptor);
        }

        HANDLE hDir = CreateFileW(pszDir, READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (hDir == INVALID_HANDLE_VALUE)
        {
            return INVALID_HANDLE_VALUE;
        }
        bool fSafe = false;
        BY_HANDLE_FILE_INFORMATION dirInfo = {};
        if (GetFileInformationByHandle(hDir, &dirInfo) &&
            (dirInfo.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(dirInfo.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        {
            PSID pOwner = nullptr;
            PSECURITY_DESCRIPTOR pSd = nullptr;
            if (GetSecurityInfo(hDir, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                &pOwner, nullptr, nullptr, nullptr, &pSd) == ERROR_SUCCESS)
            {
                SECURITY_DESCRIPTOR_CONTROL control = 0;
                DWORD dwRevision = 0;
                fSafe = pOwner != nullptr &&
                        (IsWellKnownSid(pOwner, WinLocalSystemSid) || IsWellKnownSid(pOwner, WinBuiltinAdministratorsSid)) &&
                        GetSecurityDescriptorControl(pSd, &control, &dwRevision) && (control & SE_DACL_PROTECTED);
                LocalFree(pSd);
            }
        }
        if (!fSafe)
        {
            CloseHandle(hDir);
            return INVALID_HANDLE_VALUE;
        }
        return hDir;
    }

    // True if the opened file is trace.log directly inside the folder that
    // hDir points to. Both paths are the real ones Windows resolved, so a link
    // anywhere on the way would show up as a different path.
    bool IsInDir(HANDLE hFile, HANDLE hDir)
    {
        WCHAR szDir[MAX_PATH * 2];
        WCHAR szFile[MAX_PATH * 2];
        WCHAR szWant[MAX_PATH * 2];
        DWORD cchDir = GetFinalPathNameByHandleW(hDir, szDir, ARRAYSIZE(szDir), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        DWORD cchFile = GetFinalPathNameByHandleW(hFile, szFile, ARRAYSIZE(szFile), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        return cchDir != 0 && cchDir < ARRAYSIZE(szDir) && cchFile != 0 && cchFile < ARRAYSIZE(szFile) &&
               SUCCEEDED(StringCchPrintfW(szWant, ARRAYSIZE(szWant), L"%s%s", szDir, kFileName)) &&
               CompareStringOrdinal(szFile, -1, szWant, -1, TRUE) == CSTR_EQUAL;
    }
}

void Trace(_In_z_ _Printf_format_string_ PCWSTR pszFormat, ...)
{
    if (!IsEnabled())
    {
        return;
    }

    DWORD dwLastError = GetLastError();

    WCHAR szMessage[512];
    va_list args;
    va_start(args, pszFormat);
    StringCchVPrintfW(szMessage, ARRAYSIZE(szMessage), pszFormat, args);
    va_end(args);

    SYSTEMTIME st;
    GetLocalTime(&st);
    WCHAR szLine[640];
    StringCchPrintfW(szLine, ARRAYSIZE(szLine), L"%02u:%02u:%02u.%03u pid=%lu tid=%lu %s\r\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                     GetCurrentProcessId(), GetCurrentThreadId(), szMessage);

    char szUtf8[1024];
    int cb = WideCharToMultiByte(CP_UTF8, 0, szLine, -1, szUtf8, sizeof(szUtf8), nullptr, nullptr);
    if (cb > 1)
    {
        WCHAR szDir[MAX_PATH];
        WCHAR szFile[MAX_PATH];
        HANDLE hDir = (GetTraceDir(szDir, ARRAYSIZE(szDir)) &&
                       SUCCEEDED(StringCchPrintfW(szFile, ARRAYSIZE(szFile), L"%s%s", szDir, kFileName)))
            ? OpenSafeTraceDir(szDir)
            : INVALID_HANDLE_VALUE;
        if (hDir != INVALID_HANDLE_VALUE)
        {
            HANDLE h = CreateFileW(szFile, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                // Never write through a link, into a file hard-linked
                // elsewhere, or into a file outside the checked folder.
                BY_HANDLE_FILE_INFORMATION info = {};
                if (GetFileInformationByHandle(h, &info) && info.nNumberOfLinks == 1 &&
                    !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
                    IsInDir(h, hDir))
                {
                    DWORD cbWritten = 0;
                    WriteFile(h, szUtf8, static_cast<DWORD>(cb - 1), &cbWritten, nullptr);
                }
                CloseHandle(h);
            }
            CloseHandle(hDir);
        }
    }

    SetLastError(dwLastError);
}
