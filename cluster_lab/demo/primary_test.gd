extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var frame := 0
var ok := true
var panel: MeshInstance3D
var flat := 0
var row := []
var row_builds := 0
var sibling: MeshInstance3D

func _ready():
	var camera := Camera3D.new()
	camera.position.z=4
	add_child(camera)
	layer.inspect_frame=true
	layer.automatic_scene=true
	layer.dynamic_surfaces=3
	layer.out_of_core=true
	var backdrop := MeshInstance3D.new()
	backdrop.mesh=QuadMesh.new()
	backdrop.mesh.size=Vector2(20,20)
	backdrop.position.z=-2
	add_child(backdrop)
	add_child(layer)

func spawn_panel(raised: bool, metallic := -1.0):
	panel=MeshInstance3D.new()
	panel.mesh=QuadMesh.new()
	panel.set_meta("cluster_primary",true)
	var mat := StandardMaterial3D.new()
	mat.emission_enabled=true
	mat.emission=Color.RED
	mat.emission_energy_multiplier=8
	if metallic>=0:
		mat.metallic=metallic
		mat.roughness=0.0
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
	if frame not in [20,40,60,80,100,120,140,160,180,200,220,240,260,280,300]:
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
			for i in 3:
				spawn_panel(true)
				panel.position.x=(i-1)*1.2
				panel.material_override.emission=[Color.RED,Color.GREEN,Color.BLUE][i]
				row.append(panel)
		180,200,220:
			var mid := im.get_size()/2
			var off := Vector2i(roundi(flat*1.92),0)
			var a := im.get_pixelv(mid-off)
			var b := im.get_pixelv(mid)
			var d := im.get_pixelv(mid+off)
			print("packed row ",frame," colors=",a,b,d," live=",c.slice(87,92))
			ok=ok and d.b>d.r+0.4 and d.b>d.g+0.4
			if frame==180:
				row_builds=c[87]
				ok=ok and a.r>a.g+0.4 and b.g>b.r+0.4 and c[88]==384 and c[89]==512
				row[1].queue_free()
			elif frame==200:
				ok=ok and a.r>a.g+0.4 and b.g<b.r+0.4 and c[88]==256 and c[87]==row_builds
				row[0].queue_free()
			else:
				ok=ok and c[89]==128 and c[87]==row_builds
				row[2].queue_free()
		240:
			ok=ok and c[90]==0 and c[85]==0
			spawn_panel(true,1.0)
		260:
			# The mirror reflects the sky at normal incidence. Reuse its
			# displaced slot with a dielectric and verify the red returns.
			ok=ok and c[88]==128 and span<flat/4
			panel.queue_free()
			spawn_panel(true,0.0)
		280:
			ok=ok and c[88]==128 and span>flat
			panel.queue_free()
		300:
			ok=ok and c[90]==0 and c[94]==0
			print("PRIMARY PASS" if ok else "PRIMARY FAIL")
			get_tree().quit(0 if ok else 1)
