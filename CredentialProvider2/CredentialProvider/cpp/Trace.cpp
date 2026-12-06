// See Trace.h.

#include "Trace.h"
#include <strsafe.h>
#include <stdarg.h>

namespace
{
    constexpr wchar_t kKey[]  = L"SOFTWARE\\UsbCredProv";
    constexpr wchar_t kDir[]  = L"C:\\ProgramData\\UsbCredProv";
    constexpr wchar_t kFile[] = L"C:\\ProgramData\\UsbCredProv\\trace.log";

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
        CreateDirectoryW(kDir, nullptr);
        HANDLE h = CreateFileW(kFile, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            DWORD cbWritten = 0;
            WriteFile(h, szUtf8, static_cast<DWORD>(cb - 1), &cbWritten, nullptr);
            CloseHandle(h);
        }
    }

    SetLastError(dwLastError);
}
