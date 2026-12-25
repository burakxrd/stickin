# StickIn: teknik ayrıntılar

Kullanım için [README](../README.tr.md). Bu belge nasıl çalıştığını, sınırları ve geliştirme bilgisini anlatır.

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

## Giriş davranışı

| Durum | Ne olur |
|---|---|
| Açılışta veya Win+L'de USB takılı | Kilit ekranı görünür. Perde kaydırılınca (tuş, tık veya kaydırma) Enter'a basmadan giriş yapılır. Sadece fare oynatmak perdeyi kaldırmaz, giriş de olmaz. |
| Ekran açıkken USB takılır | Hemen giriş yapılır (bir kez). |
| Uykudan / hazırda beklemeden dönüş, ya da ekran açıldıktan veya uyandıktan sonraki ilk 20 sn içinde beliren USB | Takılmış sayılmaz, kendi kendine giriş olmaz: Windows uyanınca belleği yeniden tanıtır, açılışta da geç bağlayabilir. Perde kaldırılınca giriş yapılır. |
| Perde, tile yüklenmeden kaldırıldı (ör. kurulumdan sonraki ilk kilitlemede yavaş açılış) | Otomatik giriş olmaz; giriş düğmesi odaklıdır, Enter veya Space ile girilir. |
| Başka kullanıcı seçiliyken USB takılır | LogonUI anahtarın kullanıcısına geçer ve giriş yapar. |
| Birden fazla bellek takılı (ör. kopya + asıl) | Kullanıcının SID'sini taşıyan her bellek denenir; asıl olan açar. |
| USB yok | Tile'da "USB anahtar algılanmadı" yazar. Parola tile'ı "Oturum açma seçenekleri"nden kullanılabilir. |
| USB sürücü yanıt vermiyor (bozuk ya da çok yavaş) | Her sürücü ayrı thread'de okunur, en fazla 2 sn beklenir. Tile'da "Bir USB sürücü yanıt vermiyor" yazar; PIN, parola ve diğer bellekler çalışır. |
| Başka kullanıcının / kopya / eski anahtar | Tile'da neden yazar, giriş denenmez. |
| Hesap domain / iş / okul hesabı | Tile'da "sadece yerel ve Microsoft hesaplarıyla çalışır" yazar, giriş denenmez. |
| Parola değişmiş | Tek deneme reddedilir, anahtar bloklanır, tile'da yeniden kayıt mesajı çıkar. |
| Hesap kilitli / devre dışı / süresi dolmuş, giriş saati veya bilgisayar kısıtlaması | Tile nedeni ve ne yapılacağını yazar (ör. "Çok fazla yanlış parola denendiği için hesap bir süreliğine kilitlendi. Kilit kalkınca USB'yi çıkarıp takın…"). Anahtar bloklanmaz, yanlış parola sayacı artmaz; kullanıcının kendi belleği çıkarılıp takılana kadar yeniden denenmez (başka birinin belleği ya da kopya bunu açmaz). Kısıtlama kalkınca anahtar yine çalışır. |
| Parolanın süresi dolmuş / "sonraki girişte değiştir" | Önce Windows'un kendi penceresi çıkar, sonra tile ne yapılacağını yazar: StickIn parolayı değiştiremez; "Oturum açma seçenekleri" → parola simgesi → şu anki parola, Windows yeni parolayı sorar; ardından anahtarı tool ile yeniden oluşturun. Anahtar bloklanmaz. |
| StickIn.dll silinmiş veya bozuk | LogonUI sağlayıcıyı yükleyemez, atlar; PIN ve parola normal çalışır. |

## Sınırlamalar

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

## Perde ve autologon (Windows 11 ve 10'da gözlenen)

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

## Kurtarma komutu

Kurulum `stickin-off.cmd` dosyasını Windows klasörüne koyar, kaldırma siler. Komut, içinde bulunduğu Windows'un kayıt
defterinden yalnızca oturum açma seçeneğinin kaydını siler; anahtarlar ve saklanan parolalar kalır, kurulum yeniden
çalıştırılınca StickIn geri gelir. Güvenli Mod'da yönetici olarak da çalışır. `/quiet`: soru sormaz, yeniden başlatmaz.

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

## Ayarlar (`HKLM\SOFTWARE\StickIn`)

| Değer | Tür | Anlamı |
|---|---|---|
| `AutoSignIn` | DWORD | 0: otomatik giriş kapalı. Yoksa ya da başka bir değerse açık. `StickInKey.exe --auto-sign-in on\|off` |
| `Language` | SZ | `tr` ya da `en`. Yoksa Windows dili. `StickInKey.exe --language tr\|en\|auto` |
| `Trace` | DWORD | 1: iz kaydı `C:\ProgramData\StickIn\trace.log` dosyasına yazılır (parola yazılmaz). |

`StickInKey.exe --remove-all` bütün kullanıcıların saklanan parolalarını siler (kaldırma bunu kullanır). Hepsi yönetici ister.

## Kurulumun yaptıkları

İki yol da aynı adımları yapar:

1. **Geri yükleme noktası:** bilgisayar başına bir kez oluşturulur. Sistem Geri Yükleme kapalıysa açmak için izin
   istenir. Windows'un "24 saatte bir" sınırı bu tek çağrı için kaldırılır, oluşan nokta listede doğrulanır ve tarihi
   `HKLM\SOFTWARE\StickIn\RestorePointCreated` değerine yazılır. Sonraki kurulum ve güncellemeler bu notu görür
   ve yeni nokta denemez. Nokta oluşturulamazsa kurulum, kullanıcı açıkça onaylamadıkça yapılmaz.
2. **Kurulum:** DLL `System32`'ye kopyalanır (eski DLL kilitliyse `StickIn.dll.<id>.old` olarak kenara alınır; sonraki kurulum veya kaldırma bunları siler), eski Microsoft
   örnek CLSID'si silinir, provider kaydedilir.
3. **USB anahtar:** istenirse `StickInKey.exe` hemen açılır: sürücü → kullanıcı → parola. Tool parolayı
   Windows'a doğrulatır ve sonunda anahtarı test eder.

Sessiz kurulum: `/VERYSILENT /SUPPRESSMSGBOXES`, geri yükleme noktası istenmiyorsa ek olarak
`/MERGETASKS="!restorepoint"`. Çıkış kodu 20: dosyalar kopyalandı ama oturum açma seçeneği eklenemedi.

## Derleme

GitHub Actions her push'ta Windows'ta derler (`.github/workflows/build.yml`): `Debug|x64` ve `Release|x64`,
`/W4 /WX`, statik CRT. Release çıktıları run sayfasında `stickin-x64` artifact'i olarak iner.

Testler: `tests/UsbKeyTests.cpp` aynı workflow'da derlenip yönetici olarak çalışır. Geçici bir yerel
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
Dosyalara build provenance attestation da eklenir; indiren kişi
`gh attestation verify StickIn-vX.Y.Z-x64.zip -R burakxrd/stickin` ile dosyanın bu repodan, bu CI'da derlendiğini
doğrulayabilir. Taslak elle yayınlanmadan kimse görmez. Etiketsiz derlemeler 0.0.0'dır.
