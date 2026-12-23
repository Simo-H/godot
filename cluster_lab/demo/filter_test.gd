extends Node
const SIZE := Vector2i(320,180)
var gpu := ClusterRendererRD.new()
var frame := 0
var started := false
var staged := OS.get_cmdline_user_args().has("--staged")
var polls := 0
var good := true
var front := 0

func _ready():
	var wall := BoxMesh.new()
	wall.size=Vector3(7,4,0.1)
	gpu.add_mesh(wall,Transform3D.IDENTITY,Color.WHITE,Color.BLACK,1)
	var panel := QuadMesh.new()
	panel.size=Vector2(1.6,1.6)
	front=gpu.add_mesh(panel,Transform3D(Basis.IDENTITY,Vector3(0,0,1)),Color.WHITE,Color.BLACK,1)
	var image := Image.create_empty(1024,1024,false,Image.FORMAT_RGBA8)
	for y in 128:
		for x in 128:
			image.fill_rect(Rect2i(x*8,y*8,8,8),Color.WHITE if ((x+y)&1)==0 else Color.BLACK)
	good=gpu.set_virtual_texture(front,image,64)
	# A graph added after the prediction must still drive emission and albedo.
	good=gpu.prepare_rigid_lighting(false,false) and good
	var nodes := [{"op":"constant","value":Color(0.25,0.25,0.25)},{"op":"sqrt","a":3}]
	for i in 12:
		nodes.append({"op":"saturate","a":4+i})
	nodes.append({"op":"constant","value":Color(0,1,0)})
	nodes.append({"op":"multiply","a":16,"b":17})
	nodes.append({"op":"emission","a":18})
	nodes.append({"op":"texture","a":1})
	nodes.append({"op":"albedo","a":20})
	good=gpu.set_graph(front,nodes) and good
	if staged:
		good=gpu.prepare_static_shaders() and good
	else:
		RenderingServer.call_on_render_thread(start)

func start():
	started=gpu.initialize(SIZE)
	if not started:
		finish.call_deferred(false)

# A late graph invalidates all predicted lighting variants. Exercise the
# poll path without advancing the reference frames while the driver works.
func staged_step():
	if not started:
		polls+=1
		var state := gpu.initialize_step(SIZE)
		if state<0:
			finish.call_deferred(false)
			return
		if state==0:
			return
		started=true
		print("FILTER staged polls=",polls)
		good=good and polls>=8
	frame+=1
	if frame<=42:
		check(frame)

func _process(_delta):
	if staged:
		RenderingServer.call_on_render_thread(staged_step)
		return
	frame+=1
	if frame<=42:
		RenderingServer.call_on_render_thread(check.bind(frame))

func check(i: int):
	if not started:
		return
	if i==16:
		gpu.set_offset(front,Vector3(0.15,0,0))
	if i==19:
		gpu.set_offset(front,Vector3(12,0,0))
	if i==24:
		gpu.set_offset(front,Vector3.ZERO)
	var eye := Vector3(0.07 if i>=14 else 0.0,0,10 if i>=24 else 4)
	var mode := 2 if i==37 else 1
	# Vary focal length, rotation and translation after the history reset.
	var basis := Basis(Vector3.UP,0.08) if i==39 else Basis.IDENTITY
	if i==39:
		eye.z=9
	var out := gpu.render(Transform3D(basis,eye),52 if i==39 else 60,0.4,Vector3(0,1,3),Color(2,2,2),mode)
	if i not in [1,12,14,16,19,24,36,37,38,39,40,42]:
		return
	var c := gpu.counters()
	var data := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var img := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,data)
	var color := img.get_pixel(160,90)
	print("frame=",i," mip uploads=",c[32]," highest=",c[33]," accepted=",c[34]," rejected=",c[35]," graph=",c[31]," pixel=",color)
	good=good and c[31]==19
	# Twelve box triangles plus two panel triangles, three uint indices each.
	good=good and c.size()>=122 and c[120]==14*12 and c[121]==SIZE.x*SIZE.y*8
	if i in [12,14,16,37]:
		var motion := RenderingServer.get_rendering_device().texture_get_data(gpu.get_motion(),0)
		var vx := motion.decode_float((90*SIZE.x+160)*16)
		var expected := 0.0
		if i==14:
			expected=0.07*90.0/(tan(deg_to_rad(30.0))*3.0*320.0)
		if i==16:
			expected=-0.15*90.0/(tan(deg_to_rad(30.0))*3.0*320.0)
		print("motion x=",vx," expected=",expected)
		good=good and absf(vx-expected)<0.001
	if i in [1,37,38]:
		good=good and c[34]==0
	if i in [12,14,39,40,42]:
		good=good and c[34]>1000
	if i==19:
		good=good and c[35]>3000 and color.g-color.r<0.12
	if i==36:
		good=good and c[33]>=5 and c[32]>0 and color.g-color.r>0.25
	if i==42:
		finish.call_deferred(good)

func finish(ok: bool):
	print("FILTER PASS" if ok else "FILTER FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	if started:
		RenderingServer.call_on_render_thread(gpu.release)
