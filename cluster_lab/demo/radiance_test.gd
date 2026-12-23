extends Node

const SIZE := Vector2i(160, 96)

func _ready():
	RenderingServer.call_on_render_thread(check)

func sample_image(output: RID) -> Image:
	var pixels := RenderingServer.get_rendering_device().texture_get_data(output, 0)
	return Image.create_from_data(SIZE.x, SIZE.y, false, Image.FORMAT_RGBA8, pixels)

func check_probes(virtual: bool) -> bool:
	var gpu := ClusterRendererRD.new()
	gpu.set_features(7 | 16)
	var wall := QuadMesh.new()
	wall.size = Vector2(8, 5)
	var receiver := gpu.add_mesh(wall, Transform3D.IDENTITY, Color.WHITE, Color.BLACK, 1)
	var bump := Image.create_empty(256, 256, false, Image.FORMAT_RGBA8)
	bump.fill(Color(0.1, 0.5, 0.8))
	bump.fill_rect(Rect2i(128, 0, 128, 256), Color(0.9, 0.5, 0.8))
	if virtual:
		if not gpu.set_virtual_map(receiver, 1, bump, 16):
			return false
	else:
		gpu.set_map(receiver, 1, bump)
	# Symmetric emitters behind the camera. Opposite shading normals
	# on one flat receiver should keep probe coverage and separate colors.
	var light := BoxMesh.new()
	light.size = Vector3(6, 8, 0.1)
	for side in [-1, 1]:
		var tint := Color.RED if side < 0 else Color.BLUE
		gpu.add_mesh(light, Transform3D(Basis.IDENTITY, Vector3(3 * side, 0, 3)), Color.BLACK, tint * 4, 1)
	if not gpu.initialize(SIZE):
		gpu.release()
		return false
	var image: Image
	for i in 20:
		image = sample_image(gpu.render(Transform3D(Basis.IDENTITY, Vector3(0, 0, 2)), 60, 0.4, Vector3.ZERO, Color.BLACK, 3))
	var stats := gpu.counters()
	var diff := Vector2.ZERO
	for y in range(16, 80):
		for x in range(48, 72):
			var a := image.get_pixel(x, y)
			var b := image.get_pixel(159 - x, y)
			diff += Vector2(a.r - a.b, b.b - b.r)
	diff /= 1536.0
	print("Mapped probes virtual=", virtual, " interpolated=", stats[48], " contrast=", diff)
	gpu.release()
	return stats[48] > 10000 and diff.x > 0.2 and diff.y > 0.2

func check_reflection() -> bool:
	var gpu := ClusterRendererRD.new()
	gpu.set_features(7)
	var wall := QuadMesh.new()
	wall.size = Vector2(8, 5)
	gpu.add_mesh(wall, Transform3D.IDENTITY, Color.BLACK, Color.BLACK, 0)
	var light := BoxMesh.new()
	light.size = Vector3(20, 20, 0.1)
	var emitter := gpu.add_mesh(light, Transform3D(Basis.IDENTITY, Vector3(0, 0, 3)), Color.BLACK, Color.RED * 4, 1)
	if not gpu.initialize(SIZE):
		gpu.release()
		return false
	var ok := true
	for i in 5:
		if i == 3:
			gpu.set_material(emitter, Color.BLACK, Color.BLUE * 4, 1)
		var image := sample_image(gpu.render(Transform3D(Basis.IDENTITY, Vector3(0, 0, 2)), 60, 0.4, Vector3.ZERO, Color.BLACK, 1))
		var stats := gpu.counters()
		var center := image.get_pixel(80, 48)
		print("Reflection frame=", i, " accepted=", stats[39], " rejected=", stats[40], " center=", center)
		if i == 3:
			ok = ok and stats[40] > 10000 and center.b > center.r + 0.4
		elif i > 0:
			ok = ok and stats[39] > 10000
	gpu.release()
	return ok

func check():
	var ok := check_probes(false)
	ok = check_probes(true) and ok
	ok = check_reflection() and ok
	print("RADIANCE PASS" if ok else "RADIANCE FAIL")
	get_tree().quit.call_deferred(0 if ok else 1)
