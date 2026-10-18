# Geliştirme araçları

Bu klasör motorun kendisinin parçası değildir; derlemeye dahil edilmez.
Örnek oyunun (Son Fener) script'leri `templates/sonfener/Scripts/` klasöründedir; görsellerini,
seslerini ve bölümlerini `tools/sonfener/` altındaki üreticiler yazar (bkz. `docs/SON_FENER.md`).

| Araç | Ne yapar |
|---|---|
| `compile_shaders.sh` | GLSL kaynaklarından SPIR-V başlıkları üretir |
| `rhi_parity.sh` | Aynı sahneyi her grafik arka ucunda çizip farkları raporlar |
| `icons_preview.cpp` | Araç çubuğu ikonlarını pencere açmadan PNG'ye basar |

## icons_preview

İkonlar `ImDrawList` primitifleriyle elle çizildiği için gözle denetlenmeleri
gerekir. Bu araç ImGui bağlamını ekransız kurar, her ikonu 5× büyütülmüş
çizer, çıkan üçgenleri kendi yazılım rasterizer'ıyla doldurur ve
`icons_preview.png` dosyasını yazar. Böylece editörü açmadan (ve ekran
görüntüsü izni gerekmeden) ikon geometrisi kontrol edilebilir.

```bash
clang++ -std=c++17 -O1 -w -I. -IThirdParty -IThirdParty/imgui \
    tools/icons_preview.cpp Editor/EditorWidgets.cpp Editor/EditorAnim.cpp \
    ThirdParty/imgui/imgui.cpp ThirdParty/imgui/imgui_draw.cpp \
    ThirdParty/imgui/imgui_tables.cpp ThirdParty/imgui/imgui_widgets.cpp \
    -o /tmp/icons_preview && (cd /tmp && ./icons_preview)
```

Çıktıdaki çizgilerde görünen hafif pürüz aracın kendi rasterizer'ından gelir;
gerçek çizimde ImGui'nin kenar yumuşatması devrededir.
