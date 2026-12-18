# Parola + USB bellek (2FA) modu: tasarım

Tarih: 2026-12-18. Durum: kullanıcı onayı bekliyor. TODO.md "Proje 1".

## Niyet

Bugün StickIn kilit ekranındaki parolanın yerine geçiyor: bellek takılıysa ve perde kaldırılırsa giriş
oluyor. Yeni mod bunun yerine **ikinci adım** olacak: kilit ekranından girmek için hem parola hem bellek
gerekecek. Amaç gerçek iki adımlı doğrulama, yani Windows'un kendi parola ve PIN yolları da kapanacak.

Kullanıcının iki kaygısı tasarımı belirliyor:

1. **Dışarıda kalma.** Kullanıcı bunu bozulan bir bellekle bizzat yaşadı. Kurtarma yolu olmayan bir 2FA
   kabul edilmiyor. Kurtarma yolu kurulumda gerçekten denenmeden kapı kapanmayacak.
2. **Güven.** Bir kilit ekranı bileşeni, yabancı birinin bilgisayarına giriş yolunu değiştiriyor. Kullanıcı
   "veri bir yere gidiyor mu" sorusunun cevabını kendisi doğrulayabilmeli. Söz değil, kontrol edilebilir
   kanıt gerekiyor.

## Hedefler

- Kilit ekranında (CPUS_LOGON, CPUS_UNLOCK_WORKSTATION) parola + bellek ile giriş.
- Bellek veya parola hatalıysa tek ve aynı mesaj: TR "USB bellek veya parola hatalı", EN "USB stick or
  password is wrong". Hangisinin hatalı olduğu söylenmez.
- Bellek geçersizse parola Windows'a hiç gönderilmez. Kullanıcıya yine aynı mesaj gösterilir, böylece hesabın
  yanlış parola sayacı boşuna artmaz.
- Parola hatasını Windows bildirir (ReportResult). Yanlış parola sayacı ve hesap kilitleme politikası
  Windows'ta normal işler.
- Parola makinede saklanmaz.
- Windows'un parola ve PIN kutucukları kilit ekranında gizlenir (`ICredentialProviderFilter`).
- Kurtarma TOTP ile yapılır (RFC 6238, sadece kurtarma için): belleği olmayan kullanıcı parola + TOTP koduyla
  girer.
- Parola unutulduysa: geçerli bir bellek ya da geçerli bir TOTP kodu, Windows'un kutucuklarını bir giriş için
  geri açar. Böylece Windows'un parola sıfırlama yolları (güvenlik soruları, Microsoft hesabı sıfırlama)
  görünür.
- Yedek bellek: aynı kullanıcı için ikinci bir bellek kaydedilebilir.
- Açılış tatbikatı (zorunlu): filtre, kullanıcı kilit ekranında (a) parola + bellek ve (b) bellek çıkarılmışken
  parola + TOTP ile birer gerçek giriş yapmadan açılmaz.
- Aylık tatbikat (isteğe bağlı): kullanıcı tool'da açar. Hatırlatmayı kilit ekranındaki StickIn kutucuğu
  yapar ve atlanabilir.
- Güven kanıtları: DLL ve tool ağ kodu içermez. CI, ağ kütüphanesi import eden bir build'i kırar. README,
  kullanıcının `dumpbin /imports` ile bunu kendisinin nasıl doğrulayacağını anlatır.

## Hedef olmayanlar

- RDP, ağ paylaşımı, `runas`, UAC istemleri (CPUS_CREDUI) ve Microsoft hesabının web girişi korunmaz. Bunlar
  yalnız parola istemeye devam eder ve README'de açıkça yazılır.
- Domain ve Entra ID hesapları (bugün de reddediliyor).
- Kurtarma kodları ve e-posta doğrulaması (kullanıcı reddetti: kurtarma kodlarını kimse kullanmıyor, e-posta
  kilit ekranında internet ve makinede saklanan bir SMTP parolası gerektirir).
- Her girişte TOTP istenmesi (üç adımlı mod). İleride ayrı bir mod olarak eklenebilir.
- Tool'un tamamının yeni etkileşimli stile taşınması: TODO "Proje 2". Bu projede yalnız yeni ekranlar o
  stilde yazılır.

## Anti-hedefler (çalışsa bile başarısızlık sayılır)

- Kurulum, güncelleme, bozuk DLL veya bozuk bellek yüzünden kullanıcının kilit ekranında dışarıda kalması.
- Herhangi bir verinin makineden çıkması, ya da DLL'de veya tool'da ağ kodu bulunması.
- Sadece-USB modunun bugünkü, VM'de doğrulanmış davranışının bozulması.
- Hatalı girişte hangi adımın yanlış olduğunun mesajdan, süreden ya da olay günlüğünden (yönetici dışındakilere)
  anlaşılması.

## Kısıtlar

- `ICredentialProviderFilter` kullanıcı ayırt etmez: sağlayıcıları bütün kullanıcılar için gizler. Bu yüzden
  mod **bilgisayarın tamamı için** geçerlidir.
- Tek DLL: filtre, sağlayıcı ile aynı `StickIn.dll` içinde durur. DLL eksikse veya yüklenemiyorsa filtre de
  çalışmaz ve Windows'un yolları geri gelir. Bu bilinçli bir "bozulunca açık kal" kararı.
- Sağlayıcı uzak oturumlarda kendini sunmuyor (`IsRemoteSession`). Filtre de uzak oturumda hiçbir şeyi
  gizlememeli, yoksa RDP tamamen kapanır.
- Sadece x64. Derleme CI'da yapılıyor (`/W4 /WX`, statik CRT). Birim testleri yönetici olarak çalışıyor.
- Bütün metinler TR ve EN (`Lang`), olay günlüğü mesajları `Messages.mc` dosyasında.
- Her değişiklik Win10 ve Win11 VM'lerinde FAT **ve** NTFS bellekle denenir (974d2eb dersi).

## Yaklaşımlar

- **A. Aynı DLL, aynı kutucuk, mod ayarıyla (seçildi).** `HKLM\SOFTWARE\StickIn\Mode` ile sadece-USB ve
  parola + bellek modları arasında seçim yapılır. Filtre aynı DLL'de ayrı bir COM nesnesidir. Bellek algılama,
  InsertGate, olay günlüğü ve kurulum kontrolleri ortak kalır. Kullanıcının gerekçesi: tek DLL'i kontrol etmek
  daha kolay. Bedeli: sadece-USB kodunun içine mod dalları giriyor, bu yüzden iki modun da birim testi olacak.
- **B. Aynı DLL'de ikinci sağlayıcı (ayrı CLSID).** Sadece-USB kodu hiç değişmezdi. Ama sağlayıcı ve kutucuk
  kodu kopyalanır, kurulum iki sağlayıcıdan doğru olanı seçmek zorunda kalır, bir hatada iki kutucuk birden
  görünebilir. Seçilmedi.
- **C. Windows'un parola sağlayıcısını sarmalamak.** Windows'un parola ekranı ve sıfırlama bağlantısı hazır
  gelirdi. Ama Windows sürümleri arasında kırılgan, PIN'i kapsamıyor ve TOTP alanı yine bizim kodumuz olurdu.
  Kilit ekranını bozma riski en yüksek seçenek. Seçilmedi.
- **Elenen:** filtreyi ayrı bir DLL'e koymak. Sağlayıcı DLL'i bozulunca filtre çalışmaya devam eder ve
  kullanıcı dışarıda kalır.

## Kararlaştırılan tasarım

### Mod

- `HKLM\SOFTWARE\StickIn\Mode` (REG_DWORD): 0 ya da yok = sadece-USB (bugünkü davranış), 1 = parola + bellek.
- Ayarı yalnız tool değiştirir (yönetici). Kurtarma için README'de WinRE'den `Mode` değerini silme adımı yer
  alır.
- Mod 1'e geçince sadece-USB modunun LSA'daki parola kayıtları (`L$StickIn_<SID>`) silinir. Bu modda
  makinede parola saklanmaz. Mod 0'a geri dönülürse sadece-USB anahtarlarının yeniden oluşturulması gerekir.
  Tool bunu söyler.

### Kayıt ve doğrulama (parola saklanmadan)

- Bellekteki `winlogin.key` biçimi aynı kalır (token + SID).
- Makinede kullanıcı başına bir doğrulama kaydı tutulur:
  `V = HMAC-SHA256(K, "StickIn 2FA verify")`, burada `K = HMAC-SHA256(token, "StickIn v2" || serial || SID)`
  (bugünkü türetme). `V` ve bir kayıt kimliği LSA private data olarak saklanır (yalnız SYSTEM ve
  Administrators okuyabilir). Karşılaştırma sabit sürede yapılır.
- Yedek bellek: aynı SID için birden fazla `V` (bellek başına bir kayıt kimliği). Mevcut "26 belleği dene"
  mantığı aynen kullanılır.
- Parola değişince kayıt bozulmaz, çünkü parolayla bir ilgisi yok.
- Sadece-USB modundaki "yanlış parolada kaydı blokla" bu modda yoktur.

### Kilit ekranı kutucuğu

- Alanlar (`common.h`): mevcut alanlara ek olarak parola alanı (`CPFT_PASSWORD_TEXT`), TOTP alanı
  (`CPFT_EDIT_TEXT`, kurtarma durumunda görünür), bir komut bağlantısı ("Belleğim yanımda değil" ↔ "Bellekle
  gir") ve bir komut bağlantısı ("Parolamı unuttum").
- Normal akış: kullanıcı parolayı yazar ve gönderir. `GetSerialization`, bellek doğrulanmazsa parolayı
  göndermez, tek mesajı gösterir ve parola alanını temizler. Bellek doğrulanırsa parola Windows'a gider.
  Windows'un reddi de aynı tek mesajla gösterilir. Hesap kilitli, devre dışı, parolanın süresi dolmuş gibi
  diğer `ReportResult` durumları bugünkü `FailureMessage` metinleriyle gösterilir.
- Bu modda perde ve otomatik giriş mantığı devre dışıdır. Giriş her zaman kullanıcı gönder'e bastığında olur.
- Kurtarma akışı: "Belleğim yanımda değil" TOTP alanını açar. Parola + TOTP doğrulanırsa (aşağıda) parola
  gönderilir. TOTP yanlışsa parola gönderilmez. Mesaj aynı biçimde tek ve geneldir: "Kod veya parola hatalı".
- "Parolamı unuttum": geçerli bir bellek takılıysa ya da geçerli bir TOTP girildiyse Windows'un kutucuklarını
  bir giriş için geri açar (Filtre bölümüne bakın).

### TOTP

- RFC 6238: HMAC-SHA1, 6 hane, 30 saniye, ±1 adım tolerans. Bütün yaygın authenticator uygulamalarıyla
  uyumlu.
- Gizli anahtar 20 bayt rastgele değer, kullanıcı başına, LSA private data olarak saklanır.
- Tekrar kullanım yok: kabul edilen son zaman adımı saklanır, aynı ya da daha eski adım reddedilir.
- Deneme sınırı: yanlış kodlar kullanıcı başına sayılır ve sayaç HKLM'de tutulur (yeniden başlatma sıfırlamaz).
  5 yanlıştan sonra artan bekleme süresi uygulanır. Bekleme sırasında kutucuk ne kadar kaldığını söyler.
- Kurulum: tool gizli anahtarı üretir, konsolda bir QR kodu (`otpauth://totp/...`) ve base32 metni gösterir,
  ardından uygulamadan bir kod ister. Kod doğrulanmadan kayıt tamamlanmaz.

### Filtre

- `ICredentialProviderFilter`, aynı DLL'de ve kendi CLSID'siyle, `Credential Provider Filters` altında
  kayıtlı.
- Yalnız şu koşulların **hepsi** sağlanırsa Windows'un parola ve PIN sağlayıcılarını gizler (diğer
  sağlayıcılar, örneğin parmak izi ve yüz, de 2FA'yı atlattığı için onlar da gizlenir; StickIn dışındaki her
  sağlayıcı):
  - `Mode` = 1,
  - senaryo CPUS_LOGON ya da CPUS_UNLOCK_WORKSTATION, ve oturum uzak oturum değil,
  - kayıtlı her kullanıcının açılış tatbikatı tamamlanmış,
  - giriş yapabilen her hesap kayıtlı (aşağıda "Kullanıcıların kapsamı"),
  - "bir giriş için aç" bayrağı etkin değil.
- "Bir giriş için aç" bayrağı: `HKLM\SOFTWARE\StickIn\OpenOnce`. Sağlayıcı (LogonUI içinde SYSTEM olarak
  çalışır) bu bayrağı yazar. *(Karar, tasarımcı:)* bayrak yalnız Windows'un **parola** sağlayıcısını geri açar
  (sıfırlama bağlantısı orada). PIN, parmak izi ve yüz kapalı kalır, yoksa "bellek + PIN" gibi parolasız bir
  yol açılırdı. StickIn, Windows kutucuğundan yapılan girişin sonucunu göremediği için bayrak "kullanılınca"
  değil, **süreyle** biter: 10 dakika, ayrıca StickIn kutucuğu bir sonraki başarılı girişte temizler. Kesin
  mekanizma risk 1'in spike'ına bağlı.
- Bilinen bedel: bayrak bütün kullanıcılar için açar (filtre kullanıcı ayırt etmez), ama açılan yol yine
  parola ister.
- "Parolamı unuttum" bir belleğin ya da kodun geçerli olup olmadığını belli eder. *(Karar, tasarımcı:)* kabul:
  belleği elinde tutan zaten belleğe sahip; TOTP denemeleri aynı deneme sınırına sayılır.
- Parolanın süresi dolmuşsa ya da değiştirilmesi gerekiyorsa (`ReportResult` STATUS_PASSWORD_EXPIRED /
  STATUS_PASSWORD_MUST_CHANGE, bellek doğrulanmışken) *(karar, tasarımcı:)* sağlayıcı "bir giriş için aç"
  bayrağını kendisi yazar ve kullanıcıya Windows'un parola kutucuğundan değiştirmesini söyler. StickIn parola
  değiştirme akışını kendisi yazmaz.

### Disk şifreleme şartı

- Karar (kullanıcı): 2FA modu, sistem sürücüsünde BitLocker koruması açık değilse açılmaz. BitLocker kapalıyken
  WinRE'den kayıt silinip geçilebildiği için mod göstermelik kalırdı. Windows Home'daki "Cihaz şifreleme" de
  altta BitLocker kullandığı için aynı kontrolle yakalanır.
- Kontrol basit tutulur: sistem sürücüsü için `Win32_EncryptableVolume` (WMI, `root\CIMV2\Security\MicrosoftVolumeEncryption`)
  `ProtectionStatus` = 1. Yalnız tool modu açarken kontrol eder. Sağlayıcı ve filtre kontrol etmez (sonradan
  kapatılırsa mod çalışmaya devam eder, tool bir sonraki açılışta uyarır).
- Kullanıcının talimatı: bu kontrol güvenilir şekilde yapılamazsa (yanlış ret, sürüme göre değişen davranış)
  kurucu bu bölümü iptal edebilir. O durumda README ve tool yalnız uyarır.

### Kullanıcıların kapsamı

- Tool, bilgisayarda giriş yapabilen ve kaydı olmayan (bellek kaydı + TOTP) bir yerel hesap ya da Microsoft
  hesabı varken modu açmayı reddeder. Hangi hesapların eksik olduğunu adıyla gösterir.
- *(Karar, tasarımcı:)* sonradan eklenen ya da yeniden etkinleştirilen hesaplar için filtre her çağrıda hesapları
  kendisi sayar. Kaydı olmayan, giriş yapabilen bir hesap varsa hiçbir şeyi gizlemez ve bunu olay günlüğüne
  yazar (açık kal). Hesap eklemek yönetici işi olduğu için bu bir saldırı yolu değil.
- "Giriş yapabilen hesap": etkin yerel kullanıcılar. Devre dışı hesaplar, Guest, DefaultAccount,
  WDAGUtilityAccount ve sistem hesapları sayılmaz. Gizli hesaplar (SpecialAccounts\UserList) da sayılır,
  çünkü yine giriş yapabilirler.

### Açılış tatbikatı

- Tatbikat durumu kullanıcı başına HKLM'de tutulur: bellekle giriş tamam, TOTP ile giriş tamam.
- Bayrakları sağlayıcı, ilgili giriş `ReportResult` içinde STATUS_SUCCESS ile döndüğünde yazar.
- Tool adım adım yönlendirir: "Win+L'ye basın, parolanızı yazın" → "Belleği çıkarın, Win+L, 'Belleğim yanımda
  değil', parola + kod". Tool yeniden açıldığında hangi adımın kaldığını gösterir.
- Tatbikat tamamlanana kadar filtre hiçbir şeyi gizlemez.

### Aylık tatbikat (isteğe bağlı)

- Tool'da açılıp kapatılır. Kullanıcı başına son tatbikat tarihi saklanır.
- 30 günden uzun süre geçtiyse kutucuk "Tatbikat zamanı: bu sefer belleksiz, kodla girin" der ve bir "Atla"
  bağlantısı gösterir. Atlanırsa hatırlatma bir sonraki kilit ekranında değil, 30 gün sonra tekrar gelir.
- Başarılı bir TOTP girişi tarihi günceller.

### Olay günlüğü

Yeni olaylar (TR/EN): bellek + parola ile giriş, bellek doğrulanamadı (parola gönderilmedi), TOTP ile kurtarma
girişi, TOTP reddedildi ya da deneme sınırına takıldı, "bir giriş için aç" kullanıldı, tatbikat tamamlandı,
mod değişti. Olay günlüğünü yalnız yöneticiler ve Event Log Readers okuyabilir (bugünkü CustomSD), bu yüzden
"hangi adım yanlıştı" bilgisi burada tutulabilir.

### Güven

- CI adımı: derlenen `StickIn.dll` ve `StickInKey.exe` için import tablosu çıkarılır. `ws2_32`, `winhttp`,
  `wininet`, `urlmon`, `dnsapi`, `iphlpapi` ya da `webservices` görünürse build kırılır.
- README'de "StickIn ağa çıkmaz" bölümü: söz, CI kontrolü ve kullanıcının kendi doğrulaması için
  `dumpbin /imports` adımları.
- TOTP gizli anahtarı yalnız kurulum ekranındaki QR'da ve base32 metninde görünür.
- README tehdit modeli güncellenir: yeni mod neye karşı korur ve neye karşı korumaz (BitLocker yoksa WinRE
  üzerinden fiziksel geçiş, RDP ve diğer yollar).

### Tool (yeni ekranlar, yeni etkileşimli stilde)

Mod seçimi, TOTP kaydı (QR), yedek bellek ekleme, tatbikat sihirbazı, aylık tatbikat ayarı, moddan çıkış.
Ok tuşlarıyla seçim, renk, VT dizileri. Bu stilin ortak katmanı bu projede kurulur, Proje 2 onu tool'un geri
kalanına yayar.

## Kurucuya kalanlar

- Alan yerleşimi, metinlerin son hali (Proje 2'nin sadeleştirme çizgisinde).
- LSA anahtar adları, kayıt biçimi ve sürüm alanı.
- TOTP deneme sınırının tam eğrisi (5 yanlıştan sonra kaç saniye, üst sınır).
- QR kodlayıcı: küçük, lisansı uyumlu bir kütüphane (ör. Nayuki qrcodegen, MIT) eklenebilir ve
  THIRD-PARTY-NOTICES'e yazılır, ya da kendi kodlayıcımız yazılır.
- Kurulum ve kaldırma betiklerinde filtrenin kaydı, `Mode` ve tatbikat değerlerinin silinmesi.

## Açık riskler (erken, VM'de denenecek)

1. **Filtre ne zaman tekrar çağrılıyor?** "Bir giriş için aç" bayrağı yazıldıktan sonra LogonUI'nin filtreyi
   yeniden sorup sormadığı bilinmiyor. Gerekirse kullanıcıya "Ctrl+Alt+Del / Esc" gibi bir adım yaptırılır ya
   da başka bir mekanizma bulunur. İlk iş olarak bir spike ile ölçülecek.
2. **Güvenli Mod:** karar (kullanıcı): 2FA Güvenli Mod'da da uygulanır, Güvenli Mod kaçış kapısı değildir
   (yoksa kilit ekranındaki Shift + Yeniden Başlat, BitLocker açıkken bile 2FA'yı atlatırdı). Kurtarma TOTP,
   yedek bellek ve WinRE ile. Üçüncü taraf sağlayıcıların ve filtrelerin Güvenli Mod'da yüklenip yüklenmediği
   VM'de ölçülecek. Yüklenmiyorsa `SafeBoot` kayıtlarıyla yüklenmeleri sağlanmalı. Bu sağlanamazsa sınır
   README'ye açıkça yazılır.
3. **Windows Hello PIN ve "parolayı sıfırla" bağlantısı:** filtre bunları gizledikten sonra "bir giriş için
   aç" ile gerçekten geri gelip gelmediği.
4. **Saat:** CMOS pili ya da saat kayması TOTP'yi bozar. Yedek bellek ve README bunu karşılar.

### Ölçüm (2026-12-18, Windows 11 26300, spike/filter branch'i, VM win11-cp-test)

Filtre her çağrıyı `trace.log`'a yazıyordu; `HKLM\SOFTWARE\StickIn\SpikeHide` ile gizleme denendi.

1. **Filtre ne zaman çağrılıyor (risk 1): yalnız yeni bir LogonUI.exe süreci başlayınca.**
   - Çağrılıyor (her seferinde `cpus=1` sonra `cpus=5`, yeni pid): Win+L ile kilitleme, oturum kapatma,
     yeniden açılış, LogonUI'nin öldürülüp winlogon'un yeniden başlatması. Win+L'de `cpus` yine 1
     (CPUS_LOGON); CPUS_UNLOCK_WORKSTATION görülmedi.
   - Çağrılmıyor (aynı pid): Esc ile kullanıcı listesine dönme, kullanıcı değiştirme, Ctrl+Alt+Del, kutucuk
     seçme.
   - Sağlayıcı `SpikeHide` değişince `CredentialsChanged` çağırdı (kutucuklar yeniden soruldu) ama filtre
     tekrar **çağrılmadı**; gizleme kararı LogonUI sürecinin ömrü boyunca sabit.
   - Sonuç: "bir giriş için aç" bayrağı aynı LogonUI oturumunda etki **etmez**. Bayrak yazıldıktan sonra yeni
     bir LogonUI süreci gerekir (yeniden başlatma ya da LogonUI'yi yeniden başlatan bir SYSTEM işlemi). Task 9
     buna göre değişmeli, bu karar kullanıcıya sorulacak.
2. **Güvenli Mod (risk 2): ağlı Güvenli Mod'da ne sağlayıcı ne filtre yüklendi.** `SafeBoot\Network\{CLSID}`
   anahtarları (sağlayıcı ve filtre için, `Minimal` altında da, değer hem "StickIn" hem "Credential Provider")
   eklenip LogonUI yeniden başlatıldı ve yeniden açılış da yapıldı: yine yüklenmedi (`trace.log`'a tek satır
   düşmedi). Kilit ekranında yalnız Windows parola kutusu vardı. Ağsız (Minimal) Güvenli Mod ayrıca ölçülmedi
   (ağlı mod onun üst kümesi, sshd'siz ölçüm yolu yoktu). Sonuç: Güvenli Mod'da 2FA uygulanamıyor, bu README
   sınırı. Güvenli Mod'a girmeyi BitLocker ya da firmware parolası engeller, StickIn engellemez.
3. **PIN ve parola (risk 3):** PIN sağlayıcısı `{D6886603-9D2F-4EB2-B667-1971041FA96B}`; `{cb82ea12-...}`
   filtreye hiç gelmiyor. Yalnız parola sağlayıcısı açıkken yerel kullanıcıda parola kutusu görünüyor (sıfırlama
   bağlantısı yok, yerel hesapta zaten yok). Microsoft hesaplı kullanıcı ise PIN sağlayıcısı kapalıyken
   kutucuğuyla birlikte tamamen kayboldu (kilit ekranında hiç listelenmedi); yalnız PIN açıkken kutucuğu PIN
   istiyor ve "Oturum açma seçenekleri" yok. Yani parola sağlayıcısını açmak MSA için parola kutusu
   getirmiyor. MSA parola yolunu açan sağlayıcı bulunamadı (denenen alt kümeler sonuçsuz). Desteklenen MSA
   akışı için ek ölçüm gerekir.
4. **Filtreyi atlatma:** `SpikeHide=1` iken StickIn.dll yeniden adlandırılıp LogonUI yeniden başlatılınca
   Windows'un parola kutusu ve kullanıcı listesi geri geldi. Yani DLL'e yerel yönetici erişimi 2FA'yı atlatır
   (zaten bilinen sınır).
