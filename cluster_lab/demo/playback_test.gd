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
	sphere.radius=0.25
	sphere.height=0.5
	sphere.radial_segments=24
	sphere.rings=12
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
	var poses := [{"transform":Transform3D(Basis.IDENTITY,Vector3.LEFT)},{"transform":Transform3D(Basis.IDENTITY,Vector3.RIGHT)}]
	passed=passed and gpu.add_instances(0,poses)==1
	var frames := [[Transform3D.IDENTITY],[Transform3D(Basis.IDENTITY,Vector3.DOWN*1.5)]]
	passed=passed and not gpu.set_pose_track(0,frames,1,0) and not gpu.set_pose_track(1,[],0,-1)
	passed=passed and gpu.set_pose_track(1,[],0,1.5) and gpu.set_pose_track(2,frames,1,0)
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
	var source := 1.5 if i>=4 else 0.0
	passed=gpu.set_pose(0,[Transform3D(Basis.IDENTITY,Vector3.UP*source)]) and passed
	passed=not gpu.set_pose(1,[Transform3D.IDENTITY]) and passed
	passed=gpu.set_morph_weights(2,PackedFloat32Array([0.5 if i>=12 else 0.0])) and passed
	gpu.set_clip_time(i*0.5)
	var out := gpu.render(Transform3D(Basis.IDENTITY,Vector3(0,0,4)),60,0.4,Vector3.ZERO,Color.BLACK,1)
	if i<3:
		return
	var c := gpu.counters()
	var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var image := Image.create_from_data(320,180,false,Image.FORMAT_RGBA8,pixels)
	var left := 90 if i<=4 else (61 if i==5 else 32)
	var right: int= [90,119,148,119][i%4]
	if i>=12:
		right-=19
	print("playback frame=",i," delayed y=",left," clip y=",right," channels=",c[74])
	passed=passed and c[73]==2 and c[74]==2 and image.get_pixel(121,left).r>0.6 and image.get_pixel(199,right).r>0.6
	passed=passed and image.get_pixel(121,90 if left!=90 else 32).r<0.5 and image.get_pixel(199,148 if right<120 else 90).r<0.5
	if i==15:
		finish.call_deferred(passed)

func finish(success: bool):
	print("PLAYBACK PASS" if success else "PLAYBACK FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
