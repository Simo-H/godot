extends Node3D
var frame := 0
var time := 0.0
var passed := true
var testing := OS.get_cmdline_user_args().has("--test")

var original := OS.get_cmdline_user_args().has("--original")
var waiting_frames := 0
var original_material: ShaderMaterial
var fallback := OS.get_cmdline_user_args().has("--fallback")
var shared := OS.get_cmdline_user_args().has("--shared")
# Exercise the main-thread delta path without any render-thread dependencies.
func check_rigid_updates() -> bool:
	var renderer=ClassDB.instantiate("ClusterRendererRD")
	var mesh := MeshInstance3D.new()
	mesh.mesh=BoxMesh.new()
	add_child(mesh)
	var id: int=renderer.add_mesh_arrays(mesh.mesh.surface_get_arrays(0),mesh.global_transform,Color.WHITE,Color.BLACK,0.5)
	if id<0:
		mesh.free()
		return false
	renderer.watch_rigid_instance(id,mesh,mesh.global_transform,Transform3D.IDENTITY)
	var poses := {}
	var visibility := {}
	renderer.poll_rigid_instances(1,poses,visibility)
	var ok := poses.is_empty() and visibility.is_empty()
	mesh.position.x=2
	renderer.poll_rigid_instances(1,poses,visibility)
	ok=ok and poses.get(id)==mesh.global_transform and visibility.is_empty()
	poses.clear()
	renderer.poll_rigid_instances(2,poses,visibility)
	ok=ok and poses.is_empty() and visibility.get(id)==false
	visibility.clear()
	renderer.poll_rigid_instances(1,poses,visibility)
	ok=ok and visibility.get(id)==true
	visibility.clear()
	mesh.free()
	renderer.poll_rigid_instances(1,poses,visibility)
	return ok and visibility.get(id)==false

func _ready():
	if original:
		$Cluster.preserve_scene_materials = true
		$Cluster.reproject_indirect = true
		$Cluster.fast_lighting = true
		original_material = ShaderMaterial.new()
		original_material.shader = Shader.new()
		original_material.shader.code = "shader_type spatial; render_mode unshaded; void fragment(){ ALBEDO=vec3(0.01,0.5,0.04); }"
		$Cluster/Sphere.material_override = original_material
		var proxy := StandardMaterial3D.new()
		proxy.albedo_color = Color.BLUE
		passed = $Cluster.set_indirect_material($Cluster/Sphere,0,proxy) and check_rigid_updates()
	if shared or not testing:
		$Cluster.ray_sources.append($NormalBox)
		$Cluster.share_shadows=true
		$Cluster.adaptive_probes=true
		$Cluster.inspect_frame=testing
	if fallback:
		$Environment.compositor=Compositor.new()

func _process(delta):
	if testing and original and frame==0 and not $Cluster.is_native():
		waiting_frames+=1
		if waiting_frames>=300:
			push_error("Original-material layer failed to activate")
			get_tree().quit(1)
		return
	time += delta
	frame += 1
	if not testing:
		$NormalBox.position = Vector3(1.6*sin(time),0,1.6*cos(time))
		$Cluster/Sphere.position.x = 0.25*sin(time*0.6)
		return
	if original:
		if frame >= 36:
			$Camera3D.position.x += 0.002
		if frame == 20:
			$NormalBox.position.z = -1.6
		if frame == 54:
			$NormalBox.position.z = 1.6
		if frame in [16, 32, 46, 64]:
			var capture := get_viewport().get_texture().get_image()
			var pixel := capture.get_pixel(capture.get_width()/2, capture.get_height()/2)
			print("overlay frame=", frame, " center=", pixel)
			passed = passed and $Cluster.is_native() and $Cluster/Sphere.layers != 0 and $Cluster/Sphere.material_override == original_material
			if frame in [16,64]:
				passed = passed and pixel.r > pixel.g and pixel.r > pixel.b
			else:
				passed = passed and pixel.g > pixel.r and pixel.g > pixel.b
		if frame == 64:
			RenderingServer.call_on_render_thread(read_projection.bind($Cluster._gpu))
		return
	if frame in [12,24,36,48]:
		var image := get_viewport().get_texture().get_image()
		var c := image.get_pixel(image.get_width()/2,image.get_height()/2)
		var active: bool = $Cluster.has_method("is_rendering") and $Cluster.is_rendering()
		var native: bool = $Cluster.has_method("is_native") and $Cluster.is_native()
		passed=passed and (native!=fallback)
		var hidden: bool = $Cluster/Sphere.layers==0
		if shared:
			var stats: PackedInt32Array=$Cluster.last_stats
			hidden=$Cluster/Sphere.cast_shadow==GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY
			passed=passed and $NormalBox.layers!=0 and stats.size()>=51 and stats[50]==3 and stats[48]>0
		print("frame=",frame," native=",native," active=",active," center=",c)
		if frame==12:
			passed = passed and active and c.r>c.b
			$NormalBox.position.z = -1.6
		if frame==24:
			passed = passed and active and c.b>c.r+0.12
			image.save_png("res://scene-depth.png")
			$Cluster/Sphere.rotation.y = 0.5
		if frame==36:
			passed = passed and active and hidden and c.b>c.r+0.12
			$Cluster/Sphere.rotation.y = 0
			$NormalBox.position.z = 1.6
		if frame==48:
			passed = passed and active and c.r>c.b and hidden
			print("SCENE PASS" if passed else "SCENE FAIL")
			get_tree().quit(0 if passed else 1)
func _input(event):
	if event.is_action_pressed("ui_cancel"):
		get_tree().quit()

func read_projection(renderer: RefCounted):
	var stats: PackedInt32Array = renderer.counters()
	finish_projection.call_deferred(stats[129],stats[130],stats[131])

func finish_projection(projected: int, refreshes: int, tiles: int):
	var extent: Vector2i = $Cluster._resolution
	var total := ceili(float(extent.x * extent.y) / 64.0)
	print("overlay projected=", projected, " refreshes=", refreshes, " tiles=", tiles, "/", total)
	passed = passed and projected > 0 and refreshes > 0 and tiles > 0 and tiles < total
	print("SCENE PASS" if passed else "SCENE FAIL")
	get_tree().quit(0 if passed else 1)
