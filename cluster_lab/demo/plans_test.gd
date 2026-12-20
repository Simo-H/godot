extends Node3D

# Cross a 64-lane scan boundary and deliberately exhaust refinement space.
var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var panels: Array[MeshInstance3D]=[]
var paint := StandardMaterial3D.new()
var frame := 0
var ok := true
var idle_reads := 0

func spawn():
	var panel := MeshInstance3D.new()
	panel.mesh=QuadMesh.new()
	panel.material_override=paint
	panel.set_meta("cluster_primary",true)
	add_child(panel)
	panels.append(panel)

func _ready():
	var camera := Camera3D.new()
	camera.position.z=3
	add_child(camera)
	var field := Image.create(2,2,false,Image.FORMAT_RGBA8)
	field.fill(Color.WHITE)
	paint.set_meta("cluster_ray_height",layer.create_stream_texture(field))
	paint.set_meta("cluster_ray_pixels",1.0)
	paint.set_meta("cluster_ray_scale",0.03)
	for i in 70:
		spawn()
	layer.automatic_scene=true
	layer.inspect_frame=true
	layer.dynamic_surfaces=70
	layer.dynamic_slot_triangles=128
	layer.live_triangle_budget=146
	layer.retention_frames=30
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame not in [24,40,60,80,100,120,162]:
		return
	var c := layer.last_stats
	if c.size()<116:
		print("PLANS FAIL")
		get_tree().quit(1)
		return
	print("plan ",frame," live=",c[88]," BLAS=",c[85]," allocation=",c.slice(111,116))
	ok=ok and layer.scene_builds==1 and layer.is_native() and c[111]>0 and c[88]==c[86] and c[88]==c[79] and c[88]<=146
	match frame:
		24:
			ok=ok and c[88]==146 and c[85]==70 and c[105]==140
			idle_reads=c[113]
		40:
			ok=ok and c[113]==idle_reads
			get_viewport().get_camera_3d().position.z=1000
		60:
			ok=ok and c[88]==140 and c[112]>0
			panels.pop_back().queue_free()
		80:
			ok=ok and c[88]==138 and c[114]==2
			spawn()
		100:
			ok=ok and c[115]>=1 and c[88]==140 and c[114]==0
			for panel in panels:
				panel.queue_free()
		120:
			ok=ok and c[85]==0 and c[114]==140
		162:
			ok=ok and c[114]==0 and c[89]==0
			print("PLANS PASS" if ok else "PLANS FAIL")
			get_tree().quit(0 if ok else 1)
