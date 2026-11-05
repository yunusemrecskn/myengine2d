# Windows örnekleme sınırı incelemesi

Ayrıntılı bulgu: [Windows grafik incelemesi](../../../docs/WINDOWS_GRAFIK_INCELEME.md).

`Debug-results.json` / `Release-results.json`, orijinal 42029518775 koşusunun
sonuçlarıdır. PNG'ler ilgili klasörlerde, eşik aşan koordinatlar
`pixel-analysis.log` içinde. İki yapılandırmanın aynı API çıktıları tam eşittir.
`macOS-phase-results.json`, yerel 9/9 kontrolü saklar. Windows kontrollü
faz koşusu 42044091380 henüz tamamlanmadı.

Piksel incelemesini yeniden üretmek için proje kökünde:

```sh
clang++ -O2 -std=c++17 -IThirdParty bench/results/2026-11-05-windows-parity/png_diff.cpp -o /tmp/png_diff
/tmp/png_diff bench/results/2026-11-05-windows-parity/Debug/opengl-light.png bench/results/2026-11-05-windows-parity/Debug/vulkan-light.png 2
```

İnceleme kodu yalnız RGBA görüntülerini okur; maske, tolerans artırımı veya
üretim çizicisinde değişiklik yapmaz.
