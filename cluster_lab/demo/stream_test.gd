extends Node

var gpu := ClusterRendererRD.new()
var frame := 0
var initialized := false
var wall := -1
var disk := OS.get_cmdline_user_args().has("--disk")
var first_reads := 0
var initial := 0
var first_reveal := 0
var high := 0
var reference := PackedByteArray()
var good := true
const SIZE := Vector2i(640,360)

func _ready():
	gpu.set_out_of_core(disk)
	var box := BoxMesh.new()
	box.size = Vector3(5,5,0.1)
	wall = gpu.add_mesh(box,Transform3D(Basis.IDENTITY,Vector3(0,0,1.75)),Color.WHITE,Color.BLACK,0.9)
	var model := SphereMesh.new()
	model.radial_segments = 160
	model.rings = 80
	gpu.add_mesh(model,Transform3D.IDENTITY,Color.WHITE,Color.BLACK,0.9)
	gpu.set_budget(24000)
	RenderingServer.call_on_render_thread(start)

func start():
	initialized = gpu.initialize(SIZE)
	if not initialized:
		done.call_deferred(false)

func _process(_delta):
	frame += 1
	if frame <= 52:
		RenderingServer.call_on_render_thread(check_frame.bind(frame))

func check_frame(i: int):
	if not initialized:
		return
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,0,4))
	if i==6 or i==36:
		gpu.set_offset(wall,Vector3(8,0,0))
	if i==22:
		gpu.set_offset(wall,Vector3.ZERO)
	# Move on the hardware-only frame so stale micro hits from frame 47
	# would land on uncovered pixels and corrupt the reference.
	if i>=48:
		camera.origin = Vector3(0.3,0.1,3.7)
	gpu.set_features(0 if i in [2,17,48] else 3)
	var rid := gpu.render(camera,55,0.05,Vector3(0,2,3),Color(7,7,7),2)
	if i not in [2,3,6,16,17,18,22,35,36,46,48,49,52]:
		return
	var c := gpu.counters()
	print("frame=",i," selected triangles=",c[0]/3," rejected=",c[8]," micro pixels=",c[10]," resident=",c[20]," evictions=",c[22]," capacity=",c[23])
	good = good and c[20]<=c[23] and c[0]>0
	if disk:
		print("Disk reads=",c[24]," RT triangles=",c[25]," input=",c[26]," archive bytes=",c[27])
		good = good and c[27]>0 and c[25]<c[26]
		if i==16:
			first_reads=c[24]
		if i==52:
			print("Reused pages=",c[80])
			good = good and c[24]==first_reads and first_reads>0 and c[80]>0
	if i==2:
		initial = c[0]
	if i==3:
		good = good and c[8]>0 and c[0]<initial
	if i==6:
		first_reveal = c[0]
		good = good and c[8]==0
	if i==16:
		print("Packed micro visibility=", c[135], " page uploads=", c[21], " batches=", c[142])
		good = good and c[142]>0 and c[142]<c[21]
		if OS.get_environment("GODOT_CLUSTER_LEGACY_MICRO") == "1":
			good = good and c[135] == 0
		high = c[0]
		good = good and high>=first_reveal and high>initial and c[10]>0
	if i==35:
		good = good and c[22]>0 and c[8]>0
	if i==36:
		good = good and c[0]<high and c[11]>0 and c[8]==0
	if i==46:
		good = good and c[0]==high
	if i in [2,17,48]:
		good = good and c[10]==0
		reference = RenderingServer.get_rendering_device().texture_get_data(rid,0)
	if i in [3,18,49]:
		var result := RenderingServer.get_rendering_device().texture_get_data(rid,0)
		if OS.get_cmdline_user_args().has("--hash-visibility"):
			var digest := HashingContext.new()
			digest.start(HashingContext.HASH_SHA256)
			digest.update(result)
			digest.update(RenderingServer.get_rendering_device().texture_get_data(gpu.get_depth(), 0))
			print("Visibility color and depth ", i, " ", digest.finish().hex_encode())
		var different := 0
		for j in range(0,result.size(),4):
			if absi(result[j]-reference[j])>5 or absi(result[j+1]-reference[j+1])>5 or absi(result[j+2]-reference[j+2])>5:
				different += 1
		print("Pixels differing by >5/255 from hardware reference=",different)
		good = good and different <= (0 if i==3 else 25)
	if i==52:
		done.call_deferred(good)

func done(ok: bool):
	print("STREAM PASS" if ok else "STREAM FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
