// See EventLog.h.

#include "EventLog.h"
#include <sddl.h>
#include <strsafe.h>

namespace
{
    volatile LONG g_cWarnings = 0;

    // The SID of the user running this process, in pBuffer.
    PSID ProcessUserSid(_Out_writes_bytes_(cbBuffer) BYTE* pBuffer, DWORD cbBuffer)
    {
        PSID pSid = nullptr;
        HANDLE hToken = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
        {
            DWORD cb = 0;
            if (GetTokenInformation(hToken, TokenUser, pBuffer, cbBuffer, &cb))
            {
                pSid = reinterpret_cast<TOKEN_USER*>(pBuffer)->User.Sid;
            }
            CloseHandle(hToken);
        }
        return pSid;
    }

    constexpr DWORD kTokenUserBytes = sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE;
}

namespace eventlog
{
    void Report(DWORD dwEventId, _In_opt_ PCWSTR pszUserSid, _In_ PCWSTR psz1, _In_opt_ PCWSTR psz2)
    {
        DWORD dwLastError = GetLastError();

        WORD wType;
        switch (dwEventId >> 30) // severity bits, see SeverityNames in Messages.mc
        {
        case 3:  wType = EVENTLOG_ERROR_TYPE;       break;
        case 2:  wType = EVENTLOG_WARNING_TYPE;     break;
        default: wType = EVENTLOG_INFORMATION_TYPE; break;
        }

        PCWSTR rgStrings[2] = { psz1, psz2 };
        WORD cStrings = psz2 ? 2 : 1;

        // Cap what one process can add, so a stick replugged over and over
        // cannot fill the log. Events that need the real key (a refused or
        // failed logon) are never capped: someone replugging a bad stick must
        // not be able to hide them behind the cap.
        if (wType != EVENTLOG_INFORMATION_TYPE && dwEventId != MSG_KEY_BLOCKED && dwEventId != MSG_KEY_LOGON_FAILED)
        {
            LONG n = InterlockedIncrement(&g_cWarnings);
            if (n > kMaxWarnings + 1)
            {
                SetLastError(dwLastError);
                return;
            }
            if (n == kMaxWarnings + 1)
            {
                dwEventId = MSG_EVENTS_SUPPRESSED;
                wType = EVENTLOG_WARNING_TYPE;
                cStrings = 0;
            }
        }

        BYTE tokenUser[kTokenUserBytes];
        PSID pSidToFree = nullptr;
        PSID pSid = nullptr;
        if (pszUserSid != nullptr)
        {
            if (ConvertStringSidToSidW(pszUserSid, &pSidToFree))
            {
                pSid = pSidToFree;
            }
        }
        else
        {
            pSid = ProcessUserSid(tokenUser, sizeof(tokenUser));
        }

        HANDLE hLog = RegisterEventSourceW(nullptr, kSource);
        if (hLog != nullptr)
        {
            ReportEventW(hLog, wType, 0, dwEventId, pSid, cStrings, 0, cStrings ? rgStrings : nullptr, nullptr);
            DeregisterEventSource(hLog);
        }

        if (pSidToFree != nullptr)
        {
            LocalFree(pSidToFree);
        }
        SetLastError(dwLastError);
    }

    void CurrentUserName(_Out_writes_(cch) PWSTR psz, DWORD cch)
    {
        StringCchCopyW(psz, cch, L"?");

        BYTE tokenUser[kTokenUserBytes];
        PSID pSid = ProcessUserSid(tokenUser, sizeof(tokenUser));
        if (pSid == nullptr)
        {
            return;
        }
        WCHAR szName[256];
        WCHAR szDomain[256];
        DWORD cchName = ARRAYSIZE(szName);
        DWORD cchDomain = ARRAYSIZE(szDomain);
        SID_NAME_USE use;
        if (LookupAccountSidW(nullptr, pSid, szName, &cchName, szDomain, &cchDomain, &use))
        {
            StringCchPrintfW(psz, cch, L"%s\\%s", szDomain, szName);
        }
    }
}
