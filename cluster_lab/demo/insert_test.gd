extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var frame := 0
var ok := true
var glass := MeshInstance3D.new()

func _ready():
	var camera := Camera3D.new()
	camera.position.z=3
	add_child(camera)
	layer.inspect_frame=true
	layer.automatic_scene=true
	var mirror := MeshInstance3D.new()
	mirror.mesh=QuadMesh.new()
	var metal := StandardMaterial3D.new()
	metal.metallic=1.0
	metal.roughness=0.0
	mirror.material_override=metal
	add_child(mirror)
	layer.dynamic_surfaces=1
	layer.out_of_core=true
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame not in [20,40,60,80,100]:
		return
	var image := get_viewport().get_texture().get_image()
	var pixel := image.get_pixelv(image.get_size()/2)
	var stats := layer.last_stats
	print("surface ",frame," ",pixel," faces=",stats.slice(78,80)," builds=",layer.scene_builds)
	ok=ok and layer.is_native() and layer.scene_builds==1
	match frame:
		20:
			var mat := StandardMaterial3D.new()
			mat.emission_enabled=true
			mat.emission=Color.RED
			mat.emission_energy_multiplier=5
			var field := Image.create(16,16,false,Image.FORMAT_RGBA8)
			field.fill(Color.WHITE)
			mat.set_meta("cluster_ray_height",ImageTexture.create_from_image(field))
			mat.set_meta("cluster_ray_scale",0.1)
			mat.set_meta("cluster_ray_pixels",12.0)
			glass.mesh=QuadMesh.new()
			glass.position.z=5
			glass.material_override=mat
			add_child(glass)
		40:
			ok=ok and stats[78]==2 and stats[79]>2 and pixel.r>pixel.b+0.35
			glass.position.z=150
		60:
			ok=ok and stats[79]==2
			glass.queue_free()
		80:
			ok=ok and stats[79]==0 and pixel.r<pixel.b+0.15
			glass=MeshInstance3D.new()
			glass.mesh=BoxMesh.new()
			glass.position.z=5
			add_child(glass)
		100:
			ok=ok and stats[78]==12 and stats[79]==12
			print("INSERT PASS" if ok else "INSERT FAIL")
			get_tree().quit(0 if ok else 1)
