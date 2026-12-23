# TODO

İlk review: 2026-12-05. Yapılanlar `usb-key-v2` branch'inde (bkz. commit mesajı ve README).

## Sıradaki plan (limit yenilenince, sırayla)

Karar (2026-12-10): beta şimdi değil, aşağıdakiler bitince çıkacak; tam audit 1.0'ın şartı.

1. [x] **Tam güvenlik audit'i** (`security-audit` skill, `standard` profil). Microsoft örneğinin fork'u gibi:
       kapsam StickIn'in eklediği ve değiştirdiği kod. Önceki odaklı incelemenin bulguları ve düzeltmeleri
       (3ad04f9, 974d2eb) README'de; audit bunları yeniden doğrulasın.
       **Yapıldı (2026-12-15, 7260746):** doğrulanmış açık yok; önceki düzeltmelerin hepsi yerinde. Windows'ta
       denenmesi gereken 6 aday çıktı (N1-N6). Rapor repo dışında: `~/security-audit-skill/stickin/run-1/`.
       Windows'suz düzeltilebilen dördü `security-audit-2` branch'inde (bkz. madde 3), ikisi açık.
2. [ ] **Ertelenen inceleme bulguları:**
       - Anahtar okuma ve USB sorgusu LogonUI'nin UI thread'inde: durumu watcher thread'de önbelleğe al
         (G/Ç'de bekleten aygıt kilit ekranını dondurmasın).
       - `UnlockPassword` 8 bellekle sınırlı: 26 yap, kullanıcının SID'sini taşıyan bellekleri önce dene.
         **Yapıldı (`security-audit-fixes`):** 26 oldu; 26 sınırıyla her bellek denendiği için sıralama gerekmiyor.
       - Kaldırma silinmiş hesapların LSA kayıtlarını bırakıyor: HKLM'de kayıtlı SID listesi tut, oradan sil.
         **Yapıldı (`security-audit-fixes`):** `HKLM\SOFTWARE\StickIn\Enrolled`; bu sürümden önce oluşturulan
         anahtarlar listede yok, onlar için anahtarı bir kez yeniden oluşturmak yeterli.
       - Tool başka kullanıcının kaydını silmeden önce SID yerine hesap adını göstersin.
         **Yapıldı (`security-audit-fixes`).**
3. [ ] **Audit bulgularının düzeltmesi** ve her düzeltmenin VM testi (FAT **ve** NTFS bellekle; 974d2eb dersi).
       Derin taramada (2026-12-11, `security-audit-fixes`) düzeltilenler PR #1'de. Karar veya donanım testi
       isteyen açık bulgular:
       - **Bellek takılı kalınca kendi kendine açılma (orta):** kodda düzeltildi (`InsertGate.h`): watcher
         başladıktan ve her uykudan sonra 20 sn uyanık süre boyunca beliren bellek "takıldı" sayılmıyor,
         perde bekleniyor. Uyku, saat farkından (`QueryUnbiasedInterruptTime` ile `GetTickCount64` / sistem
         saati) anlaşılıyor. **Gerçek donanımda dene:** uyku, hazırda bekleme, hızlı başlatmalı ve soğuk açılış
         (bellek takılı), Win+L'den 20 sn sonra takma (hemen giriş olmalı), trace'te "woke from sleep" satırı.
         Bilinen sınır: açılışta bellek LogonUI'den 20 sn'den de geç bağlanırsa yine takılmış sayılır.
         **Win11 VM (2026-12-18):** hazırda bekleme (iki kez) ve hızlı başlatmalı kapatıp açma, bellek takılıyken
         kendi kendine giriş yapmadı, perde kalkınca giriş oldu; 20 sn'den sonra takılan bellek hemen girdi. VM'de
         S3 uyku yok (grafik sürücüsü), uyku gerçek donanımda denenecek. Ölçümde sistem saati, saat eşitlemesi
         yüzünden dakikada bir 1-2 sn kayıyor ve kapıyı uykusuz kapatıyordu; kapı artık yalnız tick ile uyanık
         saatin farkına bakıyor (60d790b; hazırda bekleme yine yakalandı, 5 dk'da yanlış alarm yok). Bellek
         takılırken G/Ç yükünde watcher tick ile uyanık saat arasında da 2 sn'lik gidip gelen sapmalar gördü;
         artık uyanık saatle aynı sayaçtan `QueryInterruptTime` birlikte okunuyor, arada thread bekletildiyse
         tekrar okunuyor (VM: bellek takıp çıkarırken hiç yanlış alarm yok).
       - Perde kalkma kontrolü (`GetLastInputInfo` eşitlik karşılaştırması) Win+L tuş bırakmalarını veya
         Advise öncesi `SetSelected`'ı "kullanıcı girişi" sayabilir. Taban çizgisini Initialize'da da al,
         Advise'dan sonraki ilk birkaç yüz ms'yi yok say. **Yapıldı (`security-audit-2`):** taban Initialize'da
         da alınıyor, Advise'dan sonraki 500 ms sayılmıyor. VM: Win+L 1,5 sn basılı tutulunca kilitli kaldı,
         perde kalkınca giriş oldu.
       - G/Ç'de takılan aygıtta her kilitlemede 3 sn UI donması ve sızan bir thread (`CancelSynchronousIo`
         veya tek, uzun ömürlü watcher).
       - Herhangi bir `winlogin.key` dosyalı bellek, başarısız girişten sonraki bastırmayı tüm kutucuklarda
         kaldırıyor; olay 102 sınırsız. Bastırmayı sadece kendi SID/seri no'lu belleği gelen kutucukta kaldır.
         **Yapıldı (`security-audit-2`):** watcher takılan sürücülerin maskesini iletiyor, bastırma yalnız
         o kullanıcının kaydını gerçekten açan bellekle kalkıyor (`CheckKeyOnDrives`). VM: giriş saati kısıtlı
         hesapta A ile başarısız giriş, B'deki aynı SID'li eski anahtar yeni deneme başlatmadı, A'yı yeniden
         takmak başlattı. Olay 102 takılış başına bir kez yazılıyor (`RetryGate.h`; VM'de dene: `docs/VM_TEST.md` adım 8).
       - Tool dahili SD kart okuyucu gibi kalıcı `DRIVE_REMOVABLE` sürücüleri listeliyor: sabit/USB dışı
         sürücüde uyarı ve onay. **Yapıldı (`security-audit-2`):** USB veri yolunda olmayan sürücü listede
         işaretli, seçilince uyarı ve onay (okuyucu her kart için aynı seri no'yu bildirebilir). Kart
         okuyucusuz VM'de denenmedi; gerçek donanımda dene (madde 5).
       - `Trace.cpp` `C:\ProgramData` sabit; kurulum bilinen klasörü kullanıyor (ProgramData başka sürücüdeyse
         izleme açılmaz). **Yapıldı (`security-audit-2`, N6):** `FOLDERID_ProgramData`; klasör handle'ı
         silme paylaşımı olmadan açık tutuluyor, dosyanın gerçek yolu klasörünkiyle karşılaştırılıyor.
       - **Audit 2026-12-15, düzeltildi (`security-audit-2`), Win11 VM'de doğrulandı (2026-12-18, CI build):**
         - N1: kurulum ve kaldırma, paket klasörünü (ve üstündeki klasörleri) başka hesaplar değiştirebiliyorsa
           durur. `C:\Paket` (Authenticated Users) ve FAT bellek (Everyone) reddedildi, kaldırma da FAT'tan
           reddedildi; İndirilenler'den kurulum geçti. Önceden değiştirilmiş paketi yalnız kod imzalama yakalar (madde 7).
         - N2: kayıt silinemezse blok kaldırılmıyor; kaldırma `--remove-all` başarısızsa Blocked/Enrolled
           listelerini bırakıyor ve "anahtar işe yaramaz" yerine parolaların hâlâ durduğunu söylüyor.
           VM: `StickInKey.exe`'siz klasörden kaldırma uyarı + çıkış 1 verdi, Enrolled kaldı; ardından
           `--remove-all` ve normal kaldırma listeleri temizledi. `DeleteRecord` hatası VM'de üretilemedi (birim testi var).
         - N5: `winlogin.key` NTFS'te yalnız SYSTEM ve Administrators okuyabilecek ACL ile yazılıyor (FAT'ta etkisiz).
           VM: `icacls` yalnız SY/BA gösterdi; `deneme` olarak açma "erişim reddedildi"; perde kalkınca bellekle giriş çalıştı.
         - N6: trace yeni DLL ile `C:\ProgramData\StickIn\trace.log`'a yazıldı (ProgramData başka sürücüde denenmedi).
       - **Audit 2026-12-15, açık (davranışı VM'de görmeden düzeltilmez):**
         - N3: UI thread'inde zaman aşımsız USB G/Ç (yukarıdaki ilk ertelenen madde ile aynı kök).
         - N4: `InsertGate` Modern Standby'ı fark etmeyebilir (S0'da `QueryUnbiasedInterruptTime` ilerliyorsa).
           Önce Modern Standby'lı makinede trace ile ölç; sonra hangi güç bildirimiyle kapının kapanacağına karar ver.
       - Güncellemede `StickIn.dll.old` hâlâ yüklüyse kurulum duruyordu; geri yükleme noktası sıklık ayarı
         pencere kapanırsa 0 kalabiliyordu. **Düzeltildi (`security-audit-2`, c28347f), Win11 VM'de doğrulandı
         (2026-12-18):** kilitli DLL `StickIn.dll.<id>.old` olarak kenara alınıyor, kurulum ve kaldırma bunları
         siliyor (eski kod aynı durumda "Halen varolan bir dosya oluşturulamaz" ile durdu, yenisi geçti). Sıklığın
         eski değeri `HKLM\SOFTWARE\StickIn\SavedRestoreFrequency`'de; kurulum geri yükleme noktası sırasında
         öldürülünce sonraki kurulum değeri geri koydu.
4. [ ] **Henüz denenmemiş Windows yolları (VM):** adım adım `docs/VM_TEST.md` (Bölüm A). Uyku (S3, gerçek donanımda; hazırda bekleme VM'de yapıldı,
       madde 3). ~~README'deki "LogonUI açılmazsa" kurtarma adımları~~ **Win11 VM'de denendi (2026-12-18):**
       WinRE Komut İstemi'nde README komutları birebir çalıştı, sonraki açılışta LogonUI StickIn'i yüklemedi
       (BitLocker kapalı, hesap sorulmadı). Açılışı iki kez kesmek tanılamayı başlattı ama 26100 menüyü
       göstermeden normal açıldı; README'ye kurtarma USB'si yolu eklendi. Çöken bir DLL ile denenmedi.
5. [ ] **Gerçek bellek testi** (`docs/VM_TEST.md` Bölüm B) (kullanıcının 2-3 farklı belleği): seri no okuma, aynı seri no'lu bellekler,
       USB hub, kart okuyucu, USB-C adaptör.
6. [x] **Tool metinleri** teknik olmayan kullanıcı gözüyle sadeleştirilsin (kullanıcıyı "deliye döndürmesin").
       **Yapıldı (`gece/beta-hazirlik`):** EN+TR araç metinleri ve olay 101-103, 201; SID kullanıcıya gösterilmiyor.
7. [ ] **Yayın hazırlığı:** ~~`SECURITY.md`~~ (yazıldı) + GitHub private vulnerability reporting (repo public
       olunca ayarlardan açılmalı; SECURITY.md oraya yönlendiriyor), ~~README'ye kısa tehdit modeli /
       bilinen sınırlar~~ (README "Tehdit modeli"), tool'a kapatılabilir "yeni sürüm var" kontrolü, kod imzalama kararı (ücretli sertifika
       veya SignPath OSS).
       **Kısmen (`gece/beta-hazirlik`):** `SECURITY.md` var; İngilizce `README.md` tehdit modeli ve bilinen sınırlarla
       yazıldı, Türkçe README `README.tr.md` oldu. Açık: repo herkese açılınca private vulnerability reporting'i açmak,
       "yeni sürüm var" kontrolü, kod imzalama kararı.
   - [x] **Kurulum programı** (`installer/StickIn.iss`, Inno Setup): paketi `Program Files`'a koyar, `install.ps1` /
         `uninstall.ps1`'i `-Quiet` ile çalıştırır. CI derler ve kurup kaldırarak dener (`tests/SetupTest.ps1`).
         VM'de elle: `docs/VM_TEST.md` "Kurulum programı".
   - [x] **Araç ekranı:** `StickInKey` adımları numaralı, uyarı ve sonuçları renkli gösterir; Microsoft hesabı
         dört renkli kareyle belli olur (`src/tool/Ui.h`, geliştirici isteği, 2026-12-23).
8. [ ] **`usb-key-v2` → `main` PR'ı, ardından `v0.1.0-beta` etiketi.** Etiket ve yayından önce kullanıcıya sor.
       Kontrol listesi: `docs/RELEASE.md` (kararlar, test sonuçları, birleştirme sırası, etiket). Sürüm notu
       `CHANGELOG.md`; test sonuçları `docs/VM_TEST.md` sonundaki tabloya yazılır.

## Sonraki özellik: parola + USB bellek (2FA)

Karar (2026-12-18): sadece USB ile giriş testleri burada bitti. Yeni seçenek: kilit ekranı hem parolayı hem
belleği istesin. Sadece-USB modu da seçenek olarak kalabilir.

**Akış (kullanıcının tarifi):** seçenek açıkken bellek takılır, tile parola sorar. Bellek veya parola hatalıysa
tek ve aynı mesaj çıkar: "USB bellek veya parola hatalı" (hangisinin hatalı olduğu söylenmez).
- Bellek geçersizse parola Windows'a hiç gönderilmez (hesabın yanlış parola sayacı boşuna artmasın), ama
  kullanıcıya yine aynı mesaj gösterilir.
- Parola hatasını Windows söyler (ReportResult); yanlış parola sayacı ve hesap kilitleme politikası normal
  işler. Sadece-USB modundaki "tek retten sonra blok" burada gerekmez, parola her seferinde elle yazılıyor.

Tasarımda düşünülecekler:

- **Parola makinede saklanmaz:** kullanıcı parolayı yazar, provider belleği doğrular ve ikisi tamamsa
  parolayı Windows'a gönderir. LSA kaydı yerine bellekteki token + seri no ile doğrulanacak bir kayıt
  (ör. HMAC) yeter; parola değişince anahtar bozulmaz.
- **Gerçek 2FA için diğer yollar kapanmalı:** Windows'un parola ve PIN tile'ları açık kaldıkça bellek
  atlanabilir. `ICredentialProviderFilter` ile onları gizlemek gerekir; bu dışarıda kalma riskini büyütür
  (bellek kaybı, bozuk DLL). Kurtarma yolu şart: ör. yönetici için kurtarma kodu, Güvenli Mod'da filtre
  kapalı, README kurtarma adımları.
- **Kapsam sınırı:** filtre sadece bu bilgisayarın kilit ekranını korur. RDP, ağ paylaşımı, `runas` ve
  Microsoft hesabının web girişi yine yalnız parola ister; README'de açıkça yazılmalı.
- **Kurulum/tool:** mod seçimi (sadece USB / parola + USB), kullanıcı başına mı makine başına mı.
- Mevcut koddan kalanlar: bellek algılama, InsertGate, blok mantığı, olay günlüğü, kurulum güvenlik kontrolleri.

## Yapıldı (usb-key-v2)

- [x] USB'de parola yok; LSA private data + AES-256-GCM, anahtar token + USB donanım seri no + SID'den türetiliyor (DPAPI `LOCAL_MACHINE` kaldırıldı).
- [x] Anahtar dosyası kopyalanınca çalışmıyor (donanım seri no'ya bağlı).
- [x] Kilit ekranı USB takılıyken atlanmıyor; perde kalkınca Enter'sız giriş. Win11 `SetSelected` autologon'unu yok sayıyor; perde kalkarken yeni kullanıcı girişi varsa `CredentialsChanged` + `GetCredentialCount` autologon (VM'de doğrulandı). Ekran açıkken takılırsa tek seferlik autologon.
- [x] Birden fazla bellek takılıyken (kopya + asıl) kullanıcıyı taşıyan her bellek deneniyor; watcher bellek kümesini izliyor.
- [x] Açılışta da perde bekleniyor (`SetSelected` artık autologon istemiyor; VM'de doğrulandı).
- [x] Yerel ve Microsoft hesapları: tool domain / Entra ID hesaplarını reddediyor.
- [x] Birim testleri (`tests/UsbKeyTests.cpp`, CI'da yönetici olarak, 40 test).
- [x] Kurulum (`setup/Install.cmd`: tek seferlik geri yükleme noktası, kayıt, anahtar oluşturma) ve kaldırma (`Uninstall.cmd`), VM'de doğrulandı.
- [x] Opt-in iz kaydı (`HKLM\SOFTWARE\StickIn\Trace`).
- [x] Yanlış parola tek denemeden sonra kaydı blokluyor (hesap kilitlenmesi yok).
- [x] Hedef kullanıcı filtresi: tile sadece provisioning tool ile kaydedilmiş SID'ler için.
- [x] Watcher thread: kendi referansları + DLL pin; timeout'ta use-after-free yok; çift `Advise` thread sızdırmıyor.
- [x] Kendi CLSID'si (`22bcb6c7-daab-4fe6-a531-7ad9dc340d0d`); `register.reg` tam yol; `Unregister.reg` eski CLSID'yi de siliyor.
- [x] Kaynaklar UTF-8 + `/utf-8`; Türkçe mesajlar her Windows'ta doğru.
- [x] `GetCredentialAt` null kontrolü; `GetSerialization` sessiz hata yolu ve serialization buffer temizliği.
- [x] Örnekten kalan demo alanlar (checkbox, combobox, edit, linkler, MessageBox) kaldırıldı.
- [x] USB'ye bağlı `DRIVE_FIXED` diskler de destekleniyor (bus type = USB).
- [x] Anahtar dosyası boyut sınırı, "disk takın" diyalogları kapalı (`SetThreadErrorMode`).
- [x] Provisioning tool: admin manifest, `LogonUserW` ile parola doğrulama (en fazla 3 deneme), temp + flush + rename, self-test, kayıt silme, EOF/uzun parola hataları.
- [x] `ProvisioningTool.vcxproj.xml` → `.vcxproj`; CI (windows-2022, `/W4 /WX`, statik CRT, artifact).
- [x] `.gitignore`, README (kurulum, kaldırma, kurtarma, VM test planı).

## Açık

- [x] Parolalı Microsoft hesabı desteği: CredPack + `MicrosoftAccount\e-posta`; tool uyarı + onay. Win10 VM'de gerçek
      hesapla doğrulandı (kilit, takma, soğuk açılış, çevrimdışı). Parolasız hesaplarda mümkün değil.
- [x] Microsoft hesabı: parola internetten değişince blok (Win10). Windows önbellek yüzünden eski parolayı yeni
      parolayla ilk girişe kadar kabul ediyor; README'de.
- [x] Microsoft hesabı: Windows 11'de deneme (giriş senaryoları + parola değişince blok; önbellek davranışı Win10 ile aynı).
- [x] Dışarıda kalma senaryoları (Win10): kilitli / devre dışı hesap, süresi dolmuş / değiştirilmesi gereken parola,
      eksik veya bozuk DLL. Hepsinde parola/PIN yolu açık kaldı, anahtar gereksiz bloklanmadı.
- [x] Olay tabanlı USB algılama: `CM_Register_Notification` (volume arayüzü); olaydan sonra 10 sn boyunca 250 ms, boşta 5 sn yedek yoklama.
- [x] Windows 10 22H2 (19045) VM testi: kurulum, tüm kilit/açılış senaryoları, PIN, dil, kaldırma geçti
      (Microsoft hesabı hariç; README'de "Windows 10 22H2 sonuçları").
- [x] Loglama: kendi "StickIn" olay günlüğü (CustomSD: yazma SYSTEM/Yönetici, okuma Yönetici/Event Log Readers),
      EN/TR mesaj tablosu, giriş/blok/kopya/bozuk dosya/anahtar oluşturma-kaldırma olayları. Win10 VM'de doğrulandı.
- [x] İsim: StickIn (TR arayüzdeki Takgir adı 2026-12-23'te kaldırıldı, kafa karıştırıyordu). `src/` düzeni, `StickIn.dll`, `StickInKey.exe`, `StickIn.sln`.
- [x] Erken tuş: kurulumdan sonraki ilk kilitlemede LogonUI ~10 sn geç açılıyor; o sırada basılan tuş perdeyi
      kaldırıyor ama Win+L'den ayırt edilemediği için otomatik giriş olmuyor (trace: SetSelected userLifted=0,
      sonra çağrı yok). Çözüm: giriş düğmesi odaklı, Enter/Space ile giriş yapılır (VM'de doğrulandı).
- [x] Dil: Türkçe/İngilizce, `HKLM\SOFTWARE\StickIn\Language` veya Windows dili; `StickInKey.exe` [3] /
      `--language auto|en|tr`. Kilit ekranı, tool ve kurulum VM'de iki dilde doğrulandı.
- [x] Win32 yapılandırmaları kaldırıldı: sadece x64 (Win11 32 bit yok, 64 bit Windows 64 bit provider ister).
- [x] Release: `v*` etiketiyle taslak release (zip + SHA256SUMS), dosyalarda sürüm bilgisi; public olunca attestation.
- [x] LICENSE (MIT) ve Microsoft örneği için THIRD-PARTY-NOTICES.txt.
- [ ] Güvenlik incelemesinden kalanlar: anahtar okuma ve USB sorgusu LogonUI'nin UI thread'inde (G/Ç'de bekleten
      kötü niyetli bir aygıt kilit ekranını dondurabilir; durumu watcher thread'de önbelleğe al), `UnlockPassword` en
      fazla 8 bellek deniyor (çok sayıda sahte bellek asılı gizler), kaldırma sadece var olan hesapların LSA kayıtlarını
      siliyor (silinmiş hesapların kayıtları için HKLM'de SID listesi tut).
- [ ] Linux'ta lokal derleme: `clang-cl` + `xwin` (opsiyonel, CI zaten derliyor).
