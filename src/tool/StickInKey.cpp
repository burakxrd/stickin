// StickInKey: creates and removes StickIn USB keys.
//
// Enrolls a user for the StickIn sign-in option: writes a random token
// to the chosen USB stick and stores the user's password, encrypted with a
// key bound to that token, the stick's hardware serial and the user's SID,
// as LSA private data on this machine. See src/shared/UsbKey.h.
//
// Must run elevated (the manifest asks for it): writing LSA private data
// needs administrator rights.

#include <windows.h>
#include <lm.h>
#include <shellapi.h>
#include <sddl.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <wchar.h>
#include <strsafe.h>

#include "../shared/EventLog.h"
#include "../shared/Lang.h"
#include "../shared/UsbKey.h"
#include "../shared/Version.h"

namespace
{
    using lang::Tx;

    constexpr int kMaxPasswordTries = 3;

    // Event log entry for a key created or removed for pszTarget (DOMAIN\name),
    // naming the administrator who ran the tool.
    void LogKeyChange(DWORD dwEventId, _In_ PCWSTR pszTarget)
    {
        WCHAR szActor[512];
        eventlog::CurrentUserName(szActor, ARRAYSIZE(szActor));
        eventlog::Report(dwEventId, nullptr, pszTarget, szActor);
    }

    // DOMAIN\name of a SID, or the SID itself if it cannot be resolved.
    void NameOfSid(_In_ PCWSTR pszSid, _Out_writes_(cch) PWSTR psz, DWORD cch)
    {
        StringCchCopyW(psz, cch, pszSid);
        PSID pSid = nullptr;
        if (ConvertStringSidToSidW(pszSid, &pSid))
        {
            WCHAR szName[256];
            WCHAR szDomain[256];
            DWORD cchName = ARRAYSIZE(szName);
            DWORD cchDomain = ARRAYSIZE(szDomain);
            SID_NAME_USE use;
            if (LookupAccountSidW(nullptr, pSid, szName, &cchName, szDomain, &cchDomain, &use))
            {
                StringCchPrintfW(psz, cch, L"%s\\%s", szDomain, szName);
            }
            LocalFree(pSid);
        }
    }

    // Unicode console output, so Turkish text shows correctly. UTF-8 when
    // the output goes to a pipe or a file.
    void SetUpConsole()
    {
        DWORD dwMode = 0;
        bool fConsoleOut = GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &dwMode) != FALSE;
        (void)_setmode(_fileno(stdout), fConsoleOut ? _O_U16TEXT : _O_U8TEXT);
        if (GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &dwMode))
        {
            (void)_setmode(_fileno(stdin), _O_U16TEXT);
        }
    }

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
        wprintf(Tx(L"\nPress ENTER to exit...", L"\nÇıkmak için ENTER'a basın..."));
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

    // Ctrl+C: while a password is typed the console's echo is off, so it is
    // turned back on before the tool stops. While the key is being written,
    // Ctrl+C is ignored so the stick and the record stay in step.
    HANDLE g_hEchoInput = nullptr;
    DWORD g_dwEchoMode = 0;
    volatile LONG g_fEchoOff = 0;
    volatile LONG g_fWriting = 0;

    BOOL WINAPI OnConsoleCtrl(DWORD dwCtrlType)
    {
        if (dwCtrlType != CTRL_C_EVENT && dwCtrlType != CTRL_BREAK_EVENT)
        {
            return FALSE;
        }
        if (g_fWriting)
        {
            return TRUE;
        }
        if (g_fEchoOff)
        {
            SetConsoleMode(g_hEchoInput, g_dwEchoMode);
        }
        return FALSE;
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
        g_hEchoInput = hIn;
        g_dwEchoMode = dwOldMode;
        InterlockedExchange(&g_fEchoOff, 1);
        if (!SetConsoleMode(hIn, (dwOldMode & ~ENABLE_ECHO_INPUT) | ENABLE_LINE_INPUT))
        {
            InterlockedExchange(&g_fEchoOff, 0);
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
        InterlockedExchange(&g_fEchoOff, 0);
        wprintf(L"\n");
        return hr;
    }

    bool AskYesNo(PCWSTR pszQuestion);

    bool SelectUsbDrive(_Out_ usbkey::UsbDrive* pDrive)
    {
        usbkey::UsbDrive drives[26];
        DWORD cDrives = usbkey::EnumerateUsbDrives(drives, ARRAYSIZE(drives));
        if (cDrives == 0)
        {
            wprintf(Tx(L"ERROR: No USB drive found. Insert the USB stick and try again.\n",
                       L"HATA: USB sürücü bulunamadı. USB belleği takıp tekrar deneyin.\n"));
            return false;
        }

        wprintf(Tx(L"\nUSB drives:\n", L"\nUSB sürücüler:\n"));
        for (DWORD i = 0; i < cDrives; i++)
        {
            wprintf(Tx(L" [%lu] %s  serial: %s%s\n", L" [%lu] %s  seri no: %s%s\n"), i + 1, drives[i].szRoot,
                    drives[i].szSerial[0] ? drives[i].szSerial : Tx(L"(none)", L"(yok)"),
                    drives[i].fUsbBus ? L"" : Tx(L"  (not USB, e.g. a card reader)", L"  (USB değil, ör. kart okuyucu)"));
        }

        for (;;)
        {
            wprintf(Tx(L"Drive number (empty to cancel): ", L"Sürücü numarası (iptal için boş bırakın): "));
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
                    wprintf(Tx(L"ERROR: This stick reports no hardware serial number, so the key\n"
                               L"cannot be bound to it. Use another USB stick.\n",
                               L"HATA: Bu bellek donanım seri numarası bildirmiyor, anahtar ona\n"
                               L"bağlanamaz. Başka bir USB bellek kullanın.\n"));
                    return false;
                }
                if (!pDrive->fUsbBus)
                {
                    // A built-in card reader may report its own serial for
                    // every card, so the key file would work from any card
                    // copied in that reader: the stick no longer proves much.
                    wprintf(Tx(L"\nWARNING: %s is not a USB device (for example a built-in SD card reader).\n"
                               L"Such a reader may report the same serial number for every card, so a copy of the\n"
                               L"key file on another card could also unlock this PC. Use a USB stick if you can.\n",
                               L"\nUYARI: %s bir USB aygıtı değil (ör. dahili SD kart okuyucu).\n"
                               L"Böyle bir okuyucu her kart için aynı seri numarasını bildirebilir; anahtar dosyasının\n"
                               L"başka bir karttaki kopyası da bu bilgisayarı açabilir. Mümkünse USB bellek kullanın.\n"),
                            pDrive->szRoot);
                    if (!AskYesNo(Tx(L"Use this drive anyway?", L"Yine de bu sürücü kullanılsın mı?")))
                    {
                        return false;
                    }
                }
                return true;
            }
            wprintf(Tx(L"Invalid selection.\n", L"Geçersiz seçim.\n"));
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

        wprintf(Tx(L"\nWindows user name [%s]: ", L"\nWindows kullanıcı adı [%s]: "), szDefault);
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
            wprintf(Tx(L"ERROR: User '%s' not found (error %lu).\n", L"HATA: '%s' kullanıcısı bulunamadı (hata %lu).\n"), pszUser, GetLastError());
            return false;
        }
        if (use != SidTypeUser)
        {
            wprintf(Tx(L"ERROR: '%s' is not a user account.\n", L"HATA: '%s' bir kullanıcı hesabı değil.\n"), pszUser);
            return false;
        }

        PWSTR pszSidString = nullptr;
        if (!ConvertSidToStringSidW(sidBuf, &pszSidString))
        {
            wprintf(Tx(L"ERROR: Could not convert SID (error %lu).\n", L"HATA: SID dönüştürülemedi (hata %lu).\n"), GetLastError());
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
            wprintf(Tx(L"ERROR: Could not resolve the account (error %lu).\n", L"HATA: Hesap çözümlenemedi (hata %lu).\n"), GetLastError());
            return false;
        }
        wprintf(Tx(L"User: %s\\%s  SID: %s\n", L"Kullanıcı: %s\\%s  SID: %s\n"), pszDomain, pszUser, pszSid);
        return true;
    }

    bool AskYesNo(PCWSTR pszQuestion)
    {
        wprintf(Tx(L"%s [y/N]: ", L"%s [e/H]: "), pszQuestion);
        WCHAR sz[8];
        // "e" (evet) and "y" both mean yes, whatever the language.
        return ReadLine(sz, ARRAYSIZE(sz)) && (sz[0] == L'y' || sz[0] == L'Y' || sz[0] == L'e' || sz[0] == L'E');
    }

    // Local accounts and local accounts linked to a Microsoft account are
    // supported; explains why anything else is refused.
    bool IsSupportedAccount(PCWSTR pszUser, PCWSTR pszSid, _Out_ usbkey::AccountKind* pKind)
    {
        *pKind = usbkey::GetAccountKind(pszSid);
        switch (*pKind)
        {
        case usbkey::AccountKind::Local:
        case usbkey::AccountKind::MicrosoftAccount:
            return true;
        case usbkey::AccountKind::Organization:
            wprintf(Tx(L"ERROR: '%s' is a domain or work/school (Entra ID) account.\n"
                       L"USB key login only supports local and Microsoft accounts of this PC.\n",
                       L"HATA: '%s' bir etki alanı veya iş/okul (Entra ID) hesabı.\n"
                       L"USB anahtarla giriş sadece bu bilgisayarın yerel ve Microsoft hesaplarını destekler.\n"), pszUser);
            return false;
        case usbkey::AccountKind::NotUser:
            wprintf(Tx(L"ERROR: '%s' is not a user account.\n", L"HATA: '%s' bir kullanıcı hesabı değil.\n"), pszUser);
            return false;
        default:
            wprintf(Tx(L"ERROR: Could not confirm that '%s' is a local account of this PC.\n",
                       L"HATA: '%s' hesabının bu bilgisayarın yerel hesabı olduğu doğrulanamadı.\n"), pszUser);
            return false;
        }
    }

    // The e-mail address of the Microsoft account a local account is linked to.
    bool GetMicrosoftAccountName(PCWSTR pszUser, _Out_writes_(cchName) PWSTR pszName, size_t cchName)
    {
        USER_INFO_24* pInfo = nullptr;
        if (NetUserGetInfo(nullptr, pszUser, 24, reinterpret_cast<LPBYTE*>(&pInfo)) != NERR_Success || pInfo == nullptr)
        {
            return false;
        }
        bool fOk = pInfo->usri24_internet_identity && pInfo->usri24_internet_principal_name &&
                   SUCCEEDED(StringCchCopyW(pszName, cchName, pInfo->usri24_internet_principal_name));
        NetApiBufferFree(pInfo);
        return fOk;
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
            wprintf(Tx(L"\nPassword of '%s' (not shown): ", L"\n'%s' parolası (gösterilmez): "), pszUser);
            if (FAILED(ReadPassword(pszPassword, cch)))
            {
                wprintf(Tx(L"ERROR: Could not read the password (max %lu characters).\n",
                           L"HATA: Parola okunamadı (en fazla %lu karakter).\n"), usbkey::kMaxPasswordChars);
                continue;
            }
            wprintf(Tx(L"Confirm password: ", L"Parolayı tekrar girin: "));
            if (FAILED(ReadPassword(szConfirm, ARRAYSIZE(szConfirm))))
            {
                wprintf(Tx(L"ERROR: Could not read the password.\n", L"HATA: Parola okunamadı.\n"));
                continue;
            }
            if (wcscmp(pszPassword, szConfirm) != 0)
            {
                wprintf(Tx(L"ERROR: Passwords do not match.\n", L"HATA: Parolalar eşleşmiyor.\n"));
                continue;
            }
            if (pszPassword[0] == L'\0')
            {
                wprintf(Tx(L"ERROR: Password cannot be empty.\n", L"HATA: Parola boş olamaz.\n"));
                continue;
            }

            HRESULT hr = VerifyPassword(pszUser, pszDomain, pszPassword);
            if (hr == S_OK)
            {
                wprintf(Tx(L"Password verified with Windows.\n", L"Parola Windows ile doğrulandı.\n"));
                fOk = true;
            }
            else if (hr == S_FALSE)
            {
                // Each wrong try counts toward the lockout threshold, so keep it short.
                wprintf(Tx(L"ERROR: Windows rejected this password.\n", L"HATA: Windows bu parolayı reddetti.\n"));
            }
            else
            {
                wprintf(Tx(L"WARNING: Could not verify the password with Windows (0x%08lX).\n",
                           L"UYARI: Parola Windows ile doğrulanamadı (0x%08lX).\n"), static_cast<unsigned long>(hr));
                fOk = AskYesNo(Tx(L"Store it without verification?", L"Doğrulamadan kaydedilsin mi?"));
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
        usbkey::AccountKind kind;
        if (!IsSupportedAccount(szUser, szSid, &kind))
        {
            return 1;
        }

        // A Microsoft account signs in as MicrosoftAccount\<e-mail> with the
        // Microsoft account password (a PIN is not a password).
        WCHAR szLogonUser[256];
        WCHAR szLogonDomain[256];
        StringCchCopyW(szLogonUser, ARRAYSIZE(szLogonUser), szUser);
        StringCchCopyW(szLogonDomain, ARRAYSIZE(szLogonDomain), szDomain);
        if (kind == usbkey::AccountKind::MicrosoftAccount)
        {
            if (!GetMicrosoftAccountName(szUser, szLogonUser, ARRAYSIZE(szLogonUser)))
            {
                wprintf(Tx(L"ERROR: Could not read the Microsoft account linked to '%s'.\n",
                           L"HATA: '%s' hesabına bağlı Microsoft hesabı okunamadı.\n"), szUser);
                return 1;
            }
            StringCchCopyW(szLogonDomain, ARRAYSIZE(szLogonDomain), L"MicrosoftAccount");
            wprintf(Tx(L"\n'%s' is linked to the Microsoft account %s.\n"
                       L"The key will hold the password of that online account, encrypted on this PC so that only\n"
                       L"this USB stick can unlock it. Someone who gets both this PC (with administrator rights)\n"
                       L"and the stick could recover it, and it works on the web too, not only on this PC.\n"
                       L"Enter the Microsoft account password, not the Windows Hello PIN. Accounts without a\n"
                       L"password (passwordless) cannot use the USB key. After a password change, create the key again.\n\n",
                       L"\n'%s', %s Microsoft hesabına bağlı.\n"
                       L"Anahtar bu çevrimiçi hesabın parolasını tutacak; parola bu bilgisayarda, sadece bu USB bellekle\n"
                       L"açılacak şekilde şifrelenir. Hem bu bilgisayarı (yönetici yetkisiyle) hem belleği ele geçiren biri\n"
                       L"parolayı çıkarabilir ve bu parola sadece bu bilgisayarda değil, internette de geçerlidir.\n"
                       L"Windows Hello PIN'ini değil, Microsoft hesabının parolasını girin. Parolasız hesaplar USB\n"
                       L"anahtarı kullanamaz. Parola değişirse anahtarı yeniden oluşturun.\n\n"),
                    szUser, szLogonUser);
            if (!AskYesNo(Tx(L"Continue?", L"Devam edilsin mi?")))
            {
                return 1;
            }
        }

        // Do not silently take over a stick that holds another user's key.
        usbkey::KeyFile existing;
        if (SUCCEEDED(usbkey::ReadKeyFile(drive.szRoot, &existing)) &&
            CompareStringOrdinal(existing.szSid, -1, szSid, -1, TRUE) != CSTR_EQUAL)
        {
            WCHAR szOtherSid[usbkey::kMaxSidChars];
            StringCchCopyW(szOtherSid, ARRAYSIZE(szOtherSid), existing.szSid);
            SecureZeroMemory(&existing, sizeof(existing));
            // Show the account name (the SID alone says nothing to most people),
            // so nobody removes another user's sign-in by mistake.
            WCHAR szOtherName[512];
            NameOfSid(szOtherSid, szOtherName, ARRAYSIZE(szOtherName));
            wprintf(Tx(L"\nWARNING: This stick holds the key of another user: %s (SID %s).\n"
                       L"Overwriting it stops that user's USB login.\n",
                       L"\nUYARI: Bu bellekte başka bir kullanıcının anahtarı var: %s (SID %s).\n"
                       L"Üzerine yazılırsa o kullanıcının USB ile girişi çalışmaz.\n"), szOtherName, szOtherSid);
            if (!AskYesNo(Tx(L"Overwrite?", L"Üzerine yazılsın mı?")))
            {
                return 1;
            }
            if (usbkey::IsEnrolled(szOtherSid) && AskYesNo(Tx(L"Also remove that user's USB login record on this PC?",
                                                        L"O kullanıcının bu bilgisayardaki USB giriş kaydı da silinsin mi?")))
            {
                if (SUCCEEDED(usbkey::DeleteRecord(szOtherSid)))
                {
                    WCHAR szOther[512];
                    NameOfSid(szOtherSid, szOther, ARRAYSIZE(szOther));
                    LogKeyChange(MSG_KEY_REMOVED, szOther);
                }
            }
        }
        SecureZeroMemory(&existing, sizeof(existing));

        WCHAR szPassword[kPasswordBufferChars];
        if (!GetVerifiedPassword(szLogonUser, szLogonDomain, szPassword, ARRAYSIZE(szPassword)))
        {
            wprintf(Tx(L"Nothing was changed.\n", L"Hiçbir şey değiştirilmedi.\n"));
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
            //
            // The stick may have been swapped while the password was typed:
            // check that the same device still has this drive letter, so the
            // record is bound to the stick that gets the key file.
            WCHAR szSerialNow[usbkey::kMaxSerialChars];
            if (FAILED(usbkey::GetDriveSerial(drive.szRoot, szSerialNow, ARRAYSIZE(szSerialNow))) ||
                wcscmp(szSerialNow, drive.szSerial) != 0)
            {
                hr = HRESULT_FROM_WIN32(ERROR_DEVICE_REMOVED);
                wprintf(Tx(L"ERROR: The USB stick on %s changed. Run the tool again.\n",
                           L"HATA: %s sürücüsündeki USB bellek değişti. Aracı tekrar çalıştırın.\n"),
                        drive.szRoot);
            }
        }
        InterlockedExchange(&g_fWriting, 1);
        if (SUCCEEDED(hr))
        {
            hr = usbkey::WriteKeyFileTemp(drive.szRoot, key);
            if (FAILED(hr))
            {
                wprintf(Tx(L"ERROR: Could not write to %s (0x%08lX).\n", L"HATA: %s sürücüsüne yazılamadı (0x%08lX).\n"),
                        drive.szRoot, static_cast<unsigned long>(hr));
            }
        }
        if (SUCCEEDED(hr))
        {
            hr = usbkey::StoreRecord(key, drive.szSerial, szPassword);
            if (FAILED(hr))
            {
                usbkey::DiscardKeyFileTemp(drive.szRoot);
                wprintf(Tx(L"ERROR: Could not store the record on this PC (0x%08lX).\n",
                           L"HATA: Kayıt bu bilgisayara yazılamadı (0x%08lX).\n"), static_cast<unsigned long>(hr));
            }
        }
        if (SUCCEEDED(hr))
        {
            hr = usbkey::CommitKeyFile(drive.szRoot);
            if (FAILED(hr))
            {
                wprintf(Tx(L"ERROR: The record is stored but the key file could not be finalized (0x%08lX).\n"
                           L"The old key on this stick no longer works. Run the tool again.\n",
                           L"HATA: Kayıt yazıldı ama anahtar dosyası tamamlanamadı (0x%08lX).\n"
                           L"Bu bellekteki eski anahtar artık çalışmaz. Aracı tekrar çalıştırın.\n"),
                        static_cast<unsigned long>(hr));
            }
        }
        InterlockedExchange(&g_fWriting, 0);

        SecureZeroMemory(szPassword, sizeof(szPassword));
        SecureZeroMemory(&key, sizeof(key));

        if (FAILED(hr))
        {
            return 1;
        }

        WCHAR szTarget[512];
        StringCchPrintfW(szTarget, ARRAYSIZE(szTarget), L"%s\\%s", szDomain, szUser);
        LogKeyChange(MSG_KEY_CREATED, szTarget);

        // Read back through the same path the credential provider uses.
        hr = usbkey::CheckKey(szSid);
        if (FAILED(hr))
        {
            wprintf(Tx(L"ERROR: Self-test failed (0x%08lX). Do not rely on this key.\n",
                       L"HATA: Son kontrol başarısız (0x%08lX). Bu anahtara güvenmeyin.\n"), static_cast<unsigned long>(hr));
            return 1;
        }

        wprintf(Tx(L"\nSUCCESS. The key on %s now unlocks '%s' on this PC.\n"
                   L"Any older key for this user stops working.\n",
                   L"\nTAMAM. %s üzerindeki anahtar artık bu bilgisayarda '%s' oturumunu açar.\n"
                   L"Bu kullanıcının eski anahtarları çalışmaz.\n"), drive.szRoot, szUser);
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
            wprintf(Tx(L"ERROR: Could not read the computer name (%lu).\n", L"HATA: Bilgisayar adı okunamadı (%lu).\n"), GetLastError());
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
                            LogKeyChange(MSG_KEY_REMOVED, szQualified);
                            wprintf(Tx(L"Removed the USB key login of '%s'.\n", L"'%s' için USB anahtarla giriş kaldırıldı.\n"),
                                    pUsers[i].usri0_name);
                        }
                        else
                        {
                            rc = 1;
                            wprintf(Tx(L"ERROR: Could not remove the record of '%s' (0x%08lX).\n",
                                       L"HATA: '%s' kaydı silinemedi (0x%08lX).\n"),
                                    pUsers[i].usri0_name, static_cast<unsigned long>(hr));
                        }
                    }
                    else
                    {
                        // No record: a leftover block entry is dropped. When a
                        // record exists, DeleteRecord drops it only once the
                        // record is really gone.
                        usbkey::ClearBlock(pszSid);
                    }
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
            wprintf(Tx(L"ERROR: Could not list the users of this PC (%lu).\n", L"HATA: Bu bilgisayarın kullanıcıları listelenemedi (%lu).\n"), st);
            rc = 1;
        }

        // Records whose account was deleted after the key was made: no user
        // above points to them, but they still hold a password (for a
        // Microsoft account, one that works online too). Batches of 64; a few
        // rounds are plenty, and the cap ends the loop even if a note cannot
        // be removed.
        usbkey::EnrolledSid noted[64];
        for (int iPass = 0; iPass < 8; iPass++)
        {
            DWORD cNoted = usbkey::ListEnrolledSids(noted, ARRAYSIZE(noted));
            for (DWORD i = 0; i < cNoted; i++)
            {
                bool fHadRecord = usbkey::IsEnrolled(noted[i].szSid);
                HRESULT hr = usbkey::DeleteRecord(noted[i].szSid);   // also drops the note
                if (FAILED(hr))
                {
                    rc = 1;
                    wprintf(Tx(L"ERROR: Could not remove the record of %s (0x%08lX).\n",
                               L"HATA: %s kaydı silinemedi (0x%08lX).\n"),
                            noted[i].szSid, static_cast<unsigned long>(hr));
                }
                else if (fHadRecord)
                {
                    cRemoved++;
                    WCHAR szName[512];
                    NameOfSid(noted[i].szSid, szName, ARRAYSIZE(szName));
                    LogKeyChange(MSG_KEY_REMOVED, szName);
                    wprintf(Tx(L"Removed the USB key login record of %s.\n", L"%s için USB anahtar kaydı silindi.\n"), szName);
                }
            }
            if (cNoted < ARRAYSIZE(noted))
            {
                break;
            }
        }
        if (usbkey::ListEnrolledSids(noted, 1) > 0)
        {
            rc = 1;
            wprintf(Tx(L"WARNING: Some USB key login records are still on this PC. Run \"StickInKey.exe --remove-all\" again.\n",
                       L"UYARI: Bazı USB anahtar kayıtları hâlâ bu bilgisayarda. \"StickInKey.exe --remove-all\" komutunu tekrar çalıştırın.\n"));
        }

        wprintf(Tx(L"%lu USB key login record(s) removed.\n", L"%lu USB anahtar kaydı silindi.\n"), cRemoved);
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
        if (!AskYesNo(Tx(L"Remove the USB key login for this user?", L"Bu kullanıcının USB anahtarla girişi kaldırılsın mı?")))
        {
            return 1;
        }
        bool fHadRecord = usbkey::IsEnrolled(szSid);
        HRESULT hr = usbkey::DeleteRecord(szSid);
        if (FAILED(hr))
        {
            wprintf(Tx(L"ERROR: Could not remove the record (0x%08lX).\n", L"HATA: Kayıt silinemedi (0x%08lX).\n"), static_cast<unsigned long>(hr));
            return 1;
        }
        if (!fHadRecord)
        {
            // Nothing was removed, so nothing goes into the event log.
            wprintf(Tx(L"'%s' had no USB key login.\n", L"'%s' için USB anahtarla giriş zaten yoktu.\n"), szUser);
            return 0;
        }
        WCHAR szTarget[512];
        StringCchPrintfW(szTarget, ARRAYSIZE(szTarget), L"%s\\%s", szDomain, szUser);
        LogKeyChange(MSG_KEY_REMOVED, szTarget);
        wprintf(Tx(L"Removed. The USB key no longer works for '%s'.\n", L"Kaldırıldı. USB anahtar artık '%s' için çalışmaz.\n"), szUser);
        return 0;
    }

    bool ParseLanguage(PCWSTR psz, _Out_ lang::Setting* pSetting)
    {
        if (_wcsicmp(psz, L"auto") == 0) { *pSetting = lang::Setting::Auto;    return true; }
        if (_wcsicmp(psz, L"en") == 0)   { *pSetting = lang::Setting::English; return true; }
        if (_wcsicmp(psz, L"tr") == 0)   { *pSetting = lang::Setting::Turkish; return true; }
        return false;
    }

    int ChangeLanguage()
    {
        wprintf(L"\n [1] %s\n [2] English\n [3] Türkçe\n",
                Tx(L"Same as Windows", L"Windows ile aynı"));
        wprintf(Tx(L"Language (empty to cancel): ", L"Dil (iptal için boş bırakın): "));
        WCHAR sz[8];
        if (!ReadLine(sz, ARRAYSIZE(sz)) || sz[0] < L'1' || sz[0] > L'3')
        {
            return 1;
        }
        static const lang::Setting kSettings[] = { lang::Setting::Auto, lang::Setting::English, lang::Setting::Turkish };
        HRESULT hr = lang::SetSetting(kSettings[sz[0] - L'1']);
        if (FAILED(hr))
        {
            wprintf(Tx(L"ERROR: Could not save the language (0x%08lX).\n", L"HATA: Dil kaydedilemedi (0x%08lX).\n"),
                    static_cast<unsigned long>(hr));
            return 1;
        }
        wprintf(Tx(L"Saved. The sign-in screen uses it from the next lock.\n",
                   L"Kaydedildi. Giriş ekranı bir sonraki kilitlemeden itibaren kullanır.\n"));
        return 0;
    }
}

int wmain(int argc, wchar_t** argv)
{
    SetUpConsole();
    SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);

    // Non-interactive modes for the setup scripts.
    if (argc == 2 && _wcsicmp(argv[1], L"--remove-all") == 0)
    {
        if (!IsElevated())
        {
            wprintf(Tx(L"ERROR: Run this tool as administrator.\n", L"HATA: Bu aracı yönetici olarak çalıştırın.\n"));
            return 1;
        }
        return RemoveAll();
    }
    lang::Setting setting = lang::Setting::Auto;
    if (argc == 3 && _wcsicmp(argv[1], L"--language") == 0 && ParseLanguage(argv[2], &setting))
    {
        HRESULT hr = IsElevated() ? lang::SetSetting(setting) : E_ACCESSDENIED;
        if (FAILED(hr))
        {
            wprintf(L"ERROR: Could not save the language (0x%08lX).\n", static_cast<unsigned long>(hr));
            return 1;
        }
        return 0;
    }

    wprintf(Tx(L"StickIn key tool %hs\n", L"Takgir anahtar aracı %hs\n"), STICKIN_VERSION_STRING);
    wprintf(L"-------------------------\n");

    if (!IsElevated())
    {
        wprintf(Tx(L"ERROR: Run this tool as administrator.\n", L"HATA: Bu aracı yönetici olarak çalıştırın.\n"));
        WaitForEnter();
        return 1;
    }

    wprintf(Tx(L" [1] Create / replace a USB key\n", L" [1] USB anahtar oluştur / değiştir\n"));
    wprintf(Tx(L" [2] Remove USB key login for a user\n", L" [2] Bir kullanıcının USB anahtarla girişini kaldır\n"));
    wprintf(L" [3] Language / Dil\n");
    wprintf(Tx(L"Choice: ", L"Seçim: "));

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
        else if (szChoice[0] == L'3')
        {
            rc = ChangeLanguage();
        }
    }

    WaitForEnter();
    return rc;
}
