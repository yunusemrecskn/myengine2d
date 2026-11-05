# dmgbuild ayarları: macOS kurulum görüntüsü (tools/package_mac.sh kullanır).
# Pencerede solda MyEngine.app, sağda Uygulamalar kısayolu, aralarında ok
# (arka plan: tools/make_dmg_background.cpp; konumlar onunla aynı).
#
#   dmgbuild -s tools/dmg_settings.py -D app=<MyEngine.app> \
#            -D background=<arka.tiff> -D icon=<AppIcon.icns> "<birim adı>" <çıktı.dmg>
import os.path

app = defines["app"]  # noqa: F821 (dmgbuild verir)
app_name = os.path.basename(app)

files = [app]
symlinks = {"Uygulamalar": "/Applications"}
icon = defines.get("icon")  # noqa: F821  birim (disk) simgesi
background = defines["background"]  # noqa: F821

format = "ULFO"            # lzfse: macOS 10.11+, UDZO'dan küçük ve hızlı açılır
filesystem = "HFS+"

window_rect = ((200, 140), (640, 420))
default_view = "icon-view"
show_status_bar = False
show_tab_view = False
show_toolbar = False
show_pathbar = False
show_sidebar = False
show_icon_preview = False

icon_size = 112
text_size = 13
icon_locations = {
    app_name: (160, 205),
    "Uygulamalar": (480, 205),
}
# Finder'ın uygulama klasörüne com.apple.FinderInfo yazması, imzalanmış
# bundle'ı bozuyor. Yerleşim yalnız DMG'nin .DS_Store dosyasında tutulmalı.
hide_extensions = []
