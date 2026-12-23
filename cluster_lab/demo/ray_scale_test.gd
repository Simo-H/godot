extends Node

# A mirror requests all 96 sources. After most are hidden, the remaining
# source must stay detailed while the physical buffer contracts.
var gpu := ClusterRendererRD.new()
var running := false
var frame := 0
var good := true
var peak := 0
const SIZE := Vector2i(480, 288)

func _ready():
	gpu.set_out_of_core(true)
	gpu.set_features(2048 | 7)
	gpu.set_budget(120000)
	good = gpu.set_ray_stream_budget(262144, 4096, 3)
	var mirror := QuadMesh.new()
	mirror.size = Vector2(6, 4)
	gpu.add_mesh(mirror, Transform3D.IDENTITY, Color.WHITE, Color.BLACK, 0.0)
	var mesh := SphereMesh.new()
	mesh.radius = 0.47
	mesh.height = 0.94
	mesh.radial_segments = 96
	mesh.rings = 48
	for i in 96:
		var pos := Vector3(float(i % 12) - 5.5, float(i / 12) - 3.5, 5)
		var id := gpu.add_mesh(mesh, Transform3D(Basis.IDENTITY, pos), Color.RED, Color(4, 0, 0), 0.7)
		if id != i + 1:
			finish(false)
			return
		gpu.set_ray_only(id, true)
	RenderingServer.call_on_render_thread(start)

func start():
	running = gpu.initialize(SIZE)
	if not running:
		finish.call_deferred(false)

func _process(_delta):
	frame += 1
	if frame <= 370:
		RenderingServer.call_on_render_thread(step.bind(frame))

func step(i: int):
	if not running:
		return
	if i == 121:
		for id in range(1, 97):
			if id != 96:
				gpu.set_instance_enabled(id, false)
	var out := gpu.render(Transform3D(Basis.IDENTITY, Vector3(0, 0, 2)), 60, 0.4, Vector3.ZERO, Color.BLACK, 1)
	if i not in [40, 120, 200, 280, 360]:
		return
	var c := gpu.counters()
	print("Ray scale frame=", i, " slots=", c[125], " resident=", c[137], " faces=", c[138], " buffers=", c.slice(145, 150))
	good = good and c[125] == 96 and c[138] <= c[145] and c[145] <= c[136]
	if i == 120:
		peak = c[145]
		good = good and c[137] == 96
	if i == 360:
		var bytes := RenderingServer.get_rendering_device().texture_get_data(out, 0)
		var image := Image.create_from_data(SIZE.x, SIZE.y, false, Image.FORMAT_RGBA8, bytes)
		var pixel := image.get_pixel(436, 19)
		print("Surviving reflection=", pixel)
		good = good and pixel.r > pixel.g + 0.15 and c[137] == 1 and c[145] < peak / 4 and c[148] == 0
		running = false
		gpu.release()
		finish.call_deferred(good)

func finish(ok: bool):
	print("RAY SCALE PASS" if ok else "RAY SCALE FAIL")
	get_tree().quit(0 if ok else 1)
