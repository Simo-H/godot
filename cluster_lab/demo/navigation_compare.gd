extends SceneTree
# Compare the printed digest with the same script on a reference engine.
# Exercise a partial final block, ties on polygon edges, points outside
# the region, both path optimization modes and a transformed snapshot.

func _initialize():
	run.call_deferred()

func run():
	var map := NavigationServer3D.map_create()
	NavigationServer3D.map_set_active(map, true)
	var region := NavigationServer3D.region_create()
	NavigationServer3D.region_set_map(region, map)
	var mesh := NavigationMesh.new()
	var vertices := PackedVector3Array()
	const W := 137
	const H := 100
	for z in H+1:
		for x in W+1:
			vertices.append(Vector3(x,0,z))
	mesh.vertices = vertices
	for z in H:
		for x in W:
			var a := z*(W+1)+x
			mesh.add_polygon(PackedInt32Array([a,a+1,a+W+2,a+W+1]))
	NavigationServer3D.region_set_navigation_mesh(region,mesh)
	var rng := RandomNumberGenerator.new()
	rng.seed = 2026
	var result := []
	var time := 0
	for offset in [Vector3.ZERO,Vector3(-63, 9, -24)]:
		NavigationServer3D.region_set_transform(region,Transform3D(Basis.IDENTITY,offset))
		var previous := NavigationServer3D.map_get_iteration_id(map)
		for frame in 120:
			await physics_frame
			if NavigationServer3D.map_get_iteration_id(map) != previous and NavigationServer3D.map_get_closest_point_owner(map,offset).is_valid() and is_equal_approx(NavigationServer3D.map_get_closest_point(map,offset).y,offset.y):
				break
		var start := Time.get_ticks_usec()
		if not is_equal_approx(NavigationServer3D.map_get_closest_point(map,offset).y,offset.y):
			printerr("Region update timed out")
			NavigationServer3D.free_rid(region)
			NavigationServer3D.free_rid(map)
			quit(1)
			return
		for i in 256:
			var a := Vector3(rng.randf_range(-10,145),rng.randf_range(-4,4),rng.randf_range(-10,113))
			var b := a+Vector3(rng.randf_range(-6,6),2,rng.randf_range(-6,6))
			if i % 5 == 0:
				a = a.round()
				b = b.round()
			var route := NavigationServer3D.map_get_path(map,a+offset,b+offset,i%2==0)
			if route.is_empty():
				printerr("Empty path ",i)
				NavigationServer3D.free_rid(region)
				NavigationServer3D.free_rid(map)
				quit(1)
				return
			result.append(route)
		time += Time.get_ticks_usec()-start
	var hash_context := HashingContext.new()
	hash_context.start(HashingContext.HASH_SHA256)
	hash_context.update(var_to_bytes(result))
	print("NAV paths=",result.size()," usec=",time," digest=",hash_context.finish().hex_encode())
	NavigationServer3D.free_rid(region)
	NavigationServer3D.free_rid(map)
	quit()
