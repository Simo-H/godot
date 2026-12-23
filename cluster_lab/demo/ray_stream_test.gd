extends Node

var gpu := ClusterRendererRD.new()
var frame := 0
var ready_gpu := false
var good := true
var first := 0
var sphere_id := -1
var deep := "--deep" in OS.get_cmdline_user_args()
var limited := "--limited" in OS.get_cmdline_user_args()
var wide := "--wide" in OS.get_cmdline_user_args()

func _ready():
	gpu.set_out_of_core(true)
	good = not gpu.set_ray_stream_budget(1024, 4096, 3) and not gpu.set_ray_stream_budget(4096, 4096, 17)
	if deep:
		good = good and gpu.set_ray_stream_budget(262144, 16384, 12)
	if limited:
		good = good and gpu.set_ray_stream_budget(65536, 2200, 12)
	gpu.set_features(2048 | 7)
	var mirror := QuadMesh.new()
	mirror.size=Vector2(6,4)
	gpu.add_mesh(mirror,Transform3D.IDENTITY,Color.WHITE,Color.BLACK,0.05)
	var sphere := SphereMesh.new()
	sphere.radius=1.2
	sphere.height=2.4
	sphere.radial_segments=96
	sphere.rings=48
	if wide:
		# Force a second ranking stage and keep the only hot ID in the last group.
		for i in 256:
			gpu.add_mesh(mirror, Transform3D(Basis.IDENTITY, Vector3(20000, i, 0)), Color.WHITE, Color.BLACK, 0.5)
		for i in 20:
			var cold := gpu.add_mesh(sphere, Transform3D(Basis.IDENTITY, Vector3(30000, i, 0)), Color.RED, Color.BLACK, 0.7)
			gpu.set_ray_only(cold, true)
	# A ray-only sphere behind the camera cannot get a primary raster request.
	sphere_id=gpu.add_mesh(sphere,Transform3D(Basis.IDENTITY,Vector3(0,0,5)),Color.RED,Color(4,0,0),0.7)
	gpu.set_ray_only(sphere_id,true)
	gpu.set_budget(1024)
	RenderingServer.call_on_render_thread(start)

func start():
	ready_gpu=gpu.initialize(Vector2i(320,180))
	if not ready_gpu:
		finish.call_deferred(false)

func _process(_delta):
	frame+=1
	if frame<=300:
		RenderingServer.call_on_render_thread(step.bind(frame))

func step(i: int):
	if not ready_gpu:
		return
	if i==1 or i==72:
		gpu.set_features(2048 | 7)
	if i==42:
		gpu.set_features(2048 | 1024 | 7)
	if i==110:
		gpu.set_offset(sphere_id,Vector3(10000,0,0))
	if i==260:
		gpu.set_offset(sphere_id,Vector3.ZERO)
	if i==296:
		gpu.set_features(7)
	var output := gpu.render(Transform3D(Basis.IDENTITY,Vector3(0,0,2)),60,0.4,Vector3(0,1,3),Color(2,2,2),1)
	if i not in [1,40,70,108,258,294,300]:
		return
	var c := gpu.counters()
	var data := RenderingServer.get_rendering_device().texture_get_data(output,0)
	var pixel := Image.create_from_data(320,180,false,Image.FORMAT_RGBA8,data).get_pixel(160,90)
	print("RAY STREAM frame=",i," schedule=",c.slice(122,127)," hits=",c[7]," reads=",c[24]," color=",pixel)
	good = good and c[136] == c[125] * c[126] and c[138] == c[137] * c[126]
	good = good and c[137] == (1 if i in [40,108,294] else 0)
	if deep:
		good = good and c[126] > 4096 and (not wide or c[136] > 65536)
	if limited:
		good = good and c[126] > 0 and c[126] <= 2200
	if i==258:
		good=good and c[124]==2 and c[7]==0
		return
	good=good and c[125]==(21 if wide else 1) and c[7]>0 and pixel.r>pixel.g+0.15
	if i==1:
		first=c[24]
	if i==40:
		good=good and c[122]>0 and c[123]==1 and c[124]==0 and c[24]>first
	if i==70:
		good=good and c[124]==1 and c[118]==1
	if i==108:
		good=good and c[123]==2 and c[118]==0
	if i==294:
		good=good and c[123]==3
	if i==300:
		finish.call_deferred(good and c[124]==3)

func finish(ok: bool):
	print("RAY STREAM PASS" if ok else "RAY STREAM FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	if ready_gpu:
		var renderer := gpu
		RenderingServer.call_on_render_thread(func(): renderer.release())
