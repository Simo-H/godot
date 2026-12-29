extends Node

const SIZE := Vector2i(160, 96)

func _ready():
	RenderingServer.call_on_render_thread(check)

func check():
	var gpu := ClusterRendererRD.new()
	gpu.set_features(7 | 16 | 32)
	var wall := QuadMesh.new()
	wall.size = Vector2(8, 5)
	var receiver := gpu.add_mesh(wall, Transform3D.IDENTITY, Color.BLACK, Color.BLACK, 0)
	var box := BoxMesh.new()
	box.size = Vector3(16, 16, 0.1)
	var lights: Array[int] = []
	for side in [-1, 1]:
		var tint := Color.RED if side < 0 else Color.BLUE
		lights.append(gpu.add_mesh(box, Transform3D(Basis.IDENTITY, Vector3(side * 8, 0, 3)), Color.BLACK, tint * 8, 1))
	if not gpu.initialize(SIZE):
		gpu.release()
		get_tree().quit.call_deferred(1)
		return
	var ok := true
	var sharp := 0
	var initial_noise := 0.0
	var lowest := 6144
	var highest := 0
	for i in 49:
		if i == 10:
			gpu.set_material(receiver, Color.BLACK, Color.BLACK, 0.5)
		if i == 26:
			for source in lights:
				gpu.set_material(source, Color.BLACK, Color.GREEN * 12, 1)
		var output := gpu.render(Transform3D(Basis.IDENTITY, Vector3(0, 0, 2)), 60, 0.4, Vector3.ZERO, Color.BLACK, 1)
		var c := gpu.counters()
		ok = ok and c[53] + c[54] == 6144
		if i == 0:
			ok = ok and c[53] == 6144
		if i >= 16 and i < 26:
			lowest = mini(lowest, c[53])
		if i >= 30:
			highest = maxi(highest, c[53])
		if i in [9, 10, 24, 26]:
			var data := RenderingServer.get_rendering_device().texture_get_data(output, 0)
			var image := Image.create_from_data(SIZE.x, SIZE.y, false, Image.FORMAT_RGBA8, data)
			var mixed := 0
			var noise := 0.0
			for y in range(12, 84):
				for x in range(56, 104):
					var pixel := image.get_pixel(x, y)
					# The split runs vertically. Adjacent rows have the same
					# expected response, so vertical differences measure noise.
					var above := image.get_pixel(x, y - 1)
					noise += absf(pixel.r - above.r) + absf(pixel.b - above.b)
					if minf(pixel.r, pixel.b) > 0.25 and pixel.g < 0.12:
						mixed += 1
			print("Glossy frame=", i, " mixed=", mixed, " vertical difference=", noise / 3456.0)
			if i == 9:
				sharp = mixed
				ok = ok and sharp < 100
			elif i == 10:
				initial_noise = noise
			elif i == 24:
				ok = ok and mixed > sharp + 300 and noise < initial_noise
			else:
				var center := image.get_pixel(80, 48)
				print("Relit center=", center, " refreshed=", c[53])
				ok = ok and center.g > maxf(center.r, center.b) + 0.3 and c[53] == 6144
	print("Probe updates stable minimum=", lowest, " changed peak=", highest)
	ok = ok and lowest < 768 and highest > lowest
	gpu.release()
	print("GLOSSY PASS" if ok else "GLOSSY FAIL")
	get_tree().quit.call_deferred(0 if ok else 1)
