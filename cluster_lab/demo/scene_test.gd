extends Node3D
var frame := 0
var time := 0.0
var passed := true
var testing := OS.get_cmdline_user_args().has("--test")

var fallback := OS.get_cmdline_user_args().has("--fallback")
func _ready():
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
		print("frame=",frame," native=",native," active=",active," center=",c)
		if frame==12:
			passed = passed and active and c.r>c.b
			$NormalBox.position.z = -1.6
		if frame==24:
			passed = passed and active and c.b>c.r+0.12
			image.save_png("res://scene-depth.png")
			$Cluster/Sphere.rotation.y = 0.5
		if frame==36:
			passed = passed and active and $Cluster/Sphere.layers==0 and c.b>c.r+0.12
			$Cluster/Sphere.rotation.y = 0
			$NormalBox.position.z = 1.6
		if frame==48:
			passed = passed and active and c.r>c.b and $Cluster/Sphere.layers==0
			print("SCENE PASS" if passed else "SCENE FAIL")
			get_tree().quit(0 if passed else 1)
func _input(event):
	if event.is_action_pressed("ui_cancel"):
		get_tree().quit()
