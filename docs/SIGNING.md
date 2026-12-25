# İmza ve SmartScreen: ücretsiz yol

Karar (Aralık 2026): StickIn için ücretli kod imzalama sertifikası alınmayacak. Bu belge, para vermeden
neler yapılabileceğini ve hangisinin StickIn'e uyduğunu özetliyor. Kaynaklar en altta.

## Kısa plan

1. **Beta imzasız çıkar.** README'nin Kurulum bölümü setup.exe'nin (ve zip'in) "Engellemeyi kaldır" kutusunu
   anlatır. Bu kutu işaretlenip dosya öyle açılırsa dosyalarda "internetten indirildi" işareti (Mark of the Web) kalmaz ve
   SmartScreen penceresi çıkmaz. SHA256SUMS.txt zaten CI'da üretiliyor.
2. **Yayından sonra SignPath Foundation'a başvurulur** (ücretsiz, açık kaynak için). Kabul edilirse CI'daki
   `StickIn.dll`, `StickInKey.exe` ve kurulum programı imzalanır. Akıllı Uygulama Denetimi açık bilgisayarlarda da çalışmanın tek
   bedava yolu bu.
3. **Defender yanlışlıkla zararlı derse** dosya Microsoft'un dosya gönderme formuyla incelemeye yollanır.
   Uyarı yoksa bu adım gerekmez.
4. **winget sonra düşünülür.** Kurulum programı (Inno Setup) winget'in kabul ettiği bir tür; yayımlanmış bir
   sürüm ve winget manifesti gerekir.

Başvuru için hazır olanlar: üç dosyada aynı ürün adı ve sürüm, yalnız
CI'da derleme, build provenance attestation. CI her derlemeyi Microsoft Defender ile de tarar. İlk sürüm
(v0.1.0-beta) 2026-12-23'te yayımlandı. Eksik olan: aşağıdaki
"Code signing policy" bölümünü README'ye koymak ve repo sahibinin başvurusu. Başvuru sonraya bırakıldı.

## Seçeneklerin karşılaştırması

| Yol | Maliyet | StickIn'e uyar mı | Not |
| --- | --- | --- | --- |
| İmzasız + "Engellemeyi kaldır" adımı | 0 | Evet, beta için | Akıllı Uygulama Denetimi açıksa çalışmaz (aşağıda). |
| SignPath Foundation | 0 | Büyük olasılıkla, başvuru kabul edilirse | Koşullar aşağıda. Kabul onların kararı. |
| Microsoft Store / MSIX | Hesap ücretsiz | Hayır | MSIX paketindeki bir DLL, paket dışındaki bir sürece (LogonUI) yüklenemez; HKLM'ye kalıcı yazamaz; yönetici gerektiren uygulamaları Store kabul etmez. |
| Store'a Win32 kurulum (exe/msi) | Hesap ücretsiz | Hayır | Bu yolda Microsoft yeniden imzalamaz; dosyaların zaten güvenilir bir sertifikayla imzalı olması gerekir. |
| Azure Artifact Signing (eski adı Trusted Signing) | ~9,99 $/ay | Hayır | Ücretsiz değil; bireysel geliştiriciler yalnız ABD ve Kanada'dan başvurabiliyor. |
| winget | 0 | Şimdilik hayır | winget ile kurulanlarda SmartScreen penceresi genelde çıkmaz, imzasız paket de kabul ediliyor. Kurulum programı uygun türde, ama Akıllı Uygulama Denetimi yine engeller. |
| Microsoft'a dosya gönderme | 0 | Yalnız yanlış alarmda | Microsoft'a göre SmartScreen itibarı için tüketici tarafında gönderme yolu yok; itibar indirmeyle birikir. |
| Kendinden imzalı sertifika | 0 | Hayır | Kullanıcıya imzasızdan daha sert uyarı verir. |

## Hangi kullanıcı ne görür (imzasız beta)

- **Zip'i "Engellemeyi kaldır" ile açan:** uyarı görmez. UAC yönetici izni yine sorulur.
- **Kutuyu işaretlemeden açan:** `Install.cmd` veya `StickInKey.exe` açılırken "Windows kişisel bilgisayarınızı
  korudu" penceresi çıkabilir. "Ek bilgi → Yine de çalıştır" ile geçilir. Şirket bilgisayarında bu düğme kapalı
  olabilir.
- **Akıllı Uygulama Denetimi (Smart App Control) açık olan:** Windows imzasız ve tanınmayan kodu, DLL'ler dahil,
  tek tek izin verme seçeneği olmadan engeller. StickIn bu bilgisayarlarda çalışmaz; parola ile giriş etkilenmez.
  Ayar Windows Güvenliği → Uygulama ve tarayıcı denetimi'nde. İmza gelene kadar bu bir bilinen sınır.

Windows, credential provider DLL'leri için ayrıca imza şartı koymuyor (LogonUI bunları LSA koruması altındaki
LSASS'a değil kendi sürecine yükler). Engelleyen tek şey Akıllı Uygulama Denetimi ya da şirketlerin uygulama
denetimi (App Control / WDAC) kuralları.

## SignPath Foundation koşulları (signpath.org/terms)

- OSI onaylı lisans, ticari çift lisans yok. StickIn MIT: uygun.
- Proje bakımı süren ve **imzalanacak biçimde zaten yayımlanmış** olmalı. Yani önce imzasız beta çıkmalı.
- İndirilebilir programlar için "doğrulanabilir bir itibar" isteniyor; sayı verilmiyor. Birkaç indirme ve
  yıldızdan sonra başvurmak kabul şansını artırır.
- Ekipteki herkes hem GitHub'da hem SignPath'te iki aşamalı doğrulama kullanmalı.
- Proje ana sayfasında (README) "Code signing policy" başlıklı bir bölüm olmalı: SignPath'e teşekkür, ekip
  rolleri (yazar, onaylayan) ve gizlilik bilgisi. StickIn ağa veri göndermediği için gizlilik satırı kısa olur.
- Dosyalar kaynak koddan doğrulanabilir biçimde derlenmeli. CI zaten GitHub Actions'ta derliyor.
- Güvenlik açığı bulmaya veya kullanmaya yönelik araçlar imzalanmıyor. StickIn bir oturum açma aracı, bu
  kurala girmemeli; kararı yine SignPath verir.

Başvuru formu: https://signpath.org/apply. Başvuru, hesap ve iki aşamalı doğrulama repo sahibinin işi.

## Başvururken README'ye eklenecek bölüm

SignPath bu bölümü ana sayfada istiyor. Başvurana kadar README'de durmasına gerek yok.

```markdown
## Code signing policy

Releases are not signed yet; the project will apply for free code signing by the [SignPath Foundation](https://signpath.org).
Until then, `gh attestation verify StickIn-vX.Y.Z-x64-setup.exe -R burakxrd/stickin` confirms that this repository's CI built
the file.

- Author, reviewer and approver of releases: [burakxrd](https://github.com/burakxrd).
- Release files are built only by [GitHub Actions](.github/workflows/build.yml) from a version tag.
- Privacy: this program will not transfer any information to other networked systems.
```

## Sonra (isteğe bağlı)

- Kurulum betiği, Akıllı Uygulama Denetimi açıksa bunu söyleyip durabilir
  (`HKLM\SYSTEM\CurrentControlSet\Control\CI\Policy`, `VerifiedAndReputablePolicyState`: 1 açık, 2 değerlendirme).
  Gerçek Windows'ta denenmeden eklenmemeli.
- SignPath kabul ederse CI'a imza adımı eklenir ve README'deki "Engellemeyi kaldır" notu kısaltılır.

## Kaynaklar (Aralık 2026'da okundu)

- SignPath Foundation koşulları: https://signpath.org/terms
- Microsoft, imza seçenekleri ve fiyatlar: https://learn.microsoft.com/windows/apps/package-and-deploy/code-signing-options
- Microsoft, SmartScreen itibarı: https://learn.microsoft.com/windows/apps/package-and-deploy/smartscreen-reputation
- Microsoft, MSIX'e paketlemeden önce bilinmesi gerekenler: https://learn.microsoft.com/windows/msix/desktop/desktop-to-uwp-prepare
- Microsoft, Akıllı Uygulama Denetimi SSS: https://support.microsoft.com/windows/smart-app-control-faq-285ea03d-fa88-4d56-882e-6698afdb7003
- Eric Lawrence, Smart App Control (Nisan 2026): https://textslashplain.com/2026/04/28/smart-app-control/
- Microsoft dosya gönderme: https://www.microsoft.com/wdsi/filesubmission
