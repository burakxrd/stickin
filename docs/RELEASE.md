# v0.1.0-beta yayın adımları

Bu belge ilk beta'nın kontrol listesi. Paketleme zaten otomatik (`.github/workflows/build.yml`): `v` ile
başlayan bir etiket CI'da derler, test eder, `StickIn-vX.Y.Z-x64-setup.exe`, `StickIn-vX.Y.Z-x64.zip` ve `SHA256SUMS.txt` üretir ve **taslak**
bir GitHub Release açar. Taslak elle yayınlanmadan kimse görmez.

## 1. Yayından önce karar verilecekler

- [x] **Kod imzalama.** Karar: beta imzasız çıkar, ücretli sertifika yok. README'nin Kurulum bölümüne
      "Engellemeyi kaldır" adımı ve Akıllı Uygulama Denetimi notu eklendi. Yayından sonra SignPath Foundation
      başvurusu: [SIGNING.md](SIGNING.md).
- [ ] **USB olmayan çıkarılabilir sürücüler.** Araç kart okuyucu gibi sürücülerde uyarıyor; provider oradaki
      anahtarı yine kullanıyor. Provider da reddetsin mi? (`DriveKind.h`, TODO madde 3.)
- [x] **Geri yükleme noktası sıklık ayarı (madde 3b).** Düzeltildi (c28347f), Win11 VM'de doğrulandı.
- [ ] **Repo herkese açılacak mı?** Açılırsa: Settings → Code security → Private vulnerability reporting'i aç
      (SECURITY.md buna yönlendiriyor) ve CI paketlere build provenance attestation ekler.

## 2. Testler

- [ ] `docs/VM_TEST.md` sonundaki **Sonuçlar** tablosu dolu. En az kısa yol (1, 2, 3, 4, 5, 8, 9) geçti.
- [ ] Kalan adımlar düzeltildi ya da README'de bilinen sınır olarak yazıldı.

## 3. Birleştirme sırası

Dallar üst üste: `main` ← `usb-key-v2` ← `security-audit-2` ← `cerezlik/security-md` ← `gece/beta-hazirlik`
← `yayin/v0.1.0-beta` ← `claude/project-thread-o28y9d` ← `kurucu/inno-setup`. `kurucu/inno-setup`,
`security-audit-2`'nin son hâlini de içerir (iki daldaki çakışan düzeltmeler orada birleştirildi).

1. [ ] Bu belgeyi getiren PR (`yayin/v0.1.0-beta` → `gece/beta-hazirlik`).
2. [ ] #4 (`gece/beta-hazirlik` → `security-audit-2`). #3'ün commit'ini de içerir; #3 ayrıca birleştirilmeden
       kapanabilir ya da önce #3, sonra #4 birleştirilir.
3. [ ] #2 (`security-audit-2` → `usb-key-v2`).
4. [ ] `usb-key-v2` → `main` PR'ı. CI yeşil olunca birleştir.

## 4. Etiket ve taslak release

1. [ ] `main` güncel: `git checkout main && git pull`.
2. [ ] `git tag v0.1.0-beta && git push origin v0.1.0-beta`.
3. [ ] Actions'ta `build` iş akışı yeşil; Releases'ta "StickIn v0.1.0-beta" taslağı var.
4. [ ] Taslaktaki setup.exe'yi indir, temiz bir VM'de (`S0-temiz`) kur, anahtar oluştur, kilitle ve bellekle aç.
       Dosya özelliklerinde sürüm 0.1.0 görünmeli.
5. [ ] Taslağın notlarını `CHANGELOG.md`'deki 0.1.0-beta bölümüyle değiştir, **Set as a pre-release** işaretle,
       yayınla.

## 5. Yayından sonra

- [ ] README'deki indirme bağlantısının açıldığını kontrol et (repo private ise yalnızca erişimi olanlar görür).
- [ ] TODO madde 8'i işaretle.
- [ ] SignPath Foundation başvurusu ([SIGNING.md](SIGNING.md), "Kısa plan" 2. adım).
