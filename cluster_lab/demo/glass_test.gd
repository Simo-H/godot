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
	layer.dynamic_surfaces=1 if live else 0
	var mirror := MeshInstance3D.new()
	mirror.mesh=QuadMesh.new()
	var metal := StandardMaterial3D.new()
	metal.metallic=1.0
	metal.roughness=0.0
	mirror.material_override=metal
	add_child(mirror)
	var target := MeshInstance3D.new()
	target.mesh=QuadMesh.new()
	target.position.z=5
	add_child(target)
	layer.ray_sources.append(target)
	ok=layer.set_ray_shader(target,0,"if (reflection) radiance=abs(position.x)<0.08 ? vec3(1.) : vec3(0.);")
	var pane := StandardMaterial3D.new()
	pane.transparency=BaseMaterial3D.TRANSPARENCY_ALPHA
	pane.albedo_color=Color(1,1,1,0)
	pane.set_meta("cluster_ray_ior",1.5)
	pane.set_meta("cluster_ray_thickness",0.5)
	pane.set_meta("cluster_ray_tint",Color(0.0001,1,0.0001))
	glass.mesh=QuadMesh.new()
	glass.position.z=3.5
	glass.material_override=pane
	if live:
		pending.append(glass)
	else:
		add_child(glass)
	add_child(layer)

func _process(_delta):
	frame+=1
	if live and frame==6:
		for node in pending:
			add_child(node)
	if frame not in [24,48,72]:
		return
	var image := get_viewport().get_texture().get_image()
	var pixel := image.get_pixelv(image.get_size()/2)
	var stats := layer.last_stats
	print("glass center=",pixel," frame=",frame)
	ok=ok and layer.is_native() and stats.size()>=76 and stats[75]==(0 if live and frame==72 else 1) and (not live or layer.slot_activations==(2 if frame==72 else 1))
	if frame==24:
		ok=ok and pixel.g>pixel.r+0.3 and pixel.g>pixel.b+0.3
		# At 45 degrees the slab offsets the center ray past the white stripe.
		glass.rotation.y=PI/4
	elif frame==48:
		ok=ok and pixel.g<0.45
		if live:
			glass.queue_free()
			# Force an opaque replacement through the same optical address.
			var replacement := MeshInstance3D.new()
			replacement.mesh=QuadMesh.new()
			replacement.position=Vector3(20,0,3.5)
			add_child(replacement)
		else:
			glass.hide()
	else:
		ok=ok and pixel.r>0.6 and absf(pixel.r-pixel.g)<0.08 and layer.scene_builds==1
		print("GLASS PASS" if ok else "GLASS FAIL")
		get_tree().quit(0 if ok else 1)
