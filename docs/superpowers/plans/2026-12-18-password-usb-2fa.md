# Parola + USB bellek (2FA) modu: uygulama planı

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** StickIn'e makine genelinde bir "parola + bellek" modu eklemek: kilit ekranında parola ve bellek birlikte
istenir, Windows'un diğer giriş yolları filtreyle gizlenir, kurtarma TOTP ile yapılır, filtre tatbikat bitmeden
devreye girmez.

**Architecture:** Tek DLL (yaklaşım A). Saf mantık (`Totp`, `Policy::Decide`, `TileLogic`) ve LSA/HKLM durumu
(`TwoFactor`, `Policy`) `src/shared`'de; birim testleri CI'da yönetici olarak koşar. Sağlayıcı kutucuğu mod
ayarına göre dallanır, filtre aynı DLL'de ayrı bir COM nesnesidir. Tool'un yeni ekranları küçük bir konsol
etkileşim katmanı (`Tui`) üstünde yazılır.

**Tech Stack:** C++17, MSVC (`/W4 /WX /utf-8 /permissive-`, statik CRT), Win32 Credential Provider API, LSA
private data, BCrypt (HMAC-SHA1/SHA256), NetUserEnum, WMI (yalnız tool), vendored Nayuki qrcodegen (MIT),
PowerShell kurulum betikleri, GitHub Actions (windows-2022).

**Spec:** `docs/superpowers/specs/2026-12-18-password-usb-2fa-design.md`

## Global Constraints

- Sadece x64. CI build'i `/W4 /WX` ile uyarısız geçmeli. `StickIn.dll` ve `StickInKey.exe` ASLR/DEP/CFG/CET kontrolünü korumalı.
- Kullanıcıya görünen her metin TR ve EN (`Tx(...)` / `lang`), olay günlüğü mesajları `src/shared/Messages.mc` dosyasında, iki dilde.
- Ağ kodu yok: `ws2_32`, `winhttp`, `wininet`, `urlmon`, `dnsapi`, `iphlpapi`, `webservices` import edilmez.
- Parola makinede saklanmaz. 2FA modunda `L$StickIn_<SID>` parola kayıtları silinir.
- Tek hata mesajı: TR "USB bellek veya parola hatalı", EN "USB stick or password is wrong". Kurtarmada: TR "Kod veya parola hatalı", EN "Code or password is wrong".
- Bellek doğrulanmazsa ya da TOTP yanlışsa parola Windows'a gönderilmez.
- TOTP: RFC 6238, HMAC-SHA1, 6 hane, 30 sn, ±1 adım, gizli anahtar 20 bayt, tekrar kullanım yok.
- Filtre yalnız CPUS_LOGON / CPUS_UNLOCK_WORKSTATION ve uzak olmayan oturumda gizler. Herhangi bir hata ya da belirsizlikte hiçbir şeyi gizlemez (açık kal).
- "Bir giriş için aç" yalnız Windows parola sağlayıcısını (`{60b78e88-ead8-445c-9cfd-0b87f74ea6cd}`) geri açar ve 10 dakika sürer.
- 2FA Güvenli Mod'da da uygulanır (Task 1'in ölçümüne göre).
- 2FA modu, sistem sürücüsünde BitLocker `ProtectionStatus` = 1 değilse açılmaz. Kontrol güvenilmez çıkarsa bu şart kaldırılır ve yerine yalnız uyarı gösterilir (kullanıcının talimatı).
- Sadece-USB modunun davranışı değişmez. Mevcut 40 test geçmeye devam eder.
- Her davranış değişikliği Win11 VM'de (`win11-cp-test`) FAT **ve** NTFS bellekle denenir. Win10 VM artık yok.
- Commit mesajları Türkçe, sonunda `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Branch: `security-audit-2`'den açılan `twofactor`.

## Review Focus

1. **Bellek, parola yazıldıktan sonra ve gönder'e basılmadan önce çıkarılırsa** parola gitmemeli. Bellek her zaman gönderim anında kontrol edilir, izleyicinin önbelleğe aldığı durum kullanılmaz (Task 8 VM adımı ve `TileLogic` testi).
2. **Saat dilimi / yaz saati değişimi** TOTP'yi bozmamalı. Zaman UTC FILETIME'dan Unix saniyesine çevrilir (Task 2 `UnixSeconds` testi).
3. **Microsoft hesabı** 2FA modunda da `MicrosoftAccount\e-posta` olarak paketlenmeli. VM'deki `claude` kullanıcısı bağlı bir hesap (Task 8 VM adımı).
4. **Başarısız ya da yarıda kalan girişten sonra** parola ve kod alanları temizlenmeli (`SecureZeroMemory`), kutucuktan ayrılınca da (`SetDeselected`) (Task 8/9 VM adımı ve kod gereksinimi).
5. **Parolası boş bir hesap** kaydedilemez. Kaydedilemediği için de filtre açık kalır, kimse dışarıda kalmaz (Task 7 tool reddi ve Task 3 `Decide` testi).

---

### Task 1: Spike: filtre ne zaman çağrılıyor, Güvenli Mod (atılacak kod)

Spec'teki açık risk 1, 2 ve 3. Sonuç "bir giriş için aç" mekanizmasını belirler. Kod `spike/filter` branch'inde
kalır ve birleştirilmez.

**Files:**
- Create (spike branch): `src/provider/SpikeFilter.cpp`. Bu `ICredentialProviderFilter`, her `Filter` ve `UpdateRemoteCredential` çağrısını `cpus`, `dwFlags` ve sağlayıcı CLSID listesiyle `Trace`'e yazar. `HKLM\SOFTWARE\StickIn\SpikeHide` = 1 ise StickIn dışındaki her şeyi, = 2 ise StickIn ve parola sağlayıcısı dışındaki her şeyi gizler.
- Modify (spike branch): `Dll.cpp` (fabrikaya CLSID `{9ac994a0-dddf-495a-ba14-b35a5cd1919c}`), `register.reg`.

- [ ] **Step 1:** Spike filtresini yaz, CI'dan derlet, VM'e kur (`win11-cp-test`, önce snapshot `spike-oncesi`). `Trace`=1.
- [ ] **Step 2:** Ölç ve `trace.log` satırlarıyla not et:
  - (a) Win+L, Esc ile kullanıcı listesine dönme, Ctrl+Alt+Del, oturum kapatma ve yeniden açılış sonrasında `Filter` tekrar çağrılıyor mu?
  - (b) LogonUI açıkken `SpikeHide` değiştirilip sağlayıcı `CredentialsChanged` çağırırsa filtre tekrar çağrılıyor mu?
  - (c) Güvenli Mod (ağsız ve ağlı): sağlayıcı ve filtre yükleniyor mu? Yüklenmiyorsa `HKLM\SYSTEM\CurrentControlSet\Control\SafeBoot\Minimal\{CLSID}` (ve `Network`) ile yükleniyor mu?
  - (d) `SpikeHide`=2 iken parola kutucuğu ve "Parolayı sıfırla" bağlantısı görünüyor mu? PIN gerçekten gizli mi?
  - (e) `SpikeHide`=1 iken DLL yeniden adlandırılırsa Windows'un yolları geri geliyor mu?
- [ ] **Step 3:** Sonuçları spec'in "Açık riskler" bölümüne "Ölçüm (tarih)" olarak yaz.
  - (a)/(b) "bir giriş için aç"ın aynı LogonUI oturumunda devreye girmesine izin veriyorsa Task 9 olduğu gibi kalır.
  - Vermiyorsa Task 9'daki kullanıcı adımını (ör. "Esc'ye basın" ya da "yeniden başlatın") ölçülen yola göre yaz ve **kullanıcıya sor**, sonra devam et.
  - (c)'de hiçbir yolla yüklenmiyorsa bunu README sınırı olarak işaretle ve kullanıcıya bildir.
- [ ] **Step 4:** VM'i `spike-oncesi` snapshot'ına döndür. Spec değişikliğini `twofactor` branch'inde commit et: `spec: filtre ve Güvenli Mod ölçümleri`.

### Task 2: TOTP ve base32 (saf mantık)

**Files:**
- Create: `src/shared/Totp.h`, `src/shared/Totp.cpp`
- Modify: `tests/UsbKeyTests.cpp` (yeni `TestTotp()`), `.github/workflows/build.yml` (test derleme satırına `src\shared\Totp.cpp`, `bcrypt.lib`), `src/provider/StickIn.vcxproj`, `src/tool/StickInKey.vcxproj` (+ `.filters`)

**Interfaces — Produces:**
```cpp
namespace totp {
  constexpr DWORD kSecretBytes = 20, kDigits = 6, kStepSeconds = 30;
  constexpr int kWindowSteps = 1;
  constexpr DWORD kFreeFailures = 5;          // bekleme başlamadan önceki yanlış sayısı
  ULONGLONG UnixSeconds(const FILETIME& ftUtc);
  HRESULT Hotp(const BYTE* pSecret, DWORD cbSecret, ULONGLONG counter, DWORD cDigits, DWORD* pdwCode);
  // Eşleşen adım > lastUsedStep olmalı. Eşleşirse *pMatchedStep yazılır.
  bool Verify(const BYTE* pSecret, DWORD cbSecret, ULONGLONG unixSeconds, DWORD dwCode,
              ULONGLONG lastUsedStep, ULONGLONG* pMatchedStep);
  HRESULT Base32Encode(const BYTE* p, DWORD cb, PWSTR psz, size_t cch);          // RFC 4648, dolgu yok
  HRESULT OtpAuthUri(PCWSTR pszLabel, const BYTE* pSecret, DWORD cbSecret, PWSTR psz, size_t cch);
      // otpauth://totp/StickIn:<label>?secret=<b32>&issuer=StickIn&algorithm=SHA1&digits=6&period=30 (label URL-encoded)
  DWORD BackoffSeconds(DWORD dwFailures);     // <5 → 0; 5 → 30; sonra her yanlışta ×2; üst sınır 3600
  bool ParseCode(PCWSTR psz, DWORD* pdwCode); // tam 6 rakam; boşluklar yok sayılır
}
```

- [ ] **Step 1: Testleri yaz** (`TestTotp`):
  - RFC 6238 SHA1 vektörleri, gizli anahtar ASCII `"12345678901234567890"`: `Hotp(..., 59/30, 8)` = 94287082, T=1111111109 → 07081804, T=1234567890 → 89005924, T=2000000000 → 69279037. 6 hanede aynı zamanlar → 287082, 081804, 005924, 279037.
  - `Verify` T=59 anında 287082'yi kabul eder; T=59+30 anında (±1) da kabul eder; T=59+90 anında reddeder; `lastUsedStep` = eşleşen adım ise reddeder.
  - `Base32Encode("foobar")` = `MZXW6YTBOI`, `""` = `""`.
  - `UnixSeconds({FILETIME 116444736000000000})` = 0.
  - `BackoffSeconds`: 4 → 0, 5 → 30, 6 → 60, 20 → 3600.
  - `ParseCode(L"287 082")` true/287082; `L"28708"` false; `L"2870821"` false; `L"28a082"` false.
  - `OtpAuthUri(L"PC\\ali veli", ...)`: `secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ` ve `StickIn:PC%5Cali%20veli` içerir.
- [ ] **Step 2:** CI'da (ya da yerel `cl` ile) testler derlenmez/başarısız olur, bunu doğrula.
- [ ] **Step 3:** `Totp.cpp`'yi yaz. HMAC için `BCRYPT_SHA1_ALGORITHM` + `BCRYPT_ALG_HANDLE_HMAC_FLAG`. Dinamik kesme RFC 4226 §5.3.
- [ ] **Step 4:** Testler geçer (CI `Build and run tests` adımı yeşil).
- [ ] **Step 5:** Commit: `TOTP ve base32 (RFC 6238/4648) ve testleri`.

### Task 3: Politika: mod, tatbikat durumu, "bir giriş için aç", hesaplar, filtre kararı

**Files:**
- Create: `src/shared/Policy.h`, `src/shared/Policy.cpp`, `src/shared/UsbKeyDetail.h`
- Modify: `src/shared/UsbKey.cpp` (`CreatePrivateKey`, `HmacSha256`, `DeriveKey`, `IsSidString`, `OpenPolicy`, `HrFromLsa` anonim namespace'ten `usbkey::detail`'e taşınır, davranış aynı), testler, CI, iki vcxproj (`netapi32.lib`)

**Interfaces — Produces:**
```cpp
namespace policy {
  enum class Mode : DWORD { UsbOnly = 0, PasswordAndStick = 1 };
  Mode GetMode();                       // değer yok/okunamaz → UsbOnly
  HRESULT SetMode(Mode m);
  struct UserState { bool fDrillStick, fDrillTotp, fMonthly; ULONGLONG ftLastTotpLogon, ftSnoozed; };
  HRESULT GetUserState(PCWSTR pszSid, UserState* p);   // yoksa hepsi 0
  HRESULT MarkStickLogon(PCWSTR pszSid);
  HRESULT MarkTotpLogon(PCWSTR pszSid, ULONGLONG ftNow);
  HRESULT SetMonthly(PCWSTR pszSid, bool fOn);
  HRESULT Snooze(PCWSTR pszSid, ULONGLONG ftNow);
  HRESULT DeleteUserState(PCWSTR pszSid);
  bool IsMonthlyDue(const UserState& s, ULONGLONG ftNow);   // fMonthly && now - max(ftLastTotpLogon, ftSnoozed) > 30 gün
  constexpr ULONGLONG kOpenOnceFt = 10ull * 60 * 10000000;  // 10 dk
  HRESULT SetOpenOnce(ULONGLONG ftNow); HRESULT ClearOpenOnce(); bool IsOpenOnceActive(ULONGLONG ftNow);
  struct Account { WCHAR szSid[usbkey::kMaxSidChars]; WCHAR szName[DNLEN + UNLEN + 2]; };
  DWORD ListSignInAccounts(Account* p, DWORD cMax);   // etkin yerel kullanıcılar; RID 501, 503, 504 hariç; devre dışı hariç
  struct FilterInputs { Mode mode; bool fCoveredScenario, fRemote, fAllAccountsReady, fAllDrillsDone, fOpenOnce, fError; };
  enum class FilterAction { ShowAll, OnlyStickIn, StickInAndPassword };
  FilterAction Decide(const FilterInputs& in);
  void ApplyAction(FilterAction a, const GUID& stickIn, const GUID& password,
                   const GUID* rgclsid, BOOL* rgbAllow, DWORD c);  // ShowAll'da rgbAllow'a dokunmaz
}
```
Kayıt düzeni: `HKLM\SOFTWARE\StickIn\TwoFactor` (yalnız SY/BA, `CreatePrivateKey`) altında `Mode` (DWORD) ve
`OpenOnceUntil` (QWORD FILETIME). Kullanıcı durumu `...\TwoFactor\Users\<SID>` altında: `DrillStick`, `DrillTotp`,
`Monthly` (DWORD), `LastTotpLogon`, `Snoozed` (QWORD).

- [ ] **Step 1: Testleri yaz** (`TestPolicy`):
  - `Decide`: `mode=UsbOnly` → ShowAll. `fRemote` → ShowAll. `!fCoveredScenario` → ShowAll. `fError` → ShowAll. `!fAllAccountsReady` → ShowAll. `!fAllDrillsDone` → ShowAll. Hepsi hazır → OnlyStickIn. Hepsi hazır + `fOpenOnce` → StickInAndPassword.
  - `ApplyAction(OnlyStickIn)`: 3 CLSID'lik listede yalnız StickIn TRUE. `StickInAndPassword`: StickIn ve parola TRUE, PIN FALSE. `ShowAll`: giriş dizisi değişmez.
  - `SetMode(PasswordAndStick)` → `GetMode` döner; testin sonunda `UsbOnly` geri yazılır.
  - `MarkStickLogon` + `MarkTotpLogon` → `GetUserState` iki bayrağı da gösterir. `DeleteUserState` → sıfırlar.
  - `IsMonthlyDue`: kapalıyken false. Açık, son giriş 31 gün önce → true, 29 gün → false. Erteleme 1 gün önce → false.
  - `SetOpenOnce(t)`: `IsOpenOnceActive(t + 9 dk)` true, `t + 11 dk` false. `ClearOpenOnce` → false.
  - `ListSignInAccounts` geçici test kullanıcısını içerir. `NetUserSetInfo` ile devre dışı bırakılınca içermez (sonra yeniden etkinleştir).
- [ ] **Step 2:** Testlerin başarısız olduğunu doğrula.
- [ ] **Step 3:** `Policy.cpp`'yi yaz. `UsbKeyDetail.h` taşımasını yap. Mevcut 40 test değişmeden geçmeli.
- [ ] **Step 4:** Testler geçer.
- [ ] **Step 5:** Commit: `2FA politika durumu ve filtre kararı`.

### Task 4: 2FA kayıtları: bellek doğrulayıcısı ve TOTP gizli anahtarı (LSA)

**Files:**
- Create: `src/shared/TwoFactor.h`, `src/shared/TwoFactor.cpp`
- Modify: `src/shared/UsbKey.h` (yeni HRESULT'lar), testler, CI, vcxproj'lar

**Interfaces — Consumes:** `usbkey::detail::{DeriveKey, HmacSha256, OpenPolicy, CreatePrivateKey, IsSidString}`,
`totp::{Verify, BackoffSeconds, kSecretBytes}`, `policy::DeleteUserState`.

**Produces:**
```cpp
namespace usbkey {   // UsbKey.h
  constexpr HRESULT E_TOTP_WRONG = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0209);
  constexpr HRESULT E_TOTP_WAIT  = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x020A);
  constexpr HRESULT E_USBKEY_TOO_MANY = MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x020B);
}
namespace twofactor {
  constexpr DWORD kMaxSticks = 4;
  HRESULT AddStick(const usbkey::KeyFile& key, PCWSTR pszSerial);   // aynı kayıt kimliği varsa günceller; 5. bellek E_USBKEY_TOO_MANY
  HRESULT RemoveSticks(PCWSTR pszSid);
  DWORD   CountSticks(PCWSTR pszSid);
  HRESULT CheckStickFrom(PCWSTR pszSid, const usbkey::UsbDrive* p, DWORD c);  // S_OK | E_USBKEY_NO_DEVICE | _MISMATCH | _NOT_ENROLLED | _BAD_FILE
  HRESULT CheckStick(PCWSTR pszSid);
  HRESULT CheckStickOnDrives(PCWSTR pszSid, DWORD dwDriveMask);
  HRESULT StoreTotpSecret(PCWSTR pszSid, const BYTE* p, DWORD cb);  // sayaçları sıfırlar
  bool    HasTotp(PCWSTR pszSid);
  // S_OK (son adım kaydedilir, sayaç sıfırlanır) | E_TOTP_WRONG (sayaç +1) | E_TOTP_WAIT (*pdwWait sn; kod denenmez)
  HRESULT CheckTotp(PCWSTR pszSid, DWORD dwCode, ULONGLONG ftNow, DWORD* pdwWaitSeconds);
  bool    IsUserReady(PCWSTR pszSid);    // CountSticks ≥ 1 && HasTotp
  HRESULT DeleteUser(PCWSTR pszSid);     // bellekler + TOTP + policy::DeleteUserState
  HRESULT DeleteAllPasswordRecords();    // mod açılırken: Enrolled listesindeki her SID için usbkey::DeleteRecord
}
```
Saklama:
- `L$StickIn2FA_<SID>`: `{u32 version=1, u32 count, count × {recordId[16], V[32]}}`. `V = HMAC-SHA256(K, "StickIn 2FA verify")`, `K = DeriveKey(key, serial)`. `recordId = SHA256(token)`'ın ilk 16 baytı. Karşılaştırma sabit sürede.
- `L$StickInTotp_<SID>`: `{u32 version=1, secret[20]}`.
- Sayaçlar `...\TwoFactor\Users\<SID>` altında `TotpFailures` (DWORD), `TotpLastFailure`, `TotpLastStep` (QWORD).

- [ ] **Step 1: Testleri yaz** (`TestTwoFactor`, mevcut sahte bellek klasörleri ve geçici kullanıcıyla):
  - A klasörü (seri `SERIALA`) ile `AddStick` → `CheckStickFrom([A])` S_OK. Anahtar dosyası B'ye (seri `SERIALB`) kopyalanınca `CheckStickFrom([B])` E_USBKEY_MISMATCH.
  - B için yeni anahtar + `AddStick` → A ve B ayrı ayrı S_OK, `CountSticks` 2. 5. bellek E_USBKEY_TOO_MANY.
  - Kaydı olmayan SID → E_USBKEY_NOT_ENROLLED. Başka SID'nin anahtarı → E_USBKEY_MISMATCH ya da OTHER_USER, ama asla S_OK değil.
  - Sadece-USB kaydı (`StoreRecord`) olan bellek 2FA kaydı yokken S_OK vermez.
  - `StoreTotpSecret(RFC anahtarı)`, ft = T 59 → `CheckTotp(287082)` S_OK. Aynı kod tekrar → E_TOTP_WRONG. 5 yanlış kod → 6. çağrıda doğru kod bile E_TOTP_WAIT ve `wait` = 30. ft + 31 sn ile doğru kod S_OK.
  - `IsUserReady` yalnız bellek + TOTP birlikteyken true. `DeleteUser` → false ve LSA kayıtları yok.
- [ ] **Step 2:** Testlerin başarısız olduğunu doğrula.
- [ ] **Step 3:** `TwoFactor.cpp`'yi yaz.
- [ ] **Step 4:** Testler geçer.
- [ ] **Step 5:** Commit: `2FA kayıtları: bellek doğrulayıcısı ve TOTP`.

### Task 5: Filtre COM nesnesi, kayıt, kurulum ve kaldırma

**Files:**
- Create: `src/provider/StickInFilter.h`, `src/provider/StickInFilter.cpp`
- Modify: `guid.h` (`CLSID_StickInFilter` = `{9ac994a0-dddf-495a-ba14-b35a5cd1919c}`), `Dll.cpp` (fabrika her iki CLSID), `register.reg`, `Unregister.reg`, `setup/install.ps1`, `setup/uninstall.ps1`, `src/shared/Messages.mc` (113), `build.yml` (mesaj listesi), vcxproj

**Interfaces — Consumes:** `policy::{GetMode, Decide, ApplyAction, ListSignInAccounts, IsOpenOnceActive, GetUserState}`,
`twofactor::IsUserReady`.

**Produces:** `StickInFilter_CreateInstance(REFIID, void**)`. Olay 113 `MSG_FILTER_UNENROLLED` (uyarı, %1 = hesap adı):
TR "%1 hesabının parola + bellek kaydı yok; Windows'un giriş seçenekleri açık bırakıldı.", EN "%1 has no password +
stick record; Windows' sign-in options were left visible."

- [ ] **Step 1:** `Filter` yazılır: `FilterInputs` toplanır (`fRemote` için sağlayıcıdaki `IsRemoteSession` `helpers`'a taşınır). Her `IsUserReady`/`GetUserState` çağrısı `ListSignInAccounts` sonucunun hepsi üzerinden yapılır. Sonra `Decide` ve `ApplyAction`. Herhangi bir HRESULT hatası `fError` olur. `UpdateRemoteCredential` E_NOTIMPL döner. Olay 113 yalnız `Mode`=1 iken ve LogonUI oturumu başına bir kez yazılır.
- [ ] **Step 2:** Kayıt: `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Provider Filters\{9ac994a0-...}` ve `HKLM\SOFTWARE\Classes\CLSID\{9ac994a0-...}\InprocServer32` (aynı DLL, Apartment). Task 1 (c) gerektirdiyse SafeBoot anahtarları da eklenir. `install.ps1` ekler. `uninstall.ps1` filtre anahtarlarını, `HKLM\SOFTWARE\StickIn\TwoFactor` ağacını ve `L$StickIn2FA_*` / `L$StickInTotp_*` kayıtlarını siler. Silme işi için `StickInKey.exe --remove-all` genişletilir: Enrolled listesi ve `TwoFactor\Users` altındaki her SID için `twofactor::DeleteUser`.
- [ ] **Step 3:** CI yeşil, mesaj kontrolü 113'ü iki dilde buluyor.
- [ ] **Step 4: VM** (`win11-cp-test`, snapshot `twofactor-oncesi`): kur. `Mode` yokken Windows kutucukları görünür (ShowAll). Elle `Mode`=1 yapılıp kimse hazır değilken yine görünür ve olay 113 yazılır. Kaldırma bütün anahtarları siliyor.
- [ ] **Step 5:** Commit: `2FA filtresi ve kaydı`.

### Task 6: Tool etkileşim katmanı ve QR

**Files:**
- Create: `src/tool/Tui.h`, `src/tool/Tui.cpp`, `third_party/qrcodegen/qrcodegen.hpp`, `third_party/qrcodegen/qrcodegen.cpp` (Nayuki, MIT, değiştirilmeden), `src/tool/QrText.h`, `src/tool/QrText.cpp`
- Modify: `THIRD-PARTY-NOTICES.txt`, `StickInKey.vcxproj(.filters)`, `build.yml` (test derlemesine `QrText.cpp` + qrcodegen), testler

**Interfaces — Produces:**
```cpp
namespace tui {
  void Init();                                   // ENABLE_VIRTUAL_TERMINAL_PROCESSING; yoksa renksiz düz çıktı
  int  Menu(PCWSTR pszTitle, const PCWSTR* rgItems, int cItems, int iDefault);   // ↑/↓/Enter, rakam kısayolu, Esc → -1
  bool Confirm(PCWSTR pszQuestion, bool fDefault);                               // ←/→ ya da E/H, Y/N
  void Ok(PCWSTR), Warn(PCWSTR), Error(PCWSTR), Step(PCWSTR);                    // yeşil / sarı / kırmızı / camgöbeği
  bool ReadLine(PWSTR psz, DWORD cch, bool fSecret);
}
std::wstring QrToText(const std::string& utf8Text);  // yarım blok karakterlerle (▀▄█ ve boşluk), 4 modül sessiz kenar, ECC Medium
```
Girdi borulanınca (`GetConsoleMode` başarısız) `Menu` ve `Confirm` satır okumaya düşer, böylece VM'deki `ssh -tt` ile
sürme ve borulu cevaplar çalışmaya devam eder.

- [ ] **Step 1: Test:** `QrToText("otpauth://totp/x?secret=GEZDGNBV")` boş değil. Her satırın genişliği eşit ve (modül sayısı + 8). Satır sayısı = tavan((modül + 8) / 2).
- [ ] **Step 2:** Testin başarısız olduğunu doğrula.
- [ ] **Step 3:** Yaz. Mevcut ana menü `tui::Menu`'ya geçirilir (seçenekler ve davranış aynı, `[1] [2] [3]` rakamları kısayol olarak kalır).
- [ ] **Step 4:** CI geçer. VM: tool konsolda ok tuşlarıyla, `ssh -tt` borusuyla da rakamlarla çalışıyor.
- [ ] **Step 5:** Commit: `Tool: etkileşim katmanı ve QR`.

### Task 7: Tool: 2FA ekranları, disk şifreleme kontrolü, tatbikat sihirbazı

**Files:**
- Create: `src/tool/TwoFactorScreens.cpp`, `src/tool/TwoFactorScreens.h`, `src/tool/DiskEncryption.cpp`, `src/tool/DiskEncryption.h`
- Modify: `StickInKey.cpp` (ana menüye "[4] Parola + bellek modu"; `Mode`=1 iken "[1] USB anahtar oluştur" sadece-USB kaydı yazmaz, 2FA ekranına yönlendirir), `Messages.mc` (202 `MSG_MODE_CHANGED`), `build.yml`, vcxproj (`wbemuuid.lib`)

**Interfaces — Consumes:** `twofactor::*`, `policy::*`, `totp::{OtpAuthUri, Base32Encode, ParseCode, Verify, kSecretBytes}`, `tui::*`, `QrToText`.

**Produces:** `HRESULT diskcrypt::IsSystemDriveProtected(bool* pf)`: WMI `ROOT\CIMV2\Security\MicrosoftVolumeEncryption`, `Win32_EncryptableVolume WHERE DriveLetter='<%SystemDrive%>'`, `GetProtectionStatus` → 1. `int TwoFactorMenu()`.

Alt menü ve davranış:
1. **Durum:** mod; her `ListSignInAccounts` hesabı için bellek sayısı, TOTP var/yok, tatbikat adımları, aylık tatbikat; BitLocker durumu (mod açıkken kapalıysa uyarı).
2. **Bellek ekle:** hesap seçilir, parolası `LogonUserW` ile doğrulanır (boş parola reddedilir: "Parolası olmayan hesap bu modu kullanamaz"), bellek seçilir (mevcut sürücü seçimi ve kart okuyucu uyarısı), `usbkey::NewKey` → `WriteKeyFileTemp` → `twofactor::AddStick` → `CommitKeyFile`, ardından `CheckStickFrom` ile kendi kendini dener. Mevcut `winlogin.key` bir başka kaydı taşıyorsa üzerine yazmadan önce onay istenir.
3. **TOTP kur:** 20 bayt `BCryptGenRandom`. `QrToText(OtpAuthUri(COMPUTER\user))` ve base32 metni gösterilir. Uygulamadan gelen kod `totp::Verify` ile doğrulanana kadar `StoreTotpSecret` çağrılmaz (3 deneme). Ekran temizlenir (`\x1b[2J`).
4. **Modu aç:**
   - `IsSystemDriveProtected` false ise reddedilir. Hata dönerse de reddedilir ve hata kodu gösterilir. (Kontrol VM'de yanlış ret verirse kullanıcının talimatıyla şart kaldırılır ve yerine yalnız uyarı gelir. Bu durum commit mesajında ve README'de yazılır.)
   - `IsUserReady` olmayan her hesap adıyla listelenir ve mod açılmaz.
   - Uygunsa onaydan sonra sırayla: `twofactor::DeleteAllPasswordRecords`, `SetMode(PasswordAndStick)`, her hesap için tatbikat bayrakları sıfırlanır, olay 202. Sonra sihirbaza geçilir.
5. **Tatbikat sihirbazı:** her hesap için iki adım. "Win+L'ye basın, parolanızı yazıp bellekle girin, sonra bu pencereye dönün" → `GetUserState`'te `fDrillStick` görülene kadar Enter ile yeniden bakılır. Ardından "Belleği çıkarın, Win+L, 'Belleğim yanımda değil', parola + kod". Hepsi tamamlanınca "Filtre şimdi açık: Windows'un parola ve PIN girişleri gizlendi." Tool kapatılıp açılınca kalan adım gösterilir.
6. **Aylık tatbikat:** hesap başına aç/kapat.
7. **Modu kapat:** onay → `SetMode(UsbOnly)`, olay 202, "Sadece-USB modu için anahtarları yeniden oluşturun ([1])". 2FA kayıtları silinmez, ancak sorulursa silinir.
8. **Hesabın 2FA kaydını sil:** `twofactor::DeleteUser`. Mod açıksa önce bu hesap kayıtsız kalacağı için filtrenin açık kalacağı söylenir.

- [ ] **Step 1:** `DiskEncryption.cpp` ve `TwoFactorScreens.cpp`'yi yaz. Bu katman etkileşimli olduğu için birim testi yok. Mantık Task 2-4'teki test edilmiş fonksiyonlarda.
- [ ] **Step 2:** CI yeşil, olay 202 iki dilde.
- [ ] **Step 3: VM, BitLocker kapalı:** "Modu aç" reddediyor. BitLocker'ı aç (vTPM ile; önce snapshot `bitlocker-oncesi`, kurtarma anahtarını VM dışına kaydet). "Modu aç" bu kez `deneme` hazır, `claude` hazır değil diye reddediyor ve adı gösteriyor. İkisi de hazır olunca açılıyor ve sihirbaz ilk adımı gösteriyor (adımların tamamlanması kutucuk görevlerinden sonra, Task 9'da denenir). TOTP kaydı gerçek bir authenticator uygulamasıyla (telefon) yapılıyor. QR terminalde okunuyor.
  - `IsSystemDriveProtected` yanlış ret veriyorsa kullanıcının talimatı uygulanır (şart → uyarı).
- [ ] **Step 4:** Commit: `Tool: 2FA ekranları ve tatbikat sihirbazı`.

### Task 8: Kutucuk, 2FA modunda: parola + bellek ile giriş

**Files:**
- Create: `src/shared/TileLogic.h` (yalnız başlık, COM'suz, testlerin de kullandığı saf kararlar)
- Modify: `src/provider/common.h`, `StickInCredential.{h,cpp}`, `StickInProvider.cpp`, `src/provider/helpers.cpp` (mesajlar), `Messages.mc` (106, 107), `build.yml`, testler

**Interfaces — Produces:**
```cpp
// common.h: SFI_SUBMIT_BUTTON'dan önce eklenir
SFI_PASSWORD (CPFT_PASSWORD_TEXT, "Password"), SFI_TOTP (CPFT_EDIT_TEXT, "Code"),
SFI_TOGGLE_LINK (CPFT_COMMAND_LINK), SFI_FORGOT_LINK (CPFT_COMMAND_LINK), SFI_SKIP_LINK (CPFT_COMMAND_LINK)
// Sadece-USB modunda hepsi CPFS_HIDDEN. 2FA modunda SFI_PASSWORD görünür ve odaklı, gönder düğmesi onun yanında.
namespace tile {
  enum class Msg { None, StickOrPassword, CodeOrPassword, Wait, PasswordMustChange, OpenOnce, DrillDue };
  struct SubmitIn { bool fRecovery; HRESULT hrStick; HRESULT hrTotp; bool fPasswordEmpty; };
  struct SubmitOut { bool fSend; Msg msg; };
  SubmitOut OnSubmit(const SubmitIn& in);   // fSend yalnız (!recovery && hrStick==S_OK) || (recovery && hrTotp==S_OK), parola boş değilse
  struct ResultOut { Msg msg; bool fMarkStickDrill, fMarkTotpDrill, fSetOpenOnce; };
  ResultOut OnResult(bool fRecovery, NTSTATUS st, NTSTATUS sub);
    // SUCCESS → işaretler; LOGON_FAILURE/WRONG_PASSWORD → StickOrPassword|CodeOrPassword;
    // PASSWORD_EXPIRED / PASSWORD_MUST_CHANGE → PasswordMustChange + fSetOpenOnce; diğerleri → None (mevcut FailureMessage)
}
```
`CStickInCredential::Initialize` bir `policy::Mode` parametresi daha alır. Sağlayıcı modu `SetUsageScenario`'da bir
kez okur. Olaylar: 106 `MSG_2FA_LOGON` (bilgi, "%1 parola ve USB bellekle oturum açtı."), 107 `MSG_2FA_STICK_REJECTED`
(uyarı, "%1 için bellek doğrulanamadı; parola Windows'a gönderilmedi."), EN karşılıkları.

- [ ] **Step 1: Testleri yaz** (`TestTileLogic`):
  - `OnSubmit`: bellek NO_DEVICE / MISMATCH / NOT_ENROLLED → `fSend=false` ve `StickOrPassword` (üçünde de aynı mesaj). Bellek S_OK + boş parola → gönderilmez. Bellek S_OK + parola → gönderilir.
  - `OnResult`: `STATUS_LOGON_FAILURE` ve `STATUS_WRONG_PASSWORD` → `StickOrPassword`. SUCCESS → `fMarkStickDrill`. `STATUS_PASSWORD_EXPIRED` → `fSetOpenOnce` + `PasswordMustChange`. `STATUS_ACCOUNT_LOCKED_OUT` → `None`.
- [ ] **Step 2:** Testlerin başarısız olduğunu doğrula.
- [ ] **Step 3:** Yaz.
  - `GetSerialization`: bellek **o anda** `twofactor::CheckStick` ile kontrol edilir, izleyicinin önbelleği kullanılmaz. Karar `tile::OnSubmit`. Gönderilmeyen her durumda parola alanı `SecureZeroMemory` ile silinir ve `SetFieldString` ile boşaltılır.
  - Paketleme mevcut yolla yapılır (yerel / `MicrosoftAccount\`).
  - `ReportResult` → `tile::OnResult`, bayrakları `policy::Mark*` ve `policy::SetOpenOnce` uygular. Bu modda `BlockRecord` yok.
  - Bu modda `SetSelected` otomatik giriş istemez, `RequestAutoLogon` çağrılmaz.
  - `SetDeselected` parola ve kod alanlarını siler.
  - Sadece-USB dalı satır satır aynı kalır.
- [ ] **Step 4:** Testler ve CI geçer.
- [ ] **Step 5: VM** (Task 7'nin tool'uyla: `deneme` için bellek A NTFS ve yedek bellek B FAT, TOTP, mod açık; tatbikat bitmediği için Windows kutucukları da görünür):
  - doğru parola + bellek → giriş.
  - yanlış parola + bellek → "USB bellek veya parola hatalı".
  - doğru parola + bellek yok → aynı mesaj, Güvenlik günlüğünde 4625 **yok**.
  - parola yazıldıktan sonra bellek çıkarılıp gönder'e basılırsa → mesaj, 4625 yok.
  - `claude` (Microsoft hesabı) ile giriş.
  - FAT ve NTFS bellek.
- [ ] **Step 6:** Commit: `Kutucuk: parola + bellek ile giriş`.

### Task 9: Kutucuk: TOTP ile kurtarma, "Parolamı unuttum", parola süresi, aylık tatbikat

**Files:** `StickInCredential.{h,cpp}`, `src/shared/TileLogic.h`, `helpers.cpp` (metinler), `Messages.mc` (108-112), `build.yml`, testler

**Interfaces — Consumes:** `twofactor::CheckTotp`, `totp::{ParseCode, UnixSeconds}`, `policy::{SetOpenOnce, ClearOpenOnce, IsMonthlyDue, Snooze, MarkTotpLogon}`.

Metinler (TR / EN):
- Geçiş bağlantısı: "Belleğim yanımda değil" / "I don't have my stick" ↔ "Bellekle gir" / "Sign in with the stick".
- "Parolamı unuttum" / "I forgot my password".
- Bekleme: "Çok fazla yanlış kod. %u sn sonra tekrar deneyin." / "Too many wrong codes. Try again in %u s."
- Açık: "Windows'un parola girişi 10 dakika açık. <Task 1 adımı>" / "Windows' password sign-in is open for 10 minutes. <step>".
- Parola süresi: "Parolanızın değişmesi gerekiyor. Windows'un parola girişi 10 dakika açık." / "Your password must be changed. Windows' password sign-in is open for 10 minutes."
- Tatbikat: "Tatbikat zamanı: bu sefer belleksiz, kodla girin" / "Drill time: sign in with the code this time, without the stick". Bağlantı: "Atla" / "Skip".

Olaylar: 108 `MSG_TOTP_LOGON` (bilgi), 109 `MSG_TOTP_REJECTED` (uyarı), 110 `MSG_TOTP_LOCKED` (uyarı, %2 = saniye), 111 `MSG_OPEN_ONCE` (uyarı, %2 = "bellek" | "kod" | "parola süresi"), 112 `MSG_DRILL_DONE` (bilgi).

- [ ] **Step 1: Testleri yaz:**
  - `OnSubmit(recovery)`: TOTP E_TOTP_WRONG → `fSend=false` + `CodeOrPassword`. E_TOTP_WAIT → `Wait`. S_OK + parola → gönderilir.
  - `OnResult(recovery, SUCCESS)` → `fMarkTotpDrill`.
- [ ] **Step 2:** Testlerin başarısız olduğunu doğrula.
- [ ] **Step 3:** Yaz.
  - Geçiş bağlantısı `SFI_TOTP`'yi gösterir/gizler. Gönder düğmesinin yanı değişir.
  - "Parolamı unuttum": takılı bellek `CheckStick` S_OK ise **ya da** `SFI_TOTP`'deki kod `CheckTotp` S_OK ise `policy::SetOpenOnce` ve olay 111. Değilse `CodeOrPassword` (TOTP deneme sayacına sayılır). Sonra Task 1'de ölçülen yolla Windows'un parola kutucuğu getirilir.
  - Başarılı her StickIn girişi `ClearOpenOnce` yapar.
  - `IsMonthlyDue` ise kutucuk açılışta tatbikat metnini ve `SFI_SKIP_LINK`'i gösterir, kurtarma görünümüne geçer. "Atla" `Snooze` yapar ve normal görünüme döner.
  - TOTP alanı da `SecureZeroMemory` ile silinir.
- [ ] **Step 4:** Testler ve CI geçer.
- [ ] **Step 5: VM:**
  - Bellek yokken parola + doğru kod → giriş.
  - Aynı kod ikinci kez → ret.
  - 5 yanlış kod → bekleme metni.
  - "Parolamı unuttum" (bellekle ve kodla) → Windows parola kutucuğu ve "Parolayı sıfırla" görünür, PIN görünmez. 10 dk sonra yine gizli.
  - `net user deneme /logonpasswordchg:yes` → parola + bellek → değiştirme yolu açılır ve parola değiştirilebilir.
  - Task 7'deki sihirbaz iki adımı da tamamlıyor, ardından Windows kutucukları gizleniyor.
  - `LastTotpLogon`'u 31 gün geriye yaz → tatbikat metni. "Atla" → bir sonraki kilitte metin yok.
- [ ] **Step 6:** Commit: `Kutucuk: TOTP kurtarma, parolamı unuttum, tatbikat`.

### Task 10: CI ağ kontrolü, README ve TODO

**Files:** `.github/workflows/build.yml`, `README.md`, `SECURITY.md` (gerekirse), `TODO.md`

- [ ] **Step 1:** CI'a `Check mitigations`'ın yanına `Check no network imports` adımı (Release) eklenir: `dumpbin /nologo /imports` çıktısında `ws2_32|winhttp|wininet|urlmon|dnsapi|iphlpapi|webservices` (büyük/küçük harf duyarsız) görünürse hata. Adım önce geçici olarak `ws2_32.lib` bağlanmış bir yerel denemeyle kırıldığını gösterir (commit'e girmez), sonra yeşil.
- [ ] **Step 2:** README:
  - "Parola + bellek modu" bölümü: ne yapar, kurulum adımları, tatbikat, aylık tatbikat, kurtarma (TOTP, yedek bellek, parolamı unuttum, WinRE'den `HKLM\SOFTWARE\StickIn\TwoFactor\Mode` silme komutu — `reg load` ile çevrimdışı hive), BitLocker şartı.
  - "StickIn ağa çıkmaz" bölümü: CI kontrolü ve `dumpbin /imports` ile kullanıcının kendi doğrulaması (Visual Studio Build Tools gerektirdiğini söyle).
  - Tehdit modeline yeni mod: korur / korumaz (RDP, ağ paylaşımı, `runas`, UAC istemleri, Microsoft hesabı web girişi; bellek kopyalanabilir; BitLocker yoksa WinRE).
  - Güvenli Mod sonucu (Task 1).
- [ ] **Step 3:** TODO: Proje 1 maddeleri işaretlenir, VM sonuçları tarih ile yazılır. Madde 6'daki "yeni sürüm var" kontrolü ağ sözü yüzünden kaldırılır (kullanıcı onayıyla; tasarım konuşmasında açık kalmıştı, sor).
- [ ] **Step 4:** Commit: `CI ağ import kontrolü; README ve TODO: 2FA modu`.

### Task 11: VM kabul turu (bütün senaryolar, temiz kurulumdan)

- [ ] **Step 1:** `bitlocker-oncesi`'nden sonraki temiz durumdan CI paketini `Install.cmd` ile kur. Tool ile iki hesabı (`deneme`: bellek A NTFS + yedek bellek B FAT; `claude`: Microsoft hesabı) kaydet, modu aç, tatbikatı bitir.
- [ ] **Step 2:** Senaryolar, her biri için `trace.log` ve olay günlüğü kaydıyla:
  - kilit/aç, soğuk açılış, hazırda bekleme sonrası
  - yedek bellekle giriş
  - TOTP kurtarma
  - parolamı unuttum (bellek ve kod)
  - süresi dolmuş parola
  - yeni yerel hesap eklenince filtrenin açılması ve olay 113
  - Güvenli Mod (Task 1 sonucuna göre)
  - `StickIn.dll` yeniden adlandırılınca Windows yollarının dönmesi
  - RDP'nin (açıp) parola ile hâlâ çalışması ve filtrenin uzak oturumda hiçbir şeyi gizlememesi
  - modu kapatma
  - kaldırma ve kaldırmadan sonra hiçbir StickIn anahtarının ya da LSA kaydının kalmaması
  - README'deki WinRE kurtarma komutu
- [ ] **Step 3:** Sonuçları TODO'ya yaz ve commit et: `TODO: 2FA modu VM kabul sonuçları`.
