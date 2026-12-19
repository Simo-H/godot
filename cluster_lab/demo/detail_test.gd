extends Node3D

var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var islands := MeshInstance3D.new()
var unsupported := MeshInstance3D.new()
var queued := MeshInstance3D.new()
var backdrop := MeshInstance3D.new()
var frame := 0
var tight := OS.get_cmdline_user_args().has("--tight-budget")
var ok := true
var resizes := 0

func _ready():
	var camera := Camera3D.new()
	camera.position.z=4
	add_child(camera)
	backdrop.mesh=BoxMesh.new()
	backdrop.position.y=-3
	add_child(backdrop)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var vertices := PackedVector3Array()
	var indices := PackedInt32Array()
	for z in [0,-1000]:
		var i := vertices.size()
		vertices.append_array(PackedVector3Array([Vector3(-1,-1,z),Vector3(-1,1,z),Vector3(1,1,z),Vector3(1,-1,z)]))
		indices.append_array(PackedInt32Array([i,i+1,i+2,i,i+2,i+3]))
	arrays[Mesh.ARRAY_VERTEX]=vertices
	arrays[Mesh.ARRAY_INDEX]=indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
	islands.mesh=mesh
	var mat := StandardMaterial3D.new()
	var image := Image.create(4,4,false,Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	mat.set_meta("cluster_ray_height",ImageTexture.create_from_image(image))
	mat.set_meta("cluster_ray_pixels",2.0)
	mat.set_meta("cluster_ray_scale",0.1)
	islands.material_override=mat
	islands.set_meta("cluster_primary",true)
	add_child(islands)
	layer.automatic_scene=true
	layer.rebuild_on_unsupported=false
	layer.inspect_frame=true
	layer.dynamic_surfaces=3 if tight else 2
	layer.live_triangle_budget=4 if tight else 1500000
	layer.max_edge_splits=12
	layer.retention_frames=90
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame not in [24,48,72,96,120,144,222]:
		return
	var c := layer.last_stats
	if c.size()<114:
		print("DETAIL FAIL")
		get_tree().quit(1)
		return
	print("detail ",frame," generated=",c[88]," capacity=",c[89]," feedback=",c.slice(103,107)," builds=",layer.scene_builds," waiting=",layer._waiting_slots.size()," plans=",c.slice(111,114))
	ok=ok and layer.is_native() and layer.scene_builds==1 and c[106]==layer.live_triangle_budget
	match frame:
		24:
			ok=ok and c[88]==(4 if tight else 290) and c[103]>0 and c[111]>0 and c[113]<12 and c[105]==4
			resizes=c[91]
			islands.position.z=-1000
		48:
			ok=ok and c[88]==4
			islands.position.z=0
		72:
			ok=ok and c[88]==(4 if tight else 290) and (tight or c[112]>=2) and c[91]==resizes and c[89]==(4 if tight else 2048)
			unsupported.mesh=QuadMesh.new()
			var glass := StandardMaterial3D.new()
			glass.transparency=BaseMaterial3D.TRANSPARENCY_ALPHA
			unsupported.material_override=glass
			add_child(unsupported)
			queued.mesh=QuadMesh.new()
			queued.set_meta("cluster_primary",true)
			add_child(queued)
			backdrop.queue_free()
		96:
			ok=ok and layer._waiting_slots.size()==1 and queued.layers==1 and unsupported.layers==1 and layer.forward_fallbacks==1
			islands.queue_free()
		120:
			ok=ok and c[88]==2 and layer._waiting_slots.is_empty() and layer.slot_activations==3 and layer._warm_materials.size()==1
			queued.queue_free()
		144:
			ok=ok and c[88]==0 and c[85]==0 and c[89]>0
		222:
			ok=ok and c[89]==0 and layer._warm_materials.is_empty()
			print("DETAIL PASS" if ok else "DETAIL FAIL")
			get_tree().quit(0 if ok else 1)
