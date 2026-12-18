extends Node3D

var layer := Node3D.new()
var mirror := MeshInstance3D.new()
var source := MeshInstance3D.new()
var frame := 0
var ok := true

func _ready():
	var camera := Camera3D.new()
	camera.position.z=3
	add_child(camera)
	layer.set_script(load("res://addons/cluster_renderer/cluster_layer.gd"))
	layer.set("inspect_frame",true)
	mirror.mesh=QuadMesh.new()
	var metal := StandardMaterial3D.new()
	metal.metallic=1.0
	metal.roughness=0.0
	mirror.material_override=metal
	add_child(mirror)
	layer.set("automatic_scene",true)
	layer.set("shadow_pages",8192)
	var sun := DirectionalLight3D.new()
	add_child(sun)
	var ignored := MeshInstance3D.new()
	ignored.mesh=BoxMesh.new()
	ignored.position.x=25
	ignored.add_to_group("cluster_exclude")
	add_child(ignored)
	source.mesh=BoxMesh.new()
	source.position.z=5
	var green := StandardMaterial3D.new()
	green.albedo_color=Color.GREEN
	source.material_override=green
	add_child(source)
	var red := StandardMaterial3D.new()
	red.set_meta("cluster_graph",[{"op":"constant","value":Color(4,0,0)},{"op":"emission","a":3}])
	ok=layer.call("set_ray_material",source,0,red)
	ok=ok and layer.call("set_ray_shader",source,0,"if (reflection) radiance=vec3(0.0,0.0,3.0+uv.x);")
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame!=24:
		return
	var image := get_viewport().get_texture().get_image()
	var pixel := image.get_pixelv(image.get_size()/2)
	var stats: PackedInt32Array=layer.get("last_stats")
	ok=ok and layer.call("is_native") and stats.size()>=70 and stats[64]>0
	ok=ok and pixel.b>pixel.r+0.3 and source.material_override.albedo_color==Color.GREEN
	ok=ok and layer.get("discovered_meshes")==1 and layer.get("discovered_lights")==1 and stats[68]==8192 and stats[69]==1
	print("mirror center=",pixel," custom hits=",stats[64] if stats.size()>=70 else 0)
	print("MIRROR PASS" if ok else "MIRROR FAIL")
	get_tree().quit(0 if ok else 1)
