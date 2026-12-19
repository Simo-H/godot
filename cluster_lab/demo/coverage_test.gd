extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var frame := 0
var ok := true
var mask := MeshInstance3D.new()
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
	# The red surface starts behind blue. Only displacement places it closer.
	var blue := MeshInstance3D.new()
	blue.mesh=QuadMesh.new()
	blue.position.z=5
	add_child(blue)
	layer.ray_sources.append(blue)
	ok=layer.set_ray_shader(blue,0,"if (reflection) radiance=vec3(0.,0.,4.);")
	# All four original vertices sample zero height. Only new vertices
	# inside the quad can move ahead of the blue receiver.
	var white := Image.create(16,16,false,Image.FORMAT_RGBA8)
	white.fill(Color.BLACK)
	white.fill_rect(Rect2i(1,1,14,14),Color.WHITE)
	var stripes := Image.create(4,1,false,Image.FORMAT_RGBA8)
	stripes.fill(Color.WHITE)
	stripes.set_pixel(1,0,Color(1,1,1,0))
	stripes.set_pixel(2,0,Color(1,1,1,0))
	var cutout := StandardMaterial3D.new()
	cutout.transparency=BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR
	cutout.albedo_texture=ImageTexture.create_from_image(stripes)
	cutout.set_meta("cluster_ray_height",ImageTexture.create_from_image(white))
	cutout.set_meta("cluster_ray_scale",-2.0)
	cutout.set_meta("cluster_ray_edge",0.095)
	mask.mesh=QuadMesh.new()
	mask.position.z=6
	mask.material_override=cutout
	add_child(mask)
	ok=ok and layer.set_ray_shader(mask,0,"if (reflection) radiance=vec3(4.,0.,0.);")
	var clear := StandardMaterial3D.new()
	clear.transparency=BaseMaterial3D.TRANSPARENCY_ALPHA
	clear.albedo_color=Color(1,1,1,0)
	glass.mesh=QuadMesh.new()
	glass.position.z=3.5
	glass.material_override=clear
	add_child(glass)
	ok=ok and layer.set_ray_shader(glass,0,"if (reflection) radiance=vec3(0.,4.,0.);")
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame in [26,52,78]:
		var image := get_viewport().get_texture().get_image()
		var pixel := image.get_pixelv(image.get_size()/2)
		var stats := layer.last_stats
		print("coverage center=",pixel," frame=",frame)
		ok=ok and layer.is_native() and stats.size()>=73 and stats[71]==2 and stats[72]==1 and layer.refined_ray_faces>2
		ok=ok and mask.layers!=0 and glass.layers!=0
		if frame==26:
			ok=ok and pixel.b>pixel.r+0.3
			mask.position.x=0.36
		elif frame==52:
			ok=ok and pixel.r>pixel.b+0.3
			glass.material_override.albedo_color=Color(1,1,1,0.5)
			layer.refresh_scene()
		else:
			var average := Vector3.ZERO
			for y in range(-4,5):
				for x in range(-4,5):
					var sample := image.get_pixelv(image.get_size()/2+Vector2i(x,y))
					average+=Vector3(sample.r,sample.g,sample.b)/81.0
			print("half coverage mean=",average)
			ok=ok and average.x>0.2 and average.y>0.2 and average.z<0.2
			print("COVERAGE PASS" if ok else "COVERAGE FAIL")
			get_tree().quit(0 if ok else 1)
