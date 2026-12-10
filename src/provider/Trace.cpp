// See Trace.h.

#include "Trace.h"
#include <strsafe.h>
#include <stdarg.h>
#include <sddl.h>
#include <aclapi.h>

namespace
{
    constexpr wchar_t kKey[]  = L"SOFTWARE\\StickIn";
    constexpr wchar_t kDir[]  = L"C:\\ProgramData\\StickIn";
    constexpr wchar_t kFile[] = L"C:\\ProgramData\\StickIn\\trace.log";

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

    // True if the trace folder is a real directory that only SYSTEM and
    // Administrators control. LogonUI runs as SYSTEM: a folder a standard
    // user created first (or turned into a junction) could otherwise
    // redirect the write to any file.
    bool TraceDirIsSafe()
    {
        SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(kDirSddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        {
            CreateDirectoryW(kDir, &sa);
            LocalFree(sa.lpSecurityDescriptor);
        }

        HANDLE hDir = CreateFileW(kDir, READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (hDir == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        bool fSafe = false;
        FILE_ATTRIBUTE_TAG_INFO tag = {};
        if (GetFileInformationByHandleEx(hDir, FileAttributeTagInfo, &tag, sizeof(tag)) &&
            (tag.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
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
        CloseHandle(hDir);
        return fSafe;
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
        HANDLE h = TraceDirIsSafe()
            ? CreateFileW(kFile, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)
            : INVALID_HANDLE_VALUE;
        if (h != INVALID_HANDLE_VALUE)
        {
            // Never write through a link or into a file hard-linked elsewhere.
            BY_HANDLE_FILE_INFORMATION info = {};
            if (GetFileInformationByHandle(h, &info) && info.nNumberOfLinks == 1 &&
                !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
            {
                DWORD cbWritten = 0;
                WriteFile(h, szUtf8, static_cast<DWORD>(cb - 1), &cbWritten, nullptr);
            }
            CloseHandle(h);
        }
    }

    SetLastError(dwLastError);
}
