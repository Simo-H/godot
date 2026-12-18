extends Node3D
var frame := 0
var box := MeshInstance3D.new()
var ok := true

func _ready():
	box.mesh=BoxMesh.new()
	add_child(box)
	add_child(DirectionalLight3D.new())
	# Simulate an autoload starting before the camera.
	add_child(preload("res://addons/cluster_renderer/automatic_renderer.gd").new())

func _process(_delta):
	frame+=1
	if frame==3:
		ok=not has_node("AutomaticClusterRenderer")
		var camera := Camera3D.new()
		camera.position.z=3
		add_child(camera)
	if frame==24:
		var layer := get_node_or_null("AutomaticClusterRenderer")
		ok=ok and layer!=null and layer.is_native() and layer.discovered_meshes==1 and layer.discovered_lights==1
		ok=ok and box.cast_shadow==GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY
		if layer:
			layer.queue_free()
	if frame==27:
		ok=ok and box.cast_shadow==GeometryInstance3D.SHADOW_CASTING_SETTING_ON and not get_viewport().get_camera_3d().compositor
		print("AUTOMATIC PASS" if ok else "AUTOMATIC FAIL")
		get_tree().quit(0 if ok else 1)
