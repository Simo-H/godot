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
	layer.add_child(mirror)
	source.mesh=BoxMesh.new()
	source.position.z=5
	var green := StandardMaterial3D.new()
	green.albedo_color=Color.GREEN
	source.material_override=green
	add_child(source)
	var red := StandardMaterial3D.new()
	red.set_meta("cluster_graph",[{"op":"constant","value":Color(4,0,0)},{"op":"emission","a":3}])
	ok=layer.call("set_ray_material",source,0,red)
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame!=24:
		return
	var image := get_viewport().get_texture().get_image()
	var pixel := image.get_pixelv(image.get_size()/2)
	var stats: PackedInt32Array=layer.get("last_stats")
	ok=ok and layer.call("is_native") and stats.size()>=67 and stats[64]>0
	ok=ok and pixel.r>pixel.g+0.3 and source.material_override.albedo_color==Color.GREEN
	print("mirror center=",pixel," custom hits=",stats[64] if stats.size()>=67 else 0)
	print("MIRROR PASS" if ok else "MIRROR FAIL")
	get_tree().quit(0 if ok else 1)
