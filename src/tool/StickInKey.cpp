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
#include <stdlib.h>
#include <wchar.h>
#include <strsafe.h>

#include "../shared/AutoSignIn.h"
#include "../shared/EventLog.h"
#include "../shared/Lang.h"
#include "../shared/UsbKey.h"
#include "../shared/Version.h"
#include "Ui.h"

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
        ui::Print(Tx(L"\nPress ENTER to exit...", L"\nÇıkmak için ENTER'a basın..."));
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
        ui::Restore();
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
        ui::Print(L"\n");
        return hr;
    }

    bool AskYesNo(PCWSTR pszQuestion, bool fDefaultYes = false);

    // Volume label and size, to tell sticks apart; empty if they cannot be read.
    void DescribeVolume(PCWSTR pszRoot, _Out_writes_(cch) PWSTR psz, size_t cch)
    {
        WCHAR szLabel[MAX_PATH + 1] = {};
        if (!GetVolumeInformationW(pszRoot, szLabel, ARRAYSIZE(szLabel), nullptr, nullptr, nullptr, nullptr, 0))
        {
            szLabel[0] = L'\0';
        }
        WCHAR szSize[32] = {};
        ULARGE_INTEGER cbTotal = {};
        if (GetDiskFreeSpaceExW(pszRoot, nullptr, &cbTotal, nullptr))
        {
            ULONGLONG cMb = cbTotal.QuadPart / (1024 * 1024);
            StringCchPrintfW(szSize, ARRAYSIZE(szSize), cMb >= 1024 ? L"%llu GB  " : L"%llu MB  ",
                             cMb >= 1024 ? (cMb + 512) / 1024 : cMb);
        }
        StringCchPrintfW(psz, cch, L"%s%s%s", szLabel, szLabel[0] ? L"  " : L"", szSize);
    }

    // Lists the USB drives and lets the user pick one. A removable drive that
    // is not on USB (a built-in card reader, for example) gets a warning and
    // needs a yes.
    bool SelectUsbDrive(_Out_ usbkey::UsbDrive* pDrive)
    {
        usbkey::UsbDrive drives[26];
        DWORD cDrives = usbkey::EnumerateUsbDrives(drives, ARRAYSIZE(drives));
        if (cDrives == 0)
        {
            ui::Print(Tx(L"ERROR: No USB stick found. Plug in the USB stick and try again.\n",
                       L"HATA: USB bellek bulunamadı. USB belleği takıp tekrar deneyin.\n"));
            return false;
        }

        for (DWORD i = 0; i < cDrives; i++)
        {
            WCHAR szVolume[MAX_PATH + 40];
            DescribeVolume(drives[i].szRoot, szVolume, ARRAYSIZE(szVolume));
            ui::PrintIn(ui::kAccent, L" [%lu] ", i + 1);
            ui::Print(L"%s  %s", drives[i].szRoot, szVolume);
            ui::PrintIn(ui::kDim, Tx(L"serial: %s", L"seri no: %s"),
                        drives[i].szSerial[0] ? drives[i].szSerial : Tx(L"(none)", L"(yok)"));
            if (drives[i].fNotUsb)
            {
                ui::PrintIn(ui::kYellow, L"%s", Tx(L"  (not USB)", L"  (USB değil)"));
            }
            ui::Print(L"\n");
        }

        for (;;)
        {
            ui::Print(Tx(L"Number of the stick (leave empty to cancel): ", L"Belleğin numarası (iptal için boş bırakın): "));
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
                    ui::Print(Tx(L"ERROR: This stick has no serial number, and the key needs one.\n"
                               L"Use another USB stick.\n",
                               L"HATA: Bu belleğin seri numarası yok, anahtar için gerekli.\n"
                               L"Başka bir USB bellek kullanın.\n"));
                    return false;
                }
                if (pDrive->fNotUsb)
                {
                    // A built-in card reader may report its own serial for
                    // every card, so the key file would work from any card
                    // copied in that reader: the stick no longer proves much.
                    ui::Print(Tx(L"\nWARNING: %s is not a USB device (for example a built-in SD card reader).\n"
                               L"Such a reader may report the same serial number for every card, so a copy of the\n"
                               L"key file on another card could also unlock this PC. Use a USB stick if you can.\n",
                               L"\nUYARI: %s bir USB aygıtı değil (ör. dahili SD kart okuyucu).\n"
                               L"Böyle bir okuyucu her kart için aynı seri numarasını bildirebilir; anahtar dosyasının\n"
                               L"başka bir karttaki kopyası da bu bilgisayarı açabilir. Mümkünse USB bellek kullanın.\n"),
                            pDrive->szRoot);
                    if (!AskYesNo(Tx(L"Put the key on it anyway?", L"Anahtar yine de buna yazılsın mı?")))
                    {
                        return false;
                    }
                }
                return true;
            }
            ui::Print(Tx(L"There is no stick with that number.\n", L"Bu numarada bir bellek yok.\n"));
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

        ui::Print(Tx(L"Windows user name [%s]: ", L"Windows kullanıcı adı [%s]: "), szDefault);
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
            ui::Print(Tx(L"ERROR: There is no user '%s' on this PC (error %lu). Check the spelling.\n",
                       L"HATA: Bu bilgisayarda '%s' adında bir kullanıcı yok (hata %lu). Yazımı kontrol edin.\n"), pszUser, GetLastError());
            return false;
        }
        if (use != SidTypeUser)
        {
            ui::Print(Tx(L"ERROR: '%s' is not a person's account. Enter the name you sign in with.\n",
                       L"HATA: '%s' bir kişinin hesabı değil. Oturum açtığınız adı yazın.\n"), pszUser);
            return false;
        }

        PWSTR pszSidString = nullptr;
        if (!ConvertSidToStringSidW(sidBuf, &pszSidString))
        {
            ui::Print(Tx(L"ERROR: Could not read this account (error %lu).\n", L"HATA: Bu hesap okunamadı (hata %lu).\n"), GetLastError());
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
            ui::Print(Tx(L"ERROR: Could not read this account (error %lu).\n", L"HATA: Bu hesap okunamadı (hata %lu).\n"), GetLastError());
            return false;
        }
        ui::Print(Tx(L"User: %s\\%s\n", L"Kullanıcı: %s\\%s\n"), pszDomain, pszUser);
        return true;
    }

    // ENTER alone gives the default. Yes is the default only where going on
    // changes nothing yet or is easy to undo.
    bool AskYesNo(PCWSTR pszQuestion, bool fDefaultYes)
    {
        ui::Print(fDefaultYes ? Tx(L"%s [Y/n]: ", L"%s [E/h]: ") : Tx(L"%s [y/N]: ", L"%s [e/H]: "), pszQuestion);
        WCHAR sz[8];
        if (!ReadLine(sz, ARRAYSIZE(sz)))
        {
            return false;
        }
        if (sz[0] == L'\0')
        {
            return fDefaultYes;
        }
        // "e" (evet) and "y" both mean yes, whatever the language.
        return sz[0] == L'y' || sz[0] == L'Y' || sz[0] == L'e' || sz[0] == L'E';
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
            ui::Print(Tx(L"ERROR: '%s' is a work or school account.\n"
                       L"The USB key works only with this PC's own accounts and with Microsoft accounts.\n",
                       L"HATA: '%s' bir iş veya okul hesabı.\n"
                       L"USB anahtar yalnızca bu bilgisayarın kendi hesaplarıyla ve Microsoft hesaplarıyla çalışır.\n"), pszUser);
            return false;
        case usbkey::AccountKind::NotUser:
            ui::Print(Tx(L"ERROR: '%s' is not a person's account. Enter the name you sign in with.\n",
                       L"HATA: '%s' bir kişinin hesabı değil. Oturum açtığınız adı yazın.\n"), pszUser);
            return false;
        default:
            ui::Print(Tx(L"ERROR: Could not confirm that '%s' is an account of this PC, so no key was made.\n",
                       L"HATA: '%s' hesabının bu bilgisayarın hesabı olduğu doğrulanamadı, anahtar oluşturulmadı.\n"), pszUser);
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

    // pszShownUser: the Windows user name, also for a Microsoft account, whose
    // pszUser is an e-mail address.
    bool GetVerifiedPassword(PCWSTR pszShownUser, bool fMicrosoftAccount, PCWSTR pszUser, PCWSTR pszDomain,
                             _Out_writes_(cch) PWSTR pszPassword, DWORD cch)
    {
        WCHAR szConfirm[kPasswordBufferChars];
        bool fOk = false;

        for (int attempt = 0; attempt < kMaxPasswordTries && !fOk; attempt++)
        {
            ui::Print(fMicrosoftAccount
                        ? Tx(L"Microsoft account password of '%s' (not shown): ", L"'%s' için Microsoft hesabı parolası (gösterilmez): ")
                        : Tx(L"Password of '%s' (not shown): ", L"'%s' parolası (gösterilmez): "),
                    pszShownUser);
            if (FAILED(ReadPassword(pszPassword, cch)))
            {
                ui::Print(Tx(L"ERROR: Could not read the password. It can be at most %lu characters.\n",
                           L"HATA: Parola okunamadı. En fazla %lu karakter olabilir.\n"), usbkey::kMaxPasswordChars);
                continue;
            }
            ui::Print(Tx(L"Type the password again: ", L"Parolayı tekrar yazın: "));
            if (FAILED(ReadPassword(szConfirm, ARRAYSIZE(szConfirm))))
            {
                ui::Print(Tx(L"ERROR: Could not read the password.\n", L"HATA: Parola okunamadı.\n"));
                continue;
            }
            if (wcscmp(pszPassword, szConfirm) != 0)
            {
                ui::Print(Tx(L"ERROR: The two passwords are different. Try again.\n", L"HATA: İki parola aynı değil. Tekrar deneyin.\n"));
                continue;
            }
            if (pszPassword[0] == L'\0')
            {
                ui::Print(Tx(L"ERROR: The password is empty. Accounts without a password cannot use the USB key.\n",
                           L"HATA: Parola boş. Parolasız hesaplar USB anahtarı kullanamaz.\n"));
                continue;
            }

            HRESULT hr = VerifyPassword(pszUser, pszDomain, pszPassword);
            if (hr == S_OK)
            {
                ui::Print(Tx(L"Windows accepted the password.\n", L"Windows parolayı kabul etti.\n"));
                fOk = true;
            }
            else if (hr == S_FALSE)
            {
                // Each wrong try counts toward the lockout threshold, so keep it short.
                ui::Print(Tx(L"ERROR: This is not the account's password.\n",
                           L"HATA: Bu, hesabın parolası değil.\n"));
            }
            else
            {
                ui::Print(Tx(L"WARNING: Windows could not check the password (error 0x%08lX).\n"
                           L"If it is wrong, the key will not work and is turned off after one try.\n",
                           L"UYARI: Windows parolayı kontrol edemedi (hata 0x%08lX).\n"
                           L"Parola yanlışsa anahtar çalışmaz ve bir denemeden sonra kapatılır.\n"), static_cast<unsigned long>(hr));
                fOk = AskYesNo(Tx(L"Save it without the check?", L"Kontrol edilmeden kaydedilsin mi?"));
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
        ui::Step(1, 3, Tx(L"USB stick", L"USB bellek"));
        usbkey::UsbDrive drive;
        if (!SelectUsbDrive(&drive))
        {
            return 1;
        }

        WCHAR szUser[256];
        WCHAR szDomain[256];
        WCHAR szSid[usbkey::kMaxSidChars];
        ui::Step(2, 3, Tx(L"Windows account", L"Windows hesabı"));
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
                ui::Print(Tx(L"ERROR: Could not find the Microsoft account that '%s' signs in with.\n",
                           L"HATA: '%s' hesabının oturum açtığı Microsoft hesabı bulunamadı.\n"), szUser);
                return 1;
            }
            StringCchCopyW(szLogonDomain, ARRAYSIZE(szLogonDomain), L"MicrosoftAccount");
            ui::Print(L"\n");
            ui::MicrosoftMark();
            ui::PrintIn(ui::kBold, L"%s", Tx(L" Microsoft account", L" Microsoft hesabı"));
            ui::Print(L"  %s\n\n", szLogonUser);
            ui::Print(L"%s", Tx(L" - Type this account's password in the next step, not your PIN.\n"
                                L"   Accounts without a password cannot use the USB key.\n"
                                L" - This PC keeps the password, locked so that only this USB stick opens it.\n"
                                L" - If you change the password, make the key again.\n\n",
                                L" - Sonraki adımda PIN'inizi değil, bu hesabın parolasını yazın.\n"
                                L"   Parolası olmayan hesaplar USB anahtarı kullanamaz.\n"
                                L" - Bu bilgisayar parolayı saklar; parolayı yalnızca bu USB bellek açabilir.\n"
                                L" - Parolayı değiştirirseniz anahtarı yeniden oluşturun.\n\n"));
            ui::Print(L"%s", Tx(L"WARNING: Someone who gets both this PC (with administrator rights) and the stick\n"
                                L"could get the password out. It works on the web too, not only on this PC.\n\n",
                                L"UYARI: Hem bu bilgisayarı (yönetici yetkisiyle) hem belleği ele geçiren biri\n"
                                L"parolayı çıkarabilir. Bu parola yalnızca bu bilgisayarda değil, internette de geçerli.\n\n"));
            if (!AskYesNo(Tx(L"Continue?", L"Devam edilsin mi?"), true))
            {
                ui::Print(Tx(L"No key was made. Nothing was changed.\n", L"Anahtar oluşturulmadı. Hiçbir şey değişmedi.\n"));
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
            ui::Print(Tx(L"\nWARNING: This stick holds the key of another user: %s.\n"
                       L"If you replace it, that user can no longer sign in with this stick.\n",
                       L"\nUYARI: Bu bellekte başka bir kullanıcının anahtarı var: %s.\n"
                       L"Yerine yazarsanız o kullanıcı bu bellekle artık oturum açamaz.\n"), szOtherName);
            if (!AskYesNo(Tx(L"Replace it?", L"Yerine yazılsın mı?")))
            {
                return 1;
            }
            if (usbkey::IsEnrolled(szOtherSid) && AskYesNo(Tx(L"Also turn off that user's USB key sign-in on this PC?",
                                                        L"O kullanıcının bu bilgisayarda USB anahtarla girişi de kapatılsın mı?")))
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

        ui::Step(3, 3, Tx(L"Password", L"Parola"));
        WCHAR szPassword[kPasswordBufferChars];
        if (!GetVerifiedPassword(szUser, kind == usbkey::AccountKind::MicrosoftAccount, szLogonUser, szLogonDomain, szPassword, ARRAYSIZE(szPassword)))
        {
            ui::Print(Tx(L"No key was made. Nothing was changed.\n", L"Anahtar oluşturulmadı. Hiçbir şey değişmedi.\n"));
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
                ui::Print(Tx(L"ERROR: The USB stick in %s was removed or swapped. Plug it in and run the tool again.\n",
                           L"HATA: %s sürücüsündeki USB bellek çıkarıldı ya da değişti. Takın ve aracı tekrar çalıştırın.\n"),
                        drive.szRoot);
            }
        }
        InterlockedExchange(&g_fWriting, 1);
        if (SUCCEEDED(hr))
        {
            hr = usbkey::WriteKeyFileTemp(drive.szRoot, key);
            if (FAILED(hr))
            {
                ui::Print(Tx(L"ERROR: Could not write to the stick in %s (error 0x%08lX). Is it full or write-protected?\n",
                           L"HATA: %s sürücüsündeki belleğe yazılamadı (hata 0x%08lX). Dolu ya da yazmaya kapalı olabilir.\n"),
                        drive.szRoot, static_cast<unsigned long>(hr));
            }
        }
        if (SUCCEEDED(hr))
        {
            hr = usbkey::StoreRecord(key, drive.szSerial, szPassword);
            if (FAILED(hr))
            {
                usbkey::DiscardKeyFileTemp(drive.szRoot);
                ui::Print(Tx(L"ERROR: Could not save the key on this PC (error 0x%08lX). No key was made.\n",
                           L"HATA: Anahtar bu bilgisayara kaydedilemedi (hata 0x%08lX). Anahtar oluşturulmadı.\n"), static_cast<unsigned long>(hr));
            }
        }
        if (SUCCEEDED(hr))
        {
            hr = usbkey::CommitKeyFile(drive.szRoot);
            if (FAILED(hr))
            {
                ui::Print(Tx(L"ERROR: The key was saved on this PC but not on the stick (error 0x%08lX).\n"
                           L"The old key on this stick no longer works. Run the tool again.\n",
                           L"HATA: Anahtar bu bilgisayara kaydedildi ama belleğe yazılamadı (hata 0x%08lX).\n"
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
            ui::Print(Tx(L"ERROR: The key was made, but the final check failed (error 0x%08lX).\n"
                       L"It may not work. Run the tool again and keep your password at hand.\n",
                       L"HATA: Anahtar oluşturuldu ama son kontrol başarısız (hata 0x%08lX).\n"
                       L"Çalışmayabilir. Aracı tekrar çalıştırın, parolanızı yanınızda tutun.\n"), static_cast<unsigned long>(hr));
            return 1;
        }

        ui::Print(Tx(L"\nDONE. The stick in %s now signs '%s' in on this PC.\n"
                   L"Older keys of this user no longer work. Your password still works as before.\n",
                   L"\nTAMAM. %s sürücüsündeki bellek artık bu bilgisayarda '%s' oturumunu açar.\n"
                   L"Bu kullanıcının eski anahtarları artık çalışmaz. Parolanız eskisi gibi çalışır.\n"), drive.szRoot, szUser);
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
            ui::Print(Tx(L"ERROR: Could not read the computer name (error %lu).\n", L"HATA: Bilgisayar adı okunamadı (hata %lu).\n"), GetLastError());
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
                            ui::Print(Tx(L"Turned off the USB key sign-in of '%s'.\n", L"'%s' için USB anahtarla giriş kapatıldı.\n"),
                                    pUsers[i].usri0_name);
                        }
                        else
                        {
                            rc = 1;
                            ui::Print(Tx(L"ERROR: Could not turn off the USB key sign-in of '%s' (error 0x%08lX).\n",
                                       L"HATA: '%s' için USB anahtarla giriş kapatılamadı (hata 0x%08lX).\n"),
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
            ui::Print(Tx(L"ERROR: Could not list the users of this PC (error %lu).\n", L"HATA: Bu bilgisayarın kullanıcıları listelenemedi (hata %lu).\n"), st);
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
                    WCHAR szFailed[512];
                    NameOfSid(noted[i].szSid, szFailed, ARRAYSIZE(szFailed));
                    ui::Print(Tx(L"ERROR: Could not remove the saved password of %s (error 0x%08lX).\n",
                               L"HATA: %s için saklanan parola silinemedi (hata 0x%08lX).\n"),
                            szFailed, static_cast<unsigned long>(hr));
                }
                else if (fHadRecord)
                {
                    cRemoved++;
                    WCHAR szName[512];
                    NameOfSid(noted[i].szSid, szName, ARRAYSIZE(szName));
                    LogKeyChange(MSG_KEY_REMOVED, szName);
                    ui::Print(Tx(L"Removed the saved password of %s.\n", L"%s için saklanan parola silindi.\n"), szName);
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
            ui::Print(Tx(L"WARNING: Some saved passwords are still on this PC. Run \"StickInKey.exe --remove-all\" again.\n",
                       L"UYARI: Saklanan bazı parolalar hâlâ bu bilgisayarda. \"StickInKey.exe --remove-all\" komutunu tekrar çalıştırın.\n"));
        }

        ui::Print(Tx(L"USB key sign-in turned off for %lu user(s).\n", L"%lu kullanıcı için USB anahtarla giriş kapatıldı.\n"), cRemoved);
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
        if (!AskYesNo(Tx(L"Turn off USB key sign-in for this user?", L"Bu kullanıcının USB anahtarla girişi kapatılsın mı?")))
        {
            return 1;
        }
        bool fHadRecord = usbkey::IsEnrolled(szSid);
        HRESULT hr = usbkey::DeleteRecord(szSid);
        if (FAILED(hr))
        {
            ui::Print(Tx(L"ERROR: Could not turn it off (error 0x%08lX). The USB key may still work.\n",
                       L"HATA: Kapatılamadı (hata 0x%08lX). USB anahtar hâlâ çalışıyor olabilir.\n"), static_cast<unsigned long>(hr));
            return 1;
        }
        if (!fHadRecord)
        {
            // Nothing was removed, so nothing goes into the event log.
            ui::Print(Tx(L"'%s' had no USB key sign-in. Nothing was changed.\n", L"'%s' için USB anahtarla giriş zaten yoktu. Hiçbir şey değişmedi.\n"), szUser);
            return 0;
        }
        WCHAR szTarget[512];
        StringCchPrintfW(szTarget, ARRAYSIZE(szTarget), L"%s\\%s", szDomain, szUser);
        LogKeyChange(MSG_KEY_REMOVED, szTarget);
        ui::Print(Tx(L"DONE. The USB key no longer signs '%s' in.\n",
                   L"TAMAM. USB anahtar artık '%s' oturumunu açmaz.\n"), szUser);
        return 0;
    }

    // Turns automatic sign-in on or off, for every user of this PC.
    int ChangeAutoSignIn()
    {
        bool fOn = autosignin::IsOn();
        ui::Print(L"%s", Tx(L"\n - On: with the USB key plugged in, Windows opens by itself when you lift the lock\n"
                            L"   screen, or as soon as you plug the key in.\n"
                            L" - Off: the USB key still signs you in without a password, but only after you press\n"
                            L"   the arrow or ENTER on the sign-in screen.\n\n",
                            L"\n - Açık: USB anahtar takılıyken kilit ekranını kaldırınca, ya da anahtarı takınca\n"
                            L"   Windows kendiliğinden açılır.\n"
                            L" - Kapalı: USB anahtar yine parolasız açar, ama giriş ekranında oka ya da ENTER'a\n"
                            L"   basmanız gerekir.\n\n"));
        if (!AskYesNo(fOn ? Tx(L"It is on now. Turn it off?", L"Şu an açık. Kapatılsın mı?")
                          : Tx(L"It is off now. Turn it on?", L"Şu an kapalı. Açılsın mı?"), true))
        {
            ui::Print(Tx(L"Nothing was changed.\n", L"Hiçbir şey değişmedi.\n"));
            return 1;
        }
        HRESULT hr = autosignin::Set(!fOn);
        if (FAILED(hr))
        {
            ui::Print(Tx(L"ERROR: Could not save the setting (error 0x%08lX).\n", L"HATA: Ayar kaydedilemedi (hata 0x%08lX).\n"),
                      static_cast<unsigned long>(hr));
            return 1;
        }
        ui::Print(fOn ? Tx(L"DONE. Automatic sign-in is off.\n", L"TAMAM. Otomatik giriş kapalı.\n")
                      : Tx(L"DONE. Automatic sign-in is on.\n", L"TAMAM. Otomatik giriş açık.\n"));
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
        ui::Print(L"\n");
        ui::Option(1, Tx(L"Same as Windows", L"Windows ile aynı"));
        ui::Option(2, L"English");
        ui::Option(3, L"Türkçe");
        ui::Print(Tx(L"Language (empty to cancel): ", L"Dil (iptal için boş bırakın): "));
        WCHAR sz[8];
        if (!ReadLine(sz, ARRAYSIZE(sz)) || sz[0] < L'1' || sz[0] > L'3')
        {
            return 1;
        }
        static const lang::Setting kSettings[] = { lang::Setting::Auto, lang::Setting::English, lang::Setting::Turkish };
        HRESULT hr = lang::SetSetting(kSettings[sz[0] - L'1']);
        if (FAILED(hr))
        {
            ui::Print(Tx(L"ERROR: Could not save the language (error 0x%08lX).\n", L"HATA: Dil kaydedilemedi (hata 0x%08lX).\n"),
                    static_cast<unsigned long>(hr));
            return 1;
        }
        ui::Print(Tx(L"DONE. The sign-in screen uses this language from the next time the PC is locked.\n",
                   L"TAMAM. Giriş ekranı bilgisayar bir sonraki kilitlenişten itibaren bu dili kullanır.\n"));
        return 0;
    }
}

int wmain(int argc, wchar_t** argv)
{
    SetUpConsole();
    ui::Init();
    (void)atexit(ui::Restore);
    SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);

    // Non-interactive modes for the setup scripts.
    if (argc == 2 && _wcsicmp(argv[1], L"--remove-all") == 0)
    {
        if (!IsElevated())
        {
            ui::Print(Tx(L"ERROR: Run this tool as administrator.\n", L"HATA: Bu aracı yönetici olarak çalıştırın.\n"));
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
            ui::Print(L"ERROR: Could not save the language (0x%08lX).\n", static_cast<unsigned long>(hr));
            return 1;
        }
        return 0;
    }

    if (argc == 3 && _wcsicmp(argv[1], L"--auto-sign-in") == 0 &&
        (_wcsicmp(argv[2], L"on") == 0 || _wcsicmp(argv[2], L"off") == 0))
    {
        HRESULT hr = IsElevated() ? autosignin::Set(_wcsicmp(argv[2], L"on") == 0) : E_ACCESSDENIED;
        if (FAILED(hr))
        {
            ui::Print(L"ERROR: Could not save the setting (0x%08lX).\n", static_cast<unsigned long>(hr));
            return 1;
        }
        return 0;
    }

    bool fSplash = ui::Splash();
    if (fSplash)
    {
        ui::Print(L"\n");
    }
    else
    {
        ui::PrintIn(ui::kBold, L"\n StickIn ");
    }
    ui::Print(L" %s", Tx(L"USB key tool", L"USB anahtar aracı"));
    ui::PrintIn(ui::kDim, L"  %hs\n", STICKIN_VERSION_STRING);
    if (!fSplash)
    {
        ui::PrintIn(ui::kAccent, L" \u2500\u2500\u2500\u2500\u2500\u2500\u2500\n");
    }
    ui::Print(L"\n");

    if (!IsElevated())
    {
        ui::Print(Tx(L"ERROR: Run this tool as administrator.\n", L"HATA: Bu aracı yönetici olarak çalıştırın.\n"));
        WaitForEnter();
        return 1;
    }

    ui::Option(1, Tx(L"Make a USB key (or replace one)", L"USB anahtar oluştur (ya da yenile)"));
    ui::Option(2, Tx(L"Turn off USB key sign-in for a user", L"Bir kullanıcının USB anahtarla girişini kapat"));
    ui::Option(3, autosignin::IsOn() ? Tx(L"Automatic sign-in: on", L"Otomatik giriş: açık")
                                     : Tx(L"Automatic sign-in: off", L"Otomatik giriş: kapalı"));
    ui::Option(4, L"Language / Dil");
    ui::Print(Tx(L"\nChoice: ", L"\nSeçim: "));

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
            rc = ChangeAutoSignIn();
        }
        else if (szChoice[0] == L'4')
        {
            rc = ChangeLanguage();
        }
    }

    WaitForEnter();
    return rc;
}
