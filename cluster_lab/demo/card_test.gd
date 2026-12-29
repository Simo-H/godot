extends Node
# Only the neutral receiver is inside the frustum. Color must come from
# the two textured reflectors behind the camera through an indirect ray.
const SIZE := Vector2i(480,270)
var gpu := ClusterRendererRD.new()
var coverage := "--probe-view" in OS.get_cmdline_user_args()
var divided := OS.get_cmdline_user_args().has("--divided")
var streamed := OS.get_cmdline_user_args().has("--streamed-cards")
var dynamic := streamed or OS.get_cmdline_user_args().has("--dynamic-cards")
var frame := 0
var red := -1
var blue := -1
var ready_to_render := false
var good := true

func panel(x: float, tint: Color) -> int:
	var side := BoxMesh.new()
	side.size = Vector3(4.8,6,0.1)
	var id := gpu.add_mesh(side,Transform3D(Basis.IDENTITY,Vector3(x,0,1.35)),Color.WHITE,tint*3.0 if divided else Color.BLACK,1)
	var albedo := Image.create_empty(16,16,false,Image.FORMAT_RGBA8)
	albedo.fill(tint)
	gpu.set_texture(id,albedo)
	return id

func upload_panel(id: int, x: float, tint: Color):
	var a := Vector3(x-2.4,-3,1.35)
	var b := Vector3(x+2.4,-3,1.35)
	var c := Vector3(x+2.4,3,1.35)
	var d := Vector3(x-2.4,3,1.35)
	var normals := PackedVector3Array()
	normals.resize(6)
	normals.fill(Vector3.FORWARD)
	var uv := PackedVector2Array()
	uv.resize(6)
	uv.fill(Vector2(0.25,0.25))
	if not gpu.upload_surface(id,PackedVector3Array([a,b,c,a,c,d]),normals,uv,null,0.0,0.0):
		good=false
		return
	if streamed:
		var image := Image.create(128,128,false,Image.FORMAT_RGBA8)
		# An 8x8 mark covers only 1/64 of its page. The tile average
		# alone cannot produce a strong color on the receiver.
		image.fill(Color.BLACK)
		image.fill_rect(Rect2i(28,28,8,8),tint)
		gpu.set_material(id,Color.WHITE,Color.BLACK,1)
		good=good and gpu.set_virtual_texture(id,image,16)
	else:
		gpu.set_material(id,Color.BLACK,tint*3.0,1)
	gpu.set_instance_enabled(id,true)

func _ready():
	if divided:
		gpu.set_features(7|16|32)
		var partition := BoxMesh.new()
		partition.size=Vector3(0.03,6,2.6)
		gpu.add_mesh(partition,Transform3D(Basis.IDENTITY,Vector3(0,0,-0.7)),Color.BLACK,Color.BLACK,1)
	var wall := BoxMesh.new()
	wall.size = Vector3(10,6,0.12)
	gpu.add_mesh(wall,Transform3D(Basis.IDENTITY,Vector3(0,0,-2)),Color.WHITE,Color.BLACK,1)
	if dynamic:
		gpu.set_features(3)
		red=gpu.add_surface_slot(1024)
		blue=gpu.add_surface_slot(1024)
	else:
		red = panel(-2.4,Color.RED)
		blue = panel(2.4,Color.BLUE)
	RenderingServer.call_on_render_thread(start)

func start():
	ready_to_render = gpu.initialize(SIZE)
	if not ready_to_render:
		finish.call_deferred(false)

func _process(_delta):
	frame += 1
	if frame <= 28:
		RenderingServer.call_on_render_thread(draw_frame.bind(frame))

func draw_frame(i: int):
	if not ready_to_render:
		return
	if streamed and i==1:
		# Retire this map before the renderer can poll its worker result.
		upload_panel(red,-2.4,Color.GREEN)
	if dynamic and i in [1,13]:
		# Same offsets and sizes, different owners. Check the first frame
		# after replacement so quarter-rate refresh cannot hide stale cards.
		upload_panel(red,-2.4,Color.RED if i==1 else Color.BLUE)
		upload_panel(blue,2.4,Color.BLUE if i==1 else Color.RED)
	elif i == 13:
		gpu.set_offset(red,Vector3(4.8,0,0))
		gpu.set_offset(blue,Vector3(-4.8,0,0))
	if coverage:
		gpu.set_features(7|32768|(16 if i>12 else 0))
	var out := gpu.render(Transform3D(Basis.IDENTITY,Vector3(0,0,1)),64,0.5,Vector3(0,0,0),Color.BLACK if divided else Color(12,12,12),3)
	if i in [12,28] or (dynamic and not streamed and i==13):
		var c := gpu.counters()
		var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
		var image := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,pixels)
		if coverage:
			var center := image.get_pixel(SIZE.x/2,SIZE.y/2)
			print("Probe view ",i," center=",center)
			good=good and (center.r-center.g if i==12 else center.g-center.r)>0.5
			if i==28:
				finish.call_deferred(good)
			return
		image.save_png("res://cards-%d.png" % i)
		var left := 0.0
		var right := 0.0
		for y in range(30,240,2):
			for x in range(25,175,2):
				var a := image.get_pixel(x,y)
				var b := image.get_pixel(479-x,y)
				left += a.r-a.b
				right += b.r-b.b
		print("frame=",i," workers=",c.slice(99,103)," uploads=",c[28]," cached texels=",c[19]," left red minus blue=",left," right=",right)
		var expected := 1 if i == 12 else -1
		good = good and left*expected>100 and right*expected< -100
		if streamed and i!=13:
			good=good and c[28]>=(2 if i==12 else 4) and c[96]==2 and c[99]>=2 and c[100]==1 and c[101]>0
		if dynamic:
			good=good and c[88]==4 and c[94]==512 and c[92]==12
		else:
			good=good and c[19]>4*36
		if divided:
			var near_left := 0.0
			var near_right := 0.0
			for y in range(35,235):
				for x in range(226,236):
					var l := image.get_pixel(x,y)
					var r := image.get_pixel(479-x,y)
					near_left+=l.r-l.b
					near_right+=r.r-r.b
			print("Partition GI red minus blue=",near_left," / ",near_right," reused=",c[48])
			good=good and near_left*expected>20 and near_right*expected< -20 and c[48]>0
		if i==28:
			finish.call_deferred(good)

func finish(ok: bool):
	print("CARD PASS" if ok else "CARD FAIL")
	get_tree().quit(0 if ok else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
