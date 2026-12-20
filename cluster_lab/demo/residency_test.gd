extends Node

const SIZE := Vector2i(640,360)
var gpu := ClusterRendererRD.new()
var frame := 0
var running := false
var ok := true
var reads := 0
var start_count := 0
var cold := 0.0
var cached_set := 0
var first_hits := 0

func cook(path: String) -> bool:
	gpu.set_out_of_core(true)
	var mesh := SphereMesh.new()
	mesh.radial_segments = 96
	mesh.rings = 48
	for i in 2:
		gpu.set_features(71 if i==0 else 7)
		if gpu.add_mesh(mesh,Transform3D.IDENTITY,Color.WHITE,Color.BLACK,1)!=i:
			return false
	var n: int = mesh.surface_get_arrays(0)[Mesh.ARRAY_VERTEX].size()
	var ids := PackedInt32Array()
	var weights := PackedFloat32Array()
	ids.resize(8*n)
	weights.resize(8*n)
	for j in n:
		ids[j*8+7]=1
		weights[j*8]=0.25
		weights[j*8+7]=0.75
	return gpu.set_skin(0,ids,weights,2) and gpu.save_archive(path)

func _ready():
	var args := OS.get_cmdline_user_args()
	var path := args[-1]
	if args.has("--cook"):
		var saved := cook(path)
		print("COOK PASS" if saved else "COOK FAIL")
		get_tree().quit(0 if saved else 1)
		return
	if not gpu.load_archive(path):
		finish(false)
		return
	gpu.set_budget(30000)
	for i in 2:
		gpu.set_surface(i,0,0,0,1)
		var img := Image.create_empty(128,128,false,Image.FORMAT_RGBA8)
		for y in 128:
			for x in 128:
				if ((x/8+y/8)%2)==0:
					img.set_pixel(x,y,Color.RED if i==0 else Color.BLUE)
		ok = gpu.set_virtual_texture(i,img,4) and ok
	ok = not gpu.set_graph(0,[{"op":"multiply","a":9}]) and ok
	ok = gpu.set_graph(0,[{"op":"constant","value":Color(0,0.25,0)},
		{"op":"constant","value":Color(2,2,2)},{"op":"multiply","a":3,"b":4},
		{"op":"emission","a":5}]) and ok
	RenderingServer.call_on_render_thread(start)

func start():
	running=gpu.initialize(SIZE)
	if not running:
		finish.call_deferred(false)

func _process(_delta):
	frame+=1
	if frame<=130:
		RenderingServer.call_on_render_thread(draw_frame.bind(frame))

func draw_frame(i: int):
	if not running:
		return
	var second := i>26 and i<=52
	var x := 0.75 if i<=26 else -0.75
	var pose := Transform3D(Basis.IDENTITY,Vector3(x/0.75,0,0))
	ok = gpu.set_pose(0,[Transform3D.IDENTITY,pose]) and ok
	gpu.set_offset(0,Vector3(12 if second or (i>78 and i<=104) else 0,0,0))
	gpu.set_offset(1,Vector3(0 if second else 12,0,0))
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,0,3))
	var out := gpu.render(camera,60,0.02,Vector3(0,0,3),Color(12,12,12),2)
	if i not in [1,26,52,78,104,130]:
		return
	var c := gpu.counters()
	var data := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var image := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,data)
	var center := 320 if second else (398 if i<=26 else 242)
	var sample := image.get_pixel(center,180)
	var low := 1.0
	var high := 0.0
	for j in range(center-30,center+31):
		var col := image.get_pixel(j,171)
		var channel := col.b if second else col.r
		low=minf(low,channel)
		high=maxf(high,channel)
	print("frame=",i," reads=",c[24]," triangles=",c[0]/3," evictions=",c[22]," tile uploads=",c[28]," replaced=",c[29]," bones=",c[30]," nodes=",c[31]," center=",sample," contrast=",high-low)
	print("Animated ray triangles=",c[58]," cache hits=",c[80]," cached triangles=",c[81])
	ok = ok and c[81]<=c[23]
	ok = ok and c[58]==9408 and c[30]==2 and c[31]==4 and c[20]<=c[23]
	if i==1:
		cold=high-low
		start_count=c[0]
		return
	image.save_png("res://residency-%d.png"%i)
	if i==104:
		# Both working sets are offscreen. Together they exceed the cold budget.
		ok = ok and c[81]>cached_set and c[81]<2*cached_set and c[24]==reads
		return
	if i==78 or i==130:
		ok = ok and c[24]==reads and c[80]>first_hits
		first_hits=c[80]
	else:
		ok = ok and c[24]>reads
	ok = ok and c[0]>start_count and c[28]>0 and high-low>cold+0.25
	reads=c[24]
	if second:
		ok = ok and sample.g<0.2 and c[29]>0
	else:
		ok = ok and sample.g>0.55 and image.get_pixel(320,180).g<0.2
	if i==78:
		cached_set=c[81]
	if i==130:
		finish.call_deferred(ok and c[22]>0 and c[29]>=8)

func finish(success: bool):
	print("RESIDENCY PASS" if success else "RESIDENCY FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	if running:
		RenderingServer.call_on_render_thread(gpu.release)
