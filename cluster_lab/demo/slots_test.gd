extends Node3D
var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var red := StandardMaterial3D.new()
var frame := 0
var ok := true
var prototype: MeshInstance3D
var copy: MeshInstance3D

func spawn(x: float,z: float) -> MeshInstance3D:
	var box := MeshInstance3D.new()
	box.mesh=BoxMesh.new()
	box.material_override=red
	box.position=Vector3(x,0,z)
	add_child(box)
	return box

func _ready():
	var camera := Camera3D.new()
	camera.position.z=3
	add_child(camera)
	var mirror := MeshInstance3D.new()
	mirror.mesh=QuadMesh.new()
	var metal := StandardMaterial3D.new()
	metal.metallic=1.0
	metal.roughness=0.0
	mirror.material_override=metal
	add_child(mirror)
	red.emission_enabled=true
	red.emission=Color.RED
	red.emission_energy_multiplier=4
	prototype=spawn(10,5)
	layer.automatic_scene=true
	layer.batch_rigid_meshes=true
	layer.spare_instances=1
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame not in [20,40,60,80,100,120,140,160,180,200,220]:
		return
	var image := get_viewport().get_texture().get_image()
	var color := image.get_pixelv(image.get_size()/2)
	print("slot frame=",frame," center=",color," builds=",layer.scene_builds," activations=",layer.slot_activations)
	ok=ok and layer.is_native() and layer.scene_builds==1 and (color.r>color.b+0.4)==(frame in [40,80,100,140,180,220])
	match frame:
		20:
			copy=spawn(0,5)
		40:
			copy.queue_free()
		60:
			copy=spawn(0,1)
		80:
			copy.position.z=5
		100:
			copy.hide()
		120:
			copy.show()
		140:
			remove_child(copy)
			ok=ok and copy.layers==1
			copy.free()
		160:
			prototype.position.x=0
		180:
			prototype.hide()
		200:
			prototype.show()
		220:
			ok=ok and layer.slot_activations==3
			print("SLOTS PASS" if ok else "SLOTS FAIL")
			get_tree().quit(0 if ok else 1)
