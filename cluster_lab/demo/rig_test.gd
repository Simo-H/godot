extends Node3D

var combined := OS.get_cmdline_user_args().has("--combined")
var layer := Node3D.new()
var skeleton := Skeleton3D.new()
var morph := MeshInstance3D.new()
var puppet := MeshInstance3D.new()
var camera := Camera3D.new()
var frame := 0
var ok := true
var baseline := Color.BLACK

func _ready():
	add_child(camera)
	camera.position.z=5
	camera.fov=50
	var spot := SpotLight3D.new()
	spot.position.z=4
	spot.spot_range=9
	spot.light_energy=4
	add_child(spot)
	var sun := DirectionalLight3D.new()
	sun.light_energy=0.4
	add_child(sun)
	layer.set_script(load("res://addons/cluster_renderer/cluster_layer.gd"))
	layer.set("animate_vertices",true)
	layer.set("gpu_hierarchy",true)
	layer.set("inspect_frame",true)
	layer.set("out_of_core",combined)
	var lights: Array[Light3D] = [sun,spot]
	layer.set("extra_lights",lights)
	add_child(layer)
	var box := BoxMesh.new()
	box.size=Vector3(1.15,0.95,0.5)
	var base := box.surface_get_arrays(0)
	var arrays := base.duplicate(true)
	var points: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX].duplicate()
	var count := points.size()
	var indices := PackedInt32Array()
	var weights := PackedFloat32Array()
	var stride := 8 if combined else 4
	indices.resize(stride*count)
	weights.resize(stride*count)
	for j in count:
		if combined:
			for k in 8:
				indices[8*j+k]=k
				weights[8*j+k]=0.5 if k==7 else 0.5/7.0
		else:
			weights[4*j]=1.0
		points[j].y += 1.6
	arrays[Mesh.ARRAY_BONES]=indices
	arrays[Mesh.ARRAY_WEIGHTS]=weights
	var rig := ArrayMesh.new()
	if combined:
		var target := []
		target.resize(Mesh.ARRAY_MAX)
		target[Mesh.ARRAY_VERTEX]=points
		target[Mesh.ARRAY_NORMAL]=base[Mesh.ARRAY_NORMAL]
		target[Mesh.ARRAY_TANGENT]=base[Mesh.ARRAY_TANGENT]
		rig.add_blend_shape("Lift")
		rig.blend_shape_mode=Mesh.BLEND_SHAPE_MODE_NORMALIZED
		rig.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays,[target],{},Mesh.ARRAY_FLAG_USE_8_BONE_WEIGHTS)
		for j in 8:
			skeleton.add_bone("Joint%d"%j)
	else:
		rig.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
		skeleton.add_bone("Mover")
		skeleton.add_bone("Parent")
		skeleton.set_bone_parent(0,1)
	layer.add_child(skeleton)
	skeleton.position=Vector3(-1,-0.8,0)
	puppet.mesh=rig
	puppet.skin=skeleton.create_skin_from_rest_transforms()
	puppet.skeleton=NodePath("..")
	skeleton.add_child(puppet)
	var shape := []
	shape.resize(Mesh.ARRAY_MAX)
	shape[Mesh.ARRAY_VERTEX]=points
	shape[Mesh.ARRAY_NORMAL]=base[Mesh.ARRAY_NORMAL]
	shape[Mesh.ARRAY_TANGENT]=base[Mesh.ARRAY_TANGENT]
	var blend := ArrayMesh.new()
	blend.add_blend_shape("Raise")
	blend.blend_shape_mode=Mesh.BLEND_SHAPE_MODE_NORMALIZED
	blend.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,base,[shape])
	morph.mesh=blend
	morph.position=Vector3(1,-0.8,0)
	layer.add_child(morph)
	var material := ORMMaterial3D.new()
	var packed := Image.create_empty(8,8,false,Image.FORMAT_RGBA8)
	packed.fill(Color(1,0.65,0.24))
	material.orm_texture=ImageTexture.create_from_image(packed)
	material.albedo_color=Color(0.9,0.47,0.05)
	morph.material_override=material
	puppet.material_override=material
	if combined:
		var graph := VisualShader.new()
		var tint := VisualShaderNodeColorConstant.new()
		tint.constant=Color(1,0.14,0.02)
		var scale := VisualShaderNodeFloatConstant.new()
		scale.constant=0.75
		var multiply := VisualShaderNodeVectorOp.new()
		multiply.operator=VisualShaderNodeVectorOp.OP_MUL
		var stage := VisualShader.TYPE_FRAGMENT
		graph.add_node(stage,tint,Vector2(0,0),2)
		graph.add_node(stage,scale,Vector2(0,200),3)
		graph.add_node(stage,multiply,Vector2(300,0),4)
		ok=graph.connect_nodes(stage,2,0,4,0)==OK and graph.connect_nodes(stage,3,0,4,1)==OK and graph.connect_nodes(stage,4,0,0,0)==OK
		var visual := ShaderMaterial.new()
		visual.shader=graph
		puppet.material_override=visual
		ok=ok and not layer.call("add_ray_segment",skeleton,"Unknown","Joint7",0.08)
		ok=ok and layer.call("add_ray_segment",skeleton,"Joint0","Joint7",0.08)
		ok=ok and layer.call("add_ray_segment",skeleton,"Joint7","",0.08)
		layer.set("inspect_frame",true)

func _process(_delta):
	frame+=1
	if frame not in [12,26,40]:
		return
	var capture := get_viewport().get_texture().get_image()
	var active: bool = layer.has_method("is_rendering") and layer.call("is_rendering")
	ok=ok and layer.get("last_stats").size()>=80 and layer.get("last_stats")[76]==skeleton.get_bone_count()
	ok=ok and active and puppet.layers==0 and morph.layers==0
	if combined:
		var sources: Array=layer.get("ray_sources")
		var stats: PackedInt32Array=layer.get("last_stats")
		var rise := 1.6 if frame==26 else 0.0
		ok=ok and sources.size()==2 and stats.size()>=51 and stats[50]==4
		if sources.size()==2:
			ok=ok and sources[0].layers==0 and sources[1].layers==0
			ok=ok and sources[0].global_position.is_equal_approx(skeleton.global_position+Vector3.UP*rise*0.5)
			ok=ok and sources[1].global_position.is_equal_approx(skeleton.global_position+Vector3.UP*rise)
	baseline=capture.get_pixel(40,40)
	for x in [-1,1]:
		var old := camera.unproject_position(Vector3(x,-0.8,0))
		var raised := camera.unproject_position(Vector3(x,0.8,0))
		var lower := capture.get_pixelv(Vector2i(old))
		var upper := capture.get_pixelv(Vector2i(raised))
		if combined and x==-1:
			var visible_color := upper if frame==26 else lower
			ok=ok and visible_color.r-visible_color.g>0.25
		print("frame=",frame," active=",active," x=",x," lower=",lower," upper=",upper)
		ok=ok and (lower.r>baseline.r+0.12)==(frame!=26) and (upper.r>baseline.r+0.12)==(frame==26)
	if frame==12:
		morph.set_blend_shape_value(0,1)
		if combined:
			puppet.set_blend_shape_value(0,0.5)
		skeleton.set_bone_pose_position(7 if combined else 1,Vector3(0,1.6,0))
	elif frame==26:
		morph.set_blend_shape_value(0,0)
		if combined:
			puppet.set_blend_shape_value(0,0)
		skeleton.set_bone_pose_position(7 if combined else 1,Vector3.ZERO)
	else:
		print("RIG PASS" if ok else "RIG FAIL")
		get_tree().quit(0 if ok else 1)
