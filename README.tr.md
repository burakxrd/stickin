<p align="center">
  <img src="assets/stickin.svg" alt="StickIn logosu: anahtar deliği USB girişi olan bir asma kilit" width="120">
</p>

<h1 align="center">StickIn</h1>

<p align="center"><strong>Windows oturumunu USB bellekle aç.</strong></p>

<p align="center">
  <a href="https://github.com/burakxrd/stickin/releases"><img src="https://img.shields.io/github/v/release/burakxrd/stickin?include_prereleases&label=s%C3%BCr%C3%BCm&color=D99A00" alt="Son sürüm"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-555" alt="Windows 10 | 11 x64">
  <a href="LICENSE"><img src="https://img.shields.io/badge/lisans-MIT-555" alt="MIT"></a>
</p>

<p align="center"><a href="README.md">English</a> | Türkçe</p>

---

Kilit ekranında belleği tak, Windows açılsın; hiçbir şey yazman gerekmez. Seri numarası bildiren sıradan bir USB bellek
yeter. Parolan ve PIN'in eskisi gibi çalışmaya devam eder.

<p align="center"><strong><a href="https://github.com/burakxrd/stickin/releases">Windows için indir</a></strong></p>

<p align="center">
  <img src="docs/media/unlock.gif" alt="Giriş ekranındaki dizüstü bilgisayar USB anahtar bulunamadı diyor; USB bellek yuvasına takılınca masaüstü açılıyor" width="880">
</p>

<details>
<summary><strong>Devamı: anahtar oluşturma</strong></summary>

<p align="center">
  <img src="docs/media/make-key.gif" alt="StickIn anahtar aracı: bellek ve Windows hesabı seçiliyor, parola yazılıyor, araç tamam diyor" width="880">
</p>

</details>

> **Beta, sorumluluk sende.** StickIn, Windows giriş ekranının içinde çalışır ve şimdiye kadar yalnızca Windows 10 ve 11
> sanal makinelerinde denendi. Kurmadan önce parolanı bildiğinden emin ol ve
> [Kurtarma](#kurtarma-giriş-ekranı-açılmazsa) bölümünü oku.

## Kurulum

1. [Releases](https://github.com/burakxrd/stickin/releases) sayfasından `StickIn-vX.Y.Z-x64-setup.exe` dosyasını indir ve
   çalıştır. İlk kurulumda bir geri yükleme noktası oluşturulur.
2. Son sayfada belleğini tak, **Şimdi USB anahtar oluştur** kutusu işaretli kalsın.
3. Belleği ve hesabını seç, parolanı yaz (PIN'ini değil). Win+L ile kilitleyip dene.

**"Windows kişisel bilgisayarınızı korudu" mu çıktı?** Programlar henüz imzalı değil. **Ek bilgi → Yine de çalıştır** de.
Akıllı Uygulama Denetimi açık olan bilgisayarlarda Windows imzasız programları istisnasız engeller, StickIn orada çalışmaz.

İndirdiğin dosyayı doğrulamak için `SHA256SUMS.txt` ile karşılaştır (PowerShell'de `Get-FileHash StickIn-*.exe`).

**Sonrası için:** Başlat menüsü → **StickIn anahtar aracı**.

| Seçenek | Ne yapar |
|---|---|
| `1` | Yeni anahtar oluşturur ya da eskisini yeniler (ör. parolanı değiştirince). |
| `2` | Bir kullanıcının USB anahtarını kapatır. Belleği kaybedersen bunu yap. |
| `3` | Otomatik girişi kapatır ya da açar. Kapalıyken bellek yine Windows'u açar, ama Enter'a basman gerekir. |
| `4` | Dil: Türkçe, İngilizce ya da Windows ile aynı. |

**Güncelleme:** yeni kurulumu çalıştır, anahtarların çalışmaya devam eder. **Kaldırma:** Ayarlar → Uygulamalar → Yüklü
uygulamalar → StickIn. Saklanan parolaları da siler.

<details>
<summary>Kurulum programı olmadan (zip)</summary>

`StickIn-vX.Y.Z-x64.zip` aynı dosyaları içerir. Sağ tıkla → **Özellikler** → **Engellemeyi kaldır**, İndirilenler klasörüne aç
ve `Install.cmd`'ye çift tıkla. Klasördeki dosyaları bilgisayardaki başka hesaplar değiştirebiliyorsa kurulum durur.
`Uninstall.cmd` StickIn'i kaldırır.

</details>

## Nasıl çalışır

- **Bellekte parola yok**, yalnızca rastgele bir anahtar dosyası (`winlogin.key`) var.
- **Parolan bilgisayarda kalır**, şifreli olarak (AES-256-GCM), yalnızca Windows'un ve yöneticilerin okuyabildiği yerde. Onu
  yalnızca o bellekteki anahtar dosyası açar.
- **Anahtar dosyasının başka bellekteki kopyası çalışmaz:** anahtar, belleğin donanım seri numarasına bağlıdır.
- **Hesap kilitlenmez:** Windows saklanan parolayı reddederse StickIn bir kez dener ve o anahtarı kapatır.

| Durum | Ne olur |
|---|---|
| Bilgisayar açılırken ya da kilitlenirken bellek takılı | Kilit ekranını kaldırınca oturum açılır. |
| Belleği kilit ekranında takarsan | Oturum hemen açılır. |
| Bellek uykudan sonra ya da açılışın ilk 20 saniyesinde belirirse | Kilit ekranını kaldırmanı bekler. |
| Bellek yok, kopya, eski anahtar ya da başkasının belleği | Ekranda nedeni yazar. Parolanı ya da PIN'ini kullan. |

## Neye karşı korumaz

- **Anahtar bellektir.** Belleği eline geçiren herkes bu bilgisayarda senin yerine oturum açabilir. Ev anahtarı gibi davran,
  başından kalkarken takılı bırakma.
- **Bilgisayar ve bellek birlikte.** Belleği olan bir yönetici, ya da şifresiz diski ve belleği çalan biri parolayı
  çıkarabilir. BitLocker önerilir.
- **Microsoft hesabı parolası internette de geçerlidir**, yalnızca bu bilgisayarda değil. İnternetten değiştirirsen bu
  bilgisayar, yenisiyle bir kez girene kadar eskisini kabul eder; kayıp bir anahtarı bu yüzden araçla kapat.
- **Uzaktan kontrol araçları** (TeamViewer, AnyDesk, VNC, Hızlı Yardım) bilgisayarın başındaki kişiden ayırt edilemez. Uzak
  Masaüstü'nde USB anahtar sunulmaz.
- **Seri numarasını taklit eden özel bir aygıt** kopyalanmış anahtar dosyasını kullanabilir. Seri numarası gizli değildir.

## Bilinen sınırlar

- Yalnızca yerel hesaplar ve parolası olan Microsoft hesapları. Etki alanı, iş ve okul hesapları desteklenmez.
- Henüz denenmedi: gerçek bilgisayarda uyku ve Modern Standby, farklı bellek modelleri, USB hub, kart okuyucu, USB-C
  adaptör. Modern Standby'dan sonra takılı kalan bellek kendiliğinden oturum açabilir.
- Windows belleği giriş ekranından 20 saniyeden geç bağlarsa yeni takılmış sayılır.
- Bozuk bir USB aygıtı giriş ekranını birkaç saniye dondurabilir.
- Bazı ucuz belleklerin seri numarası aynıdır. Kart okuyucuda seri numarası okuyucunun olabilir; araç seni uyarır.

## Kurtarma (giriş ekranı açılmazsa)

StickIn parola seçeneğini gizlemez, yani normalde parolanla her zaman girebilirsin. Giriş ekranının kendisi çökerse:

1. Kurtarma ortamını aç: giriş ekranında Shift basılıyken **Yeniden başlat** de. O ekran hiç gelmiyorsa açılışı üst üste iki
   kez kes (Windows logosu çıkınca güç düğmesini basılı tut). Menü çıkmazsa bir Windows kurulum USB'sinden başlatıp
   **Bilgisayarınızı onarın** seç.
2. **Sorun gider → Gelişmiş seçenekler → Sistem Geri Yükleme**, sonra "StickIn kurulumundan önce" noktasını seç.
3. İşe yaramazsa aynı yerde **Komut İstemi**'ni aç ve şunları yaz:

   ```bat
   reg load HKLM\OFF C:\Windows\System32\config\SOFTWARE
   reg delete "HKLM\OFF\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}" /f
   reg unload HKLM\OFF
   wpeutil reboot
   ```

   Windows sürücüsü orada başka bir harf alabilir, `dir D:\Windows` ile bak. BitLocker açıksa Windows önce kurtarma
   anahtarını ister.

## Kod imzalama

Sürümler henüz imzalı değil; proje [SignPath Foundation](https://signpath.org)'ın ücretsiz kod imzalamasına başvuracak. O
zamana kadar `gh attestation verify StickIn-vX.Y.Z-x64-setup.exe -R burakxrd/stickin` dosyayı bu reponun CI'ının derlediğini
doğrular.

- Sürümlerin yazarı, inceleyeni ve onaylayanı: [burakxrd](https://github.com/burakxrd).
- Sürüm dosyaları yalnızca bir sürüm etiketinden, [GitHub Actions](.github/workflows/build.yml)'ta derlenir.
- Gizlilik: bu program ağdaki başka sistemlere hiçbir bilgi göndermez.

## Devamı

- Güvenlik açığı mı buldun? Lütfen gizli bildir: [SECURITY.md](SECURITY.md).
- [Teknik ayrıntılar](docs/TEKNIK.md), [testler](docs/VM_TEST.md), [planlar](TODO.md), [değişiklikler](CHANGELOG.md) (İngilizce).
- MIT lisansı ([LICENSE](LICENSE)). Bazı bölümler Microsoft'un MIT lisanslı `SampleV2CredentialProvider` örneğinden geliyor
  ([bildirimler](THIRD-PARTY-NOTICES.txt)).

Claude Code ile yapıldı; tasarım, tehdit modeli ve inceleme bana ait.
