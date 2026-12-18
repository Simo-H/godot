extends Node
## Optional project autoload. Install once to discover each new scene after its camera becomes active.
const Layer = preload("res://addons/cluster_renderer/cluster_layer.gd")

func _ready():
	if not ClassDB.class_exists("ClusterRendererRD") or not RenderingServer.get_rendering_device():
		set_process(false)
		return
	get_tree().scene_changed.connect(_on_scene_changed)
	set_process(true)

func _on_scene_changed():
	set_process(true)

func _process(_delta):
	var scene := get_tree().current_scene
	if not scene or not scene.get_viewport().get_camera_3d():
		return
	set_process(false)
	if scene.is_in_group("cluster_exclude") or scene is Layer:
		return
	for node in scene.find_children("*","Node3D",true,false):
		if node is Layer:
			return
	var layer := Layer.new()
	layer.name="AutomaticClusterRenderer"
	layer.automatic_scene=true
	layer.batch_rigid_meshes=true
	layer.share_shadows=true
	layer.virtual_sun_shadows=true
	layer.virtual_local_shadows=true
	layer.world_radiance=true
	layer.light_multiplier=1.0
	scene.add_child(layer)
