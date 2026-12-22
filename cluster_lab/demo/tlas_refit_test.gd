extends SceneTree

# Queue the entire sequence before submission. Each build must keep its own
# update decision, even when subsequent builds reuse the same TLAS.
const QUERY := """
#version 460
#extension GL_EXT_ray_query : require
layout(local_size_x=1) in;
layout(binding=0) uniform accelerationStructureEXT scene;
layout(std430,binding=1) buffer Results { uint hits[]; };
layout(push_constant,std430) uniform Step { uint index; } step_data;
void main() {
	rayQueryEXT q;
	rayQueryInitializeEXT(q, scene, gl_RayFlagsOpaqueEXT, 255, vec3(0,0,2), 0.01, vec3(0,0,-1), 8.0);
	while(rayQueryProceedEXT(q)) {}
	hits[step_data.index] = rayQueryGetIntersectionTypeEXT(q,true)==gl_RayQueryCommittedIntersectionNoneEXT
		? 0u : rayQueryGetIntersectionInstanceCustomIndexEXT(q,true);
}
"""

func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	var rd := RenderingServer.create_local_rendering_device()
	if rd == null or not rd.has_feature(RenderingDevice.SUPPORTS_RAY_QUERY):
		printerr("Requires hardware ray queries")
		if rd != null:
			rd.free()
		quit(1)
		return
	var source := RDShaderSource.new()
	source.source_compute = QUERY
	var binary := rd.shader_compile_spirv_from_source(source)
	if not binary.compile_error_compute.is_empty():
		printerr(binary.compile_error_compute)
		rd.free()
		quit(1)
		return
	var shader := rd.shader_create_from_spirv(binary)
	var pipeline := rd.compute_pipeline_create(shader)
	var flags := RenderingDevice.BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT
	var vertices := PackedFloat32Array([-1,-1,0, 1,-1,0, 0,1,0]).to_byte_array()
	var vb := rd.vertex_buffer_create(vertices.size(), vertices, flags)
	var ib := rd.index_buffer_create(3, RenderingDevice.INDEX_BUFFER_FORMAT_UINT32, PackedInt32Array([0,1,2]).to_byte_array(), false, flags)
	var geometry := RDAccelerationStructureGeometry.new()
	geometry.vertex_buffer = vb
	geometry.vertex_format = RenderingDevice.DATA_FORMAT_R32G32B32_SFLOAT
	geometry.vertex_stride = 12
	geometry.vertex_count = 3
	geometry.index_buffer = ib
	geometry.index_count = 3
	var first := rd.blas_create([geometry], 0)
	var second := rd.blas_create([geometry], 0)
	var ok := rd.blas_build(first) == OK and rd.blas_build(second) == OK
	if "--timing" in OS.get_cmdline_user_args():
		ok = ok and measure(rd, first)
		for resource in [second, first, ib, vb, pipeline, shader]:
			rd.free_rid(resource)
		rd.free()
		print("TLAS TIMING PASS" if ok else "TLAS TIMING FAIL")
		quit(0 if ok else 1)
		return
	var expected := PackedInt32Array([11, 0, 0, 13, 23, 23, 0, 23, 11])
	for mode in [0, RenderingDevice.ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT]:
		var results := rd.storage_buffer_create(expected.size() * 4)
		var world := rd.tlas_create(2, mode)
		var scene := RDUniform.new()
		scene.uniform_type = RenderingDevice.UNIFORM_TYPE_ACCELERATION_STRUCTURE
		scene.add_id(world)
		var output := RDUniform.new()
		output.binding = 1
		output.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		output.add_id(results)
		var bindings := rd.uniform_set_create([scene, output], shader, 0)
		var a := RDAccelerationStructureInstance.new()
		var b := RDAccelerationStructureInstance.new()
		a.id = 11
		a.blas = first
		b.id = 23
		var instances: Array[RDAccelerationStructureInstance] = [a, b]
		for i in expected.size():
			match i:
				1: a.mask = 0
				2:
					a.mask = 255
					a.transform = Transform3D(Basis.IDENTITY, Vector3(5,0,0))
				3:
					a.transform = Transform3D.IDENTITY
					a.blas = second
					a.id = 13
				4:
					a.mask = 0
					b.blas = first
				5: a.blas = RID()
				6: b.mask = 0
				7:
					b.mask = 255
					instances = [b]
				8:
					a.blas = first
					a.id = 11
					a.mask = 255
					instances = [a]
			if rd.tlas_build(world, instances) != OK:
				ok = false
				break
			var list := rd.compute_list_begin()
			rd.compute_list_bind_compute_pipeline(list, pipeline)
			rd.compute_list_bind_uniform_set(list, bindings, 0)
			rd.compute_list_set_push_constant(list, PackedInt32Array([i]).to_byte_array(), 4)
			rd.compute_list_dispatch(list, 1, 1, 1)
			rd.compute_list_end()
		rd.submit()
		rd.sync()
		var actual := rd.buffer_get_data(results).to_int32_array()
		print("TLAS mode=", mode, " hits=", actual)
		ok = ok and actual == expected
		rd.free_rid(bindings)
		rd.free_rid(world)
		rd.free_rid(results)
	for resource in [second, first, ib, vb, pipeline, shader]:
		rd.free_rid(resource)
	rd.free()
	print("TLAS REFIT PASS" if ok else "TLAS REFIT FAIL")
	quit(0 if ok else 1)

func measure(rd: RenderingDevice, first: RID) -> bool:
	rd.submit()
	rd.sync()
	var ok := true
	var instances: Array[RDAccelerationStructureInstance] = []
	for i in 4096:
		var instance := RDAccelerationStructureInstance.new()
		instance.blas = first
		instance.id = i
		instances.append(instance)
	for mode in [0, 1, 1, 0]:
		var world := rd.tlas_create(instances.size(), RenderingDevice.ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT if mode else 0)
		var samples := PackedFloat64Array()
		for step in 55:
			for i in instances.size():
				var position := Vector3((i % 64) * 3.0, floori(i / 64.0) * 3.0, sin(0.2 * step + i))
				instances[i].transform = Transform3D(Basis.IDENTITY, position)
			rd.capture_timestamp("start")
			if rd.tlas_build(world, instances) != OK:
				ok = false
				break
			rd.capture_timestamp("end")
			rd.submit()
			rd.sync()
			if step >= 7:
				for k in range(1, rd.get_captured_timestamps_count()):
					if rd.get_captured_timestamp_name(k) == "end" and rd.get_captured_timestamp_name(k-1) == "start":
						samples.append((rd.get_captured_timestamp_gpu_time(k)-rd.get_captured_timestamp_gpu_time(k-1))/1000.0)
		samples.sort()
		if samples.size() != 48:
			print("Timing samples unavailable ", samples.size())
			ok = false
		else:
			print("GPU time mode=", mode, " count=", samples.size(), " median_us=", (samples[23]+samples[24])*0.5, " p95_us=", samples[45], " min_us=", samples[0])
			ok = ok and samples[0] > 0
		rd.free_rid(world)
	return ok
