// See UsbKey.h for the design.

#include "UsbKey.h"
#include "DriveKind.h"
#include "StickScan.h"

#include <winioctl.h>
#include <bcrypt.h>
#include <ntsecapi.h>
#include <objbase.h>
#include <strsafe.h>
#include <stddef.h>
#include <sddl.h>
#include <lm.h>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "netapi32.lib")

namespace usbkey
{
namespace
{
    constexpr BYTE  kKeyMagic[4]    = { 'U', 'C', 'P', 'K' };
    constexpr BYTE  kRecordMagic[4] = { 'U', 'C', 'P', 'R' };
    constexpr BYTE  kVersion        = 2;
    constexpr DWORD kNonceBytes     = 12;
    constexpr DWORD kTagBytes       = 16;
    constexpr DWORD kAesKeyBytes    = 32;
    constexpr DWORD kMaxKeyFileBytes = 1024;
    constexpr wchar_t kTempSuffix[] = L".tmp";
    constexpr wchar_t kKdfLabel[]   = L"StickIn v2";
    constexpr wchar_t kSecretPrefix[] = L"L$StickIn_";
    constexpr wchar_t kBlockedKey[] = L"SOFTWARE\\StickIn\\Blocked";
    // One value per SID whose record was stored here, so the uninstaller can
    // also remove the records of accounts that were deleted since.
    constexpr wchar_t kEnrolledKey[] = L"SOFTWARE\\StickIn\\Enrolled";

    // Record layout (little endian):
    //   0  magic[4]
    //   4  version
    //   5  reserved (0), keeps the record an even number of bytes for LSA
    //   6  recordId[16]
    //  22  nonce[12]
    //  34  tag[16]
    //  50  ctLen (DWORD)
    //  54  ciphertext[ctLen]  (UTF-16 password, no terminator)
    constexpr DWORD kOffVersion  = 4;
    constexpr DWORD kOffRecordId = 6;
    constexpr DWORD kOffNonce    = kOffRecordId + kRecordIdBytes;
    constexpr DWORD kOffTag      = kOffNonce + kNonceBytes;
    constexpr DWORD kOffCtLen    = kOffTag + kTagBytes;
    constexpr DWORD kHeaderBytes = kOffCtLen + sizeof(DWORD);
    constexpr DWORD kMaxCtBytes  = kMaxPasswordChars * sizeof(WCHAR);
    constexpr DWORD kMaxRecordBytes = kHeaderBytes + kMaxCtBytes;

    // Additional authenticated data: header without the tag, then the SID.
    constexpr DWORD kAadHeaderBytes = kHeaderBytes - kTagBytes;
    constexpr DWORD kMaxAadBytes = kAadHeaderBytes + kMaxSidChars * sizeof(WCHAR);

    HRESULT HrFromNt(NTSTATUS st)
    {
        return BCRYPT_SUCCESS(st) ? S_OK : HRESULT_FROM_NT(st);
    }

    HRESULT HrFromLsa(NTSTATUS st)
    {
        return HRESULT_FROM_WIN32(LsaNtStatusToWinError(st));
    }

    HRESULT HrLastError()
    {
        DWORD dw = GetLastError();
        return dw ? HRESULT_FROM_WIN32(dw) : E_FAIL;
    }

    // Suppresses "insert a disk" dialogs while touching removable media.
    class ErrorModeScope
    {
    public:
        ErrorModeScope() { SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &_old); }
        ~ErrorModeScope() { SetThreadErrorMode(_old, nullptr); }
    private:
        DWORD _old = 0;
    };

    HRESULT BuildPath(PCWSTR pszRoot, PCWSTR pszSuffix, PWSTR pszPath, size_t cchPath)
    {
        HRESULT hr = StringCchPrintfW(pszPath, cchPath, L"%s%s%s", pszRoot, kKeyFileName, pszSuffix);
        return hr;
    }

    bool KeyFileExists(PCWSTR pszRoot)
    {
        WCHAR szPath[MAX_PATH];
        if (FAILED(BuildPath(pszRoot, L"", szPath, ARRAYSIZE(szPath))))
        {
            return false;
        }
        // A link is never a key file: opening it would follow it (see ReadKeyFile).
        DWORD attrs = GetFileAttributesW(szPath);
        return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    }

    // Queries the bus type and hardware serial of the device behind a drive letter.
    HRESULT QueryStorage(PCWSTR pszRoot, STORAGE_BUS_TYPE* pBus, PWSTR pszSerial, DWORD cchSerial)
    {
        if (cchSerial == 0)
        {
            return E_INVALIDARG;
        }
        *pBus = BusTypeUnknown;
        pszSerial[0] = L'\0';

        WCHAR szDevice[] = L"\\\\.\\?:";
        szDevice[4] = pszRoot[0];

        // Zero access: allowed for non-admins, no media access needed.
        HANDLE h = CreateFileW(szDevice, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return HrLastError();
        }

        STORAGE_PROPERTY_QUERY query = {};
        query.PropertyId = StorageDeviceProperty;
        query.QueryType = PropertyStandardQuery;

        BYTE buf[1024] = {};
        DWORD cbReturned = 0;
        // sizeof(buf) - 1 keeps a terminating zero after any returned string.
        BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                                  buf, sizeof(buf) - 1, &cbReturned, nullptr);
        HRESULT hr = ok ? S_OK : HrLastError();
        CloseHandle(h);
        if (FAILED(hr))
        {
            return hr;
        }
        if (cbReturned < offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties))
        {
            return E_FAIL;
        }

        const STORAGE_DEVICE_DESCRIPTOR* pDesc = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf);
        *pBus = pDesc->BusType;

        DWORD off = pDesc->SerialNumberOffset;
        if (off != 0 && off < cbReturned)
        {
            const char* psz = reinterpret_cast<const char*>(buf + off);
            // Trim spaces; keep printable ASCII only.
            while (*psz == ' ')
            {
                psz++;
            }
            DWORD cch = 0;
            for (; *psz && cch + 1 < cchSerial; psz++)
            {
                char c = *psz;
                if (c > ' ' && c < 0x7f)
                {
                    pszSerial[cch++] = static_cast<WCHAR>((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
                }
                else if (c == ' ')
                {
                    pszSerial[cch++] = L' ';
                }
            }
            while (cch > 0 && pszSerial[cch - 1] == L' ')
            {
                cch--;
            }
            pszSerial[cch] = L'\0';

            // A serial of only zeros is a placeholder some bridges report.
            bool allZero = true;
            for (DWORD i = 0; i < cch; i++)
            {
                if (pszSerial[i] != L'0')
                {
                    allZero = false;
                    break;
                }
            }
            if (allZero)
            {
                pszSerial[0] = L'\0';
            }
        }
        return S_OK;
    }

    // True if pszRoot is the volume Windows runs from. That volume is never a
    // key stick, even when Windows itself boots from a USB disk: a key file
    // there would never leave the PC.
    bool IsWindowsVolume(PCWSTR pszRoot)
    {
        WCHAR szWindows[MAX_PATH];
        UINT cch = GetSystemWindowsDirectoryW(szWindows, ARRAYSIZE(szWindows));
        return cch >= 2 && cch < ARRAYSIZE(szWindows) && szWindows[1] == L':' &&
               (szWindows[0] | 0x20) == (pszRoot[0] | 0x20);
    }

    static_assert(kDriveTypeRemovable == static_cast<unsigned>(DRIVE_REMOVABLE), "DriveKind.h must match GetDriveTypeW");
    static_assert(kDriveTypeFixed == static_cast<unsigned>(DRIVE_FIXED), "DriveKind.h must match GetDriveTypeW");

    // True for removable drives and USB-attached fixed drives (the serial may
    // be empty if the query failed). *pfNotUsb: removable, but not USB.
    bool IsUsbDrive(PCWSTR pszRoot, PWSTR pszSerial, DWORD cchSerial, bool* pfNotUsb)
    {
        *pfNotUsb = false;
        pszSerial[0] = L'\0';
        if (IsWindowsVolume(pszRoot))
        {
            return false;
        }
        UINT type = GetDriveTypeW(pszRoot);
        if (type != DRIVE_REMOVABLE && type != DRIVE_FIXED)
        {
            return false;
        }
        STORAGE_BUS_TYPE bus = BusTypeUnknown;
        HRESULT hr = QueryStorage(pszRoot, &bus, pszSerial, cchSerial);
        DriveKind kind = ClassifyDrive(false, type, SUCCEEDED(hr), bus == BusTypeUsb);
        *pfNotUsb = kind == DriveKind::RemovableNotUsb;
        return kind != DriveKind::NotKeyDrive;
    }

    HRESULT HmacSha256(const BYTE* pKey, DWORD cbKey, const BYTE* const* ppParts, const DWORD* pcbParts, DWORD cParts, BYTE out[32])
    {
        BCRYPT_ALG_HANDLE hAlg = nullptr;
        BCRYPT_HASH_HANDLE hHash = nullptr;
        HRESULT hr = HrFromNt(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG));
        if (SUCCEEDED(hr))
        {
            hr = HrFromNt(BCryptCreateHash(hAlg, &hHash, nullptr, 0, const_cast<PUCHAR>(pKey), cbKey, 0));
        }
        for (DWORD i = 0; SUCCEEDED(hr) && i < cParts; i++)
        {
            hr = HrFromNt(BCryptHashData(hHash, const_cast<PUCHAR>(ppParts[i]), pcbParts[i], 0));
        }
        if (SUCCEEDED(hr))
        {
            hr = HrFromNt(BCryptFinishHash(hHash, out, 32, 0));
        }
        if (hHash)
        {
            BCryptDestroyHash(hHash);
        }
        if (hAlg)
        {
            BCryptCloseAlgorithmProvider(hAlg, 0);
        }
        return hr;
    }

    HRESULT DeriveKey(const KeyFile& key, PCWSTR pszSerial, BYTE out[kAesKeyBytes])
    {
        const BYTE* parts[] =
        {
            reinterpret_cast<const BYTE*>(kKdfLabel),
            reinterpret_cast<const BYTE*>(pszSerial),
            reinterpret_cast<const BYTE*>(key.szSid),
        };
        // Include each terminator so "AB"+"C" and "A"+"BC" differ.
        const DWORD cbParts[] =
        {
            static_cast<DWORD>((wcslen(kKdfLabel) + 1) * sizeof(WCHAR)),
            static_cast<DWORD>((wcslen(pszSerial) + 1) * sizeof(WCHAR)),
            static_cast<DWORD>((wcslen(key.szSid) + 1) * sizeof(WCHAR)),
        };
        return HmacSha256(key.token, kTokenBytes, parts, cbParts, ARRAYSIZE(parts), out);
    }

    HRESULT AesGcm(bool fEncrypt, const BYTE key[kAesKeyBytes], const BYTE* pNonce,
                   const BYTE* pAad, DWORD cbAad, const BYTE* pIn, DWORD cbIn, BYTE* pOut, BYTE* pTag)
    {
        BCRYPT_ALG_HANDLE hAlg = nullptr;
        BCRYPT_KEY_HANDLE hKey = nullptr;
        HRESULT hr = HrFromNt(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0));
        if (SUCCEEDED(hr))
        {
            hr = HrFromNt(BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                                            reinterpret_cast<PUCHAR>(const_cast<LPWSTR>(BCRYPT_CHAIN_MODE_GCM)),
                                            sizeof(BCRYPT_CHAIN_MODE_GCM), 0));
        }
        if (SUCCEEDED(hr))
        {
            hr = HrFromNt(BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0, const_cast<PUCHAR>(key), kAesKeyBytes, 0));
        }
        if (SUCCEEDED(hr))
        {
            BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
            BCRYPT_INIT_AUTH_MODE_INFO(info);
            info.pbNonce = const_cast<PUCHAR>(pNonce);
            info.cbNonce = kNonceBytes;
            info.pbAuthData = const_cast<PUCHAR>(pAad);
            info.cbAuthData = cbAad;
            info.pbTag = pTag;
            info.cbTag = kTagBytes;

            ULONG cbResult = 0;
            NTSTATUS st = fEncrypt
                ? BCryptEncrypt(hKey, const_cast<PUCHAR>(pIn), cbIn, &info, nullptr, 0, pOut, cbIn, &cbResult, 0)
                : BCryptDecrypt(hKey, const_cast<PUCHAR>(pIn), cbIn, &info, nullptr, 0, pOut, cbIn, &cbResult, 0);
            if (!BCRYPT_SUCCESS(st))
            {
                // On decrypt, a tag mismatch means wrong stick / copied key / replaced record.
                hr = fEncrypt ? HrFromNt(st) : E_USBKEY_MISMATCH;
            }
            else if (cbResult != cbIn)
            {
                hr = E_FAIL;
            }
        }
        if (hKey)
        {
            BCryptDestroyKey(hKey);
        }
        if (hAlg)
        {
            BCryptCloseAlgorithmProvider(hAlg, 0);
        }
        return hr;
    }

    // Header (without the tag) followed by the SID, authenticated by GCM.
    HRESULT BuildAad(const BYTE* pRecord, PCWSTR pszSid, BYTE* pAad, DWORD cbAadMax, DWORD* pcbAad)
    {
        size_t cbSid = wcslen(pszSid) * sizeof(WCHAR);
        if (kAadHeaderBytes + cbSid > cbAadMax)
        {
            return E_INVALIDARG;
        }
        CopyMemory(pAad, pRecord, kOffTag);
        CopyMemory(pAad + kOffTag, pRecord + kOffCtLen, sizeof(DWORD));
        CopyMemory(pAad + kAadHeaderBytes, pszSid, cbSid);
        *pcbAad = static_cast<DWORD>(kAadHeaderBytes + cbSid);
        return S_OK;
    }

    HRESULT SecretName(PCWSTR pszSid, PWSTR pszName, size_t cchName, LSA_UNICODE_STRING* pus)
    {
        HRESULT hr = StringCchPrintfW(pszName, cchName, L"%s%s", kSecretPrefix, pszSid);
        if (SUCCEEDED(hr))
        {
            pus->Buffer = pszName;
            pus->Length = static_cast<USHORT>(wcslen(pszName) * sizeof(WCHAR));
            pus->MaximumLength = pus->Length + sizeof(WCHAR);
        }
        return hr;
    }

    HRESULT OpenPolicy(ACCESS_MASK access, LSA_HANDLE* phPolicy)
    {
        LSA_OBJECT_ATTRIBUTES oa = {};
        return HrFromLsa(LsaOpenPolicy(nullptr, &oa, access, phPolicy));
    }

    HRESULT WriteSecret(PCWSTR pszSid, const BYTE* pData, DWORD cbData)
    {
        WCHAR szName[ARRAYSIZE(kSecretPrefix) + kMaxSidChars];
        LSA_UNICODE_STRING name;
        HRESULT hr = SecretName(pszSid, szName, ARRAYSIZE(szName), &name);
        if (FAILED(hr))
        {
            return hr;
        }
        LSA_HANDLE hPolicy = nullptr;
        hr = OpenPolicy(POLICY_CREATE_SECRET, &hPolicy);
        if (SUCCEEDED(hr))
        {
            LSA_UNICODE_STRING data;
            data.Buffer = reinterpret_cast<PWSTR>(const_cast<BYTE*>(pData));
            data.Length = static_cast<USHORT>(cbData);
            data.MaximumLength = static_cast<USHORT>(cbData);
            // A null data pointer deletes the secret.
            hr = HrFromLsa(LsaStorePrivateData(hPolicy, &name, pData ? &data : nullptr));
            LsaClose(hPolicy);
        }
        return hr;
    }

    HRESULT LoadRecord(PCWSTR pszSid, BYTE* pRecord, DWORD cbMax, DWORD* pcbRecord)
    {
        *pcbRecord = 0;
        WCHAR szName[ARRAYSIZE(kSecretPrefix) + kMaxSidChars];
        LSA_UNICODE_STRING name;
        HRESULT hr = SecretName(pszSid, szName, ARRAYSIZE(szName), &name);
        if (FAILED(hr))
        {
            return hr;
        }
        LSA_HANDLE hPolicy = nullptr;
        hr = OpenPolicy(POLICY_GET_PRIVATE_INFORMATION, &hPolicy);
        if (FAILED(hr))
        {
            return hr;
        }
        PLSA_UNICODE_STRING pData = nullptr;
        NTSTATUS st = LsaRetrievePrivateData(hPolicy, &name, &pData);
        LsaClose(hPolicy);
        if (st != 0)
        {
            hr = HrFromLsa(st);
            return (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) ? E_USBKEY_NOT_ENROLLED : hr;
        }
        if (pData == nullptr || pData->Length > cbMax)
        {
            hr = E_USBKEY_NOT_ENROLLED;
        }
        else
        {
            CopyMemory(pRecord, pData->Buffer, pData->Length);
            *pcbRecord = pData->Length;
        }
        if (pData)
        {
            SecureZeroMemory(pData->Buffer, pData->Length);
            LsaFreeMemory(pData);
        }
        return hr;
    }

    // Validates the layout and returns the ciphertext length.
    HRESULT ParseRecord(const BYTE* pRecord, DWORD cbRecord, DWORD* pcbCt)
    {
        if (cbRecord < kHeaderBytes ||
            memcmp(pRecord, kRecordMagic, sizeof(kRecordMagic)) != 0 ||
            pRecord[kOffVersion] != kVersion)
        {
            return E_USBKEY_NOT_ENROLLED;
        }
        DWORD cbCt;
        CopyMemory(&cbCt, pRecord + kOffCtLen, sizeof(cbCt));
        if (cbCt == 0 || cbCt > kMaxCtBytes || (cbCt % sizeof(WCHAR)) != 0 || cbCt != cbRecord - kHeaderBytes)
        {
            return E_USBKEY_NOT_ENROLLED;
        }
        *pcbCt = cbCt;
        return S_OK;
    }

    bool IsRecordBlocked(PCWSTR pszSid, const BYTE* pRecordId)
    {
        BYTE blocked[kRecordIdBytes];
        DWORD cb = sizeof(blocked);
        LSTATUS ls = RegGetValueW(HKEY_LOCAL_MACHINE, kBlockedKey, pszSid,
                                  RRF_RT_REG_BINARY | RRF_SUBKEY_WOW6464KEY, nullptr, blocked, &cb);
        return ls == ERROR_SUCCESS && cb == kRecordIdBytes && memcmp(blocked, pRecordId, kRecordIdBytes) == 0;
    }

    // The Enrolled and Blocked keys tell who uses a USB key. HKLM\SOFTWARE
    // lets every user read, so these two get a DACL for SYSTEM and
    // Administrators only. A key made by an older version gets the same DACL
    // the next time it is written.
    LSTATUS CreatePrivateKey(PCWSTR pszPath, HKEY* phKey)
    {
        *phKey = nullptr;
        PSECURITY_DESCRIPTOR pSd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)", SDDL_REVISION_1, &pSd, nullptr))
        {
            return static_cast<LSTATUS>(GetLastError());
        }
        SECURITY_ATTRIBUTES sa = {};
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = pSd;
        DWORD dwDisposition = 0;
        LSTATUS ls = RegCreateKeyExW(HKEY_LOCAL_MACHINE, pszPath, 0, nullptr, 0,
                                     KEY_SET_VALUE | WRITE_DAC | KEY_WOW64_64KEY, &sa, phKey, &dwDisposition);
        if (ls == ERROR_SUCCESS && dwDisposition == REG_OPENED_EXISTING_KEY)
        {
            RegSetKeySecurity(*phKey, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, pSd);
        }
        LocalFree(pSd);
        return ls;
    }

    // A SID from a key file is used only if it is a plain "S-1-..." string:
    // no hidden characters, no text after a NUL, no SDDL alias. The tool
    // prints it and LSA secret names are built from it.
    bool IsSidString(PCWSTR pszSid, size_t cchSid)
    {
        if (wcslen(pszSid) != cchSid || cchSid < 4 || wcsncmp(pszSid, L"S-1-", 4) != 0)
        {
            return false;
        }
        for (size_t i = 0; i < cchSid; i++)
        {
            WCHAR ch = pszSid[i];
            if (ch != L'S' && ch != L'-' && (ch < L'0' || ch > L'9'))
            {
                return false;
            }
        }
        PSID pSid = nullptr;
        if (!ConvertStringSidToSidW(pszSid, &pSid))
        {
            return false;
        }
        LocalFree(pSid);
        return true;
    }

    // Best effort: a missing note only means the uninstaller finds the record
    // through the account instead (as before the note existed).
    void NoteEnrolled(PCWSTR pszSid)
    {
        HKEY hKey = nullptr;
        if (CreatePrivateKey(kEnrolledKey, &hKey) == ERROR_SUCCESS)
        {
            DWORD one = 1;
            RegSetValueExW(hKey, pszSid, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
            RegCloseKey(hKey);
        }
    }

    void ForgetEnrolled(PCWSTR pszSid)
    {
        RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, kEnrolledKey, pszSid);
    }
}

DWORD EnumerateUsbDrives(_Out_writes_(cMax) UsbDrive* pDrives, DWORD cMax)
{
    ErrorModeScope errorMode;
    DWORD cFound = 0;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26 && cFound < cMax; i++)
    {
        if (!(mask & (1u << i)))
        {
            continue;
        }
        UsbDrive& d = pDrives[cFound];
        d.szRoot[0] = static_cast<WCHAR>(L'A' + i);
        d.szRoot[1] = L':';
        d.szRoot[2] = L'\\';
        d.szRoot[3] = L'\0';
        if (IsUsbDrive(d.szRoot, d.szSerial, ARRAYSIZE(d.szSerial), &d.fNotUsb))
        {
            cFound++;
        }
    }
    return cFound;
}

HRESULT GetDriveSerial(_In_ PCWSTR pszRoot, _Out_writes_(cchSerial) PWSTR pszSerial, DWORD cchSerial)
{
    STORAGE_BUS_TYPE bus;
    HRESULT hr = QueryStorage(pszRoot, &bus, pszSerial, cchSerial);
    if (SUCCEEDED(hr) && pszSerial[0] == L'\0')
    {
        hr = E_USBKEY_NO_SERIAL;
    }
    return hr;
}

namespace
{
    // Reads one drive for ScanDrives, on a thread of its own.
    void ReadDrive(WCHAR chLetter, bool fReadKey, _Inout_ StickRead* pRead)
    {
        ErrorModeScope errorMode;
        const WCHAR szRoot[4] = { chLetter, L':', L'\\', L'\0' };
        UINT type = GetDriveTypeW(szRoot);
        if (type != DRIVE_REMOVABLE && type != DRIVE_FIXED)
        {
            return;
        }
        // Cheap file check first; only then ask the device.
        if (!KeyFileExists(szRoot))
        {
            return;
        }
        UsbDrive& d = pRead->drive;
        if (!IsUsbDrive(szRoot, d.szSerial, ARRAYSIZE(d.szSerial), &d.fNotUsb))
        {
            return;
        }
        StringCchCopyW(d.szRoot, ARRAYSIZE(d.szRoot), szRoot);
        if (fReadKey)
        {
            pRead->hrKey = ReadKeyFile(szRoot, &pRead->key);
        }
        pRead->fHasKeyFile = true;
    }

    // Every drive letter but the Windows volume, which is never a key stick.
    DWORD CandidateLetters()
    {
        DWORD mask = GetLogicalDrives();
        for (DWORD i = 0; i < kMaxDriveLetters; i++)
        {
            const WCHAR szRoot[4] = { static_cast<WCHAR>(L'A' + i), L':', L'\\', L'\0' };
            if ((mask & (1u << i)) && IsWindowsVolume(szRoot))
            {
                mask &= ~(1u << i);
            }
        }
        return mask;
    }
}

void FindKeyDrives(_In_opt_ HANDLE hCancel, _Inout_ StickScan* pScan)
{
    ScanDrives(CandidateLetters(), ReadDrive, false, kSignInTimeoutMs, hCancel, pScan);
}

HRESULT ReadKeyFile(_In_ PCWSTR pszRoot, _Out_ KeyFile* pKey)
{
    ZeroMemory(pKey, sizeof(*pKey));
    ErrorModeScope errorMode;

    WCHAR szPath[MAX_PATH];
    HRESULT hr = BuildPath(pszRoot, L"", szPath, ARRAYSIZE(szPath));
    if (FAILED(hr))
    {
        return hr;
    }

    // The stick is untrusted and this runs as SYSTEM in LogonUI: open the
    // link itself, not what it points to (e.g. a UNC path, which would make
    // the machine authenticate to it), and refuse anything but a plain file.
    HANDLE h = CreateFileW(szPath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        DWORD dw = GetLastError();
        return (dw == ERROR_FILE_NOT_FOUND || dw == ERROR_PATH_NOT_FOUND || dw == ERROR_NOT_READY)
            ? E_USBKEY_NO_DEVICE : HRESULT_FROM_WIN32(dw);
    }
    // GetFileInformationByHandle, not FileAttributeTagInfo: FAT sticks do not
    // support the latter (ERROR_INVALID_PARAMETER).
    BY_HANDLE_FILE_INFORMATION info = {};
    if (!GetFileInformationByHandle(h, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
    {
        CloseHandle(h);
        return E_USBKEY_BAD_FILE;
    }

    BYTE buf[kMaxKeyFileBytes];
    LARGE_INTEGER size = {};
    DWORD cbRead = 0;
    if (!GetFileSizeEx(h, &size))
    {
        hr = HrLastError();
    }
    else if (size.QuadPart <= 0 || size.QuadPart > kMaxKeyFileBytes)
    {
        hr = E_USBKEY_BAD_FILE;
    }
    else if (!ReadFile(h, buf, static_cast<DWORD>(size.QuadPart), &cbRead, nullptr) || cbRead != size.QuadPart)
    {
        hr = E_USBKEY_BAD_FILE;
    }
    CloseHandle(h);

    if (SUCCEEDED(hr))
    {
        // magic[4] version[1] sidChars[2] sid[sidChars*2] token[32]
        const DWORD cbFixed = sizeof(kKeyMagic) + 1 + sizeof(WORD);
        WORD cchSid = 0;
        if (cbRead < cbFixed || memcmp(buf, kKeyMagic, sizeof(kKeyMagic)) != 0 || buf[4] != kVersion)
        {
            hr = E_USBKEY_BAD_FILE;
        }
        else
        {
            CopyMemory(&cchSid, buf + 5, sizeof(cchSid));
            if (cchSid == 0 || cchSid >= kMaxSidChars ||
                cbRead != cbFixed + cchSid * sizeof(WCHAR) + kTokenBytes)
            {
                hr = E_USBKEY_BAD_FILE;
            }
        }
        if (SUCCEEDED(hr))
        {
            CopyMemory(pKey->szSid, buf + cbFixed, cchSid * sizeof(WCHAR));
            pKey->szSid[cchSid] = L'\0';
            CopyMemory(pKey->token, buf + cbFixed + cchSid * sizeof(WCHAR), kTokenBytes);
            if (!IsSidString(pKey->szSid, cchSid))
            {
                hr = E_USBKEY_BAD_FILE;
            }
        }
    }
    SecureZeroMemory(buf, sizeof(buf));
    if (FAILED(hr))
    {
        SecureZeroMemory(pKey, sizeof(*pKey));
    }
    return hr;
}

HRESULT WriteKeyFileTemp(_In_ PCWSTR pszRoot, _In_ const KeyFile& key)
{
    WCHAR szPath[MAX_PATH];
    HRESULT hr = BuildPath(pszRoot, kTempSuffix, szPath, ARRAYSIZE(szPath));
    if (FAILED(hr))
    {
        return hr;
    }

    WORD cchSid = static_cast<WORD>(wcslen(key.szSid));
    BYTE buf[kMaxKeyFileBytes];
    DWORD cb = 0;
    CopyMemory(buf, kKeyMagic, sizeof(kKeyMagic));                  cb += sizeof(kKeyMagic);
    buf[cb++] = kVersion;
    CopyMemory(buf + cb, &cchSid, sizeof(cchSid));                  cb += sizeof(cchSid);
    CopyMemory(buf + cb, key.szSid, cchSid * sizeof(WCHAR));        cb += static_cast<DWORD>(cchSid * sizeof(WCHAR));
    CopyMemory(buf + cb, key.token, kTokenBytes);                   cb += kTokenBytes;

    // A leftover temp file, or a link someone put on the stick, is removed
    // (DeleteFile removes a link, not its target). CREATE_NEW then makes a
    // new plain file, so the token is never written through a link.
    DeleteFileW(szPath);
    // On NTFS the file gets a protected ACL for SYSTEM (the sign-in screen) and
    // Administrators (this tool) only, so other users signed in on this PC
    // cannot read the token. FAT and exFAT sticks have no ACLs and ignore it.
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;SY)(A;;FA;;;BA)", SDDL_REVISION_1,
                                                              &sa.lpSecurityDescriptor, nullptr))
    {
        SecureZeroMemory(buf, sizeof(buf));
        return HrLastError();
    }
    HANDLE h = CreateFileW(szPath, GENERIC_WRITE, 0, &sa, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    LocalFree(sa.lpSecurityDescriptor);
    if (h == INVALID_HANDLE_VALUE)
    {
        hr = HrLastError();
    }
    else
    {
        DWORD cbWritten = 0;
        if (!WriteFile(h, buf, cb, &cbWritten, nullptr) || cbWritten != cb)
        {
            hr = HrLastError();
        }
        else if (!FlushFileBuffers(h))
        {
            hr = HrLastError();
        }
        CloseHandle(h);
        if (FAILED(hr))
        {
            DeleteFileW(szPath);
        }
    }
    SecureZeroMemory(buf, sizeof(buf));
    return hr;
}

HRESULT CommitKeyFile(_In_ PCWSTR pszRoot)
{
    WCHAR szTemp[MAX_PATH];
    WCHAR szFinal[MAX_PATH];
    HRESULT hr = BuildPath(pszRoot, kTempSuffix, szTemp, ARRAYSIZE(szTemp));
    if (SUCCEEDED(hr))
    {
        hr = BuildPath(pszRoot, L"", szFinal, ARRAYSIZE(szFinal));
    }
    if (SUCCEEDED(hr) && !MoveFileExW(szTemp, szFinal, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        hr = HrLastError();
    }
    return hr;
}

void DiscardKeyFileTemp(_In_ PCWSTR pszRoot)
{
    WCHAR szTemp[MAX_PATH];
    if (SUCCEEDED(BuildPath(pszRoot, kTempSuffix, szTemp, ARRAYSIZE(szTemp))))
    {
        DeleteFileW(szTemp);
    }
}

HRESULT NewKey(_In_ PCWSTR pszSid, _Out_ KeyFile* pKey)
{
    ZeroMemory(pKey, sizeof(*pKey));
    HRESULT hr = StringCchCopyW(pKey->szSid, ARRAYSIZE(pKey->szSid), pszSid);
    if (SUCCEEDED(hr))
    {
        hr = HrFromNt(BCryptGenRandom(nullptr, pKey->token, kTokenBytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    }
    return hr;
}

HRESULT StoreRecord(_In_ const KeyFile& key, _In_ PCWSTR pszSerial, _In_ PCWSTR pszPassword)
{
    size_t cchPassword = wcslen(pszPassword);
    if (cchPassword == 0 || cchPassword > kMaxPasswordChars || pszSerial[0] == L'\0')
    {
        return E_INVALIDARG;
    }
    DWORD cbCt = static_cast<DWORD>(cchPassword * sizeof(WCHAR));

    BYTE record[kMaxRecordBytes] = {};
    CopyMemory(record, kRecordMagic, sizeof(kRecordMagic));
    record[kOffVersion] = kVersion;
    CopyMemory(record + kOffCtLen, &cbCt, sizeof(cbCt));

    HRESULT hr = HrFromNt(BCryptGenRandom(nullptr, record + kOffRecordId, kRecordIdBytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    if (SUCCEEDED(hr))
    {
        hr = HrFromNt(BCryptGenRandom(nullptr, record + kOffNonce, kNonceBytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    }

    BYTE aesKey[kAesKeyBytes] = {};
    BYTE aad[kMaxAadBytes];
    DWORD cbAad = 0;
    if (SUCCEEDED(hr))
    {
        hr = DeriveKey(key, pszSerial, aesKey);
    }
    if (SUCCEEDED(hr))
    {
        hr = BuildAad(record, key.szSid, aad, sizeof(aad), &cbAad);
    }
    if (SUCCEEDED(hr))
    {
        hr = AesGcm(true, aesKey, record + kOffNonce, aad, cbAad,
                    reinterpret_cast<const BYTE*>(pszPassword), cbCt,
                    record + kHeaderBytes, record + kOffTag);
    }
    if (SUCCEEDED(hr))
    {
        // Note first: a note without a record is harmless, a record without
        // a note could be missed by the uninstaller.
        NoteEnrolled(key.szSid);
        hr = WriteSecret(key.szSid, record, kHeaderBytes + cbCt);
    }
    if (SUCCEEDED(hr))
    {
        // LSA keeps the previous value of a secret as its "old value", out of
        // reach of LsaRetrievePrivateData but readable by SYSTEM. Writing the
        // new record a second time overwrites that copy, so a lost stick's
        // record is gone once a new key is made. Best effort: the new record
        // is already stored.
        (void)WriteSecret(key.szSid, record, kHeaderBytes + cbCt);
        ClearBlock(key.szSid);
    }
    SecureZeroMemory(aesKey, sizeof(aesKey));
    SecureZeroMemory(record, sizeof(record));
    return hr;
}

HRESULT DeleteRecord(_In_ PCWSTR pszSid)
{
    HRESULT hr = WriteSecret(pszSid, nullptr, 0);
    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
    {
        hr = S_OK;
    }
    // The block list is cleared only once the record is really gone: a record
    // that could not be deleted keeps its block, so a stale password it holds
    // is not tried again.
    if (SUCCEEDED(hr))
    {
        ForgetEnrolled(pszSid);
        ClearBlock(pszSid);
    }
    return hr;
}

DWORD ListEnrolledSids(_Out_writes_(cMax) EnrolledSid* pSids, DWORD cMax)
{
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kEnrolledKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS)
    {
        return 0;
    }
    DWORD cFound = 0;
    for (DWORD i = 0; cFound < cMax; i++)
    {
        WCHAR szName[kMaxSidChars];
        DWORD cchName = ARRAYSIZE(szName);
        LSTATUS ls = RegEnumValueW(hKey, i, szName, &cchName, nullptr, nullptr, nullptr, nullptr);
        if (ls == ERROR_NO_MORE_ITEMS)
        {
            break;
        }
        if (ls != ERROR_SUCCESS)
        {
            continue;   // e.g. a name too long to be a SID
        }
        // Only well-formed SIDs: the name becomes part of an LSA secret name.
        PSID pSid = nullptr;
        if (ConvertStringSidToSidW(szName, &pSid))
        {
            LocalFree(pSid);
            StringCchCopyW(pSids[cFound].szSid, ARRAYSIZE(pSids[cFound].szSid), szName);
            cFound++;
        }
    }
    RegCloseKey(hKey);
    return cFound;
}

bool IsEnrolled(_In_ PCWSTR pszSid)
{
    BYTE record[kMaxRecordBytes];
    DWORD cbRecord = 0;
    DWORD cbCt = 0;
    bool fEnrolled = SUCCEEDED(LoadRecord(pszSid, record, sizeof(record), &cbRecord)) &&
                     SUCCEEDED(ParseRecord(record, cbRecord, &cbCt));
    SecureZeroMemory(record, sizeof(record));
    return fEnrolled;
}

namespace
{
    constexpr DWORD kToolTimeoutMs = 15000;

    HRESULT OpenRecord(_In_ PCWSTR pszSid, _In_reads_(cSticks) const StickRead* pSticks, DWORD cSticks,
                       _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                       _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId);

    // Reads the sticks on dwLetters and opens the record with them.
    HRESULT UnlockFromLetters(_In_ PCWSTR pszSid, DWORD dwLetters, DWORD dwTimeoutMs,
                              _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                              _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId)
    {
        *ppszPassword = nullptr;
        StickScan scan;
        ScanDrives(dwLetters, ReadDrive, true, dwTimeoutMs, nullptr, &scan);
        HRESULT hr = OpenRecord(pszSid, scan.sticks, scan.cSticks, ppszPassword, pRecordId);
        // The user's own stick may be the one that did not answer.
        if (scan.dwUnknown != 0 && (hr == E_USBKEY_NO_DEVICE || hr == E_USBKEY_OTHER_USER))
        {
            hr = E_USBKEY_NOT_RESPONDING;
        }
        return hr;
    }
}

HRESULT UnlockPassword(_In_ PCWSTR pszSid,
                       _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                       _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId)
{
    return UnlockFromLetters(pszSid, CandidateLetters(), kSignInTimeoutMs, ppszPassword, pRecordId);
}

HRESULT UnlockPasswordFrom(_In_ PCWSTR pszSid,
                           _In_reads_(cDrives) const UsbDrive* drives, DWORD cDrives,
                           _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                           _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId)
{
    StickScan scan;
    for (DWORD i = 0; i < cDrives && i < kMaxDriveLetters; i++)
    {
        StickRead& stick = scan.sticks[scan.cSticks++];
        stick.fHasKeyFile = true;
        stick.drive = drives[i];
        stick.hrKey = ReadKeyFile(drives[i].szRoot, &stick.key);
    }
    return OpenRecord(pszSid, scan.sticks, scan.cSticks, ppszPassword, pRecordId);
}

namespace
{
HRESULT OpenRecord(_In_ PCWSTR pszSid, _In_reads_(cSticks) const StickRead* pSticks, DWORD cSticks,
                   _Outptr_result_nullonfailure_ PWSTR* ppszPassword,
                   _Out_writes_bytes_opt_(kRecordIdBytes) BYTE* pRecordId)
{
    *ppszPassword = nullptr;
    if (cSticks == 0)
    {
        return E_USBKEY_NO_DEVICE;
    }

    BYTE record[kMaxRecordBytes];
    DWORD cbRecord = 0;
    DWORD cbCt = 0;
    HRESULT hr = LoadRecord(pszSid, record, sizeof(record), &cbRecord);
    if (SUCCEEDED(hr))
    {
        hr = ParseRecord(record, cbRecord, &cbCt);
    }
    if (SUCCEEDED(hr) && IsRecordBlocked(pszSid, record + kOffRecordId))
    {
        hr = E_USBKEY_BLOCKED;
    }

    BYTE aad[kMaxAadBytes];
    DWORD cbAad = 0;
    if (SUCCEEDED(hr))
    {
        hr = BuildAad(record, pszSid, aad, sizeof(aad), &cbAad);
    }
    if (FAILED(hr))
    {
        SecureZeroMemory(record, sizeof(record));
        return hr;
    }

    // Several sticks may be plugged in, including copies of this user's key
    // file on other sticks. Try every stick whose key file names this user
    // and use the first one that opens the record.
    BYTE aesKey[kAesKeyBytes] = {};
    WCHAR szPassword[kMaxPasswordChars + 1] = {};
    HRESULT hrBest = E_USBKEY_OTHER_USER;   // reported if nothing opens
    bool fOpened = false;
    for (DWORD i = 0; i < cSticks && !fOpened; i++)
    {
        const KeyFile& key = pSticks[i].key;
        PCWSTR pszSerial = pSticks[i].drive.szSerial;
        HRESULT hrTry = pSticks[i].hrKey;
        if (SUCCEEDED(hrTry) && CompareStringOrdinal(key.szSid, -1, pszSid, -1, TRUE) != CSTR_EQUAL)
        {
            hrTry = E_USBKEY_OTHER_USER;
        }
        else if (SUCCEEDED(hrTry) && pszSerial[0] == L'\0')
        {
            hrTry = E_USBKEY_NO_SERIAL;
        }
        if (SUCCEEDED(hrTry))
        {
            hrTry = DeriveKey(key, pszSerial, aesKey);
        }
        if (SUCCEEDED(hrTry))
        {
            hrTry = AesGcm(false, aesKey, record + kOffNonce, aad, cbAad,
                           record + kHeaderBytes, cbCt,
                           reinterpret_cast<BYTE*>(szPassword), record + kOffTag);
        }
        SecureZeroMemory(aesKey, sizeof(aesKey));

        if (SUCCEEDED(hrTry))
        {
            fOpened = true;
        }
        else if (hrBest == E_USBKEY_OTHER_USER)
        {
            // A stick that names this user beats "other user"; a corrupt file too.
            hrBest = hrTry;
        }
        else if (hrTry == E_USBKEY_MISMATCH)
        {
            hrBest = hrTry;
        }
    }

    hr = fOpened ? S_OK : hrBest;
    if (SUCCEEDED(hr))
    {
        size_t cch = cbCt / sizeof(WCHAR);
        PWSTR psz = static_cast<PWSTR>(CoTaskMemAlloc((cch + 1) * sizeof(WCHAR)));
        if (psz)
        {
            CopyMemory(psz, szPassword, cbCt);
            psz[cch] = L'\0';
            *ppszPassword = psz;
            if (pRecordId)
            {
                CopyMemory(pRecordId, record + kOffRecordId, kRecordIdBytes);
            }
        }
        else
        {
            hr = E_OUTOFMEMORY;
        }
    }

    SecureZeroMemory(record, sizeof(record));
    SecureZeroMemory(szPassword, sizeof(szPassword));
    return hr;
}
}

HRESULT CheckKey(_In_ PCWSTR pszSid)
{
    PWSTR pszPassword = nullptr;
    HRESULT hr = UnlockFromLetters(pszSid, CandidateLetters(), kToolTimeoutMs, &pszPassword, nullptr);
    FreePassword(pszPassword);
    return hr;
}

HRESULT CheckKeyFrom(_In_ PCWSTR pszSid, _In_reads_(cDrives) const UsbDrive* pDrives, DWORD cDrives)
{
    PWSTR pszPassword = nullptr;
    HRESULT hr = UnlockPasswordFrom(pszSid, pDrives, cDrives, &pszPassword, nullptr);
    FreePassword(pszPassword);
    return hr;
}

HRESULT CheckKeyOnDrives(_In_ PCWSTR pszSid, DWORD dwDriveMask)
{
    PWSTR pszPassword = nullptr;
    HRESULT hr = UnlockFromLetters(pszSid, CandidateLetters() & dwDriveMask, kSignInTimeoutMs, &pszPassword, nullptr);
    FreePassword(pszPassword);
    return hr;
}

void FreePassword(_In_opt_ PWSTR pszPassword)
{
    if (pszPassword)
    {
        SecureZeroMemory(pszPassword, wcslen(pszPassword) * sizeof(WCHAR));
        CoTaskMemFree(pszPassword);
    }
}

HRESULT BlockRecord(_In_ PCWSTR pszSid, _In_reads_bytes_(kRecordIdBytes) const BYTE* pRecordId)
{
    HKEY hKey = nullptr;
    LSTATUS ls = CreatePrivateKey(kBlockedKey, &hKey);
    if (ls == ERROR_SUCCESS)
    {
        ls = RegSetValueExW(hKey, pszSid, 0, REG_BINARY, pRecordId, kRecordIdBytes);
        RegCloseKey(hKey);
    }
    return HRESULT_FROM_WIN32(ls);
}

HRESULT ClearBlock(_In_ PCWSTR pszSid)
{
    LSTATUS ls = RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, kBlockedKey, pszSid);
    if (ls == ERROR_FILE_NOT_FOUND || ls == ERROR_PATH_NOT_FOUND)
    {
        ls = ERROR_SUCCESS;
    }
    return HRESULT_FROM_WIN32(ls);
}

AccountKind GetAccountKind(_In_ PCWSTR pszSid)
{
    // Entra ID (Azure AD) users have S-1-12-1-... SIDs; do not even look them up.
    if (_wcsnicmp(pszSid, L"S-1-12-", 7) == 0)
    {
        return AccountKind::Organization;
    }

    PSID pSid = nullptr;
    if (!ConvertStringSidToSidW(pszSid, &pSid))
    {
        return AccountKind::Unknown;
    }
    WCHAR szName[UNLEN + 1];
    WCHAR szDomain[DNLEN + 1];
    DWORD cchName = ARRAYSIZE(szName);
    DWORD cchDomain = ARRAYSIZE(szDomain);
    SID_NAME_USE use;
    BOOL fFound = LookupAccountSidW(nullptr, pSid, szName, &cchName, szDomain, &cchDomain, &use);
    LocalFree(pSid);
    if (!fFound)
    {
        return AccountKind::Unknown;
    }
    if (use != SidTypeUser)
    {
        return AccountKind::NotUser;
    }

    // Local accounts belong to the "domain" named after this computer.
    WCHAR szComputer[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD cchComputer = ARRAYSIZE(szComputer);
    if (!GetComputerNameW(szComputer, &cchComputer))
    {
        return AccountKind::Unknown;
    }
    if (CompareStringOrdinal(szDomain, -1, szComputer, -1, TRUE) != CSTR_EQUAL)
    {
        return AccountKind::Organization;
    }

    // A local account linked to a Microsoft account reports an Internet identity.
    USER_INFO_24* pInfo = nullptr;
    if (NetUserGetInfo(nullptr, szName, 24, reinterpret_cast<LPBYTE*>(&pInfo)) != NERR_Success || pInfo == nullptr)
    {
        return AccountKind::Unknown;
    }
    AccountKind kind = pInfo->usri24_internet_identity ? AccountKind::MicrosoftAccount : AccountKind::Local;
    NetApiBufferFree(pInfo);
    return kind;
}

} // namespace usbkey
