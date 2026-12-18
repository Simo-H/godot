extends Node3D
var frame := 0
var time := 0.0
var passed := true
var testing := OS.get_cmdline_user_args().has("--test")

var fallback := OS.get_cmdline_user_args().has("--fallback")
var shared := OS.get_cmdline_user_args().has("--shared")
func _ready():
	if shared or not testing:
		$Cluster.ray_sources.append($NormalBox)
		$Cluster.share_shadows=true
		$Cluster.adaptive_probes=true
		$Cluster.inspect_frame=testing
	if fallback:
		$Environment.compositor=Compositor.new()

func _process(delta):
	time += delta
	frame += 1
	if not testing:
		$NormalBox.position = Vector3(1.6*sin(time),0,1.6*cos(time))
		$Cluster/Sphere.position.x = 0.25*sin(time*0.6)
		return
	if frame in [12,24,36,48]:
		var image := get_viewport().get_texture().get_image()
		var c := image.get_pixel(image.get_width()/2,image.get_height()/2)
		var active: bool = $Cluster.has_method("is_rendering") and $Cluster.is_rendering()
		var native: bool = $Cluster.has_method("is_native") and $Cluster.is_native()
		passed=passed and (native!=fallback)
		var hidden: bool = $Cluster/Sphere.layers==0
		if shared:
			var stats: PackedInt32Array=$Cluster.last_stats
			hidden=$Cluster/Sphere.cast_shadow==GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY
			passed=passed and $NormalBox.layers!=0 and stats.size()>=51 and stats[50]==3 and stats[48]>0
		print("frame=",frame," native=",native," active=",active," center=",c)
		if frame==12:
			passed = passed and active and c.r>c.b
			$NormalBox.position.z = -1.6
		if frame==24:
			passed = passed and active and c.b>c.r+0.12
			image.save_png("res://scene-depth.png")
			$Cluster/Sphere.rotation.y = 0.5
		if frame==36:
			passed = passed and active and hidden and c.b>c.r+0.12
			$Cluster/Sphere.rotation.y = 0
			$NormalBox.position.z = 1.6
		if frame==48:
			passed = passed and active and c.r>c.b and hidden
			print("SCENE PASS" if passed else "SCENE FAIL")
			get_tree().quit(0 if passed else 1)
func _input(event):
	if event.is_action_pressed("ui_cancel"):
		get_tree().quit()
