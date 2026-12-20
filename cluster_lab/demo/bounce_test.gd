extends Node

# A red emitter is coplanar with the receiver above the frustum. The camera sees a white wall
# opposite a second white reflector. Compare the very first GI frame,
# before either renderer can draw on previous-frame radiance.
const SIZE := Vector2i(320,180)

func _ready():
	RenderingServer.call_on_render_thread(compare)

func sample_wall(enhanced: bool) -> Vector3:
	var gpu := ClusterRendererRD.new()
	gpu.set_features(128 if enhanced else 0)
	var wall := BoxMesh.new()
	wall.size=Vector3(12,3,0.1)
	wall.subdivide_width=8
	wall.subdivide_height=6
	for z in [-2.0,2.0]:
		gpu.add_mesh(wall,Transform3D(Basis.IDENTITY,Vector3(0,0,z)),Color.WHITE,Color.BLACK,1.0)
	var source := BoxMesh.new()
	source.size=Vector3(10,3,0.1)
	gpu.add_mesh(source,Transform3D(Basis.IDENTITY,Vector3(0,3.1,-2)),Color.BLACK,Color(6,0,0),1.0)
	if not gpu.initialize(SIZE):
		return Vector3.ZERO
	var output := gpu.render(Transform3D.IDENTITY,60,0.5,Vector3.ZERO,Color.BLACK,3)
	var counters := gpu.counters()
	var bytes := RenderingServer.get_rendering_device().texture_get_data(output,0)
	var image := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,bytes)
	var sum := Vector3.ZERO
	for y in range(80,150):
		for x in range(40,280):
			var pixel := image.get_pixel(x,y)
			sum+=Vector3(pixel.r,pixel.g,pixel.b)
	gpu.release()
	return Vector3(sum.x/16800.0,sum.y/16800.0,counters[5])

func compare():
	var baseline := sample_wall(false)
	var enhanced := sample_wall(true)
	print("GI mean red, green, card updates: ",baseline," -> ",enhanced)
	var ok := enhanced.z==baseline.z*2 and baseline.z>0 and enhanced.x-enhanced.y>baseline.x-baseline.y+0.01
	print("BOUNCE PASS" if ok else "BOUNCE FAIL")
	get_tree().quit.call_deferred(0 if ok else 1)
