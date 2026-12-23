extends Node3D

# An opaque quad fills more than 65535 workgroups. Compare both direct and
# compact shading, then exercise sparse temporal links in the final rows.
var gpu := ClusterRendererRD.new()
var size := Vector2i(3839, 2159) if "--odd" in OS.get_cmdline_user_args() else Vector2i(3840, 2160)

func _ready():
	var mesh := QuadMesh.new()
	mesh.size = Vector2(10, 10)
	gpu.add_mesh(mesh, Transform3D.IDENTITY, Color.RED, Color.RED, 1)
	RenderingServer.call_on_render_thread(check)

func check():
	if not gpu.initialize(size):
		finish.call_deferred(false)
		return
	var rd := RenderingServer.get_rendering_device()
	var camera := Transform3D(Basis.IDENTITY, Vector3(0, 0, 3))
	var reference := PackedByteArray()
	var good := true
	for flags in [0, 512]:
		gpu.set_features(flags)
		var output := gpu.render(camera, 60, 0.4, Vector3.ZERO, Color.BLACK, 2)
		var pixels := rd.texture_get_data(output, 0)
		good = good and pixels.size() == size.x * size.y * 4 and pixels[-4] > 150 and pixels[-3] < 5
		if flags == 0:
			reference = pixels
		else:
			good = good and pixels == reference
	gpu.set_features(1 | 4 | 16 | 512 | 4096 | 16384)
	var bottom := -3.0 * tan(deg_to_rad(30.0)) * 0.95
	gpu.set_instance_transform(0, Transform3D(Basis.IDENTITY.scaled(Vector3(0.015, 0.015, 1.0)), Vector3(0, bottom, 0)))
	for i in 3:
		gpu.render(camera, 60, 0.4, Vector3.ZERO, Color.BLACK, 1)
	var motion := rd.texture_get_data(gpu.get_motion(), 0)
	var index := int(size.y * 0.975) * size.x + (size.x >> 1)
	var link := motion.decode_float(index * 16 + 8)
	var stats := gpu.counters()
	print("Viewport ", size, " link=", link, " index=", index, " occupied=", stats[131])
	good = good and stats[131] > 0 and stats[131] < 5000 and int(link - 1) % (size.x * size.y) == index
	# Motion forces a fresh visibility pass. Resolve the final row through
	# the multi-row indirect dispatch, then retire it and verify empty depth.
	camera.origin.x = 0.01
	gpu.render(camera, 60, 0.4, Vector3.ZERO, Color.BLACK, 1)
	var queued := gpu.counters()[144]
	print("Viewport queued tiles=", queued)
	good = good and (queued > 0 and queued < 5000 if size.x == 3840 else queued == -1)
	good = good and rd.texture_get_data(gpu.get_depth(), 0).decode_float(index * 4) > 0.0
	for x in [30.0, 31.0]:
		camera.origin.x = x
		gpu.render(camera, 60, 0.4, Vector3.ZERO, Color.BLACK, 1)
		good = good and rd.texture_get_data(gpu.get_depth(), 0).decode_float(index * 4) == 0.0
	if size.x == 3840:
		good = good and gpu.counters()[144] == 0
	finish.call_deferred(good)

func finish(ok: bool):
	print("LARGE VIEW PASS" if ok else "LARGE VIEW FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
