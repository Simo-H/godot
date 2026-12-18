extends Node
const SIZE := Vector2i(480,270)
var gpu := ClusterRendererRD.new()
var frame := 0
var running := false
var ok := true
var blocker := -1
var first := -1
var shadow := 0.0
var seen := 0

func _ready():
	var floor_mesh := BoxMesh.new()
	floor_mesh.size=Vector3(120,0.2,120)
	gpu.add_mesh(floor_mesh,Transform3D(Basis.IDENTITY,Vector3(0,-0.1,0)),Color.WHITE,Color.BLACK,1)
	var box := BoxMesh.new()
	box.size=Vector3(2,0.2,2)
	blocker=gpu.add_mesh(box,Transform3D(Basis.IDENTITY,Vector3(0,2,0)),Color.RED,Color.BLACK,1)
	gpu.set_ray_only(blocker,true)
	var prop := BoxMesh.new()
	prop.size=Vector3(0.35,0.8,0.35)
	var prototype := gpu.add_mesh(prop,Transform3D.IDENTITY,Color(0.1,0.6,0.2),Color.BLACK,0.7)
	gpu.set_ray_only(prototype,true)
	gpu.set_offset(prototype,Vector3(90,0,0))
	var poses := []
	for j in 100:
		for i in 100:
			var point := Vector3(i-50,0.4,j-50)
			if point.length()<3:
				point.x+=80
			poses.append(Transform3D(Basis.IDENTITY,point))
	first=gpu.add_instances(prototype,poses)
	ok=first==3
	gpu.set_features(31)
	RenderingServer.call_on_render_thread(start)

func start():
	running=gpu.initialize(SIZE)
	if not running:
		finish.call_deferred(false)
	else:
		gpu.set_lights([{"type":1,"direction":Vector3.DOWN,"power":Color(2,2,2)}])

func _process(_delta):
	frame+=1
	if frame<=30:
		RenderingServer.call_on_render_thread(draw_frame.bind(frame))

func draw_frame(i: int):
	if not running:
		return
	if i==12:
		gpu.set_offset(blocker,Vector3(8,0,0))
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,6,4)).looking_at(Vector3.ZERO)
	if i>=22:
		camera=Transform3D(Basis.IDENTITY,Vector3(0,35,26)).looking_at(Vector3.ZERO)
	var out := gpu.render(camera,60,0.4,Vector3.ZERO,Color.BLACK,1)
	if i not in [10,20,30]:
		return
	var c := gpu.counters()
	var data := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var image := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,data)
	var center := image.get_pixel(240,135)
	print("frame=",i," instances=",c[49]," BLAS=",c[50]," visible=",c[41]," pages=",c[42]," samples=",c[43]," fallback=",c[44]," probes=",c[45]," rays=",c[46]," refined=",c[47]," reused=",c[48]," center=",center)
	ok=ok and c[49]==10000 and c[50]==3 and c[41]>0 and c[41]<10000 and c[42]>0 and c[43]>0 and c[45]>0 and c[47]>0 and c[48]>0
	if i==10:
		shadow=center.g
		seen=c[41]
	if i==20:
		ok=ok and center.g>shadow+0.15
	if i==30:
		image.save_png("res://world.png")
		finish.call_deferred(ok and c[41]>seen)

func finish(success: bool):
	print("WORLD PASS" if success else "WORLD FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
