extends SceneTree

# Exercise the actual planner at the Vulkan single-row boundary without
# tracing millions of artificial shadow rays.
func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	var path := ProjectSettings.globalize_path("res://").path_join("../../modules/meshoptimizer/cluster_shaders.h")
	var header := FileAccess.get_file_as_string(path.simplify_path())
	var source := RDShaderSource.new()
	var code := ""
	for section in ["common", "shadow_plan"]:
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
	var table := rd.storage_buffer_create((1048576 + 8) * 4)
	var commands := rd.storage_buffer_create(36)
	var uniforms: Array[RDUniform] = []
	for buffer in [table, commands]:
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		uniform.binding = uniforms.size()
		uniform.add_id(buffer)
		uniforms.append(uniform)
	var bindings := rd.uniform_set_create(uniforms, shader, 0)
	var push := PackedInt32Array()
	push.resize(32)
	push[25] = 32768
	var ok := true
	for total in [0, 1, 64, 16383, 16384, 16385, 32767, 32768, 65536]:
		var counts := PackedInt32Array()
		counts.resize(8)
		counts[0] = total / 2
		counts[7] = total - counts[0]
		rd.buffer_update(table, 1048576 * 4, 32, counts.to_byte_array())
		var list := rd.compute_list_begin()
		rd.compute_list_bind_compute_pipeline(list, pipeline)
		rd.compute_list_bind_uniform_set(list, bindings, 0)
		rd.compute_list_set_push_constant(list, push.to_byte_array(), 128)
		rd.compute_list_dispatch(list, 1, 1, 1)
		rd.compute_list_end()
		rd.submit()
		rd.sync()
		var dims := rd.buffer_get_data(commands).to_int32_array()
		var pages := mini(total, push[25])
		ok = ok and dims[0] == (counts[7] + 63) / 64 and dims[1] == (8 if total else 1)
		ok = ok and dims[3] == (pages + 63) / 64 and dims[6] <= 65535 and dims[6] * dims[7] == pages * 4
		print("requested=", total, " dispatch=", dims)
	for rid in [bindings, commands, table, pipeline, shader]:
		rd.free_rid(rid)
	rd.free()
	print("SHADOW PLAN PASS" if ok else "SHADOW PLAN FAIL")
	quit(0 if ok else 1)
