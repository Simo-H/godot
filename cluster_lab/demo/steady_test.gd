extends Node

var gpu := ClusterRendererRD.new()
var frame := 0
var valid := true
var previous := 0
var previous_visibility := 0

func _ready():
	gpu.set_features(512 | 7)
	var panel := QuadMesh.new()
	panel.size = Vector2(3, 3)
	gpu.add_mesh(panel, Transform3D.IDENTITY, Color.WHITE, Color.RED, 0.7)
	RenderingServer.call_on_render_thread(start)

func start():
	if not gpu.initialize(Vector2i(160, 90)):
		finish.call_deferred(false)

func _process(_delta):
	frame += 1
	if frame <= 361:
		RenderingServer.call_on_render_thread(step.bind(frame))

func step(i: int):
	var camera := Transform3D(Basis.IDENTITY, Vector3(0 if i < 42 else 0.1, 0, 2))
	gpu.set_lights([] if i < 84 else [{"position": Vector3(0, 1, 2), "power": Color.WHITE}])
	if i == 126:
		gpu.set_material(0, Color.BLACK, Color.GREEN, 1.0)
	if i == 168:
		gpu.set_offset(0, Vector3(30, 0, 0))
	if i == 210:
		gpu.set_offset(0, Vector3.ZERO)
		gpu.set_features(512 | 128 | 7)
	if i == 361:
		camera.origin.x += 0.1
	if i == 360:
		gpu.set_material(0, Color.BLACK, Color.RED, 1.0)
	var color := gpu.render(camera, 60, 1, Vector3.ZERO, Color.BLACK, 1)
	if i > 210:
		if i == 338:
			previous = gpu.counters()[127]
		elif i == 359:
			var count := gpu.counters()[127]
			valid = valid and count >= previous + 20
			previous = count
		elif i == 360:
			var data := RenderingServer.get_rendering_device().texture_get_data(color, 0)
			var pixel := Image.create_from_data(160, 90, false, Image.FORMAT_RGBA8, data).get_pixel(80, 45)
			valid = valid and gpu.counters()[127] == previous and pixel.r > pixel.g
		elif i == 361:
			var motion := RenderingServer.get_rendering_device().texture_get_data(gpu.get_motion(), 0)
			var speed := motion.decode_float(16 * (45 * 160 + 80))
			var expected_speed := 0.1 * 45.0 / tan(deg_to_rad(30.0)) / 2.0 / 160.0
			print("STEADY rigid speed=", speed, " expected=", expected_speed)
			valid = valid and absf(speed - expected_speed) < 0.0001
			gpu.release()
			finish.call_deferred(valid and check_blocks(Vector2i(160, 96)) and check_blocks(Vector2i(161, 91)))
		return
	if i % 42 != 0 and i % 42 != 41:
		return
	var stats := gpu.counters()
	var reuse := stats[127]
	var visibility := stats[128]
	if i % 42 == 0:
		var expected := 1 if i in [84, 126] else 0
		valid = valid and visibility == previous_visibility + expected
	previous_visibility = visibility
	if i % 42 == 41:
		valid = valid and reuse > previous
	else:
		valid = valid and reuse == previous
		var pixels := RenderingServer.get_rendering_device().texture_get_data(color, 0)
		var center := Image.create_from_data(160, 90, false, Image.FORMAT_RGBA8, pixels).get_pixel(80, 45)
		print("STEADY frame=", i, " reuse=", reuse, " visibility=", visibility, " center=", center)
		if i == 126:
			valid = valid and center.g > center.r
		if i == 168:
			var depth := RenderingServer.get_rendering_device().texture_get_data(gpu.get_depth(), 0)
			valid = valid and depth.decode_float(4 * (45 * 160 + 80)) == 0.0
	previous = reuse

func finish(ok: bool):
	print("STEADY PASS" if ok else "STEADY FAIL")
	get_tree().quit(0 if ok else 1)

# Compare direct-only output for a full frame, sparse coverage, and an
# empty dispatch. Exercise both tiled indexing and a partial final group.
func check_blocks(size: Vector2i) -> bool:
	var check := ClusterRendererRD.new()
	var panel := QuadMesh.new()
	panel.size = Vector2(5, 3)
	check.add_mesh(panel, Transform3D.IDENTITY, Color.BLACK, Color.RED, 1.0)
	if not check.initialize(size):
		check.release()
		return false
	var rd := RenderingServer.get_rendering_device()
	var matches := true
	var colors := []
	var depths := []
	check.set_features(7)
	for x in [0.0, -3.0, 12.0]:
		var camera := Transform3D(Basis.IDENTITY, Vector3(x, 0, 2))
		var color := check.render(camera, 60, 1, Vector3.ZERO, Color.BLACK, 2)
		colors.append(rd.texture_get_data(color, 0))
		depths.append(rd.texture_get_data(check.get_depth(), 0))
	check.set_features(512 | 7)
	for x in [0.0, -3.0, 12.0]:
		var camera := Transform3D(Basis.IDENTITY, Vector3(x, 0, 2))
		var color := check.render(camera, 60, 1, Vector3.ZERO, Color.BLACK, 2)
		matches = matches and colors[0].size() == size.x * size.y * 4
		matches = matches and rd.texture_get_data(color, 0) == colors.pop_front()
		matches = matches and rd.texture_get_data(check.get_depth(), 0) == depths.pop_front()
	check.release()
	print("STEADY blocks ", size, " match=", matches)
	return matches
