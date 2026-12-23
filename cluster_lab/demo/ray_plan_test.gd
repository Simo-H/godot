extends SceneTree

# Compare production GPU selection and counter decay to a full CPU sort.
func check(rd: RenderingDevice, shader: RID, pipeline: RID, count: int, slots: int, enabled: bool, scenario: int) -> bool:
	var scores := PackedInt32Array()
	var decayed := PackedInt32Array()
	var schedule := PackedInt32Array()
	var expected := PackedInt32Array()
	var bank := ceili(count / 256.0) * slots * 4
	var first_bank := 2 * slots + count
	var capacity := 65536 if scenario == 0 else 64 * slots
	schedule.resize(first_bank + (2 * bank if count > 256 else 0))
	expected.resize(slots)
	for i in slots:
		if i % 3 != 0 and scenario < 2:
			schedule[i] = count - i
			schedule[slots + i] = i * 64
	if scenario in [2, 3, 4]:
		# Two 64-face islands leave two holes. Scenarios 3 and 4 need compaction.
		schedule[0] = 1
		schedule[1] = 2
		schedule[slots + 1] = 128
	if scenario == 4:
		schedule[2] = 3
		schedule[slots + 2] = 320
	var prior := schedule.slice(0, slots)
	var hot: Array[int] = []
	var weights := PackedInt64Array()
	for i in count:
		var hits := (i * 13 + 7) % 29
		if i == 1:
			hits = 2147483647
		var eligible := i % 5 != 2
		var size := 1 + (i * 29) % 63
		if scenario == 1 and i < count - slots:
			size = 1 + (i * 37) % 192
		if scenario == 5:
			# The first winner leaves 10 triangles. Only the runner-up
			# beyond the slot count fits, including in a multi-group merge.
			eligible = true
			hits = count - i
			size = capacity - 10 if i == 0 else (10 if i == slots else 32)
		elif scenario >= 2:
			eligible = true
			if scenario == 4:
				hits = maxi(0, 4 - i)
				size = 192 if i == 3 else 64
			else:
				hits = 4 - i
				size = [64, 64, 64 if scenario == 2 else 128, 1][i]
		schedule[2 * slots + i] = size
		scores.append(-2147483648 + hits if eligible else hits)
		decayed.append(-2147483648 + (hits >> 1) if eligible else 0)
		weights.append(hits + ((hits >> 2) if prior.has(i + 1) else 0))
		if enabled and eligible and hits > 0:
			hot.append(i + 1)
	var better := func(a, b):
		return a < b if weights[a - 1] == weights[b - 1] else weights[a - 1] > weights[b - 1]
	# Independently sort each bank and retain two candidates per lease.
	var bank_ids := PackedInt32Array()
	bank_ids.resize(count)
	for id in hot:
		bank_ids[id - 1] = id
	while bank_ids.size() > 256:
		var reduced := PackedInt32Array()
		for start in range(0, bank_ids.size(), 256):
			var group: Array[int] = []
			for id in bank_ids.slice(start, start + 256):
				if id:
					group.append(id)
			group.sort_custom(better)
			group.resize(2 * slots)
			reduced.append_array(PackedInt32Array(group))
		bank_ids = reduced
	var shortlist: Array[int] = []
	for id in bank_ids:
		if id:
			shortlist.append(id)
	shortlist.sort_custom(better)
	var available := capacity
	hot.clear()
	for id in shortlist:
		if hot.size() == slots:
			break
		var size := schedule[2 * slots + id - 1]
		if size <= available:
			hot.append(id)
			available -= size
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
	push[30] = capacity
	var dest := first_bank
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
		push[25] = groups * slots * 2
		push[28] = dest
		dest = first_bank + bank if dest == first_bank else first_bank
	rd.submit()
	rd.sync()
	var plan := rd.buffer_get_data(uniforms[1].get_ids()[0], 0, slots * 8).to_int32_array()
	var actual := plan.slice(0, slots)
	var offsets := plan.slice(slots)
	var ok := actual == expected and rd.buffer_get_data(uniforms[0].get_ids()[0]).to_int32_array() == decayed
	var used := PackedByteArray()
	used.resize(capacity)
	for i in slots:
		if not actual[i]:
			ok = ok and offsets[i] == 0
			continue
		var end := offsets[i] + schedule[2 * slots + actual[i] - 1]
		if offsets[i] < 0 or end > capacity:
			ok = false
			continue
		for face in range(offsets[i], end):
			ok = ok and used[face] == 0
			used[face] = 1
	if scenario == 5:
		ok = ok and actual[0] == 1 and actual[1] == slots + 1 and offsets[1] == capacity - 10
	if scenario == 2:
		ok = ok and offsets[1] == 128
	if scenario == 3:
		ok = ok and offsets == PackedInt32Array([0, 64, 128, 0])
	if scenario == 4:
		# Only slot 1 must move. A full repack would also evict slot 2.
		ok = ok and offsets == PackedInt32Array([0, 64, 320, 128, 0, 0])
	if not ok:
		printerr("scenario=", scenario, " offsets=", offsets, " count=", count, " slots=", slots, " enabled=", enabled, " expected=", expected, " got=", actual)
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
					for scenario in [0, 1]:
						ok = check(rd, shader, pipeline, count, slots, enabled, scenario) and ok
	for count in [65, 257, 8193]:
		ok = check(rd, shader, pipeline, count, 64, true, 5) and ok
	for scenario in [2, 3]:
		ok = check(rd, shader, pipeline, 4, 4, true, scenario) and ok
	ok = check(rd, shader, pipeline, 6, 6, true, 4) and ok
	rd.free_rid(pipeline)
	rd.free_rid(shader)
	rd.free()
	print("RAY PLAN PASS" if ok else "RAY PLAN FAIL")
	quit(0 if ok else 1)
