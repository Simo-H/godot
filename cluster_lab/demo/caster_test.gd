extends Node

# Only the floor is rasterized. The sphere can darken it solely via the ray scene.
var gpu := ClusterRendererRD.new()
var active := false
var passed := true
var frame := 0
var shadow := 0.0

func _ready():
	gpu.set_out_of_core(true)
	gpu.set_features(79)
	var sphere := SphereMesh.new()
	sphere.radial_segments=96
	sphere.rings=48
	var count: int = sphere.surface_get_arrays(0)[Mesh.ARRAY_VERTEX].size()
	var ids := PackedInt32Array()
	var weights := PackedFloat32Array()
	ids.resize(4*count)
	weights.resize(4*count)
	for i in count:
		weights[4*i]=1.0
	var center := Transform3D(Basis.IDENTITY,Vector3(0,2,0))
	passed=gpu.add_mesh(sphere,center,Color.RED,Color.BLACK,1)==0 and gpu.set_skin(0,ids,weights,1)
	gpu.set_ray_only(0,true)
	gpu.set_features(15)
	var ground := BoxMesh.new()
	ground.size=Vector3(18,0.1,18)
	passed=passed and gpu.add_mesh(ground,Transform3D.IDENTITY,Color.WHITE,Color.BLACK,1)==1
	RenderingServer.call_on_render_thread(start)

func start():
	active=gpu.initialize(Vector2i(320,180))
	if not active:
		finish.call_deferred(false)
		return
	gpu.set_lights([{"type":1,"direction":Vector3.DOWN,"power":Color(2,2,2)}])

func _process(_delta):
	frame+=1
	if frame<=15:
		RenderingServer.call_on_render_thread(draw.bind(frame))

func draw(i: int):
	if not active:
		return
	var x := 3.0 if i>5 and i<=10 else 0.0
	passed=gpu.set_pose(0,[Transform3D(Basis.IDENTITY,Vector3(x,0,0))]) and passed
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,6,4)).looking_at(Vector3.ZERO)
	var out := gpu.render(camera,60,0.4,Vector3.ZERO,Color.BLACK,2)
	if i not in [5,6,11,15]:
		return
	var c := gpu.counters()
	var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var color := Image.create_from_data(320,180,false,Image.FORMAT_RGBA8,pixels).get_pixel(160,90)
	print("frame=",i," green=",color.g," animated=",c[58]," cached=",c[51]," refreshed=",c[52])
	passed=passed and c[58]==9408 and c[51]>0 and c[52]>0
	if i==5:
		shadow=color.g
	elif i==6:
		passed=passed and color.g>shadow+0.3
	else:
		passed=passed and absf(color.g-shadow)<0.01
	if i==15:
		finish.call_deferred(passed)

func finish(success: bool):
	print("CASTER PASS" if success else "CASTER FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
