extends Node3D
## Attach to a Node3D containing opaque MeshInstance3D children.
## Explicit targets may also be assigned from elsewhere in this viewport.
@export var targets: Array[MeshInstance3D] = []
## Discover meshes and lights at startup in this viewport. Exclude nodes with the cluster_exclude group.
@export var automatic_scene := false
@export var geometry_root: Node3D
@export var static_bodies_only := false
@export_enum("256:256","512:512","1024:1024","2048:2048","4096:4096","8192:8192","16384:16384","32768:32768") var shadow_pages := 4096
var discovered_meshes := 0
var discovered_lights := 0
## These stay visible in Forward+ and join the cluster ray scene.
@export var ray_sources: Array[MeshInstance3D] = []
## Preserve original geometry in Godot's shadow pass while clustered.
@export var share_shadows := false
@export var batch_rigid_meshes := false
## Spare copies per eligible rigid batch, capped at 256 slots per layer.
@export_range(0,64) var spare_instances := 4
var refined_ray_faces := 0
var scene_builds := 0
var slot_activations := 0
var forward_fallbacks := 0
## Keep unsupported runtime additions in Forward+ when disabled.
@export var rebuild_on_unsupported := true
var _free_slots := {}
var _live_slots := {}
var _slot_changes := {}
@export var gpu_hierarchy := false
@export var animation_margin := 3.0
@export_range(0,256,1,"or_greater") var dynamic_surfaces := 0
@export_range(128,65536,64) var dynamic_slot_triangles := 1024
@export_range(1,3000000) var live_triangle_budget := 1000000
@export_range(1,64) var max_edge_splits := 8
## Retain idle output capacity and the texture pool for recurring bursts.
@export_range(0,600) var retention_frames := 0
var _waiting_slots := {}
var _slots_changed := false
var _slot_faces := 1024
var _control_used := 0
var _control_budget := 0
var _retired_slots := {}
var _warm_materials := {}
var _primitive_arrays := {}
## Sample Vulkan heap budgets and reduce cache sizes under pressure.
@export var adaptive_residency := true
## Keep the small residency profile even on devices without heap telemetry.
@export var low_memory := false
## Reproject rough reflections for up to three frames and omit trace diagnostics.
@export var fast_lighting := false
var prewarmed_materials := 0
## Draw these variants once in an isolated viewport before gameplay.
@export var preload_materials: Array[BaseMaterial3D]=[]
## Limit new runtime mesh registrations per frame. Zero drains immediately.
## Pending meshes stay in Forward+ until their complete set of slots is ready.
@export_range(0,128,1,"or_greater") var registrations_per_frame := 0
var _pending_nodes := {}
var _reclaimed_frame := -1
var _uploads := {}
var _batch_images := {}
var _live_images := {}
var _dynamic := []
var _hidden := {}
var _known_meshes := {}
var _slot_ids := []
var _lights_pending := false
@export var virtual_sun_shadows := false
## Include point and spot lights from Extra Lights in the shared eight-map pool.
@export var virtual_local_shadows := false
var _ray_materials := {}
var _pose_copies := {}
var _independent := {}
var _palettes := {}
var _tracks := {}
var _clip_time := 0.0
var _copy_weights := {}
var _tracked := {}
var _light_history := {}
var _refresh_pending := false
var _retiring := false
var _explicit_lights: Array[Light3D] = []
var _ray_shaders := {}

## Trusted GLSL statements for reflection hits and surface radiance.
func set_ray_shader(source: MeshInstance3D, surface: int, body: String) -> bool:
	if _gpu or not source or not source.mesh or surface<0 or surface>=source.mesh.get_surface_count() or body.length()>16384:
		return false
	if not _ray_shaders.has(source):
		_ray_shaders[source]={}
	_ray_shaders[source][surface]=body
	return true

## Copies without an explicit palette follow the source until the first update.
func set_independent_copies(source: MeshInstance3D, poses: Array[Transform3D]) -> bool:
	if not set_pose_copies(source,poses):
		return false
	_independent[source]=[]
	_palettes[source]={}
	_tracks[source]={}
	_copy_weights[source]={}
	return true

func set_copy_morph_weights(source: MeshInstance3D, copy: int, weights: PackedFloat32Array) -> bool:
	if not _copy_weights.has(source) or copy<0 or copy>=_pose_copies[source].size() or weights.size()!=source.get_blend_shape_count():
		return false
	for weight in weights:
		if not is_finite(weight):
			return false
	_copy_weights[source][copy]=weights.duplicate()
	return true

## Register a looping palette clip, or a live GPU delay line with empty frames.
func set_copy_track(source: MeshInstance3D, copy: int, frames: Array, rate: float, phase: float) -> bool:
	if _gpu or not _tracks.has(source) or copy<0 or copy>=_pose_copies[source].size() or not is_finite(rate) or not is_finite(phase):
		return false
	if frames.is_empty() and (rate!=0.0 or phase<0 or phase>1024):
		return false
	if absf(rate)>1000 or absf(phase)>65536:
		return false
	for pose in frames:
		if not pose is Array or pose.is_empty() or (source.skin and pose.size()!=source.skin.get_bind_count()):
			return false
		for matrix in pose:
			if not matrix is Transform3D or not matrix.is_finite():
				return false
	_tracks[source][copy]=[frames.duplicate(true),rate,phase]
	return true

func set_copy_palette(source: MeshInstance3D, copy: int, matrices: Array[Transform3D]) -> bool:
	if not _palettes.has(source) or _tracks[source].has(copy) or copy<0 or copy>=_pose_copies[source].size() or matrices.is_empty():
		return false
	if source.skin and matrices.size()!=source.skin.get_bind_count():
		return false
	for matrix in matrices:
		if not matrix.is_finite():
			return false
	_palettes[source][copy]=matrices.duplicate()
	return true


## Register opaque materials for ray-only surfaces before deferred preparation.
## Register an opaque cluster target with a separate material for ray hits.
## The original ShaderMaterial continues shading the visible surface.
func set_indirect_material(source: MeshInstance3D, surface: int, material: BaseMaterial3D) -> bool:
	if not preserve_scene_materials or _gpu or not source or not source.mesh or not material:
		return false
	if surface < 0 or surface >= source.mesh.get_surface_count() or material.transparency != BaseMaterial3D.TRANSPARENCY_DISABLED:
		return false
	if not _ray_materials.has(source):
		_ray_materials[source] = {}
	_ray_materials[source][surface] = material
	return true

func set_ray_material(source: MeshInstance3D, surface: int, material: Material) -> bool:
	if _gpu or not source or not source.mesh or surface<0 or surface>=source.mesh.get_surface_count() or not material:
		return false
	if not source in ray_sources:
		ray_sources.append(source)
	if not _ray_materials.has(source):
		_ray_materials[source]={}
	_ray_materials[source][surface]=material
	return true

## World transforms for a batch sharing the source's live skin and morph pose.
func set_pose_copies(source: MeshInstance3D, poses: Array[Transform3D]) -> bool:
	if _gpu or not source or not source.mesh or poses.is_empty():
		return false
	for pose in poses:
		if not pose.is_finite() or is_zero_approx(pose.basis.determinant()):
			return false
	_independent.erase(source)
	_palettes.erase(source)
	_tracks.erase(source)
	_copy_weights.erase(source)
	_pose_copies[source]=poses.duplicate()
	return true

@export var adaptive_probes := false
## Enable a persistent volume alongside adaptive screen probes.
@export var world_radiance := false
## Run a second diffuse transport iteration on the refreshed chart group.
@export var extra_gi_bounce := false
## Keep all animated triangles for rays even when raster pages stream.
@export var full_animated_rays := false
## Opaque ray material for unsupported ShaderMaterial sources. Visible shading is unchanged.
@export var ray_material_override: StandardMaterial3D
## Synchronous diagnostics for tests. Leave off during gameplay.
@export var inspect_frame := false
var last_stats := PackedInt32Array()
@export var key_light: OmniLight3D
@export var extra_lights: Array[Light3D] = []
## Compressed disk pages and a coarse ray proxy. Skeletons and morphs can stream.
@export var out_of_core := false
## Promote frequently hit rigid archive meshes to a finer ray cut.
@export var stream_ray_geometry := false
## Write HDR color, reversed depth and motion during Forward+ composition.
@export var native_composition := true
## Keep opaque scene shaders and add ray lighting at matching depths.
## Set before preparation. Requires native composition.
@export var preserve_scene_materials := false
## Reproject only the indirect overlay for small movements on rigid layers.
@export var reproject_indirect := false
## Shared 64x64 albedo, normal and ORM tile slots. Zero keeps resident textures.
@export_range(0, 2048) var virtual_texture_slots := 0
## GPU skeletons and morphs with acceleration structure rebuilds.
@export var animate_vertices := false
@export_range(0.01, 10.0) var pixel_error := 0.35
@export_range(1024, 4000000) var raster_budget := 100000
## Shared detail triangles for ray queries. Actual allocation is limited to eligible geometry.
@export_range(1, 262144) var ray_triangle_budget := 65536
## Promote only complete levels that fit both budgets.
@export_range(1, 32768) var ray_mesh_budget := 4096
@export_range(1, 16) var ray_max_depth := 3
@export var resolution_scale := 1.0
@export var light_multiplier := 3.0

class ClusterEffect extends CompositorEffect:
	var renderer: RefCounted
	var active := false
	var submitted := false
	var failed := false
	var clip := Vector2(0.05,4000)
	func _init():
		effect_callback_type=EFFECT_CALLBACK_TYPE_POST_SKY
		needs_motion_vectors=true
	func _render_callback(_type: int, data: RenderData):
		if not active or not renderer:
			return
		var buffers := data.get_render_scene_buffers() as RenderSceneBuffersRD
		if not buffers or buffers.get_view_count()!=1 or buffers.get_msaa_3d()!=0:
			failed=true
			return
		var projection := data.get_render_scene_data().get_cam_projection()
		var offset := Vector2(projection.z.x, projection.z.y)
		submitted=renderer.composite_scene(buffers.get_color_layer(0),buffers.get_depth_layer(0),
			buffers.get_velocity_layer(0) if needs_motion_vectors else RID(),buffers.get_internal_size(),clip.x,clip.y,offset)
		failed=not submitted

var _effect: ClusterEffect
var _camera: Camera3D
var _compositor: Compositor
var _gpu: RefCounted
var _color := Texture2DRD.new()
var _depth := Texture2DRD.new()
var _quad: MeshInstance3D
var _instances := []
var _resolution: Vector2i
var shared_edge_vertices := 0
var _started := false
var _enabled := false
var _bound := false
var _images := {}
var _graphs := {}
var _last_poses: Array[Transform3D] = []
var _segments := []

## Register before deferred preparation. Radius is expressed in world units.
## A blank end bone places a sphere at the start joint.
func add_ray_segment(rig: Skeleton3D, start: StringName, end: StringName, radius: float, material: StandardMaterial3D = null) -> bool:
	if _gpu or not is_inside_tree() or not is_instance_valid(rig) or not rig.is_inside_tree() or radius<=0.0 or not is_finite(radius):
		return false
	var a := rig.find_bone(start)
	var b := a if end==&"" else rig.find_bone(end)
	if a<0 or b<0:
		return false
	var capsule := CapsuleMesh.new()
	capsule.radial_segments=8
	capsule.rings=3
	capsule.radius=radius
	capsule.height=2.0*radius+_joint_position(rig,a).distance_to(_joint_position(rig,b))
	capsule.material=material
	var proxy := MeshInstance3D.new()
	proxy.mesh=capsule
	proxy.layers=0
	proxy.cast_shadow=GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	proxy.gi_mode=GeometryInstance3D.GI_MODE_DISABLED
	proxy.top_level=true
	add_child(proxy)
	_segments.append([rig,a,b,proxy,capsule.height,radius])
	ray_sources.append(proxy)
	_update_segments()
	return true

func _joint_position(rig: Skeleton3D, index: int) -> Vector3:
	return rig.global_transform*rig.get_bone_global_pose(index).origin

func _update_segments() -> bool:
	for segment in _segments:
		if not is_instance_valid(segment[0]) or not is_instance_valid(segment[3]):
			return false
		var rig: Skeleton3D=segment[0]
		var proxy: MeshInstance3D=segment[3]
		if not rig.is_inside_tree() or maxi(segment[1],segment[2])>=rig.get_bone_count():
			return false
		var a := _joint_position(rig,segment[1])
		var b := _joint_position(rig,segment[2])
		var axis := b-a
		var basis := Basis.IDENTITY
		if axis.length_squared()>0.000001:
			basis=Basis(Quaternion(Vector3.UP,axis.normalized()))
		basis.y*=(axis.length()+2.0*float(segment[5]))/float(segment[4])
		proxy.global_transform=Transform3D(basis,(a+b)*0.5)
	return true

const COMPOSE := """
shader_type spatial;
render_mode unshaded, cull_disabled, depth_draw_always, shadows_disabled, fog_disabled;
uniform sampler2D cluster_color : filter_nearest, repeat_disable;
uniform sampler2D cluster_z : filter_nearest, repeat_disable;
void vertex() {
	POSITION = vec4(VERTEX.xy, 1.0, 1.0);
}
void fragment() {
	float z = texture(cluster_z, SCREEN_UV).r;
	if (z <= 0.0) discard;
	vec4 clip = PROJECTION_MATRIX * vec4(0., 0., -z, 1.);
	float depth = clip.z / clip.w;
	if (depth <= 0.0 || depth > 1.0) discard;
	DEPTH = depth;
	vec3 mapped = pow(texture(cluster_color, SCREEN_UV).rgb, vec3(2.2));
	ALBEDO = mapped / max(vec3(0.01), 1.0 - mapped);
}
"""

func _warm_pipelines():
	if preload_materials.is_empty():
		return
	# Exercise the real spatial shader variants without touching scene
	# registration, depth, lighting, or the gameplay camera.
	var target := SubViewport.new()
	target.size=Vector2i(32,32)
	target.own_world_3d=true
	target.msaa_3d=get_viewport().msaa_3d
	target.render_target_update_mode=SubViewport.UPDATE_ONCE
	add_child(target)
	var camera := Camera3D.new()
	camera.position.z=2
	target.add_child(camera)
	var mesh := QuadMesh.new()
	for material in preload_materials:
		if material:
			var draw := MeshInstance3D.new()
			draw.add_to_group("cluster_exclude")
			draw.mesh=mesh
			draw.material_override=material
			target.add_child(draw)
	await RenderingServer.frame_post_draw
	if is_instance_valid(target):
		prewarmed_materials=target.get_child_count()-1
		target.queue_free()

func _ready():
	set_process(false)
	if not ClassDB.class_exists("ClusterRendererRD") or RenderingServer.get_rendering_device() == null:
		return
	if automatic_scene:
		_explicit_lights.assign(extra_lights)
		get_tree().node_added.connect(_added)
		get_tree().node_removed.connect(_removed)
	_warm_pipelines()
	_prepare.call_deferred()

func _added(node: Node):
	if not _gpu or node==_quad or not (node is MeshInstance3D or node is Light3D) or node.is_in_group("cluster_exclude"):
		return
	if node.get_viewport()!=get_viewport():
		return
	if node is Light3D:
		_queue_lights()
		return
	if geometry_root and not geometry_root.is_ancestor_of(node):
		return
	if static_bodies_only and not node.get_parent() is StaticBody3D:
		return
	_enqueue_mesh.call_deferred(node.get_instance_id())

func _queue_lights():
	if not _lights_pending:
		_lights_pending=true
		_scan_lights.call_deferred()

func _scan_lights():
	_lights_pending=false
	if not is_inside_tree():
		return
	var scene := get_tree().current_scene
	if not scene:
		scene=get_parent()
	extra_lights=extra_lights.duplicate()
	extra_lights.clear()
	discovered_lights=0
	for light in _explicit_lights:
		if is_instance_valid(light) and light.is_inside_tree():
			extra_lights.append(light)
	for light in scene.find_children("*","Light3D",true,false):
		if extra_lights.size()>=32:
			break
		if light.get_viewport()==get_viewport() and not light.is_in_group("cluster_exclude") and light!=key_light and not extra_lights.has(light):
			extra_lights.append(light)
			discovered_lights+=1

func _batch_key(node: MeshInstance3D) -> Array:
	var mesh := node.mesh
	if not mesh or mesh.get_surface_count()!=1 or node.skin or node.get_blend_shape_count() or _ray_shaders.has(node):
		return []
	if mesh is ArrayMesh and (mesh.surface_get_format(0)&Mesh.ARRAY_FORMAT_BONES):
		return []
	var material := node.get_active_material(0)
	if material and (not material is BaseMaterial3D or material.transparency!=BaseMaterial3D.TRANSPARENCY_DISABLED or material.has_meta("cluster_ray_height")):
		return []
	if mesh is BoxMesh and mesh.subdivide_width==0 and mesh.subdivide_height==0 and mesh.subdivide_depth==0:
		return ["box",material]
	return [mesh,material]

func _watch_visibility(node: MeshInstance3D):
	var callback := _visibility_changed.bind(node.get_instance_id())
	if not node.visibility_changed.is_connected(callback):
		node.visibility_changed.connect(callback)

func _visibility_changed(uid: int):
	var node := instance_from_id(uid) as MeshInstance3D
	if not node or not node.is_inside_tree() or not is_inside_tree() or _retiring:
		return
	# Original meshes retain their allocation and toggle GPU masks in _process.
	if _tracked.has(uid):
		return
	if node.is_visible_in_tree():
		_enqueue_mesh.call_deferred(uid)
	else:
		_removed(node)

# A shared position ties adjacent triangles to one split rate, including
# seams with duplicated indices. Disconnected islands can refine separately.
func _island_root(parent: PackedInt32Array, i: int) -> int:
	while parent[i]!=i:
		parent[i]=parent[parent[i]]
		i=parent[i]
	return i

func _displaced_clusters(arrays: Array, count: int) -> Array:
	if count<=3:
		return [arrays]
	var indices=arrays[Mesh.ARRAY_INDEX]
	var vertices: PackedVector3Array=arrays[Mesh.ARRAY_VERTEX]
	if count==6:
		for i in 3:
			for j in range(3,6):
				if vertices[indices[i] if indices!=null else i]==vertices[indices[j] if indices!=null else j]:
					return [arrays]
	var parent := PackedInt32Array()
	parent.resize(count/3)
	var seen := {}
	for face in parent.size():
		parent[face]=face
		for k in 3:
			var at := face*3+k
			var pos := vertices[indices[at] if indices!=null else at]
			if seen.has(pos):
				var a := _island_root(parent,face)
				var b := _island_root(parent,seen[pos])
				parent[maxi(a,b)]=mini(a,b)
			else:
				seen[pos]=face
	var groups := {}
	for face in parent.size():
		var root := _island_root(parent,face)
		if not groups.has(root):
			groups[root]=PackedInt32Array()
		for k in 3:
			var at := face*3+k
			groups[root].append(indices[at] if indices!=null else at)
	if groups.size()==1:
		return [arrays]
	var result := []
	for group in groups.values():
		var part := arrays.duplicate()
		part[Mesh.ARRAY_INDEX]=group
		result.append(part)
	return result

# PrimitiveMesh.surface_get_arrays goes through the rendering server.
# Share one snapshot per simple layout, even across distinct resources.
# Only geometry is shared. Materials and transforms remain per instance.
func _slot_arrays(mesh: Mesh, surface: int) -> Array:
	if surface!=0 or mesh.get_script()!=null or not mesh is PrimitiveMesh:
		return mesh.surface_get_arrays(surface)
	var layout := []
	var kind := mesh.get_class()
	if kind in ["QuadMesh","PlaneMesh"] and mesh.subdivide_width==0 and mesh.subdivide_depth==0:
		layout=[mesh.size,mesh.center_offset,mesh.orientation]
	elif kind=="BoxMesh" and mesh.subdivide_width==0 and mesh.subdivide_depth==0 and mesh.subdivide_height==0:
		layout=[mesh.size]
	else:
		return mesh.surface_get_arrays(surface)
	layout.append_array([mesh.flip_faces,mesh.add_uv2,mesh.uv2_padding])
	if _primitive_arrays.has(kind) and _primitive_arrays[kind][0]==layout:
		return _primitive_arrays[kind][1]
	var arrays := mesh.surface_get_arrays(surface)
	if arrays.size()==Mesh.ARRAY_MAX:
		_primitive_arrays[kind]=[layout,arrays]
	return arrays

func _insert_surface(node: MeshInstance3D, allow_wait := false) -> bool:
	var mesh := node.mesh
	if dynamic_surfaces==0 or _ray_shaders.has(node) or node.skin or node.get_blend_shape_count() or mesh.get_surface_count()==0:
		return false
	# Validate the whole mesh before consuming any reservations. A failed
	# section must leave the pool untouched for ordinary scene registration.
	var chunks := []
	var stride := 3*_slot_faces
	var required := 0
	var glass := false
	var group := clampi(int(node.get_meta("cluster_adaptive_faces",0)),0,_slot_faces)
	for surface in mesh.get_surface_count():
		if mesh is ArrayMesh and (mesh.surface_get_primitive_type(surface)!=Mesh.PRIMITIVE_TRIANGLES or mesh.surface_get_format(surface)&Mesh.ARRAY_FORMAT_BONES):
			return false
		var mat := node.get_active_material(surface)
		if mat and not mat is BaseMaterial3D:
			return false
		if mat and mat.transparency!=BaseMaterial3D.TRANSPARENCY_DISABLED:
			# The live record supports uniform alpha. Textured masks still
			# need the static coverage atlas. Keep a volume in one BLAS.
			if mesh.get_surface_count()!=1 or mat.transparency!=BaseMaterial3D.TRANSPARENCY_ALPHA or mat.albedo_texture or not mat.has_meta("cluster_ray_ior"):
				return false
			var ior := float(mat.get_meta("cluster_ray_ior"))
			var thickness := float(mat.get_meta("cluster_ray_thickness",0.01))
			if not is_finite(ior) or ior<1 or ior>4 or not is_finite(thickness) or thickness<=0 or thickness>100:
				return false
			glass=true
			group=0
		var arrays := _slot_arrays(mesh,surface)
		if arrays.size()!=Mesh.ARRAY_MAX or not arrays[Mesh.ARRAY_VERTEX] is PackedVector3Array:
			return false
		var indices = arrays[Mesh.ARRAY_INDEX]
		var count: int=indices.size() if indices!=null else arrays[Mesh.ARRAY_VERTEX].size()
		if count==0 or count%3!=0:
			return false
		required+=count/3
		if glass:
			if count>stride:
				return false
			chunks.append([arrays,mat,0,count])
		elif group>0:
			for first in range(0,count,3*group):
				chunks.append([arrays,mat,first,mini(3*group,count-first)])
		elif mat and mat.has_meta("cluster_ray_height"):
			var islands := _displaced_clusters(arrays,count)
			if islands.size()>_dynamic.size()-chunks.size() and count<=stride:
				islands=[arrays]
			for island in islands:
				var section: int=island[Mesh.ARRAY_INDEX].size() if island[Mesh.ARRAY_INDEX]!=null else count
				if section>stride:
					return false
				chunks.append([island,mat,0,section])
		else:
			for first in range(0,count,stride):
				chunks.append([arrays,mat,first,mini(stride,count-first)])
	if chunks.size()>_dynamic.size() or _control_used+required>_control_budget:
		# Leave overflow visible in Forward+ until a full mesh can be
		# admitted. Never trigger a scene rebuild just to wait for a slot.
		if allow_wait and chunks.size()<=dynamic_surfaces and required<=_control_budget:
			_waiting_slots[node.get_instance_id()]=true
			return true
		return false
	var slots := []
	var primary := not glass and bool(node.get_meta("cluster_primary",false))
	for chunk in chunks:
		var slot: Dictionary=_dynamic.pop_back()
		slot.faces=int(chunk[3])/3
		slot.material=chunk[1] if retention_frames>0 else null
		_control_used+=slot.faces
		slots.append(slot)
		var entry: Array=_instances[slot.index]
		entry[0]=node
		entry[2]=node.layers
		entry[9]=not primary
		entry[10]=node.cast_shadow
		_slot_changes[slot.id]=true
		_uploads[slot.id]=_pack_surface(slot,chunk[0],chunk[1],chunk[2],chunk[3])
		_uploads[slot.id].append(primary)
		var optics := []
		if glass:
			var pane: BaseMaterial3D=chunk[1]
			optics=[pane.albedo_color.a,pane.get_meta("cluster_ray_tint",Color.WHITE),pane.get_meta("cluster_ray_ior"),pane.get_meta("cluster_ray_thickness",0.01),pane.get_meta("cluster_ray_volume",false)]
		_uploads[slot.id].append(optics)
		_uploads[slot.id].append(group>0)
	if group>0 or glass:
		_share_edges(slots)
	_live_slots[node.get_instance_id()]=slots
	if primary:
		_show_entry(_instances[slots[0].index],_enabled)
	discovered_meshes+=1
	slot_activations+=slots.size()
	return true

# Average the displacement vector across every occurrence of a position.
# Different UV charts, hard normals and split levels still get one endpoint.
# Interior texels remain GPU sampled. Only build this table on insertion.
func _share_edges(slots: Array):
	var sums := {}
	var uses := {}
	for slot in slots:
		var u: Array=_uploads[slot.id]
		var field: Image=u[3]
		for i in u[0].size():
			var point: Vector3=u[0][i]
			var offset := Vector3.ZERO
			if field:
				var uv: Vector2=u[2][i]
				var x := clampi(floori(fposmod(uv.x,1.0)*256.0),0,255)
				var y := clampi(floori(fposmod(uv.y,1.0)*256.0),0,255)
				var value := field.get_pixel(x*field.get_width()/256,y*field.get_height()/256).r
				if is_finite(value):
					offset=u[1][i].normalized()*clampf(value,0,1)*float(u[4])
			sums[point]=sums.get(point,Vector3.ZERO)+offset
			uses[point]=uses.get(point,0)+1
	for point in sums:
		sums[point]/=float(uses[point])
		if uses[point]>1 and not sums[point].is_zero_approx():
			shared_edge_vertices+=1
	for slot in slots:
		var u: Array=_uploads[slot.id]
		var offsets := PackedVector3Array()
		offsets.resize(u[0].size())
		for i in offsets.size():
			offsets[i]=sums[u[0][i]]
		u.append(offsets)

# Share readback and mip generation across sections in one upload batch.
# A new batch takes a new snapshot so a reused Texture2D can change.
func _batch_map(texture: Texture2D) -> Image:
	if not texture:
		return null
	if not _batch_images.has(texture):
		_batch_images[texture]=_read_map(texture)
	return _batch_images[texture]

func _invalidate_image(id: int):
	var texture := instance_from_id(id)
	if texture and _live_images.has(texture):
		_live_images[texture].image=null
		_batch_images.erase(texture)

# ImageTexture emits changed on update. Other Texture2D implementations
# can change without a signal, so only share those within a single batch.
func _slot_map(slot: Dictionary, texture: Texture2D) -> Image:
	if not texture is ImageTexture:
		return _batch_map(texture)
	if not _live_images.has(texture):
		texture.changed.connect(_invalidate_image.bind(texture.get_instance_id()))
		_live_images[texture]={"image":null,"users":0}
	var record: Dictionary=_live_images[texture]
	if not record.image:
		record.image=_batch_map(texture)
	record.users+=1
	slot.images.append(texture)
	return record.image

func _release_images(slot: Dictionary):
	for texture in slot.get("images",[]):
		var record: Dictionary=_live_images[texture]
		record.users-=1
		if record.users==0:
			texture.changed.disconnect(_invalidate_image.bind(texture.get_instance_id()))
			_live_images.erase(texture)
	slot.erase("images")

func _clear_images():
	for texture in _live_images:
		texture.changed.disconnect(_invalidate_image.bind(texture.get_instance_id()))
	_live_images.clear()

func _pack_surface(slot: Dictionary, arrays: Array, mat: BaseMaterial3D, first: int, count: int) -> Array:
	var indices = arrays[Mesh.ARRAY_INDEX]
	var points := PackedVector3Array()
	var normals := PackedVector3Array()
	var uv := PackedVector2Array()
	for k in range(first,first+count):
		var j: int=indices[k] if indices!=null else k
		points.append(arrays[Mesh.ARRAY_VERTEX][j])
		normals.append(arrays[Mesh.ARRAY_NORMAL][j] if arrays[Mesh.ARRAY_NORMAL]!=null else Vector3.ZERO)
		uv.append(arrays[Mesh.ARRAY_TEX_UV][j] if arrays[Mesh.ARRAY_TEX_UV]!=null else Vector2.ZERO)
	if arrays[Mesh.ARRAY_NORMAL]==null:
		for k in range(0,count,3):
			var normal := (points[k+2]-points[k]).cross(points[k+1]-points[k]).normalized()
			for j in 3:
				normals[k+j]=normal
	slot.images=[]
	var height: Image
	if mat and mat.has_meta("cluster_ray_height"):
		var texture := mat.get_meta("cluster_ray_height") as Texture2D
		height=_slot_map(slot,texture)
	var orm := _slot_map(slot,mat.orm_texture) if mat is ORMMaterial3D else null
	var normal := _slot_map(slot,mat.normal_texture) if mat and mat.normal_enabled else null
	var albedo := _slot_map(slot,mat.albedo_texture) if mat else null
	return [points,normals,uv,height,mat.get_meta("cluster_ray_scale",1.0) if height else 0.0,
		mat.get_meta("cluster_ray_pixels",12.0) if height else 0.0,mat.albedo_color.srgb_to_linear() if mat else Color.WHITE,
		mat.emission.srgb_to_linear()*mat.emission_energy_multiplier if mat and mat.emission_enabled else Color.BLACK,mat.roughness if mat else 0.8,
		1.0 if orm else (mat.metallic if mat else 0.0),mat.metallic_specular if mat else 0.5,
		mat.clearcoat if mat and mat.clearcoat_enabled else 0.0,mat.normal_scale if normal else 1.0,
		albedo,orm,normal,virtual_texture_slots if virtual_texture_slots>0 else 128]

func _enqueue_mesh(uid: int):
	if registrations_per_frame<=0:
		_register_mesh(uid)
	elif not _retiring and is_instance_id_valid(uid) and not _live_slots.has(uid) and not _tracked.has(uid):
		_pending_nodes[uid]=true

func _drain_mesh_queue():
	if _slots_changed:
		_slots_changed=false
		for uid in _waiting_slots:
			_pending_nodes[uid]=true
		_waiting_slots.clear()
	if _pending_nodes.is_empty() or _retiring or _refresh_pending:
		return
	var budget := registrations_per_frame if registrations_per_frame>0 else _pending_nodes.size()
	# Dictionary iteration retains insertion order. Erase outside iteration.
	var batch: Array[int]=[]
	for uid in _pending_nodes:
		batch.append(uid)
		if batch.size()>=budget:
			break
	for uid in batch:
		_pending_nodes.erase(uid)
		_register_mesh(uid)
		if _refresh_pending:
			break

func _register_mesh(uid: int):
	_waiting_slots.erase(uid)
	var node := instance_from_id(uid) as MeshInstance3D
	if not node or not is_inside_tree() or not node.is_inside_tree() or _retiring or _tracked.has(uid) or _live_slots.has(uid):
		return
	var scene := get_tree().current_scene
	var root: Node=geometry_root if geometry_root else (scene if scene else get_parent())
	if node.get_viewport()!=get_viewport() or (static_bodies_only and not node.get_parent() is StaticBody3D):
		return
	if not root.is_ancestor_of(node) or node.is_in_group("cluster_exclude"):
		return
	_watch_visibility(node)
	if not node.is_visible_in_tree() or not node.mesh:
		return
	if node.layers==0 or node.cast_shadow==GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY:
		return
	# Deferred additions run before queue_free drains. Reclaim dying nodes
	# first so same-frame replacements can reuse their slots.
	if node.is_queued_for_deletion():
		return
	if _reclaimed_frame!=Engine.get_process_frames():
		_reclaimed_frame=Engine.get_process_frames()
		for resident_id in _live_slots.keys():
			var resident := instance_from_id(resident_id) as MeshInstance3D
			if resident and resident.is_queued_for_deletion():
				_removed(resident)
	var key := _batch_key(node)
	if node.get_meta("cluster_primary",false) or not _free_slots.has(key) or _free_slots[key].is_empty() or targets.has(node) or ray_sources.has(node):
		if not targets.has(node) and not ray_sources.has(node):
			if _insert_surface(node,true):
				return
			if not rebuild_on_unsupported:
				forward_fallbacks+=1
				return
		refresh_scene()
		return
	var slot: Dictionary=_free_slots[key].pop_back()
	var scale_basis := Transform3D.IDENTITY
	if key[0] is String:
		scale_basis.basis=Basis.from_scale(node.mesh.size)
	var entry: Array=_instances[slot.index]
	entry[0]=node
	entry[1]=slot.basis*scale_basis.affine_inverse()
	entry[2]=node.layers
	entry[10]=node.cast_shadow
	_live_slots[uid]=[slot]
	_slot_changes[slot.id]=true
	discovered_meshes+=1
	slot_activations+=1
	_show_entry(entry,_enabled)

func _removed(node: Node):
	if node is Light3D:
		_light_history.erase(node)
		_queue_lights()
		return
	var uid := node.get_instance_id()
	_pending_nodes.erase(uid)
	_waiting_slots.erase(uid)
	if not node.is_inside_tree() or node.is_queued_for_deletion():
		_known_meshes.erase(uid)
	if _live_slots.has(uid):
		for slot in _live_slots[uid]:
			var entry: Array=_instances[slot.index]
			_show_entry(entry,false)
			entry[0]=null
			_slot_changes[slot.id]=false
			if slot.has("key"):
				_free_slots[slot.key].append(slot)
			else:
				_release_images(slot)
				# Keep a representative alive so Forward+ does not discard the
				# shared shader between bursts. Bound this to two materials.
				if slot.material and retention_frames>0:
					var kind: bool=slot.material is ORMMaterial3D
					if not _warm_materials.has(kind):
						_warm_materials[kind]={"material":slot.material}
					_warm_materials[kind].until=Engine.get_process_frames()+retention_frames
				slot.material=null
				_dynamic.append(slot)
				_slots_changed=true
				_control_used-=slot.faces
				_uploads.erase(slot.id)
				_retired_slots[slot.id]=true
		_live_slots.erase(uid)
		_hidden.erase(uid)
		discovered_meshes-=1
	elif _tracked.has(uid):
		# A transient node may have been skipped during discovery. Removing
		# it cannot invalidate GPU state. Rigid entries can be masked in place.
		if targets.has(node) or ray_sources.has(node) or _pose_copies.has(node):
			refresh_scene()
			return
		for entry in _instances:
			if entry[0]!=node:
				continue
			if entry[4] or entry[5]:
				refresh_scene()
				return
			_show_entry(entry,false)
			for id in entry[3]:
				_slot_changes[id]=false
			entry[0]=null
			discovered_meshes-=1
		_tracked.erase(uid)
		_hidden.erase(uid)

## Coalesce tree edits. Release after all preceding render calls finish.
func refresh_scene():
	if _refresh_pending or _retiring or not _gpu or not is_inside_tree():
		return
	_refresh_pending=true
	_begin_refresh.call_deferred()

func _begin_refresh():
	if not is_inside_tree():
		return
	_retiring=true
	_stop_builder()
	set_process(false)
	_show_cluster(false)
	_detach()
	RenderingServer.call_on_render_thread(_retire)

func _retire():
	_color.texture_rd_rid=RID()
	_depth.texture_rd_rid=RID()
	_gpu.release()
	_resume_scene.call_deferred()

func _resume_scene():
	if not is_inside_tree():
		return
	if is_instance_valid(_quad):
		_quad.queue_free()
	_color=Texture2DRD.new()
	_depth=Texture2DRD.new()
	_instances.clear()
	_clear_images()
	_live_slots.clear()
	_pending_nodes.clear()
	_waiting_slots.clear()
	_slots_changed=false
	_free_slots.clear()
	_slot_changes.clear()
	_dynamic.clear()
	_warm_materials.clear()
	_primitive_arrays.clear()
	_control_used=0
	_retired_slots.clear()
	_uploads.clear()
	_batch_images.clear()
	_hidden.clear()
	_slot_ids.clear()
	_last_poses.clear()
	_tracked.clear()
	_light_history.clear()
	_graphs.clear()
	_images.clear()
	last_stats=PackedInt32Array()
	for source in _independent:
		_independent[source].clear()
	if automatic_scene:
		extra_lights.clear()
		for light in _explicit_lights:
			if is_instance_valid(light):
				extra_lights.append(light)
	discovered_meshes=0
	discovered_lights=0
	_bound=false
	_started=false
	_refresh_pending=false
	_retiring=false
	_prepare()

# Procedural texture producers can keep a snapshot to avoid waiting for
# a GPU readback on first registration. Never capture the texture strongly.
func create_stream_texture(source: Image) -> ImageTexture:
	if not source or source.is_empty():
		return null
	var texture := ImageTexture.create_from_image(source)
	if texture:
		texture.set_meta("_cluster_snapshot",source.duplicate())
		var handle: WeakRef=weakref(texture)
		texture.changed.connect(func():
			var owner := handle.get_ref() as ImageTexture
			if owner:
				owner.remove_meta("_cluster_snapshot")
		, CONNECT_ONE_SHOT)
	return texture

func _read_map(texture: Texture2D) -> Image:
	if not texture:
		return null
	var snapshot: Image=texture.get_meta("_cluster_snapshot") if texture.has_meta("_cluster_snapshot") else null
	var image: Image=snapshot.duplicate() if snapshot else texture.get_image()
	if image and image.is_compressed() and image.decompress()!=OK:
		return null
	return image

func _snapshot(texture: Texture2D) -> Image:
	if not texture:
		return null
	if not _images.has(texture):
		_images[texture]=texture.get_image()
	return _images[texture]

func _map(id: int, channel: int, texture: Texture2D):
	var image := _snapshot(texture)
	if image and (virtual_texture_slots==0 or not _gpu.set_virtual_map(id,channel,image,virtual_texture_slots)):
		_gpu.set_map(id,channel,image)

## Prepare opaque rigid layers from immutable snapshots while Forward+ keeps drawing.
@export var background_registration := true
var _watch_rigid := false
var _builder: Thread
var _build_epoch := 0

class RigidBuild extends RefCounted:
	var surfaces := []
	func run(renderer: RefCounted, slots: int) -> bool:
		# Overlap the driver build with mesh simplification and texture baking.
		if renderer.has_method("prepare_rigid_lighting"):
			var orm := false
			var normal := false
			for surface in surfaces:
				orm = orm or surface[9] != null
				normal = normal or surface[10] != null
			if not renderer.prepare_rigid_lighting(orm, normal):
				return false
		for id in surfaces.size():
			var data: Array=surfaces[id]
			if renderer.add_mesh_arrays(data[0],data[1],data[2],data[3],data[4])!=id:
				return false
			renderer.set_surface(id,data[5],data[6],data[7],data[8])
			for channel in 2:
				var image: Image=data[9+channel]
				if image and (slots==0 or not renderer.set_virtual_map(id,channel,image,slots)):
					renderer.set_map(id,channel,image)
			var albedo: Image=data[11]
			if albedo and (slots==0 or not renderer.set_virtual_texture(id,albedo,slots)):
				renderer.set_texture(id,albedo)
			surfaces[id]=null
		return renderer.prepare_static_shaders()

func _can_snapshot(nodes: Array) -> bool:
	if not background_registration or not preserve_scene_materials or automatic_scene or not ray_sources.is_empty() or not _ray_shaders.is_empty() or not _gpu.has_method("poll_rigid_instances"):
		return false
	for node in nodes:
		if not is_instance_valid(node) or not node.mesh or node.skin or node.get_blend_shape_count() or node.mesh.get_surface_count()!=1:
			return false
		if node.mesh is ArrayMesh and node.mesh.surface_get_format(0)&Mesh.ARRAY_FORMAT_BONES:
			return false
		var mat: Material=_ray_materials.get(node,{}).get(0,node.get_active_material(0))
		if mat and (not mat is BaseMaterial3D or mat.transparency!=BaseMaterial3D.TRANSPARENCY_DISABLED or mat.has_meta("cluster_ray_height") or mat.has_meta("cluster_graph")):
			return false
	return true

func _stop_builder():
	_build_epoch+=1
	if _builder and _builder.is_started():
		_builder.wait_to_finish()
	_builder=null

func _prepare():
	if not is_inside_tree():
		return
	refined_ray_faces=0
	scene_builds+=1
	_watch_rigid=false
	_gpu = ClassDB.instantiate("ClusterRendererRD")
	var features := 7 | (128 if extra_gi_bounce else 0) | (8 if virtual_sun_shadows or virtual_local_shadows else 0) | (16 if adaptive_probes or world_radiance else 0) | (32 if world_radiance else 0)
	# Native indirect composition only consumes HDR. Forward+ owns display conversion.
	if preserve_scene_materials and fast_lighting and not inspect_frame:
		features |= 16384
	features |= (8192 if preserve_scene_materials and reproject_indirect else 0) | (4096 if preserve_scene_materials else 0) | (2048 if stream_ray_geometry and out_of_core else 0) | (256 if adaptive_residency else 0) | (512 if fast_lighting and not inspect_frame else 0) | (1024 if low_memory else 0)
	_gpu.set_features(features)
	if not _gpu.set_shadow_capacity(shadow_pages):
		push_warning("Shadow capacity must be a power of two from 256 to 32768.")
		return
	if not _gpu.set_ray_stream_budget(ray_triangle_budget, mini(ray_mesh_budget, ray_triangle_budget), ray_max_depth):
		push_warning("Invalid ray streaming budget.")
		return
	_gpu.set_budget(raster_budget)
	_control_budget=clampi(live_triangle_budget,1,3000000)
	_gpu.set_live_budget(_control_budget,max_edge_splits,retention_frames)
	_gpu.set_out_of_core(out_of_core)
	var candidates := targets.duplicate()
	if automatic_scene:
		var scene := get_tree().current_scene
		if not scene:
			scene=get_parent()
		var root: Node=geometry_root if geometry_root else scene
		var descendants := root.find_children("*","MeshInstance3D",true,false)
		if root is MeshInstance3D:
			descendants.push_front(root)
		for node in descendants:
			if node==_quad or node.get_viewport()!=get_viewport() or node.is_in_group("cluster_exclude"):
				continue
			if static_bodies_only and not node.get_parent() is StaticBody3D:
				continue
			_watch_visibility(node)
			if not node.is_visible_in_tree() and not _known_meshes.has(node.get_instance_id()):
				continue
			if not candidates.has(node) and not ray_sources.has(node) and node.layers!=0 and node.cast_shadow!=GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY:
				candidates.append(node)
				_known_meshes[node.get_instance_id()]=true
				discovered_meshes+=1
		_scan_lights()
	elif candidates.is_empty():
		for n in find_children("*","MeshInstance3D",true,false):
			candidates.append(n)
	for proxy in ray_sources:
		if not candidates.has(proxy):
			candidates.append(proxy)
	for light in extra_lights:
		if is_instance_valid(light):
			_tracked[light.get_instance_id()]=true
	if automatic_scene and dynamic_surfaces>0:
		_slot_faces=clampi(dynamic_slot_triangles/64,2,1024)*64
		if dynamic_surfaces>0x7f000000/_slot_faces:
			push_warning("Logical triangle reservations exceed the counter range.")
			return
		for j in dynamic_surfaces:
			var id: int=_gpu.add_surface_slot(_slot_faces)
			if id<0:
				return
			_dynamic.append({"id":id,"index":_instances.size()})
			_slot_ids.append(id)
			_instances.append([null,Transform3D.IDENTITY,0,[id],false,false,null,null,null,true,0])
			_last_poses.append(Transform3D.IDENTITY)
	var batches := {}
	var job := RigidBuild.new() if _can_snapshot(candidates) else null
	var epoch := _build_epoch
	var deadline := Time.get_ticks_usec()+3000
	for node in candidates:
		if job and Time.get_ticks_usec()>=deadline:
			await get_tree().process_frame
			if not is_inside_tree() or epoch!=_build_epoch:
				return
			deadline=Time.get_ticks_usec()+3000
		if not is_instance_valid(node) or not node.is_inside_tree() or node.mesh == null or (not node.is_visible_in_tree() and not _known_meshes.has(node.get_instance_id())):
			continue
		# Route tagged scene-authored surfaces through the same allocator
		# as later arrivals. Fall through to ordinary registration on overflow.
		if automatic_scene and node.get_meta("cluster_primary",false) and not targets.has(node) and not ray_sources.has(node) and not _pose_copies.has(node) and node.is_visible_in_tree():
			if _insert_surface(node):
				discovered_meshes-=1
				continue
		_tracked[node.get_instance_id()]=true
		var mesh: Mesh = node.mesh
		var morph: bool = node.get_blend_shape_count() > 0
		var skinned: bool = node.skin != null or (mesh is ArrayMesh and mesh.get_surface_count()>0 and (mesh.surface_get_format(0)&Mesh.ARRAY_FORMAT_BONES)!=0)
		if (morph or skinned) and (not animate_vertices or not mesh is ArrayMesh):
			continue
		var rig: Skeleton3D
		var binds := PackedInt32Array()
		var skin: Skin
		if skinned:
			rig = node.get_node_or_null(node.skeleton) as Skeleton3D
			if not rig:
				continue
			skin = node.skin if node.skin else rig.create_skin_from_rest_transforms()
			for j in skin.get_bind_count():
				var name_key := skin.get_bind_name(j)
				var index := rig.find_bone(name_key) if name_key != &"" else skin.get_bind_bone(j)
				if index < 0 or index >= rig.get_bone_count():
					binds.clear()
					break
				binds.append(index)
			if binds.is_empty():
				continue
		var proxy_only := ray_sources.has(node)
		var overrides: Dictionary=_ray_materials.get(node,{})
		var graphs := {}
		var supported := mesh.get_surface_count()>0
		for s in mesh.get_surface_count():
			var m: Material = overrides.get(s,node.get_active_material(s))
			var format := (mesh as ArrayMesh).surface_get_format(s) if mesh is ArrayMesh else 0
			if (mesh is ArrayMesh and mesh.surface_get_primitive_type(s)!=Mesh.PRIMITIVE_TRIANGLES) or (format & (Mesh.ARRAY_FORMAT_CUSTOM0 | Mesh.ARRAY_FORMAT_CUSTOM1 | Mesh.ARRAY_FORMAT_CUSTOM2 | Mesh.ARRAY_FORMAT_CUSTOM3 | Mesh.ARRAY_FLAG_USE_2D_VERTICES)):
				supported = false
			if skinned and not (format & Mesh.ARRAY_FORMAT_BONES):
				supported = false
			if m is ShaderMaterial:
				var graph := preload("res://addons/cluster_renderer/visual_graph.gd").new()
				graph.slots=virtual_texture_slots if virtual_texture_slots>0 else 128
				if graph.compile(m):
					graphs[s]=graph
				elif not (proxy_only and ray_material_override):
					supported=false
			elif m and not m is BaseMaterial3D:
				supported=false
			elif m and (m.transparency!=BaseMaterial3D.TRANSPARENCY_DISABLED or m.has_meta("cluster_ray_height")):
				proxy_only=true
		if not supported:
			continue
		var batch_key := []
		var scale_basis := Transform3D.IDENTITY
		if batch_rigid_meshes and not skinned and not morph and not proxy_only and mesh.get_surface_count()==1 and graphs.is_empty() and not _ray_shaders.has(node):
			var material: Material = node.get_active_material(0)
			if mesh is BoxMesh and mesh.subdivide_width==0 and mesh.subdivide_height==0 and mesh.subdivide_depth==0:
				batch_key=["box",material]
				scale_basis.basis=Basis.from_scale(mesh.size)
			elif (mesh.surface_get_array_len(0) if mesh is ArrayMesh else mesh.surface_get_arrays(0)[Mesh.ARRAY_VERTEX].size())<=384:
				var elements = mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]
				if elements==null or elements.size()<=1152:
					batch_key=[mesh,material]
			if not batch_key.is_empty() and batches.has(batch_key):
				batches[batch_key].copies.append([node,scale_basis])
				continue
		_gpu.set_features(features | (64 if proxy_only or (full_animated_rays and (skinned or morph)) else 0))
		var ids := []
		for s in mesh.get_surface_count():
			var subset := ArrayMesh.new()
			var channels := mesh.surface_get_arrays(s)
			var indices = channels[Mesh.ARRAY_BONES]
			var weights = channels[Mesh.ARRAY_WEIGHTS]
			channels[Mesh.ARRAY_BONES] = null
			channels[Mesh.ARRAY_WEIGHTS] = null
			var m := overrides.get(s,node.get_active_material(s)) as BaseMaterial3D
			if proxy_only and not m and not graphs.has(s) and node.get_active_material(s) is ShaderMaterial:
				m=ray_material_override
			if proxy_only and not skinned and not morph and m and m.has_meta("cluster_ray_height") and m.has_meta("cluster_ray_edge"):
				var refined := preload("res://addons/cluster_renderer/ray_subdivision.gd").refine(channels,node.global_basis,m.get_meta("cluster_ray_edge"))
				if not is_same(refined,channels):
					refined_ray_faces+=int(refined[Mesh.ARRAY_INDEX].size()/3)
					channels=refined
			var glow := Color.BLACK
			if m and m.emission_enabled:
				glow = m.emission.srgb_to_linear()*m.emission_energy_multiplier
			if job:
				var orm_image: Image=_snapshot(m.orm_texture) if m is ORMMaterial3D else null
				var normal_image: Image=_snapshot(m.normal_texture) if m and m.normal_enabled else null
				ids.append(job.surfaces.size())
				job.surfaces.append([channels,node.global_transform,m.albedo_color.srgb_to_linear() if m else Color.WHITE,glow,
						m.roughness if m else 0.8,1.0 if orm_image else (m.metallic if m else 0.0),
						m.metallic_specular if m else 0.5,m.clearcoat if m and m.clearcoat_enabled else 0.0,m.normal_scale if m else 1.0,
						orm_image,normal_image,_snapshot(m.albedo_texture) if m else null])
				continue
			subset.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,channels)
			var id: int = _gpu.add_mesh(subset,node.global_transform,m.albedo_color.srgb_to_linear() if m else Color.WHITE,glow,m.roughness if m else 0.8)
			if id < 0:
				push_warning("Cluster setup failed. Retaining ordinary meshes.")
				return
			if skinned and not _gpu.set_skin(id,indices,weights,binds.size()):
				return
			if skinned and gpu_hierarchy:
				var parents := PackedInt32Array()
				var inverse := []
				for j in rig.get_bone_count():
					parents.append(rig.get_bone_parent(j))
				for j in binds.size():
					inverse.append(skin.get_bind_pose(j))
				if not _gpu.set_joint_tree(id,parents,binds,inverse,animation_margin):
					return
			if morph:
				var base_pos: PackedVector3Array = channels[Mesh.ARRAY_VERTEX]
				if channels[Mesh.ARRAY_NORMAL] == null:
					return
				var base_n: PackedVector3Array = channels[Mesh.ARRAY_NORMAL]
				if not skinned:
					var identity_ids := PackedInt32Array()
					var identity_weights := PackedFloat32Array()
					identity_ids.resize(4*base_pos.size())
					identity_weights.resize(identity_ids.size())
					for v in base_pos.size():
						identity_weights[4*v]=1.0
					if not _gpu.set_skin(id,identity_ids,identity_weights,1):
						return
				var positions := []
				var normals := []
				for shape in mesh.surface_get_blend_shape_arrays(s):
					var dp: PackedVector3Array = shape[Mesh.ARRAY_VERTEX].duplicate()
					var dn: PackedVector3Array = shape[Mesh.ARRAY_NORMAL].duplicate()
					if mesh.blend_shape_mode == Mesh.BLEND_SHAPE_MODE_NORMALIZED:
						for v in dp.size():
							dp[v] -= base_pos[v]
							dn[v] -= base_n[v]
					positions.append(dp)
					normals.append(dn)
				if not _gpu.set_morphs(id,positions,normals):
					return
			if graphs.has(s):
				if not _gpu.set_graph(id,graphs[s].nodes):
					return
				for op in graphs[s].nodes:
					op.erase("image")
				if not graphs[s].parameters.is_empty():
					_graphs[id]=graphs[s]
			if m and m.has_meta("cluster_graph") and not _gpu.set_graph(id,m.get_meta("cluster_graph")):
				return
			if _ray_shaders.has(node) and _ray_shaders[node].has(s):
				if not _gpu.set_ray_shader(id,_ray_shaders[node][s]):
					return
			if proxy_only:
				_gpu.set_ray_only(id,true)
				if m and (m.transparency!=BaseMaterial3D.TRANSPARENCY_DISABLED or m.has_meta("cluster_ray_height")):
					var transparent := m.transparency!=BaseMaterial3D.TRANSPARENCY_DISABLED
					var alpha := _read_map(m.albedo_texture) if transparent else null
					var cutoff := m.alpha_scissor_threshold if m.transparency==BaseMaterial3D.TRANSPARENCY_ALPHA_SCISSOR else 0.0
					var height := _read_map(m.get_meta("cluster_ray_height")) if m.has_meta("cluster_ray_height") else null
					if (transparent and m.albedo_texture and not alpha) or (m.has_meta("cluster_ray_height") and not height):
						return
					if not _gpu.set_ray_geometry(id,alpha,m.albedo_color.a if transparent else 1.0,cutoff,height,m.get_meta("cluster_ray_scale",1.0)):
						return
					if m.has_meta("cluster_ray_ior") and not _gpu.set_ray_transmission(id,m.get_meta("cluster_ray_tint",Color.WHITE),m.get_meta("cluster_ray_ior"),m.get_meta("cluster_ray_thickness",0.01)):
						push_warning("Invalid optical parameters for a ray surface.")
						return
					if m.get_meta("cluster_ray_volume",false) and not _gpu.set_ray_volume(id):
						return
			ids.append(id)
			if m:
				var orm := m is ORMMaterial3D and m.orm_texture != null
				_gpu.set_surface(id,1.0 if orm else m.metallic,m.metallic_specular,m.clearcoat if m.clearcoat_enabled else 0.0,m.normal_scale)
				if orm:
					_map(id,0,m.orm_texture)
				if m.normal_enabled and m.normal_texture:
					_map(id,1,m.normal_texture)
			if m and m.albedo_texture:
				if not _images.has(m.albedo_texture):
					_images[m.albedo_texture] = m.albedo_texture.get_image()
				if _images[m.albedo_texture]:
					if virtual_texture_slots == 0 or not _gpu.set_virtual_texture(id,_images[m.albedo_texture],virtual_texture_slots):
						_gpu.set_texture(id,_images[m.albedo_texture])
		if not batch_key.is_empty():
			batches[batch_key]={"id":ids[0],"copies":[],"basis":node.global_transform*scale_basis}
		_instances.append([node,node.global_transform,node.layers,ids,morph,skinned,rig,skin,binds,proxy_only,node.cast_shadow])
		_last_poses.append(Transform3D.IDENTITY)
	if job:
		_images.clear()
		_builder=Thread.new()
		if _builder.start(job.run.bind(_gpu,virtual_texture_slots))!=OK:
			push_warning("Cannot start cluster build. Keeping original meshes.")
			return
		while _builder.is_alive():
			await get_tree().process_frame
			if not is_inside_tree() or epoch!=_build_epoch:
				return
		var success: bool=_builder.wait_to_finish()
		_builder=null
		if not success:
			push_warning("Background cluster build failed. Keeping original meshes.")
			return
		for entry in _instances:
			if not is_instance_valid(entry[0]) or not entry[0].is_inside_tree():
				return
		for batch in batches.values():
			for item in batch.copies:
				if not is_instance_valid(item[0]) or not item[0].is_inside_tree():
					return
	_gpu.set_features(features)
	for entry in _instances:
		if not _pose_copies.has(entry[0]) or not (entry[4] or entry[5]):
			continue
		var relative := []
		for pose in _pose_copies[entry[0]]:
			var delta: Transform3D=pose*entry[1].affine_inverse()
			if _independent.has(entry[0]):
				relative.append({"transform":delta})
			else:
				relative.append(delta)
		for id in entry[3]:
			var first_id: int=_gpu.add_instances(id,relative)
			if _independent.has(entry[0]):
				_independent[entry[0]].append(first_id)
			if first_id<0:
				push_warning("Animated instance budget exceeded.")
				return
			for copy in _tracks.get(entry[0],{}):
				var track: Array=_tracks[entry[0]][copy]
				if not _gpu.set_pose_track(first_id+copy,track[0],track[1],track[2]):
					push_warning("Invalid animation clip or GPU sample budget exceeded.")
					return
	for key in batches:
		var batch: Dictionary=batches[key]
		var reserve := mini(clampi(spare_instances,0,64),maxi(0,256-(_slot_ids.size()-dynamic_surfaces))) if automatic_scene else 0
		if batch.copies.is_empty() and reserve==0:
			continue
		var deltas := []
		for item in batch.copies:
			deltas.append(item[0].global_transform*item[1]*batch.basis.affine_inverse())
		for j in reserve:
			deltas.append(Transform3D.IDENTITY)
		var first: int=_gpu.add_instances(batch.id,deltas)
		if first<0 and reserve>0:
			deltas.resize(batch.copies.size())
			reserve=0
			if deltas.is_empty():
				continue
			first=_gpu.add_instances(batch.id,deltas)
		if first<0:
			push_warning("Instance batch exceeds renderer limits. Keeping Forward+ meshes.")
			return
		for k in batch.copies.size():
			var item: Array=batch.copies[k]
			var copy: MeshInstance3D=item[0]
			_instances.append([copy,batch.basis*item[1].affine_inverse(),copy.layers,[first+k],false,false,null,null,null,false,copy.cast_shadow])
			_last_poses.append(deltas[k])
		_free_slots[key]=[]
		for j in reserve:
			var id: int=first+batch.copies.size()+j
			_slot_ids.append(id)
			_free_slots[key].append({"key":key,"id":id,"index":_instances.size(),"basis":batch.basis})
			_instances.append([null,batch.basis,0,[id],false,false,null,null,null,false,0])
			_last_poses.append(Transform3D.IDENTITY)
	_images.clear()
	if _instances.is_empty():
		return
	if job:
		for i in _instances.size():
			var entry: Array=_instances[i]
			_gpu.watch_rigid_instance(entry[3][0],entry[0],entry[1],_last_poses[i])
		_watch_rigid=true
	var dims := get_viewport().get_visible_rect().size
	# Dispatches are bounded by pixel count. Preserve native 2560x1440.
	var scale := minf(clampf(resolution_scale,0.1,1.0),4096.0/maxf(dims.x,dims.y))
	scale=minf(scale,sqrt(8388608.0/maxf(1.0,dims.x*dims.y)))
	_resolution=Vector2i((dims*scale).floor()).maxi(1)
	_camera=get_viewport().get_camera_3d()
	var has_world_effects := false
	if native_composition:
		for env in get_tree().root.find_children("*","WorldEnvironment",true,false):
			if env.compositor and env.get_viewport()==get_viewport():
				has_world_effects=true
				break
	if native_composition and not has_world_effects and _camera and not _camera.compositor and get_viewport().msaa_3d==0 and not get_viewport().use_xr and RenderingServer.get_current_rendering_method()=="forward_plus":
		_effect=ClusterEffect.new()
		_effect.renderer=_gpu
		_effect.needs_motion_vectors=not preserve_scene_materials
		_compositor=Compositor.new()
		_compositor.compositor_effects=[_effect]
		_camera.compositor=_compositor
	_quad = MeshInstance3D.new()
	_quad.mesh = QuadMesh.new()
	_quad.mesh.size = Vector2(2,2)
	_quad.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_quad.gi_mode = GeometryInstance3D.GI_MODE_DISABLED
	_quad.extra_cull_margin = 16384
	_quad.visible = false
	var shader := Shader.new()
	shader.code = COMPOSE
	var mat := ShaderMaterial.new()
	mat.shader = shader
	_quad.material_override = mat
	add_child(_quad)
	if _watch_rigid and _gpu.has_method("initialize_step"):
		RenderingServer.call_on_render_thread(_start_step.bind(epoch))
	else:
		RenderingServer.call_on_render_thread(_start)
		set_process(true)

func _start_step(epoch: int):
	if epoch!=_build_epoch or not RenderingServer.get_rendering_device().has_feature(RenderingDevice.SUPPORTS_RAY_QUERY):
		return
	var status: int=_gpu.initialize_step(_resolution)
	if status<0:
		return
	_started=status==1
	_continue_start.call_deferred(epoch,_started)

func _continue_start(epoch: int, done: bool):
	if not is_inside_tree() or epoch!=_build_epoch:
		return
	if done:
		set_process(true)
	else:
		await get_tree().process_frame
		if is_inside_tree() and epoch==_build_epoch:
			RenderingServer.call_on_render_thread(_start_step.bind(epoch))

func _start():
	var rd := RenderingServer.get_rendering_device()
	if rd.has_feature(RenderingDevice.SUPPORTS_RAY_QUERY):
		_started = _gpu.initialize(_resolution)
	if not _started:
		set_process.call_deferred(false)
	else:
		for id in _slot_ids:
			_gpu.set_instance_enabled(id,false)

func _show_entry(entry: Array, value: bool):
	if preserve_scene_materials:
		return
	if is_instance_valid(entry[0]) and not entry[9]:
		var shadow_only := share_shadows and int(entry[10])!=GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		entry[0].cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_SHADOWS_ONLY if value and shadow_only else entry[10]
		entry[0].layers = 0 if value and not shadow_only else entry[2]

func _show_cluster(value: bool):
	if _enabled == value:
		return
	_enabled = value
	for entry in _instances:
		_show_entry(entry,value)
	if is_instance_valid(_quad):
		_quad.visible = value and not _effect
	if _effect:
		_effect.active=value

func _process(_delta):
	for kind in _warm_materials.keys():
		if Engine.get_process_frames()>=_warm_materials[kind].until:
			_warm_materials.erase(kind)
	var camera := get_viewport().get_camera_3d()
	if _effect and (_effect.failed or camera!=_camera or not is_instance_valid(_camera) or _camera.compositor!=_compositor):
		_detach()
		_quad.visible=_enabled and not preserve_scene_materials
	if _effect:
		_effect.clip=Vector2(camera.near,camera.far)
	if (preserve_scene_materials and not _effect) or not camera or camera.projection != Camera3D.PROJECTION_PERSPECTIVE:
		_show_cluster(false)
		return
	if not _update_segments():
		_show_cluster(false)
		return
	_drain_mesh_queue()
	var poses: Array[Transform3D] = []
	var animations := []
	var rigid_changes := {}
	if _watch_rigid:
		_gpu.poll_rigid_instances(camera.cull_mask,rigid_changes,_slot_changes)
	for entry in ([] if _watch_rigid else _instances):
		if typeof(entry[0])==TYPE_NIL:
			poses.append(Transform3D.IDENTITY)
			continue
		if not is_instance_valid(entry[0]):
			_show_cluster(false)
			return
		var n := entry[0] as MeshInstance3D
		var shown: bool = n.is_visible_in_tree() and ((camera.cull_mask & entry[2])!=0 or (entry[9] and entry[2]==0))
		var uid := n.get_instance_id()
		if _hidden.has(uid)==shown:
			if shown:
				_hidden.erase(uid)
			else:
				_hidden[uid]=true
			if _live_slots.has(uid):
				for slot in _live_slots[uid]:
					_slot_changes[slot.id]=shown
			else:
				for id in entry[3]:
					_slot_changes[id]=shown
		if not shown:
			poses.append(Transform3D.IDENTITY)
			continue
		var current := n.global_transform
		if is_zero_approx(current.basis.determinant()):
			_show_cluster(false)
			return
		poses.append(Transform3D.IDENTITY if current == entry[1] else current * entry[1].affine_inverse())
		if entry[4] or entry[5]:
			var palette: Array[Transform3D] = []
			var weights := PackedFloat32Array()
			if entry[4]:
				for j in n.get_blend_shape_count():
					weights.append(n.get_blend_shape_value(j))
			if entry[5]:
				var rig := entry[6] as Skeleton3D
				var skin := entry[7] as Skin
				if not is_instance_valid(rig):
					_show_cluster(false)
					return
				for j in (rig.get_bone_count() if gpu_hierarchy else entry[8].size()):
					palette.append(rig.get_bone_pose(j) if gpu_hierarchy else rig.get_bone_global_pose(entry[8][j])*skin.get_bind_pose(j))
			else:
				palette.append(Transform3D.IDENTITY)
			for id in entry[3]:
				animations.append([id,palette,weights,gpu_hierarchy and entry[5]])
			if _independent.has(n):
				for first_id in _independent[n]:
					for copy in _pose_copies[n].size():
						if _tracks[n].has(copy):
							if not weights.is_empty():
								animations.append([first_id+copy,[],_copy_weights[n].get(copy,weights)])
							continue
						if gpu_hierarchy and entry[5] and palette.size()==entry[6].get_bone_count():
							palette=[]
							for j in entry[8].size():
								palette.append(entry[6].get_bone_global_pose(entry[8][j])*entry[7].get_bind_pose(j))
						var custom: Array=_palettes[n].get(copy,palette)
						animations.append([first_id+copy,custom if custom.size()==palette.size() else palette,_copy_weights[n].get(copy,weights)])
	var updates := []
	for id in _graphs:
		_graphs[id].poll(id,updates)
	var lights := []
	for l in extra_lights:
		if not is_instance_valid(l) or not l.is_visible_in_tree() or l==key_light or is_zero_approx(l.light_energy):
			continue
		var type := 1 if l is DirectionalLight3D else (2 if l is SpotLight3D else 0)
		var extent: float = l.omni_range if type==0 else (l.spot_range if type==2 else 0.0)
		# Moving lights invalidate the shared page pool. Trace them directly
		# until the transform has been stationary for four frames.
		var paged := virtual_sun_shadows if type==1 else virtual_local_shadows
		if paged:
			var previous: Array=_light_history.get(l,[l.global_transform,4])
			var stable := mini(4,previous[1]+1) if previous[0].is_equal_approx(l.global_transform) else 0
			_light_history[l]=[l.global_transform,stable]
			paged=stable==4
		lights.append({"position":l.global_position, "power":l.light_color.srgb_to_linear()*l.light_energy*light_multiplier,
			"type":type,"virtual_shadow":paged,"angular_size":l.light_angular_distance if type==1 else 0.0,"direction":-l.global_basis.z,"range":extent,"cos_angle":cos(deg_to_rad(l.spot_angle)) if type==2 else 0.0})
		if lights.size()==32:
			break
	var fov := rad_to_deg(2.0*atan(1.0/absf(camera.get_camera_projection().y.y)))
	var power := Color.BLACK
	var pos := Vector3.ZERO
	if is_instance_valid(key_light) and key_light.is_visible_in_tree():
		power = key_light.light_color.srgb_to_linear()*key_light.light_energy*light_multiplier
		pos = key_light.global_position
	if not preserve_scene_materials:
		_quad.layers = camera.cull_mask
		_quad.global_position = camera.global_position
	_clip_time+=_delta
	RenderingServer.call_on_render_thread(_render.bind(camera.get_camera_transform(),fov,pixel_error,pos,power,poses,rigid_changes,animations,lights,updates,_slot_changes,_clip_time,_uploads,_retired_slots))
	_retired_slots={}
	_uploads={}
	_batch_images.clear()
	_slot_changes={}
	if _bound:
		_show_cluster(true)

func _render(camera: Transform3D, fov: float, error: float, light: Vector3, power: Color, poses: Array[Transform3D], rigid_changes: Dictionary, animations: Array, lights: Array, updates: Array, changes: Dictionary, clip_time: float, uploads: Dictionary, retired: Dictionary):
	if not _started:
		return
	_gpu.set_clip_time(clip_time)
	# Release the whole outgoing batch first. A replacement can consume
	# capacity returned by another slot in this same frame.
	for id in retired:
		_gpu.upload_surface(id,PackedVector3Array(),PackedVector3Array(),PackedVector2Array(),null,0.0,0.0)
	for id in uploads:
		var u: Array=uploads[id]
		var edges: PackedVector3Array=u[20] if u.size()>20 else PackedVector3Array()
		if not _gpu.upload_surface(id,u[0],u[1],u[2],u[3],u[4],u[5],edges):
			push_error("Dynamic ray surface upload failed")
			changes[id]=false
			continue
		_gpu.set_ray_only(id,not u[17])
		var optics: Array=u[18]
		if not optics.is_empty():
			if not _gpu.configure_patch(id,u[3]!=null,optics[0],optics[1],optics[2],optics[3],optics[4]):
				push_error("Invalid live glass parameters")
				changes[id]=false
				continue
		elif u[19]:
			_gpu.configure_patch(id,true,1.0,Color.WHITE,0.0,0.0,false)
		if u[13] and not _gpu.set_virtual_texture(id,u[13],u[16]):
			push_warning("Dynamic albedo exceeds the virtual texture budget")
		for channel in 2:
			if u[14+channel] and not _gpu.set_virtual_map(id,channel,u[14+channel],u[16]):
				push_warning("Dynamic material map exceeds the virtual texture budget")
		# A recycled slot must overwrite all scalar PBR parameters.
		_gpu.set_surface(id,u[9],u[10],u[11],u[12])
		_gpu.set_material(id,u[6],u[7],u[8])
	for id in changes:
		_gpu.set_instance_enabled(id,changes[id])
	for id in rigid_changes:
		_gpu.set_instance_transform(id,rigid_changes[id])
	for i in poses.size():
		if not poses[i].is_equal_approx(_last_poses[i]):
			for id in _instances[i][3]:
				_gpu.set_instance_transform(id,poses[i])
	_last_poses = poses
	for shape in animations:
		if not shape[2].is_empty():
			_gpu.set_morph_weights(shape[0],shape[2])
		if not shape[1].is_empty():
			if shape.size()>3 and shape[3]:
				_gpu.set_local_pose(shape[0],shape[1])
			else:
				_gpu.set_pose(shape[0],shape[1])
	for update in updates:
		_gpu.set_graph_value(update[0],update[1],update[2])
	_gpu.set_lights(lights)
	var color_rid: RID = _gpu.render(camera,fov,error,light,power,1)
	if inspect_frame:
		_capture_stats.call_deferred(_gpu.counters())
	if not _color.texture_rd_rid.is_valid():
		_color.texture_rd_rid = color_rid
		_depth.texture_rd_rid = _gpu.get_depth()
		_bind.call_deferred()

func _capture_stats(stats: PackedInt32Array):
	last_stats=stats

func _bind():
	if _retiring or not is_inside_tree():
		return
	_quad.material_override.set_shader_parameter("cluster_color",_color)
	_quad.material_override.set_shader_parameter("cluster_z",_depth)
	_bound = true

func is_rendering() -> bool:
	return _enabled

func is_native() -> bool:
	return _effect!=null and _effect.submitted and _enabled

func _detach():
	if _effect:
		_effect.active=false
		if is_instance_valid(_camera) and _camera.compositor==_compositor:
			_camera.compositor=null
		_effect=null
		_compositor=null

func _exit_tree():
	_stop_builder()
	_clear_images()
	if get_tree().node_added.is_connected(_added):
		get_tree().node_added.disconnect(_added)
		get_tree().node_removed.disconnect(_removed)
	if _retiring:
		return
	_detach()
	_show_cluster(false)
	_color.texture_rd_rid = RID()
	_depth.texture_rd_rid = RID()
	if _gpu:
		# Queued method callables do not retain their target. Capture the
		# renderer through the last submitted frame and the release command.
		var renderer := _gpu
		RenderingServer.call_on_render_thread(func(): renderer.release())
