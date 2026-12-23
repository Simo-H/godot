extends Node
const SIZE := Vector2i(480,270)
var gpu := ClusterRendererRD.new()
var frame := 0
var running := false
var large_pool := "--large-pool" in OS.get_cmdline_user_args()
var small_pool := OS.get_cmdline_user_args().has("--small-pool")
var ok := true
var blocker := -1
var first := -1
var shadow := 0.0
var seen := 0
var cached_view := PackedByteArray()

func _ready():
	var floor_mesh := BoxMesh.new()
	floor_mesh.size=Vector3(120,0.2,120)
	gpu.add_mesh(floor_mesh,Transform3D(Basis.IDENTITY,Vector3(0,-0.1,0)),Color.WHITE,Color.BLACK,1)
	var box := BoxMesh.new()
	box.size=Vector3(2,0.2,2)
	blocker=gpu.add_mesh(box,Transform3D(Basis.IDENTITY,Vector3(0,2,0)),Color.RED,Color.BLACK,1)
	gpu.set_ray_only(blocker,true)
	var prop := BoxMesh.new()
	prop.size=Vector3(0.35,0.8,0.35)
	var prototype := gpu.add_mesh(prop,Transform3D.IDENTITY,Color(0.1,0.6,0.2),Color.BLACK,0.7)
	gpu.set_ray_only(prototype,true)
	gpu.set_offset(prototype,Vector3(90,0,0))
	var poses := []
	for j in 100:
		for i in 100:
			var point := Vector3(i-50,0.4,j-50)
			if point.length()<3:
				point.x+=80
			poses.append(Transform3D(Basis.IDENTITY,point))
	first=gpu.add_instances(prototype,poses)
	ok=first==3 and not gpu.set_shadow_capacity(3000)
	if large_pool:
		ok=ok and gpu.set_shadow_capacity(32768) and not gpu.set_shadow_capacity(65536)
	elif small_pool:
		ok=ok and gpu.set_shadow_capacity(1024)
	gpu.set_features(31)
	RenderingServer.call_on_render_thread(start)

func start():
	running=gpu.initialize(SIZE)
	if not running:
		finish.call_deferred(false)
	else:
		gpu.set_lights([{"type":1,"direction":Vector3.DOWN,"power":Color(2,2,2)}])

func _process(_delta):
	frame+=1
	if frame<=49:
		RenderingServer.call_on_render_thread(draw_frame.bind(frame))

func draw_frame(i: int):
	if not running:
		return
	if i==12:
		gpu.set_offset(blocker,Vector3(8,0,0))
	var camera := Transform3D(Basis.IDENTITY,Vector3(0,6,4)).looking_at(Vector3.ZERO)
	if i==15:
		camera.origin.x+=0.75
	if i==17:
		gpu.set_lights([{"type":1,"direction":Vector3(0.05,-1,0),"power":Color(2,2,2)}])
	if i==18:
		gpu.set_lights([{"type":1,"direction":Vector3.DOWN,"power":Color(2,2,2)}])
	if i>=22 and i<=30:
		camera=Transform3D(Basis.IDENTITY,Vector3(0,35,26)).looking_at(Vector3.ZERO)
	if i>=32 and i<=34:
		camera.origin.x+=0.75
		if i==32:
			gpu.set_offset(blocker,Vector3.ZERO)
		gpu.set_features(23 if i==33 else 31)
	if i>=35:
		gpu.set_features(63)
		if i in [35,36]:
			gpu.set_lights([{"type":1,"direction":Vector3.DOWN,"power":Color(2,2,2),"angular_size":0.0 if i==35 else 7.0},
				{"type":1,"direction":Vector3(0.4,-1,0.1),"power":Color(0.6,0.4,0.3)}])
		if i>=39 and i<44:
			camera.origin.x+=2.1
	if i==42:
		# Only the eighth map has power. Exercise noncontiguous light IDs.
		var lights := []
		for j in 8:
			lights.append({"type":0,"power":Color.BLACK})
			lights.append({"type":1,"direction":Vector3(0.1*j,-1,0),"power":Color.WHITE if j==7 else Color.BLACK})
		gpu.set_lights(lights)
	if i==44:
		gpu.set_lights([{"type":0,"power":Color(38,38,0),"position":Vector3(0,4,0),"range":14.0,"virtual_shadow":true},
			{"type":2,"power":Color(0,40,40),"position":Vector3(0,5,0),"direction":Vector3.DOWN,"cos_angle":0.7,"range":12.0,"virtual_shadow":true}])
	if i==46:
		gpu.set_offset(blocker,Vector3(7,0,0))
	if i>=48:
		camera=Transform3D(Basis.IDENTITY,Vector3(0,17 if i==48 else 64,4)).looking_at(Vector3.ZERO)
	var out := gpu.render(camera,60,0.4,Vector3.ZERO,Color.BLACK,2 if (i>30 and i<=36) or (i>=42 and i<=47) else 1)
	if i>=48:
		var stats := gpu.counters()
		print("distant frame=",i," gathers per level=",stats.slice(59,62))
		ok=ok and stats[60 if i==48 else 61]>0
		if i==49:
			finish.call_deferred(ok)
		return
	if i>=44:
		var stats := gpu.counters()
		var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
		# Red and blue isolate the point and spot contributions.
		var sample := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,pixels).get_pixel(240,135)
		var green := sample.g
		ok=ok and (sample.r>0.6)==(i>=46) and (sample.b>0.6)==(i>=46)
		print("local frame=",i," omni=",stats[62]," spot=",stats[63]," cached=",stats[51]," green=",green)
		ok=ok and stats[62]>0 and stats[63]>0
		if i==45:
			shadow=green
			ok=ok and stats[51]>0
		if i==46:
			ok=ok and stats[51]>0 and stats[52]>0
		if i==47:
			ok=ok and green>shadow+0.2
		return
	if i>=42:
		var stats := gpu.counters()
		print("frame=",i," eighth light samples=",stats[56]," requested=",stats[42]," fallback=",stats[44])
		ok=ok and stats[56]>0 and stats[56]==stats[43] and stats[42]>2048 and stats[51]+stats[52]==mini(stats[68],stats[42])
		if small_pool:
			ok=ok and stats[68]==1024 and stats[44]>1000
		else:
			ok=ok and stats[68]==(32768 if large_pool else 4096) and stats[44]<1000
		var paid := mini(stats[68],stats[42])
		print("Shadow workgroups ",stats.slice(139,142)," pages=",paid)
		ok=ok and stats[140]==(paid+63)/64 and stats[141]==paid*4
		if i==43:
			ok=ok and stats[51]>0
		return
	if i>=35:
		var stats := gpu.counters()
		print("frame=",i," secondary=",stats[56]," penumbra=",stats[57]," updated=",stats[53]," retained=",stats[54]," gathered=",stats[55]," levels=",stats.slice(59,62))
		ok=ok and stats[56]>0 and (stats[57]>0)==(i>=36)
		if i in [35,36]:
			var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
			if i==35:
				cached_view=pixels
			else:
				ok=ok and cached_view!=pixels and stats[51]>0
		if i>=37:
			ok=ok and stats[53]+stats[54]==6144 and stats[55]>0
			if i==37:
				ok=ok and stats[53]==6144
			elif i==39:
				ok=ok and stats[53]>768 and stats[54]>0
			else:
				ok=ok and stats[53]>=384 and stats[53]<=1536
		return
	if i>30:
		if i in [32,34]:
			var pixels := RenderingServer.get_rendering_device().texture_get_data(out,0)
			var stats := gpu.counters()
			if i==32:
				cached_view=pixels
				ok=ok and stats[51]>0 and stats[52]>0
			else:
				print("Reprojected direct light matches cold render: ",pixels==cached_view)
				ok=ok and stats[51]==0 and stats[52]>0 and pixels==cached_view
		return
	if i not in [1,10,12,15,17,20,22,30]:
		return
	var c := gpu.counters()
	var data := RenderingServer.get_rendering_device().texture_get_data(out,0)
	var image := Image.create_from_data(SIZE.x,SIZE.y,false,Image.FORMAT_RGBA8,data)
	var center := image.get_pixel(240,135)
	print("frame=",i," instances=",c[49]," BLAS=",c[50]," visible=",c[41]," pages=",c[42]," samples=",c[43]," fallback=",c[44]," probes=",c[45]," rays=",c[46]," refined=",c[47]," reused=",c[48]," cached=",c[51]," traced=",c[52]," center=",center)
	ok=ok and c[49]==10000 and c[50]==3 and c[41]>0 and c[41]<10000 and c[42]>0 and c[43]>0 and c[45]>0 and c[47]>0 and c[48]>0
	ok=ok and c[51]+c[52]==mini(c[68],c[42])
	if i in [1,17,22]:
		ok=ok and c[51]==0
	if i in [10,20,30]:
		ok=ok and c[52]==0
	if i in [12,15]:
		ok=ok and c[51]>0 and c[52]>0
	if i==10:
		shadow=center.g
		seen=c[41]
	if i==20:
		ok=ok and center.g>shadow+0.15
	if i==30:
		image.save_png("res://world.png")
		ok=ok and c[41]>seen

func finish(success: bool):
	print("WORLD PASS" if success else "WORLD FAIL")
	get_tree().quit(0 if success else 1)

func _exit_tree():
	RenderingServer.call_on_render_thread(gpu.release)
