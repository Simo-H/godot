extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var live := OS.get_cmdline_user_args().has("--live")
var pending := []
var frame := 0
var ok := true
var glass := MeshInstance3D.new()

func _ready():
	var camera := Camera3D.new()
	camera.position.z=3
	add_child(camera)
	layer.inspect_frame=true
	layer.automatic_scene=true
	layer.dynamic_surfaces=2 if live else 0
	var mirror := MeshInstance3D.new()
	mirror.mesh=QuadMesh.new()
	var metal := StandardMaterial3D.new()
	metal.metallic=1.0
	metal.roughness=0.0
	mirror.material_override=metal
	add_child(mirror)
	var target := MeshInstance3D.new()
	target.mesh=QuadMesh.new()
	target.position.z=7
	add_child(target)
	layer.ray_sources.append(target)
	ok=layer.set_ray_shader(target,0,"if (reflection) radiance=vec3(1.0);")
	for j in 2:
		var pane := StandardMaterial3D.new()
		pane.transparency=BaseMaterial3D.TRANSPARENCY_ALPHA
		pane.albedo_color=Color(1,1,1,0)
		pane.set_meta("cluster_ray_ior",1.5 if j==0 else 1.33)
		pane.set_meta("cluster_ray_volume",true)
		pane.set_meta("cluster_ray_tint",Color(0.005,1,1) if j==0 else Color(1,1,0.005))
		var box := MeshInstance3D.new() if j==0 else glass
		box.mesh=BoxMesh.new()
		box.mesh.size=Vector3.ONE*(2.0-j)
		box.position.z=5
		box.material_override=pane
		if live:
			pending.append(box)
		else:
			add_child(box)
	add_child(layer)

func _process(_delta):
	frame+=1
	if live and frame==6:
		for node in pending:
			add_child(node)
	if frame not in [24,48]:
		return
	var image := get_viewport().get_texture().get_image()
	var pixel := image.get_pixelv(image.get_size()/2)
	print("nested glass ",frame," center=",pixel)
	ok=ok and layer.is_native() and layer.last_stats[77]==(1 if live and frame==48 else 2) and (not live or layer.slot_activations==2) and pixel.g>pixel.r+0.3
	if frame==24:
		ok=ok and pixel.g>pixel.b+0.3
		glass.hide()
	else:
		ok=ok and pixel.b>pixel.r+0.3 and layer.scene_builds==1
		print("VOLUME PASS" if ok else "VOLUME FAIL")
		get_tree().quit(0 if ok else 1)
