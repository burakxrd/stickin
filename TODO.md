# TODO

Test adımları ve sonuçları: `docs/VM_TEST.md`. Yapılanların geçmişi: `CHANGELOG.md` ve git.

## v0.1.0 için

- [ ] **Gerçek donanımda deneme** (`docs/VM_TEST.md` Bölüm B): uyku, hazırda bekleme, soğuk açılış, 2-3 farklı
      bellek, USB hub, kart okuyucu, USB-C adaptör.
- [ ] **Temiz VM'de `setup.exe`:** geri yükleme noktası kutusu ve Ayarlar'dan kaldırma.
- [ ] **Kod imzalama:** SignPath Foundation başvurusu (`docs/SIGNING.md`). Kabul edilirse CI'a imza adımı.

## Bilinen açık konular

- [ ] **N3: kilit ekranını bekleten aygıt.** Kodu yazıldı: sürücüler ayrı thread'lerde okunur, kilit ekranı en fazla
      2 sn bekler (`src/shared/StickScan.h`). Kalan: VM'de yavaşlatılmış sanal bellekle ve gerçek bozuk bellekle deneme
      (`docs/VM_TEST.md` adım 25).
- [ ] **N4: Modern Standby.** `InsertGate` uyanmayı fark etmeyebilir. Önce Modern Standby'lı bir makinede iz
      kaydıyla ölç, sonra hangi güç bildiriminin kullanılacağına karar ver.
- [ ] Provider, USB olmayan çıkarılabilir sürücüdeki (kart okuyucu) anahtarı kullanıyor; araç yalnızca uyarıyor.
      Provider da reddetsin mi?

## Sonraki özellikler

- [ ] **Parola + USB bellek (2FA).** Kilit ekranı hem belleği hem parolayı ister; hatada hangisinin yanlış olduğu
      söylenmez. Parola makinede saklanmaz. Diğer giriş yollarını gizlemek gerektiği için önce sağlam bir kurtarma
      yolu şart.
- [ ] Kapatılabilir "yeni sürüm var" kontrolü. Not: README ve SignPath "ağa hiçbir şey göndermez" diyor, önce o
      metinler değişmeli.
