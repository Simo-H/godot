extends TextureRect

const SIZE := Vector2i(960,540)
var renderer := ClusterRendererRD.new()
var display := Texture2DRD.new()
var frame := 0
var testing := OS.get_cmdline_user_args().has("--test")
var benchmark := OS.get_cmdline_user_args().has("--benchmark") and not testing
var samples := PackedFloat64Array()
var time := 0.0
var mode := 1
var emitter := -1
var orb := -1
var previous_hits := 0
var cache_entries := 0
var near_vertices := 0
var reference := PackedByteArray()
var passed := true
var initialized := false

func block(p: Vector3, dimensions: Vector3, color: Color, emission := Color.BLACK, rough := 0.9) -> int:
	var mesh := BoxMesh.new()
	mesh.size = dimensions
	mesh.subdivide_width = mini(24,int(dimensions.x*3))
	mesh.subdivide_height = mini(24,int(dimensions.y*3))
	mesh.subdivide_depth = mini(24,int(dimensions.z*3))
	return renderer.add_mesh(mesh, Transform3D(Basis.IDENTITY,p),color,emission,rough)

func _ready():
	size = SIZE
	texture = display
	expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	DisplayServer.window_set_title("ClusterRendererRD   |   1 full lighting   2 direct   3 cached diffuse   Esc exit")
	block(Vector3(0,-1.1,0),Vector3(12,0.2,12),Color(0.58,0.59,0.63),Color.BLACK,0.18)
	block(Vector3(0,1.5,-3),Vector3(8,5,0.2),Color(0.68,0.67,0.65))
	block(Vector3(-3,1,0),Vector3(0.2,4,6),Color(0.85,0.07,0.025))
	block(Vector3(3,1,0),Vector3(0.2,4,6),Color(0.025,0.15,0.76))
	emitter = block(Vector3(-1.6,0.6,-2.75),Vector3(0.42,3,0.1),Color.WHITE,Color(7,1.7,0.25))
	var sphere := SphereMesh.new()
	sphere.radius = 1
	sphere.height = 2
	sphere.radial_segments = 192
	sphere.rings = 96
	orb = renderer.add_mesh(sphere,Transform3D.IDENTITY,Color(0.73,0.8,0.85),Color.BLACK,0.08)
	RenderingServer.call_on_render_thread(start)

func start():
	var rd := RenderingServer.get_rendering_device()
	if not rd or not rd.has_feature(RenderingDevice.SUPPORTS_RAY_QUERY):
		fail.call_deferred("Vulkan hardware ray queries unavailable")
		return
	print("Ray queries enabled on ", rd.get_device_name())
	initialized = renderer.initialize(SIZE)
	if not initialized:
		fail.call_deferred("ClusterRendererRD initialization failed")
		return
	print("Renderer initialized")

func fail(reason: String):
	printerr(reason)
	get_tree().quit(1)

func _process(delta):
	frame += 1
	time += delta
	var z := 4.4 + 1.7*sin(0.6*time)
	var light := Vector3(1.55*cos(time),2.6,1.9)
	var pose := Transform3D.IDENTITY
	var draw_mode := mode
	if testing:
		z = 4.4
		light = Vector3(1.2,2.6,1.9)
		if frame == 14:
			z = 85.0
		if frame == 15:
			pose.basis = Basis(Vector3.UP,PI)
			z = 9
		if frame == 16:
			draw_mode = 2
		if frame >= 18 and frame <= 32:
			draw_mode = 3
		if frame > 44:
			return
	pose.origin.z = z
	RenderingServer.call_on_render_thread(draw_frame.bind(frame,pose,light,draw_mode,time))

func capture(rid: RID, filename: String) -> PackedByteArray:
	var bytes := RenderingServer.get_rendering_device().texture_get_data(rid,0)
	var image := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,bytes)
	if image.save_png("res://"+filename+".png") != OK:
		passed = false
	return bytes

func draw_frame(index: int, pose: Transform3D, light: Vector3, draw_mode: int, t: float):
	if not initialized:
		return
	if not testing:
		renderer.set_offset(orb,Vector3(0.58*sin(t*0.85),0,0))
	elif index == 35:
		renderer.set_offset(orb,Vector3(1.35,0,0))
	elif index == 41:
		renderer.set_offset(orb,Vector3.ZERO)
	if (testing and index == 20) or (not testing and index % 120 == 0):
		var glow := Color(0.12,2.5,9) if testing or sin(t)>0.0 else Color(7,1.7,0.25)
		renderer.set_material(emitter,Color.WHITE,glow,0.9)
	var rd := RenderingServer.get_rendering_device()
	if benchmark:
		rd.capture_timestamp("cluster_start")
	var output := renderer.render(pose,55,0.18,light,Color(7.5,7,6.4),draw_mode)
	if benchmark:
		rd.capture_timestamp("cluster_end")
		if index > 60:
			var begin := -1
			for j in rd.get_captured_timestamps_count():
				match rd.get_captured_timestamp_name(j):
					"cluster_start": begin = rd.get_captured_timestamp_gpu_time(j)
					"cluster_end":
						var end := rd.get_captured_timestamp_gpu_time(j)
						if begin >= 0 and end > begin:
							samples.append((end-begin)/1000000.0)
		if index == 300:
			samples.sort()
			if samples.size() < 200:
				fail.call_deferred("Insufficient GPU timestamps")
			else:
				print("960x540 GPU samples=%d median=%.3f ms p95=%.3f ms" % [samples.size(),samples[samples.size() >> 1],samples[int(samples.size()*0.95)]])
				finish.call_deferred(true)
	if index == 1:
		display.texture_rd_rid = output
	if not testing:
		return
	if index in [1,12,14,15,16,19,32,34,40,44]:
		var stats := renderer.counters()
		print("occluded=",stats[8]," micro=",stats[9]," pixels=",stats[10]," requested=",stats[11]," resident=",stats[20]," uploads=",stats[21]," evictions=",stats[22])
		print("frame=",index," vertices=",stats[0]," clusters=",stats[4]," updates=",stats[5]," diffuse hits=",stats[6]," specular hits=",stats[7])
		if index == 1:
			cache_entries = stats[5]
		else:
			passed = passed and absi(4 * stats[5] - cache_entries) <= 3
		passed = passed and stats[5] > 0
		match index:
			12:
				near_vertices = stats[0]
				passed = passed and stats[6]>0 and stats[7]>0
				capture(output,"rt-full")
			14:
				passed = passed and stats[0]>0 and stats[0]<near_vertices
			15:
				passed = passed and stats[0]==0
			16:
				passed = passed and stats[6]==0 and stats[7]==0
				capture(output,"rt-direct")
			19:
				reference = capture(output,"cache-warm")
			32:
				var after := capture(output,"cache-cool")
				var red_drop := 0
				var blue_gain := 0
				for i in range(0,after.size(),16):
					red_drop += reference[i]-after[i]
					blue_gain += after[i+2]-reference[i+2]
				print("Indirect-only red drop=",red_drop," blue gain=",blue_gain)
				passed = passed and red_drop>100000 and blue_gain>100000
			34:
				previous_hits = stats[7]
			40:
				capture(output,"rt-moved")
				passed = passed and stats[7] != previous_hits and stats[7] > 0
			44:
				passed = passed and stats[7] == previous_hits and stats[0] == near_vertices
				finish.call_deferred(passed)

func finish(success: bool):
	print("RT PASS" if success else "RT FAIL")
	get_tree().quit(0 if success else 2)

func _input(event):
	if event is InputEventKey and event.pressed:
		match event.keycode:
			KEY_ESCAPE: get_tree().quit()
			KEY_1: mode=1
			KEY_2: mode=2
			KEY_3: mode=3

func _exit_tree():
	display.texture_rd_rid = RID()
	RenderingServer.call_on_render_thread(renderer.release)
