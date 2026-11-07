# Windows paketleri ve test süreleri — 7 Kasım 2026

- Paket/çalışan motor kaynağı: `9977fa6`; navigation düzeltmesi `a38801a` dahil. Paketler `dist/` içinde, büyük binary'ler Git'e eklenmez.
- Debug ve Release: derleme/CTest, kaynak ve binary kimliği QA'sı, zorunlu Mesa OpenGL/Vulkan adımları başarılı. Release CTest 38/38; sıkı grafik kontrolü 29/29, ± fazlar 20/20.
- Genel Actions sonucu `cancelled`; yeşil tam koşu iddiası yok. Release'in ek sıfır-faz tanısı, bilgi satırını hesaba katmayan ayrıştırıcı nedeniyle başarısızdı. `c02bacd`, gerçek Windows çıktısı ve 9 birim testiyle düzeltildi; orijinal başarısız kayıtlar korunur.
- Süreyi kısaltma isteğiyle yinelenen `42375329559` ve ilk koşunun kalan isteğe bağlı Debug tanıları durduruldu. Debug artifact'ı/logu alınamadı; tamamlanmış zorunlu adımların durumları `run.json` içinde. Debug için toplanmamış ayrıntılı sayılar/binary hash iddia edilmez.
- ZIP: CRC/yol güvenliği, 1037 dosya, x64 PE, SDK5.1/ABI17 ve güncel navigation başlıkları doğrulandı. Test sürücüleri pakette yok.
- `50955cb`: CTest 2→1, GPU doğruluğu 2→1; günlük Debug, paket kabulü Debug/Release. Faz tanısı, native GPU araştırması ve beşli reliability isteğe bağlı. İptal edilen koşuda ek tanılar başlamaz. 17 test altyapısı birim kontrolü geçti; motor kaynakları değişmediğinden C++ derlemesi yinelenmedi. Yeni toplam CI süresi ölçülmedi.
- Fiziksel Windows GPU / 4K performans kabulü değildir.

[Koşu](https://github.com/MemoryHearth/MyEngine2D/actions/runs/42373777158). Kalıcı kaynak/sonuç kapsamı `acceptance-summary.json`, paket kimlikleri `package-validation.json` içinde.
