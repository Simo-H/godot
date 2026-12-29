extends SceneTree

# Exercise the production GLSL with shuffled, opposite-facing and degenerate
# triangles. Run from a source checkout, not from an exported project.
func face(x: float, flip := false) -> PackedFloat32Array:
	var data := PackedFloat32Array()
	data.resize(32)
	data[0] = x
	data[4] = x + (0.0 if flip else 1.0)
	data[5] = 1.0 if flip else 0.0
	data[8] = x + (1.0 if flip else 0.0)
	data[9] = 0.0 if flip else 1.0
	data[30] = -1.0
	return data

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	var path := ProjectSettings.globalize_path("res://").path_join("../../modules/meshoptimizer/cluster_shaders.h")
	var header := FileAccess.get_file_as_string(path.simplify_path())
	var source := RDShaderSource.new()
	var code := ""
	for section in ["common", "match_cards"]:
		code += header.get_slice("*" + section + " = R\"glsl(", 1).get_slice(")glsl\"", 0)
	source.source_compute = code
	var rd := RenderingServer.create_local_rendering_device()
	var binary := rd.shader_compile_spirv_from_source(source)
	if not binary.compile_error_compute.is_empty():
		printerr(binary.compile_error_compute)
		rd.free()
		quit(1)
		return
	var shader := rd.shader_create_from_spirv(binary)
	var pipeline := rd.compute_pipeline_create(shader)
	var proxy := face(0)
	var degenerate := PackedFloat32Array()
	degenerate.resize(32)
	proxy.append_array(degenerate)
	proxy.append_array(face(8))
	proxy.append_array(face(0, true))
	proxy.append_array(face(0))
	var detail := face(8)
	detail.append_array(face(0))
	detail.append_array(face(8))
	detail.append_array(face(0, true))
	detail.append_array(face(0))
	var uniforms: Array[RDUniform] = []
	for data in [proxy, detail]:
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		uniform.binding = uniforms.size()
		uniform.add_id(rd.storage_buffer_create(data.size() * 4, data.to_byte_array()))
		uniforms.append(uniform)
	var bindings := rd.uniform_set_create(uniforms, shader, 0)
	var push := PackedInt32Array()
	push.resize(32)
	push[24] = 4 # Proxy count.
	push[25] = 3 # Detail count.
	push[28] = 1 # Skip another surface's identical face.
	push[29] = 1 # Leave guards before and after the slot.
	var list := rd.compute_list_begin()
	rd.compute_list_bind_compute_pipeline(list, pipeline)
	rd.compute_list_bind_uniform_set(list, bindings, 0)
	rd.compute_list_set_push_constant(list, push.to_byte_array(), 128)
	rd.compute_list_dispatch(list, 1, 1, 1)
	rd.compute_list_end()
	rd.submit()
	rd.sync()
	var result := rd.buffer_get_data(uniforms[1].get_ids()[0]).to_float32_array()
	detail[62] = 4
	detail[94] = 2
	detail[126] = 3
	var ok := result == detail
	rd.free_rid(bindings)
	for uniform in uniforms:
		rd.free_rid(uniform.get_ids()[0])
	rd.free_rid(pipeline)
	rd.free_rid(shader)
	rd.free()
	print("CARD MATCH PASS" if ok else "CARD MATCH FAIL")
	quit(0 if ok else 1)
