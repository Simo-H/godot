extends Node3D

# Only the final copy is visible. Its index requires a second dispatch row.
var gpu := ClusterRendererRD.new()

func _ready():
	gpu.set_features(7)
	if gpu.add_mesh(QuadMesh.new(),Transform3D.IDENTITY,Color.RED,Color.RED,1)!=0:
		finish(false)
		return
	gpu.set_ray_only(0,true)
	var poses := []
	poses.resize(65536)
	poses.fill(Transform3D(Basis.IDENTITY,Vector3(100,0,0)))
	poses[-1]=Transform3D.IDENTITY
	if gpu.add_instances(0,poses)!=1:
		finish(false)
		return
	RenderingServer.call_on_render_thread(check)

func check():
	if not gpu.initialize(Vector2i(128,72)):
		finish.call_deferred(false)
		return
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,0,4))
	var out := gpu.render(camera,60,0.4,Vector3.ZERO,Color.BLACK,1)
	var c := gpu.counters()
	var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var color := Image.create_from_data(128,72,false,Image.FORMAT_RGBA8,pixels).get_pixel(64,36)
	print("dispatch copies=",c[49]," visible=",c[41]," center=",color)
	finish.call_deferred(c[49]==65536 and c[41]==1 and color.r>0.6)

func finish(success: bool):
	print("DISPATCH PASS" if success else "DISPATCH FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
