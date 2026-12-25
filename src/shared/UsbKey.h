// UsbKey: USB key format, binding and storage shared by the credential
// provider DLL and the provisioning tool.
//
// Design
// ------
// The USB stick never holds the password. It holds a key file with a random
// 32-byte token and the SID of the user it was made for.
//
// The password is stored on the machine as LSA private data
// ("L$StickIn_<SID>"), readable only by SYSTEM and administrators.
// It is encrypted with AES-256-GCM under
//     K = HMAC-SHA256(token, "StickIn v2" || usbSerial || SID)
// so the stored record is useless without the stick, and a copy of the key
// file on another stick (different hardware serial) does not decrypt.
//
// A record that produced a wrong-password logon is "blocked" (its record id
// is written under HKLM\SOFTWARE\StickIn\Blocked) and never submitted
// again, so a stale key cannot lock the account out. Provisioning a new key
// replaces the record and clears the block.

#pragma once

#include <windows.h>

namespace usbkey
{
    constexpr wchar_t kKeyFileName[] = L"winlogin.key";
    constexpr DWORD kTokenBytes = 32;
    constexpr DWORD kRecordIdBytes = 16;
    constexpr DWORD kMaxSidChars = 187;        // SECURITY_MAX_SID_STRING_CHARACTERS (with terminator)
    constexpr DWORD kMaxSerialChars = 128;
    constexpr DWORD kMaxPasswordChars = 256;

    // HRESULTs specific to the USB key.
    constexpr HRESULT E_USBKEY_NO_DEVICE      = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0201); // no stick with a key file
    constexpr HRESULT E_USBKEY_BAD_FILE       = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0202); // key file corrupt / wrong version
    constexpr HRESULT E_USBKEY_OTHER_USER     = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0203); // key made for another user
    constexpr HRESULT E_USBKEY_NO_SERIAL      = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0204); // stick reports no hardware serial
    constexpr HRESULT E_USBKEY_NOT_ENROLLED   = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0205); // no record for this user on this PC
    constexpr HRESULT E_USBKEY_MISMATCH       = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0206); // record does not open: other stick / copy / replaced key
    constexpr HRESULT E_USBKEY_BLOCKED        = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0207); // record failed a logon before
    constexpr HRESULT E_USBKEY_UNSUPPORTED_ACCOUNT = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0208); // not a plain local account
    constexpr HRESULT E_USBKEY_NOT_RESPONDING = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0209); // a drive did not answer in time, no other key fits

    // Only plain local accounts are supported. Accounts linked to a Microsoft
    // account, domain and Entra ID (Azure AD) accounts are refused, because
    // logging them on with a stored password is not tested.
    enum class AccountKind
    {
        Local,              // local account of this PC, not linked to a Microsoft account
        MicrosoftAccount,   // local account linked to a Microsoft account
        Organization,       // domain or Entra ID (work / school) account
        NotUser,            // group, well-known or other non-user SID
        Unknown,            // SID could not be resolved
    };

    AccountKind GetAccountKind(_In_ PCWSTR pszSid);

    struct KeyFile
    {
        WCHAR szSid[kMaxSidChars];
        BYTE  token[kTokenBytes];
    };

    struct UsbDrive
    {
        WCHAR szRoot[MAX_PATH];             // L"E:\\" (tests use a folder path)
        WCHAR szSerial[kMaxSerialChars];    // empty if the device reports none
        bool  fNotUsb = false;              // removable, but not on the USB bus (see DriveKind.h)
    };

    // Lists removable drives and USB-attached fixed drives, at most cMax.
    // fNotUsb marks removable drives that are not on the USB bus.
    DWORD EnumerateUsbDrives(_Out_writes_(cMax) UsbDrive* pDrives, DWORD cMax);

    // Reads the storage device's hardware serial number for a drive root.
    HRESULT GetDriveSerial(_In_ PCWSTR pszRoot, _Out_writes_(cchSerial) PWSTR pszSerial, DWORD cchSerial);

    // How long the sign-in screen waits for the drives. LogonUI's own thread
    // waits this long, so the whole screen stands still meanwhile.
    constexpr DWORD kSignInTimeoutMs = 2000;

    // Finds the USB drives holding a key file, without reading the key.
    // Waits at most kSignInTimeoutMs, or until hCancel is set (StickScan.h).
    struct StickScan;
    void FindKeyDrives(_In_opt_ HANDLE hCancel, _Inout_ StickScan* pScan);

    HRESULT ReadKeyFile(_In_ PCWSTR pszRoot, _Out_ KeyFile* pKey);

    // Writes the key file to a temporary name and flushes it. Call
    // CommitKeyFile after the LSA record is stored.
    HRESULT WriteKeyFileTemp(_In_ PCWSTR pszRoot, _In_ const KeyFile& key);
    HRESULT CommitKeyFile(_In_ PCWSTR pszRoot);
    void    DiscardKeyFileTemp(_In_ PCWSTR pszRoot);

    HRESULT NewKey(_In_ PCWSTR pszSid, _Out_ KeyFile* pKey);

    // Encrypts pszPassword into an LSA record and stores it (needs admin).
    HRESULT StoreRecord(_In_ const KeyFile& key, _In_ PCWSTR pszSerial, _In_ PCWSTR pszPassword);
    HRESULT DeleteRecord(_In_ PCWSTR pszSid);
    bool    IsEnrolled(_In_ PCWSTR pszSid);

    // SIDs that StoreRecord noted in HKLM\SOFTWARE\StickIn\Enrolled (and
    // DeleteRecord has not removed), including accounts deleted since.
    // Used by the uninstaller. Returns the count, at most cMax.
    struct EnrolledSid
    {
        WCHAR szSid[kMaxSidChars];
    };
    DWORD ListEnrolledSids(_Out_writes_(cMax) EnrolledSid* pSids, DWORD cMax);

    // Finds the stick whose key file belongs to pszSid (several sticks may be
    // plugged in) and opens the record.
    // On success *ppszPassword is CoTaskMemAlloc'd; wipe it with
    // FreePassword. pRecordId (optional) receives the record id, for Block.
    // Waits at most kSignInTimeoutMs for the drives.
    HRESULT UnlockPassword(_In_ PCWSTR pszSid,
                           _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                           _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId);

    // UnlockPassword over a given list of drives (roots and serials) instead
    // of the plugged-in sticks. Used by UnlockPassword and by the tests.
    HRESULT UnlockPasswordFrom(_In_ PCWSTR pszSid,
                               _In_reads_(cDrives) const UsbDrive* pDrives, DWORD cDrives,
                               _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                               _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId);

    // Same checks as UnlockPassword without keeping the password. For the key
    // tool: gives a slow stick more time.
    HRESULT CheckKey(_In_ PCWSTR pszSid);

    // Same checks as UnlockPasswordFrom without keeping the password: S_OK
    // if one of the given sticks holds this user's own key.
    HRESULT CheckKeyFrom(_In_ PCWSTR pszSid, _In_reads_(cDrives) const UsbDrive* pDrives, DWORD cDrives);

    // CheckKey limited to the sticks on the given drive letters (bit n =
    // 'A'+n): S_OK only if one of them opens pszSid's own record.
    HRESULT CheckKeyOnDrives(_In_ PCWSTR pszSid, DWORD dwDriveMask);

    void FreePassword(_In_opt_ PWSTR pszPassword);

    // Marks a record as failed so it is never submitted again.
    HRESULT BlockRecord(_In_ PCWSTR pszSid, _In_reads_bytes_(kRecordIdBytes) const BYTE* pRecordId);
    HRESULT ClearBlock(_In_ PCWSTR pszSid);
}
