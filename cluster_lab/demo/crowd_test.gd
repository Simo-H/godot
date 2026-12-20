extends Node

# The original sphere only participates in rays. Every visible sphere is a copy.
var gpu := ClusterRendererRD.new()
var active := false
var passed := true
var frame := 0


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
	var center := Transform3D(Basis.IDENTITY,Vector3.ZERO)
	passed=gpu.add_mesh(sphere,center,Color.RED,Color.RED,1)==0 and gpu.set_skin(0,ids,weights,1)
	var delta := PackedVector3Array()
	delta.resize(count)
	var normals := delta.duplicate()
	delta.fill(Vector3.UP)
	passed=passed and gpu.set_morphs(0,[delta],[normals])
	gpu.set_ray_only(0,true)
	gpu.set_features(7)
	var transforms := []
	for j in 9:
		for k in 15:
			var pose := Transform3D(Basis.IDENTITY,Vector3(k-7,j-4,0)*2)
			if j==4 and k in [6,8]:
				transforms.append({"transform":pose})
			else:
				transforms.append(pose)
	passed=passed and gpu.add_instances(0,transforms)==1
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
	var x := 1.0 if i>5 and i<=10 else 0.0
	passed=gpu.set_pose(0,[Transform3D(Basis.IDENTITY,Vector3(0,x,0))]) and passed
	passed=gpu.set_morph_weights(67,PackedFloat32Array([1.0-x])) and passed
	passed=gpu.set_pose(67,[Transform3D.IDENTITY]) and passed
	passed=gpu.set_morph_weights(69,PackedFloat32Array([-0.5])) and passed
	passed=gpu.set_pose(69,[Transform3D(Basis.IDENTITY,Vector3(0,-0.5,0))]) and passed
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,0,4)).looking_at(Vector3.ZERO)
	var out := gpu.render(camera,60,0.4,Vector3.ZERO,Color.BLACK,1)
	if i not in [5,6,11,15]:
		return
	var c := gpu.counters()
	print("scheduled blocks=",c[70])
	passed=passed and (c[70]>0)==(i==6 or i==11) and c[70]<400
	var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var image := Image.create_from_data(320,180,false,Image.FORMAT_RGBA8,pixels)
	var color := image.get_pixel(160,90)
	print("independent samples=",image.get_pixel(82,90)," ",image.get_pixel(238,129))
	passed=passed and (image.get_pixel(82,90).r>0.6)==(i==6) and image.get_pixel(238,129).r>0.6
	print("frame=",i," center=",color," skinned=",c[58]," visible=",c[65]," copies=",c[66]," BLAS=",c[50])
	passed=passed and c[58]==28224 and c[50]==3 and c[67]==2 and c[66]==135 and c[65]>0 and c[65]<135
	passed=passed and (color.r>0.6)==(i!=6)
	if i==15:
		finish.call_deferred(passed)

func finish(success: bool):
	print("CROWD PASS" if success else "CROWD FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
