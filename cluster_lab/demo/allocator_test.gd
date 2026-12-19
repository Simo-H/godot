extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var panels: Array[MeshInstance3D]=[]
var frame := 0
var ok := true
var builds := 0
var refreshed := false

func _ready():
	var camera := Camera3D.new()
	camera.position.z=4
	add_child(camera)
	var field := Image.create(8,8,false,Image.FORMAT_RGBA8)
	field.fill(Color.WHITE)
	var paint := StandardMaterial3D.new()
	paint.emission_enabled=true
	paint.emission=Color.GREEN
	paint.emission_energy_multiplier=6
	paint.set_meta("cluster_ray_height",ImageTexture.create_from_image(field))
	paint.set_meta("cluster_ray_pixels",5.0)
	paint.set_meta("cluster_ray_scale",0.2)
	var mesh := QuadMesh.new()
	for k in 40:
		var panel := MeshInstance3D.new()
		panel.mesh=mesh
		panel.material_override=paint
		panel.position=Vector3(k%8,k/8,0)
		panel.set_meta("cluster_primary",true)
		add_child(panel)
		panels.append(panel)
	layer.inspect_frame=true
	layer.automatic_scene=true
	layer.dynamic_surfaces=48
	layer.dynamic_slot_triangles=128
	layer.out_of_core=true
	add_child(layer)

func set_edge_ratio(ratio: float):
	var camera := get_viewport().get_camera_3d()
	var focal := layer._resolution.y*0.5*absf(camera.get_camera_projection().y.y)
	var radius := Vector3(0.7,0.7,0.2).length()
	panels[32].position=Vector3(0,0,4-radius-sqrt(2.0)*focal/(5.0*ratio))

func _process(_delta):
	frame+=1
	if frame>120 and frame<=140:
		var added := layer.slot_activations-41
		ok=ok and added>=0 and added<=3*(frame-120)
		if frame==123:
			ok=ok and added>0 and added<30 and panels[30].layers==1
			panels[30].queue_free()
	# A newly populated buffer must shade every card once before switching
	# to the normal quarter-rate update, even long after frame zero.
	if frame>80 and frame<=100 and layer.last_stats.size()>=95:
		var stats := layer.last_stats
		if stats[88]==128 and stats[5]==128:
			refreshed=true
	if frame not in [20,40,60,80,100,120,140,150,160,180,200,220,240,260,280,300,320]:
		return
	var c := layer.last_stats
	var im := get_viewport().get_texture().get_image()
	var color := im.get_pixelv(im.get_size()/2)
	print("allocator frame=",frame," active=",c[85]," faces=",c[86]," builds=",c[87]," bytes=",c[83]," output=",c.slice(88,92)," updated=",c[5]," charts=",c[94]," center=",color)
	ok=ok and layer.is_native() and layer.scene_builds==1 and c[82]==48*128 and c[84]==c[86]
	ok=ok and c[95]==52*c[89]
	ok=ok and c[94]==128*c[89] and c[19]==0
	ok=ok and c[92]==0 and c[93]==0 and c[25]==c[82] and c[26]==0
	ok=ok and c[88]==c[86] and c[89]>=c[88] and c[89]<=c[82]
	ok=ok and c[90]==c[89]*128+c[86]*48
	if c[85]==0:
		ok=ok and c[90]==0
	match frame:
		20:
			ok=ok and c[85]==40 and c[86]==5120 and c[83]==262144+40*256 and color.g>color.r+0.4
			builds=c[87]
			panels[1].position.x+=0.1
		40:
			ok=ok and builds==40 and c[87]==builds
			panels[0].position.z=-500
		60:
			ok=ok and c[87]==builds+1 and c[86]==39*128+2
			for panel in panels:
				panel.hide()
		80:
			ok=ok and c[85]==0 and c[83]==0 and layer._dynamic.size()==48
			panels[0].position.z=0
			panels[0].show()
		100:
			ok=ok and c[85]==1 and c[86]==128 and c[89]==128 and refreshed and c[5]==32 and color.g>color.r+0.4
			panels[0].queue_free()
		120:
			ok=ok and c[83]==0 and c[85]==0 and c[87]==builds+2
			layer.registrations_per_frame=3
			for i in range(1,31):
				panels[i].show()
		140:
			ok=ok and c[85]==29 and layer._pending_nodes.is_empty() and layer.slot_activations==70
			ok=ok and c[83]==262144+29*256
			var texture := panels[1].material_override.get_meta("cluster_ray_height") as ImageTexture
			var changed := Image.create(8,8,false,Image.FORMAT_RGBA8)
			changed.fill(Color.BLACK)
			texture.update(changed)
			panels[31].show()
		150:
			# Same ImageTexture identity, different content. The previous
			# geometry should retain its own field until explicitly replaced.
			ok=ok and c[85]==30 and c[83]==2*262144+30*256
			for i in range(1,30):
				panels[i].queue_free()
		160:
			ok=ok and c[85]==1 and c[83]==262144+256 and c[90]==22528 and c[87]==72
			panels[31].queue_free()
		180:
			ok=ok and c[85]==0 and c[83]==0 and layer._dynamic.size()==48
			panels[32].show()
			set_edge_ratio(1.1)
		200:
			builds=c[87]
			ok=ok and c[88]==8
			set_edge_ratio(0.94)
		220:
			ok=ok and c[88]==8 and c[87]==builds
			set_edge_ratio(0.78)
		240:
			ok=ok and c[88]==2 and c[87]==builds+1
			set_edge_ratio(0.94)
		260:
			ok=ok and c[88]==2 and c[87]==builds+1
			set_edge_ratio(1.1)
		280:
			ok=ok and c[88]==8 and c[87]==builds+2
			set_edge_ratio(2.3)
		300:
			ok=ok and c[88]==18 and c[87]==builds+3 and color.g>color.r+0.4
			set_edge_ratio(4.3)
		320:
			ok=ok and c[88]==50 and c[87]==builds+4 and color.g>color.r+0.4
			print("ALLOCATOR PASS" if ok else "ALLOCATOR FAIL")
			get_tree().quit(0 if ok else 1)
