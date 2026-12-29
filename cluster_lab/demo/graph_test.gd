extends Node3D
var material := ShaderMaterial.new()
var layer := Node3D.new()
var panel := MeshInstance3D.new()
var frame := 0
var ok := true
var vector_mix := "--vector" in OS.get_cmdline_user_args()

func _ready():
	var camera := Camera3D.new()
	camera.position.z=3
	add_child(camera)
	var graph := VisualShader.new()
	var stage := VisualShader.TYPE_FRAGMENT
	for j in 2:
		var image := Image.create_empty(128,128,false,Image.FORMAT_RGBA8)
		image.fill(Color.RED if j==0 else Color.BLUE)
		var tex := VisualShaderNodeTexture.new()
		tex.texture_type=VisualShaderNodeTexture.TYPE_COLOR
		tex.texture=ImageTexture.create_from_image(image)
		graph.add_node(stage,tex,Vector2(0,250*j),2+j)
	var value := VisualShaderNodeFloatParameter.new()
	value.parameter_name="amount"
	value.default_value_enabled=true
	value.default_value=0.0
	graph.add_node(stage,value,Vector2(0,500),4)
	var function := VisualShaderNodeFloatFunc.new()
	function.function=VisualShaderNodeFloatFunc.FUNC_SQRT
	graph.add_node(stage,function,Vector2(200,500),5)
	var mix_colors := VisualShaderNodeMix.new()
	mix_colors.op_type=VisualShaderNodeMix.OP_TYPE_VECTOR_3D_SCALAR
	if vector_mix:
		mix_colors.op_type=VisualShaderNodeMix.OP_TYPE_VECTOR_3D
		mix_colors.set_input_port_default_value(2,Vector3(0,0,1))
	graph.add_node(stage,mix_colors,Vector2(440,100),6)
	for edge in [[2,6,0],[3,6,1],[4,5,0],[5,6,2],[6,0,5]]:
		if vector_mix and edge[1]==6 and edge[2]==2:
			continue
		ok=graph.connect_nodes(stage,edge[0],0,edge[1],edge[2])==OK and ok
	material.shader=graph
	material.set_shader_parameter("amount",0.0)
	panel.mesh=QuadMesh.new()
	panel.material_override=material
	layer.set_script(load("res://addons/cluster_renderer/cluster_layer.gd"))
	layer.set("virtual_texture_slots",16)
	layer.add_child(panel)
	add_child(layer)

func _process(_delta):
	frame+=1
	if frame not in [12,24,36]:
		return
	var image := get_viewport().get_texture().get_image()
	var color := image.get_pixel(image.get_width()/2,image.get_height()/2)
	var native: bool = layer.has_method("is_native") and layer.call("is_native")
	print("frame=",frame," color=",color," native=",native)
	ok=ok and native and panel.layers==0
	if vector_mix:
		ok=ok and min(color.r,color.b)-color.g>0.4
	else:
		ok=ok and (color.b-color.r if frame==24 else color.r-color.b)>0.4
	material.set_shader_parameter("amount",1.0 if frame==12 else 0.0)
	if frame==36:
		print("GRAPH PASS" if ok else "GRAPH FAIL")
		get_tree().quit(0 if ok else 1)
