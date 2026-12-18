extends TextureRect

# Use the editor build with its glTF import module.
var archive_path := ""
var layer_info := []
var renderer := ClusterRendererRD.new()
var display := Texture2DRD.new()
var testing := OS.get_cmdline_user_args().has("--test")
var frame := 0
var warmup := 14 if OS.get_cmdline_user_args().has("--disk") else 0
var time := 0.0
var input_triangles := 0
var ready_to_render := false
var near_count := 0
var largest := 0
var instances := 0
var center := Vector3.ZERO
var radius := 0.0
var tolerance := 0.75
const SIZE := Vector2i(960,540)

func _ready():
	size = SIZE
	texture = display
	expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	var args := OS.get_cmdline_user_args()
	renderer.set_out_of_core(args.has("--disk"))
	var path := ProjectSettings.globalize_path("res://../warehouse.glb")
	if args.size() and args[0].get_extension().to_lower()=="glb":
		path = args[0]
	if args.has("--disk") and args.has("--cache"):
		var digest := FileAccess.get_sha256(path)
		if digest.is_empty():
			get_tree().quit(1)
			return
		archive_path = "user://warehouse-v3-"+digest+".crg"
		if restore():
			print("Restored archive without glTF import ",archive_path)
			launch(path)
			return
		if args.has("--require-cache"):
			get_tree().quit(1)
			return
	var doc := GLTFDocument.new()
	var state := GLTFState.new()
	if doc.append_from_file(path,state) != OK:
		get_tree().quit(1)
		return
	var root := doc.generate_scene(state)
	add_child(root)
	var bounds := AABB()
	var textures := {}
	var items := root.find_children("*","MeshInstance3D",true,false)
	if root is MeshInstance3D:
		items.append(root)
	for item in items:
		var mesh: Mesh = item.mesh
		var xf: Transform3D = item.global_transform
		for surface in mesh.get_surface_count():
			if mesh.surface_get_primitive_type(surface) != Mesh.PRIMITIVE_TRIANGLES:
				continue
			var arrays := mesh.surface_get_arrays(surface)
			var subset := ArrayMesh.new()
			subset.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
			var count: int = arrays[Mesh.ARRAY_INDEX].size() if arrays[Mesh.ARRAY_INDEX] != null else arrays[Mesh.ARRAY_VERTEX].size()
			var mat := (item as MeshInstance3D).get_active_material(surface) as BaseMaterial3D
			var tint := mat.albedo_color.srgb_to_linear() if mat else Color(0.68,0.60,0.47)
			var id := renderer.add_mesh(subset,xf,tint,Color.BLACK,0.84)
			var texture_id := -1
			if id >= 0 and mat and mat.albedo_texture:
				if not textures.has(mat.albedo_texture):
					textures[mat.albedo_texture] = mat.albedo_texture.get_image()
				texture_id = textures.keys().find(mat.albedo_texture)
				apply_texture(id,textures[mat.albedo_texture])
			if id < 0:
				continue
			layer_info.append([tint,texture_id])
			input_triangles += int(count/3.0)
			bounds = bounds.merge(xf*subset.get_aabb()) if instances>0 else xf*subset.get_aabb()
			instances += 1
	remove_child(root)
	root.free()
	if instances == 0:
		get_tree().quit(2)
		return
	center = bounds.get_center()
	radius = bounds.size.length()*0.5
	var ground := BoxMesh.new()
	ground.size = Vector3(6*radius,0.1,6*radius)
	renderer.add_mesh(ground,Transform3D(Basis.IDENTITY,Vector3(center.x,bounds.position.y-0.06,center.z)),Color(0.27,0.31,0.37),Color.BLACK,0.56)
	print("Asset=",path.get_file()," textures=",textures.size()," surfaces=",instances," input triangles=",input_triangles," radius=",radius)
	if not archive_path.is_empty() and renderer.save_archive(archive_path):
		var encoded := []
		for img in textures.values():
			encoded.append(img.save_png_to_buffer())
		var manifest := FileAccess.open(archive_path+".meta",FileAccess.WRITE)
		if manifest:
			manifest.store_var([center,radius,input_triangles,layer_info,encoded])
			manifest.close()
			print("Saved archive ",archive_path)
	launch(path)

func apply_texture(id: int, img: Image):
	if archive_path.is_empty() or not renderer.set_virtual_texture(id,img,128):
		renderer.set_texture(id,img)

func restore() -> bool:
	if not FileAccess.file_exists(archive_path+".meta"):
		return false
	var manifest := FileAccess.open(archive_path+".meta",FileAccess.READ)
	if not manifest:
		return false
	var info = manifest.get_var(false)
	if not info is Array or info.size()!=5:
		return false
	var textures := []
	for png in info[4]:
		var img := Image.new()
		if img.load_png_from_buffer(png)!=OK:
			return false
		textures.append(img)
	if not renderer.load_archive(archive_path):
		return false
	center=info[0]
	radius=info[1]
	input_triangles=info[2]
	layer_info=info[3]
	instances=layer_info.size()
	for i in instances:
		renderer.set_material(i,layer_info[i][0],Color.BLACK,0.84)
		var index: int = layer_info[i][1]
		if index>=0:
			apply_texture(i,textures[index])
	renderer.set_material(instances,Color(0.27,0.31,0.37),Color.BLACK,0.56)
	return true

func launch(path: String):
	DisplayServer.window_set_title("ClusterRendererRD   |   "+path.get_file()+"   |   Space toggles detail   Esc exits")
	RenderingServer.call_on_render_thread(start)

func start():
	ready_to_render = renderer.initialize(SIZE)
	if not ready_to_render:
		finish.call_deferred(false)

func _process(delta):
	time += delta
	frame += 1
	if testing and frame > 18+warmup:
		return
	var angle := 0.61 if testing else time*0.19
	var distance := 2.05
	var error := tolerance
	if testing:
		error = 0.01 if frame < 8+warmup else 0.75
		if frame > 14+warmup:
			distance = 18.0
	var eye := center + Vector3(sin(angle),0.47,cos(angle))*radius*distance
	var camera := Transform3D(Basis.IDENTITY,eye).looking_at(center)
	var light := center+Vector3(0.45,1.6,0.82)*radius
	RenderingServer.call_on_render_thread(draw_asset.bind(frame,camera,error,light))

func draw_asset(index: int, camera: Transform3D, error: float, light: Vector3):
	if not ready_to_render:
		return
	var out := renderer.render(camera,46.0,error,light,Color(3.5,3.2,2.9)*radius*radius,1)
	if index == 1:
		display.texture_rd_rid = out
	index -= warmup
	if testing and index in [6,12,18]:
		var stats := renderer.counters()
		var count := int(stats[0]/3.0)
		print("mip uploads=",stats[32]," highest=",stats[33]," temporal=",stats[34]," texture uploads=",stats[28]," replacements=",stats[29]," disk reads=",stats[24]," ray triangles=",stats[25]," source=",stats[26]," archive bytes=",stats[27])
		print("frame=",index+warmup," triangles=",count," pages=",stats[4]," occluded=",stats[8]," tiny=",stats[9]," resident=",stats[20]," diffuse hits=",stats[6]," reflection hits=",stats[7])
		if index == 6:
			largest = count
		if index == 12:
			near_count = count
			var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
			var img := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,pixels)
			var name_out := "res://rt-asset-disk.png" if stats[27]>0 else "res://rt-asset.png"
			if img.save_png(name_out) != OK:
				finish.call_deferred(false)
		if index == 18:
			var disk_ok := warmup==0 or (stats[24]>0 and stats[25]<stats[26] and stats[27]>0)
			finish.call_deferred((archive_path.is_empty() or stats[28]>0) and largest >= near_count and near_count > count and count>0 and stats[6]>0 and disk_ok)

func finish(ok: bool):
	print("ASSET PASS" if ok else "ASSET FAIL")
	get_tree().quit(0 if ok else 3)

func _input(event):
	if event is InputEventKey and event.pressed:
		if event.keycode == KEY_ESCAPE:
			get_tree().quit()
		if event.keycode == KEY_SPACE:
			tolerance = 0.01 if tolerance > 0.5 else 0.75

func _exit_tree():
	display.texture_rd_rid = RID()
	RenderingServer.call_on_render_thread(renderer.release)
