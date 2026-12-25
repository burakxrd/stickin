# Windows test kitabı

Her adımın başında **[VM]** (KVM/virt-manager'daki Windows VM yeter) ya da **[DONANIM]**
(gerçek bilgisayar ve gerçek USB bellek gerekir) yazar. Sonuçlar en sondaki tabloda.

Sıra: dışarıda kalma ve bozuk kurulum riski olanlar önce, sonra giriş davranışı, en son ölçümler.

## Hazırlık

### Snapshot'lar

| Ad | İçinde |
|---|---|
| `S0-temiz` | Windows, StickIn yok. İki yerel kullanıcı: `test` (yönetici) ve `ikinci` (standart). Sistem Geri Yükleme açık. |
| `S1-eski` | `S0` + eski sürüm (`usb-key-v2` CI paketi) kurulu, `test` için anahtar oluşturulmuş. |
| `S2-kurulu` | `S0` + denenen dalın CI paketi (`stickin-x64`) kurulu, `test` için anahtar oluşturulmuş, iz kaydı açık. |

Windows 11 (26300) VM'si asıl, Windows 10 22H2 (19045) VM'sinde aynı adımlar istenirse tekrarlanır.

### Sanal bellek

Raw imaj, `bus='usb' removable='on'` ve `<serial>` ile, `virsh attach-device --live` /
`detach-device --live`. İki imaj hazırla: `A` (FAT32, seri `STICKA001`) ve `B` (NTFS, seri `STICKB001`).
Aynı seri no denemesi için üçüncü imaj `C` (FAT32, seri `STICKA001`).

### İz kaydı ve olaylar

- İz kaydını aç (yönetici): `reg add HKLM\SOFTWARE\StickIn /v Trace /t REG_DWORD /d 1 /f`.
  Dosya: `C:\ProgramData\StickIn\trace.log` (`C` satırları tile, `P` satırları provider, `W` satırları izleyici).
- StickIn olayları: `wevtutil qe StickIn /rd:true /c:10 /f:text`.
- Windows'un giriş kayıtları: `wevtutil qe Security /q:"*[System[(EventID=4624 or EventID=4625)]]" /rd:true /c:5 /f:text`.

### Başarısız olursa topla (her adım için aynı)

1. `trace.log` (iz kaydı parola yazmaz).
2. Yukarıdaki iki `wevtutil` çıktısı.
3. `reg query HKLM\SOFTWARE\StickIn /s` çıktısı.
4. Ekranın fotoğrafı ya da ekran görüntüsü (tile metni dahil).
5. Hangi snapshot'tan başlandığı, hangi bellek (A/B/C) ve Windows sürümü.

Parola, `winlogin.key` içeriği ve LSA kaydı toplanmaz.

## En kritik kısa yol

Zaman azsa yalnızca bunlar: 1, 2, 3, 4, 5, 8, 9. Biri başarısızsa diğer adımlara geçmeden düzeltilir.

## Kurulum programı (setup.exe)

CI (`tests/SetupTest.ps1`) her derlemede sessiz kurulumu, DLL kullanımdayken güncellemeyi, başarısız ve başarılı
kaldırmayı Windows Server'da dener. VM'de elle bakılacaklar (`S0-temiz`'den, `StickIn-*-setup.exe` ile):

1. **[VM]** Kurulum sihirbazı Türkçe Windows'ta Türkçe. Geri yükleme noktası kutusu işaretli; kurulumdan sonra
   `HKLM\SOFTWARE\StickIn\RestorePointCreated` var ve nokta listede. İkinci kurulumda kutu görünmez.
2. **[VM]** Son sayfadaki "Şimdi USB anahtar oluştur" `StickInKey.exe`'yi açar; anahtar oluşur, Win+L sonrası girer.
3. **[VM]** Zip paketi (`Install.cmd`) kuruluyken setup.exe üstüne kurulur; eski anahtar çalışmaya devam eder.
4. **[VM]** Kilitleyip açtıktan sonra Ayarlar'dan kaldır: tile gider, yeniden başlatınca `System32`'de
   `StickIn.dll*` kalmaz.

## Otomatik giriş ayarı

**[VM]** `StickInKey.exe` → `[3]` ile kapat, USB anahtar takılıyken Win+L:

1. Perdeyi kaldır: giriş yapılmaz, tile "USB anahtar hazır. Girmek için oka ya da ENTER'a basın." der. Enter girer.
2. USB'yi çıkar, kilitle, perdeyi kaldır, 20 saniye bekle, USB'yi tak: tile seçilir, giriş yapılmaz. Enter girer.
3. `[3]` ile aç: iki durumda da eskisi gibi kendiliğinden girer.

## Bölüm A: VM'de yapılabilenler

### 1. [VM] Kurtarma (README "LogonUI açılmazsa")

- Ön koşul: `S2-kurulu`.
- Yap: Giriş ekranında Shift basılıyken Yeniden başlat → Sorun gider → Gelişmiş seçenekler → Komut İstemi.
  `dir C:\Windows` ve `dir D:\Windows` ile sistem sürücüsünü bul. README'deki `reg load` / `reg delete` /
  `reg unload` komutlarını o harfle çalıştır, yeniden başlat.
- Beklenen: Komutların her biri hatasız biter. Açılışta StickIn tile'ı yok, parola ve PIN çalışıyor.
  `reg query "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}"` bulunamadı der.
- Trace'te: yeniden başlatmadan sonra yeni satır yok.
- Olay günlüğünde: yeni olay yok.
- Not: LogonUI'yi gerçekten çökertmek gerekmez; denenen, kurtarma komutlarının yazıldığı gibi çalışması.
  Bitince `S2-kurulu`'ya dön.

### 1b. [VM] Kurtarma komutu (`stickin-off`)

- Ön koşul: `S2-kurulu`, `stickin-off.cmd` içeren sürüm.
- Yap: Kurtarma ortamında Komut İstemi'ni aç, `C:\Windows\stickin-off` yaz, sonunda bir tuşa bas.
- Beklenen: "StickIn is off" yazar, bilgisayar yeniden başlar. StickIn tile'ı yok, parola ve PIN çalışıyor.
  Kurulum yeniden çalıştırılınca eski anahtarla giriş yine çalışır.

### 2. [VM] Eski sürüm kuruluyken iki kez üst üste güncelleme (`.old` DLL)

- Ön koşul: `S1-eski`. Win+L ile bir kez kilitle ve aç (LogonUI eski DLL'i yüklesin).
- Yap: Yeni paketin `Install.cmd`'sini çalıştır, yeniden başlatmadan Win+L ile kilitle ve aç, sonra
  `Install.cmd`'yi bir kez daha çalıştır.
- Beklenen: İki kurulum da "kopyalandı" diyerek biter, hata ile durmaz. `C:\Windows\System32` altında
  `StickIn.dll` yeni sürüm (dosya özellikleri). Yanında `StickIn.dll.old` ve/veya
  `StickIn.dll.<zaman>.old` olabilir. Yeniden başlatmadan sonra üçüncü bir kurulum bu `.old` dosyalarını siler.
- Trace'te: kilitlemede `P SetUsageScenario` ve `C RefreshStatus hr=0x00000000`.
- Olay günlüğünde: giriş yapıldıysa 100.

### 3. [VM] Kaldırma, eski `.old` dosyalarıyla

- Ön koşul: adım 2'nin sonu (yeniden başlatmadan).
- Yap: `Uninstall.cmd`.
- Beklenen: kayıtlar silinir, kullanımda olan dosyalar için "yeniden başlattıktan sonra silinebilir" uyarısı.
  Yeniden başlatınca `Uninstall.cmd` tekrar çalıştırılırsa `StickIn.dll*` dosyalarının hiçbiri kalmaz.
- Olay günlüğünde: kaldırmadan önce 201 (StickIn günlüğü kaldırmayla silinir, önce bak).

### 4. [VM] N1: güvensiz paket klasörü

- Ön koşul: `S0-temiz`.
- Yap: Paketi `C:\Paket`'e kopyala (Authenticated Users değiştirebilir), oradan `Install.cmd`. Sonra
  aynı paketi İndirilenler'e kopyala, oradan `Install.cmd`. Sonra A belleğine (FAT) kopyala, oradan `Install.cmd`.
  Kurulduktan sonra `C:\Paket`'ten `Uninstall.cmd`.
- Beklenen: `C:\Paket` ve FAT bellek reddedilir ("klasörü İndirilenler'e veya Masaüstü'ne kopyalayın"),
  hiçbir şey kopyalanmaz. İndirilenler'den kurulum geçer. Kaldırma `C:\Paket`'ten de reddedilir.
- Trace'te / olay günlüğünde: reddedilen denemelerde iz yok.

### 5. [VM] N2: kısmi kaldırma

- Ön koşul: `S2-kurulu`.
- Yap: Paket klasöründen `StickInKey.exe`'yi başka yere taşı, `Uninstall.cmd`.
- Beklenen: "saklanan parolalar hâlâ bu bilgisayarda" uyarısı, çıkış kodu 0 değil (`echo %errorlevel%`).
  `HKLM\SOFTWARE\StickIn\Enrolled` ve `Blocked` duruyor. `StickInKey.exe` geri konup `--remove-all`
  çalıştırılınca kayıtlar silinir ve listeler boşalır.
- Olay günlüğünde: `--remove-all` sonrası 201.

### 6. [VM] N5: NTFS bellekte anahtar dosyası izni

- Ön koşul: `S2-kurulu`, B belleği (NTFS) takılı.
- Yap: `StickInKey.exe` ile `test` için B'ye anahtar oluştur. `ikinci` ile oturum aç, Gezgin'de
  `B:\winlogin.key`'i açmaya çalış (`type B:\winlogin.key`). `test`'e Win+L ile kilitle, perdeyi kaldır.
- Beklenen: `ikinci` dosyayı okuyamaz (erişim engellendi). `test` bellekle giriş yapar.
  `icacls B:\winlogin.key` yalnızca SYSTEM ve Administrators gösterir.
- Trace'te: `C GetSerialization key hr=0x00000000`, `C ReportResult status=0x00000000`.
- Olay günlüğünde: 100.

### 7. [VM] N6: iz kaydı yazılıyor

- Ön koşul: `S2-kurulu`, `Trace`=1.
- Yap: Win+L, kilitle-aç.
- Beklenen: `C:\ProgramData\StickIn\trace.log` büyür. `icacls C:\ProgramData\StickIn` yalnızca SYSTEM ve
  Administrators. `Trace` değeri 0 yapılınca yeni satır yazılmaz.

### 8. [VM] Başarısız girişten sonra bastırma yalnızca kendi belleğiyle kalkar

- Ön koşul: `S2-kurulu`. `test` için A'ya, `ikinci` için B'ye anahtar. `ikinci` hesabını devre dışı bırak
  (`net user ikinci /active:no`), böylece B ile giriş başarısız olur ama anahtar bloklanmaz.
- Yap: Kilit ekranında `ikinci`'yi seç, B'yi tak (bir deneme başarısız olur). B takılıyken A'yı tak, çıkar.
  Sonra B'yi çıkarıp yeniden tak. Ardından `ikinci` tile'ında giriş düğmesine birkaç kez bas.
- Beklenen: A takılınca `ikinci` için yeni deneme yok (tile hata metnini korur). B yeniden takılınca bir
  deneme daha yapılır. Düğmeye basmak da deneme yapar ama olay 102 her takılış için en fazla bir kez yazılır.
- Trace'te: A takılınca `C OnKeyInserted ... lifted=0` ve `RefreshStatus ... suppress=1` kalır; B yeniden
  takılınca `lifted=1`, `suppress=0` ve yeni `ReportResult`. Düğmeyle tekrar başarısız olunca
  `same failure again: event 102 already logged` görülür.
- Olay günlüğünde: B'nin her takılışı için tek 102; A'nın takılması 102 yazdırmaz.
- Bitince `net user ikinci /active:yes`.

### 9. [VM] Uykudan ve hazırda beklemeden uyanma

- Ön koşul: `S2-kurulu`, A takılı, VM'de uyku açık (`powercfg /a` ile bak; S3 yoksa adım 20'ye bırak).
- Yap: Uyut (`rundll32 powrprof.dll,SetSuspendState`), uyandır. Hazırda bekleme açıksa
  (`powercfg /h on`) aynısını hazırda bekleme ile yap.
- Beklenen: Uyanınca kendi kendine giriş olmaz, kilit ekranı görünür. Perde kaldırılınca Enter'sız giriş.
- Trace'te: `W woke from sleep (or clock changed): new sticks wait for the curtain`, bellek yeniden
  görünürse `(added after start-up or wake: waits for the curtain)`, perde kalkınca
  `C SetSelected canAutoLogon=1 userLifted=1` ve `GetCredentialCount ... autologon=1`.
- Olay günlüğünde: perde kalkınca 100.

### 10. [VM] Win+L'den 20 sn sonra takma

- Ön koşul: `S2-kurulu`, bellek takılı değil.
- Yap: Win+L, 25 sn bekle, A'yı tak.
- Beklenen: Perde kaldırılmadan hemen giriş.
- Trace'te: `W key drives 0x... (added)` ve `justInserted=1 ... autologon=1`.

### 11. [VM] Win+L'den hemen sonra takma (kapı kapalı)

- Ön koşul: `S2-kurulu`, bellek takılı değil.
- Yap: Win+L, 5 sn içinde A'yı tak, 30 sn dokunma, sonra perdeyi kaldır.
- Beklenen: 30 sn boyunca giriş yok. Perde kalkınca giriş.
- Trace'te: `(added after start-up or wake: waits for the curtain)`.

### 12. [VM] Sistem saati değişince

- Ön koşul: `S2-kurulu`, oturum açık.
- Yap: Saati bir saat ileri al, hemen Win+L, 5 sn içinde A'yı tak.
- Beklenen: Kendi kendine giriş yok (20 sn bekleme), perde kalkınca giriş. Saati geri al.
- Trace'te: `W woke from sleep (or clock changed)`.

### 13. [VM] Perde kontrolü: Win+L tuşlarını basılı tutmak

- Ön koşul: `S2-kurulu`, A takılı, oturum açık.
- Yap: Win+L'ye bas, L'yi 2 sn basılı tutup bırak. Ayrıca Win+L'den sonra 1 sn içinde Shift'e bas.
  Her birini 5 kez tekrarla.
- Beklenen: Perde görünür kalır, kendi kendine giriş olmaz. Olursa bulgu doğrulanmış demektir.
- Trace'te: `C SetSelected ... userLifted=0` beklenir; `userLifted=1` görülürse not al.

### 14. [VM] Kart okuyucu uyarısı (sanal)

- Ön koşul: `S2-kurulu`. Sanal bellek bu durumu üretemez (VM'de bus USB görünür); yalnızca normal belleğin
  uyarısız listelendiği denenir. Gerçek kart okuyucu için adım 24.
- Yap: `StickInKey.exe` → `[1]`.
- Beklenen: A listede uyarısız, seçince onay sorulmadan devam.

## Bölüm B: Gerçek donanım isteyenler

Ön koşul hepsinde: gerçek bilgisayar, bu dalın paketi kurulu, `Trace`=1, BitLocker açık önerilir.
Belleklerin her biri FAT32 ve NTFS ile ayrı ayrı denenir (974d2eb dersi).

### 20. [DONANIM] Uyku, hazırda bekleme, hızlı başlatma, soğuk açılış (bellek takılı)

- Yap: Bellek takılıyken sırayla: uyku → uyan; hazırda bekleme → aç; hızlı başlatma açıkken kapat → aç;
  hızlı başlatma kapalıyken kapat → aç.
- Beklenen: Hiçbirinde kendi kendine giriş yok. Perde kaldırılınca Enter'sız giriş.
- Trace'te: uykularda `W woke from sleep`; açılışlarda bellek LogonUI'den sonra bağlanırsa
  `(added after start-up or wake: waits for the curtain)`.
- Bilinen sınır: açılışta bellek LogonUI'den 20 sn'den geç bağlanırsa takılmış sayılır; olursa süreyi trace'ten yaz.

### 21. [DONANIM] Modern Standby ölçümü (N4)

- Ön koşul: `powercfg /a` "Standby (S0 Low Power Idle)" gösteren bir makine.
- Yap: Bellek takılıyken ekranı kapat / bekleme moduna al, 10 dk bekle, uyandır.
- Beklenen (öğrenilecek): trace'te `W woke from sleep` satırı var mı? Yoksa bellek yeniden görününce
  `(added)` ile hemen giriş oluyor mu?
- Topla: trace.log ve `powercfg /sleepstudy` raporu. Karar (hangi güç bildirimiyle kapı kapanacak) buna göre.

### 22. [DONANIM] 2-3 farklı bellek: seri no okuma

- Yap: Her bellek için `StickInKey.exe` → `[1]`: listedeki seri no'yu not et, anahtar oluştur, Win+L ile dene.
- Beklenen: Seri no boş değil (boşsa tool reddeder, bu da doğru). Her bellekle giriş çalışır; bir bellek için
  anahtar oluşturunca öncekinin anahtarı "eşleşmiyor" der.
- Olay günlüğünde: 200, girişlerde 100, eski bellekte 103.

### 23. [DONANIM] Aynı seri no'lu iki bellek

- Ön koşul: aynı model iki ucuz bellek (bazılarında seri no aynı).
- Yap: Birine anahtar oluştur. `winlogin.key`'i ötekine kopyala, yalnız ötekini takıp dene.
- Beklenen (bilinen sınır): seri no aynıysa kopya çalışır. README bunu söylüyor; sonuç README'ye yazılır.

### 24. [DONANIM] USB hub, kart okuyucu, USB-C adaptör

- Yap: Anahtarlı belleği sırayla hub üstünden, USB-C adaptörle takıp Win+L ile dene. Dahili SD kart
  okuyucusu olan bir dizüstünde kartı tak, `StickInKey.exe` → `[1]`.
- Beklenen: Hub ve adaptörle giriş çalışır. Kart okuyucu listede "USB değil" notuyla görünür, seçince uyarı
  ve onay sorusu çıkar; "Hayır" denirse anahtar yazılmaz. Bazı dahili okuyucular içeriden USB'ye bağlıdır; o zaman uyarı çıkmaz, sonucu yaz.
- Trace'te: kart okuyucu dahili ve USB değilse provider yine dener (davranış değişmedi).

### 25. [VM/DONANIM] Yanıt vermeyen sürücü (N3)

- Ön koşul: `S2-kurulu`, `Trace`=1. VM'de A belleği `<iotune><total_bytes_sec>512</total_bytes_sec></iotune>` ile takılır
  (bağlanması ~20 sn sürer), `virsh blkdeviotune ... --total-bytes-sec 0 --live` ile serbest bırakılır.
  Donanımda yavaş ya da bozuk bir bellek.
- a) Donma: Win+L, 22 sn bekle, yavaş A'yı tak. Trace'te `W volume event` görününce perdeyi kaldır, "Oturum açma
  seçenekleri"nden PIN'i seç.
  Beklenen: en fazla ~2 sn sonra tile "Bir USB sürücü yanıt vermiyor" der, PIN kutusu açılır. Trace'te
  `W drives not responding 0x...` ve `C RefreshStatus hr=0x80040209`.
- b) Geç yanıt: Win+L'den hemen sonra A'yı 1536 bayt/sn ile tak, `W volume event`'ten sonra 64 bayt/sn'ye düşür, 25 sn
  bekle, serbest bırak, hiçbir şeye dokunma.
  Beklenen: giriş **olmaz**. Trace'te `(added after start-up or wake: waits for the curtain)` ve `autologon=0`.
- `trace.log`'u LogonUI çalışırken silme: yeniden başlayana kadar yazmaz.

### 26. [VM] Geri yükleme noktası sıklık ayarı

- Ön koşul: `S0-temiz`, `RestorePointCreated` değeri yok.
- Yap: `Install.cmd`, "Geri yükleme noktası oluşturuluyor" yazısı çıkınca konsol penceresini kapat, sonra yeniden kur.
- Beklenen: `reg query "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\SystemRestore" /v SystemRestorePointCreationFrequency`
  ilk değeri gösterir; 0 kalmaz.

## Sonuçlar

**Sonuç** `geçti`, `kısmen`, `kaldı` ya da `denenmedi`. Kritik kısa yoldan 8 ve 9 kısmen, gerisi geçti.
2026-12-18 sonuçları güvenlik düzeltmeleri dalının CI paketiyle, 2026-12-23 sonuçları v0.1.0-beta ve ondan hemen
önceki derlemelerle alındı.

| Adım | Ne | Tür | Sonuç | Tarih | Not |
|---|---|---|---|---|---|
| Kurulum 1 | Sihirbaz Türkçe, geri yükleme noktası kutusu | VM | kısmen | 2026-12-23 | Sihirbaz Türkçe. Temiz VM'de kutu ve nokta setup.exe ile denenmedi (`Install.cmd` ile 2026-12-09'da geçti) |
| Kurulum 2 | Son sayfadan anahtar oluşturma, Win+L | VM | geçti | 2026-12-23 | Win11 |
| Kurulum 3 | Kurulu sürümün üstüne setup.exe | VM | geçti | 2026-12-23 | Win11; eski anahtar çalıştı |
| Kurulum 4 | Ayarlar'dan kaldırma | VM | denenmedi |  | CI'da Windows Server'da geçiyor |
| Otomatik giriş 1-3 | Kapalı, kapalıyken takma, yeniden açık | VM | geçti | 2026-12-23 | Win11 |
| 1 | WinRE kurtarması | VM | geçti | 2026-12-18 | Win11 26100, BitLocker kapalı |
| 1b | Kurtarma komutu (`stickin-off`) | VM | geçti | 2026-12-23 | Win11, WinRE, BitLocker kapalı; yeniden kurunca eski anahtar çalıştı |
| 2 | Eski sürüm kuruluyken iki kez güncelleme (`.old`) | VM | geçti | 2026-12-18 | Win11 |
| 3 | Kaldırma, eski `.old` dosyalarıyla | VM | geçti | 2026-12-18 | Win11 |
| 4 | N1: güvensiz paket klasörü | VM | geçti | 2026-12-18 | Win11 |
| 5 | N2: kısmi kaldırma | VM | geçti | 2026-12-18 | `DeleteRecord` hatası üretilemedi, birim testi var |
| 6 | N5: NTFS bellekte anahtar dosyası izni | VM | geçti | 2026-12-18 | Win11 |
| 7 | N6: iz kaydı | VM | geçti | 2026-12-18 | ProgramData başka sürücüdeyken denenmedi |
| 8 | Bastırma yalnızca kendi belleğiyle kalkar | VM | kısmen | 2026-12-18 | Bastırma geçti. Olay 102'nin takılış başına bir kez yazılması yalnız birim testinde |
| 9 | Uykudan ve hazırda beklemeden uyanma | VM | kısmen | 2026-12-18 | Hazırda bekleme (iki kez) ve hızlı başlatma geçti. VM'de S3 uyku yok |
| 10 | Win+L'den 20 sn sonra takma | VM | geçti | 2026-12-18 | Win11 |
| 11 | Win+L'den hemen sonra takma | VM | denenmedi |  |  |
| 12 | Sistem saati değişince | VM | denenmedi |  | Kapı artık sistem saatine bakmıyor (60d790b) |
| 13 | Perde kontrolü: Win+L basılı | VM | geçti | 2026-12-18 | 1,5 sn basılı tutuldu |
| 14 | Kart okuyucu uyarısı (sanal) | VM | geçti | 2026-12-23 | Normal bellek uyarısız listelendi |
| 20 | Uyku, hazırda bekleme, hızlı başlatma, soğuk açılış | Donanım | denenmedi |  |  |
| 21 | Modern Standby ölçümü (N4) | Donanım | denenmedi |  |  |
| 22 | 2-3 farklı bellek: seri no | Donanım | denenmedi |  |  |
| 23 | Aynı seri no'lu iki bellek | Donanım | denenmedi |  |  |
| 24 | USB hub, kart okuyucu, USB-C adaptör | Donanım | denenmedi |  |  |
| 25 | Yanıt vermeyen sürücü (N3) | VM | geçti | 2026-12-25 | Win11. Betada (a) PIN açılmadı, (b) kimse yokken oturum açıldı; düzeltmeyle ikisi de doğru |
| 25 | Yanıt vermeyen sürücü (N3) | Donanım | denenmedi |  | Gerçek bozuk bellek |
| 26 | Geri yükleme noktası sıklık ayarı | VM | geçti | 2026-12-18 | Kurulum nokta sırasında öldürüldü, sonraki kurulum değeri geri koydu |

## Daha eski sonuçlar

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
