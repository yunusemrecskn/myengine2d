# Taban çizgileri (Faz B0, 2026-10-17)

Faz B mimari değişiklikleri davranışı değiştirmemeli, dosyaları büyütmemeli ve
yavaşlatmamalı. Karşılaştırma için bugünkü (v4.1.0, commit B0) değerler:

## İkili boyutları — macOS arm64, `mac-release` (Homebrew bağımlılıklarıyla)

| Dosya | Boyut |
|---|---|
| `MyEngine.app/Contents/MacOS/MyEngine` (editör) | 8 579 064 B |
| `MyEngine.app` (paket, kaynaklarla) | 30 MB |
| `MyEnginePlayer.app/Contents/MacOS/MyEnginePlayer` | 8 557 792 B |
| Player'daki ImGui sembolü (`nm \| grep -ci imgui`) | **1311** (B4 hedefi: 0) |
| Dışa aktarılan platformer: çalıştırıcı | 8 508 192 B |
| Dışa aktarılan platformer: `.app` / `-macOS.zip` | 12 MB / 6,1 MB |
| `game.pak` | 3,8 MB |

Player ile editörün neredeyse aynı boyutta olması, oyunun editörü ve ImGui'yi
taşıdığını gösterir (B2–B4 bunu ayırır).

### B4 sonrası (2026-10-18, aynı koşullar)

| Dosya | B0 | B4 |
|---|---|---|
| `MyEngine` (editör) | 8 579 064 B | 8 582 904 B |
| `MyEnginePlayer` | 8 557 792 B | **6 309 728 B** (−%26) |
| Player'daki ImGui sembolü | 1311 | **0** (ctest `game_purity` denetler) |
| Dışa aktarılan platformer: `.app` / `-macOS.zip` | 12 MB / 6,1 MB | 10 MB / 5,4 MB |

## Testler

- ctest: 8 grup (engine_core, game_exporter, script_builder, gameplay_layer,
  scene_correctness, demo_game, **baseline**, **architecture_layers**).
  B4'ten sonra 9: **game_purity** (player'da editör/ImGui yok, SDK'da başlıkları yok).
- `tools/check_layers.py`: B0'da 32 ihlal (taban çizgisi dosyası); B7 sonunda 0 ihlal, `--strict` zorunlu ve taban çizgisi dosyası kaldırıldı.
- Altın dosyalar: `tests/golden/` (19 dosya); güncelleme `MYENGINE_UPDATE_GOLDEN=1`.

## Render ölçümü — ALINMADI

Ölçüm günü makine pildeydi (%17). Pilde macOS GPU'yu en düşük güç durumunda
tutar ve pencere kipi ölçümleri gürültülü olur. Taban çizgisi prize takılıyken,
makine boştayken alınmalıdır:

    cmake --build build/mac-release
    ./build/mac-release/MyEngineRenderBench metal --frames 1200
    ./build/mac-release/MyEngineRenderBench metal --window

Faz B sonunda aynı komutlar ve `tools/compare_godot.sh` ile karşılaştırılır.
