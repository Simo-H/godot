extends Node3D

var cluster := VirtualMesh3D.new()
var camera := Camera3D.new()
var env := Environment.new()
var frame := 0
var near_count := 0
var testing := OS.get_cmdline_user_args().has("--test")
var elapsed := 0.0
var gpu := DisplayServer.get_name() != "headless"
var reference: Image

func box(pos: Vector3, dimensions: Vector3, tint: Color, glow := false):
	var item := MeshInstance3D.new()
	var shape := BoxMesh.new()
	shape.size = dimensions
	var mat := StandardMaterial3D.new()
	mat.albedo_color = tint
	mat.roughness = 0.24
	mat.emission_enabled = glow
	mat.emission = tint
	mat.emission_energy_multiplier = 4.0
	shape.material = mat
	item.mesh = shape
	item.position = pos
	item.gi_mode = GeometryInstance3D.GI_MODE_STATIC
	add_child(item)

func _ready():
	if OS.get_cmdline_user_args().has("--rt"):
		camera.free()
		cluster.free()
		set_process(false)
		set_process_input(false)
		add_child(load("res://rt_lab.gd").new())
		return
	var world := WorldEnvironment.new()
	env.background_mode = Environment.BG_COLOR
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.tonemap_exposure = 0.78
	env.background_color = Color(0.13, 0.15, 0.2)
	env.sdfgi_enabled = true
	env.sdfgi_min_cell_size = 0.15
	env.ssil_enabled = true
	env.ssil_radius = 3.0
	env.ssr_enabled = true
	world.environment = env
	add_child(world)
	box(Vector3(0,-1.1,0), Vector3(14,0.2,16), Color("b6bdc4"))
	box(Vector3(0,2,-3), Vector3(10,6,0.2), Color("afb3c1"))
	box(Vector3(-3,1,0), Vector3(0.2,4,6), Color("da4426"))
	box(Vector3(3,1,0), Vector3(0.2,4,6), Color("275dc1"))
	box(Vector3(-1.8,0.5,-2.8), Vector3(0.4,2.9,0.15), Color("ff5822"), true)
	var light := OmniLight3D.new()
	light.position = Vector3(1.4,2,1.8)
	light.omni_range = 9
	light.light_energy = 2.4
	light.shadow_enabled = true
	add_child(light)
	var sphere := SphereMesh.new()
	sphere.radius = 1
	sphere.height = 2
	sphere.radial_segments = 192
	sphere.rings = 96
	var material := StandardMaterial3D.new()
	material.roughness = 0.28
	material.metallic = 0.35
	sphere.material = material
	cluster.source_mesh = sphere
	cluster.disk_paging = not OS.get_cmdline_user_args().has("--memory")
	cluster.pixel_error = 0.12
	add_child(cluster)
	camera.position = Vector3(0,0,2.5)
	add_child(camera)
	camera.make_current()

func _process(delta):
	frame += 1
	if !testing:
		elapsed += delta
		camera.position.z = 2.5 + 5 * (1 - cos(elapsed * 0.65))
		DisplayServer.window_set_title("VirtualMesh3D   %d triangles   %d pages   |   G diffuse   R reflections   F SDFGI" % [cluster.get_visible_triangles(), cluster.get_visible_pages()])
		return
	if gpu and frame == 36:
		camera.position.z = 4.4
	if gpu and frame == 50:
		reference = get_viewport().get_texture().get_image()
		print("capture=", reference.save_png("res://hybrid.png"))
		env.ssil_enabled = false
	if gpu and frame == 60:
		var baseline := get_viewport().get_texture().get_image()
		print("baseline=", baseline.save_png("res://fallback.png"))
		var difference := 0.0
		for y in range(0, baseline.get_height(), 4):
			for x in range(0, baseline.get_width(), 4):
				var diff := reference.get_pixel(x,y) - baseline.get_pixel(x,y)
				difference += absf(diff.r) + absf(diff.g) + absf(diff.b)
		print("sampled absolute RGB difference=", difference)
		if difference <= 0.0:
			get_tree().quit(3)
		env.ssil_enabled = true
		camera.position.z = 2.5
	if frame == 65:
		print("disk cache=", cluster.has_page_cache())
		if cluster.has_page_cache() != cluster.disk_paging:
			get_tree().quit(4)
		near_count = cluster.get_visible_triangles()
		print("near=", near_count, " total pages=", cluster.get_page_count())
		camera.position.z = 100
	if frame == 75:
		var distant := cluster.get_visible_triangles()
		print("far=", distant)
		if distant <= 0 or distant >= near_count:
			get_tree().quit(1)
		camera.rotation.y = PI
	if frame == 80:
		print("culled=", cluster.get_visible_triangles())
		if cluster.get_visible_triangles() != 0:
			get_tree().quit(2)
	if frame == 130:
		camera.rotation.y = 0
		camera.position.z = 2.5
	if frame == 175:
		print("restored=", cluster.get_visible_triangles())
		if cluster.get_visible_triangles() != near_count:
			get_tree().quit(5)
		camera.set_orthogonal(6.0, 0.1, 200)
	if frame == 185:
		print("orthographic=", cluster.get_visible_triangles())
		if cluster.get_visible_triangles() <= 0:
			get_tree().quit(6)
		cluster.source_mesh = null
	if frame == 190:
		if cluster.get_page_count() != 0 or cluster.has_page_cache():
			get_tree().quit(7)
		else:
			print("PASS")
			get_tree().quit()

func _input(event):
	if event is InputEventKey and event.pressed and not event.echo:
		match event.keycode:
			KEY_G: env.ssil_enabled = not env.ssil_enabled
			KEY_R: env.ssr_enabled = not env.ssr_enabled
			KEY_F: env.sdfgi_enabled = not env.sdfgi_enabled
			KEY_ESCAPE: get_tree().quit()
