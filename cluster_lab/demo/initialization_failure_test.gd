extends SceneTree

# Negative test. Expect two GLSL compile failures. Neither path may keep
# resources after failing, even before the caller requests release().
var gpu := ClusterRendererRD.new()

func _initialize() -> void:
	gpu.add_mesh(BoxMesh.new(), Transform3D.IDENTITY, Color.WHITE, Color.BLACK, 1.0)
	RenderingServer.call_on_render_thread(test)

func test() -> void:
	var ok := true
	for stepped in [false, true]:
		ok = ok and gpu.set_ray_shader(0, "radiance = missing_variable;")
		if stepped:
			var status := 0
			for i in 10:
				status = gpu.initialize_step(Vector2i(128, 128))
				if status != 0:
					break
			ok = ok and status == -1
		else:
			ok = ok and not gpu.initialize(Vector2i(128, 128))
		ok = ok and gpu.set_ray_shader(0, "")
		gpu.release()
	ok = ok and gpu.initialize(Vector2i(128, 128))
	gpu.release()
	print("CLEANUP PASS" if ok else "CLEANUP FAIL")
	quit.call_deferred(0 if ok else 1)
