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
	if frame <= 210:
		RenderingServer.call_on_render_thread(step.bind(frame))

func step(i: int):
	var camera := Transform3D(Basis.IDENTITY, Vector3(0 if i < 42 else 0.1, 0, 2))
	gpu.set_lights([] if i < 84 else [{"position": Vector3(0, 1, 2), "power": Color.WHITE}])
	if i == 126:
		gpu.set_material(0, Color.BLACK, Color.GREEN, 1.0)
	if i == 168:
		gpu.set_offset(0, Vector3(30, 0, 0))
	if i == 210:
		gpu.set_features(7)
	var color := gpu.render(camera, 60, 1, Vector3.ZERO, Color.BLACK, 1)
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
	if i == 210:
		gpu.release()
		finish.call_deferred(valid)

func finish(ok: bool):
	print("STEADY PASS" if ok else "STEADY FAIL")
	get_tree().quit(0 if ok else 1)
