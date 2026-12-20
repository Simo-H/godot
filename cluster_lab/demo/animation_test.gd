extends TextureRect

const SIZE := Vector2i(960,540)
var streamed := OS.get_cmdline_user_args().has("--streamed")
var gpu := ClusterRendererRD.new()
var display := Texture2DRD.new()
var frame := 0
var clock := 0.0
var body := -1
var original: PackedVector3Array
var normals: PackedVector3Array
var testing := OS.get_cmdline_user_args().has("--test")
var running := false
var ok := true
var reference := PackedByteArray()
var base_hits := 0

func _ready():
	# Populate streamed geometry and texture pages before comparing identical poses.
	if streamed and testing:
		frame = -24
	size = SIZE
	texture = display
	expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	var shape := TorusMesh.new()
	shape.inner_radius = 0.55
	shape.outer_radius = 1.26
	shape.rings = 96
	shape.ring_segments = 40
	var arrays := shape.surface_get_arrays(0)
	original = arrays[Mesh.ARRAY_VERTEX]
	normals = arrays[Mesh.ARRAY_NORMAL]
	gpu.set_out_of_core(streamed)
	body = gpu.add_mesh(shape,Transform3D.IDENTITY,Color(0.89,0.37,0.085),Color.BLACK,0.36)
	gpu.set_surface(body,0.72,0.68,0.7,0.7)
	var orm := Image.create_empty(128,128,false,Image.FORMAT_RGBA8)
	var bump := Image.create_empty(128,128,false,Image.FORMAT_RGBA8)
	for y in 128:
		for x in 128:
			var stripe := cos((x*4+y)*TAU/16)
			orm.set_pixel(x,y,Color(0.9,0.72+0.23*stripe,0.9))
			bump.set_pixel(x,y,Color(0.5+0.055*stripe,0.5,1.0))
	if streamed:
		if not gpu.set_virtual_map(body,0,orm,192) or not gpu.set_virtual_map(body,1,bump,192):
			finish(false)
			return
	else:
		gpu.set_map(body,0,orm)
		gpu.set_map(body,1,bump)
	if streamed:
		if not prepare_streamed():
			finish(false)
			return
	var ground := BoxMesh.new()
	ground.size=Vector3(18,0.2,16)
	ground.subdivide_width=24
	ground.subdivide_depth=24
	gpu.add_mesh(ground,Transform3D(Basis.IDENTITY,Vector3(0,-1.46,0)),Color(0.12,0.16,0.22),Color.BLACK,0.38)
	var wall := BoxMesh.new()
	wall.size=Vector3(14,8,0.2)
	var wall_id := gpu.add_mesh(wall,Transform3D(Basis.IDENTITY,Vector3(0,2,-3)),Color(0.08,0.11,0.18),Color.BLACK,0.85)
	# Keep CPU deformation and GPU skinning in the same buffer. The
	# material boundary is not necessarily aligned to a compute workgroup.
	if OS.get_cmdline_user_args().has("--mixed-deformation"):
		var count: int=wall.surface_get_arrays(0)[Mesh.ARRAY_VERTEX].size()
		var ids := PackedInt32Array()
		var weights := PackedFloat32Array()
		ids.resize(count*4)
		weights.resize(count*4)
		for i in count:
			weights[i*4]=1.0
		ok=ok and gpu.set_skin(wall_id,ids,weights,1)
	RenderingServer.call_on_render_thread(start)

func prepare_streamed() -> bool:
	var ids := PackedInt32Array()
	var weights := PackedFloat32Array()
	var dp := PackedVector3Array()
	var dn := PackedVector3Array()
	for i in original.size():
		var p := original[i]
		var u := atan2(p.z,p.x)
		for j in 8:
			ids.append(j)
			weights.append(pow(0.5+0.5*cos(u-j*TAU/8),4))
		dp.append(Vector3(0,0.23*sin(3*u),0))
		var gradient := 0.69*cos(3*u)/maxf(0.01,p.x*p.x+p.z*p.z)
		dn.append(Vector3(gradient*p.z,0,-gradient*p.x)*normals[i].y)
	if not gpu.set_skin(body,ids,weights,8) or not gpu.set_morphs(body,[dp],[dn]):
		return false
	var img := Image.create_empty(1024,1024,false,Image.FORMAT_RGBA8)
	img.fill(Color(1,0.9,0.72))
	for y in 32:
		img.fill_rect(Rect2i(0,y*32,1024,3),Color(0.15,0.2,0.32))
		for x in 12:
			img.fill_rect(Rect2i(85*x+(y%2)*36,y*32+3,4,29),Color(0.36,0.32,0.27))
	if not gpu.set_virtual_texture(body,img,192):
		return false
	return gpu.set_graph(body,[{"op":"texture","a":1},{"op":"red","a":3},{"op":"one_minus","a":4},
		{"op":"constant","value":Color(0.02,0.45,0.8)},{"op":"multiply","a":5,"b":6},{"op":"emission","a":7}])

func start():
	running = gpu.initialize(SIZE)
	if not running:
		finish.call_deferred(false)

func _process(delta):
	clock += delta
	frame += 1
	if testing and frame>60:
		return
	var phase := clock if not testing else (0.86 if streamed and frame>=16 and frame<=24 else 0.0)
	var amplitude := 0.28*sin(clock*1.6) if not testing else (0.38 if frame>=16 and frame<=24 else 0.0)
	if streamed:
		RenderingServer.call_on_render_thread(render_frame.bind(frame,phase,PackedVector3Array(),PackedVector3Array()))
		return
	var positions := original.duplicate()
	var shading := normals.duplicate()
	for i in original.size():
		var p := original[i]
		var n := normals[i]
		var u := atan2(p.z,p.x)
		var h := amplitude*3.0*cos(3.0*u+phase)/maxf(0.01,p.x*p.x+p.z*p.z)
		positions[i].y += amplitude*sin(3.0*u+phase)
		shading[i] = Vector3(n.x+h*p.z*n.y,n.y,n.z-h*p.x*n.y).normalized()
	RenderingServer.call_on_render_thread(render_frame.bind(frame,phase,positions,shading))

func render_frame(i: int,t: float,vertices: PackedVector3Array,ns: PackedVector3Array):
	if not running:
		return
	var twist := t*0.65 if not testing else (0.85 if i>=30 and i<=37 else 0.0)
	gpu.set_instance_transform(body,Transform3D(Basis(Vector3.UP,twist+0.32)*Basis(Vector3.RIGHT,1.32),Vector3.ZERO))
	if streamed:
		var pose := []
		for j in 8:
			pose.append(Transform3D(Basis.IDENTITY,Vector3(0,0.28*cos(2*j*TAU/8+2*t),0)))
		gpu.set_morph_weights(body,PackedFloat32Array([sin(t*1.6)]))
		gpu.set_pose(body,pose)
	elif not testing or i in [16,25]:
		gpu.deform(body,vertices,ns)
	var lights := [
		{"type":0,"position":Vector3(-2,1.4,-0.7),"power":Color(1.1,4.5,14),"range":7.0},
		{"type":1,"direction":Vector3(-1,-2,-1),"power":Color(0.19,0.26,0.44)},
		{"type":2,"position":Vector3(2,2,2),"direction":Vector3(-2,-2,-2),"cos_angle":0.92,"range":7.0,"power":Color(19,10,4)}
	]
	if testing and i>=39 and i<=45:
		lights.clear()
	gpu.set_lights(lights)
	if testing and i==47:
		gpu.set_surface(body,0,0,0,0)
	if testing and i==55:
		gpu.set_surface(body,0.72,0.68,0.7,0.7)
	var mode := 2 if testing and i>=38 else 1
	var output := gpu.render(Transform3D(Basis(Vector3.RIGHT,-0.11),Vector3(0,0.52,4.5)),44,0.12,Vector3(-1,2,2.6),Color(9,8,7),mode)
	if i==1:
		display.texture_rd_rid=output
	if streamed and testing:
		if i in [12,16,22,25,28,59]:
			var stats := gpu.counters()
			print("streamed frame=",i," bones=",stats[30]," tiles=",stats[28]," mip=",stats[33]," rays=",stats[7]," history=",stats[34]," ORM=",stats[36]," normals=",stats[37]," reflected history=",stats[39]," rejected hits=",stats[40])
			ok=ok and stats[30]==8 and stats[28]>0 and stats[31]==6 and stats[24]>0
			if i==12:
				base_hits=stats[7]
			if i in [16,25]:
				var velocity := RenderingServer.get_rendering_device().texture_get_data(gpu.get_motion(),0)
				var moving := 0
				for offset in range(0,velocity.size(),16*17):
					if absf(velocity.decode_float(offset))+absf(velocity.decode_float(offset+4))>0.003:
						moving+=1
				print("moving samples=",moving)
				ok=ok and moving>100 and stats[40]>0
			if i==22:
				ok=ok and stats[7]!=base_hits and stats[34]>0 and stats[36]>0 and stats[37]>0 and stats[39]>0
				var pixels := RenderingServer.get_rendering_device().texture_get_data(output,0)
				Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,pixels).save_png("res://streamed-ring.png")
			if i==28:
				ok=ok and stats[7]==base_hits
			if i==59:
				finish.call_deferred(ok)
		return
	if not testing or i not in [12,22,28,36,38,44,52,59]:
		return
	var c := gpu.counters()
	var bytes := RenderingServer.get_rendering_device().texture_get_data(output,0)
	print("frame=",i," visible=",c[0]," reflection hits=",c[7])
	if i==12:
		base_hits=c[7]
		ok=ok and base_hits>0
	if i==22 or i==36:
		ok=ok and c[7]>0 and c[7]!=base_hits
		Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,bytes).save_png("res://pose-%d.png"%i)
	if i==28:
		ok=ok and c[7]==base_hits
	if i==38:
		reference=bytes
	if i>=44:
		var diff := 0
		for k in range(0,bytes.size(),32):
			diff+=absi(bytes[k]-reference[k])+absi(bytes[k+2]-reference[k+2])
		print("Direct light/material pixel delta=",diff)
		ok=ok and (diff<100 if i==59 else diff>10000)
	if i==59:
		finish.call_deferred(ok)

func finish(success: bool):
	print("ANIMATION PASS" if success else "ANIMATION FAIL")
	get_tree().quit(0 if success else 1)

func _input(event):
	if event.is_action_pressed("ui_cancel"):
		get_tree().quit()

func _exit_tree():
	display.texture_rd_rid=RID()
	RenderingServer.call_on_render_thread(gpu.release)
