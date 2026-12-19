extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var frame := 0
var ok := true
var panel: MeshInstance3D
var flat := 0
var sibling: MeshInstance3D

func _ready():
	var camera := Camera3D.new()
	camera.position.z=4
	add_child(camera)
	layer.inspect_frame=true
	layer.automatic_scene=true
	layer.dynamic_surfaces=2
	layer.out_of_core=true
	var backdrop := MeshInstance3D.new()
	backdrop.mesh=QuadMesh.new()
	backdrop.mesh.size=Vector2(20,20)
	backdrop.position.z=-2
	add_child(backdrop)
	add_child(layer)

func spawn_panel(raised: bool):
	panel=MeshInstance3D.new()
	panel.mesh=QuadMesh.new()
	panel.set_meta("cluster_primary",true)
	var mat := StandardMaterial3D.new()
	mat.emission_enabled=true
	mat.emission=Color.RED
	mat.emission_energy_multiplier=8
	if raised:
		var img := Image.create(16,16,false,Image.FORMAT_RGBA8)
		img.fill(Color.WHITE)
		mat.set_meta("cluster_ray_height",ImageTexture.create_from_image(img))
		mat.set_meta("cluster_ray_scale",1.5)
		mat.set_meta("cluster_ray_pixels",5.0)
	panel.material_override=mat
	add_child(panel)

func _process(_delta):
	frame+=1
	if frame not in [20,40,60,80,100,120,140,160]:
		return
	var im := get_viewport().get_texture().get_image()
	var span := 0
	for x in im.get_width():
		var color := im.get_pixel(x,im.get_height()/2)
		if color.r>color.g+0.4:
			span+=1
	var c := layer.last_stats
	print("primary frame=",frame," span=",span," input bytes=",c[83]," generated=",c[84]," builds=",layer.scene_builds)
	ok=ok and layer.is_native() and layer.scene_builds==1
	match frame:
		20:
			ok=ok and c[83]==0 and span==0
			spawn_panel(false)
		40:
			flat=span
			ok=ok and flat>10 and c[83]==260 and c[84]==2
			panel.queue_free()
			spawn_panel(true)
		60:
			ok=ok and span>flat*1.4 and c[83]==262400 and c[84]==128
			panel.hide()
		80:
			ok=ok and span==0 and c[83]==0
			panel.show()
			sibling=MeshInstance3D.new()
			sibling.mesh=panel.mesh
			sibling.material_override=panel.material_override
			sibling.set_meta("cluster_primary",true)
			sibling.position.y=0.25
			add_child(sibling)
		100:
			ok=ok and span>flat*1.4 and c[84]==256 and c[83]==262656
			panel.queue_free()
		120:
			ok=ok and span>flat*1.4 and c[84]==128 and c[83]==262400
			sibling.queue_free()
		140:
			ok=ok and span==0 and c[83]==0
		160:
			ok=ok and span==0 and c[83]==0 and c[84]==0
			print("PRIMARY PASS" if ok else "PRIMARY FAIL")
			get_tree().quit(0 if ok else 1)
