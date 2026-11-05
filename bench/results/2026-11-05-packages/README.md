# 5.1.0 dağıtım doğrulaması — 5 Kasım 2026

macOS: evrensel Release editör, Player ve Son Fener script modülü. Paket
editörü açıldı; 21 script'li örnek oyun, derleyiciyle ve hazır modül
yoluyla dışa aktarılıp çalıştırıldı. Son DMG bütünlük ve imza kapısını
geçti. DMG içindeki 552 dosya staging uygulamasıyla SHA-256 üzerinden
eşleşti; sistem dışı Homebrew bağımlılığı bulunmadı; SDK ABI17 doğrulandı.
Editör ayrıca salt okunur DMG üzerinden açıldı.

Düzeltmeler: bağımlılık lisanslarını silinebilen kaynak önbelleğinden alma
hatası; FinderInfo ile app imzasının bozulması; Resources altında gömülü
Player ve hazır script modülünün açıkça imzalanması. Paket betiği artık
üretilmiş DMG'yi açıp uygulama, Player ve hazır modülleri doğruluyor.

Intel/macOS 12 gerçek cihaz koşusu yapılmadı; iki mimarinin bulunması
böyle bir koşunun yerine geçmez. İmza ad-hoc; Apple notarization yok.

Windows: [güncel özel depo Actions koşusu](https://github.com/MemoryHearth/MyEngine2D/actions/runs/42029518775).
Paket/test sonucu henüz tamamlanmadı.
