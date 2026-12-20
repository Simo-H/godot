extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var pressure := OS.get_cmdline_user_args().has("--pressure")
var mixed := OS.get_cmdline_user_args().has("--mixed-maps")
var frame := 0
var good := true
var paint := ORMMaterial3D.new()
var panels := []
var first_uploads := 0

func field(tint: Color) -> Image:
	var image := Image.create(256,256,false,Image.FORMAT_RGBA8)
	image.fill(tint)
	return image

func spawn(x: float):
	var panel := MeshInstance3D.new()
	panel.mesh=QuadMesh.new()
	panel.position.x=x
	panel.set_meta("cluster_primary",true)
	panel.material_override=paint
	add_child(panel)
	panels.append(panel)

func _ready():
	var camera := Camera3D.new()
	camera.position.z=4
	add_child(camera)
	var light := OmniLight3D.new()
	light.position=Vector3(0,0,2)
	light.omni_range=6
	light.light_energy=4
	add_child(light)
	var source := field(Color.RED)
	paint.albedo_texture=layer.create_stream_texture(source)
	source.fill(Color.GREEN)
	paint.orm_texture=ImageTexture.create_from_image(field(Color(1,1,0)))
	paint.normal_enabled=true
	paint.normal_texture=ImageTexture.create_from_image(field(Color(0.5,0.5,1)))
	paint.set_meta("cluster_ray_height",ImageTexture.create_from_image(field(Color.WHITE)))
	paint.set_meta("cluster_ray_scale",0.15)
	paint.set_meta("cluster_ray_pixels",5.0)
	if mixed:
		var backdrop := MeshInstance3D.new()
		backdrop.mesh=QuadMesh.new()
		backdrop.mesh.size=Vector2(6,6)
		backdrop.position.z=-1
		var material := StandardMaterial3D.new()
		material.albedo_texture=ImageTexture.create_from_image(field(Color.GREEN))
		backdrop.material_override=material
		add_child(backdrop)
	spawn(0)
	layer.inspect_frame=true
	layer.adaptive_residency=not pressure
	layer.low_memory=pressure
	layer.preload_materials.append(paint)
	layer.automatic_scene=true
	# Reserve over one million logical triangles while only rendering a
	# few hundred. This previously exhausted the static scene budget.
	layer.dynamic_surfaces=260
	layer.dynamic_slot_triangles=4096
	layer.virtual_texture_slots=128
	layer.out_of_core=true
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame==12:
		spawn(1.2)
	if frame not in [30,60,90,120,150]:
		return
	var c := layer.last_stats
	if c.size()<120:
		print("MAPS FAIL")
		get_tree().quit(1)
		return
	var image := get_viewport().get_texture().get_image()
	var color := image.get_pixelv(image.get_size()/2)
	print("maps frame=",frame," color=",color," uploads=",c[28]," mip=",c[32]," ORM/normal=",c.slice(36,38)," memory=",c.slice(95,99)," heap=",c.slice(116,120))
	good=good and layer.is_native() and layer.scene_builds==1
	if frame<150:
		good=good and c[82]==1064960 and c[89]<=256 and c[96]==3 and c[97]==81 and c[98]==(32 if c[118]==1 else 128) and c[36]>0 and c[37]>0 and c[32]>0
		good=good and (color.b>color.r+0.3 if frame==120 else color.r>color.b+0.3)
	match frame:
		30:
			good=good and layer.prewarmed_materials==1
			first_uploads=c[28]
			if pressure:
				good=good and c[118]==1 and c[119]==1 and c[98]==32
				# Recover into fast lighting while retaining test readback.
				RenderingServer.call_on_render_thread(layer._gpu.set_features.bind(7 | 512))
			panels.pop_back().queue_free()
		60:
			# A new snapshot of the same texture must not recolor the resident panel.
			paint.albedo_texture.update(field(Color.BLUE))
			good=good and not paint.albedo_texture.has_meta("_cluster_snapshot")
		90:
			panels.pop_back().queue_free()
			spawn(0)
		120:
			if pressure:
				good=good and c[118]==0 and c[119]==2 and c[98]==128
			good=good and c[28]>first_uploads and c[99]==6 and c[102]==0
			panels.pop_back().queue_free()
		150:
			good=good and c[95]==0 and c[96]==0 and c[97]==0 and c[98]==((32 if c[118]==1 else 128) if mixed else 0) and layer._live_images.is_empty()
			if mixed:
				good=good and color.g>color.r+0.3 and color.g>color.b+0.3
			print("MAPS PASS" if good else "MAPS FAIL")
			get_tree().quit(0 if good else 1)
