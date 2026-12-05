# USB Credential Provider: Review ve TODO

Review tarihi: 2026-12-05. Kapsam: `CredentialProvider2/CredentialProvider/cpp/*` ve `ProvisioningTool/ProvisioningTool/ProvisioningTool.cpp`.
Kod derlenmedi, çalıştırılmadı (Linux makinede inceleme). Bulgular kod okumaya dayalıdır. "Doğrula" notu olanlar Windows'ta test edilmeli.

Öncelik: **P0** = güvenlik / LogonUI çökmesi riski, **P1** = gerçek bug, **P2** = sağlamlık, **P3** = temizlik.

---

## P0: Güvenlik

- [ ] **USB takılıyken kilit ekranı anında açılıyor.** `CSampleProvider::GetCredentialCount` (`CSampleProvider.cpp:224`) USB takılıysa `CPUS_UNLOCK_WORKSTATION` için de `*pbAutoLogonWithDefault = TRUE` döndürüyor. USB laptopta unutulursa Win+L hiçbir şey kilitlemez; oturum kapatınca da anında tekrar girilir.
  - Öneri: autologon'u sadece "USB, kilit ekranı açıldıktan **sonra** takıldı" geçişinde ver. `Advise` anındaki durumu kaydet, worker thread `false -> true` geçişinde bir bayrak set etsin, `GetCredentialCount` sadece o bayrak varsa autologon versin ve bayrağı tüketsin.

- [ ] **Anahtar dosyası kopyalanabilir, cihaza bağlı değil.** `FindAuthKeyFile` (`USBAuthHelper.cpp:31`) herhangi bir removable sürücüde `winlogin.key` görmesi yeterli. USB'ye kısa süre erişen biri dosyayı başka bir flash'a kopyalayıp aynı laptopa girebilir.
  - Öneri: provisioning sırasında USB'nin donanım seri numarasını (veya en azından volume serial, `GetVolumeInformation`) DPAPI entropy'sine ya da blob içine koy; okurken eşleşmeyi kontrol et.

- [ ] **`CRYPTPROTECT_LOCAL_MACHINE` + entropy yok.** `ProvisioningTool.cpp` `CryptProtectData(..., NULL entropy, ..., CRYPTPROTECT_LOCAL_MACHINE)`. Bu makinede çalışan **her** process (standart kullanıcı dahil) blob'u `CryptUnprotectData` ile çözüp kullanıcının gerçek Windows parolasını düz metin alabilir. Microsoft hesabıysa bu, MS hesap parolası demek.
  - Öneri: en az uygulamaya özel `pOptionalEntropy` ekle (tek başına güçlü koruma değil ama rastgele process'lerin çözmesini zorlaştırır). Daha iyisi: parolayı USB'de değil, makinede LSA private data (`LsaStorePrivateData`, sadece SYSTEM okur) içinde tut; USB'de sadece rastgele bir token olsun, provider token'ı doğrulayınca LSA'dan parolayı alsın. Böylece USB çalınsa/kopyalansa bile parola sızmaz.

- [ ] **Hedef kullanıcı filtresi devre dışı.** `IsTargetUser` (`CSampleProvider.cpp:18`) her zaman `true`; `_EnumerateCredentials` ilk kullanıcıda `break` ediyor (`CSampleProvider.cpp:336`). Tek kullanıcılı laptopta çalışıyor, ama ikinci hesap (misafir, aile, test) eklenince tile yanlış kullanıcıya bağlanabilir ve USB parolası yanlış hesaba denenir.
  - Öneri: provisioning tool kullanıcı SID'ini kaydetsin (registry `HKLM\SOFTWARE\USBLogin\TargetSid` veya blob içinde), provider SID ile eşleştirsin. Kullanıcı adı yerine SID kullan (rename'e dayanıklı).

- [ ] **Parola değişince hesap kilitlenme riski (doğrula).** Parola değişirse USB'deki eski parola autologon ile tekrar tekrar denenebilir; lockout policy açıksa hesap kilitlenir. `ReportResult` başarısızlıkta sadece mesaj gösteriyor.
  - Öneri: `ReportResult` içinde `STATUS_LOGON_FAILURE` gelince bir "son deneme başarısız" bayrağı set et, bir sonraki `GetCredentialCount`'ta autologon verme; USB çıkarılıp takılana kadar bekle.

- [ ] **Microsoft'un örnek CLSID'si kullanılıyor.** `guid.h`: `5fd3d285-0dd9-4362-8855-e0abaacd4af6` = Microsoft SampleV2CredentialProvider GUID'i. Başka bir örnek provider kurulursa çakışır.
  - Öneri: yeni GUID üret (`uuidgen`), `guid.h`, `register.reg`, `Unregister.reg` güncelle.

## P0: LogonUI çökme riski (thread / yaşam döngüsü)

- [ ] **Worker thread provider silindikten sonra çalışabilir (use-after-free).** `~CSampleProvider` (`CSampleProvider.cpp:66`) thread'i 1000 ms, `UnAdvise` 2000 ms bekliyor; timeout olursa yine de handle kapatılıyor, `_pCredProvEvents` release ediliyor ve nesne siliniyor. `IsUsbAuthDevicePresent` yavaş / uyuyan bir sürücüde (kart okuyucu, ağır USB) bu süreyi aşabilir. Sonra thread `this` ve `_pCredProvEvents` üzerinden erişir, LogonUI çöker.
  - Öneri: `WaitForSingleObject(_hThread, INFINITE)` kullan (thread zaten 500 ms'de bir stop event'e bakıyor) veya thread başlarken provider'a `AddRef`, çıkarken `Release` yap.
- [ ] **`Advise` iki kez çağrılırsa eski thread ve event sızar.** `CSampleProvider.cpp:127` mevcut `_hThread` kontrolü yapmadan yenisini oluşturuyor; eski thread ölü event'e bakarak sonsuza kadar döner.
  - Öneri: `Advise` başında mevcut thread'i durdur (UnAdvise'daki kodu ortak `_StopWorker()` fonksiyonuna taşı).
- [ ] **`CreateEvent` / `CreateThread` dönüşleri kontrol edilmiyor** (`CSampleProvider.cpp:127-128`). Event NULL ise `WaitForSingleObject(NULL, 500)` hemen `WAIT_FAILED` döner, thread sessizce biter; sorun değil ama hata görünmez. HRESULT döndür.
- [ ] **`_pCredProvEvents` thread ile ana thread arasında senkronizasyonsuz paylaşılıyor.** Yukarıdaki düzeltme (thread'i tam bekleyip sonra release) bunu da çözer.

## P1: Bug'lar

- [ ] **`GetCredentialAt` null kontrolü yok.** `CSampleProvider.cpp:241` `_pCredential` NULL iken `dwIndex == 0` gelirse null deref. Count 0 döndüğü için normalde çağrılmaz, ama savunmacı kontrol ekle.
- [ ] **`GetSerialization` sessiz başarısızlık (MS hesabı yolu).** `CSampleCredential.cpp:591`: ilk `CredPackAuthenticationBuffer` `ERROR_INSUFFICIENT_BUFFER` dışında bir hatayla dönerse `hr` hâlâ `S_OK` ve kullanıcı hiçbir mesaj görmez. `else` dalı ekleyip `hr = HRESULT_FROM_WIN32(GetLastError())` ve status text ver.
- [ ] **Hata yolunda `rgbSerialization` free edilip pointer NULL'lanmıyor** (`CSampleCredential.cpp:617`). `pcpcs->rgbSerialization = nullptr; pcpcs->cbSerialization = 0;` ekle.
- [ ] **Kaynak dosya kodlaması.** `CSampleCredential.cpp` ISO-8859-9/CP1254 olarak kayıtlı (`file` çıktısı), Türkçe string'ler (`"USB Kimlik Doğrulama"` vb.) sistem kod sayfasına bağımlı derleniyor. Türkçe olmayan bir Windows'ta veya `/utf-8` ile derlenince bozuk karakter çıkar.
  - Öneri: dosyayı UTF-8 (BOM'lu) kaydet ve projeye `/utf-8` ekle, ya da string'leri `\u` escape ile yaz. Daha temiz: string'leri `resources.rc` STRINGTABLE'a taşı.
- [ ] **`SFI_USB_STATUS_TEXT` hiç güncellenmiyor.** Her zaman "USB: Takılı Değil" ile başlıyor ve `Initialize` içinde gizleniyor. Ya kaldır ya da worker thread'in tespit ettiği duruma göre `SetFieldString` ile güncelle (UX için faydalı: "USB algılandı, giriş yapılıyor...").
- [ ] **ProvisioningTool: `.sln` ile proje dosyası uyuşmuyor.** `ProvisioningTool.sln` `ProvisioningTool\ProvisioningTool.vcxproj` arıyor, diskteki dosya `ProvisioningTool.vcxproj.xml`. Temiz klonda solution açılmaz. Dosyayı `.vcxproj` olarak yeniden adlandır.
- [ ] **ProvisioningTool: EOF'ta sonsuz döngü.** `SelectRemovableDrive` içinde `while ((getchar()) != '\n');` stdin kapanırsa (EOF) sonsuza döner. `int c; while ((c = getchar()) != '\n' && c != EOF);`
- [ ] **ProvisioningTool: uzun parola taşması.** `ReadConsole` `cchPassword - 1` karakterden fazlasını okuyamaz; kalanı input buffer'da kalır ve "confirm" okumasına geçer. Sonuç kafa karıştırıcı "Passwords do not match". Okunan değer `\r\n` ile bitmiyorsa buffer'ı boşalt ve hata ver.
- [ ] **ProvisioningTool: `FlushFileBuffers` yok.** USB "güvenli kaldır" yapılmadan çekilirse `winlogin.key` yarım yazılmış olabilir. `WriteFile`'dan sonra `FlushFileBuffers(hFile)` çağır.
- [ ] **ProvisioningTool: format string'ler.** `GetLastError()` ve `dataOut.cbData` (`DWORD`) `%d` ile basılıyor; `%lu` kullan.

## P2: Sağlamlık / tasarım

- [ ] **Polling yerine olay tabanlı algılama.** 500 ms'de bir `GetLogicalDriveStrings` + `GetDriveType` + `PathFileExists` (`CSampleProvider.cpp:164`). Pil tüketir, boş kart okuyucu yuvalarında gecikme yaratabilir. `CM_Register_Notification` (CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE, `GUID_DEVINTERFACE_VOLUME`) ile değişimde tetikle; polling'i en fazla yedek olarak, daha uzun aralıkla bırak.
- [ ] **`DRIVE_REMOVABLE` sınırlaması.** Bazı USB SSD/HDD'ler ve bazı flash'lar `DRIVE_FIXED` raporlar; onlar hiç taranmaz. Bilinçli bir seçimse README'ye yaz; değilse bus type (`IOCTL_STORAGE_QUERY_PROPERTY` → `BusTypeUsb`) ile kontrol et.
- [ ] **Anahtar dosyası boyut sınırı yok.** `ReadPasswordFromUsb` (`USBAuthHelper.cpp:91`) dosya ne büyüklükteyse LogonUI process'ine yüklüyor. Örn. 64 KB üst sınır koy.
- [ ] **`CryptUnprotectData`'ya `CRYPTPROTECT_UI_FORBIDDEN` ver** (`USBAuthHelper.cpp:122`). LogonUI bağlamında UI açmaya çalışmamalı.
- [ ] **Çözülen parolanın null-terminated olduğu doğrulanmıyor.** `StringCchCopyW` truncate edip yine de `S_OK` dönüyor (`USBAuthHelper.cpp:140`); dönüşünü kontrol et, `cbData` tek sayıysa reddet.
- [ ] **Provisioning'de parolayı Windows'a karşı doğrula.** Yazmadan önce `LogonUserW(..., LOGON32_LOGON_INTERACTIVE, ...)` ile parolanın gerçekten doğru olduğunu kontrol et. Yanlış key yazmak + autologon = lockout riski.
- [ ] **Provisioning tool hangi makinede çalışırsa key sadece o makinede çözülür** (`CRYPTPROTECT_LOCAL_MACHINE`). README'de açıkça yaz ("tool'u hedef laptopta çalıştır").
- [ ] **Kurtarma prosedürü dokümante edilsin.** DLL LogonUI'yi çökertirse makineye nasıl girilir: provider bir filter ile parola provider'ını gizlemediği için normal parola tile'ı hâlâ duruyor (iyi). Safe mode / WinRE'den `Unregister.reg` uygulama adımlarını README'ye ekle.
- [ ] **Loglama.** LogonUI içinde debug zor. `OutputDebugString` veya ETW/Event Log ile (parolayı asla yazmadan) "USB bulundu / key okunamadı / hr=..." logla.

## P3: Temizlik

- [ ] Microsoft örneğinden kalan kullanılmayan alanları kaldır: checkbox, combobox, edit text, "Launch helper window" (`MessageBox`), "Hide additional controls", full/display name/logon status metinleri, `s_rgComboBoxStrings`. Hepsi zaten `CPFS_HIDDEN`. Kaldırınca `common.h` field listesi ve `CSampleCredential` yarıya iner.
- [ ] `_EnumerateEmpty`, `_EnumerateEmptyTileCredential` boş stub'lar; sil.
- [ ] Yorum satırına alınmış `IsTargetUser` gövdesini ya geri aç (SID ile, yukarıya bkz.) ya sil.
- [ ] İsimlendirme: `CSample*`, `SampleV2CredentialProvider.dll` → projeye özel isim (ör. `UsbKeyCredentialProvider`). Register dosyalarındaki isimler de.
- [ ] `GetFieldOptions`: `SFI_TILEIMAGE` için touch keyboard ve gizli password alanı için reveal butonu anlamsız; sadeleştir.
- [ ] `register.reg` DLL'i çıplak isimle (`SampleV2CredentialProvider.dll`) kaydediyor; DLL `System32`'de değilse yüklenmez. Tam yol kullan veya kurulum script'i (`install.ps1`: DLL'i kopyala + reg import) ekle.
- [ ] `Unregister.reg` sadece Credential Providers anahtarını siliyor, `HKCR\CLSID\{...}` kalıyor. Onu da sil.
- [ ] `USBAuthHelper.h` dosya sonunda newline yok; `TCHAR` ile `WCHAR` karışık kullanım (proje zaten Unicode, her yerde `WCHAR`/`PWSTR` kullan).

## Repo hijyeni

- [ ] Proje klasörü yerelde git repo değil ve `burakxrd` hesabındaki repolarda bulunamadı. Repo adını netleştir / bu klasörü bağla.
- [ ] `.gitignore` ekle (Visual Studio şablonu): `.vs/`, `x64/`, `*.pdb`, `*.obj`, `*.ilk`, `*.iobj`, `*.ipdb`, `*.tlog`, `*.ipch`, `*.exe`, `*.dll`, `*.lib`, `*.exp`, `*.user`, `SampleV2.*/`. Şu an klasörde derleme çıktıları ve Copilot index DB'leri var.
- [ ] Binary'leri repoya koymak yerine GitHub Actions ile build + Release artifact (klasör adı "GithubActions" zaten). `windows-latest` + `microsoft/setup-msbuild` + `msbuild /p:Configuration=Release /p:Platform=x64`.
- [ ] README: ne yapar, tehdit modeli (neye karşı korur / korumaz), kurulum, kaldırma, kurtarma.
