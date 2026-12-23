extends Node

# Exercise a physical raster working set above the previous one-million limit.
# The root-only ray representation is independent of this budget.
var gpu := ClusterRendererRD.new()
var frame := 0
var running := false
const BUDGET := 1200000

func _ready():
	gpu.set_out_of_core(true)
	gpu.set_budget(BUDGET)
	gpu.set_features(512 | 2)
	var mesh := SphereMesh.new()
	mesh.radial_segments = 96
	mesh.rings = 48
	for i in 96:
		var center := Vector3(float(i % 12) - 5.5, float(i / 12) - 3.5, 0)
		if gpu.add_mesh(mesh, Transform3D(Basis.IDENTITY, center), Color.WHITE, Color.RED, 1.0) != i:
			finish(false)
			return
	RenderingServer.call_on_render_thread(start)

func start():
	running = gpu.initialize(Vector2i(640, 360))
	if not running:
		finish.call_deferred(false)

func _process(_delta):
	frame += 1
	if frame <= 390:
		RenderingServer.call_on_render_thread(draw.bind(frame))

func draw(i: int):
	if not running:
		return
	var camera := Transform3D(Basis.IDENTITY, Vector3(0, 0, 9))
	var output := gpu.render(camera, 60, 0.001, Vector3.ZERO, Color.BLACK, 2)
	if i % 30 != 0:
		return
	var c := gpu.counters()
	print("Raster frame=", i, " resident=", c[20], " capacity=", c[23], " pages=", c[21], " batches=", c[142])
	if c[20] > 1000000 or i == 390:
		var bytes := RenderingServer.get_rendering_device().texture_get_data(output, 0)
		running = false
		var ok := c[20] > 1000000 and c[20] <= c[23] and c[23] <= BUDGET and c[142] < c[21]
		ok = ok and bytes.size() == 640 * 360 * 4 and bytes[(197 * 640 + 337) * 4] > 150
		finish.call_deferred(ok)

func finish(ok: bool):
	print("LARGE POOL PASS" if ok else "LARGE POOL FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
