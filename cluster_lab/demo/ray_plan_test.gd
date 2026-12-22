extends SceneTree

# Compare production GPU selection and counter decay to a full CPU sort.
func check(rd: RenderingDevice, shader: RID, pipeline: RID, count: int, slots: int, enabled: bool) -> bool:
	var scores := PackedInt32Array()
	var decayed := PackedInt32Array()
	var schedule := PackedInt32Array()
	var expected := PackedInt32Array()
	var bank := ceili(count / 256.0) * slots * 2
	schedule.resize(slots + (2 * bank if count > 256 else 0))
	expected.resize(slots)
	for i in slots:
		if i % 3 != 0:
			schedule[i] = count - i
	var prior := schedule.slice(0, slots)
	var hot: Array[int] = []
	var weights := PackedInt64Array()
	for i in count:
		var hits := (i * 13 + 7) % 29
		if i == 1:
			hits = 2147483647
		var eligible := i % 5 != 2
		scores.append(-2147483648 + hits if eligible else hits)
		decayed.append(-2147483648 + (hits >> 1) if eligible else 0)
		weights.append(hits + ((hits >> 2) if prior.has(i + 1) else 0))
		if enabled and eligible and hits > 0:
			hot.append(i + 1)
	hot.sort_custom(func(a, b):
		return a < b if weights[a - 1] == weights[b - 1] else weights[a - 1] > weights[b - 1])
	hot = hot.slice(0, slots)
	for i in slots:
		if hot.has(prior[i]):
			expected[i] = prior[i]
			hot.erase(prior[i])
	for i in slots:
		if not expected[i] and not hot.is_empty():
			expected[i] = hot.pop_front()
	var uniforms: Array[RDUniform] = []
	for data in [scores, schedule]:
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		uniform.binding = uniforms.size()
		uniform.add_id(rd.storage_buffer_create(data.size() * 4, data.to_byte_array()))
		uniforms.append(uniform)
	var bindings := rd.uniform_set_create(uniforms, shader, 0)
	var push := PackedInt32Array()
	push.resize(32)
	push[24] = slots
	push[25] = count
	push[27] = int(enabled)
	var dest := slots
	while true:
		var groups := ceili(push[25] / 256.0)
		push[29] = dest if enabled and groups > 1 else 0
		var list := rd.compute_list_begin()
		rd.compute_list_bind_compute_pipeline(list, pipeline)
		rd.compute_list_bind_uniform_set(list, bindings, 0)
		rd.compute_list_set_push_constant(list, push.to_byte_array(), 128)
		rd.compute_list_dispatch(list, groups, 1, 1)
		rd.compute_list_end()
		if not push[29]:
			break
		push[25] = groups * slots
		push[28] = dest
		dest = slots + bank if dest == slots else slots
	rd.submit()
	rd.sync()
	var actual := rd.buffer_get_data(uniforms[1].get_ids()[0], 0, slots * 4).to_int32_array()
	var ok := actual == expected and rd.buffer_get_data(uniforms[0].get_ids()[0]).to_int32_array() == decayed
	if not ok:
		printerr("count=", count, " slots=", slots, " enabled=", enabled, " expected=", expected, " got=", actual)
	rd.free_rid(bindings)
	for uniform in uniforms:
		rd.free_rid(uniform.get_ids()[0])
	return ok

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	var path := ProjectSettings.globalize_path("res://").path_join("../../modules/meshoptimizer/cluster_shaders.h")
	var header := FileAccess.get_file_as_string(path.simplify_path())
	var source := RDShaderSource.new()
	var code := ""
	for section in ["common", "rank_rays"]:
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
	var ok := true
	for count in [1, 64, 255, 256, 257, 8193]:
		for slots in [1, 13, 16, 64]:
			if slots <= count:
				for enabled in [true, false]:
					ok = check(rd, shader, pipeline, count, slots, enabled) and ok
	rd.free_rid(pipeline)
	rd.free_rid(shader)
	rd.free()
	print("RAY PLAN PASS" if ok else "RAY PLAN FAIL")
	quit(0 if ok else 1)
