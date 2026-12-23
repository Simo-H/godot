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
	# Unload before adopting the driver pipeline, then reuse the renderer.
	var cancelled := ClusterRendererRD.new()
	valid = cancelled.prepare_rigid_lighting(false, false)
	var slot := cancelled.add_mesh(QuadMesh.new(), Transform3D.IDENTITY, Color.WHITE, Color.BLACK, 1.0)
	valid = cancelled.set_virtual_texture(slot, Image.create_empty(257, 129, false, Image.FORMAT_RGBA8), 32) and valid
	valid = cancelled.prepare_static_shaders() and valid
	valid = cancelled.prepare_static_shaders() and valid
	cancelled.release()
	valid = cancelled.prepare_rigid_lighting(false, false) and valid
	cancelled.release()
	# Cancel after BLAS submission but before TLAS creation. Retry
	# with the same renderer and verify its first frame below.
	valid = gpu.prepare_static_shaders() and valid
	for phase in 6:
		if gpu.initialize_step(Vector2i(160, 90)) != 0:
			valid = false
			break
	gpu.release()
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
			for size in [Vector2i(160, 96), Vector2i(161, 91)]:
				valid = valid and check_blocks(size) and check_overlay(size)
			finish.call_deferred(valid)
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

# Hold the opaque input fixed at two metres. Compare every HDR component
# through motion, an empty visibility queue and a return to the same pixels.
func check_overlay(size: Vector2i) -> bool:
	var rd := RenderingServer.get_rendering_device()
	var fmt := RDTextureFormat.new()
	fmt.width = size.x
	fmt.height = size.y
	fmt.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	fmt.usage_bits = RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT
	var color := rd.texture_create(fmt, RDTextureView.new())
	fmt.format = RenderingDevice.DATA_FORMAT_R32_SFLOAT
	fmt.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT
	var depth := rd.texture_create(fmt, RDTextureView.new())
	rd.texture_clear(depth, Color((100.0 / 2.0 - 1.0) / 999.0, 0, 0), 0, 1, 0, 1)
	var reference := []
	var matches := true
	var lit := false
	for extra in [0, 16384]:
		var check := ClusterRendererRD.new()
		check.set_features(7 | 16 | 512 | 4096 | extra)
		if extra:
			matches = check.prepare_rigid_lighting(true, false) and matches
		var panel := QuadMesh.new()
		panel.size = Vector2(2.1, 1.65)
		check.add_mesh(panel, Transform3D.IDENTITY, Color.WHITE, Color.BLACK, 0.7)
		# Compare synchronous and queued mip chains, including edge tiles.
		var tex := Image.create_empty(129, 65, false, Image.FORMAT_RGBA8)
		tex.fill(Color(0.9, 0.82, 0.71))
		matches = check.set_virtual_texture(0, tex, 32) and matches
		var orm := Image.create_empty(65, 33, false, Image.FORMAT_RGBA8)
		orm.fill(Color(1.0, 0.7, 0.0))
		matches = check.set_virtual_map(0, 0, orm, 32) and matches
		tex.fill(Color.BLACK)
		if extra:
			matches = check.prepare_static_shaders() and matches
		# This isolated sub-five-pixel quad has no hardware fragments in
		# its tile. Only micropolygon coverage can make its depth visible.
		var micro := QuadMesh.new()
		micro.size = Vector2(0.08, 0.08)
		check.add_mesh(micro, Transform3D(Basis.IDENTITY, Vector3(1.65, 0.8, 0)), Color.GREEN, Color.BLACK, 0.7)
		# Exercise both old visibility lists. A hidden small quad must lose
		# the depth test, while the exposed one must survive the merge.
		var detail := QuadMesh.new()
		detail.size = Vector2(0.4, 0.4)
		check.add_mesh(detail, Transform3D(Basis.IDENTITY, Vector3(0, 0, -0.5)), Color.BLUE, Color.BLACK, 0.7)
		var source := check.add_mesh(detail, Transform3D(Basis.IDENTITY, Vector3(1.4, 0, 0)), Color.RED, Color.BLACK, 0.7)
		var copy := check.add_instances(source, [Transform3D(Basis.IDENTITY, Vector3(-2.8, 0, 0))])
		matches = matches and copy >= 0
		if not check.initialize(size):
			check.release()
			matches = false
			break
		for x in [0.0, 0.04, 12.0, 13.0, 0.04, 0.0]:
			var cam := Transform3D(Basis.IDENTITY, Vector3(x, 0, 2))
			check.render(cam, 60, 1, Vector3.ZERO, Color.BLACK, 1)
			rd.texture_clear(color, Color.BLACK, 0, 1, 0, 1)
			if not check.composite_scene(color, depth, RID(), size, 0.1, 100.0):
				matches = false
			var pixels := rd.texture_get_data(color, 0)
			var resolved := rd.texture_get_data(check.get_depth(), 0)
			if extra and size == Vector2i(160, 96):
				var counters := check.counters()
				var groups := counters[134]
				var tiles := counters[144]
				print("STEADY resolve tiles=", tiles, " camera=", x)
				if x == 13.0:
					matches = matches and tiles == 0
				elif x != 0.0:
					matches = matches and tiles > 0 and tiles < 240
				matches = matches and (groups == 0 if x >= 12.0 else groups > 0 and groups < 4)
				print("STEADY probe groups=", groups, " camera=", x)
			if extra == 0:
				reference.append(pixels)
				reference.append(resolved)
				lit = lit or pixels.decode_half(8 * ((size.y >> 1) * size.x + (size.x >> 1))) > 0
			else:
				matches = matches and pixels == reference.pop_front()
				matches = matches and resolved == reference.pop_front()
				if size == Vector2i(160, 96) and x == 0.0:
					matches = matches and check.counters()[10] > 0
		var stats := check.counters()
		var passes := 2 if extra == 0 else 1
		print("STEADY visibility draws=", stats[133], " single_pass=", stats[132])
		matches = matches and stats[133] == 6 * passes and stats[132] == (0 if extra == 0 else 6)
		check.release()
	rd.free_rid(color)
	rd.free_rid(depth)
	print("STEADY overlay ", size, " match=", matches, " lit=", lit)
	return matches and lit
