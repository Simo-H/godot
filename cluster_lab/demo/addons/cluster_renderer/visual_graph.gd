extends RefCounted
## Translate a connected opaque spatial fragment graph into cluster registers.
## Unsupported ports reject the material before any original meshes are hidden.
const OUTPUTS := {0:"albedo",2:"metallic",3:"roughness",4:"specular",5:"emission",6:"occlusion",9:"normal_map",10:"normal_scale",13:"clearcoat"}
const OPS := ["add","subtract","multiply","divide","mod","power","max","min"]
var source: ShaderMaterial
var shader
var edges := {}
var registers := {}
var nodes := []
const FLOAT_FUNCTIONS := ["sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "log", "exp", "sqrt", "abs", "sign", "floor", "round", "ceil", "fract", "saturate", "negate", "acosh", "asinh", "atanh", "degrees", "exp2", "inverse_sqrt", "log2", "radians", "reciprocal", "roundeven", "trunc", "one_minus"]
const VECTOR_FUNCTIONS := ["normalize", "saturate", "negate", "reciprocal", "abs", "acos", "acosh", "asin", "asinh", "atan", "atanh", "ceil", "cos", "cosh", "degrees", "exp", "exp2", "floor", "fract", "inverse_sqrt", "log", "log2", "radians", "round", "roundeven", "sign", "sin", "sinh", "sqrt", "tan", "tanh", "trunc", "one_minus"]
var slots := 128
var parameters := {}
var channel_cache := {}


func compile(material: ShaderMaterial) -> bool:
	source=material
	shader=material.shader
	if not shader or not shader.is_class("VisualShader") or shader.get_mode()!=Shader.MODE_SPATIAL:
		return false
	if not shader.get_node_connections(0).is_empty() or not shader.get_node_connections(2).is_empty():
		return false
	for edge in shader.get_node_connections(1):
		if edge.to_node==0 and not OUTPUTS.has(edge.to_port):
			return false
		edges[Vector2i(edge.to_node,edge.to_port)]=Vector2i(edge.from_node,edge.from_port)
	for port in OUTPUTS:
		var key := Vector2i(0,port)
		if edges.has(key):
			var reg := resolve(edges[key])
			if reg<0:
				return false
			emit({"op":OUTPUTS[port],"a":reg})
	return nodes.size()<=61 and not nodes.is_empty()

func emit(op: Dictionary) -> int:
	nodes.append(op)
	return nodes.size()+2

func as_color(value):
	var color: Color
	match typeof(value):
		TYPE_COLOR: color=value
		TYPE_VECTOR2: color=Color(value.x,value.y,0)
		TYPE_VECTOR3: color=Color(value.x,value.y,value.z)
		TYPE_VECTOR4: color=Color(value.x,value.y,value.z,value.w)
		TYPE_FLOAT,TYPE_INT: color=Color(value,value,value,value)
		_: return null
	return color

func literal(value) -> int:
	var color = as_color(value)
	if color==null:
		return -1
	return emit({"op":"constant","value":color})

func poll(id: int, updates: Array):
	for index in parameters:
		var info: Array=parameters[index]
		var value = source.get_shader_parameter(info[0])
		var color = as_color(value if value!=null else info[1])
		if color!=null and nodes[index].value!=color:
			nodes[index].value=color
			updates.append([id,index,color])

func resolve(link: Vector2i) -> int:
	if channel_cache.has(link):
		return channel_cache[link]
	var node = shader.get_node(1,link.x)
	if not node:
		return -1
	var channel := link.y-1
	var reg := -1
	if node.is_class("VisualShaderNodeVectorDecompose"):
		channel=link.y
		var key := Vector2i(link.x,0)
		if not edges.has(key):
			return -1
		reg=resolve(edges[key])
	else:
		reg=visit(link.x)
	if channel<0:
		return reg
	if reg<0 or channel>3:
		return -1
	var output := emit({"op":["red","green","blue","alpha"][channel],"a":reg})
	channel_cache[link]=output
	return output

func visit(id: int) -> int:
	if registers.has(id):
		return registers[id]
	if registers.size()>=61:
		return -1
	registers[id]=-1
	var node = shader.get_node(1,id)
	if not node:
		return -1
	var kind: String=node.get_class().trim_prefix("VisualShaderNode")
	var reg := -1
	match kind:
		"FloatConstant","ColorConstant","Vec2Constant","Vec3Constant","Vec4Constant":
			reg=literal(node.constant)
		"FloatParameter","ColorParameter","Vec2Parameter","Vec3Parameter","Vec4Parameter":
			var value = source.get_shader_parameter(node.parameter_name)
			if value==null and node.default_value_enabled:
				value=node.default_value
			reg=literal(value)
			if reg>=3:
				parameters[reg-3]=[node.parameter_name,value]
		"Input":
			if node.input_name=="uv":
				reg=1
		"Texture":
			if node.source!=0 or not node.texture or edges.has(Vector2i(id,1)) or edges.has(Vector2i(id,2)):
				return -1
			var uv := resolve(edges[Vector2i(id,0)]) if edges.has(Vector2i(id,0)) else 1
			if uv>=0:
				reg=emit({"op":"image","a":uv,"image":node.texture.get_image(),"slots":slots,"linear":node.texture_type!=1})
		"Reroute","FloatFunc","VectorFunc","VectorLen":
			var key := Vector2i(id,0)
			var input := resolve(edges[key]) if edges.has(key) else literal(node.get_input_port_default_value(0))
			if input<0:
				return -1
			if kind=="Reroute":
				reg=input
			elif kind=="VectorLen":
				reg=emit({"op":"length","a":input})
			else:
				var choices := FLOAT_FUNCTIONS if kind=="FloatFunc" else VECTOR_FUNCTIONS
				if node.function>=choices.size():
					return -1
				reg=emit({"op":choices[node.function],"a":input})
		"FloatOp","VectorOp","Mix","Clamp","SmoothStep","DotProduct","VectorCompose","VectorDistance","VectorRefract","MultiplyAdd","Switch":
			var op: String={"Mix":"mix","Clamp":"clamp","SmoothStep":"smoothstep","DotProduct":"dot","VectorCompose":"combine","VectorDistance":"distance","VectorRefract":"refract","MultiplyAdd":"fma","Switch":"select"}.get(kind,"")
			# Mix has distinct vector and scalar weight variants for each dimension.
			if kind=="Mix" and node.op_type in [1,3,5]:
				op="mix_vector"
			if op.is_empty():
				var choices := OPS.duplicate()
				choices.append_array(["cross","atan2","reflect","step"] if kind=="VectorOp" else ["atan2","step"])
				if node.operator>=choices.size():
					return -1
				op=choices[node.operator]
			var instruction := {"op":op}
			for port in (3 if op in ["mix","mix_vector","clamp","smoothstep","combine","refract","fma","select"] else 2):
				var key := Vector2i(id,port)
				var input := resolve(edges[key]) if edges.has(key) else literal(node.get_input_port_default_value(port))
				if input<0:
					return -1
				instruction[["a","b","c"][port]]=input
			reg=emit(instruction)
	registers[id]=reg
	return reg
