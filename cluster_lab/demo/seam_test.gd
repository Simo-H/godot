extends Node3D

# Two independently scheduled faces share an edge through duplicated
# positions. Opposite normals make accidental boundary displacement visible.
var layer := preload("res://addons/cluster_renderer/cluster_layer.gd").new()
var panel := MeshInstance3D.new()
var frame := 0
var ok := true

func _ready():
	var camera := Camera3D.new()
	camera.position.z=4
	add_child(camera)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var a := Vector3(0,-0.4,0)
	var b := Vector3(0,0.4,0)
	arrays[Mesh.ARRAY_VERTEX]=PackedVector3Array([a,Vector3(-6,0,0),b,b,Vector3(0.7,0,0),a])
	var n := Vector3(-0.5,0,1).normalized()
	var m := Vector3(0.5,0,1).normalized()
	arrays[Mesh.ARRAY_NORMAL]=PackedVector3Array([n,n,n,m,m,m])
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
	panel.mesh=mesh
	var mat := StandardMaterial3D.new()
	mat.emission_enabled=true
	mat.emission=Color.RED
	mat.emission_energy_multiplier=4
	var field := Image.create(4,4,false,Image.FORMAT_RGBA8)
	field.fill(Color.WHITE)
	mat.set_meta("cluster_ray_height",layer.create_stream_texture(field))
	mat.set_meta("cluster_ray_pixels",80.0)
	mat.set_meta("cluster_ray_scale",0.1)
	panel.material_override=mat
	panel.set_meta("cluster_primary",true)
	panel.set_meta("cluster_adaptive_faces",1)
	add_child(panel)
	layer.automatic_scene=true
	layer.inspect_frame=true
	layer.dynamic_surfaces=2
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame not in [24,48,72]:
		return
	var c := layer.last_stats
	if c.size()<114:
		print("SEAM FAIL")
		get_tree().quit(1)
		return
	var image := get_viewport().get_texture().get_image()
	var center := image.get_size()/2
	var holes := 0
	for x in range(-3,4) if frame!=48 else []:
		for y in range(-8,9):
			var color := image.get_pixelv(center+Vector2i(x,y))
			if color.r<0.5 or color.r<color.g+0.2:
				holes+=1
	print("seam frame=",frame," triangles=",c[88]," stitched=",c[109]," holes=",holes," nonzero_shared=",layer.shared_edge_vertices," plans=",c.slice(111,114))
	ok=ok and layer.scene_builds==1 and c[109]==2 and c[88]==c[79] and c[88]==c[86] and c[103]>0 and c[111]>0 and layer.shared_edge_vertices==2
	if frame==48:
		ok=ok and c[88]==2
		panel.position.z=0
	else:
		# The near large face saturates at 57, the small face stays below it.
		ok=ok and c[88]>57 and c[88]<114 and holes==0
		panel.position.z=-1000
	if frame==72:
		print("SEAM PASS" if ok else "SEAM FAIL")
		get_tree().quit(0 if ok else 1)
