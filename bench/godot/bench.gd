# ══════════════════════════════════════════════════════════════════════════════
#  MyEngine 2D ↔ Godot render kıyası — Godot tarafı
#
#  tests/render_bench.cpp'nin --window modundaki senaryoların BİREBİR aynısını
#  kurar: aynı sayı, boyut, konum, doku (aynı formülle üretilir), renk ve kamera.
#  Pencereye 1280×720 piksel çizilir, VSync kapalıdır, kare sınırı yoktur.
#
#  Kare süresi ardışık iki _process arası duvar saatidir: simülasyon + render
#  + sunum, yani motorun bir oyun karesinin tamamı.
#
#      Godot --path bench/godot --disable-vsync -- --scenario=static --frames=600
#
#  physics_*: her kare TAM BİR fizik adımı atılsın diye --fixed-fps 60 ile
#  çalıştırılır (gerçek zaman eşitlemesi kapanır, kare yine sınırsız hızdadır).
#
#  Çıktı satırı (tools/compare_godot.sh okur):
#      RESULT <senaryo> <kare_ort_ms> <kare_p50_ms> <fps> <render_cpu_p50_ms> <fizik_p50_ms>
# ══════════════════════════════════════════════════════════════════════════════
extends Node2D

const SPACING := 56.0
const WARMUP := 30          # MyEngine bench ile aynı (fizik senaryoları aynı adımları ölçsün)
const PALETTE := [
	Color(0.95, 0.45, 0.40), Color(0.98, 0.75, 0.30), Color(0.45, 0.85, 0.50),
	Color(0.35, 0.70, 0.95), Color(0.70, 0.55, 0.95), Color(0.95, 0.55, 0.80),
]

var scenario := "static"
var shot_path := ""            # --shot=dosya.png → son kare PNG olarak kaydedilir
var SPRITE_COUNT := 10000      # --count ile değişir (MyEngine: --count)
var frames := 600
var frame := 0
var last_us := 0
var start_us := 0
var frame_ms: PackedFloat64Array = []
var cpu_ms: PackedFloat64Array = []
var physics_ms: PackedFloat64Array = []
var parents: Array[Node2D] = []
var viewport_rid: RID
var font: FontFile


# Dünya içi metin: MyEngine'deki TextComponent'in Godot karşılığı. draw_string
# komutları önbelleğe alınır; Label'dan (Control yerleşimi) daha hafiftir.
class TextItem extends Node2D:
	var text := ""
	var font: Font
	var color := Color.WHITE
	var centered := false

	func _draw() -> void:
		var pos := Vector2.ZERO
		if centered:
			var w := font.get_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, -1, 32).x
			pos.x = -w * 0.5
			pos.y = font.get_ascent(32) * 0.5
		draw_string(font, pos, text, HORIZONTAL_ALIGNMENT_LEFT, -1, 32, color)


func _ready() -> void:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--scenario="):
			scenario = arg.substr(11)
		elif arg.begins_with("--frames="):
			frames = maxi(1, int(arg.substr(9)))
		elif arg.begins_with("--count="):
			SPRITE_COUNT = maxi(1, int(arg.substr(8)))
		elif arg.begins_with("--shot="):
			shot_path = arg.substr(7)

	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	Engine.max_fps = 0
	# MyEngine'deki dokular Nearest filtreli ve mipmap'siz üretilir.
	texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST

	viewport_rid = get_viewport().get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(viewport_rid, true)

	var bounds := build_scenario()
	if bounds.size == Vector2.ZERO:
		printerr("Bilinmeyen senaryo: ", scenario)
		get_tree().quit(2)
		return

	# Kamera sahne dikdörtgenini pencereye sığdırır (MyEngine: fitContain).
	var view := get_viewport().get_visible_rect().size
	var cam := Camera2D.new()
	cam.position = bounds.get_center()
	var z := minf(view.x / bounds.size.x, view.y / bounds.size.y)
	cam.zoom = Vector2(z, z)
	add_child(cam)
	cam.make_current()
	print("godot ", Engine.get_version_info().string, " | ",
		RenderingServer.get_video_adapter_name(), " | ",
		RenderingServer.get_current_rendering_driver_name(), " | ",
		RenderingServer.get_current_rendering_method(), " | gorunum ",
		view, " | pencere ", DisplayServer.window_get_size())


func _process(_delta: float) -> void:
	var now := Time.get_ticks_usec()
	# Son karede (ölçüm bitti) döndürme: MyEngine ile aynı adım sayısı olsun.
	if scenario == "hierarchy" and frame < WARMUP + frames:
		# y ekseni ters: MyEngine'deki saat yönü tersine +0.01 rad = burada -0.01
		for p in parents:
			p.rotation -= 0.01

	frame += 1
	if frame == WARMUP:
		start_us = now
	elif frame > WARMUP and frame <= WARMUP + frames:
		frame_ms.append((now - last_us) / 1000.0)
		cpu_ms.append(RenderingServer.viewport_get_measured_render_time_cpu(viewport_rid)
			+ RenderingServer.get_frame_setup_time_cpu())
		physics_ms.append(Performance.get_monitor(Performance.TIME_PHYSICS_PROCESS) * 1000.0)
	elif frame == WARMUP + frames + 1:
		var avg := (now - start_us) / 1000.0 / float(frame - WARMUP)
		print("RESULT %s %.4f %.4f %.1f %.4f %.4f" % [scenario, avg, median(frame_ms),
			1000.0 / avg, median(cpu_ms), median(physics_ms)])
		if shot_path != "":
			get_viewport().get_texture().get_image().save_png(shot_path)
		get_tree().quit(0)
	last_us = now


func median(values: PackedFloat64Array) -> float:
	if values.is_empty():
		return 0.0
	var sorted := values.duplicate()
	sorted.sort()
	return sorted[sorted.size() / 2]


# ── Dokular (tests/render_bench.cpp ile aynı formül) ────────────────────────
func make_checker(cells: int, r: int, g: int, b: int) -> ImageTexture:
	var data := PackedByteArray()
	data.resize(32 * 32 * 4)
	for y in 32:
		for x in 32:
			var on := ((x / cells) + (y / cells)) % 2 == 0
			var i := (y * 32 + x) * 4
			data[i] = r if on else 24
			data[i + 1] = g if on else 24
			data[i + 2] = b if on else 24
			data[i + 3] = 255
	return ImageTexture.create_from_image(
		Image.create_from_data(32, 32, false, Image.FORMAT_RGBA8, data))


func make_white() -> ImageTexture:
	var img := Image.create(1, 1, false, Image.FORMAT_RGBA8)
	img.fill(Color.WHITE)
	return ImageTexture.create_from_image(img)


func make_tileset_image() -> Image:
	const CELL := 16
	const COLS := 4
	var size := CELL * COLS
	var data := PackedByteArray()
	data.resize(size * size * 4)
	for y in size:
		for x in size:
			var idx := (y / CELL) * COLS + (x / CELL)
			var edge := (x % CELL) == 0 or (y % CELL) == 0
			var i := (y * size + x) * 4
			data[i] = 20 if edge else 60 + idx * 12
			data[i + 1] = 20 if edge else 200 - idx * 9
			data[i + 2] = 20 if edge else 90 + (idx * 37) % 150
			data[i + 3] = 255
	return Image.create_from_data(size, size, false, Image.FORMAT_RGBA8, data)


func checkers() -> Array[ImageTexture]:
	var list: Array[ImageTexture] = []
	for i in 24:
		list.append(make_checker(2 + i % 6, 80 + i * 7, 220 - i * 5, 40 + i * 8))
	return list


# ── Izgara (MyEngine: kenar = ceil(sqrt(n)), aralık 56, y yukarı) ───────────
func grid_side(count: int) -> int:
	return int(ceil(sqrt(float(count))))


# MyEngine y yukarı, Godot y aşağı: dikey eksen çevrilir.
func grid_pos(i: int, side: int) -> Vector2:
	var off := side * SPACING * 0.5
	return Vector2((i % side) * SPACING - off, -((i / side) * SPACING - off))


func grid_bounds(count: int) -> Rect2:
	var half := grid_side(count) * SPACING * 0.5 + SPACING
	return Rect2(-half, -half, half * 2.0, half * 2.0)


# MyEngine'de sprite boyutu dünya birimidir (40×40); Godot'ta doku boyutu × ölçek.
func add_sprite(tex: Texture2D, i: int, side: int, world_size: Vector2,
		parent: Node = self) -> Sprite2D:
	var s := Sprite2D.new()
	s.texture = tex
	s.position = grid_pos(i, side)
	s.scale = world_size / Vector2(tex.get_size())
	s.modulate = PALETTE[i % 6]
	parent.add_child(s)
	return s


func build_scenario() -> Rect2:
	match scenario:
		"empty":
			return Rect2(-640, -360, 1280, 720)

		"static":
			var white := make_white()
			var side := grid_side(SPRITE_COUNT)
			for i in SPRITE_COUNT:
				add_sprite(white, i, side, Vector2(40, 40))
			return grid_bounds(SPRITE_COUNT)

		"glow":
			# static + WorldEnvironment: 2D'de parlama ve renk ayarı (MyEngine:
			# Sahne ayarları → Görüntü). İki motorun parlama algoritması farklıdır;
			# bu senaryo maliyeti karşılaştırır, görüntüyü değil.
			var white := make_white()
			var side := grid_side(SPRITE_COUNT)
			for i in SPRITE_COUNT:
				add_sprite(white, i, side, Vector2(40, 40))
			var env := Environment.new()
			env.background_mode = Environment.BG_CANVAS
			env.glow_enabled = true
			env.glow_intensity = 1.0
			env.glow_hdr_threshold = 0.8
			env.adjustment_enabled = true
			env.adjustment_contrast = 1.1
			env.adjustment_saturation = 1.2
			var we := WorldEnvironment.new()
			we.environment = env
			add_child(we)
			return grid_bounds(SPRITE_COUNT)

		"lights":
			# static + CanvasModulate (ortam) + 8 gölgeli PointLight2D + 40
			# LightOccluder2D kutu. İki motorun ışık/gölge algoritması farklıdır;
			# bu senaryo maliyeti karşılaştırır.
			var white := make_white()
			var side := grid_side(SPRITE_COUNT)
			for i in SPRITE_COUNT:
				add_sprite(white, i, side, Vector2(40, 40))
			var b := grid_bounds(SPRITE_COUNT)
			var half := b.end.x
			var grad := Gradient.new()
			grad.set_color(0, Color.WHITE)
			grad.set_color(1, Color(1, 1, 1, 0))
			var tex := GradientTexture2D.new()
			tex.gradient = grad
			tex.fill = GradientTexture2D.FILL_RADIAL
			tex.fill_from = Vector2(0.5, 0.5)
			tex.fill_to = Vector2(1.0, 0.5)
			tex.width = 256
			tex.height = 256
			for i in 8:
				var a := float(i) / 8.0 * TAU
				var light := PointLight2D.new()
				light.texture = tex
				light.texture_scale = (half * 0.6) / 128.0
				light.position = Vector2(cos(a) * half * 0.5, -sin(a) * half * 0.5)
				light.color = Color(0.6 + 0.05 * i, 0.8, 1.0 - 0.05 * i)
				light.energy = 1.2
				light.shadow_enabled = true
				light.shadow_filter = Light2D.SHADOW_FILTER_PCF5
				add_child(light)
			for i in 40:
				var occ := LightOccluder2D.new()
				var poly := OccluderPolygon2D.new()
				poly.polygon = PackedVector2Array([Vector2(-60, -60), Vector2(60, -60),
					Vector2(60, 60), Vector2(-60, 60)])
				occ.occluder = poly
				occ.position = Vector2((i * 389) % 4000 - 2000, -((i * 613) % 4000 - 2000))
				add_child(occ)
			var cm := CanvasModulate.new()
			cm.color = Color(0.2, 0.2, 0.3)
			add_child(cm)
			return b

		"scaled":
			var tex := checkers()[0]
			var side := grid_side(SPRITE_COUNT)
			for i in SPRITE_COUNT:
				add_sprite(tex, i, side, Vector2(40 * 1.25, 40 * 0.75))
			return grid_bounds(SPRITE_COUNT)

		"rotated":
			var tex := checkers()[1]
			var side := grid_side(SPRITE_COUNT)
			for i in SPRITE_COUNT:
				var s := add_sprite(tex, i, side, Vector2(40 * 1.1, 40 * 0.9))
				s.flip_h = (i % 2) == 0
				s.rotation_degrees = -float((i * 37) % 350 + 5)
			return grid_bounds(SPRITE_COUNT)

		"multitex":
			var list := checkers()
			var side := grid_side(SPRITE_COUNT)
			for i in SPRITE_COUNT:
				add_sprite(list[i % list.size()], i, side, Vector2(40, 40))
			return grid_bounds(SPRITE_COUNT)

		"tilemap":
			const SIZE := 200
			const CELL := 32.0
			var half := SIZE * CELL * 0.5
			var tileset := TileSet.new()
			tileset.tile_size = Vector2i(16, 16)
			var atlas := TileSetAtlasSource.new()
			atlas.texture = ImageTexture.create_from_image(make_tileset_image())
			atlas.texture_region_size = Vector2i(16, 16)
			for y in 4:
				for x in 4:
					atlas.create_tile(Vector2i(x, y))
			tileset.add_source(atlas, 0)
			var layer := TileMapLayer.new()
			layer.tile_set = tileset
			layer.scale = Vector2(2, 2)          # 16 px karo → 32 dünya birimi
			layer.position = Vector2(-half, -half)
			for r in SIZE:
				for c in SIZE:
					if (c * 7 + r * 11) % 11 == 0:
						continue
					var gid := (c * 7 + r * 3) % 16
					layer.set_cell(Vector2i(c, r), 0, Vector2i(gid % 4, gid / 4))
			add_child(layer)
			return Rect2(-half, -half, half * 2.0, half * 2.0)

		"text":
			font = FontFile.new()
			font.load_dynamic_font(ProjectSettings.globalize_path("res://") + "../../templates/platformer/fonts/Inter.ttf")
			const COUNT := 400
			var side := grid_side(COUNT)
			var spacing := 260.0
			var off := side * spacing * 0.5
			for i in COUNT:
				var t := TextItem.new()
				t.font = font
				t.text = "Skor " + str(10000 + i * 37) + " MyEngine"
				t.color = PALETTE[i % 6]
				t.centered = (i % 2) == 0
				var s := 0.8 + 0.1 * float(i % 4)
				t.scale = Vector2(s, s)
				t.position = Vector2((i % side) * spacing - off,
					-((i / side) * 70.0 - side * 35.0))
				add_child(t)
			return Rect2(-off - 200.0, -side * 35.0 - 100.0,
				off * 2.0 + 400.0, side * 70.0 + 200.0)

		"hierarchy":
			# 100 ebeveyn × 100 çocuk; ebeveynler her kare döner → 10k çocuğun
			# dünya dönüşümü her kare yeniden hesaplanır.
			var tex := checkers()[2]
			var parent_count := maxi(1, SPRITE_COUNT / 100)
			var pside := grid_side(parent_count)
			for p in parent_count:
				var parent := Node2D.new()
				parent.position = Vector2(((p % pside) - (pside - 1) * 0.5) * 560.0,
					-(((p / pside) - (pside - 1) * 0.5) * 560.0))
				add_child(parent)
				parents.append(parent)
				for c in 100:
					var s := Sprite2D.new()
					s.texture = tex
					s.position = Vector2(((c % 10) - 4.5) * SPACING, -(((c / 10) - 4.5) * SPACING))
					s.scale = Vector2(40, 40) / Vector2(tex.get_size())
					s.modulate = PALETTE[(p * 100 + c) % 6]
					parent.add_child(s)
			return grid_bounds(parent_count * 100)

		"physics_boxes", "physics_circles":
			return build_physics(scenario == "physics_circles")

		"overdraw":
			# 1:1 ölçekte 300 adet 512×512 yarı saydam sprite: dolgu (fill-rate)
			# sınırlı GPU yükü.
			var list := checkers()
			for i in 300:
				var s := Sprite2D.new()
				s.texture = list[i % list.size()]
				s.position = Vector2((i * 97) % 1280 - 640, -((i * 53) % 720 - 360))
				s.scale = Vector2(512, 512) / Vector2(32, 32)
				var c: Color = PALETTE[i % 6]
				c.a = 0.35
				s.modulate = c
				add_child(s)
			return Rect2(-640, -360, 1280, 720)

	return Rect2()


# ── Fizik: kutu/daire yığını (tests/render_bench.cpp ile aynı yerleşim) ─────
# 100 sütun, 24 px aralık, tek sıralar 6 px kaydırılmış; zemin + iki duvar.
# Yerçekimi Godot varsayılanı 980 px/s² (MyEngine bench'i de 980 kullanır).
func build_physics(circles: bool) -> Rect2:
	var n := SPRITE_COUNT
	var cols := mini(n, 100)
	var rows := int(ceil(float(n) / cols))
	var ground_y := 400.0                    # y aşağı: MyEngine'de -400
	var width := cols * 24.0
	var mat := PhysicsMaterial.new()
	mat.friction = 0.6
	mat.bounce = 0.0
	var white := make_white()
	add_static_box(Vector2(0, ground_y + 20.0), Vector2(width + 200.0, 40.0), mat, white)
	add_static_box(Vector2(-(width * 0.5 + 60.0), ground_y - 1000.0), Vector2(40, 2000), mat, white)
	add_static_box(Vector2(width * 0.5 + 60.0, ground_y - 1000.0), Vector2(40, 2000), mat, white)

	var box_shape := RectangleShape2D.new()
	box_shape.size = Vector2(20, 20)
	var circle_shape := CircleShape2D.new()
	circle_shape.radius = 10.0
	for i in n:
		var col := i % cols
		var row := i / cols
		var body := RigidBody2D.new()
		body.position = Vector2((col - (cols - 1) * 0.5) * 24.0 + (6.0 if row % 2 == 1 else 0.0),
			ground_y - (12.0 + row * 24.0 + 4.0))
		body.physics_material_override = mat
		# Uyku kapalı (MyEngine: canSleep = false): ham çözücü hızı ölçülür.
		body.can_sleep = false
		var cs := CollisionShape2D.new()
		cs.shape = circle_shape if circles else box_shape
		body.add_child(cs)
		var s := Sprite2D.new()
		s.texture = white
		s.scale = Vector2(20, 20)
		s.modulate = PALETTE[i % 6]
		body.add_child(s)
		add_child(body)
	return Rect2(-(width * 0.5 + 100.0), ground_y - (rows * 24.0 + 100.0),
		width + 200.0, rows * 24.0 + 160.0)


func add_static_box(center: Vector2, size: Vector2, mat: PhysicsMaterial, tex: Texture2D) -> void:
	var body := StaticBody2D.new()
	body.position = center
	body.physics_material_override = mat
	var shape := RectangleShape2D.new()
	shape.size = size
	var cs := CollisionShape2D.new()
	cs.shape = shape
	body.add_child(cs)
	var s := Sprite2D.new()
	s.texture = tex
	s.scale = size
	s.modulate = Color(0.35, 0.37, 0.42)
	body.add_child(s)
	add_child(body)
