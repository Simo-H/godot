extends Node

# The center stays at the same depth and retains its object ID. Motion alone
# cannot disqualify the old mirror direction when this panel turns.
const SIZE := Vector2i(160, 96)
var gpu := ClusterRendererRD.new()
var panel := -1
var frame := 0
var started := false
var good := true

func _ready():
	var mesh := QuadMesh.new()
	mesh.size = Vector2(4, 4)
	panel = gpu.add_mesh(mesh, Transform3D.IDENTITY, Color.WHITE, Color.BLACK, 0.08)
	gpu.set_features(7)
	RenderingServer.call_on_render_thread(start)

func start():
	started = gpu.initialize(SIZE)
	if not started:
		finish.call_deferred(false)

func _process(_delta):
	frame += 1
	if frame <= 12:
		RenderingServer.call_on_render_thread(check.bind(frame))

func check(i: int):
	if not started:
		return
	if i == 8:
		gpu.set_instance_transform(panel, Transform3D(Basis(Vector3.UP, 0.65), Vector3.ZERO))
	gpu.render(Transform3D(Basis.IDENTITY, Vector3(0,0,3)), 60, 0.4, Vector3(0,1,3), Color.WHITE, 1)
	if i not in [7,8,9,12]:
		return
	var data := RenderingServer.get_rendering_device().texture_get_data(gpu.get_motion(), 0)
	var link := data.decode_float((48 * SIZE.x + 80) * 16 + 8)
	var stats := gpu.counters()
	print("NORMAL HISTORY frame=", i, " link=", link, " accepted=", stats[34], " rejected=", stats[35])
	good = good and ((link == 0.0 and stats[35] > 100) if i == 8 else link > 0.0)
	if i == 12:
		finish.call_deferred(good)

func finish(ok: bool):
	print("NORMAL HISTORY PASS" if ok else "NORMAL HISTORY FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	if started:
		var renderer := gpu
		RenderingServer.call_on_render_thread(func(): renderer.release())
