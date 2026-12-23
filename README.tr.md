<img src="assets/stickin.svg" alt="" width="96">

# StickIn

[English](README.md) | Türkçe

Windows oturumunu bir USB bellekle açan bir oturum açma seçeneği (credential provider, LogonUI eklentisi) ve anahtarı oluşturan `StickInKey` aracı.
Microsoft'un `SampleV2CredentialProvider` örneğinden türetildi.

## Nasıl çalışır

- **USB'de parola yok.** USB'de `winlogin.key` var: rastgele 32 byte token ve kullanıcının SID'i.
- **Parola makinede**, LSA private data içinde (`L$StickIn_<SID>`): sadece SYSTEM ve yöneticiler okuyabilir.
  AES-256-GCM ile şifreli, anahtar `HMAC-SHA256(token, "StickIn v2" || USB donanım seri no || SID)`.
- Sonuç:
  - USB tek başına parolayı vermez.
  - Anahtar dosyası başka bir flash'a kopyalanırsa çalışmaz (seri no farklı). Seri no gizli değildir ve
    bazı ucuz bellek modellerinde aynıdır; kart okuyucuda kartın değil okuyucunun serisi olabilir (tool USB
    dışı sürücüde uyarır ve onay ister). Asıl sır
    token'dır: belleği kaybetmek, parolayı kaybetmek gibi düşünülmeli (anahtarı tool ile kaldırın).
  - Makinedeki sıradan programlar kaydı okuyamaz.
- **Hesap kilitlenmez:** USB'deki parola reddedilirse (ör. Windows parolası değişti) o kayıt bloklanır
  (`HKLM\SOFTWARE\StickIn\Blocked`) ve bir daha denenmez. `StickInKey.exe` ile yeniden kayıt bloğu kaldırır.

### Giriş davranışı

| Durum | Ne olur |
|---|---|
| Açılışta veya Win+L'de USB takılı | Kilit ekranı görünür. Perde kaydırılınca (tuş, tık veya kaydırma) Enter'a basmadan giriş yapılır. Sadece fare oynatmak perdeyi kaldırmaz, giriş de olmaz. |
| Ekran açıkken USB takılır | Hemen giriş yapılır (bir kez). |
| Uykudan / hazırda beklemeden dönüş, ya da ekran açıldıktan veya uyandıktan sonraki ilk 20 sn içinde beliren USB | Takılmış sayılmaz, kendi kendine giriş olmaz: Windows uyanınca belleği yeniden tanıtır, açılışta da geç bağlayabilir. Perde kaldırılınca giriş yapılır. |
| Perde, tile yüklenmeden kaldırıldı (ör. kurulumdan sonraki ilk kilitlemede yavaş açılış) | Otomatik giriş olmaz; giriş düğmesi odaklıdır, Enter veya Space ile girilir. |
| Başka kullanıcı seçiliyken USB takılır | LogonUI anahtarın kullanıcısına geçer ve giriş yapar. |
| Birden fazla bellek takılı (ör. kopya + asıl) | Kullanıcının SID'sini taşıyan her bellek denenir; asıl olan açar. |
| USB yok | Tile'da "USB anahtar algılanmadı" yazar. Parola tile'ı "Oturum açma seçenekleri"nden kullanılabilir. |
| Başka kullanıcının / kopya / eski anahtar | Tile'da neden yazar, giriş denenmez. |
| Hesap domain / iş / okul hesabı | Tile'da "sadece yerel ve Microsoft hesaplarıyla çalışır" yazar, giriş denenmez. |
| Parola değişmiş | Tek deneme reddedilir, anahtar bloklanır, tile'da yeniden kayıt mesajı çıkar. |
| Hesap kilitli / devre dışı / süresi dolmuş, giriş saati veya bilgisayar kısıtlaması | Tile nedeni ve ne yapılacağını yazar (ör. "Çok fazla yanlış parola denendiği için hesap bir süreliğine kilitlendi. Kilit kalkınca USB'yi çıkarıp takın…"). Anahtar bloklanmaz, yanlış parola sayacı artmaz; kullanıcının kendi belleği çıkarılıp takılana kadar yeniden denenmez (başka birinin belleği ya da kopya bunu açmaz). Kısıtlama kalkınca anahtar yine çalışır. |
| Parolanın süresi dolmuş / "sonraki girişte değiştir" | Önce Windows'un kendi penceresi çıkar, sonra tile ne yapılacağını yazar: StickIn parolayı değiştiremez; "Oturum açma seçenekleri" → parola simgesi → şu anki parola, Windows yeni parolayı sorar; ardından anahtarı tool ile yeniden oluşturun. Anahtar bloklanmaz. |
| StickIn.dll silinmiş veya bozuk | LogonUI sağlayıcıyı yükleyemez, atlar; PIN ve parola normal çalışır. |

### Sınırlamalar

- **Yerel hesaplar ve Microsoft hesabına bağlı yerel hesaplar.** Domain ve iş/okul (Entra ID) hesapları desteklenmiyor;
  tool bunlara anahtar oluşturmaz, tile giriş denemez.
- **Microsoft hesabı:** anahtar Microsoft hesabının **parolasını** tutar ve `MicrosoftAccount\<e-posta>` olarak,
  Microsoft örneğindeki gibi `CredPackAuthenticationBuffer(CRED_PACK_ID_PROVIDER_CREDENTIALS)` ile gönderir.
  Parolasız (sadece onay / Windows Hello) hesaplarda gönderecek parola yok, kullanılamaz. Tool parolayı
  `LogonUser("MicrosoftAccount", e-posta)` ile doğrular ve önce uyarıp onay ister: bu parola internette de geçerlidir;
  hem bilgisayarı (yönetici) hem belleği ele geçiren biri onu çıkarabilir. Parola internetten değiştirilirse ilk
  denemede reddedilir ve anahtar bloklanır (yerel hesaptaki gibi); tool ile yeniden oluşturun. **Ancak** Windows
  Microsoft hesabını önce bu bilgisayardaki önbellekle doğrular (oturum türü 11, CachedInteractive): parola internetten
  değiştikten sonra da eski parola (anahtardaki veya elle yazılan) bu bilgisayarda, yeni parolayla bir kez girilene
  kadar kabul edilir. Kayıp/çalıntı bir anahtarı iptal etmek için parola değiştirmek yetmez; tool'un "kaldır"
  seçeneğini kullanın (LSA kaydını siler, anahtar hemen işe yaramaz hâle gelir). Anahtar hesap yerelken
  oluşturulup sonra Microsoft hesabına bağlanırsa da aynısı olur (eski yerel parola tek kez reddedilir).
  Olay günlüğüne e-posta değil `BİLGİSAYAR\kullanıcı` yazılır. Tespit: SID bu bilgisayarın yerel hesabı,
  `NetUserGetInfo` (level 24) `usri24_internet_identity` ve LogonUI'nin verdiği kullanıcı Microsoft kimlik sağlayıcısında,
  adı `MicrosoftAccount\` ile başlıyor.
- Windows, Microsoft hesabı bağlanırken "Microsoft hesapları için Windows Hello oturum açması iste" ayarını açabilir;
  o zaman parola seçeneği kilit ekranından kalkar (StickIn tile'ı kalır). PIN kurulmamışsa giriş için web oturum açma
  kalır; Ayarlar → Hesaplar → Oturum açma seçenekleri'nden kapatılabilir.
- USB belleğin **donanım seri numarası** olmalı. Seri numarası olmayan ucuz bellekleri tool reddeder.
  Donanım seri no (USB descriptor) formatla değişmez; volume seri no kullanılmıyor.
- Yönetici hakları olan biri LSA kaydını okuyabilir, ama token (USB) olmadan çözemez.
- **BitLocker önerilir.** Disk şifreli değilse, bilgisayarı ve belleği birlikte ele geçiren biri kaydı diskten
  okuyup parolayı çıkarabilir (Microsoft hesabında bu parola internette de geçerlidir).
- Uzak masaüstü (RDP) giriş ekranında ve RDP ile izlenen (shadow) konsolda USB anahtar seçeneği gösterilmez.
  Konsolun kendisini uzaktan süren araçlar (TeamViewer, AnyDesk, VNC, Hızlı Yardım) bilgisayarın başındaki
  kişiden ayırt edilemez: bellek takılıyken bu araçlarla bağlanan biri de tek tıkla girebilir.
- Belleği kaybedince en doğrusu anahtarı tool ile kaldırmak. Aynı kullanıcı için yeni anahtar yapmak da eski
  kaydı siler: LSA bir sırrın önceki değerini ayrıca saklar, StickIn bu kopyanın üstüne de yeni kaydı yazar.
- USB'deki `winlogin.key` bir link (symlink/junction) ise kullanılmaz; tool da anahtarı link üzerinden yazmaz.
- Kayıt makineye özel: tool'u USB'nin kullanılacağı bilgisayarda çalıştırın.

### Tehdit modeli

StickIn kilit ekranındaki parolayı bir bellekle değiştirir; bellek bir ev anahtarı gibidir. Ayrıntılar yukarıda
ve "Sınırlamalar"da.

**Korur:**
- **Belleği bulan biri** bilgisayara erişemiyorsa hiçbir şey elde etmez: bellekte parola yok, sadece token var.
- **Anahtar dosyasının kopyası** başka bir bellekte çalışmaz (donanım seri no'ya bağlı).
- **Bu bilgisayardaki standart kullanıcılar** kaydı (LSA), iz klasörünü ve olay günlüğünü değiştiremez veya
  okuyamaz; NTFS bellekteki anahtar dosyasını okuyamaz; kurulum paketi onların değiştirebildiği bir klasördeyse
  kurulum ve kaldırma durur.
- **Eskimiş parola** hesabı kilitlemez: tek ret kaydı bloklar.
- **Uyanma ve açılış:** bellek takılı bırakılsa da kilit ekranı perdesi kalkmadan giriş olmaz.

**Korumaz:**
- **Bellek takılıyken bilgisayarın başına geçen biri** perdeyi kaldırıp girer. Belleği takılı bırakmayın.
- **Bilgisayar ve bellek birlikte** çalınırsa ve disk şifreli değilse parola çıkarılabilir. BitLocker kullanın.
- **Bellek klonu:** seri no gizli değil; seri no'yu taklit eden bir aygıta token'ın kopyası konursa çalışır.
  FAT/exFAT bellekte dosya izni yok: belleği okuyabilen her program token'ı kopyalayabilir.
- **Yönetici veya SYSTEM yetkisiyle çalışan kötü amaçlı yazılım** her şeye erişir; StickIn bunu engellemez.
- **Konsolu uzaktan süren araçlar** (TeamViewer, AnyDesk, VNC, Hızlı Yardım) başındaki kişiden ayırt edilemez.
- **İndirilen paketin değiştirilmesi:** dosyalar henüz kod imzalı değil; sürümdeki `SHA256SUMS` ile karşılaştırın.

**Bilinen açık konular:** anahtar okuma ve USB sorgusu kilit ekranının UI thread'inde ve zaman aşımsız; G/Ç'de
takılan kötü niyetli bir aygıt kilit ekranını (parola ve PIN dahil) dondurabilir, çıkarılınca düzelir. Modern
Standby'lı makinelerde uyanmanın fark edilmesi henüz denenmedi.

Güvenlik açığı bildirmek için: [SECURITY.md](SECURITY.md).

### Perde ve autologon (Windows 11 ve 10'da gözlenen)

LogonUI, kilitlenince tile'ı perdenin arkasında seçer (`SetSelected`) ve perde kalkınca bir kez daha seçer.
Kilit açarken `SetSelected`'ın `pbAutoLogon` değerini yok sayar, açılışta ise perde kalkmadan hemen uygular;
bu yüzden `SetSelected` hiç autologon istemez. `CredentialsChanged` sonrası
`GetCredentialCount`'un `pbAutoLogonWithDefault` değerini ise dinler. Bu yüzden perde kalkarken gelen
`SetSelected`, LogonUI tile'a bağlandıktan sonra gelen ve 2 saniyeden yeni bir kullanıcı girişini
(`GetLastInputInfo`) izlerse provider'dan yeniden listelemeyi ister; o listeleme bir kez autologon döndürür.
Win+L'nin kendisi bu sayılmaz, yani perde atlanmaz.

İz kaydı: `HKLM\SOFTWARE\StickIn` altında `Trace` (DWORD) = 1 ise çağrı sırası
`C:\ProgramData\StickIn\trace.log` dosyasına yazılır (parola yazılmaz). Klasörü kurulum sadece SYSTEM ve
Administrators erişimiyle oluşturur; klasör link ise ya da başka biri oluşturmuşsa iz kaydı yazılmaz.

## Olay günlüğü

Olay Görüntüleyicisi → **Uygulama ve Hizmet Günlükleri → StickIn**. Metin Olay Görüntüleyicisi'nin dilinde
(Türkçe/İngilizce) görünür; "Kullanıcı" sütunu olayın kimi ilgilendirdiğini (araç olaylarında aracı çalıştıran yöneticiyi) gösterir.

| Olay | Düzey | Ne zaman |
|---|---|---|
| 100 | Bilgi | Kullanıcı USB anahtarla oturum açtı / kilidi açtı |
| 101 | Hata | Windows anahtardaki parolayı reddetti, anahtar devre dışı bırakıldı (hesap kilitlenmesin diye) |
| 102 | Uyarı | Anahtarla giriş başka bir sebeple başarısız (NTSTATUS kodu ile; Windows kaydı Güvenlik günlüğünde 4625); kendi belleğin her takılışında en fazla bir kez |
| 103 | Uyarı | Kayıtla eşleşmeyen anahtar takıldı (kopya veya eski anahtar); takma başına bir kez |
| 104 | Uyarı | Bozuk veya değiştirilmiş anahtar dosyası takıldı |
| 105 | Uyarı | Bir kilit ekranı oturumunda 20 uyarı/hata aşıldı, gerisi yazılmıyor |
| 200 | Bilgi | `StickInKey.exe` ile anahtar oluşturuldu (kimin için, hangi yönetici) |
| 201 | Bilgi | Bir kullanıcının USB anahtarla girişi kaldırıldı (kaldırma dahil) |

Güvenlik:
- Ayrı log, `CustomSD` ile: yazma/temizleme sadece SYSTEM ve Yöneticiler; okuma Yöneticiler ve "Event Log Readers".
  Standart kullanıcı logu okuyamaz (kim ne zaman girdi görünmez) ve `StickIn` kaynağıyla sahte olay yazamaz
  (`RegisterEventSource` → 5, VM'de doğrulandı). Application loguna yazılsaydı her kullanıcı sahte olay ekleyebilir
  ve logu taşırabilirdi.
- Olaylarda sadece Windows kullanıcı adı, SID ve NTSTATUS kodu var. Parola, token, kayıt kimliği, USB seri numarası
  veya USB'den okunan hiçbir metin yazılmaz.
- Bir LogonUI süreci en fazla 20 uyarı/hata yazar; eşleşmeyen anahtar takılı kaldıkça tekrar yazılmaz.
- Mesajlar `StickIn.dll` içindeki mesaj tablosunda (`src/shared/Messages.mc`, mc.exe; dosya UTF-8 **BOM'lu** kalmalı).
  CI iki dili de kontrol eder. Kurulum logu kaydeder (1 MB, eskiler silinir); kaldırma logu temizleyip kaydını siler
  (boş `StickIn.evtx` yeniden başlatmaya kadar kalabilir).

## Otomatik giriş

Varsayılan olarak açıktır: USB anahtar takılıyken perde kaldırılınca, ya da ekran açıkken USB takılınca giriş
kendiliğinden yapılır. Kapatmak için `StickInKey.exe` → `[3] Otomatik giriş`, ya da yönetici olarak
`StickInKey.exe --auto-sign-in on|off`. Kapalıyken USB anahtar yine parolasız açar, ama giriş ekranında oka ya da
Enter'a basmak gerekir. Bilgisayarın tüm kullanıcıları için geçerlidir; `HKLM\SOFTWARE\StickIn\AutoSignIn` değerinde
durur (0 = kapalı).

## Dil

Kilit ekranı, `StickInKey.exe` ve kurulum Türkçe veya İngilizce. Varsayılan Windows dilidir (Türkçe ise Türkçe, değilse
İngilizce). Değiştirmek için `StickInKey.exe` → `[4] Language / Dil`, ya da yönetici olarak
`StickInKey.exe --language tr|en|auto`. Ayar `HKLM\SOFTWARE\StickIn\Language` değerinde durur; kilit ekranı bir sonraki
kilitlemede kullanır.

## Derleme

GitHub Actions her push'ta Windows'ta derler (`.github/workflows/build.yml`): `Debug|x64` ve `Release|x64`,
`/W4 /WX`, statik CRT. Release çıktıları run sayfasında `stickin-x64` artifact'i olarak iner.

Testler: `tests/UsbKeyTests.cpp` aynı workflow'da derlenip yönetici olarak çalışır (98 kontrol). Geçici bir yerel
kullanıcı ve LSA kaydı oluşturur, sonunda siler; USB bellek yerine sahte seri numaralı klasörler kullanır.
Kapsam: hesap türü tespiti, anahtar dosyası formatı ve bozuk dosyalar, kayıt şifreleme/çözme, başka seri
numaralı bellekteki kopya, kopya + asıl birlikte, başka kullanıcının belleği, seri numarasız bellek, blok ve
yeniden kayıt, parola uzunluk sınırları, kayıt silme, sürücü türü (USB / kart okuyucu), başarısız girişten sonraki
bastırma (`RetryGate`). Microsoft hesabına bağlı kullanıcı CI'da kurulamadığı için
orada test edilmiyor; VM'de gerçek hesapla elle doğrulandı.

Lokal: Visual Studio 2022 (v143), kökteki `StickIn.sln` (provider `src/provider`, tool `src/tool`,
ortak kod `src/shared`), x64. Çıktılar `x64/<Config>/StickIn.dll` ve `StickInKey.exe`.

## Sürüm ve yayın

`vX.Y.Z` etiketi atılınca CI sürümü `src/shared/Version.h`'ye yazar (dosya özelliklerinde ve kurulum başlığında görünür),
test eder, paketler ve **taslak** bir GitHub Release açar: `StickIn-vX.Y.Z-x64-setup.exe`,
`StickIn-vX.Y.Z-x64.zip` ve `SHA256SUMS.txt`.
Repo public olunca zip ve iki dosya için build provenance attestation da eklenir; indiren kişi
`gh attestation verify StickIn-vX.Y.Z-x64.zip -R burakxrd/stickin` ile dosyanın bu repodan, bu CI'da derlendiğini
doğrulayabilir. Taslak elle yayınlanmadan kimse görmez. Etiketsiz derlemeler 0.0.0'dır.

## Güvenlik açığı bildirme

Açıkları herkese açık bir issue ile değil, gizli olarak bildirin: repodaki **Security** sekmesi →
**Report a vulnerability**. Ayrıntılar (neleri eklemeli, kapsam): [SECURITY.md](SECURITY.md).

## Lisans

MIT (`LICENSE`). Microsoft'un MIT lisanslı örneğinden türetilen kısımlar için `THIRD-PARTY-NOTICES.txt`.

## Kurulum

[Releases](https://github.com/burakxrd/stickin/releases) sayfasından `StickIn-vX.Y.Z-x64-setup.exe` dosyasını
indirin, `SHA256SUMS.txt` ile karşılaştırın (PowerShell'de `Get-FileHash StickIn-*.exe`). Paketler henüz imzalı
değil; "Windows kişisel bilgisayarınızı korudu" uyarısı çıkarsa **Ek bilgi → Yine de çalıştır** seçin ya da açmadan
önce dosyaya sağ tıklayıp **Özellikler** → **Engellemeyi kaldır** → **Tamam**. Akıllı Uygulama Denetimi açık
bilgisayarlarda Windows imzasız dosyaları istisnasız engeller, StickIn orada çalışmaz (ayrıntı:
[docs/SIGNING.md](docs/SIGNING.md)).

Kurulum programı dosyaları `C:\Program Files\StickIn` klasörüne koyar ve paketteki `install.ps1`'i çalıştırır.
Son sayfadaki "Şimdi USB anahtar oluştur" kutusu `StickInKey.exe`'yi açar; kutuyu kaldırdıysanız ya da sonra
yeni anahtar gerekirse: Başlat menüsü → **StickIn anahtar aracı** → `1`. Sessiz kurulum: `/VERYSILENT /SUPPRESSMSGBOXES`, geri yükleme noktası
istenmiyorsa ek olarak `/MERGETASKS="!restorepoint"`. Çıkış kodu 20: dosyalar kopyalandı ama oturum açma seçeneği
eklenemedi.

Kurulum programı olmadan: `StickIn-vX.Y.Z-x64.zip` aynı dosyaları içerir. Zip'in engelini aynı yolla kaldırıp
İndirilenler klasörüne açın, USB belleği takın ve `Install.cmd`'ye çift tıklayın. Denenen dalın paketleri CI
artifact'leri `stickin-setup-x64` ve `stickin-x64`'tür.

İki yol da aynı adımları yapar:

1. **Geri yükleme noktası:** bilgisayar başına bir kez oluşturulur. Sistem Geri Yükleme kapalıysa açmak için izin
   istenir. Windows'un "24 saatte bir" sınırı bu tek çağrı için kaldırılır, oluşan nokta listede doğrulanır ve tarihi
   `HKLM\SOFTWARE\StickIn\RestorePointCreated` değerine yazılır. Sonraki kurulum ve güncellemeler bu notu görür
   ve yeni nokta denemez. Nokta oluşturulamazsa kurulum, kullanıcı açıkça onaylamadıkça yapılmaz.
2. **Kurulum:** DLL `System32`'ye kopyalanır (eski DLL kilitliyse `StickIn.dll.<id>.old` olarak kenara alınır; sonraki kurulum veya kaldırma bunları siler), eski Microsoft
   örnek CLSID'si silinir, provider kaydedilir.
3. **USB anahtar:** istenirse `StickInKey.exe` hemen açılır: sürücü → kullanıcı → parola. Tool parolayı
   Windows'a doğrulatır ve sonunda anahtarı test eder.

Güncelleme için yeni kurulum programını (ya da yeni zip'teki `Install.cmd`'yi) çalıştırın; anahtarlar korunur.
Eski (v1, DPAPI) `winlogin.key` dosyaları bu sürümle çalışmaz. Tool ile yeniden oluşturun.

## Kaldırma

**Ayarlar → Uygulamalar → Yüklü uygulamalar → StickIn → Kaldır** (zip paketinde `Uninstall.cmd`): tüm kullanıcıların saklı kayıtlarını (`StickInKey.exe --remove-all`), provider kaydını,
blok listesini, StickIn olay günlüğünü ve DLL'i siler. Geri yükleme noktası notu kalır, yeniden kurulumda tekrar nokta oluşturulmaz.
USB'deki `winlogin.key` artık işe yaramaz, silinebilir.

Elle: `StickInKey.exe` → `[2]`, sonra `Unregister.reg`, oturumu kapatıp açtıktan sonra DLL'i silin.

## Kurtarma (LogonUI açılmazsa)

Bu provider parola tile'ını gizlemez, normalde parola ile giriş hep mümkündür. LogonUI çökerse:

1. Kurtarma ekranını açın: giriş ekranı geliyorsa Shift basılıyken **Yeniden başlat**. Hiç gelmiyorsa açılışı
   (Windows logosu görününce) güç düğmesine basılı tutarak üst üste iki kez kesin; üçüncü açılışta Windows tanılama
   yapar ve "Otomatik Onarım" ekranında **Gelişmiş seçenekler**'i sunar. Windows 11'in yeni sürümleri (26100,
   VM'de denendi) tanılamadan sonra bir sorun bulamazsa menüyü göstermeden normal açılabilir; o zaman başka bir
   bilgisayarda hazırlanan Windows kurulum veya kurtarma USB'sinden açıp **Bilgisayarınızı onarın** seçin.
2. Sorun Gider → Gelişmiş seçenekler. En kolayı **Sistem Geri Yükleme**: kurulumun oluşturduğu "StickIn
   kurulumundan önce" noktasını seçin. O nokta yoksa veya işe yaramazsa **Komut İstemi** ile devam edin.
3. `reg load HKLM\OFF C:\Windows\System32\config\SOFTWARE`
4. `reg delete "HKLM\OFF\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}" /f`
5. `reg unload HKLM\OFF`, sonra `wpeutil reboot`.

(WinRE'de sistem sürücüsü `C:` dışında bir harf alabilir, `dir D:\Windows` ile kontrol edin. Disk BitLocker ile
şifreliyse Windows önce BitLocker kurtarma anahtarını ister; bazı sürümlerde Komut İstemi bir yönetici hesabının
parolasını da sorar. Adımlar Windows 11 26100 WinRE'sinde denendi: StickIn kaydı silindi, sonraki açılışta LogonUI
StickIn'i yüklemedi.)

## VM'de test planı

Gerçek makineye kurmadan önce KVM/virt-manager üzerinde bir Windows VM'de. Aşağıdaki senaryolar Windows 11 (26300)
VM'de doğrulandı; Microsoft hesabı dışındakiler Windows 10 22H2 (19045) VM'de de geçti (bkz. sonraki bölüm).

1. **Kurmadan önce snapshot alın.**
2. Gerçek bellek yerine sanal bellek kullanılabilir: raw imaj, `bus='usb' removable='on'` ve `<serial>` ile
   (`virsh attach-device --live`). Windows bu seriyi donanım seri no olarak görür.
3. Kurulum + provisioning.
4. Senaryolar:
   - [x] Soğuk açılış, USB takılı: perde bekleniyor, kalkınca Enter'sız giriş.
   - [x] Win+L, USB takılı: kilit ekranı görünüyor mu (hemen açılmamalı), perde kalkınca giriş?
   - [x] Kilit ekranı açıkken USB takma: hemen giriş.
   - [x] USB yok: tile'da "algılanmadı", parola tile'ı çalışıyor.
   - [x] Anahtar dosyasını başka bir flash'a kopyala: "eşleşmiyor" mesajı, giriş yok.
   - [x] Kopya takılıyken asılı da tak: giriş yapılıyor.
   - [x] Windows parolasını değiştir, USB ile dene: tek başarısız deneme, sonra "bloklandı" mesajı;
         Olay Görüntüleyicisi → Security 4625 sadece **bir** kez.
   - [x] Tool ile yeniden kayıt: blok kalkıyor, giriş çalışıyor.
   - [x] Standart kullanıcıyla `L$StickIn_*` okunamıyor (`LsaOpenPolicy` → hata 5). Yönetici okuyabiliyor (beklenen).
   - [x] İkinci yerel kullanıcı ekle: tile sadece kayıtlı kullanıcıda çıkıyor.
   - [x] (Eski sürüm, Microsoft hesabı desteğinden önce) Anahtarı olan yerel hesabı Microsoft hesabına bağla: tile "sadece yerel hesaplar" diyor, otomatik giriş yok,
         "Giriş"e basınca parola gönderilmiyor (yeni 4625 yok), PIN ile giriş çalışıyor, tool anahtar oluşturmayı reddediyor.
   - [x] Yerel hesap + Windows Hello PIN: PIN'le girilmiş olsa da kilitte bizim tile varsayılan, perde kalkınca
         otomatik giriş; PIN seçiliyken USB takılınca giriş; USB yokken "Oturum açma seçenekleri"nde PIN ve parola duruyor.

### Windows 10 22H2 sonuçları (2026-12-09)

Gözetimsiz kurulan Win10 Pro 22H2 (19045, Türkçe, BIOS/MBR, TPM yok) VM'de, CI paketinin `Install.cmd`'si ile:

- Kurulum: Sistem Geri Yükleme kapalıydı; açıldı, nokta oluşturuldu, provider kaydedildi, `StickInKey.exe` anahtarı
  oluşturup doğruladı.
- Win+L, soğuk açılış, kilit ekranındayken takma, USB yok mesajı, kopya anahtar ("eşleşmiyor"), kopya + asıl,
  parola değişikliği (tek 4625, sonra blok; çıkar-tak ve "→" yeni deneme yapmıyor), yeniden kayıt, standart
  kullanıcıyla LSA (`LsaOpenPolicy` → 5), ikinci yerel kullanıcı (tile sadece kayıtlı SID'de), oturum kapatma
  sonrası giriş ekranında otomatik giriş, PIN (seçenekler listesinde USB + PIN + parola; PIN seçiliyken takma
  giriş yapıyor; PIN ile girdikten sonra kilitte bizim tile varsayılan), İngilizce arayüz, `Uninstall.cmd`
  (DLL, CLSID, LSA kaydı silindi, kilit ekranında tile yok): hepsi Windows 11'deki gibi çalıştı.
- İz kaydı Win11 ile aynı çağrı sırasını gösteriyor: perde kalkarken `SetSelected userLifted=1` →
  `CredentialsChanged` → `GetCredentialCount autologon=1`. Takma olayından girişe ~15 ms.
- Microsoft hesabına bağlı yerel hesap (parolalı gerçek hesap): tool hesabı tanıyıp uyarıyor, parolayı
  `MicrosoftAccount\e-posta` ile doğruluyor; Win+L, kilit ekranındayken takma, soğuk açılış ve ağ bağlantısı
  yokken USB ile giriş çalışıyor (`serialize msa`, olay 100, yeni 4625 yok). Parola internetten değiştirildikten
  sonra: eski parolalı anahtar hem kilit açmada hem sıfırdan girişte kabul edildi (4624 type=11, önbellek). Yeni
  parolayla bir kez girildikten (type=2) sonra anahtar tek denemede reddedildi (0xC000006D / 0xC000006A), olay 101,
  bloklandı; yeniden takınca deneme yok.
- Aynı Microsoft hesabı testi Windows 11 (26300) VM'de de (2026-12-10): tool hesabı tanıdı ve uyardı; kilit
  ekranında takma, Win+L, ağ kapalıyken ve soğuk açılışta USB ile giriş çalıştı (hepsi 4624 type=11). Parola
  internetten değişince eski anahtar yine önbellekle kabul edildi; yeni parolayla bir girişten sonra tek denemede
  reddedildi (0xC000006D / 0xC000006A), olay 101, bloklandı, yeniden takınca deneme yok.
- Hata nedenini anlatan tile mesajları (Windows 11, standart kullanıcı `deneme`): "sonraki girişte değiştir"
  (Windows'un penceresi, sonra bizim tile metni), kilitli hesap, devre dışı hesap, izinli giriş saati yok
  (0xC000006E / 0xC000006F): her birinde doğru metin hem pencerede hem tile'da; tek deneme, anahtar bloklanmadı.
  Kısıtlama kaldırılıp bellek yeniden takılınca giriş çalıştı.
- Güvenlik incelemesi düzeltmeleri (Windows 11, 2026-12-10): NTFS bellekte `winlogin.key` →
  `\\127.0.0.1\C$\...` sembolik linki: kilit ekranı "algılanmadı" dedi, SMB oturumu açılmadı.
  `winlogin.key.tmp` → `C:\Users\Public\leak.bin` linkiyle anahtar oluşturma: linkler silindi, gerçek dosya
  yazıldı, `leak.bin` oluşmadı. Uninstall, `ProgramData\StickIn` içindeki junction'ın hedefine dokunmadı;
  klasörün kendisi junction iken kurulum linki kaldırıp kilitli bir klasör oluşturdu
  (`O:BAG:SYD:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)`). NLA kapalı RDP giriş ekranında, bellek takılıyken
  provider `remote session, not offered` dedi; konsolda soğuk açılış ve FAT bellekle giriş çalıştı.
- Dışarıda kalma senaryoları (2026-12-10, standart kullanıcı `ikinci`): "sonraki girişte değiştir" (0xC0000224),
  süresi dolmuş parola (0xC000006E/0xC0000071, VM saati ileri alınarak), kilitli hesap (0xC0000234, eşik 3),
  devre dışı hesap (0xC000006E/0xC0000072): her birinde tek deneme, olay 102, anahtar bloklanmadı,
  `BadPasswordAttempts` artmadı, yeniden takmadan tekrar deneme yok. Kilit süresi dolunca ve hesap yeniden
  etkinleşince anahtar çalıştı. Parola değiştirme akışı parola tile'ından tamamlandı; ardından eski parolalı
  anahtar tek 4625 ile bloklandı (olay 101, sayaç 1). StickIn.dll yerinden kaldırıldığında ve rastgele baytlarla
  değiştirildiğinde kilit ekranı PIN/parola ile normal açıldı. B belleği takılınca LogonUI `ikinci`'den `test`'e
  geçip giriş yaptı.
