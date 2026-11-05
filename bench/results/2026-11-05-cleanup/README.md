# Disk temizliği — 5 Kasım 2026

Diskte ayrılan alan: **25.02 GB → 9.47 GB**. Yaklaşık **15.55 GB** boşaltıldı.

## Kaldırılanlar

- Özgün kayıttan yeniden üretilebilen `lights-native-details.xml` (7,9 GB).
- Eski `build/mac-asan` derlemesi; CMake yapılandırması ve CTest günlükleri doğrulanmış arşivde korundu. Yeniden derleme: `cmake --preset mac-asan` ve `cmake --build --preset mac-asan`.
- Son Bitirme II koşusu dışındaki eski QA proje/oyun kopyaları, kullanıcı önbellekleri ve pipeline cache'leri. Raporlar, görüntüler ve günlükler korundu.
- İki büyük özgün trace klasörü, kayıpsız `.trace.tar.gz` arşivleriyle değiştirildi. 1.411 dosyanın boyut/SHA-256 eşleşmesi ve kaldırılmadan önce özgün dosyaların değişmediği doğrulandı.

## Korunanlar

- 786 kaynak, varlık ve belge dosyası temizliğin başındaki SHA-256 değerleriyle eşleşti.
- Güncel Debug editör/Player ve 39 CTest hedefi.
- En son Bitirme II QA girdileri, dışa aktarılan oyunları ve raporları.
- Performans karşılaştırmaları için frozen binary/source arşivleri, CSV/JSON ölçümleri ve sonuç belgeleri.
- Özgün Instruments verisi; açma talimatı profillerin yanındaki `ARCHIVES.md` dosyasında.

Kalan alanın çoğu yeniden kullanılacak ölçüm arşivleri ve güncel derleme/testlerdir. Eski sanitizer çalışmasını yeniden çalıştırmak derleme gerektirir; test kanıtları silinmedi.

Envanter: `removed-generated-files.json`; korunan dosyalar: `protected-files-sha256.json`; trace içerikleri: `profile-archives-sha256.json`; doğrulama: `verification.json`.
