#include "cluster_renderer_rd.h"
#include "cluster_shaders.h"
#include "core/object/callable_mp.h"
#include "core/io/compression.h"
#include "core/object/worker_thread_pool.h"
#include "virtual_mesh_3d.h"
#include "scene/3d/multimesh_instance_3d.h"
#include "core/os/os.h"
#include "servers/rendering/rendering_server.h"
#include <zstd.h>
#ifdef VULKAN_ENABLED
#include "drivers/vulkan/godot_vulkan.h"
#include "drivers/vulkan/rendering_device_driver_vulkan.h"
#endif

void ClusterRendererRD::_bind_methods() {
	ClassDB::bind_method(D_METHOD("initialize_step", "resolution"), &ClusterRendererRD::initialize_step);
	ClassDB::bind_method(D_METHOD("watch_scene_source", "id", "node", "copy", "origin"), &ClusterRendererRD::watch_scene_source);
	ClassDB::bind_method(D_METHOD("watch_rigid_instance", "id", "node", "origin", "delta"), &ClusterRendererRD::watch_rigid_instance);
	ClassDB::bind_method(D_METHOD("poll_rigid_instances", "mask", "poses", "visibility"), &ClusterRendererRD::poll_rigid_instances);
	ClassDB::bind_method(D_METHOD("prepare_rigid_lighting", "orm", "normal"), &ClusterRendererRD::prepare_rigid_lighting);
	ClassDB::bind_method(D_METHOD("prepare_static_shaders"), &ClusterRendererRD::prepare_static_shaders);
	ClassDB::bind_method(D_METHOD("add_mesh_arrays", "arrays", "transform", "color", "emission", "roughness"), &ClusterRendererRD::add_mesh_arrays);
	ClassDB::bind_method(D_METHOD("set_ray_geometry", "id", "alpha", "opacity", "cutoff", "height", "scale"), &ClusterRendererRD::set_ray_geometry);
	ClassDB::bind_method(D_METHOD("set_ray_shader", "id", "body"), &ClusterRendererRD::set_ray_shader);
	ClassDB::bind_method(D_METHOD("set_ray_stream_budget", "triangles", "per_mesh", "depth"), &ClusterRendererRD::set_ray_stream_budget);
	ClassDB::bind_method(D_METHOD("set_shadow_capacity", "pages"), &ClusterRendererRD::set_shadow_capacity);
	ClassDB::bind_method(D_METHOD("set_ray_only", "id", "enabled"), &ClusterRendererRD::set_ray_only);
	ClassDB::bind_method(D_METHOD("add_instances", "source", "transforms"), &ClusterRendererRD::add_instances);
	ClassDB::bind_method(D_METHOD("set_graph_value", "id", "node", "value"), &ClusterRendererRD::set_graph_value);
	ClassDB::bind_method(D_METHOD("get_motion"), &ClusterRendererRD::get_motion);
	ClassDB::bind_method(D_METHOD("composite_scene", "color", "depth", "velocity", "size", "near_plane", "far_plane", "projection_offset"), &ClusterRendererRD::composite_scene, DEFVAL(Vector2()));
	ClassDB::bind_method(D_METHOD("set_virtual_map", "id", "channel", "image", "slots"), &ClusterRendererRD::set_virtual_map);
	ClassDB::bind_method(D_METHOD("set_morph_weights", "id", "weights"), &ClusterRendererRD::set_morph_weights);
	ClassDB::bind_method(D_METHOD("set_morphs", "id", "positions", "normals"), &ClusterRendererRD::set_morphs);
	ClassDB::bind_method(D_METHOD("set_graph", "id", "nodes"), &ClusterRendererRD::set_graph);
	ClassDB::bind_method(D_METHOD("set_virtual_texture", "id", "image", "slots"), &ClusterRendererRD::set_virtual_texture);
	ClassDB::bind_method(D_METHOD("set_joint_tree", "id", "parents", "indices", "inverse_binds", "margin"), &ClusterRendererRD::set_joint_tree);
	ClassDB::bind_method(D_METHOD("set_local_pose", "id", "pose"), &ClusterRendererRD::set_local_pose);
	ClassDB::bind_method(D_METHOD("add_surface_slot", "triangles"), &ClusterRendererRD::add_surface_slot);
	ClassDB::bind_method(D_METHOD("reserve_surface", "id"), &ClusterRendererRD::reserve_surface);
	ClassDB::bind_method(D_METHOD("configure_patch", "id", "stitched", "opacity", "tint", "ior", "thickness", "volume"), &ClusterRendererRD::configure_patch);
	ClassDB::bind_method(D_METHOD("upload_surface", "id", "vertices", "normals", "uv", "height", "scale", "pixels", "edges"), &ClusterRendererRD::upload_surface, DEFVAL(PackedVector3Array()));
	ClassDB::bind_method(D_METHOD("set_ray_volume", "id"), &ClusterRendererRD::set_ray_volume);
	ClassDB::bind_method(D_METHOD("set_pose_track", "id", "frames", "rate", "phase"), &ClusterRendererRD::set_pose_track);
	ClassDB::bind_method(D_METHOD("set_clip_time", "seconds"), &ClusterRendererRD::set_clip_time);
	ClassDB::bind_method(D_METHOD("set_ray_transmission", "id", "tint", "ior", "thickness"), &ClusterRendererRD::set_ray_transmission);
	ClassDB::bind_method(D_METHOD("set_pose", "id", "pose"), &ClusterRendererRD::set_pose);
	ClassDB::bind_method(D_METHOD("set_skin", "id", "indices", "weights", "bones"), &ClusterRendererRD::set_skin);
	ClassDB::bind_method(D_METHOD("load_archive", "path"), &ClusterRendererRD::load_archive);
	ClassDB::bind_method(D_METHOD("save_archive", "path"), &ClusterRendererRD::save_archive);
	ClassDB::bind_method(D_METHOD("set_out_of_core", "enabled"), &ClusterRendererRD::set_out_of_core);
	ClassDB::bind_method(D_METHOD("set_instance_enabled", "id", "enabled"), &ClusterRendererRD::set_instance_enabled);
	ClassDB::bind_method(D_METHOD("set_instance_transform", "id", "transform"), &ClusterRendererRD::set_instance_transform);
	ClassDB::bind_method(D_METHOD("deform", "id", "positions", "normals"), &ClusterRendererRD::deform);
	ClassDB::bind_method(D_METHOD("configure_scene", "sky", "primary_count"), &ClusterRendererRD::configure_scene);
	ClassDB::bind_method(D_METHOD("set_lights", "lights"), &ClusterRendererRD::set_lights);
	ClassDB::bind_method(D_METHOD("set_surface", "id", "metallic", "specular", "clearcoat", "normal_scale"), &ClusterRendererRD::set_surface);
	ClassDB::bind_method(D_METHOD("set_map", "id", "channel", "image"), &ClusterRendererRD::set_map);
	ClassDB::bind_method(D_METHOD("set_texture", "id", "image"), &ClusterRendererRD::set_texture);
	ClassDB::bind_method(D_METHOD("set_live_budget", "triangles", "max_split", "retention_frames"), &ClusterRendererRD::set_live_budget);
	ClassDB::bind_method(D_METHOD("set_budget", "triangles"), &ClusterRendererRD::set_budget);
	ClassDB::bind_method(D_METHOD("set_features", "mask"), &ClusterRendererRD::set_features);
	ClassDB::bind_method(D_METHOD("get_depth"), &ClusterRendererRD::get_depth);
	ClassDB::bind_method(D_METHOD("add_mesh", "mesh", "transform", "color", "emission", "roughness"), &ClusterRendererRD::add_mesh);
	ClassDB::bind_method(D_METHOD("initialize", "size"), &ClusterRendererRD::initialize);
	ClassDB::bind_method(D_METHOD("set_offset", "id", "offset"), &ClusterRendererRD::set_offset);
	ClassDB::bind_method(D_METHOD("set_material", "id", "color", "emission", "roughness"), &ClusterRendererRD::set_material);
	ClassDB::bind_method(D_METHOD("render", "camera", "fov", "pixel_error", "light", "power", "mode"), &ClusterRendererRD::render);
	ClassDB::bind_method(D_METHOD("counters"), &ClusterRendererRD::counters);
	ClassDB::bind_method(D_METHOD("release"), &ClusterRendererRD::release);
}

int ClusterRendererRD::append_source(const Transform3D &p_transform, int p_vertices, bool p_slot) {
	const int material = materials.size();
	starts.push_back(leaves.size());
	full_detail.push_back(p_slot || (feature_mask & 64) != 0);
	ray_only.push_back(p_slot);
	transforms.push_back(Transform3D());
	original.push_back(p_transform);
	vertex_counts.push_back(p_vertices);
	materials.push_back(MaterialData());
	bone_base.push_back(0);
	bone_count.push_back(0);
	texture_ids.push_back(ObjectID());
	images.push_back(Ref<Image>());
	set_instance_transform(material, Transform3D());
	set_surface(material, 0, 0.5f, 0, 1);
	return material;
}

int ClusterRendererRD::add_mesh(const Ref<Mesh> &p_mesh, const Transform3D &p_transform, Color p_color, Color p_emission, float p_roughness) {
	ERR_FAIL_COND_V(loaded || !clone_pages.is_empty() || !resources.is_empty() || p_mesh.is_null() || Math::is_zero_approx(p_transform.basis.determinant()), -1);
	ERR_FAIL_COND_V(p_mesh->get_surface_count() != 1 || p_mesh->surface_get_primitive_type(0) != Mesh::PRIMITIVE_TRIANGLES || p_mesh->get_blend_shape_count(), -1);
	return add_mesh_arrays(p_mesh->surface_get_arrays(0), p_transform, p_color, p_emission, p_roughness);
}

// Streamed pages are short lived. Reuse the work space across a mesh and
// favor encoding latency over compression ratio. Each frame is still a
// standalone Zstandard stream for random reads and existing archive tools.
struct ClusterRendererRD::PageEncoder {
	ZSTD_CCtx *context = nullptr;
	PackedByteArray packed;
	~PageEncoder() { ZSTD_freeCCtx(context); }
};

// A worker can consume an immutable CPU snapshot without touching the source mesh or its RID.
int ClusterRendererRD::add_mesh_arrays(const Array &p_arrays, const Transform3D &p_transform, Color p_color, Color p_emission, float p_roughness) {
	ERR_FAIL_COND_V(loaded || !clone_pages.is_empty() || !resources.is_empty() || Math::is_zero_approx(p_transform.basis.determinant()), -1);
	ERR_FAIL_COND_V(p_arrays.size() != Mesh::ARRAY_MAX || p_arrays[Mesh::ARRAY_VERTEX].get_type() != Variant::PACKED_VECTOR3_ARRAY, -1);
	const int count = PackedVector3Array(p_arrays[Mesh::ARRAY_VERTEX]).size();
	const PackedVector3Array input_normals = p_arrays[Mesh::ARRAY_NORMAL];
	const PackedVector2Array input_uv = p_arrays[Mesh::ARRAY_TEX_UV];
	ERR_FAIL_COND_V((!input_normals.is_empty() && input_normals.size() != count) || (!input_uv.is_empty() && input_uv.size() != count), -1);
	VirtualMesh3D *mesh = memnew(VirtualMesh3D);
	const PackedVector3Array positions = p_arrays[Mesh::ARRAY_VERTEX];
	const PackedInt32Array indices = p_arrays[Mesh::ARRAY_INDEX];
	const bool share = lighting_build.thread.is_started() && count > 0;
	const MeshCut *cut = share ? mesh_cuts.getptr(positions.ptr()) : nullptr;
	if (cut && cut->indices.ptr() == indices.ptr()) {
		// Topology depends on positions and indices only. The per-instance
		// transform, normals, UVs and material are still applied below.
		mesh->arrays = p_arrays;
		mesh->pages = cut->pages;
	} else {
		mesh->build_arrays(p_arrays);
		if (share && !mesh->pages.is_empty()) {
			mesh_cuts.insert(positions.ptr(), { positions, indices, mesh->pages });
		}
	}
	if (mesh->pages.is_empty()) {
		memdelete(mesh);
		return -1;
	}
	const int material = append_source(p_transform, PackedVector3Array(mesh->arrays[Mesh::ARRAY_VERTEX]).size(), false);
	const PackedVector2Array texcoords = mesh->arrays[Mesh::ARRAY_TEX_UV];
	set_material(material, p_color, p_emission, p_roughness);
	const PackedVector3Array vertices = mesh->arrays[Mesh::ARRAY_VERTEX];
	const PackedVector3Array normals = mesh->arrays[Mesh::ARRAY_NORMAL];
	const Basis normal_transform = p_transform.basis.inverse().transposed();
	const Vector3 scale = p_transform.basis.get_scale().abs();
	// Vertices are shared by leaf triangles and several levels of proxies.
	// Cache the transformed attributes for this source only. Keep sparse
	// subsets on the per-corner path to avoid staging unused vertex pools.
	struct Corner {
		F4 position, normal;
	};
	Vector<Corner> corners;
	const Vector<int> source_indices = mesh->arrays[Mesh::ARRAY_INDEX];
	if (!normals.is_empty() && (source_indices.is_empty() || vertices.size() <= source_indices.size())) {
		corners.resize(vertices.size());
		Corner *out = corners.ptrw();
		for (int i = 0; i < vertices.size(); i++) {
			out[i].position = F4(p_transform.xform(vertices[i]), material);
			out[i].normal = F4(normal_transform.xform(normals[i]).normalized(), i);
		}
	}
	const int base = pages.size();
	PageEncoder encoder;
	pages.resize(base + mesh->pages.size());
	if (!disk) {
		remaps.resize(pages.size());
	}
	pages.write[base].parent = -1;
	for (int i = 0; i < mesh->pages.size(); i++) {
		const VirtualMesh3D::Page &source = mesh->pages[i];
		Cluster &page = pages.write[base + i];
		bool leaf = source.left < 0;
		page.left = leaf ? 0 : base + source.left;
		page.right = leaf ? 0 : base + source.right;
		if (!leaf) {
			pages.write[base + source.left].parent = base + i;
			pages.write[base + source.right].parent = base + i;
		}
		if (leaf) {
			input_faces += source.triangles;
		}
		Vector<Triangle> staging;
		Vector<Triangle> &dst = disk ? staging : (leaf ? leaves : proxies);
		if (!disk) {
			remaps.write[base + i] = source.indices;
		}
		page.first = dst.size() | (leaf ? 0u : 0x80000000u);
		page.count = source.triangles;
		page.material = material;
		page.error = leaf ? 0.0f : source.error * scale[scale.max_axis_index()];
		AABB bounds = p_transform.xform(source.bounds);
		page.sphere = F4(bounds.get_center(), bounds.size.length() * 0.5f);
		const int offset = dst.size();
		dst.resize(offset + source.triangles);
		Triangle *output_triangles = dst.ptrw() + offset;
		for (int j = 0; j < source.indices.size(); j += 3) {
			Triangle triangle = {};
			if (!texcoords.is_empty()) {
				Vector2 a = texcoords[source.indices[j]];
				Vector2 b = texcoords[source.indices[j + 1]];
				Vector2 c = texcoords[source.indices[j + 2]];
				triangle.uv[0] = F4(Vector3(a.x, a.y, b.x), b.y);
				triangle.uv[1] = F4(Vector3(c.x, c.y, 0), 0);
			}
			Vector3 face;
			if (normals.is_empty()) {
				face = Plane(vertices[source.indices[j]], vertices[source.indices[j + 1]], vertices[source.indices[j + 2]]).normal;
			}
			for (int k = 0; k < 3; k++) {
				int index = source.indices[j + k];
				if (!corners.is_empty()) {
					triangle.position[k] = corners[index].position;
					triangle.normal[k] = corners[index].normal;
					continue;
				}
				triangle.position[k] = F4(p_transform.xform(vertices[index]), material);
				Vector3 n = normals.is_empty() ? face : normals[index];
				triangle.normal[k] = F4(normal_transform.xform(n).normalized(), index);
			}
			output_triangles[j / 3] = triangle;
		}
		if (disk) {
			if (!store_page(staging.ptr(), staging.size(), page.parent < 0, encoder)) {
				memdelete(mesh);
				ERR_FAIL_V_MSG(-1, "Unable to write the cluster archive. Discard this renderer.");
			}
			// Animated ray sources can retain all leaves while raster pages stream.
			int depth = 0;
			for (int p = page.parent; p >= 0; p = pages[p].parent) {
				depth++;
			}
			if (full_detail[material] ? leaf : (depth == 2 || (leaf && depth < 2))) {
				leaves.append_array(staging);
			}
		}
	}
	memdelete(mesh);
	return material;
}

void ClusterRendererRD::set_live_budget(int p_triangles, int p_split, int p_retention) {
	ERR_FAIL_COND(!resources.is_empty());
	live_limit = CLAMP(p_triangles, 1, 3000000);
	split_limit = CLAMP(p_split, 1, 64);
	retain_frames = CLAMP(p_retention, 0, 600);
}

void ClusterRendererRD::set_budget(int p_triangles) {
	ERR_FAIL_COND(!resources.is_empty());
	budget = CLAMP(p_triangles, 1, 4000000);
}

bool ClusterRendererRD::set_ray_stream_budget(int p_total, int p_per_mesh, int p_depth) {
	if (!resources.is_empty() || p_total < 1 || p_total > 262144 || p_per_mesh < 1 || p_per_mesh > MIN(p_total, 32768) ||
			p_depth < 1 || p_depth > 16) {
		return false;
	}
	ray_budget = p_total;
	cut_limit = p_per_mesh;
	cut_depth = p_depth;
	return true;
}

void ClusterRendererRD::set_texture(int p_id, const Ref<Image> &p_image) {
	ERR_FAIL_COND(!resources.is_empty() || p_image.is_null() || p_image->is_empty());
	ERR_FAIL_INDEX(p_id, starts.size());
	MaterialData &m = materials.write[p_id];
	ERR_FAIL_COND(m.reserved);
	for (int i = 0; i < images.size(); i++) {
		if (images[i] == p_image) {
			m.atlas = materials[i].atlas;
			m.w = materials[i].w;
			m.h = materials[i].h;
			images.write[p_id] = p_image;
			return;
		}
	}
	Ref<Image> image = p_image->duplicate();
	ERR_FAIL_COND(image->is_compressed() && image->decompress() != OK);
	image->clear_mipmaps();
	image->convert(Image::FORMAT_RGBA8);
	int side = MAX(image->get_width(), image->get_height());
	if (side > 2048) {
		image->resize(MAX(1, image->get_width() * 2048 / side), MAX(1, image->get_height() * 2048 / side));
	}
	int n = image->get_width() * image->get_height();
	ERR_FAIL_COND(pixels.size() + n > 16777216);
	m.atlas = pixels.size();
	m.w = image->get_width();
	m.h = image->get_height();
	pixels.resize(m.atlas + n);
	memcpy(pixels.ptrw() + m.atlas, image->get_data().ptr(), n * 4);
	images.write[p_id] = p_image;
}

void ClusterRendererRD::set_material(int p_id, Color p_color, Color p_emission, float p_roughness) {
	static_dirty = true;
	ERR_FAIL_INDEX(p_id, materials.size());
	MaterialData &m = materials.write[p_id];
	m.color = F4(Vector3(p_color.r, p_color.g, p_color.b), CLAMP(p_roughness, 0.0f, 1.0f));
	// Before textured() replaces W with occlusion, use it as the exact
	// 24-bit frame stamp of an edit. Zero means no runtime edit.
	edited_material |= ready;
	m.emission = F4(Vector3(p_emission.r, p_emission.g, p_emission.b), ready ? float(1u + (frame & 0xffffffu)) : 0.0f);
	if (ready) {
		RD::get_singleton()->buffer_update(material_buffer, p_id * sizeof(m), sizeof(m), &m);
	}
}

void ClusterRendererRD::set_offset(int p_id, Vector3 p_offset) {
	ERR_FAIL_INDEX(p_id, transforms.size());
	Transform3D delta = transforms[p_id];
	delta.origin = p_offset;
	set_instance_transform(p_id, delta);
}

// Keep the BLAS and page references alive while an instance is hidden.
// Hide its raster page and exclude the instance from every ray query.
void ClusterRendererRD::set_instance_enabled(int p_id, bool p_enabled) {
	ERR_FAIL_INDEX(p_id, instances.size());
	ERR_FAIL_COND(!ready);
	if (bool(instances[p_id].mask) == p_enabled) {
		return;
	}
	if (patches.has(p_id)) {
		invalidate_plan();
	}
	instances.write[p_id].mask = p_enabled ? 0xff : 0;
	set_instance_transform(p_id, transforms[p_id]);
	shadow_valid = false;
	world_valid = false;
	history_valid = false;
}

void ClusterRendererRD::watch_rigid_instance(int p_id, Object *p_node, Transform3D p_origin, Transform3D p_delta) {
	ERR_FAIL_COND(!Thread::is_main_thread() || !Object::cast_to<MeshInstance3D>(p_node));
	ERR_FAIL_COND(!p_origin.is_finite() || Math::is_zero_approx(p_origin.basis.determinant()));
	ERR_FAIL_INDEX(p_id, transforms.size());
	rigid_watch.push_back({ p_node->get_instance_id(), p_id, p_origin, p_delta, true });
}

void ClusterRendererRD::watch_scene_source(int p_id, Object *p_node, int p_copy, Transform3D p_origin) {
	ERR_FAIL_COND(!Thread::is_main_thread() || !Object::cast_to<GeometryInstance3D>(p_node));
	ERR_FAIL_COND(p_copy < -1 || (p_copy >= 0 && !Object::cast_to<MultiMeshInstance3D>(p_node)));
	ERR_FAIL_COND(!p_origin.is_finite() || Math::is_zero_approx(p_origin.basis.determinant()));
	ERR_FAIL_INDEX(p_id, transforms.size());
	rigid_watch.push_back({ p_node->get_instance_id(), p_id, p_origin, Transform3D(), true, p_copy });
}

void ClusterRendererRD::poll_rigid_instances(uint32_t p_mask, Dictionary p_poses, Dictionary p_visibility) {
	ERR_FAIL_COND(!Thread::is_main_thread());
	for (RigidWatch &entry : rigid_watch) {
		GeometryInstance3D *node = Object::cast_to<GeometryInstance3D>(ObjectDB::get_instance(entry.node));
		bool visible_now = node && node->is_inside_tree() && node->is_visible_in_tree() && (node->get_layer_mask() & p_mask);
		Transform3D current;
		if (visible_now) {
			current = node->get_global_transform();
			if (entry.copy >= 0) {
				Ref<MultiMesh> mm = Object::cast_to<MultiMeshInstance3D>(node)->get_multimesh();
				visible_now = mm.is_valid() && mm->get_transform_format() == MultiMesh::TRANSFORM_3D &&
						entry.copy < mm->get_instance_count() && (mm->get_visible_instance_count() < 0 || entry.copy < mm->get_visible_instance_count());
				if (visible_now) {
					// Reading back a transform synchronizes the rendering server.
					// Reuse the CPU pose until the resource changes or is replaced.
					if (entry.source != mm->get_instance_id() || entry.revision != mm->get_transform_revision()) {
						entry.source = mm->get_instance_id();
						entry.revision = mm->get_transform_revision();
						entry.local = mm->get_instance_transform(entry.copy);
					}
					current *= entry.local;
				}
			}
		}
		if (visible_now) {
			if (!current.is_finite() || Math::is_zero_approx(current.basis.determinant())) {
				visible_now = false;
			} else {
				const Transform3D delta = current == entry.origin ? Transform3D() : current * entry.origin.affine_inverse();
				if (!delta.is_equal_approx(entry.delta)) {
					entry.delta = delta;
					p_poses[entry.id] = delta;
				}
			}
		}
		if (visible_now != entry.visible) {
			entry.visible = visible_now;
			p_visibility[entry.id] = visible_now;
		}
	}
}

void ClusterRendererRD::set_instance_transform(int p_id, Transform3D p_transform) {
	static_dirty = true;
	ERR_FAIL_INDEX(p_id, transforms.size());
	ERR_FAIL_COND(!p_transform.is_finite() || Math::is_zero_approx(p_transform.basis.determinant()));
	if (ready && transforms[p_id] != p_transform) {
		dynamic_refresh = 4;
	}
	if (ready && shadow_valid && transforms[p_id] != p_transform) {
		if (dirty_count >= 64) {
			shadow_valid = false;
		} else {
			// Invalidate both the vacated footprint and the new caster footprint.
			int source = p_id < starts.size() ? p_id : int(table[clone_pages[p_id - starts.size()]].material);
			for (const Transform3D &pose : { transforms[p_id], p_transform }) {
				AABB box = pose.xform(caster_bounds[source]);
				shadow_updates[++dirty_count] = F4(box.get_center(), box.size.length() * 0.5f);
			}
		}
	}
	transforms.write[p_id] = p_transform;
	MaterialData &m = materials.write[p_id];
	m.offset = F4(p_transform.origin, m.offset.w);
	Vector3 scales = p_transform.basis.get_scale().abs();
	float scale = scales[scales.max_axis_index()];
	for (int i = 0; i < 3; i++) {
		m.axes[i] = F4(p_transform.basis.get_column(i), scale);
	}
	if (p_id >= starts.size() && bone_count[p_id]) {
		int source = pages[clone_pages[p_id - starts.size()]].material;
		m.axes[2].w = -float(bone_base[p_id] - bone_base[source]);
	}
	// Negative scale hides the original hierarchy. -2 enables only its
	// tessellated alias page while the corresponding TLAS instance is live.
	if (patches.has(p_id)) {
		// Pack the draw offset into the unused scale component of a rigid patch.
		const Patch &patch = patches[p_id];
		plan_dirty = true;
		m.axes[1].w = !ready || !instances[p_id].mask || !patch.active_faces ? -3 : (ray_only[p_id] ? -4 : -2);
		m.axes[2].w = patch.offset == UINT32_MAX ? 0 : patch.offset;
	} else if (ray_only[p_id] || (ready && !instances[p_id].mask)) {
		m.axes[1].w = -1;
	}
	if (ready) {
		instances.write[p_id].transform = p_transform;
		RD::get_singleton()->buffer_update(material_buffer, p_id * sizeof(m), sizeof(m), &m);
		moved = true;
	}
}

// Fixed-topology vertex animation. Original indices apply to every cut.
void ClusterRendererRD::deform(int p_id, const PackedVector3Array &p_positions, const PackedVector3Array &p_normals) {
	ERR_FAIL_INDEX(p_id, starts.size());
	ERR_FAIL_COND(!ready || disk || patches.has(p_id) || bone_count[p_id] || p_positions.size() != vertex_counts[p_id] || p_normals.size() != p_positions.size());
	RD *rd = RD::get_singleton();
	const Basis normals = original[p_id].basis.inverse().transposed();
	for (int i = 0; i < table.size(); i++) {
		Cluster &page = table.write[i];
		if (page.material != uint32_t(p_id)) {
			continue;
		}
		Triangle *dst = (page.left ? proxies.ptrw() : leaves.ptrw()) + (page.source & 0x7fffffffu);
		AABB bounds;
		for (int j = 0; j < remaps[i].size(); j++) {
			int index = remaps[i][j];
			Vector3 p = original[p_id].xform(p_positions[index]);
			dst[j / 3].position[j % 3] = F4(p, p_id);
			dst[j / 3].normal[j % 3] = F4(normals.xform(p_normals[index]).normalized(), index);
			if (j == 0) {
				bounds.position = p;
			}
			bounds.expand_to(p);
		}
		page.sphere = F4(bounds.get_center(), bounds.size.length() * 0.5f);
		if (page.first != UINT32_MAX) {
			rd->buffer_update(bind_pages.is_valid() ? bind_pages : raster_pages, page.first * sizeof(Triangle), page.count * sizeof(Triangle), dst);
		}
	}
	rd->buffer_update(metadata, 0, table.size() * sizeof(Cluster), table.ptr());
	uint32_t start = starts[p_id];
	uint32_t count = source_count(p_id);
	// CPU-deformed surfaces are unskinned, even in mixed scenes.
	// The BLAS and lighting shader now consume the same triangle buffer.
	rd->buffer_update(triangles, ray_offsets[p_id] * sizeof(Triangle), count * sizeof(Triangle), leaves.ptr() + start);
	const F4 &first = leaves[start].position[0];
	AABB updated(Vector3(first.x, first.y, first.z), Vector3());
	for (uint32_t i = 0; i < count; i++) {
		for (const F4 &point : leaves[start + i].position) {
			Vector3 pos(point.x, point.y, point.z);
			updated.expand_to(pos);
		}
	}
	caster_bounds.write[p_id] = updated;
	shadow_valid = false;
	ERR_FAIL_COND(rd->blas_build(instances[p_id].blas) != OK);
	moved = true;
}

void ClusterRendererRD::set_surface(int p_id, float p_metallic, float p_specular, float p_clearcoat, float p_normal_scale) {
	static_dirty = true;
	ERR_FAIL_INDEX(p_id, materials.size());
	MaterialData &m = materials.write[p_id];
	m.pbr = F4(Vector3(CLAMP(p_metallic, 0.0f, 1.0f), CLAMP(p_specular, 0.0f, 1.0f), CLAMP(p_clearcoat, 0.0f, 1.0f)), CLAMP(p_normal_scale, -4.0f, 4.0f));
	if (ready) {
		edited_material = true;
		m.emission.w = float(1u + (frame & 0xffffffu));
		RD::get_singleton()->buffer_update(material_buffer, p_id * sizeof(m), sizeof(m), &m);
	}
}

void ClusterRendererRD::set_map(int p_id, int p_channel, const Ref<Image> &p_image) {
	ERR_FAIL_INDEX(p_id, materials.size());
	ERR_FAIL_INDEX(p_channel, 2);
	ERR_FAIL_COND(!resources.is_empty() || p_image.is_null() || p_image->is_empty());
	Ref<Image> image = p_image->duplicate();
	ERR_FAIL_COND(image->is_compressed() && image->decompress() != OK);
	image->clear_mipmaps();
	image->convert(Image::FORMAT_RGBA8);
	int side = MAX(image->get_width(), image->get_height());
	if (side > 2048) {
		image->resize(MAX(1, image->get_width() * 2048 / side), MAX(1, image->get_height() * 2048 / side));
	}
	int n = image->get_width() * image->get_height();
	ERR_FAIL_COND(pixels.size() + n > 16777216);
	uint32_t *map = materials.write[p_id].maps[p_channel];
	map[0] = pixels.size();
	map[1] = image->get_width();
	map[2] = image->get_height();
	pixels.resize(map[0] + n);
	memcpy(pixels.ptrw() + map[0], image->get_data().ptr(), n * 4);
}

// Native transparent surfaces stay in Forward+. Their ray proxies may
// reject hits or move vertices before the BLAS and caster bounds are built.
bool ClusterRendererRD::set_ray_geometry(int p_id, const Ref<Image> &p_alpha, float p_opacity, float p_cutoff, const Ref<Image> &p_height, float p_scale) {
	ERR_FAIL_INDEX_V(p_id, starts.size(), false);
	if (!resources.is_empty() || !clone_pages.is_empty() || !ray_only[p_id] || coverage_info.has(p_id) ||
			!Math::is_finite(p_scale) || !Math::is_finite(p_opacity) || !Math::is_finite(p_cutoff) ||
			p_opacity < 0 || p_opacity > 1 || p_cutoff < 0 || p_cutoff > 1 ||
			(p_alpha.is_valid() && (p_alpha->is_empty() || p_alpha->is_compressed())) ||
			(p_height.is_valid() && (p_height->is_empty() || p_height->is_compressed()))) {
		return false;
	}
	int w = p_alpha.is_valid() ? p_alpha->get_width() : 0;
	int h = p_alpha.is_valid() ? p_alpha->get_height() : 0;
	if (coverage.size() + int64_t(w) * h + 9 > 16000000) {
		return false;
	}
	coverage_info.insert(p_id, coverage.size());
	coverage.push_back(p_opacity);
	coverage.push_back(p_cutoff);
	coverage.push_back(w);
	coverage.push_back(h);
	for (int j = 0; j < 5; j++) {
		coverage.push_back(0);
	}
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			coverage.push_back(p_alpha->get_pixel(x, y).a);
		}
	}
	if (p_height.is_valid() && p_scale != 0) {
		displaced++;
		for (uint32_t i = 0; i < source_count(p_id); i++) {
			Triangle &t = leaves.write[starts[p_id] + i];
			Vector2 uv[3] = { { t.uv[0].x, t.uv[0].y }, { t.uv[0].z, t.uv[0].w }, { t.uv[1].x, t.uv[1].y } };
			for (int j = 0; j < 3; j++) {
				int x = Math::posmod(int(Math::floor(uv[j].x * p_height->get_width())), p_height->get_width());
				int y = Math::posmod(int(Math::floor(uv[j].y * p_height->get_height())), p_height->get_height());
				float distance = p_scale * p_height->get_pixel(x, y).r;
				F4 &point = t.position[j];
				point.x += distance * t.normal[j].x;
				point.y += distance * t.normal[j].y;
				point.z += distance * t.normal[j].z;
			}
		}
	}
	return true;
}

bool ClusterRendererRD::set_ray_transmission(int p_id, Color p_tint, float p_ior, float p_thickness) {
	if (!resources.is_empty() || !coverage_info.has(p_id) || !Vector3(p_tint.r, p_tint.g, p_tint.b).is_finite() ||
			!Math::is_finite(p_ior) || p_ior < 1 || p_ior > 4 || !Math::is_finite(p_thickness) || p_thickness <= 0 || p_thickness > 100) {
		return false;
	}
	int k = coverage_info[p_id] + 4;
	if (!coverage[k]) {
		glass_count++;
	}
	coverage.write[k] = p_ior;
	coverage.write[k + 1] = p_thickness;
	for (int j = 0; j < 3; j++) {
		coverage.write[k + 2 + j] = CLAMP(p_tint[j], 0.0f, 1.0f);
	}
	return true;
}

bool ClusterRendererRD::set_ray_volume(int p_id) {
	if (!resources.is_empty() || !coverage_info.has(p_id)) {
		return false;
	}
	int k = coverage_info[p_id] + 5;
	if (coverage[k] <= 0) {
		return false;
	}
	coverage.write[k] = -1;
	volume_count++;
	return true;
}

static void pack_joint(float *p_out, const Transform3D &p_transform, int p_index) {
	for (int j = 0; j < 4; j++) {
		Vector3 axis = j == 3 ? p_transform.origin : p_transform.basis.get_column(j);
		for (int k = 0; k < 3; k++) {
			p_out[j * 4 + k] = axis[k];
		}
		p_out[j * 4 + 3] = j == 3 ? p_index : 0;
	}
}

bool ClusterRendererRD::set_joint_tree(int p_id, const PackedInt32Array &p_parents, const PackedInt32Array &p_indices, const Array &p_inverse, float p_margin) {
	if (!resources.is_empty() || p_id < 0 || p_id >= starts.size() || rigs.has(p_id) || !bone_count[p_id] ||
			p_indices.size() != bone_count[p_id] || p_inverse.size() != p_indices.size() || p_parents.is_empty() ||
			locals.size() + p_parents.size() > 1000000 || !Math::is_finite(p_margin) || p_margin < 0) {
		return false;
	}
	for (int i = 0; i < p_parents.size(); i++) {
		int j = i;
		for (int depth = 0; j != -1; depth++) {
			if (j < 0 || j >= p_parents.size() || depth >= 256) {
				return false;
			}
			j = p_parents[j];
		}
	}
	for (int i = 0; i < p_indices.size(); i++) {
		if (p_indices[i] < 0 || p_indices[i] >= p_parents.size() || p_inverse[i].get_type() != Variant::TRANSFORM3D || !Transform3D(p_inverse[i]).is_finite()) {
			return false;
		}
	}
	int base = locals.size();
	rigs.insert(p_id, Rig{ base, int(p_parents.size()), p_margin });
	for (int parent : p_parents) {
		Bone joint;
		pack_joint(&joint.columns[0].x, Transform3D(), parent < 0 ? -1 : base + parent);
		locals.push_back(joint);
	}
	if (bindings.size() < bones.size() * 2) {
		bindings.resize_initialized(bones.size() * 2);
	}
	for (int j = 0; j < p_indices.size(); j++) {
		Bone *b = bindings.ptrw() + 2 * (bone_base[p_id] + j);
		pack_joint(&b[0].columns[0].x, original[p_id], base + p_indices[j] + 1);
		pack_joint(&b[1].columns[0].x, Transform3D(p_inverse[j]) * original[p_id].affine_inverse(), 1);
	}
	return true;
}

bool ClusterRendererRD::set_local_pose(int p_id, const Array &p_pose) {
	if (!ready || !rigs.has(p_id) || p_pose.size() != rigs[p_id].count) {
		return false;
	}
	const Rig &rig = rigs[p_id];
	for (int i = 0; i < rig.count; i++) {
		if (p_pose[i].get_type() != Variant::TRANSFORM3D || !Transform3D(p_pose[i]).is_finite()) {
			return false;
		}
	}
	for (int i = 0; i < rig.count; i++) {
		Bone &joint = locals.write[rig.offset + i];
		Bone prior = joint;
		pack_joint(&joint.columns[0].x, p_pose[i], int(prior.columns[3].w));
		if (memcmp(&prior, &joint, sizeof(Bone))) {
			dirty.write[p_id] = 1;
		}
	}
	if (dirty[p_id]) {
		RD::get_singleton()->buffer_update(joint_buffer, rig.offset * sizeof(Bone), rig.count * sizeof(Bone), locals.ptr() + rig.offset);
	}
	return true;
}

// An empty slot owns a material and a logical range, but no source triangles,
// page hierarchy or backing file records. Adjacent starts may be identical.
int ClusterRendererRD::add_surface_slot(int p_triangles) {
	if (loaded || !resources.is_empty() || !clone_pages.is_empty() || p_triangles < 1 || p_triangles > 3000000 ||
			virtual_faces + p_triangles > 0x7f000000u || pages.size() + patches.size() >= 0xffffff) {
		return -1;
	}
	const int material = append_source(Transform3D(), 0, true);
	set_material(material, Color(1, 1, 1), Color(), 1.0f);
	Patch patch;
	patch.slot = patches.size();
	patch.limit = p_triangles;
	virtual_faces += p_triangles;
	control_capacity += p_triangles;
	extra_triangles += p_triangles;
	patches.insert(material, patch);
	set_instance_transform(material, Transform3D());
	return material;
}

bool ClusterRendererRD::reserve_surface(int p_id) {
	if (!resources.is_empty() || p_id < 0 || p_id >= starts.size() || !ray_only[p_id] || bone_count[p_id] || patches.has(p_id) || extra_triangles - control_capacity + source_count(p_id) > 2000000) {
		return false;
	}
	Patch patch;
	patch.slot = patches.size();
	patch.limit = source_count(p_id);
	extra_triangles += source_count(p_id);
	control_capacity += source_count(p_id);
	patches.insert(p_id, patch);
	set_instance_transform(p_id, transforms[p_id]);
	return true;
}

void ClusterRendererRD::release_idle_ray(Patch &p_patch) {
	if (!p_patch.idle_count) {
		return;
	}
	RD *rd = RD::get_singleton();
	rd->free_rid(p_patch.idle_blas);
	rd->free_rid(p_patch.idle_vertices);
	idle_ray_faces -= p_patch.idle_count;
	p_patch.idle_count = 0;
	p_patch.idle_blas = p_patch.idle_vertices = RID();
}

void ClusterRendererRD::free_patch(Patch &p_patch) {
	RD *rd = RD::get_singleton();
	for (RID rid : { p_patch.bindings, p_patch.control, p_patch.vertices }) {
		if (rid.is_valid()) {
			rd->free_rid(rid);
		}
	}
	if (p_patch.height.is_valid()) {
		bool shared = false;
		for (const KeyValue<int, Patch> &other : patches) {
			if (&other.value != &p_patch && other.value.height == p_patch.height) {
				shared = true;
				break;
			}
		}
		if (!shared) {
			rd->free_rid(p_patch.height);
		}
	}
	p_patch.batch_image.unref();
	p_patch.height_snapshot.clear();
	p_patch.height_bytes = 0;
	p_patch.bindings = p_patch.control = p_patch.height = p_patch.vertices = RID();
	p_patch.glass = p_patch.volume = p_patch.stitched = false;
	p_patch.offset = UINT32_MAX;
	p_patch.bytes = p_patch.count = 0;
}

// Each reserved slot has a private optical record. A zero address denotes
// opaque geometry. Update the index as well as the record on slot reuse.
bool ClusterRendererRD::configure_patch(int p_id, bool p_stitched, float p_opacity, Color p_tint, float p_ior, float p_thickness, bool p_volume) {
	if (!ready || !patches.has(p_id) || !patches[p_id].count || !Math::is_finite(p_ior) ||
			!Math::is_finite(p_opacity) || p_opacity < 0 || p_opacity > 1 ||
			!Vector3(p_tint.r, p_tint.g, p_tint.b).is_finite() || !Math::is_finite(p_thickness) ||
			(p_ior != 0 && (p_ior < 1 || p_ior > 4 || p_thickness <= 0 || p_thickness > 100))) {
		return false;
	}
	Patch &patch = patches[p_id];
	invalidate_plan();
	patch.stitched = p_stitched;
	patch.glass = p_ior != 0;
	patch.volume = patch.glass && p_volume;
	patch.changed = true;
	RD *rd = RD::get_singleton();
	float address = patch.glass ? live_masks + 9 * patch.slot : 0;
	if (patch.glass) {
		float data[9] = { p_opacity, 0, 0, 0, p_ior, p_volume ? -1.0f : p_thickness,
			CLAMP(p_tint.r, 0.0f, 1.0f), CLAMP(p_tint.g, 0.0f, 1.0f), CLAMP(p_tint.b, 0.0f, 1.0f) };
		rd->buffer_update(mask_buffer, uint32_t(address) * sizeof(float), sizeof(data), data);
	}
	rd->buffer_update(mask_buffer, p_id * sizeof(float), sizeof(float), &address);
	return true;
}

bool ClusterRendererRD::upload_surface(int p_id, const PackedVector3Array &p_vertices, const PackedVector3Array &p_normals, const PackedVector2Array &p_uv, const Ref<Image> &p_height, float p_scale, float p_pixels, const PackedVector3Array &p_edges) {
	if (ready && patches.has(p_id) && p_vertices.is_empty() && p_normals.is_empty() && p_uv.is_empty()) {
		set_instance_enabled(p_id, false);
		if (instances[p_id].blas.is_valid()) {
			Patch &old = patches[p_id];
			// Detach from TLAS immediately. Only storage is reusable, and a
			// new owner always regenerates vertices and rebuilds the BLAS.
			if (retain_frames && old.active_faces && idle_ray_faces + old.active_faces <= live_capacity) {
				old.idle_blas = instances[p_id].blas;
				old.idle_vertices = old.vertices;
				old.vertices = RID();
				old.idle_count = old.active_faces;
				old.idle_age = 0;
				old.idle_glass = old.blas_glass;
				idle_ray_faces += old.idle_count;
			} else {
				RD::get_singleton()->free_rid(instances[p_id].blas);
			}
			instances.write[p_id].blas = RID();
			moved = true;
		}
		patches[p_id].active_faces = 0;
		invalidate_plan();
		admitted -= patches[p_id].count;
		if (patches[p_id].glass) {
			float zero = 0;
			RD::get_singleton()->buffer_update(mask_buffer, p_id * sizeof(float), sizeof(float), &zero);
		}
		drop_maps(p_id);
		free_patch(patches[p_id]);
		return true;
	}
	if (!ready || !patches.has(p_id) || p_vertices.is_empty() || p_vertices.size() % 3 || p_vertices.size() / 3 > patches[p_id].limit ||
			p_vertices.size() != p_normals.size() || p_uv.size() != p_vertices.size() || !Math::is_finite(p_scale) || !Math::is_finite(p_pixels) ||
			(p_height.is_valid() && (p_height->is_empty() || p_height->is_compressed()))) {
		return false;
	}
	Vector<Triangle> data;
	// Logical slots may oversubscribe the physical live pool. Guarantee
	// space for every admitted control triangle before any refinement.
	if (admitted - patches[p_id].count + p_vertices.size() / 3 > live_limit) {
		return false;
	}
	if (!p_edges.is_empty() && p_edges.size() != p_vertices.size()) {
		return false;
	}
	const int base_count = p_vertices.size() / 3;
	data.resize(base_count * (p_edges.is_empty() ? 1 : 2));
	AABB box(p_vertices[0], Vector3());
	float edge = 0;
	for (int i = 0; i < p_vertices.size(); i++) {
		if (!p_vertices[i].is_finite() || !p_normals[i].is_finite() || !p_uv[i].is_finite()) {
			return false;
		}
		box.expand_to(p_vertices[i]);
		int j = i % 3;
		if (!p_edges.is_empty()) {
			if (!p_edges[i].is_finite()) {
				return false;
			}
			data.write[base_count + i / 3].position[j] = F4(p_edges[i], 0);
			box.expand_to(p_vertices[i] + p_edges[i]);
		}
		Triangle &t = data.write[i / 3];
		t.position[j] = F4(p_vertices[i], p_id);
		t.normal[j] = F4(p_normals[i].normalized(), 0);
		edge = MAX(edge, p_vertices[i].distance_to(p_vertices[i - j + (j + 1) % 3]));
		if (j == 2) {
			t.uv[0] = F4(Vector3(p_uv[i - 2].x, p_uv[i - 2].y, p_uv[i - 1].x), p_uv[i - 1].y);
			t.uv[1] = F4(Vector3(p_uv[i].x, p_uv[i].y, 0), 0);
		}
	}
	Patch &patch = patches[p_id];
	// Allocate only live input data. Keep the old set intact until the new
	// input buffers have been created successfully.
	RD *rd = RD::get_singleton();
	Patch next;
	next.control = rd->storage_buffer_create(data.size() * sizeof(Triangle), data.to_byte_array());
	next.batch_image = p_height;
	// Retain a bounded copy-on-write snapshot for small source maps. A
	// texture can change between frames without changing its resource ID.
	if (p_height.is_valid() && p_height->get_data_size() <= 256 * 1024) {
		next.height_snapshot = p_height->get_data();
		next.image_size = p_height->get_size();
		next.image_format = p_height->get_format();
	}
	for (const KeyValue<int, Patch> &other : patches) {
		const Patch &candidate = other.value;
		if (&candidate == &patch || candidate.height.is_null() || p_height.is_null()) {
			continue;
		}
		bool same = !next.height_snapshot.is_empty() && candidate.image_format == next.image_format &&
				candidate.image_size == next.image_size && candidate.height_snapshot.size() == next.height_snapshot.size() &&
				memcmp(candidate.height_snapshot.ptr(), next.height_snapshot.ptr(), next.height_snapshot.size()) == 0;
		if (same || (next.height_snapshot.is_empty() && candidate.batch_image == p_height)) {
			next.height = candidate.height;
			next.height_bytes = candidate.height_bytes;
			next.height_snapshot = candidate.height_snapshot;
			break;
		}
	}
	if (next.height.is_null()) {
		Vector<float> field;
		field.resize(p_height.is_valid() ? 256 * 256 : 1);
		field.write[0] = 0;
		if (p_height.is_valid()) {
			for (int i = 0; i < field.size(); i++) {
				float value = p_height->get_pixel((i % 256) * p_height->get_width() / 256, (i / 256) * p_height->get_height() / 256).r;
				field.write[i] = Math::is_finite(value) ? CLAMP(value, 0.0f, 1.0f) : 0.0f;
			}
		}
		next.height_bytes = field.size() * sizeof(float);
		next.height = rd->storage_buffer_create(next.height_bytes, field.to_byte_array());
	}
	if (next.control.is_null() || next.height.is_null()) {
		free_patch(next);
		return false;
	}
	next.idle_blas = patch.idle_blas;
	next.idle_vertices = patch.idle_vertices;
	next.idle_count = patch.idle_count;
	next.idle_age = patch.idle_age;
	next.idle_glass = patch.idle_glass;
	next.vertices = patch.vertices;
	patch.vertices = RID();
	next.offset = patch.offset;
	next.page = patch.page;
	next.active_faces = patch.active_faces;
	next.blas_glass = patch.blas_glass;
	next.slot = patch.slot;
	next.limit = patch.limit;
	next.bytes = data.size() * sizeof(Triangle);
	next.count = base_count;
	next.has_edges = !p_edges.is_empty();
	next.edge = edge;
	next.pixels = p_pixels;
	next.scale = p_height.is_valid() ? p_scale : 0;
	next.changed = true;
	invalidate_plan();
	admitted = admitted - patch.count + next.count;
	if (patch.glass) {
		float zero = 0;
		rd->buffer_update(mask_buffer, p_id * sizeof(float), sizeof(float), &zero);
	}
	drop_maps(p_id);
	free_patch(patch);
	patch = next;
	box = box.grow(Math::abs(patch.scale));
	caster_bounds.write[p_id] = box;
	// Reserved pages have no tree children. Tag each incarnation so delayed
	// culling feedback can never refine a replacement using its old owner.
	patch.page.left = ++next_revision;
	patch.page.count = patch.count;
	patch.page.error = patch.pixels > 0 ? -MAX(0.000001f, patch.edge / patch.pixels) : -1.0f;
	patch.page.sphere = F4(box.get_center(), box.size.length() * 0.5f);
	rd->buffer_update(metadata, (table.size() + clone_pages.size() + patch.slot) * sizeof(Cluster), sizeof(Cluster), &patch.page);
	shadow_valid = world_valid = history_valid = false;
	return true;
}

bool ClusterRendererRD::set_ray_shader(int p_id, const String &p_body) {
	ERR_FAIL_INDEX_V(p_id, materials.size(), false);
	if (!resources.is_empty() || p_body.length() > 16384) {
		return false;
	}
	if (p_body.is_empty()) {
		ray_shaders.erase(p_id);
	} else {
		ray_shaders.insert(p_id, p_body);
	}
	return true;
}

bool ClusterRendererRD::set_shadow_capacity(int p_pages) {
	if (!resources.is_empty() || p_pages < 256 || p_pages > 32768 || (p_pages & (p_pages - 1))) {
		return false;
	}
	shadow_capacity = p_pages;
	return true;
}

bool ClusterRendererRD::configure_scene(const PackedColorArray &p_sky, int p_primary) {
	if (!resources.is_empty() || p_primary < 0 || p_primary > starts.size() ||
			(!p_sky.is_empty() && p_sky.size() != 32 * 16) || (p_primary && (!(feature_mask & 4096) || (feature_mask & 8192)))) {
		return false;
	}
	for (const Color &c : p_sky) {
		if (!Math::is_finite(c.r) || !Math::is_finite(c.g) || !Math::is_finite(c.b)) {
			return false;
		}
	}
	primary_count = p_primary;
	scene_sky = p_sky;
	return true;
}

void ClusterRendererRD::set_lights(const Array &p_lights) {
	ERR_FAIL_COND(!ready || p_lights.size() > 32);
	// Records 33..40 hold the 32 page bank IDs. The static panorama
	// follows them, outside the dynamic upload range.
	Light next[41] = {};
	next[0].position.x = primary_count;
	next[0].position.y = scene_sky.is_empty() ? 0 : 1;
	uint32_t prior_maps[32];
	memcpy(prior_maps, map_ids, sizeof(map_ids));
	sun_index = 0;
	int suns = 0;
	memset(map_ids, 0, sizeof(map_ids));
	next[0].direction = F4{};
	next[0].position.w = p_lights.size();
	for (int i = 0; i < p_lights.size(); i++) {
		Dictionary d = p_lights[i];
		Color energy = d.get("power", Color(0, 0, 0));
		Vector3 dir = d.get("direction", Vector3(0, -1, 0));
		Light &l = next[i + 1];
		l.position = F4(d.get("position", Vector3()), float(d.get("range", 0.0)));
		l.power = F4(Vector3(energy.r, energy.g, energy.b), int(d.get("type", 0)));
		bool local = l.power.w != 1 && bool(d.get("virtual_shadow", false)) && l.position.w > 0;
		if (suns < 32 && (local || (l.power.w == 1 && bool(d.get("virtual_shadow", true)) && !dir.is_zero_approx()))) {
			map_ids[suns] = i + 1;
			// Inverse index for a constant-time lookup in the lighting loop.
			F4 &banks = next[33 + i / 4].power;
			switch (i % 4) {
				case 0: banks.x = suns + 1; break;
				case 1: banks.y = suns + 1; break;
				case 2: banks.z = suns + 1; break;
				case 3: banks.w = suns + 1; break;
			}
			if (suns < 4) {
				sun_index |= uint32_t(i + 1) << (8 * suns);
			}
			F4 &ids = next[33 + suns / 4].direction;
			switch (suns % 4) {
				case 0: ids.x = i + 1; break;
				case 1: ids.y = i + 1; break;
				case 2: ids.z = i + 1; break;
				case 3: ids.w = i + 1; break;
			}
			suns++;
		}
		float extent = float(d.get("cos_angle", 0.5f));
		if (l.power.w == 1) {
			extent = Math::tan(Math::deg_to_rad(CLAMP(float(d.get("angular_size", 0.0f)), 0.0f, 15.0f) * 0.5f));
		}
		l.direction = F4(dir.normalized(), extent);
	}
	const uint32_t bytes = sizeof(next);
	if (memcmp(prior_maps, map_ids, sizeof(map_ids)) || memcmp(next, lights.ptr(), bytes)) {
		static_dirty = true;
		relight = true;
		memcpy(lights.ptrw(), next, bytes);
		RD::get_singleton()->buffer_update(light_buffer, 0, bytes, lights.ptr());
	}
}

RID ClusterRendererRD::keep(RID p_id) {
	if (p_id.is_valid()) {
		resources.push_back(p_id);
	}
	return p_id;
}

static RID create_cluster_raster_pipeline(RID p_shader, RD::FramebufferFormatID p_format) {
	RD::PipelineDepthStencilState depth;
	depth.enable_depth_test = true;
	depth.enable_depth_write = true;
	depth.depth_compare_operator = RD::COMPARE_OP_GREATER;
	return RD::get_singleton()->render_pipeline_create(p_shader, p_format, RD::INVALID_ID, RD::RENDER_PRIMITIVE_TRIANGLES,
			{}, {}, depth, RD::PipelineColorBlendState::create_disabled(1));
}

void ClusterRendererRD::PipelineBuild::run(void *p_data) {
	PipelineBuild &job = *static_cast<PipelineBuild *>(p_data);
	const uint64_t start = OS::get_singleton()->get_ticks_usec();
	RD *rd = RD::get_singleton();
	job.shader = rd->shader_create_from_bytecode(job.bytecode);
	if (job.shader.is_valid()) {
		job.pipeline = job.format == RD::INVALID_ID ? rd->compute_pipeline_create(job.shader) : create_cluster_raster_pipeline(job.shader, job.format);
	}
	if (OS::get_singleton()->get_environment("GODOT_CLUSTER_STARTUP_TIMING") == "1") {
		print_line(vformat("Cluster %s pipeline: %d us", job.format != RD::INVALID_ID ? "raster" : (job.target ? "static" : "lighting"), OS::get_singleton()->get_ticks_usec() - start));
	}
	job.complete.set();
}

void ClusterRendererRD::PipelineBuild::start(const Pass &p_pass) {
	complete.clear();
	variant = p_pass.variant;
	bytecode = p_pass.bytecode;
	thread.start(run, this);
}

static void free_cluster_pipeline(RID p_pipeline, RID p_shader) {
	if (p_pipeline.is_valid()) {
		RD::get_singleton()->free_rid(p_pipeline);
	}
	RD::get_singleton()->free_rid(p_shader);
}

void ClusterRendererRD::PipelineBuild::discard() {
	if (thread.is_started()) {
		thread.wait_to_finish();
	}
	if (shader.is_valid() && RenderingServer::get_singleton()) {
		RenderingServer::get_singleton()->call_on_render_thread(callable_mp_static(&free_cluster_pipeline).bind(pipeline, shader));
	}
	shader = pipeline = RID();
	target = nullptr;
	format = RD::INVALID_ID;
	bytecode.clear();
	variant = String();
}

ClusterRendererRD::PipelineBuild::~PipelineBuild() {
	discard();
}

bool ClusterRendererRD::prepare_rigid_lighting(bool p_orm, bool p_normal) {
	ERR_FAIL_COND_V(!resources.is_empty() || !RD::get_singleton() || lighting_build.thread.is_started(), false);
	// A single ray-query kernel makes the driver optimize unrelated control
	// flow together. Build independent kernels while the scene is ingested.
	split_lighting = OS::get_singleton()->get_environment("GODOT_CLUSTER_SPLIT_LIGHTING") != "0";
	if (split_lighting) {
		if (!compile_pass(card_lighting, ClusterShaders::trace, nullptr, p_orm, p_normal) ||
				!compile_pass(probe_lighting, ClusterShaders::trace, nullptr, p_orm, p_normal)) {
			return false;
		}
	}
	if (!compile_pass(lighting, ClusterShaders::trace, nullptr, p_orm, p_normal)) {
		return false;
	}
	lighting_build.start(lighting);
	if (split_lighting) {
		card_build.start(card_lighting);
		probe_build.start(probe_lighting);
	}
	// These passes have no scene inputs until binding. Overlap their CPU
	// and driver compilation with mesh ingestion and texture baking.
	visibility_prepared.clear();
	visibility_builder.start(build_visibility, this);
	return true;
}

void ClusterRendererRD::build_visibility(void *p_data) {
	ClusterRendererRD *renderer = static_cast<ClusterRendererRD *>(p_data);
	renderer->visibility_ok = renderer->prepare_visibility();
	renderer->visibility_prepared.set();
}

bool ClusterRendererRD::join_visibility() {
	if (!visibility_builder.is_started()) {
		return true;
	}
	visibility_builder.wait_to_finish();
	return visibility_ok;
}

bool ClusterRendererRD::prepare_static_shaders() {
	ERR_FAIL_COND_V(!resources.is_empty() || !RD::get_singleton(), false);
	const bool prepared = visibility_builder.is_started() ? join_visibility() : prepare_visibility();
	return prepared && compile_pass(lighting, ClusterShaders::trace) && finish_archive();
}

bool ClusterRendererRD::prepare_visibility() {
	const bool compiled = compile_pass(temporal, ClusterShaders::temporal) &&
			compile_pass(select, ClusterShaders::cull) &&
			compile_pass(raster, ClusterShaders::vertex, ClusterShaders::fragment) &&
			compile_pass(reduce, ClusterShaders::reduce) &&
			compile_pass(shadow_plan, ClusterShaders::shadow_plan) &&
			compile_pass(resolve_plan, ClusterShaders::resolve_plan) &&
			compile_pass(tiny, ClusterShaders::micro) &&
			compile_pass(rank_rays, ClusterShaders::rank_rays) &&
			compile_pass(match_cards, ClusterShaders::match_cards) &&
			compile_pass(overlay, ClusterShaders::fullscreen, ClusterShaders::add_indirect) &&
			compile_pass(composite, ClusterShaders::fullscreen, ClusterShaders::merge);
	if (!compiled) {
		return false;
	}
	// Only shader and pipeline creation can run before scene binding.
	const Pass *passes[] = { &temporal, &select, &reduce, &tiny, &raster, &resolve_plan, &shadow_plan, &rank_rays, &match_cards };
	static_assert(std::size(passes) == std::extent_v<decltype(static_builds)>);
	for (size_t i = 0; i < std::size(passes); i++) {
		PipelineBuild &job = static_builds[i];
		if (job.target == passes[i] && job.variant == passes[i]->variant && job.pipeline.is_valid()) {
			continue;
		}
		job.discard();
		if (passes[i] == &raster) {
			// The two visibility attachments have fixed formats. Validate the
			// prediction against the actual framebuffer before adopting it.
			RD::AttachmentFormat color, depth;
			color.format = RD::DATA_FORMAT_R32G32B32A32_SFLOAT;
			color.usage_flags = RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
			depth.format = RD::DATA_FORMAT_D32_SFLOAT;
			depth.usage_flags = RD::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
			job.format = RD::get_singleton()->framebuffer_format_create({ color, depth });
			if (job.format == RD::INVALID_ID) {
				continue;
			}
		}
		job.target = passes[i];
		job.variant = passes[i]->variant;
		job.bytecode = passes[i]->bytecode;
		PipelineBuild::run(&job);
	}
	return true;
}

bool ClusterRendererRD::compile_pass(Pass &p_pass, const char *p_code, const char *p_fragment, bool p_orm, bool p_normal) {
	String variant;
	if (&p_pass == &lighting || &p_pass == &card_lighting || &p_pass == &probe_lighting) {
		variant = String(ClusterShaders::common);
		if (split_lighting) {
			variant += &p_pass == &card_lighting ? "\n#define CARD_PASS\n" : (&p_pass == &probe_lighting ? "\n#define PROBE_PASS\n" : "\n#define RESOLVE_PASS\n");
		}
		variant += p_code;
		String snippets;
		for (int id = 0; id < materials.size(); id++) {
			if (ray_shaders.has(id)) {
				snippets += "case " + itos(id) + "u: {\n" + ray_shaders[id] + "\n break; }\n";
			}
		}
		variant = variant.replace("/*POOL_SIZE*/", itos(shadow_capacity) + "u");
		variant = variant.replace("/*RAY_CASES*/", snippets);
		// Graph programs and coverage are fixed before allocation. Reserved
		// live slots can acquire transparent geometry or new maps later.
		const bool live = !patches.is_empty();
		bool normals = live || p_normal || !program.is_empty();
		bool orm = live || p_orm;
		for (const MaterialData &material : materials) {
			normals |= material.maps[1][1] != 0;
			orm |= material.maps[0][1] != 0;
		}
		variant = variant.replace("/*GRAPH*/", program.is_empty() ? "false" : "true");
		variant = variant.replace("/*OPAQUE*/", !live && coverage_info.is_empty() ? "true" : "false");
		variant = variant.replace("/*NORMAL*/", normals ? "true" : "false");
		variant = variant.replace("/*ORM*/", orm ? "true" : "false");
		variant = variant.replace("/*GLASS*/", (glass_count || !patches.is_empty()) ? "true" : "false");
	}
#ifdef VULKAN_ENABLED
	if (&p_pass == &tiny && OS::get_singleton()->get_current_rendering_driver_name() == "vulkan") {
		const auto *driver = static_cast<const RenderingDeviceDriverVulkan *>(RD::get_singleton()->get_device_driver());
		packed_visibility = driver->supports_buffer_int64_atomics() && OS::get_singleton()->get_environment("GODOT_CLUSTER_LEGACY_MICRO") != "1";
		if (packed_visibility) {
			variant = String(ClusterShaders::common).replace("#version 460", "#version 460\n#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require\n#extension GL_EXT_shader_atomic_int64 : require\n#define PACKED_VISIBILITY") + p_code;
		}
	}
#endif
	if (!p_pass.bytecode.is_empty() && p_pass.variant == variant) {
		return true;
	}
	p_pass.variant = variant;
	p_pass.bytecode.clear();
	RD *rd = RD::get_singleton();
	Vector<RD::ShaderStageSPIRVData> stages;
	for (int i = 0; i < (p_fragment ? 2 : 1); i++) {
		RD::ShaderStageSPIRVData stage;
		stage.shader_stage = p_fragment ? (i ? RD::SHADER_STAGE_FRAGMENT : RD::SHADER_STAGE_VERTEX) : RD::SHADER_STAGE_COMPUTE;
		String error;
		String code = !variant.is_empty() ? variant : String(ClusterShaders::common) + (i ? p_fragment : p_code);
		stage.spirv = rd->shader_compile_spirv_from_source(stage.shader_stage, code, RD::SHADER_LANGUAGE_GLSL, &error);
		ERR_FAIL_COND_V_MSG(stage.spirv.is_empty(), false, error);
		stages.push_back(stage);
	}
	p_pass.bytecode = rd->shader_compile_binary_from_spirv(stages);
	return !p_pass.bytecode.is_empty();
}

bool ClusterRendererRD::setup_pass(Pass &p_pass, const char *p_code, const Vector<RID> &p_inputs, const char *p_fragment) {
	RD *rd = RD::get_singleton();
	ERR_FAIL_COND_V(!compile_pass(p_pass, p_code, p_fragment), false);
	PipelineBuild *prepared = nullptr;
	if (&p_pass == &lighting || &p_pass == &card_lighting || &p_pass == &probe_lighting) {
		PipelineBuild &job = &p_pass == &lighting ? lighting_build : (&p_pass == &card_lighting ? card_build : probe_build);
		if (job.thread.is_started()) {
			job.thread.wait_to_finish();
			prepared = &job;
		}
	} else {
		for (PipelineBuild &job : static_builds) {
			if (job.target == &p_pass) {
				prepared = &job;
				break;
			}
		}
	}
	if (prepared) {
		// A failed texture import or changed scene may invalidate the prediction.
		// Never install a pipeline with a different material contract.
		const bool compatible = &p_pass != &raster || prepared->format == rd->framebuffer_get_format(framebuffer);
		if (compatible && prepared->variant == p_pass.variant && prepared->pipeline.is_valid()) {
			p_pass.shader = keep(prepared->shader);
			p_pass.pipeline = keep(prepared->pipeline);
			prepared->shader = prepared->pipeline = RID();
			prepared->discard();
			p_pass.bytecode.clear();
			p_pass.variant = String();
			p_pass.inputs = p_inputs;
			p_pass.bindings = keep(make_bindings(p_pass.shader, p_inputs));
			return p_pass.bindings.is_valid();
		}
		prepared->discard();
	}
	p_pass.shader = keep(rd->shader_create_from_bytecode(p_pass.bytecode));
	p_pass.bytecode.clear();
	p_pass.variant = String();
	ERR_FAIL_COND_V(p_pass.shader.is_null(), false);
	if (&p_pass == &raster) {
		p_pass.pipeline = keep(create_cluster_raster_pipeline(p_pass.shader, rd->framebuffer_get_format(framebuffer)));
	} else if (p_fragment) {
		RD::PipelineDepthStencilState depth;
		depth.enable_depth_test = true;
		depth.enable_depth_write = true;
		depth.depth_compare_operator = RD::COMPARE_OP_GREATER;
		RD::PipelineColorBlendState blend = RD::PipelineColorBlendState::create_disabled(&p_pass == &composite ? 2 : 1);
		if (&p_pass == &overlay) {
			depth.enable_depth_test = false;
			depth.enable_depth_write = false;
			auto &color = blend.attachments.write[0];
			color.enable_blend = true;
			color.src_color_blend_factor = RD::BLEND_FACTOR_ONE;
			color.dst_color_blend_factor = RD::BLEND_FACTOR_ONE;
			color.write_a = false;
		}
		p_pass.pipeline = keep(rd->render_pipeline_create(p_pass.shader, rd->framebuffer_get_format(&p_pass == &composite && primary_count ? primary_fb : scene_fb), RD::INVALID_ID,
				RD::RENDER_PRIMITIVE_TRIANGLES, {}, {}, depth, blend));
	} else {
		p_pass.pipeline = keep(rd->compute_pipeline_create(p_pass.shader));
	}
	ERR_FAIL_COND_V(p_pass.pipeline.is_null(), false);
	if (&p_pass == &subdivide || &p_pass == &overlay) {
		return p_pass.pipeline.is_valid();
	}
	p_pass.inputs = p_inputs;
	p_pass.bindings = keep(make_bindings(p_pass.shader, p_inputs));
	return p_pass.bindings.is_valid();
}

RID ClusterRendererRD::make_bindings(RID p_shader, const Vector<RID> &p_inputs) {
	RD *rd = RD::get_singleton();
	Vector<RD::Uniform> uniforms;
	for (int i = 0; i < p_inputs.size(); i++) {
		RD::Uniform u;
		u.binding = i;
		RID id = p_inputs[i];
		u.uniform_type = id == world ? RD::UNIFORM_TYPE_ACCELERATION_STRUCTURE :
				(id == hdr || id == motion || id == gbuffer || id == output || id == indirect || id == depth_out ? RD::UNIFORM_TYPE_IMAGE : RD::UNIFORM_TYPE_STORAGE_BUFFER);
		u.append_id(id);
		uniforms.push_back(u);
	}
	return rd->uniform_set_create(uniforms, p_shader, 0);
}

// Build every affected uniform set before retiring any of the old buffers.
bool ClusterRendererRD::replace_buffers(const Vector<RID> &p_old, const Vector<RID> &p_new, bool p_retain) {
	RD *rd = RD::get_singleton();
	bool valid = true;
	for (RID rid : p_new) {
		valid = valid && rid.is_valid();
	}
	Pass *passes[] = { &raster, &temporal, &lighting, &card_lighting, &probe_lighting, &select, &match_cards };
	constexpr int count = std::size(passes);
	RID sets[count];
	Vector<RID> updated[count];
	for (int i = 0; valid && i < count; i++) {
		updated[i] = passes[i]->inputs;
		bool changed = false;
		for (int j = 0; j < updated[i].size(); j++) {
			int k = p_old.find(updated[i][j]);
			if (k >= 0) {
				updated[i].write[j] = p_new[k];
				changed = true;
			}
		}
		if (changed) {
			sets[i] = make_bindings(passes[i]->shader, updated[i]);
			valid = sets[i].is_valid();
		}
	}
	if (!valid) {
		for (RID set : sets) {
			if (set.is_valid()) {
				rd->free_rid(set);
			}
		}
		for (RID buffer : p_new) {
			if (buffer.is_valid()) {
				rd->free_rid(buffer);
			}
		}
		return false;
	}
	for (int i = 0; i < count; i++) {
		if (sets[i].is_valid()) {
			Pass &pass = *passes[i];
			resources.write[resources.find(pass.bindings)] = sets[i];
			rd->free_rid(pass.bindings);
			pass.bindings = sets[i];
			pass.inputs = updated[i];
		}
	}
	for (int i = 0; i < p_old.size(); i++) {
		resources.write[resources.find(p_old[i])] = p_new[i];
		if (!p_retain) {
			rd->free_rid(p_old[i]);
		}
	}
	return true;
}

bool ClusterRendererRD::resize_live_faces(uint32_t p_size) {
	if (p_size == live_capacity) {
		return true;
	}
	RD *rd = RD::get_singleton();
	RID buffer = rd->storage_buffer_create(MAX(1u, p_size) * sizeof(Triangle));
	RID charts = rd->storage_buffer_create(MAX(1u, p_size) * 8 * sizeof(F4));
	RID ids = rd->storage_buffer_create((live_draw_base() + p_size) * 4);
	RID history = rd->storage_buffer_create((live_draw_base() + p_size) * 3 * sizeof(F4));
	for (KeyValue<int, Patch> &item : patches) {
		if (item.value.bindings.is_valid()) {
			rd->free_rid(item.value.bindings);
			item.value.bindings = RID();
		}
	}
	if (!replace_buffers({ live_faces, live_cache, visible, old_points }, { buffer, charts, ids, history })) {
		return false;
	}
	live_faces = buffer;
	live_cache = charts;
	visible = ids;
	old_points = history;
	history_valid = false;
	live_capacity = p_size;
	live_resizes++;
	return true;
}

bool ClusterRendererRD::initialize(Vector2i p_resolution) {
	ERR_FAIL_COND_V(ready || startup_phase != 0 || allocation_step != 0, false);
	if (!join_visibility() || !allocate_scene(p_resolution)) {
		if (!resources.is_empty()) {
			release();
		}
		return false;
	}
	stream();
	if (!allocate_instances()) {
		release();
		return false;
	}
	for (int phase = 1; phase <= 6; phase++) {
		if (!initialize_pass(phase)) {
			// Callers may discard a renderer that never became ready.
			release();
			return false;
		}
	}
	ready = true;
	return true;
}

// The caller owns the render thread. Keep the layer unavailable until the
// final binding set is valid. A failure requires release() before retry.
int ClusterRendererRD::initialize_step(Vector2i p_resolution) {
	ERR_FAIL_COND_V(ready || startup_phase < 0, -1);
	if (startup_phase == 0 && visibility_builder.is_started()) {
		if (!visibility_prepared.is_set()) {
			return 0;
		}
		if (!join_visibility()) {
			startup_phase = -1;
			return -1;
		}
	}
	// The driver can spend seconds compiling the first ray-query pipeline
	// after a shader change. Poll without holding up any Forward+ frames.
	if (startup_phase == 6 && lighting_build.thread.is_started()) {
		// Material imports can change the predicted variant. Never fall back
		// to a blocking driver build on the render thread for that change.
		PipelineBuild *jobs[] = { &lighting_build, &card_build, &probe_build };
		Pass *passes[] = { &lighting, &card_lighting, &probe_lighting };
		const int count = split_lighting ? 3 : 1;
		for (int i = 0; i < count; i++) {
			if (!jobs[i]->complete.is_set()) {
				return 0;
			}
		}
		bool restarted = false;
		for (int i = 0; i < count; i++) {
			if (!compile_pass(*passes[i], ClusterShaders::trace)) {
				release();
				startup_phase = -1;
				return -1;
			}
			if (jobs[i]->variant != passes[i]->variant) {
				jobs[i]->discard();
				jobs[i]->start(*passes[i]);
				restarted = true;
			}
		}
		if (restarted) {
			return 0;
		}
	}
	static const bool timing = OS::get_singleton()->get_environment("GODOT_CLUSTER_STARTUP_TIMING") == "1";
	const uint64_t start = timing ? OS::get_singleton()->get_ticks_usec() : 0;
	// Separate the large triangle upload, streaming transfer and instance
	// construction. The synchronous API still completes all three in order.
	bool ok = true;
	if (startup_phase != 0) {
		ok = initialize_pass(startup_phase);
	} else if (allocation_step == 0) {
		ok = allocate_scene(p_resolution);
	} else if (width != p_resolution.x || height != p_resolution.y) {
		ok = false;
	} else if (allocation_step == 1) {
		stream();
	} else {
		ok = allocate_instances();
	}
	if (ok && startup_phase == 0 && !lighting.bytecode.is_empty() && !lighting_build.thread.is_started()) {
		ok = compile_pass(lighting, ClusterShaders::trace);
		if (ok) {
			lighting_build.start(lighting);
		}
	}
	if (!ok) {
		if (!resources.is_empty()) {
			release();
		}
		startup_phase = -1;
		return -1;
	}
	if (!startup_phase && allocation_step < 2) {
		if (timing) {
			print_line(vformat("Cluster allocation step %d: %d us", allocation_step, OS::get_singleton()->get_ticks_usec() - start));
		}
		++allocation_step;
		return 0;
	}
	if (timing) {
		print_line(vformat("Cluster startup phase %d: %d us", startup_phase, OS::get_singleton()->get_ticks_usec() - start));
	}
	ready = ++startup_phase == 7;
	return ready ? 1 : 0;
}

bool ClusterRendererRD::allocate_scene(Vector2i p_resolution) {
	ERR_FAIL_COND_V(!finish_archive(), false);
	RD *rd = RD::get_singleton();
	ERR_FAIL_COND_V(!rd || !rd->has_feature(RD::SUPPORTS_RAY_QUERY), false);
	ERR_FAIL_COND_V(pages.size() + patches.size() + clone_pages.size() > 0xffffff || !resources.is_empty() || (disk && archive.size() != pages.size()) || (leaves.is_empty() && !virtual_faces) || uint64_t(leaves.size()) + proxies.size() > 4000000, false);
	ERR_FAIL_COND_V(p_resolution.x < 1 || p_resolution.y < 1 || p_resolution.x > 4096 || p_resolution.y > 4096 || p_resolution.x * p_resolution.y > 8388608, false);
	width = p_resolution.x;
	height = p_resolution.y;
	if (primary_count || !scene_sky.is_empty()) {
		// Leave headroom for Forward+ and the game's streaming uploads.
		// Check before the first large allocation, not after the first frame.
		update_pressure();
		const uint64_t estimate = uint64_t(width) * height * 160 + uint64_t(budget) * 180 +
				uint64_t(leaves.size()) * 160 + uint64_t(configured_slots) * 16384 + (384ull << 20);
		if (heap_budget_mb && (uint64_t(headroom_mb) << 20) < estimate) {
			WARN_PRINT("Insufficient GPU budget for the cluster scene. Keeping Forward+.");
			return false;
		}
	}
	static_assert(sizeof(Cluster) == 48 && sizeof(Triangle) == 128 && sizeof(MaterialData) == 160);
	morph_radius.resize(materials.size());
	morph_radius.fill(0);
	table = pages;
	for (int i = 0; i < table.size(); i++) {
		if (rigs.has(table[i].material)) {
			table.write[i].sphere.w += rigs[table[i].material].margin;
		}
	}
	bool has_children = false;
	stream_dirty = true;
	if (disk && !loaded && backing.is_valid()) {
		backing->flush();
		ERR_FAIL_COND_V(backing->get_error() != OK, false);
	}
	uint32_t roots = 0;
	uint64_t total = 0;
	for (int i = 0; i < table.size(); i++) {
		Cluster &page = table.write[i];
		total += page.count;
		page.source = page.first;
		page.first = UINT32_MAX;
		if (page.parent < 0) {
			roots += page.count;
		} else {
			has_children = true;
		}
	}
	// The left child identifies the pair. Roots are pinned independently.
	wanted.resize(has_children ? (table.size() + 31) / 32 : 0);
	wanted.fill(0);
	identical_requests = 0;
	demand_window.resize(wanted.size() * DEMAND_FRAMES);
	demand_window.fill(0);
	demand_cursor = 0;
	// A single triangle SSBO must fit the device's descriptor range. Keep
	// the legacy allocation ceiling on backends without this query.
	uint32_t raster_limit = 1000000;
#ifdef VULKAN_ENABLED
	if (OS::get_singleton()->get_current_rendering_driver_name() == "vulkan") {
		VkPhysicalDevice device = reinterpret_cast<VkPhysicalDevice>(rd->get_driver_resource(RD::DRIVER_RESOURCE_PHYSICAL_DEVICE));
		if (device) {
			VkPhysicalDeviceProperties props = {};
			vkGetPhysicalDeviceProperties(device, &props);
			raster_limit = MIN(4000000u, uint32_t(props.limits.maxStorageBufferRange / sizeof(Triangle)));
		}
	}
#endif
	ERR_FAIL_COND_V(roots > raster_limit || uint64_t(leaves.size()) + proxies.size() > raster_limit, false);
	capacity = total ? MIN(MAX(roots, budget), uint32_t(MIN(total, uint64_t(raster_limit)))) : 1u;
	// Reserve a few physical holes for disk-backed replacements. Keep the
	// logical cut at the configured budget, including under memory pressure.
	// The estimate above allows 180 bytes per face (132 plus this slack).
	if (primary_count && disk && bones.is_empty() && capacity > roots && capacity < total && !pressure) {
		capacity += MIN(MIN(capacity / 16, 32768u), raster_limit - capacity);
	}
	upload_batches = skipped_stream_scans = 0;
	// Allocate a square radiance chart per leaf triangle. Increase density on
	// larger textured surfaces. For large scenes use one sample per
	// face as the floor, preserving the same 4M texel budget.
	const uint32_t floor_side = leaves.size() > 1000000 ? 1 : 2;
	const uint32_t reserved = floor_side * floor_side;
	card_texels = leaves.size() * reserved;
	uint32_t remaining = 4000000u - card_texels;
	card_texels = 0;
	for (int i = 0; i < leaves.size(); i++) {
		Triangle &triangle = leaves.write[i];
		int side = floor_side;
		if (materials[int(triangle.position[0].w)].w) {
			Vector3 points_local[3];
			for (int k = 0; k < 3; k++) {
				const F4 &p = triangle.position[k];
				points_local[k] = Vector3(p.x, p.y, p.z);
			}
			float area = (points_local[1] - points_local[0]).cross(points_local[2] - points_local[0]).length() * 0.5f;
			while (side < 16 && side * side < area * 64 && uint32_t(4 * side * side - reserved) <= remaining) {
				side *= 2;
			}
		}
		triangle.uv[1].z = card_texels;
		triangle.uv[1].w = side;
		card_texels += side * side;
		remaining -= side * side - reserved;
	}
	// Keep fixed ray geometry dense. Logical indices in leaves remain stable
	// for archives, charts, deformation and copy construction.
	Vector<Triangle> fixed;
	// With no dynamic patches, leaves already has the required layout,
	// including independent poses at the tail. Share its storage until upload.
	if (patches.is_empty()) {
		fixed = leaves;
		ray_offsets = starts;
	} else {
		ray_offsets.resize(starts.size());
		for (int i = 0; i < starts.size(); i++) {
			ray_offsets.write[i] = fixed.size();
			if (!patches.has(i)) {
				fixed.append_array(leaves.slice(starts[i], starts[i] + source_count(i)));
			}
		}
		if (pose_triangles) {
			fixed.append_array(leaves.slice(leaves.size() - pose_triangles));
		}
	}
	fixed_faces = fixed.size();
	if (fixed.is_empty()) {
		fixed.push_back(Triangle{});
	}
	const auto build_input = RD::BUFFER_CREATION_DEVICE_ADDRESS_BIT | RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT;
	triangles = keep(rd->vertex_buffer_create(fixed.size() * sizeof(Triangle), fixed.span().reinterpret<uint8_t>(), RD::BUFFER_CREATION_AS_STORAGE_BIT | build_input));
	candidates_buffer = keep(rd->storage_buffer_create((1 + table.size() + clone_pages.size() + patches.size()) * sizeof(uint32_t)));
	occlusion_queue = keep(rd->storage_buffer_create(12, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
	ERR_FAIL_COND_V(candidates_buffer.is_null() || occlusion_queue.is_null(), false);
	metadata = keep(rd->storage_buffer_create((table.size() + clone_pages.size() + patches.size()) * sizeof(Cluster)));
	material_buffer = keep(rd->storage_buffer_create(materials.size() * sizeof(MaterialData), materials.span().reinterpret<uint8_t>()));
	commands = keep(rd->storage_buffer_create(224, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
	visible = keep(rd->storage_buffer_create(live_draw_base() * sizeof(uint32_t)));
	// A chart ranges from four to 256 texels. Give each lane one texel,
	// keeping exactly the original 16 phases and both radiance banks. Each
	// four-texel run needs one immutable lookup word after those banks.
	const uint32_t banks = MAX(1u, card_texels) * 2 * sizeof(F4);
	LocalVector<uint32_t> runs;
	memset(card_work, 0, sizeof(card_work));
	if (primary_count && patches.is_empty() && floor_side == 2 && fixed_faces &&
			banks + card_texels + 1024 <= (128u << 20) &&
			OS::get_singleton()->get_environment("GODOT_CLUSTER_CARD_RUNS") != "0") {
		runs.reserve(card_texels / 4 + 256);
		runs.resize(16);
		for (uint32_t phase = 0; phase < 16; phase++) {
			runs[phase] = runs.size();
			for (uint32_t i = phase; i < fixed_faces; i += 16) {
				const uint32_t side = uint32_t(fixed[i].uv[1].w);
				for (uint32_t j = 0; j < side * side; j += 4) {
					runs.push_back((i << 6) | (j >> 2));
				}
			}
			card_work[phase] = (runs.size() - runs[phase]) * 4;
			while (runs.size() % 16) {
				runs.push_back(UINT32_MAX);
			}
		}
	}
	cache = keep(rd->storage_buffer_create(banks + runs.size() * sizeof(uint32_t)));
	if (!runs.is_empty()) {
		ERR_FAIL_COND_V(cache.is_null() || rd->buffer_update(cache, banks, runs.size() * sizeof(uint32_t), runs.ptr()) != OK, false);
	}
	raster_pages = keep(rd->storage_buffer_create(capacity * sizeof(Triangle)));
	requests = keep(rd->storage_buffer_create(MAX(1, int(wanted.size())) * 4));
	pyramid = keep(rd->storage_buffer_create(((width + 3) / 4 * ((height + 3) / 4) * 5 + 64) * 4));
	micro_ids = keep(rd->storage_buffer_create(capacity * 4));
	micro_queue = keep(rd->storage_buffer_create(12, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
	winners = keep(rd->storage_buffer_create(width * height * 8));
	// Two indirect commands, for covered pixels and occupied probe centers.
	lighting_queue = keep(rd->storage_buffer_create(24, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
	const uint32_t blocks = (width * height + 63) / 64;
	tile_coverage = keep(rd->storage_buffer_create((2 * blocks + 1) * sizeof(uint32_t)));
	resolve_queue = keep(rd->storage_buffer_create(12, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
	lit_blocks = keep(rd->storage_buffer_create((2 * blocks + 2) * sizeof(uint32_t)));
	if (pixels.is_empty()) {
		pixels.push_back(0xffffffffu);
	}
	pool = pixels.size();
	albedo = keep(rd->storage_buffer_create((pool + owners.size() * 4096) * 4));
	ERR_FAIL_COND_V(albedo.is_null(), false);
	rd->buffer_update(albedo, 0, pool * 4, pixels.ptr());
	lights.resize(41 + scene_sky.size());
	lights.fill(Light{});
	for (int i = 0; i < scene_sky.size(); i++) {
		const Color &c = scene_sky[i];
		lights.write[41 + i].power = F4(Vector3(c.r, c.g, c.b), 0);
	}
	light_buffer = keep(rd->storage_buffer_create(sizeof(Light) * lights.size(), lights.to_byte_array()));
	ERR_FAIL_COND_V(triangles.is_null() || metadata.is_null() || material_buffer.is_null() || commands.is_null() ||
			visible.is_null() || cache.is_null() || raster_pages.is_null() || requests.is_null() || pyramid.is_null() ||
			micro_ids.is_null() || micro_queue.is_null() || winners.is_null() || lighting_queue.is_null() ||
			resolve_queue.is_null() || tile_coverage.is_null() || lit_blocks.is_null() || light_buffer.is_null(), false);
	// The resolve invocation owns and resets its pixel after both raster phases.
	rd->buffer_clear(winners, 0, width * height * 8);

	if (!bones.is_empty()) {
		bind_pages = keep(rd->storage_buffer_create(capacity * sizeof(Triangle)));
		bind_rays = keep(rd->storage_buffer_create(fixed.size() * sizeof(Triangle), fixed.span().reinterpret<uint8_t>()));
		palette = keep(rd->storage_buffer_create(bones.size() * sizeof(Bone), bones.to_byte_array()));
	}
	return true;
}

bool ClusterRendererRD::allocate_instances() {
	RD *rd = RD::get_singleton();
	const auto build_input = RD::BUFFER_CREATION_DEVICE_ADDRESS_BIT | RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT;
	// Empty scenes allocate a single placeholder triangle in allocate_scene.
	const int fixed_size = MAX(fixed_faces, 1u);

	// Addresses above capacity refer to an immutable (triangle, instance) pair.
	// Store the first packed draw ID in a header. No per-face aliases
	// are needed for dynamic geometry, even if all slots are occupied.
	Vector<uint32_t> refs = { live_draw_base(), 0 };
	Vector<Cluster> clones;
	for (int i = 0; i < clone_pages.size(); i++) {
		Cluster page = table[clone_pages[i]];
		bool animated = bone_count[page.material] != 0;
		if (animated) {
			// Draw directly from the already posed BLAS triangle stream.
			uint32_t source = page.material;
			page.first = bone_count[starts.size() + i] ? copy_first[i] - (control_capacity - virtual_faces) : ray_offsets[source];
			page.count = source_count(source);
			page.left = 0;
			page.right = bone_count[starts.size() + i] ? UINT32_MAX : uint32_t(clone_pages[i]);
		}
		page.material = starts.size() + i;
		page.source = capacity + refs.size() / 2 - 1;
		for (uint32_t j = 0; j < page.count; j++) {
			refs.push_back((page.first + j) | (animated ? 0x80000000u : 0u));
			refs.push_back(page.material);
		}
		clones.push_back(page);
	}
	copy_bounds = clones;
	if (!clones.is_empty()) {
		rd->buffer_update(metadata, table.size() * sizeof(Cluster), clones.size() * sizeof(Cluster), clones.ptr());
	}
	for (KeyValue<int, Patch> &item : patches) {
		Patch &patch = item.value;
		Cluster &page = patch.page;
		page.parent = -1;
		page.right = UINT32_MAX;
		page.error = -1;
		page.first = patch.slot;
		page.material = item.key;
		page.source = capacity + refs.size() / 2 - 1;
		rd->buffer_update(metadata, (table.size() + clone_pages.size() + patch.slot) * sizeof(Cluster), sizeof(Cluster), &page);
	}
	RID aliases = keep(rd->storage_buffer_create(MAX(8, int(refs.size() * 4)), refs.span().reinterpret<uint8_t>()));

	// Address only the three position lanes of each triangle. Absolute
	// indices let all surfaces and independent poses share one index buffer.
	static_assert(sizeof(Triangle) == 8 * sizeof(F4));
	Vector<uint32_t> indices;
	indices.resize(fixed_size * 3);
	for (int i = 0; i < fixed_size; i++) {
		for (int j = 0; j < 3; j++) {
			indices.write[3 * i + j] = 8 * i + j;
		}
	}
	RD::AccelerationStructureGeometry geom;
	geom.index_buffer = keep(rd->index_buffer_create(indices.size(), RD::INDEX_BUFFER_FORMAT_UINT32, indices.span().reinterpret<uint8_t>(), false, build_input));
	ERR_FAIL_COND_V(geom.index_buffer.is_null(), false);
	Vector<float> masks;
	masks.resize(materials.size());
	for (int i = 0; i < materials.size(); i++) {
		int source = i < starts.size() ? i : int(table[clone_pages[i - starts.size()]].material);
		masks.write[i] = coverage_info.has(source) ? materials.size() + coverage_info[source] : 0;
	}
	masks.append_array(coverage);
	live_masks = masks.size();
	// Coverage addresses are exact integers stored in float32.
	ERR_FAIL_COND_V(uint64_t(live_masks) + 9 * patches.size() > 0x1000000, false);
	masks.resize(live_masks + 9 * patches.size());
	if (!patches.is_empty()) {
		memset(masks.ptrw() + live_masks, 0, 9 * patches.size() * sizeof(float));
	}
	mask_buffer = keep(rd->storage_buffer_create(masks.size() * sizeof(float), masks.span().reinterpret<uint8_t>()));
	geom.vertex_count = fixed_size * 8;
	geom.vertex_stride = sizeof(F4);
	geom.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
	geom.vertex_buffer = triangles;
	for (int i = 0; i < starts.size(); i++) {
		RD::AccelerationStructureInstance instance;
		geom.flags = coverage_info.has(i) ? 0 : RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
		instance.id = ray_offsets[i];
		instance.transform = transforms[i];
		geom.index_offset = ray_offsets[i] * 3 * sizeof(uint32_t);
		geom.index_count = 3 * source_count(i);
		AABB box;
		for (uint32_t j = 0; j < geom.index_count; j++) {
			const F4 &point = leaves[starts[i] + j / 3].position[j % 3];
			Vector3 pos(point.x, point.y, point.z);
			if (j == 0) {
				box.position = pos;
			}
			box.expand_to(pos);
		}
		caster_bounds.push_back(box);
		if (patches.has(i)) {
			// Keep a stable TLAS instance index without a placeholder BLAS.
			instance.mask = 0;
			instances.push_back(instance);
			continue;
		}
		BitField<RD::AccelerationStructureFlagBits> flags = RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT;
		if (bone_count[i]) {
			flags.set_flag(RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT);
		}
		instance.blas = keep(rd->blas_create(Span<RD::AccelerationStructureGeometry>(&geom, 1), flags));
		ERR_FAIL_COND_V(instance.blas.is_null(), false);
		startup_blas.push_back(instance.blas);
		instances.push_back(instance);
	}
	for (int i = 0; i < clone_pages.size(); i++) {
		int source = table[clone_pages[i]].material;
		auto instance = instances[source];
		if (bone_count[starts.size() + i]) {
			geom.flags = coverage_info.has(source) ? 0 : RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
			instance.id = copy_first[i] - (control_capacity - virtual_faces);
			geom.index_offset = instance.id * 3 * sizeof(uint32_t);
			geom.index_count = 3 * source_count(source);
			instance.blas = keep(rd->blas_create(Span<RD::AccelerationStructureGeometry>(&geom, 1), RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT | RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT));
			ERR_FAIL_COND_V(instance.blas.is_null(), false);
			startup_blas.push_back(instance.blas);
		}
		instance.transform = transforms[starts.size() + i];
		instances.push_back(instance);
	}
	// Level two stays resident. Level three is requested by sampled
	// secondary hits, independent of visibility in the primary camera.
	Vector<uint32_t> scores;
	scores.resize(MAX(1, int(starts.size())));
	scores.fill(0);
	ray_cuts.resize(starts.size());
	fallback_blas.resize(starts.size());
	uint32_t candidates = 0;
	if (disk && (feature_mask & 2048)) {
		cut_sizes.resize(starts.size());
		cut_sizes.fill(0);
		for (int i = 0; i < table.size(); i++) {
			const Cluster &page = table[i];
			int id = page.material;
			if (bone_count[id] || full_detail[id] || patches.has(id) || coverage_info.has(id)) {
				continue;
			}
			if (page.parent < 0) {
				ray_cuts.write[id].push_back(i);
			}
		}
		// Advance a whole level at a time. Carry shallow leaves forward
		// so uneven trees never lose coverage when refining other branches.
		for (int id = 0; id < starts.size(); id++) {
			Vector<int> &cut = ray_cuts.write[id];
			uint32_t faces = 0;
			for (uint32_t depth = 0; depth < cut_depth && !cut.is_empty(); depth++) {
				Vector<int> next;
				uint32_t count = 0;
				bool refined = false;
				for (int index : cut) {
					const Cluster &node = table[index];
					if (node.left) {
						refined = true;
						next.push_back(node.left);
						next.push_back(node.right);
						count += table[node.left].count + table[node.right].count;
					} else {
						next.push_back(index);
						count += node.count;
					}
					if (count > cut_limit) {
						break;
					}
				}
				if (!refined || count > cut_limit) {
					break;
				}
				cut = next;
				faces = count;
			}
			if (faces <= source_count(id)) {
				cut.clear();
				continue;
			}
			fallback_blas.write[id] = instances[id].blas;
			scores.write[id] = 0x80000000u;
			cut_sizes.write[id] = faces;
			eligible_cuts.push_back(id);
			ray_largest = MAX(ray_largest, faces);
			ray_capacity = MIN(ray_budget, ray_capacity + faces);
			candidates++;
		}
	}
	// Keep the shared-memory GPU allocator for small scenes. Larger
	// scenes use one score and one stable lease per eligible source.
	const uint32_t slots = candidates;
	ray_slots.resize(slots);
	if (slots > 64) {
		Vector<uint32_t> snapshot;
		snapshot.resize(2 * slots);
		snapshot.fill(0);
		memcpy(snapshot.ptrw() + slots, eligible_cuts.ptr(), slots * sizeof(uint32_t));
		ray_schedule = keep(rd->storage_buffer_create(snapshot.size() * sizeof(uint32_t), snapshot.span().reinterpret<uint8_t>()));
	} else if (slots) {
		const uint32_t groups = (starts.size() + 255) / 256;
		Vector<uint32_t> plan_data;
		plan_data.resize(2 * slots + cut_sizes.size() + (groups > 1 ? 8 * groups * slots : 0));
		plan_data.fill(0);
		memcpy(plan_data.ptrw() + 2 * slots, cut_sizes.ptr(), cut_sizes.size() * 4);
		ray_schedule = keep(rd->storage_buffer_create(plan_data.size() * 4, plan_data.span().reinterpret<uint8_t>()));
	}
	requested_cuts.resize(2 * slots);
	requested_cuts.fill(0);
	ray_scores = keep(rd->storage_buffer_create(scores.size() * 4, scores.span().reinterpret<uint8_t>()));
	const uint32_t detail_faces = 1;
	ray_detail = keep(rd->vertex_buffer_create(sizeof(Triangle), {}, RD::BUFFER_CREATION_AS_STORAGE_BIT | build_input));
	if (candidates) {
		indices.resize(detail_faces * 3);
		for (uint32_t i = 0; i < detail_faces; i++) {
			for (int j = 0; j < 3; j++) {
				indices.write[3 * i + j] = 8 * i + j;
			}
		}
		ray_indices = keep(rd->index_buffer_create(indices.size(), RD::INDEX_BUFFER_FORMAT_UINT32, indices.span().reinterpret<uint8_t>(), false, build_input));
		ERR_FAIL_COND_V(ray_indices.is_null(), false);
	}
	const bool refit_world = OS::get_singleton()->get_current_rendering_driver_name() == "vulkan" && OS::get_singleton()->get_environment("GODOT_CLUSTER_TLAS_REFIT") == "1";
	world = keep(rd->tlas_create(instances.size(), refit_world ? RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT : 0));
	ERR_FAIL_COND_V(world.is_null(), false);


	if (!bones.is_empty()) {
		RID weights = keep(rd->storage_buffer_create(influences.size() * sizeof(Influence), influences.to_byte_array()));
		dirty.resize(materials.size());
		dirty.fill(0);
		for (int i = 0; i < materials.size(); i++) {
			dirty.write[i] = bone_count[i] ? 1 : 0;
		}
		if (!rigs.is_empty()) {
			joint_buffer = keep(rd->storage_buffer_create(locals.size() * sizeof(Bone), locals.to_byte_array()));
			RID bind = keep(rd->storage_buffer_create(bindings.size() * sizeof(Bone), bindings.to_byte_array()));
			ERR_FAIL_COND_V(!setup_pass(hierarchy, ClusterShaders::hierarchy, { joint_buffer, bind, palette }), false);
		}
		if (!channels.is_empty()) {
			static_assert(sizeof(Channel) == 24);
			RID curve = keep(rd->storage_buffer_create(samples.size() * sizeof(Bone), samples.to_byte_array()));
			RID channel_buffer = keep(rd->storage_buffer_create(channels.size() * sizeof(Channel), channels.to_byte_array()));
			ERR_FAIL_COND_V(!setup_pass(playback, ClusterShaders::playback, { palette, curve, channel_buffer }), false);
		}
		dirty_buffer = keep(rd->storage_buffer_create(dirty.size() * 4));
		RID jobs = keep(rd->storage_buffer_create(((leaves.size() + 63) / 64) * 4));
		animation_queue = keep(rd->storage_buffer_create(12, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
		ERR_FAIL_COND_V(!setup_pass(schedule, ClusterShaders::schedule, { bind_rays, dirty_buffer, animation_queue, jobs }), false);
		actor_weights.resize(morphs.is_empty() ? 1 : materials.size() * 64);
		actor_weights.fill(0);
		morph_buffer = keep(rd->storage_buffer_create(actor_weights.size() * 4, actor_weights.to_byte_array()));
		RID shapes = keep(rd->storage_buffer_create(MAX(1, int(morphs.size())) * sizeof(F4), morphs.to_byte_array()));
		ERR_FAIL_COND_V(!setup_pass(skin, ClusterShaders::skin, { bind_pages, bind_rays, raster_pages, triangles, material_buffer, weights, palette, shapes, morph_buffer, jobs }), false);
	}
	live_count = live_capacity = live_resizes = 0;
	live_faces = keep(rd->storage_buffer_create(sizeof(Triangle)));
	live_cache = keep(rd->storage_buffer_create(8 * sizeof(F4)));
	tess_counts = keep(rd->storage_buffer_create(MAX(int(patches.size()), 1) * 32));
	rd->buffer_clear(tess_counts, 0, MAX(int(patches.size()), 1) * 32);
	if (!patches.is_empty()) {
		tess_plan = keep(rd->storage_buffer_create(patches.size() * 16));
		tess_queue = keep(rd->storage_buffer_create(patches.size() * 12, {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
		ERR_FAIL_COND_V(!setup_pass(allocation, ClusterShaders::allocation, { tess_counts }), false);
		ERR_FAIL_COND_V(!setup_pass(tess_schedule, ClusterShaders::tess_schedule, { tess_plan, tess_queue }), false);
		ERR_FAIL_COND_V(!setup_pass(subdivide, ClusterShaders::subdivide, {}), false);
	}
	code_buffer = keep(rd->storage_buffer_create(MAX(1, int(program.size())) * sizeof(Op), program.to_byte_array()));
	static_tiles = tiles.size();
	tile_slots = owners.size();
	tile_capacity = MAX(1u, uint32_t(tiles.size()));
	tile_demand_dirty = true;
	maps_dirty = false;
	tile_table = keep(rd->storage_buffer_create(tile_capacity * sizeof(Tile), tiles.span().reinterpret<uint8_t>()));
	tile_requests = keep(rd->storage_buffer_create(tile_capacity * 4));
	RD::TextureFormat fmt;
	fmt.width = width;
	fmt.height = height;
	fmt.format = RD::DATA_FORMAT_R32G32B32A32_SFLOAT;
	fmt.usage_bits = RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RD::TEXTURE_USAGE_STORAGE_BIT;
	gbuffer = keep(rd->texture_create(fmt, {}));
	fmt.usage_bits = RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT;
	motion = keep(rd->texture_create(fmt, {}));
	fmt.format = RD::DATA_FORMAT_D32_SFLOAT;
	fmt.usage_bits = RD::TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	RID depth = keep(rd->texture_create(fmt, {}));
	fmt.format = RD::DATA_FORMAT_R16G16B16A16_SFLOAT;
	fmt.usage_bits = RD::TEXTURE_USAGE_STORAGE_BIT;
	indirect = keep(rd->texture_create(fmt, {}));
	hdr = keep(rd->texture_create(fmt, {}));
	ERR_FAIL_COND_V(indirect.is_null(), false);
	fmt.format = RD::DATA_FORMAT_R8G8B8A8_UNORM;
	fmt.usage_bits = RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT;
	output = keep(rd->texture_create(fmt, {}));
	fmt.format = RD::DATA_FORMAT_R32_SFLOAT;
	depth_out = keep(rd->texture_create(fmt, {}));
	ERR_FAIL_COND_V(depth_out.is_null(), false);
	ERR_FAIL_COND_V(gbuffer.is_null() || depth.is_null() || output.is_null(), false);
	framebuffer = keep(rd->framebuffer_create({ gbuffer, depth }));
	// Append one generation per 64-pixel workgroup. Unoccupied blocks
	// need no history writes, even when the camera reveals old pixels.
	const uint32_t history_bytes = width * height * 8 + ((width * height + 63) / 64) * 8;
	RID history_pos = keep(rd->storage_buffer_create(history_bytes));
	rd->buffer_clear(history_pos, 0, history_bytes);
	RID history_light = keep(rd->storage_buffer_create(width * height * 16));
	RID spec_history = keep(rd->storage_buffer_create(width * height * 16));
	old_points = keep(rd->storage_buffer_create(live_draw_base() * 3 * sizeof(F4)));
	posed_bounds.resize(materials.size());
	world_probes = keep(rd->storage_buffer_create(3 * 2048 * 7 * sizeof(F4)));
	shadow_changes = keep(rd->storage_buffer_create(sizeof(shadow_updates)));
	shadow_dispatch = keep(rd->storage_buffer_create(9 * sizeof(uint32_t), {}, RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT));
	ERR_FAIL_COND_V(shadow_dispatch.is_null(), false);
	shadow_table = keep(rd->storage_buffer_create((2 * 2097152 + 32 + 32 * shadow_capacity) * 4));
	shadow_pool = keep(rd->storage_buffer_create(2 * shadow_capacity * 258 * 4));
	probes = keep(rd->storage_buffer_create(((width + 7) / 8) * ((height + 7) / 8) * 48));
	startup_aliases = aliases;
	startup_depth = history_pos;
	startup_diffuse = history_light;
	startup_specular = spec_history;
	return framebuffer.is_valid();
}

bool ClusterRendererRD::initialize_pass(int p_phase) {
	// Only unique geometries enter the queue. Rigid aliases share their
	// source BLAS. Spread builds over the existing five pipeline steps so
	// the first upload frame does not also build the entire ray scene.
	RD *rd = RD::get_singleton();
	if (p_phase >= 1 && p_phase <= 5) {
		const int begin = startup_blas.size() * (p_phase - 1) / 5;
		const int end = startup_blas.size() * p_phase / 5;
		for (int i = begin; i < end; i++) {
			ERR_FAIL_COND_V(rd->blas_build(startup_blas[i]) != OK, false);
		}
	} else if (p_phase == 6) {
		ERR_FAIL_COND_V(rd->tlas_build(world, instances) != OK, false);
		startup_blas.clear();
	}
	switch (p_phase) {
		case 1:
			return setup_pass(temporal, ClusterShaders::temporal, { gbuffer, indirect, startup_depth, startup_diffuse, raster_pages, commands, material_buffer, old_points, motion, startup_aliases, triangles, live_faces, lit_blocks });
		case 2:
			return setup_pass(select, ClusterShaders::cull, { metadata, commands, visible, material_buffer, raster_pages, requests, pyramid, micro_ids, tess_counts, micro_queue, candidates_buffer });
		case 3:
			return setup_pass(raster, ClusterShaders::vertex, { raster_pages, visible, material_buffer, startup_aliases, triangles, live_faces, tile_coverage }, ClusterShaders::fragment);
		case 4:
			return setup_pass(reduce, ClusterShaders::reduce, { gbuffer, pyramid, candidates_buffer, occlusion_queue }) &&
					setup_pass(resolve_plan, ClusterShaders::resolve_plan, { tile_coverage, resolve_queue }) &&
					setup_pass(shadow_plan, ClusterShaders::shadow_plan, { shadow_table, shadow_dispatch });
		case 5:
			if (!ray_slots.is_empty() && !setup_pass(rank_rays, ClusterShaders::rank_rays, { ray_scores, ray_schedule })) {
				return false;
			}
			if (!ray_slots.is_empty() && !setup_pass(match_cards, ClusterShaders::match_cards, { triangles, ray_detail })) {
				return false;
			}
			return setup_pass(tiny, ClusterShaders::micro, { raster_pages, material_buffer, micro_ids, commands, winners, gbuffer, depth_out, lighting_queue, lit_blocks, output, probes, tile_coverage });
		case 6:
			if (!setup_pass(lighting, ClusterShaders::trace, { triangles, material_buffer, cache, world, gbuffer, output, commands, indirect, raster_pages, albedo, light_buffer, tile_table, tile_requests, code_buffer, motion, startup_specular, hdr, startup_aliases, shadow_table, shadow_pool, probes, shadow_changes, world_probes, mask_buffer, live_faces, live_cache, ray_detail, ray_scores, lit_blocks, startup_depth, startup_diffuse })) {
				return false;
			}
			return !split_lighting || (setup_pass(card_lighting, ClusterShaders::trace, lighting.inputs) &&
					setup_pass(probe_lighting, ClusterShaders::trace, lighting.inputs));
		default:
			return false;
	}
}

// Feedback is delivered several frames after submission. Ignore callbacks
// belonging to a previous initialization of this renderer.
void ClusterRendererRD::feedback(PackedByteArray p_bytes, int64_t p_generation) {
	if (!ready || p_generation != generation || p_bytes.size() != wanted.size() * 4 || wanted.is_empty()) {
		return;
	}
	// A bit stays active for eight feedback samples, just like the old
	// per-page countdown. Rotate only on successful readbacks.
	const int words = wanted.size();
	uint32_t *history = demand_window.ptrw();
	uint32_t *active = wanted.ptrw();
	memcpy(history + demand_cursor * words, p_bytes.ptr(), p_bytes.size());
	demand_cursor = (demand_cursor + 1) % DEMAND_FRAMES;
	for (int i = 0; i < words; i++) {
		uint32_t mask = 0;
		for (int j = 0; j < DEMAND_FRAMES; j++) {
			mask |= history[j * words + i];
		}
		stream_dirty |= active[i] != mask;
		active[i] = mask;
	}
}

void ClusterRendererRD::set_out_of_core(bool p_enabled) {
	ERR_FAIL_COND(!pages.is_empty() || !resources.is_empty());
	disk = p_enabled;
}

bool ClusterRendererRD::store_page(const Triangle *p_source, uint32_t p_count, bool p_root, PageEncoder &p_encoder) {
	if (backing.is_null()) {
		Error err;
		backing = FileAccess::create_temp(FileAccess::WRITE_READ, "cluster_pages", "zst", false, &err);
		ERR_FAIL_COND_V(backing.is_null(), false);
	}
	uint32_t bytes = p_count * sizeof(Triangle);
	if (!p_encoder.context) {
		p_encoder.context = ZSTD_createCCtx();
		ERR_FAIL_NULL_V(p_encoder.context, false);
	}
	PackedByteArray &compressed = p_encoder.packed;
	const int64_t bound = ZSTD_compressBound(bytes);
	if (bound > compressed.size() && compressed.resize(bound) != OK) {
		return false;
	}
	DiskPage page;
	page.offset = backing->get_position();
	const int level = lighting_build.thread.is_started() ? -2 : 3;
	const size_t length = ZSTD_compressCCtx(p_encoder.context, compressed.ptrw(), compressed.size(), p_source, bytes, level);
	if (ZSTD_isError(length) || !length || !backing->store_buffer(compressed.ptr(), length)) {
		return false;
	}
	page.length = length;
	archive_bytes = page.offset + length;
	if (p_root) {
		page.raw.resize(bytes);
		memcpy(page.raw.ptrw(), p_source, bytes);
	}
	archive.push_back(page);
	return true;
}

bool ClusterRendererRD::valid_triangle(const Triangle &p_triangle, uint32_t p_material, int p_vertices) {
	for (int j = 0; j < 3; j++) {
		float index = p_triangle.normal[j].w;
		if (p_triangle.position[j].w != float(p_material) || !(index >= 0 && index < p_vertices)) {
			return false;
		}
	}
	return true;
}

void ClusterRendererRD::read_batch() {
	for (int i = 0; i < reads.size(); i++) {
		ReadJob &job = reads.write[i];
		backing->seek(job.offset);
		PackedByteArray packed = backing->get_buffer(job.length);
		job.result.resize(job.bytes);
		if (packed.size() != job.length || Compression::decompress(job.result.ptrw(), job.bytes, packed.ptr(), packed.size()) != job.bytes) {
			job.result.clear();
		} else if (loaded) {
			const Cluster &p = pages[job.page];
			for (uint32_t j = 0; j < p.count; j++) {
				if (!valid_triangle(reinterpret_cast<const Triangle *>(job.result.ptr())[j], p.material, vertex_counts[p.material])) {
					job.result.clear();
					break;
				}
			}
		}
	}
}

void ClusterRendererRD::finish_reads() {
	if (task < 0) {
		return;
	}
	WorkerThreadPool::get_singleton()->wait_for_task_completion(task);
	task = -1;
	for (const ReadJob &job : reads) {
		ERR_CONTINUE(job.result.is_empty());
		archive.write[job.page].raw = job.result;
		disk_reads++;
	}
	reads.clear();
}

// Sample on the render thread. Never wait for GPU completion or assume a
// device-local heap size is the application's current residency budget.
void ClusterRendererRD::update_pressure() {
	bool next = false;
#ifdef VULKAN_ENABLED
	if ((feature_mask & 256) && OS::get_singleton()->get_current_rendering_driver_name() == "vulkan") {
		VkPhysicalDevice device = reinterpret_cast<VkPhysicalDevice>(RD::get_singleton()->get_driver_resource(RD::DRIVER_RESOURCE_PHYSICAL_DEVICE));
		if (!budget_checked && device) {
			uint32_t count = 0;
			if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) == VK_SUCCESS && count) {
				Vector<VkExtensionProperties> extensions;
				extensions.resize(count);
				if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.ptrw()) == VK_SUCCESS) {
					budget_checked = true;
					for (const VkExtensionProperties &ext : extensions) {
						if (strcmp(ext.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0) {
							budget_supported = true;
						}
					}
				}
			}
		}
		if (device && budget_supported) {
			VkPhysicalDeviceMemoryBudgetPropertiesEXT info = {};
			info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
			VkPhysicalDeviceMemoryProperties2 props = {};
			props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
			props.pNext = &info;
			vkGetPhysicalDeviceMemoryProperties2(device, &props);
			VkDeviceSize largest = 0;
			for (uint32_t i = 0; i < props.memoryProperties.memoryHeapCount; ++i) {
				const VkMemoryHeap &heap = props.memoryProperties.memoryHeaps[i];
				if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heap.size > largest && info.heapBudget[i]) {
					largest = heap.size;
					heap_budget_mb = info.heapBudget[i] >> 20;
					headroom_mb = (info.heapBudget[i] - MIN(info.heapUsage[i], info.heapBudget[i])) >> 20;
					next = headroom_mb < (pressure ? 1024u : 512u);
				}
			}
		}
	}
#endif
	next |= (feature_mask & 1024) != 0;
	if (pressure != next) {
		pressure = next;
		transitions++;
		invalidate_plan();
		if (!owners.is_empty()) {
			maps_dirty = true;
		}
	}
}

void ClusterRendererRD::ray_feedback(PackedByteArray p_bytes, int64_t p_generation, int64_t p_frame) {
	const int slots = ray_slots.size();
	if (!ready || generation != p_generation || p_frame <= ray_stamp || p_bytes.size() != (slots > 64 ? slots : 2 * slots) * 4) {
		return;
	}
	Vector<uint32_t> plan;
	plan.resize(2 * slots);
	if (slots <= 64) {
		memcpy(plan.ptrw(), p_bytes.ptr(), p_bytes.size());
	} else {
		Vector<uint64_t> ranked;
		plan.fill(0);
		for (int i = 0; i < slots; i++) {
			uint32_t hits;
			memcpy(&hits, p_bytes.ptr() + i * 4, 4);
			if (hits) {
				hits += requested_cuts[i] ? hits / 4 : 0;
				ranked.push_back((uint64_t(UINT32_MAX - hits) << 32) | uint32_t(i));
			}
		}
		ranked.sort();
		uint32_t available = ray_capacity;
		for (uint64_t key : ranked) {
			uint32_t i = uint32_t(key);
			uint32_t id = eligible_cuts[i];
			if (cut_sizes[id] <= available) {
				plan.write[i] = id + 1;
				available -= cut_sizes[id];
			}
		}
		// Preserve physical order as scores fluctuate. New winners append
		// after incumbents. Compact holes only when growth would otherwise
		// exceed the budget or the occupied span is twice the live size.
		Vector<uint64_t> order;
		uint32_t high = 0;
		for (int i = 0; i < slots; i++) {
			if (plan[i] && requested_cuts[i]) {
				const uint32_t start = requested_cuts[slots + i];
				plan.write[slots + i] = start;
				high = MAX(high, start + cut_sizes[eligible_cuts[i]]);
				order.push_back((uint64_t(start) << 32) | uint32_t(i));
			}
		}
		order.sort();
		for (int i = 0; i < slots; i++) {
			if (plan[i] && !requested_cuts[i]) {
				plan.write[slots + i] = high;
				order.push_back(i);
				high += cut_sizes[eligible_cuts[i]];
			}
		}
		if (high > ray_capacity || high > 2 * (ray_capacity - available)) {
			uint32_t cursor = 0;
			for (uint64_t key : order) {
				uint32_t i = uint32_t(key);
				plan.write[slots + i] = cursor;
				cursor += cut_sizes[eligible_cuts[i]];
			}
		}
	}
	if (memcmp(requested_cuts.ptr(), plan.ptr(), plan.size() * 4) != 0) {
		requested_cuts = plan;
		stream_dirty = true;
	}
	ray_stamp = p_frame;
	ray_plans++;
}

void ClusterRendererRD::switch_ray_cut(int p_source, RID p_blas, uint32_t p_offset) {
	for (int i = 0; i < instances.size(); i++) {
		if (i != p_source && (i < starts.size() || bone_count[i] || table[clone_pages[i - starts.size()]].material != uint32_t(p_source))) {
			continue;
		}
		instances.write[i].blas = p_blas;
		instances.write[i].id = p_offset;
	}
	moved = true;
	shadow_valid = history_valid = false;
}

bool ClusterRendererRD::resize_ray_pool(uint32_t p_target) {
	if (p_target == ray_allocated) {
		return true;
	}
	RD *rd = RD::get_singleton();
	const auto flags = RD::BUFFER_CREATION_AS_STORAGE_BIT | RD::BUFFER_CREATION_DEVICE_ADDRESS_BIT | RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT;
	RID next = rd->vertex_buffer_create(MAX(1u, p_target) * sizeof(Triangle), {}, flags);
	ERR_FAIL_COND_V(next.is_null(), false);
	bool retain = false;
	for (const RaySlot &slot : ray_slots) {
		if (slot.vertices == ray_detail) {
			retain = true;
		}
	}
	// Existing BLAS retain their input buffer through RD dependencies. Only
	// shading moves to the new allocation. Copy the card links with the faces.
	if (ray_resident && rd->buffer_copy(ray_detail, next, 0, 0, MIN(ray_allocated, p_target) * sizeof(Triangle)) != OK) {
		rd->free_rid(next);
		return false;
	}
	// RD checks the maximum index of the entire buffer, including when
	// the BLAS uses a subrange. Grow both inputs as one generation.
	Vector<uint32_t> indices;
	indices.resize(MAX(1u, p_target) * 3);
	uint32_t *data = indices.ptrw();
	for (uint32_t i = 0; i < MAX(1u, p_target); i++) {
		for (uint32_t j = 0; j < 3; j++) {
			*data++ = 8 * i + j;
		}
	}
	RID next_indices = rd->index_buffer_create(indices.size(), RD::INDEX_BUFFER_FORMAT_UINT32, indices.span().reinterpret<uint8_t>(), false,
			RD::BUFFER_CREATION_DEVICE_ADDRESS_BIT | RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT);
	if (!replace_buffers({ ray_detail, ray_indices }, { next, next_indices }, retain)) {
		return false;
	}
	if (retain) {
		retired_vertices.push_back({ ray_detail, ray_indices });
	}
	ray_detail = next;
	ray_indices = next_indices;
	ray_allocated = p_target;
	ray_resizes++;
	return true;
}

RID ClusterRendererRD::build_ray_blas(uint32_t p_base, uint32_t p_faces) {
	RD *rd = RD::get_singleton();
	RD::AccelerationStructureGeometry geom;
	geom.flags = RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
	geom.vertex_buffer = ray_detail;
	geom.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
	geom.vertex_stride = sizeof(F4);
	geom.vertex_count = ray_allocated * 8;
	geom.index_buffer = ray_indices;
	geom.index_count = p_faces * 3;
	geom.index_offset = p_base * 3 * sizeof(uint32_t);
	RID blas = rd->blas_create(Span<RD::AccelerationStructureGeometry>(&geom, 1), RD::ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT);
	ERR_FAIL_COND_V(blas.is_null(), RID());
	if (rd->blas_build(blas) != OK) {
		rd->free_rid(blas);
		return RID();
	}
	return blas;
}

void ClusterRendererRD::stream_rays(Vector<uint8_t> &r_keep) {
	RD *rd = RD::get_singleton();
	// Retire all displaced owners before reusing any slot. A delayed plan
	// can move a surface between slots or be superseded while I/O runs.
	for (int i = 0; i < ray_slots.size(); i++) {
		RaySlot &slot = ray_slots.write[i];
		if (slot.owner >= 0 && (pressure || !(feature_mask & 2048) || requested_cuts[i] != uint32_t(slot.owner + 1) || requested_cuts[ray_slots.size() + i] != slot.base)) {
			switch_ray_cut(slot.owner, fallback_blas[slot.owner], ray_offsets[slot.owner]);
			rd->free_rid(slot.blas);
			ray_resident--;
			ray_faces -= slot.faces;
			slot = RaySlot();
			ray_drops++;
		}
	}
	for (int i = retired_vertices.size() - 1; i >= 0; i--) {
		bool used = false;
		for (const RaySlot &slot : ray_slots) {
			used |= slot.vertices == retired_vertices[i].vertices;
		}
		if (!used) {
			rd->free_rid(retired_vertices[i].vertices);
			rd->free_rid(retired_vertices[i].indices);
			retired_vertices.remove_at(i);
		}
	}
	uint32_t required = 0;
	if (!pressure && (feature_mask & 2048)) {
		for (int i = 0; i < ray_slots.size(); i++) {
			const uint32_t owner = requested_cuts[i];
			if (owner && owner <= uint32_t(cut_sizes.size())) {
				const uint32_t base = requested_cuts[ray_slots.size() + i];
				ERR_FAIL_COND(base >= ray_capacity || cut_sizes[owner - 1] > ray_capacity - base);
				required = MAX(required, base + cut_sizes[owner - 1]);
			}
		}
	}
	if (!required) {
		trim_age = 0;
		resize_ray_pool(0);
		return;
	}
	if (required > ray_allocated && !resize_ray_pool(MIN(ray_capacity, Math::next_power_of_2(required)))) {
		return;
	}
	if (required <= ray_allocated / 4) {
		if (!trim_age) {
			trim_age = 1;
		} else if (trim_age >= 64) {
			resize_ray_pool(Math::next_power_of_2(required));
			trim_age = 0;
		}
	} else {
		trim_age = 0;
	}
	uint32_t promotions = 0, promoted_faces = 0;
	for (int i = 0; i < ray_slots.size(); i++) {
		RaySlot &slot = ray_slots.write[i];
		int id = int(requested_cuts[i]) - 1;
		if (slot.owner >= 0 || id < 0 || id >= starts.size() || ray_cuts[id].is_empty()) {
			continue;
		}
		bool complete = true;
		for (int page : ray_cuts[id]) {
			const DiskPage &entry = archive[page];
			if (entry.raw.is_empty()) {
				complete = false;
				if (!r_keep[page] && task < 0 && reads.size() < 128) {
					reads.push_back({ page, entry.offset, entry.length, uint32_t(table[page].count * sizeof(Triangle)), {} });
				}
			}
			r_keep.write[page] = 1;
		}
		// Keep gathering missing pages after spending the BLAS budget.
		// An oversized first cut must still make progress.
		if (!complete || promotions >= 4 || (promotions && promoted_faces + cut_sizes[id] > 8192)) {
			continue;
		}
		Vector<Triangle> detail;
		detail.resize(cut_sizes[id]);
		uint32_t cursor = 0;
		for (int page : ray_cuts[id]) {
			ERR_FAIL_COND(table[page].count > cut_sizes[id] - cursor);
			memcpy(detail.ptrw() + cursor, archive[page].raw.ptr(), table[page].count * sizeof(Triangle));
			cursor += table[page].count;
		}
		ERR_FAIL_COND(cursor != cut_sizes[id]);
		const uint32_t base = requested_cuts[ray_slots.size() + i];
		ERR_FAIL_COND(base >= ray_allocated || detail.size() > ray_allocated - base);
		ERR_FAIL_COND(rd->buffer_update(ray_detail, base * sizeof(Triangle), detail.size() * sizeof(Triangle), detail.ptr()) != OK);
		// Rebuild the correspondence on every promotion, including when
		// reusing a slot. Both cuts are in the same source-local space.
		Push match = {};
		match.base_pages = base;
		match.surfaces = detail.size();
		match.pool_size = ray_offsets[id];
		match.clusters = source_count(id);
		compute(match_cards, match, detail.size());
		RID blas = build_ray_blas(base, detail.size());
		ERR_FAIL_COND(blas.is_null());
		slot.blas = blas;
		slot.vertices = ray_detail;
		slot.base = base;
		slot.faces = detail.size();
		ray_resident++;
		ray_faces += slot.faces;
		ray_peak = MAX(ray_peak, ray_resident);
		ray_peak_faces = MAX(ray_peak_faces, ray_faces);
		slot.owner = id;
		switch_ray_cut(id, blas, 0x800000u + base);
		ray_builds++;
		promoted_faces += slot.faces;
		promotions++;
		ray_batch_peak = MAX(ray_batch_peak, promotions);
	}
	// Rehome one surviving BLAS per idle integration. Keep the previous
	// structure active until its replacement is successfully recorded.
	if (!promotions && !retired_vertices.is_empty()) {
		for (int i = 0; i < ray_slots.size(); i++) {
			RaySlot &slot = ray_slots.write[i];
			if (slot.owner < 0 || slot.vertices == ray_detail) {
				continue;
			}
			RID next = build_ray_blas(slot.base, slot.faces);
			ERR_FAIL_COND(next.is_null());
			switch_ray_cut(slot.owner, next, 0x800000u + slot.base);
			rd->free_rid(slot.blas);
			slot.blas = next;
			slot.vertices = ray_detail;
			ray_migrations++;
			break;
		}
	}
}

// Predict only immutable archive reads. The GPU visibility feedback still
// owns the cut and wins every slot over speculative pages.
void ClusterRendererRD::forecast_pages(Vector3 p_eye) {
	if (!primary_count || !disk || wanted.is_empty()) {
		return;
	}
	if (!eye_valid) {
		last_eye = predicted_eye = p_eye;
		eye_valid = true;
	}
	Vector3 delta = p_eye - last_eye;
	// Ignore short tactical pans. They tend to revisit the same resident
	// geometry and churn the archive. Demand feedback remains per frame.
	if (delta.length_squared() >= 24.0f * 24.0f) {
		predicted_eye = p_eye + delta.normalized() * 36.0f;
		last_eye = p_eye;
		forecast_pending = true;
		stream_dirty = true;
	}
}

void ClusterRendererRD::stream() {
	// While reprojecting, feedback may arrive without changing residency.
	// Skip repacking the same page tree, but never strand a read or a BLAS.
	if (!retired_vertices.is_empty() || (trim_age && ++trim_age >= 64)) {
		stream_dirty = true;
	}
	uint32_t policy = (feature_mask & 2048) | uint32_t(pressure);
	if (!stream_dirty && policy == stream_policy && task >= 0 && !WorkerThreadPool::get_singleton()->is_task_completed(task)) {
		skipped_stream_scans++;
		return;
	}
	if (!stream_dirty && policy == stream_policy && task < 0 && reads.is_empty()) {
		bool settled = true;
		for (int i = 0; i < ray_slots.size(); i++) {
			uint32_t target = policy == 2048 ? requested_cuts[i] : 0;
			if (uint32_t(ray_slots[i].owner + 1) != target || (target && ray_slots[i].base != requested_cuts[ray_slots.size() + i])) {
				settled = false;
				break;
			}
		}
		if (settled) {
			return;
		}
	}
	stream_policy = policy;
	stream_dirty = false;
	if (task >= 0 && WorkerThreadPool::get_singleton()->is_task_completed(task)) {
		finish_reads();
	}
	RD *rd = RD::get_singleton();
	Vector<int> queue;
	Vector<uint32_t> offsets;
	offsets.resize(table.size());
	offsets.fill(UINT32_MAX);
	uint32_t used = 0;
	uint32_t pending = 0;
	Vector<uint8_t> keep_page;
	keep_page.resize(table.size());
	keep_page.fill(0);
	for (int i = 0; i < table.size(); i++) {
		if (table[i].parent < 0) {
			queue.push_back(i);
			offsets.write[i] = used;
			used += table[i].count;
		}
	}
	// Pack in breadth-first order. A sibling pair either fits together
	// or the parent remains the drawable fallback for the whole region.
	for (int i = 0; i < queue.size(); i++) {
		const Cluster &p = table[queue[i]];
		if (!p.left || !(wanted[p.left >> 5] & (1u << (p.left & 31)))) {
			continue;
		}
		uint32_t pair_count = table[p.left].count + table[p.right].count;
		const uint32_t limit = MIN(capacity, budget);
		if (used + pending + pair_count > (pressure ? limit / 2 : limit)) {
			continue;
		}
		if (disk) {
			keep_page.write[p.left] = keep_page.write[p.right] = 1;
			if (archive[p.left].raw.is_empty() || archive[p.right].raw.is_empty()) {
				pending += pair_count;
				if (task < 0 && reads.size() < 128) {
					for (uint32_t child : { p.left, p.right }) {
						const DiskPage &entry = archive[child];
						if (entry.raw.is_empty()) {
							reads.push_back({ int(child), entry.offset, entry.length, uint32_t(table[child].count * sizeof(Triangle)), {} });
						}
					}
				}
				continue;
			}
		}
		for (uint32_t child : { p.left, p.right }) {
			queue.push_back(child);
			offsets.write[child] = used;
			used += table[child].count;
		}
	}
	uint32_t prior_builds = ray_builds;
	stream_rays(keep_page);
	if (forecast_pending && !pressure && task < 0 && reads.is_empty()) {
		// Spend a single batch per camera advance. A stationary view must
		// not churn the cold cache by repeatedly visiting speculative pages.
		forecast_pending = false;
		// Read up to 32 child pages on an idle I/O pass. Child pairs are
		// fetched in tree order. They stay in the bounded CPU cache until
		// real demand can admit both children without displacing a parent.
		for (int i = 0; i < table.size() && reads.size() < 32; i++) {
			const Cluster &c = table[i];
			if (c.material >= uint32_t(primary_count) || c.parent < 0 || keep_page[i] || !archive[i].raw.is_empty() ||
					!instances[c.material].mask) {
				continue;
			}
			const Vector3 center = transforms[c.material].xform(Vector3(c.sphere.x, c.sphere.y, c.sphere.z));
			const float reach = 82.0f + c.sphere.w;
			if (center.distance_squared_to(predicted_eye) > reach * reach) {
				continue;
			}
			DiskPage &entry = archive.write[i];
			if (entry.last_used && frame - entry.last_used < 60) {
				continue;
			}
			entry.last_used = frame;
			entry.prefetched = true;
			reads.push_back({ i, entry.offset, entry.length, uint32_t(c.count * sizeof(Triangle)), {} });
			predicted_reads++;
		}
	}
	// Reuse physical addresses of retained pages. A dense breadth-first
	// repack is only needed if fragmentation prevents a complete cut.
	if (ready && primary_count && disk && bones.is_empty() && !queue.is_empty()) {
		Vector<uint64_t> occupied;
		for (int id : queue) {
			const Cluster &p = table[id];
			if (p.first != UINT32_MAX) {
				occupied.push_back((uint64_t(p.first) << 32) | p.count);
			}
		}
		occupied.sort();
		uint32_t cursor = 0;
		Vector<Pair<uint32_t, uint32_t>> free_ranges;
		for (uint64_t range : occupied) {
			const uint32_t begin = range >> 32;
			if (cursor < begin) {
				free_ranges.push_back({ cursor, begin - cursor });
			}
			cursor = begin + uint32_t(range);
		}
		if (cursor < capacity) {
			free_ranges.push_back({ cursor, capacity - cursor });
		}
		Vector<uint32_t> stable;
		stable.resize(table.size());
		stable.fill(UINT32_MAX);
		Vector<uint64_t> incoming;
		for (int id : queue) {
			const Cluster &p = table[id];
			if (p.first != UINT32_MAX) {
				stable.write[id] = p.first;
			} else {
				incoming.push_back((uint64_t(p.count) << 32) | uint32_t(id));
			}
		}
		// Place the largest additions first in the smallest usable hole.
		// On fragmentation, compact only the suffix that needs to move.
		incoming.sort();
		bool fits = true;
		for (int i = incoming.size() - 1; i >= 0; --i) {
			const uint32_t count = incoming[i] >> 32;
			int best = -1;
			for (int r = 0; r < free_ranges.size(); ++r) {
				if (free_ranges[r].second >= count && (best < 0 || free_ranges[r].second < free_ranges[best].second)) {
					best = r;
					if (free_ranges[r].second == count) {
						break;
					}
				}
			}
			if (best < 0) {
				fits = false;
				break;
			}
			auto &hole = free_ranges.write[best];
			stable.write[uint32_t(incoming[i])] = hole.first;
			hole.first += count;
			hole.second -= count;
		}
		if (!fits) {
			// Retain the longest old prefix whose gaps fit in the unused
			// capacity. Everything else can always fit contiguously after it.
			uint32_t end = 0;
			uint32_t remaining = used;
			for (uint64_t range : occupied) {
				const uint32_t begin = range >> 32;
				if (begin > capacity - remaining) {
					break;
				}
				end = begin + uint32_t(range);
				remaining -= uint32_t(range);
			}
			uint32_t next = end;
			for (int id : queue) {
				const Cluster &p = table[id];
				if (p.first < end) {
					stable.write[id] = p.first;
				} else {
					stable.write[id] = next;
					next += p.count;
				}
			}
			DEV_ASSERT(next <= capacity);
			repacks++;
		}
		for (int id : queue) {
			preserved_pages += table[id].first == stable[id] ? 1 : 0;
		}
		offsets = stable;
	}
	// Revisit the CPU archive once a promoted cut no longer pins its pages.
	stream_dirty = prior_builds != ray_builds;
	// Keep a second, CPU-only working set of recently evicted immutable pages.
	// Never pin GPU slots or charge the fallback roots against this cache.
	Vector<uint64_t> cold_pages;
	cached_faces = 0;
	// The initial upload must also publish every nonresident child and
	// its UINT32_MAX sentinel, even when only the roots are drawable.
	int first_change = ready ? int(table.size()) : 0;
	int last_change = ready ? -1 : int(table.size()) - 1;
	resident = used;
	for (int i = 0; i < table.size(); i++) {
		Cluster &page = table.write[i];
		if (disk && page.parent >= 0 && !archive[i].raw.is_empty()) {
			DiskPage &entry = archive.write[i];
			if (keep_page[i]) {
				if (entry.prefetched) {
					prediction_hits++;
					entry.prefetched = false;
				}
				cache_hits += entry.cold ? 1 : 0;
				entry.cold = false;
				entry.last_used = frame;
			} else {
				entry.cold = true;
				cached_faces += page.count;
				cold_pages.push_back((uint64_t(frame - entry.last_used) << 32) | uint32_t(i));
			}
		}
		if (page.first == offsets[i]) {
			offsets.write[i] = UINT32_MAX;
			continue;
		}
		first_change = MIN(first_change, i);
		last_change = MAX(last_change, i);
		page.first = offsets[i];
		if (page.first == UINT32_MAX) {
			evictions++;
			continue;
		}
		uploads++;
	}
	// Merge adjacent replacements in the new cut
	// without reuploading unchanged pages or staging the whole pool.
	// Best-fit allocation produces contiguous ranges in address order,
	// not in traversal order. Record one transfer for adjacent dirty pages.
	Vector<uint64_t> replacements;
	for (int i : queue) {
		if (offsets[i] != UINT32_MAX) {
			replacements.push_back((uint64_t(offsets[i]) << 32) | uint32_t(i));
		}
	}
	replacements.sort();
	LocalVector<Triangle> batch;
	uint32_t start = 0;
	auto flush = [&]() {
		if (!batch.is_empty()) {
			rd->buffer_update(bind_pages.is_valid() ? bind_pages : raster_pages, start * sizeof(Triangle), batch.size() * sizeof(Triangle), batch.ptr());
			upload_batches++;
			batch.clear();
		}
	};
	for (uint64_t item : replacements) {
		const int i = int(uint32_t(item));
		const Cluster &page = table[i];
		if (page.first != start + batch.size() || batch.size() + page.count > 2048) {
			flush();
		}
		if (batch.is_empty()) {
			start = page.first;
		}
		const void *source = disk ? static_cast<const void *>(archive[i].raw.ptr()) :
				static_cast<const void *>((page.source & 0x80000000u ? proxies.ptr() : leaves.ptr()) + (page.source & 0x7fffffffu));
		const int offset = batch.size();
		batch.resize(offset + page.count);
		memcpy(batch.ptr() + offset, source, page.count * sizeof(Triangle));
	}
	flush();
	const uint32_t cold_limit = pressure ? MIN(capacity, budget) / 4 : MIN(capacity, budget);
	if (cached_faces > cold_limit) {
		cold_pages.sort();
		for (int i = cold_pages.size() - 1; cached_faces > cold_limit && i >= 0; --i) {
			int index = int(uint32_t(cold_pages[i]));
			cached_faces -= table[index].count;
			archive.write[index].raw.clear();
			archive.write[index].prefetched = false;
			archive.write[index].cold = false;
		}
	}
	if (task < 0 && !reads.is_empty()) {
		task = WorkerThreadPool::get_singleton()->add_task(callable_mp(this, &ClusterRendererRD::read_batch), false, "Cluster page reads");
	}
	if (last_change >= first_change) {
		rd->buffer_update(metadata, first_change * sizeof(Cluster), (last_change - first_change + 1) * sizeof(Cluster), table.ptr() + first_change);
	}
}

void ClusterRendererRD::draw(const Push &p_view, bool p_first) {
	RD *rd = RD::get_singleton();
	Vector<Color> clear = { Color(0, 0, 0, 0) };
	auto draw_list = p_first ? rd->draw_list_begin(framebuffer, RD::DRAW_CLEAR_ALL, clear, 0.0f) : rd->draw_list_begin(framebuffer);
	rd->draw_list_bind_render_pipeline(draw_list, raster.pipeline);
	rd->draw_list_bind_uniform_set(draw_list, raster.bindings, 0);
	rd->draw_list_set_push_constant(draw_list, &p_view, sizeof(p_view));
	rd->draw_list_draw_indirect(draw_list, false, commands, p_first ? 48 : 64, 1, 16);
	rd->draw_list_end();
}

void ClusterRendererRD::compute(const Pass &p_pass, const Push &p_push, uint32_t p_count, bool p_compact) {
	if (!p_count) {
		return;
	}
	RD *rd = RD::get_singleton();
	auto list = rd->compute_list_begin();
	const Pass *kernel = &p_pass;
	if (&p_pass == &lighting && split_lighting) {
		switch (p_push.mode) {
			case 1:
			case 2:
			case 3:
				break; // Final color and reflections.
			case 4:
			case 7:
			case 9:
			case 10:
				kernel = &probe_lighting;
				break;
			default:
				kernel = &card_lighting;
		}
	}
	rd->compute_list_bind_compute_pipeline(list, kernel->pipeline);
	rd->compute_list_bind_uniform_set(list, kernel->bindings, 0);
	rd->compute_list_set_push_constant(list, &p_push, sizeof(Push));
	if (&p_pass == &select && p_push.mode == 11) {
		rd->compute_list_dispatch_indirect(list, occlusion_queue, 0);
	} else if (&p_pass == &lighting && (p_push.mode == 11 || p_push.mode == 8 || p_push.mode == 6)) {
		const uint32_t offset = p_push.mode == 11 ? 0 : (p_push.mode == 8 ? 12 : 24);
		rd->compute_list_dispatch_indirect(list, shadow_dispatch, offset);
	} else if (&p_pass == &tiny && p_push.mode == 3) {
		rd->compute_list_dispatch_indirect(list, resolve_queue, 0);
	} else if (p_compact) {
		rd->compute_list_dispatch_indirect(list, &p_pass == &tiny ? micro_queue : lighting_queue, &p_pass == &lighting && p_push.mode == 7 ? 12 : 0);
	} else {
		uint32_t groups = (p_count + 63) / 64;
		uint32_t rows = (groups + 65534) / 65535;
		rd->compute_list_dispatch(list, (groups + rows - 1) / rows, rows, 1);
	}
	rd->compute_list_end();
}

void ClusterRendererRD::detail_feedback(PackedByteArray p_bytes, int64_t p_generation, int64_t p_frame, int64_t p_epoch) {
	if (!ready || generation != p_generation || last_detail_frame >= p_frame || p_bytes.size() != patches.size() * 32 || p_epoch != plan_epoch) {
		return;
	}
	last_detail_frame = p_frame;
	const uint32_t *data = reinterpret_cast<const uint32_t *>(p_bytes.ptr());
	// A packed allocation must be adopted atomically. Never mix offsets from
	// different layouts, even when individual slot revisions still match.
	uint32_t end = 0;
	for (const KeyValue<int, Patch> &entry : patches) {
		const Patch &patch = entry.value;
		if (!patch.count || !instances[entry.key].mask) {
			continue;
		}
		const uint32_t *result = data + 8 * patch.slot;
		if (result[1] != patch.page.left || !result[2] || result[2] > split_limit || result[3] != uint32_t(patch.count) ||
				result[5] != end || result[6] < result[3] || result[6] > patch.limit || result[6] > live_limit - end) {
			lod_discards++;
			plan_dirty = true;
			return;
		}
		end += result[6];
	}
	for (KeyValue<int, Patch> &entry : patches) {
		Patch &patch = entry.value;
		if (!patch.count || !instances[entry.key].mask) {
			continue;
		}
		const uint32_t *result = data + 8 * patch.slot;
		patch.gpu_split = result[2];
		patch.plan_offset = result[5];
		patch.plan_faces = result[6];
		// A preceding in-flight submission may already have applied this job.
		patch.plan_build = result[7] && result[0] == patch.active_faces;
		lod_updates++;
	}
	plan_valid = true;
}

RID ClusterRendererRD::render(Transform3D p_camera, float p_fov, float p_error, Vector3 p_light, Color p_power, int p_mode) {
	ERR_FAIL_COND_V(!ready || p_fov <= 0 || p_fov >= 179, RID());
	RD *rd = RD::get_singleton();
	static const bool profile = OS::get_singleton()->get_environment("GODOT_CLUSTER_TIMING") == "1";
	auto stamp = [&](const char *p_label) {
		if (profile) {
			rd->capture_timestamp(p_label);
		}
	};
	if (profile) {
		uint64_t last = 0;
		String timings;
		for (uint32_t j = 0; j < rd->get_captured_timestamps_count(); j++) {
			String label = rd->get_captured_timestamp_name(j);
			if (!label.begins_with("Cluster/")) {
				continue;
			}
			uint64_t now = rd->get_captured_timestamp_gpu_time(j);
			if (last && now >= last) {
				timings += " " + label.trim_prefix("Cluster/") + "=" + itos((now - last) / 1000);
			}
			last = now;
			if (label == "Cluster/shade") {
				print_line("Cluster GPU us" + timings);
				break;
			}
		}
	}
	stamp("Cluster/start");
	const bool old_pressure = pressure;
	if (render_calls++ % 30 == 0) {
		update_pressure();
	}
	const bool rigid_geometry = !moved && history_valid;
	const uint32_t old_uploads = uploads, old_evictions = evictions;
	forecast_pages(p_camera.origin);
	stream();
	static const bool trace_stream = OS::get_singleton()->get_environment("GODOT_STREAM_TRACE") == "1";
	if (trace_stream && render_calls % 60 == 0) {
		print_line(vformat("Stream frame=%d eye=%s resident=%d capacity=%d uploads=%d evictions=%d reads=%d predicted=%d hits=%d retained=%d repacks=%d pressure=%d",
				render_calls, p_camera.origin, resident, capacity, uploads, evictions, disk_reads, predicted_reads, prediction_hits, preserved_pages, repacks, int(pressure)));
	}
	uint32_t args[56] = {};
	args[55] = animated_copies;
	args[24] = disk_reads;
	args[25] = leaves.size() + virtual_faces;
	args[26] = input_faces;
	args[27] = uint32_t(archive_bytes);
	args[1] = args[13] = args[17] = 1;
	args[19] = card_texels;
	args[20] = resident;
	args[21] = uploads;
	args[22] = evictions;
	args[23] = capacity;
	// Keep the physical texture cache hot across short gaps. Logical
	// ownership and async results are still retired immediately.
	if (tiles.is_empty() && tile_slots && retain_frames && ++idle_tiles >= retain_frames) {
		maps_dirty = true;
	}
	uint32_t prior_bakes = baked_maps;
	finish_texture_jobs(false);
	ERR_FAIL_COND_V(maps_dirty && !sync_maps(), RID());
	uint32_t prior_uploads = tile_uploads;
	if (!tiles.is_empty() && (tile_demand_dirty || tile_task >= 0 || !tile_reads.is_empty() ||
								 old_pressure != pressure || static_features != feature_mask)) {
		tile_demand_dirty = false;
		update_tiles();
	}

	// Only reuse a settled rigid layer. Keep polling residency every call,
	// and back off progressive refreshes as illumination converges.
	const bool rigid = !dynamic_graph && (feature_mask & 516) == 516 && p_mode == 1 &&
			bones.is_empty() && patches.is_empty() && ray_shaders.is_empty() && static_features == feature_mask;
	const bool same_pages = !moved && history_valid && old_uploads == uploads && old_evictions == evictions;
	const bool same_visibility = rigid && same_pages &&
			static_camera == p_camera && static_fov == p_fov && static_error == p_error;
	reused_visibility += same_visibility;
	composite_camera = p_camera;
	const bool unchanged = rigid && same_pages && !dynamic_refresh && !static_dirty && old_pressure == pressure &&
			prior_bakes == baked_maps && static_light == p_light && static_power == p_power;
	// Only indirect light is reprojected. The current scene always supplies
	// the original opaque materials, shadows, depth and motion vectors.
	if ((feature_mask & 12288) == 12288 && unchanged && !same_visibility && stable_cards >= 24 &&
			static_error == p_error && static_fov == p_fov && reuse_age < 5 &&
			static_camera.origin.distance_squared_to(p_camera.origin) <= 0.75f * 0.75f &&
			static_camera.basis.get_rotation_quaternion().angle_to(p_camera.basis.get_rotation_quaternion()) < 0.01745f) {
		steady_frames = 0;
		reuse_age++;
		projected_frames++;
		return output;
	}
	const bool steady = same_visibility && unchanged && prior_uploads == tile_uploads;
	steady_frames = steady ? MIN(steady_frames + 1, 128u) : 0;
	const uint32_t refresh_interval = steady_frames >= 128 ? 32 : (steady_frames >= 32 ? 4 : 1);
	if (reuse_age + 1 < refresh_interval) {
		reuse_age++;
		reused_frames++;
		return output;
	}
	reuse_age = 0;
	// World-space diffuse lighting survives camera motion. Count actual
	// integrations, not calls that returned the cached composite.
	const bool same_lighting = rigid && rigid_geometry && !static_dirty && static_light == p_light && static_power == p_power &&
			prior_bakes == baked_maps;
	stable_cards = same_lighting ? MIN(stable_cards + 1, 25u) : 0;
	if (moved && stable_cards > 20) {
		// A ray LOD switch needs a pass over all four chart phases.
		stable_cards = 20;
	}
	relight |= static_light != p_light || static_power != p_power;
	static_dirty = p_mode != 1;
	static_camera = p_camera;
	static_light = p_light;
	static_power = p_power;
	static_fov = p_fov;
	static_error = p_error;
	if ((static_features ^ feature_mask) & 16896) {
		history_valid = false;
	}
	static_features = feature_mask;
	// Partial tiles use a linear visibility layout and the original grid scan.
	const bool compact_probes = (feature_mask & 16912) == 16912 && ((width | height) & 7) == 0;
	if (!same_visibility) {
		if (!wanted.is_empty()) {
			rd->buffer_clear(requests, 0, wanted.size() * 4);
		}
		const uint32_t dispatch[3] = { 0, 1, 1 };
		rd->buffer_update(micro_queue, 0, sizeof(dispatch), dispatch);
		if (feature_mask & 512) {
			const uint32_t blocks = (width * height + 63) / 64;
			const uint32_t queues[6] = { 0, blocks > 65535 ? 4u : 1u, 1, 0, 1, 1 };
			if (blocks > 65535) {
				rd->buffer_clear(lit_blocks, (2 * blocks + 1) * sizeof(uint32_t), sizeof(uint32_t));
			}
			rd->buffer_update(lighting_queue, 0, sizeof(queues), queues);
			if (compact_probes) {
				rd->buffer_clear(lit_blocks, (width * height / 64) * sizeof(uint32_t), sizeof(uint32_t));
			}
		}
	}
	if (!tiles.is_empty()) {
		rd->buffer_clear(tile_requests, 0, tiles.size() * 4);
	}
	if (!bones.is_empty()) {
		Push pose = {};
		pose.surfaces = fixed_faces;
		pose.clusters = resident;
		if (!rigs.is_empty()) {
			pose.base_pages = bindings.size() / 2;
			compute(hierarchy, pose, pose.base_pages);
		}
		if (!channels.is_empty()) {
			pose.frame = frame;
			pose.base_pages = channels.size();
			pose.eye.w = clip_time;
			compute(playback, pose, channels.size());
			for (KeyValue<int, Track> &item : tracks) {
				int id = item.key;
				int copy = id - starts.size();
				Track &track = item.value;
				float radius = pages[clone_pages[copy]].sphere.w;
				if (track.live) {
					// Retain a conservative envelope for delayed frames even
					// after the source returns to the bind pose.
					track.expansion = MAX(track.expansion, table[clone_pages[copy]].sphere.w - radius);
					track.stretch = MAX(track.stretch, 1 + track.expansion / MAX(radius, 0.000001f));
				}
				float extent = radius + track.expansion + morph_radius[id] * track.stretch;
				if (extent != copy_bounds[copy].sphere.w) {
					copy_bounds.write[copy].sphere.w = extent;
					rd->buffer_update(metadata, (table.size() + copy) * sizeof(Cluster), sizeof(Cluster), copy_bounds.ptr() + copy);
				}
				dirty.write[id] = 1;
			}
		}
		// Streaming can replace any resident raster page, even on a still pose.
		compute(skin, pose, resident);
		uint32_t header[] = { 0, 1, 1 };
		rd->buffer_update(animation_queue, 0, sizeof(header), header);
		rd->buffer_update(dirty_buffer, 0, dirty.size() * 4, dirty.ptr());
		pose.mode = 1;
		compute(schedule, pose, pose.surfaces);
		auto list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, skin.pipeline);
		rd->compute_list_bind_uniform_set(list, skin.bindings, 0);
		rd->compute_list_set_push_constant(list, &pose, sizeof(Push));
		rd->compute_list_dispatch_indirect(list, animation_queue, 0);
		rd->compute_list_end();
		for (int i = 0; i < instances.size(); i++) {
			if (bone_count[i]) {
				args[47] += source_count(i < starts.size() ? i : int(table[clone_pages[i - starts.size()]].material));
				if (dirty[i]) {
					ERR_FAIL_COND_V(rd->blas_build(instances[i].blas) != OK, RID());
					moved = true;
				}
			}
		}
		dirty.fill(0);
	}
	live_count = 0;
	bool needs_detail = false;
	if (plan_valid) {
		plan_frames++;
	}
	uint32_t refinement_budget = live_limit;
	for (const KeyValue<int, Patch> &entry : patches) {
		if (instances[entry.key].mask) {
			refinement_budget -= entry.value.count;
		}
	}
	if (pressure) {
		refinement_budget /= 2;
	}
	uint32_t free_refinement = refinement_budget;
	for (KeyValue<int, Patch> &item : patches) {
		int id = item.key;
		Patch &patch = item.value;
		patch.batch_image.unref();
		if (patch.idle_count && (pressure || ++patch.idle_age > retain_frames)) {
			release_idle_ray(patch);
		}
		patch.requested = 0;
		if (!patch.count || !instances[id].mask) {
			patch.offset = UINT32_MAX;
			continue;
		}
		needs_detail = true;
		if (patch.changed) {
			uint32_t constraints = patch.limit | (patch.stitched ? 0x80000000u : 0u) | (patch.pixels <= 0 ? 0x40000000u : 0u);
			rd->buffer_update(tess_counts, 32 * patch.slot + 16, sizeof(constraints), &constraints);
		}
		if (plan_valid) {
			patch.requested = patch.plan_faces;
			live_count = patch.plan_offset + patch.plan_faces;
			continue;
		}
		// Bootstrap a new layout until the first complete GPU plan arrives.
		uint32_t split = 1;
		if (patch.pixels > 0) {
			if (!patch.gpu_split) {
				Vector3 center = transforms[id].xform(caster_bounds[id].get_center());
				Vector3 scale = transforms[id].basis.get_scale().abs();
				float extent = scale[scale.max_axis_index()];
				float near_distance = MAX(0.01f, center.distance_to(p_camera.origin) - patch.page.sphere.w * extent);
				float focal = height * 0.5f / Math::tan(Math::deg_to_rad(p_fov * 0.5f));
				patch.gpu_split = uint32_t(Math::ceil(CLAMP(-patch.page.error * extent * focal / near_distance, 1.0f, float(split_limit))));
			}
			uint32_t limit = MIN(patch.limit, refinement_budget + patch.count);
			split = MIN(patch.gpu_split, uint32_t(Math::sqrt(float(limit / patch.count))));
		}
		// Stitched triangles have an inner grid and three edge strips.
		patch.requested = (split * split - (patch.stitched ? split - 1 : 0)) * patch.count;
		refinement_budget -= patch.requested - patch.count;
		live_count += patch.requested;
	}
	quiet_frames = live_count <= live_capacity / 4 && live_capacity ? quiet_frames + 1 : 0;
	if (live_count > live_capacity || quiet_frames > (pressure ? 0u : retain_frames)) {
		quiet_frames = 0;
		uint32_t forecast = live_count;
		// A burst of similarly sized patches should not force one rebind
		// per growth step. Limit first-use headroom to 8192 triangles.
		if (!pressure && !live_capacity && retain_frames && live_count) {
			forecast = MAX(forecast, MIN(control_capacity, 8192u));
		}
		uint32_t target = live_count ? MIN(MIN(live_limit, control_capacity), Math::next_power_of_2(forecast)) : 0;
		ERR_FAIL_COND_V(!resize_live_faces(target), RID());
	}
	// Schedule only dirty ranges. Upload one compact batch without touching
	// the indirect command buffer from the host.
	struct Task {
		uint32_t slot, count, split, stitched;
	};
	LocalVector<Task> tasks;
	uint32_t cursor = 0;
	for (const KeyValue<int, Patch> &item : patches) {
		const Patch &patch = item.value;
		if (!patch.requested) {
			continue;
		}
		if (patch.changed || patch.requested != patch.active_faces || patch.offset != (plan_valid ? patch.plan_offset : cursor) || patch.bindings.is_null()) {
			uint32_t split = uint32_t(Math::round(Math::sqrt(float(patch.requested / patch.count))));
			tasks.push_back({ uint32_t(patch.slot), uint32_t(patch.count), split, uint32_t(patch.stitched) });
		}
		cursor += patch.requested;
	}
	if (!tasks.is_empty()) {
		rd->buffer_update(tess_plan, 0, tasks.size() * sizeof(Task), tasks.ptr());
		Push plan = {};
		plan.surfaces = tasks.size();
		compute(tess_schedule, plan, plan.surfaces);
	}
	cursor = 0;
	for (KeyValue<int, Patch> &item : patches) {
		int id = item.key;
		Patch &patch = item.value;
		if (!patch.requested) {
			continue;
		}
		uint32_t offset = plan_valid ? patch.plan_offset : cursor;
		cursor += patch.requested;
		bool scheduled = plan_valid && patch.plan_build;
		patch.plan_build = false;
		plan_builds += scheduled;
		bool resized = scheduled || patch.requested != patch.active_faces || patch.glass != patch.blas_glass;
		bool rebuild = resized || patch.changed;
		if (!rebuild && offset == patch.offset && patch.bindings.is_valid()) {
			continue;
		}
		if (resized && patch.idle_count == patch.requested && patch.idle_glass == patch.glass) {
			instances.write[id].blas = patch.idle_blas;
			patch.vertices = patch.idle_vertices;
			patch.active_faces = patch.idle_count;
			patch.blas_glass = patch.glass;
			idle_ray_faces -= patch.idle_count;
			patch.idle_count = 0;
			patch.idle_blas = patch.idle_vertices = RID();
			reused_ray_buffers++;
			history_valid = false;
		} else if (resized) {
			release_idle_ray(patch);
			RD::AccelerationStructureGeometry geom;
			geom.flags = patch.glass ? 0 : RD::ACCELERATION_STRUCTURE_GEOMETRY_OPAQUE_BIT;
			geom.vertex_format = RD::DATA_FORMAT_R32G32B32_SFLOAT;
			geom.vertex_stride = sizeof(F4);
			geom.vertex_count = 3 * patch.requested;
			geom.vertex_buffer = rd->vertex_buffer_create(geom.vertex_count * sizeof(F4), {},
					RD::BUFFER_CREATION_AS_STORAGE_BIT | RD::BUFFER_CREATION_DEVICE_ADDRESS_BIT | RD::BUFFER_CREATION_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT);
			ERR_FAIL_COND_V(geom.vertex_buffer.is_null(), RID());
			RID next = rd->blas_create(Span<RD::AccelerationStructureGeometry>(&geom, 1), RD::ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT | RD::ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT);
			if (next.is_null()) {
				rd->free_rid(geom.vertex_buffer);
				return RID();
			}
			if (instances[id].blas.is_valid()) {
				rd->free_rid(instances[id].blas);
			}
			if (patch.bindings.is_valid()) {
				rd->free_rid(patch.bindings);
				patch.bindings = RID();
			}
			if (patch.vertices.is_valid()) {
				rd->free_rid(patch.vertices);
			}
			patch.vertices = geom.vertex_buffer;
			instances.write[id].blas = next;
			patch.active_faces = patch.requested;
			patch.blas_glass = patch.glass;
			history_valid = false;
		}
		if (patch.bindings.is_null()) {
			patch.bindings = make_bindings(subdivide.shader, { patch.control, patch.height, live_faces, patch.vertices, tess_counts, live_cache });
			ERR_FAIL_COND_V(patch.bindings.is_null(), RID());
		}
		if (resized || patch.offset != offset) {
			history_valid = false;
			patch.offset = offset;
			instances.write[id].id = fixed_faces + offset;
			set_instance_transform(id, transforms[id]);
		}
		Push job = {};
		job.clusters = offset;
		job.base_pages = patch.count;
		job.mode = patch.slot;
		job.eye.x = patch.scale;
		job.surfaces = patch.requested;
		job.frame = rebuild ? 1 : 0;
		job.sun = patch.stitched;
		job.pool_size = patch.has_edges;
		auto list = rd->compute_list_begin();
		rd->compute_list_bind_compute_pipeline(list, subdivide.pipeline);
		rd->compute_list_bind_uniform_set(list, patch.bindings, 0);
		rd->compute_list_set_push_constant(list, &job, sizeof(Push));
		rd->compute_list_dispatch_indirect(list, tess_queue, patch.slot * 12);
		rd->compute_list_end();
		if (rebuild) {
			ERR_FAIL_COND_V(rd->blas_build(instances[id].blas) != OK, RID());
			patch_builds++;
			moved = true;
			patch.changed = false;
			shadow_valid = false;
		}
	}
	if (moved) {
		ERR_FAIL_COND_V(rd->tlas_build(world, instances) != OK, RID());
		moved = false;
	}
	rd->buffer_update(commands, 0, sizeof(args), args);
	Push view;
	view.eye = F4(p_camera.origin, height * 0.5f / Math::tan(Math::deg_to_rad(p_fov * 0.5f)));
	view.right = F4(p_camera.basis.get_column(0), width);
	view.up = F4(p_camera.basis.get_column(1), height);
	view.forward = F4(-p_camera.basis.get_column(2), MAX(p_error, 0.001f));
	view.light = F4(p_light, 0);
	view.tint = F4(Vector3(p_power.r, p_power.g, p_power.b), MAX(1u, card_texels));
	view.clusters = pages.size() + clone_pages.size() + patches.size();
	view.pool_size = capacity;
	view.base_pages = pages.size();
	view.sun = (feature_mask & 8) ? sun_index : 0;
	view.probe_width = (width + 7) / 8;
	view.surfaces = fixed_faces + live_count;
	view.frame = frame++;
	view.light.w = ray_slots.is_empty() ? (feature_mask & ~2048u) : feature_mask;
	// High bits are transient shader controls. Edits must not inherit
	// cached lighting from a previous material or light configuration.
	if (relight || edited_material) {
		view.light.w += 262144;
		world_valid = false;
	}
	if (relight) {
		view.light.w += 524288;
	}
	if (dynamic_refresh) {
		view.light.w += 1048576;
		dynamic_refresh--;
	}
	relight = edited_material = false;
	if (!same_visibility) {
		// Without occlusion, a second selection and draw would only repeat work.
		constexpr uint32_t native_overlay = 16384 | 4096 | 512;
		// Count the draw aliases of rigid instances as well as resident pages.
		const uint64_t draw_faces = uint64_t(resident) + (live_draw_base() - capacity);
		const bool single_pass = !(feature_mask & 1) || ((feature_mask & native_overlay) == native_overlay && p_mode == 1 &&
				patches.is_empty() && bones.is_empty() && draw_faces * 2 <= uint64_t(width) * height);
		// Only the sparse native overlay can leave empty tiles untouched.
		// Seed every tile on entry so previously used depths cannot survive.
		const bool sparse = single_pass && (feature_mask & native_overlay) == native_overlay &&
				p_mode == 1 && ((width | height) & 7) == 0;
		if (sparse) {
			view.light.w += 65536;
			if (!coverage_valid) {
				rd->buffer_clear(tile_coverage, 0, (width * height / 64) * sizeof(uint32_t));
				view.light.w += 131072;
			}
		}
		coverage_valid = sparse;
		if (!single_pass) {
			rd->buffer_clear(candidates_buffer, 0, sizeof(uint32_t));
		}
		single_pass_frames += single_pass;
		visibility_draws += single_pass ? 1 : 2;
		view.mode = single_pass ? 12 : 10;
		view.surfaces = split_limit;
		compute(select, view, view.clusters * 64);
		draw(view, true);
		if (!single_pass) {
			for (int level = 0; level < 5; level++) {
				uint32_t side = 4u << level;
				view.mode = level;
				compute(reduce, view, ((width + side - 1) / side) * ((height + side - 1) / side));
			}
			view.mode = 11;
			compute(select, view, view.clusters * 64);
			draw(view, false);
		}
	}
	view.surfaces = fixed_faces + live_count;
	if (needs_detail && frame && (plan_dirty || plan_camera != p_camera || plan_fov != p_fov)) {
		Push plan = {};
		plan.surfaces = patches.size();
		plan.base_pages = free_refinement;
		compute(allocation, plan, 64);
		plan_dirty = rd->buffer_get_data_async(tess_counts, callable_mp(this, &ClusterRendererRD::detail_feedback).bind(int64_t(generation), int64_t(frame), plan_epoch)) != OK;
		plan_camera = p_camera;
		plan_fov = p_fov;
		plan_reads++;
	}
	view.clusters = fixed_faces;
	// Lighting no longer needs the page count. Refresh textured patches
	// when feedback replaces fallback samples with resident texels.
	view.base_pages = (prior_uploads != tile_uploads || prior_bakes != baked_maps) ? 1 : 0;
	// Each successful copy advances the rolling demand window. Once it
	// contains only this view, the retained mask cannot age it further.
	if (!same_visibility) {
		identical_requests = 0;
	}
	if (!wanted.is_empty() && identical_requests < DEMAND_FRAMES) {
		if (rd->buffer_get_data_async(requests, callable_mp(this, &ClusterRendererRD::feedback).bind(int64_t(generation))) == OK) {
			identical_requests++;
		}
	}
	if (!same_visibility) {
		if (resident && (feature_mask & 2)) {
			for (int phase = 0; phase < (packed_visibility ? 1 : 2); phase++) {
				view.mode = phase;
				compute(tiny, view, resident, true);
			}
		}
		const uint32_t blocks = width * height / 64;
		// The first sparse frame must still initialize all depth and probe slots.
		queued_resolve = coverage_valid && !(uint32_t(view.light.w) & 131072) && blocks <= 4 * 65535;
		if (queued_resolve) {
			const uint32_t args[3] = { 0, blocks > 65535 ? 4u : 1u, 1 };
			rd->buffer_update(resolve_queue, 0, sizeof(args), args);
			rd->buffer_clear(tile_coverage, blocks * sizeof(uint32_t), sizeof(uint32_t));
			Push plan = {};
			plan.surfaces = blocks;
			compute(resolve_plan, plan, blocks);
		}
		view.mode = queued_resolve ? 3 : 2;
		compute(tiny, view, width * height);
	}
	stamp("Cluster/visibility");
	if (view.sun) {
		bool reuse = shadow_valid && previous_suns == view.sun && animated_copies <= 32;
		previous_suns = view.sun;
		reuse = reuse && memcmp(last_maps, map_ids, sizeof(map_ids)) == 0;
		memcpy(last_maps, map_ids, sizeof(map_ids));
		for (int i = 0; i < 32; i++) {
			uint32_t index = map_ids[i];
			if (!index) {
				break;
			}
			const F4 &sun = lights[index].direction;
			Vector3 direction(sun.x, sun.y, sun.z);
			reuse = reuse && direction == shadow_direction[i];
			shadow_direction[i] = direction;
			F4 key = lights[index].position;
			key.w = lights[index].power.w;
			reuse = reuse && memcmp(&key, &shadow_positions[i], sizeof(F4)) == 0;
			shadow_positions[i] = key;
		}
		// Normalized skin weights keep all vertices inside the union's AABB.
		// Invalidate that envelope in the previous and current poses.
		int limit = animated_copies && animated_copies <= 32 ? materials.size() : starts.size();
		for (int i = 0; i < limit && !bones.is_empty(); i++) {
			int source = i < starts.size() ? i : int(table[clone_pages[i - starts.size()]].material);
			if (!bone_count[source]) {
				continue;
			}
			int actor = bone_count[i] ? i : source;
			AABB box;
			if (rigs.has(actor)) {
				box = transforms[i].xform(caster_bounds[source].grow(rigs[actor].margin));
			} else if (tracks.has(actor)) {
				const F4 &sphere = copy_bounds[actor - starts.size()].sphere;
				Vector3 extent(sphere.w, sphere.w, sphere.w);
				box = transforms[i].xform(AABB(Vector3(sphere.x, sphere.y, sphere.z) - extent, extent * 2));
			} else for (int j = 0; j < bone_count[actor]; j++) {
				const Bone &bone = bones[bone_base[actor] + j];
				Transform3D pose;
				for (int k = 0; k < 3; k++) {
					const F4 &axis = bone.columns[k];
					pose.basis.set_column(k, Vector3(axis.x, axis.y, axis.z));
				}
				const F4 &offset = bone.columns[3];
				pose.origin = Vector3(offset.x, offset.y, offset.z);
				AABB part = (transforms[i] * pose).xform(caster_bounds[source].grow(morph_radius[actor]));
				box = j ? box.merge(part) : part;
			}
			F4 next(box.get_center(), box.size.length() * 0.5f);
			if (reuse && dirty_count <= 62) {
				shadow_updates[++dirty_count] = posed_bounds[i];
				shadow_updates[++dirty_count] = next;
			} else {
				reuse = false;
			}
			posed_bounds.write[i] = next;
		}
		shadow_updates[0] = F4(shadow_eye, reuse ? float(dirty_count) : -1.0f);
		rd->buffer_update(shadow_changes, 0, (1 + dirty_count) * sizeof(F4), shadow_updates);
		shadow_eye = p_camera.origin;
		rd->buffer_clear(shadow_table, (view.frame & 1) * 2097152 * 4, 2097152 * 4);
		rd->buffer_clear(shadow_table, 2 * 2097152 * 4, 32 * 4);
		view.mode = 5;
		compute(lighting, view, width * height, feature_mask & 512);
		Push plan = view;
		plan.surfaces = shadow_capacity;
		compute(shadow_plan, plan, 1);
		view.mode = 11;
		compute(lighting, view, shadow_capacity * 32);
		view.mode = 8;
		compute(lighting, view, shadow_capacity);
		view.mode = 6;
		compute(lighting, view, shadow_capacity * 256);
	}
	stamp("Cluster/shadows");
	shadow_valid = view.sun != 0;
	dirty_count = 0;
	view.mode = 0;
	if (view.surfaces) {
		// Synchronize both banks once, then mirror only changed charts.
		// Live charts use separate interleaved banks.
		// Direct light and visibility are still evaluated at the current pose.
		// A flickering light or a streamed ray LOD must not force every texel
		// of the indirect cache to be reintegrated on every frame.
		constexpr uint32_t fast_temporal = 16384 | 512 | 4;
		const bool rolling = primary_count && (feature_mask & fast_temporal) == fast_temporal && !(feature_mask & 128) &&
				bones.is_empty() && patches.is_empty() && !dynamic_graph && !live_count;
		const bool sparse = (rolling || stable_cards >= 24) && !live_count && view.frame;
		const uint32_t cohort = rolling && stable_cards < 24 ? 16u : 128u;
		uint32_t work = view.surfaces;
		if (sparse) {
			if (rolling ? !rolling_cards : stable_cards == 24) {
				view.mode = 15;
				compute(lighting, view, card_texels);
				view.mode = 0;
			}
			view.base_pages |= cohort << 1;
			// Most streamed charts contain only four samples. Pack several
			// into a warp while keeping the long-chart loop intact.
			const uint32_t lanes = rolling ? 4u : 64u;
			if (rolling) {
				view.base_pages |= 0x80000000u;
			}
			work = ((view.surfaces + cohort - 1) / cohort) * lanes;
			if (cohort == 16 && card_work[view.frame & 15]) {
				view.base_pages |= 0x40000000u;
				work = card_work[view.frame & 15];
			}
		}
		// During convergence, parallelize long chart loops on rigid layers.
		// Bound the dispatch to the single-row limit used by this shader.
		const bool parallel = !sparse && (feature_mask & 4096) && !live_count && view.surfaces <= 262140;
		if (parallel) {
			view.base_pages |= 0x80000000u;
			work *= 16;
		}
		compute(lighting, view, work);
		if (feature_mask & 128) {
			uint32_t selected = sparse || !view.frame ? work : ((view.surfaces + 3) / 4) * (parallel ? 16 : 1);
			view.mode = 12;
			compute(lighting, view, selected);
			view.mode = 13;
			compute(lighting, view, selected);
		} else if (sparse) {
			view.mode = 16;
			compute(lighting, view, work);
		}
		rolling_cards = rolling && sparse;
	} else {
		rolling_cards = false;
	}
	stamp("Cluster/cards");
	if (p_mode != 2 && (feature_mask & 48) == 48) {
		view.mode = world_valid ? 9 : 10;
		compute(lighting, view, 3 * 2048);
		world_valid = true;
	} else {
		world_valid = false;
	}
	stamp("Cluster/world");
	if (p_mode != 2) {
		if (feature_mask & 16) {
			view.mode = 7;
			compute(lighting, view, view.probe_width * ((height + 7) / 8), compact_probes);
		}
		stamp("Cluster/probes");
		view.mode = 4;
		compute(lighting, view, width * height, feature_mask & 512);
		stamp("Cluster/diffuse");
		if (feature_mask & 4) {
			Push old = history_valid ? previous : view;
			old.mode = history_valid ? 1 : 0;
			old.frame = view.frame;
			old.light.w = view.light.w;
			// Reproject occupied blocks using the previous camera but
			// the current visibility queue, including on feature changes.
			const bool rigid_reprojection = rigid && same_pages;
			old.base_pages = rigid_reprojection ? 2 : ((feature_mask & 512) ? 1 : 0);
			compute(temporal, old, width * height, old.base_pages != 0);
			// Native shading already visits every occupied block and resolves
			// each object. Publish the new history there after reprojection.
			old = view;
			if ((feature_mask & 16896) != 16896) {
				old.mode = 2;
				compute(temporal, old, width * height);
			}
			old.mode = 3;
			old.clusters = resident;
			old.base_pages = extra_triangles - control_capacity + live_count;
			if (!rigid_reprojection && resident + old.base_pages > 0) {
				compute(temporal, old, resident + old.base_pages);
			}
			previous = view;
			previous.surfaces = resident;
		}
	}
	history_valid = p_mode != 2 && (feature_mask & 4);
	if (!history_valid) {
		Push reset = view;
		reset.mode = 4;
		compute(temporal, reset, width * height);
	}
	stamp("Cluster/filter");
	view.mode = CLAMP(p_mode, 1, 3);
	compute(lighting, view, width * height, feature_mask & 512);
	stamp("Cluster/shade");
	if (!ray_slots.is_empty() && frame % 8 == 0) {
		Push plan = view;
		plan.mode = pressure || !(feature_mask & 2048) ? 0 : 1;
		plan.clusters = ray_slots.size();
		plan.surfaces = ray_cuts.size();
		plan.pool_size = 0; // First round reads raw hit counters.
		if (plan.clusters > 64) {
			compute(rank_rays, plan, plan.clusters);
			rd->buffer_get_data_async(ray_schedule, callable_mp(this, &ClusterRendererRD::ray_feedback).bind(int64_t(generation), int64_t(frame)), 0, plan.clusters * 4);
		} else {
			const uint32_t bank_words = ((plan.surfaces + 255) / 256) * plan.clusters * 4;
			plan.sun = ray_capacity;
			const uint32_t first_bank = 2 * plan.clusters + plan.surfaces;
			uint32_t next_bank = first_bank;
			while (true) {
				const uint32_t groups = (plan.surfaces + 255) / 256;
				plan.base_pages = groups > 1 && plan.mode ? next_bank : 0;
				compute(rank_rays, plan, groups * 64);
				if (!plan.base_pages) {
					break;
				}
				plan.surfaces = groups * plan.clusters * 2;
				plan.pool_size = next_bank;
				next_bank = next_bank == first_bank ? first_bank + bank_words : first_bank;
			}
			rd->buffer_get_data_async(ray_schedule, callable_mp(this, &ClusterRendererRD::ray_feedback).bind(int64_t(generation), int64_t(frame)), 0, requested_cuts.size() * 4);
		}
	}
	if (!tiles.is_empty()) {
		rd->buffer_get_data_async(tile_requests, callable_mp(this, &ClusterRendererRD::texture_feedback).bind(int64_t(tile_epoch)), 0, tiles.size() * 4);
	}
	return output;
}

PackedInt32Array ClusterRendererRD::counters() {
	ERR_FAIL_COND_V(!ready, PackedInt32Array());
	PackedByteArray bytes = RD::get_singleton()->buffer_get_data(commands);
	PackedInt32Array stats;
	ERR_FAIL_COND_V(bytes.size() != 224, stats);
	stats.resize(150);
	stats.write[149] = ray_migrations;
	stats.write[145] = ray_allocated;
	stats.write[146] = ray_resizes;
	stats.write[147] = ray_batch_peak;
	stats.write[148] = retired_vertices.size();
	stats.write[144] = -1;
	if (queued_resolve) {
		PackedByteArray count = RD::get_singleton()->buffer_get_data(tile_coverage, width * height / 64 * sizeof(uint32_t), sizeof(uint32_t));
		if (count.size() == sizeof(uint32_t)) {
			memcpy(&stats.write[144], count.ptr(), sizeof(uint32_t));
		}
	}
	stats.write[142] = upload_batches;
	stats.write[143] = skipped_stream_scans;
	stats.write[138] = ray_faces;
	stats.write[137] = ray_resident;
	stats.write[136] = ray_capacity;
	stats.write[135] = packed_visibility;
	stats.write[134] = -1;
	stats.write[132] = single_pass_frames;
	stats.write[133] = visibility_draws;
	stats.write[130] = frame;
	stats.write[131] = -1;
	if ((feature_mask & 16896) == 16896) {
		PackedByteArray queue = RD::get_singleton()->buffer_get_data(lighting_queue);
		if (queue.size() >= 4) {
			const uint32_t blocks = (width * height + 63) / 64;
			if (blocks > 65535) {
				PackedByteArray count = RD::get_singleton()->buffer_get_data(lit_blocks, (2 * blocks + 1) * sizeof(uint32_t), sizeof(uint32_t));
				if (count.size() == 4) {
					memcpy(&stats.write[131], count.ptr(), 4);
				}
			} else {
				memcpy(&stats.write[131], queue.ptr(), 4);
			}
			if (queue.size() >= 16 && (feature_mask & 16) && ((width | height) & 7) == 0) {
				memcpy(&stats.write[134], queue.ptr() + 12, 4);
			}
		}
	}
	stats.write[129] = projected_frames;
	stats.write[128] = reused_visibility;
	stats.write[122] = ray_plans;
	stats.write[123] = ray_builds;
	stats.write[124] = ray_drops;
	stats.write[125] = ray_slots.size();
	stats.write[126] = ray_largest;
	stats.write[127] = reused_frames;
	stats.write[120] = MAX(1u, fixed_faces) * 3 * sizeof(uint32_t);
	stats.write[121] = width * height * 8;
	stats.write[116] = heap_budget_mb;
	stats.write[117] = headroom_mb;
	stats.write[118] = pressure;
	stats.write[119] = transitions;
	stats.write[114] = idle_ray_faces;
	stats.write[115] = reused_ray_buffers;
	stats.write[111] = plan_frames;
	stats.write[112] = plan_builds;
	stats.write[113] = plan_reads;
	stats.write[107] = stats.write[108] = stats.write[109] = stats.write[110] = 0;
	stats.write[103] = lod_updates;
	stats.write[104] = lod_discards;
	stats.write[105] = admitted;
	stats.write[106] = live_limit;
	stats.write[99] = baked_maps;
	stats.write[100] = discarded_maps;
	stats.write[101] = async_batches;
	stats.write[102] = bakes.size();
	stats.write[95] = live_capacity * (4 + 3 * sizeof(F4));
	stats.write[96] = live_maps.size();
	stats.write[97] = tiles.size() - static_tiles;
	stats.write[98] = tile_slots;
	stats.write[94] = live_capacity * 8 * sizeof(F4);
	stats.write[92] = leaves.size();
	stats.write[93] = pages.size();
	stats.write[88] = live_count;
	stats.write[89] = live_capacity;
	stats.write[90] = live_capacity * sizeof(Triangle);
	stats.write[91] = live_resizes;
	stats.write[85] = stats.write[86] = 0;
	stats.write[87] = patch_builds;
	stats.write[83] = stats.write[84] = 0;
	stats.write[80] = cache_hits;
	stats.write[81] = cached_faces;
	stats.write[82] = control_capacity;
	stats.write[76] = locals.size();
	stats.write[77] = volume_count;
	stats.write[78] = stats.write[79] = 0;
	if (!patches.is_empty()) {
		HashSet<RID> fields;
		PackedByteArray values = RD::get_singleton()->buffer_get_data(tess_counts);
		for (const KeyValue<int, Patch> &item : patches) {
			stats.write[83] += item.value.bytes;
			if (instances[item.key].blas.is_valid()) {
				stats.write[85]++;
				stats.write[86] += item.value.active_faces;
				stats.write[90] += item.value.active_faces * 3 * sizeof(F4);
			}
			if (item.value.height.is_valid() && !fields.has(item.value.height)) {
				fields.insert(item.value.height);
				stats.write[83] += item.value.height_bytes;
			}
			if (item.value.count && instances[item.key].mask && values.size() == patches.size() * 32) {
				stats.write[78] += item.value.count;
				stats.write[107] += item.value.glass;
				stats.write[108] += item.value.volume;
				stats.write[109] += item.value.stitched;
				stats.write[110] += item.value.glass && item.value.scale != 0;
				if (!ray_only[item.key]) {
					stats.write[84] += reinterpret_cast<const uint32_t *>(values.ptr())[8 * item.value.slot];
				}
				stats.write[79] += reinterpret_cast<const uint32_t *>(values.ptr())[8 * item.value.slot];
			}
		}
	}
	stats.write[73] = tracks.size();
	stats.write[74] = channels.size();
	stats.write[75] = glass_count + stats[107];
	stats.write[77] += stats[108];
	stats.write[70] = 0;
	if (!bones.is_empty()) {
		PackedByteArray jobs = RD::get_singleton()->buffer_get_data(animation_queue, 0, 4);
		if (jobs.size() == 4) {
			memcpy(stats.ptrw() + 70, jobs.ptr(), 4);
		}
	}
	stats.write[71] = coverage_info.size() + stats[107];
	stats.write[72] = displaced + stats[110];
	stats.write[67] = independent_count;
	stats.write[68] = shadow_capacity;
	stats.write[139] = stats.write[140] = stats.write[141] = 0;
	if (shadow_valid) {
		PackedByteArray dispatch = RD::get_singleton()->buffer_get_data(shadow_dispatch);
		if (dispatch.size() == 36) {
			uint32_t dims[9];
			memcpy(dims, dispatch.ptr(), sizeof(dims));
			for (int i = 0; i < 3; i++) {
				stats.write[139 + i] = dims[i * 3] * dims[i * 3 + 1];
			}
		}
	}
	stats.write[69] = ray_shaders.size();
	memcpy(stats.ptrw() + 51, bytes.ptr() + 160, 64);
	memcpy(stats.ptrw() + 41, bytes.ptr() + 128, 32);
	stats.write[49] = clone_pages.size();
	stats.write[50] = starts.size() + independent_count;
	stats.write[36] = map_uploads[0];
	stats.write[37] = map_uploads[1];
	stats.write[38] = draws;
	memcpy(stats.ptrw() + 39, bytes.ptr() + 120, 8);
	stats.write[32] = mip_uploads;
	stats.write[33] = highest_mip;
	memcpy(stats.ptrw() + 34, bytes.ptr() + 112, 8);
	stats.write[28] = tile_uploads;
	stats.write[29] = tile_evictions;
	stats.write[30] = bones.size();
	stats.write[31] = program.size();
	memcpy(stats.ptrw(), bytes.ptr(), 112);
	return stats;
}

void ClusterRendererRD::release() {
	join_visibility();
	startup_phase = 0;
	allocation_step = 0;
	finish_archive();
	startup_blas.clear();
	lighting_build.discard();
	card_build.discard();
	probe_build.discard();
	split_lighting = false;
	for (PipelineBuild &job : static_builds) {
		job.discard();
	}
	finish_reads();
	for (const RaySlot &slot : ray_slots) {
		if (slot.blas.is_valid()) {
			RD::get_singleton()->free_rid(slot.blas);
		}
	}
	ray_slots.clear();
	for (const RayBuffers &buffers : retired_vertices) {
		RD::get_singleton()->free_rid(buffers.vertices);
		RD::get_singleton()->free_rid(buffers.indices);
	}
	retired_vertices.clear();
	cut_sizes.clear();
	eligible_cuts.clear();
	trim_age = ray_migrations = dynamic_refresh = 0;
	rolling_cards = relight = edited_material = false;
	ray_resizes = ray_allocated = ray_batch_peak = 0;
	ray_cuts.clear();
	fallback_blas.clear();
	requested_cuts.clear();
	if (ray_capacity && OS::get_singleton()->get_environment("GODOT_CLUSTER_STARTUP_TIMING") == "1") {
		print_line(vformat("Cluster ray pool peak_meshes=%d peak_faces=%d capacity=%d builds=%d drops=%d", ray_peak, ray_peak_faces, ray_capacity, ray_builds, ray_drops));
	}
	ray_resident = ray_faces = ray_peak = ray_peak_faces = 0;
	ray_builds = ray_drops = ray_plans = ray_capacity = ray_largest = ray_stamp = 0;
	finish_texture_jobs(true);
	baked_maps = discarded_maps = async_batches = 0;
	patch_builds = 0;
	invalidate_plan();
	plan_frames = plan_builds = plan_reads = reused_ray_buffers = 0;
	pressure = budget_checked = budget_supported = false;
	heap_budget_mb = headroom_mb = transitions = 0;
	idle_tiles = quiet_frames = admitted = last_detail_frame = lod_updates = lod_discards = 0;
	for (KeyValue<int, Patch> &item : patches) {
		if (item.key < instances.size() && instances[item.key].blas.is_valid()) {
			RD::get_singleton()->free_rid(instances[item.key].blas);
		}
		item.value.active_faces = 0;
		release_idle_ray(item.value);
		drop_maps(item.key);
		free_patch(item.value);
	}
	RD *rd = RD::get_singleton();
	if (scene_fb.is_valid() && rd->framebuffer_is_valid(scene_fb)) {
		rd->free_rid(scene_fb);
	}
	scene_fb = RID();
	if (primary_fb.is_valid() && rd->framebuffer_is_valid(primary_fb)) {
		rd->free_rid(primary_fb);
	}
	primary_fb = RID();
	if (overlay.bindings.is_valid() && rd->uniform_set_is_valid(overlay.bindings)) {
		rd->free_rid(overlay.bindings);
	}
	overlay = Pass{};
	depth_sampler = RID();
	composite = Pass{};
	map_uploads[0] = map_uploads[1] = draws = 0;
	for (int i = resources.size() - 1; i >= 0; i--) {
		rd->free_rid(resources[i]);
	}
	resources.clear();
	bind_pages = bind_rays = RID();
	owners.fill(-1);
	age.fill(0);
	primary_age.fill(0);
	tile_demand_dirty = true;
	for (int i = 0; i < tiles.size(); i++) {
		tiles.write[i].slot = 0;
	}
	tick = tile_uploads = tile_evictions = mip_uploads = highest_mip = 0;
	history_valid = false;
	generation++;
	tile_epoch++;
	uploads = evictions = 0;
	eye_valid = forecast_pending = false;
	predicted_reads = prediction_hits = preserved_pages = repacks = 0;
	instances.clear();
	caster_bounds.clear();
	world_valid = false;
	shadow_valid = false;
	dirty_count = 0;
	moved = false;
	ready = false;
	frame = projected_frames = reused_visibility = steady_frames = stable_cards = reuse_age = reused_frames = render_calls = 0;
	coverage_valid = false;
	queued_resolve = false;
	single_pass_frames = visibility_draws = 0;
	static_dirty = true;
}

// Local cache for a matching engine build. Only the index and the coarse
// ray cut need to be read before the first frame. Fine pages remain on disk.
bool ClusterRendererRD::save_archive(const String &p_path) {
	if (!disk || loaded || virtual_faces || !clone_pages.is_empty() || !resources.is_empty() || pages.is_empty() || pages.size() != archive.size() || pages.size() > 0xffffff || FileAccess::exists(p_path)) {
		return false;
	}
	backing->flush();
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::WRITE);
	if (file.is_null()) {
		return false;
	}
	file->store_32(0x33475243);
	file->store_32(sizeof(Transform3D));
	file->store_32(materials.size());
	file->store_32(pages.size());
	file->store_buffer(original.to_byte_array());
	file->store_buffer(vertex_counts.to_byte_array());
	file->store_buffer(pages.to_byte_array());
	for (int i = 0; i < materials.size(); i++) {
		file->store_32(bone_count[i] | (full_detail[i] ? 0x80000000u : 0u));
		if (bone_count[i]) {
			int start = materials[i].maps[1][3] - 1;
			for (int j = 0; j < vertex_counts[i]; j++) {
				Influence inf = influences[start + j];
				for (uint32_t &idx : inf.index) {
					idx -= bone_base[i];
				}
				if (!file->store_buffer(reinterpret_cast<const uint8_t *>(&inf), sizeof(inf))) {
					return false;
				}
			}
		}
	}
	for (const DiskPage &page : archive) {
		file->store_32(page.length);
	}
	backing->seek(0);
	for (uint64_t pos = 0; pos < archive_bytes;) {
		uint64_t n = MIN(uint64_t(1048576), archive_bytes - pos);
		PackedByteArray block = backing->get_buffer(n);
		if (block.size() != n || !file->store_buffer(block)) {
			return false;
		}
		pos += n;
	}
	file->flush();
	return file->get_error() == OK;
}

bool ClusterRendererRD::load_archive(const String &p_path) {
	if (!starts.is_empty() || !resources.is_empty()) {
		return false;
	}
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null() || file->get_32() != 0x33475243 || file->get_32() != sizeof(Transform3D)) {
		return false;
	}
	int n = file->get_32(), count = file->get_32();
	if (n < 1 || n > count || count > 0xffffff) {
		return false;
	}
	Vector<Transform3D> bases;
	Vector<int> sizes;
	Vector<Cluster> index;
	Vector<DiskPage> entries;
	Vector<Triangle> rays;
	Vector<uint32_t> offsets;
	bases.resize(n);
	sizes.resize(n);
	index.resize(count);
	entries.resize(count);
	auto read = [&](auto &v) {
		uint64_t bytes = v.size() * sizeof(v[0]);
		return file->get_buffer(reinterpret_cast<uint8_t *>(v.ptrw()), bytes) == bytes;
	};
	if (!read(bases) || !read(sizes) || !read(index)) {
		return false;
	}
	Vector<int> counts;
	Vector<uint8_t> detail;
	Vector<PackedInt32Array> indices;
	Vector<PackedFloat32Array> weights;
	int total_vertices = 0;
	for (int i = 0; i < n; i++) {
		uint32_t num = file->get_32();
		detail.push_back(num >> 31);
		num &= 0x7fffffffu;
		if (num > 4096 || sizes[i] <= 0 || (num && sizes[i] > 2000000 - total_vertices) || !bases[i].is_finite() || Math::is_zero_approx(bases[i].basis.determinant())) {
			return false;
		}
		counts.push_back(num);
		PackedInt32Array ids;
		PackedFloat32Array values;
		if (num) {
			total_vertices += sizes[i];
			ids.resize(8 * sizes[i]);
			values.resize(8 * sizes[i]);
			for (int j = 0; j < sizes[i]; j++) {
				Influence inf;
				if (file->get_buffer(reinterpret_cast<uint8_t *>(&inf), sizeof(inf)) != sizeof(inf)) {
					return false;
				}
				float sum = 0;
				for (int k = 0; k < 8; k++) {
					if (inf.index[k] >= num || !Math::is_finite(inf.weight[k]) || inf.weight[k] < 0) {
						return false;
					}
					ids.write[8 * j + k] = inf.index[k];
					values.write[8 * j + k] = inf.weight[k];
					sum += inf.weight[k];
				}
				if (!Math::is_equal_approx(sum, 1.0f)) {
					return false;
				}
			}
		}
		indices.push_back(ids);
		weights.push_back(values);
	}
	uint64_t cursor = file->get_position() + count * 4;
	uint32_t faces = 0;
	int material = -1;
	for (int i = 0; i < count; i++) {
		const Cluster &p = index[i];
		if (p.parent == -1) {
			material++;
		} else if (p.parent < 0 || p.parent >= i || (index[p.parent].left != i && index[p.parent].right != i)) {
			return false;
		}
		if (material < 0 || material >= n || p.material != material || sizes[material] <= 0 || !p.count || p.count > 1000000 ||
				(p.left && (p.left <= uint32_t(i) || p.right <= uint32_t(i) || p.left >= uint32_t(count) || p.right >= uint32_t(count) || p.left == p.right || index[p.left].parent != i || index[p.right].parent != i))) {
			return false;
		}
		if (!p.left) {
			faces += p.count;
		}
		DiskPage &entry = entries.write[i];
		entry.offset = cursor;
		entry.length = file->get_32();
		if (!entry.length || entry.length > 130000000) {
			return false;
		}
		cursor += entry.length;
	}
	if (material + 1 != n || cursor != file->get_length()) {
		return false;
	}
	uint32_t roots = 0;
	for (int i = 0; i < count; i++) {
		const Cluster &p = index[i];
		int depth = 0;
		for (int j = p.parent; j >= 0 && depth <= 2; j = index[j].parent) {
			depth++;
		}
		bool ray = detail[p.material] ? !p.left : (depth == 2 || (!p.left && depth < 2));
		if (!depth) {
			offsets.push_back(rays.size());
			roots += p.count;
		} else if (!ray) {
			continue;
		}
		if (roots > 4000000 || rays.size() + p.count > 4000000) {
			return false;
		}
		DiskPage &entry = entries.write[i];
		file->seek(entry.offset);
		PackedByteArray packed = file->get_buffer(entry.length);
		Vector<Triangle> data;
		data.resize(p.count);
		int bytes = p.count * sizeof(Triangle);
		if (packed.size() != entry.length || Compression::decompress(reinterpret_cast<uint8_t *>(data.ptrw()), bytes, packed.ptr(), packed.size()) != bytes) {
			return false;
		}
		for (const Triangle &t : data) {
			if (!valid_triangle(t, p.material, sizes[p.material])) {
				return false;
			}
		}
		if (!depth) {
			entry.raw = data.to_byte_array();
		}
		if (ray) {
			rays.append_array(data);
		}
	}
	backing = file;
	archive_bytes = cursor - entries[0].offset;
	archive = entries;
	original = bases;
	vertex_counts = sizes;
	pages = index;
	leaves = rays;
	starts = offsets;
	full_detail = detail;
	input_faces = faces;
	disk = loaded = true;
	for (int i = 0; i < n; i++) {
		ray_only.push_back(0);
		transforms.push_back(Transform3D());
		materials.push_back(MaterialData{});
		texture_ids.push_back(ObjectID());
		images.push_back(Ref<Image>());
		bone_base.push_back(0);
		bone_count.push_back(0);
		set_instance_transform(i, Transform3D());
		set_surface(i, 0, 0.5f, 0, 1);
		set_material(i, Color(1, 1, 1), Color(), 0.8f);
		if (counts[i] && !set_skin(i, indices[i], weights[i], counts[i])) {
			return false;
		}
	}
	return true;
}

bool ClusterRendererRD::set_skin(int p_id, const PackedInt32Array &p_indices, const PackedFloat32Array &p_weights, int p_bones) {
	ERR_FAIL_INDEX_V(p_id, starts.size(), false);
	int count = vertex_counts[p_id];
	if (!resources.is_empty() || !clone_pages.is_empty() || bone_count[p_id] || patches.has(p_id) || p_bones < 1 || p_bones > 4096 || count > 2000000 - influences.size() ||
			(p_indices.size() != 4 * count && p_indices.size() != 8 * count) || p_weights.size() != p_indices.size()) {
		return false;
	}
	Vector<Influence> data;
	data.resize(count);
	for (int i = 0; i < count; i++) {
		Influence &inf = data.write[i];
		float sum = 0;
		int stride = p_indices.size() / count;
		for (int j = 0; j < 8; j++) {
			if (j >= stride) {
				inf.index[j] = bones.size();
				inf.weight[j] = 0;
				continue;
			}
			int k = i * stride + j;
			if (p_indices[k] < 0 || p_indices[k] >= p_bones || !Math::is_finite(p_weights[k]) || p_weights[k] < 0) {
				return false;
			}
			inf.index[j] = bones.size() + p_indices[k];
			sum += inf.weight[j] = p_weights[k];
		}
		if (sum < 0.00001f || !Math::is_finite(sum)) {
			return false;
		}
		for (float &w : inf.weight) {
			w /= sum;
		}
	}
	materials.write[p_id].maps[1][3] = influences.size() + 1;
	influences.append_array(data);
	bone_base.write[p_id] = bones.size();
	bone_count.write[p_id] = p_bones;
	Bone identity;
	for (int j = 0; j < 3; j++) {
		identity.columns[j] = F4(Basis().get_column(j), 0);
	}
	identity.columns[3] = F4(Vector3(), 1);
	for (int i = 0; i < p_bones; i++) {
		bones.push_back(identity);
	}
	return true;
}

// Each channel owns a contiguous sequence of matrices. An empty clip
// records the prototype palette into a per-joint delay line instead.
bool ClusterRendererRD::set_pose_track(int p_id, const Array &p_frames, float p_rate, float p_phase) {
	if (!resources.is_empty() || p_id < starts.size() || p_id >= materials.size() || !bone_count[p_id] ||
			tracks.has(p_id) || !Math::is_finite(p_rate) || !Math::is_finite(p_phase) || Math::abs(p_rate) > 1000 || Math::abs(p_phase) > 65536) {
		return false;
	}
	Track track;
	track.source = pages[clone_pages[p_id - starts.size()]].material;
	track.live = p_frames.is_empty();
	if (track.live && (p_phase < 0 || p_phase > 1024 || p_rate != 0)) {
		return false;
	}
	int count = track.live ? int(Math::ceil(p_phase)) + 1 : p_frames.size();
	int joints = bone_count[p_id];
	if (int64_t(count) * joints + samples.size() > 1000000) {
		return false;
	}
	const Transform3D &bind = original[track.source];
	Transform3D inverse = bind.affine_inverse();
	F4 sphere = pages[clone_pages[p_id - starts.size()]].sphere;
	Vector3 center(sphere.x, sphere.y, sphere.z);
	int first = samples.size();
	samples.resize(first + count * joints);
	for (int f = 0; f < count; f++) {
		Array pose;
		if (!track.live) {
			if (p_frames[f].get_type() != Variant::ARRAY || Array(p_frames[f]).size() != joints) {
				samples.resize(first);
				return false;
			}
			pose = p_frames[f];
		}
		for (int j = 0; j < joints; j++) {
			Bone &target = samples.write[first + j * count + f];
			if (track.live) {
				target = bones[bone_base[track.source] + j];
				continue;
			}
			if (pose[j].get_type() != Variant::TRANSFORM3D || !Transform3D(pose[j]).is_finite()) {
				samples.resize(first);
				return false;
			}
			Transform3D t = bind * Transform3D(pose[j]) * inverse;
			float stretch = 0;
			for (int k = 0; k < 3; k++) {
				target.columns[k] = F4(t.basis.get_column(k), 0);
				stretch += (t.basis.get_column(k) - Basis().get_column(k)).length_squared();
			}
			target.columns[3] = F4(t.origin, 1);
			stretch = Math::sqrt(stretch);
			track.stretch = MAX(track.stretch, 1 + stretch);
			track.expansion = MAX(track.expansion, center.distance_to(t.xform(center)) + sphere.w * stretch);
		}
	}
	for (int j = 0; j < joints; j++) {
		Channel channel = { uint32_t(bone_base[p_id] + j), track.live ? uint32_t(bone_base[track.source] + j) : UINT32_MAX,
			uint32_t(first + j * count), uint32_t(count), p_rate, p_phase };
		channels.push_back(channel);
	}
	tracks.insert(p_id, track);
	return true;
}

void ClusterRendererRD::set_clip_time(float p_seconds) {
	ERR_FAIL_COND(!Math::is_finite(p_seconds));
	clip_time = p_seconds;
}

bool ClusterRendererRD::set_pose(int p_id, const Array &p_pose) {
	ERR_FAIL_INDEX_V(p_id, materials.size(), false);
	int source = p_id < starts.size() ? p_id : int(pages[clone_pages[p_id - starts.size()]].material);
	if (!ready || rigs.has(p_id) || tracks.has(p_id) || !bone_count[p_id] || p_pose.size() != bone_count[p_id]) {
		return false;
	}
	int start = bone_base[p_id];
	Transform3D inv = original[source].affine_inverse();
	for (int i = 0; i < p_pose.size(); i++) {
		if (p_pose[i].get_type() != Variant::TRANSFORM3D || !Transform3D(p_pose[i]).is_finite()) {
			return false;
		}
	}
	float expansion = 0;
	float radius = morph_radius.is_empty() ? 0.0f : morph_radius[p_id];
	for (int i = 0; i < p_pose.size(); i++) {
		Transform3D t = original[source] * Transform3D(p_pose[i]) * inv;
		Bone &bone = bones.write[start + i];
		Bone previous_bone = bone;
		for (int j = 0; j < 3; j++) {
			bone.columns[j] = F4(t.basis.get_column(j), 0);
		}
		bone.columns[3] = F4(t.origin, 1);
		if (memcmp(&bone, &previous_bone, sizeof(Bone))) {
			dirty.write[p_id] = 1;
		}
		// Bound the displacement of the entire bind sphere for every bone.
		// Normalized, non-negative blending stays inside this envelope.
		for (const Cluster &p : pages) {
			if (p.material == source && p.parent < 0) {
				Vector3 center(p.sphere.x, p.sphere.y, p.sphere.z);
				float stretch = 0;
				for (int j = 0; j < 3; j++) {
					stretch += (t.basis.get_column(j) - Basis().get_column(j)).length_squared();
				}
				expansion = MAX(expansion, center.distance_to(t.xform(center)) + radius + (p.sphere.w + radius) * Math::sqrt(stretch));
				break;
			}
		}
	}
	RD *rd = RD::get_singleton();
	if (p_id >= starts.size()) {
		int copy = p_id - starts.size();
		Cluster &bounds = copy_bounds.write[copy];
		bounds.sphere.w = pages[clone_pages[copy]].sphere.w + expansion;
		rd->buffer_update(metadata, (table.size() + copy) * sizeof(Cluster), sizeof(Cluster), &bounds);
	} else {
		for (int i = 0; i < pages.size(); i++) {
			if (pages[i].material == p_id) {
				table.write[i].sphere.w = pages[i].sphere.w + expansion;
			}
		}
		rd->buffer_update(metadata, 0, table.size() * sizeof(Cluster), table.ptr());
	}
	rd->buffer_update(palette, start * sizeof(Bone), p_pose.size() * sizeof(Bone), bones.ptr() + start);
	return true;
}

// Albedo tiles use one permanent coarse texel and a shared physical pool.
bool ClusterRendererRD::set_virtual_texture(int p_id, const Ref<Image> &p_image, int p_slots) {
	return add_virtual(p_id, -1, p_image, p_slots);
}

bool ClusterRendererRD::set_virtual_map(int p_id, int p_channel, const Ref<Image> &p_image, int p_slots) {
	ERR_FAIL_INDEX_V(p_channel, 2, false);
	return add_virtual(p_id, p_channel, p_image, p_slots);
}

void ClusterRendererRD::drop_maps(int p_id) {
	Patch &patch = patches[p_id];
	for (int channel = -1; channel < 2; channel++) {
		int &base = patch.textures[channel + 1];
		if (base < 0) {
			continue;
		}
		MaterialData &m = materials.write[p_id];
		if (channel < 0) {
			m.atlas = m.reserved = m.w = m.h = 0;
		} else {
			uint32_t *map = m.maps[channel];
			map[0] = map[1] = map[2] = 0;
		}
		LiveMap &map = live_maps[base];
		if (--map.references == 0) {
			for (int i = base; i < base + map.count; i++) {
				if (tiles[i].slot) {
					owners.write[(tiles[i].slot - pool) / 4096] = -1;
				}
				tiles.write[i] = Tile{};
				age.write[i] = 0;
				primary_age.write[i] = 0;
				tile_channels.write[i] = -2;
			}
			live_maps.erase(base);
			maps_dirty = true;
		}
		base = -1;
	}
}

// Batch page table changes once per frame. Old readbacks must never
// request pages from a different texture that recycled the same range.
bool ClusterRendererRD::sync_maps() {
	RD *rd = RD::get_singleton();
	int count = tiles.size();
	while (count > static_tiles && tile_channels[count - 1] == -2) {
		count--;
	}
	tiles.resize(count);
	age.resize(count);
	primary_age.resize(count);
	mip_levels.resize(count);
	tile_channels.resize(count);
	tile_bases.resize(count);
	bool retain = !pressure && !count && idle_tiles < retain_frames;
	if (count) {
		idle_tiles = 0;
	}
	if (!count && !retain) {
		tile_file.unref();
		owners.clear();
	}
	uint32_t size = MAX(1u, Math::next_power_of_2(uint32_t(MAX(count, 1))));
	Vector<RID> before, after;
	RID table_buffer = tile_table, demand_buffer = tile_requests, atlas = albedo;
	if (!retain && (size > tile_capacity || size <= tile_capacity / 4 || !count)) {
		before.push_back(tile_table);
		before.push_back(tile_requests);
		table_buffer = rd->storage_buffer_create(size * sizeof(Tile));
		demand_buffer = rd->storage_buffer_create(size * 4);
		after.push_back(table_buffer);
		after.push_back(demand_buffer);
	}
	if (count && !owners.is_empty()) {
		uint32_t target = pressure ? MAX(1u, configured_slots / 4) : configured_slots;
		if (target != uint32_t(owners.size())) {
			// The replacement atlas has no resident payloads. Invalidate
			// every page and reject in-flight reads via the new tile epoch.
			owners.resize(target);
			owners.fill(-1);
			for (int i = 0; i < count; ++i) {
				tiles.write[i].slot = 0;
			}
		}
	}
	if (tile_slots != uint32_t(owners.size())) {
		before.push_back(albedo);
		atlas = rd->storage_buffer_create((pool + owners.size() * 4096) * 4);
		after.push_back(atlas);
	}
	if (!before.is_empty() && !replace_buffers(before, after)) {
		return false;
	}
	if (atlas != albedo) {
		albedo = atlas;
		tile_slots = owners.size();
		rd->buffer_update(albedo, 0, pool * 4, pixels.ptr());
	}
	if (table_buffer != tile_table) {
		tile_table = table_buffer;
		tile_requests = demand_buffer;
		tile_capacity = size;
	}
	if (count) {
		rd->buffer_update(tile_table, 0, count * sizeof(Tile), tiles.ptr());
	}
	tile_epoch++;
	tile_demand_dirty = true;
	maps_dirty = false;
	return true;
}

// Worker inputs are immutable. Dynamic maps have private scratch files so
// recycling a virtual address cannot race an older bake or upload.
void ClusterRendererRD::bake_map(void *p_data) {
	MapBake &job = *static_cast<MapBake *>(p_data);
	if (job.file.is_null()) {
		Error error;
		job.file = FileAccess::create_temp(FileAccess::WRITE_READ, "cluster_live_" + itos(Thread::get_caller_id()), "rgba", false, &error);
		if (job.file.is_null()) {
			return;
		}
	} else {
		job.file->seek(uint64_t(job.base) * 16384);
	}
	Ref<Image> image = job.image;
	if (!job.expected_tiles) {
		image = image->duplicate();
	}
	int w = image->get_width(), h = image->get_height(), nx, ny;
	// Only level zero is consumed. Discard imported levels on the private
	// image before decoding, then generate the same RGBA8 chain as before.
	image->clear_mipmaps();
	if (image->is_compressed() && image->decompress() != OK) {
		return;
	}
	image->convert(Image::FORMAT_RGBA8);
	if ((w > 1 || h > 1) && image->generate_mipmaps() != OK) {
		return;
	}
	int levels = image->get_mipmap_count() + 1;
	PackedByteArray rgba = image->get_data();
	for (int level = 0; level < levels; level++) {
		int64_t offset = image->get_mipmap_offset(level);
		w = MAX(1, image->get_width() >> level);
		h = MAX(1, image->get_height() >> level);
		nx = (w + 63) / 64;
		ny = (h + 63) / 64;
		for (int y = 0; y < ny; y++) {
			for (int x = 0; x < nx; x++) {
				uint8_t block[4096 * 4] = {};
				uint32_t sums[3] = {};
				int dx = MIN(64, w - 64 * x), dy = MIN(64, h - 64 * y);
				for (int j = 0; j < dy; j++) {
					const uint8_t *src = rgba.ptr() + offset + ((64 * y + j) * w + 64 * x) * 4;
					memcpy(block + j * 256, src, dx * 4);
					for (int k = 0; k < dx; k++) {
						for (int ch = 0; ch < 3; ch++) {
							sums[ch] += src[4 * k + ch];
						}
					}
				}
				if (!job.file->store_buffer(block, sizeof(block))) {
					return;
				}
				uint32_t avg = 0xff000000;
				for (int ch = 0; ch < 3; ch++) {
					avg |= (sums[ch] / (dx * dy)) << (8 * ch);
				}
				job.staged.push_back({ 0, avg });
				job.levels.push_back(level);
			}
		}
	}
	job.file->flush();
	job.complete = true;
}

void ClusterRendererRD::read_tiles(void *p_data) {
	Vector<TileRead> &reads = *static_cast<Vector<TileRead> *>(p_data);
	for (TileRead &read : reads) {
		read.file->seek(uint64_t(read.page) * 16384);
		read.data = read.file->get_buffer(16384);
	}
}

void ClusterRendererRD::finish_texture_jobs(bool p_wait) {
	WorkerThreadPool *workers = WorkerThreadPool::get_singleton();
	if (p_wait && tile_task >= 0) {
		workers->wait_for_task_completion(tile_task);
		tile_task = -1;
		tile_reads.clear();
	}
	for (int i = bakes.size() - 1; i >= 0; i--) {
		MapBake *job = bakes[i];
		if (!p_wait && !workers->is_task_completed(job->task)) {
			continue;
		}
		workers->wait_for_task_completion(job->task);
		LiveMap *map = live_maps.getptr(job->base);
		if (map && map->pending == job) {
			map->pending = nullptr;
			if (!p_wait && job->complete && job->staged.size() == map->count) {
				map->file = job->file;
				for (int j = 0; j < map->count; j++) {
					tiles.write[job->base + j] = job->staged[j];
					mip_levels.write[job->base + j] = job->levels[j];
				}
				baked_maps++;
				maps_dirty = true;
			} else if (!p_wait) {
				WARN_PRINT("Texture mip preparation failed. Keeping the neutral fallback.");
			}
		} else {
			discarded_maps++;
		}
		bakes.remove_at(i);
		memdelete(job);
	}
}

// The mesh builder reserves descriptor ranges in scene order. Only this
// worker touches the file and per-job outputs. It never reads the growing
// material and tile arrays. One extra wake after the last job ends the batch.
void ClusterRendererRD::bake_archive(void *p_data) {
	ClusterRendererRD &renderer = *static_cast<ClusterRendererRD *>(p_data);
	for (int i = 0;; i++) {
		renderer.archive_pending.wait();
		MapBake *job = nullptr;
		{
			MutexLock lock(renderer.archive_mutex);
			if (i == renderer.archive_jobs.size()) {
				return;
			}
			job = renderer.archive_jobs[i];
		}
		bake_map(job);
		job->image.unref();
	}
}

bool ClusterRendererRD::finish_archive() {
	mesh_cuts.clear();
	if (archive_writer.is_started()) {
		archive_pending.post();
		archive_writer.wait_to_finish();
	}
	for (MapBake *job : archive_jobs) {
		if (!job->complete || job->staged.size() != job->expected_tiles || job->staged.size() != job->levels.size() || job->base + job->staged.size() > tiles.size()) {
			archive_failed = true;
		} else {
			memcpy(tiles.ptrw() + job->base, job->staged.ptr(), job->staged.size() * sizeof(Tile));
			memcpy(mip_levels.ptrw() + job->base, job->levels.ptr(), job->levels.size() * sizeof(int));
		}
		memdelete(job);
	}
	archive_jobs.clear();
	return !archive_failed;
}

bool ClusterRendererRD::add_virtual(int p_id, int p_channel, const Ref<Image> &p_image, int p_slots, F4 *r_descriptor) {
	ERR_FAIL_INDEX_V(p_id, starts.size(), false);
	bool dynamic = ready && patches.has(p_id) && !r_descriptor;
	if ((!resources.is_empty() && !dynamic) || (!r_descriptor && (p_channel < 0 ? materials[p_id].w : materials[p_id].maps[p_channel][1])) || p_image.is_null() || p_image->is_empty() || p_slots < 1 || p_slots > 2048 || (!owners.is_empty() && p_slots != int(configured_slots))) {
		return false;
	}
	// Shared static normal/ORM images have identical tile chains. Dynamic
	// descriptors have separate lifetimes and must never alias this cache.
	if (!dynamic && !r_descriptor && p_channel >= 0) {
		const int *source = static_maps[p_channel].getptr(p_image->get_instance_id());
		if (source) {
			MaterialData &m = materials.write[p_id];
			memcpy(m.maps[p_channel], materials[*source].maps[p_channel], 3 * sizeof(uint32_t));
			return true;
		}
	}
	for (int i = 0; !dynamic && !r_descriptor && p_channel < 0 && i < texture_ids.size(); i++) {
		if (!r_descriptor && p_channel < 0 && materials[i].reserved && texture_ids[i] == p_image->get_instance_id()) {
			MaterialData &m = materials.write[p_id];
			m.reserved = materials[i].reserved;
			m.atlas = materials[i].atlas;
			m.w = materials[i].w;
			m.h = materials[i].h;
			texture_ids.write[p_id] = p_image->get_instance_id();
			return true;
		}
	}
	int w = p_image->get_width(), h = p_image->get_height();
	int nx = (w + 63) / 64, ny = (h + 63) / 64;
	int base = tiles.size();
	if (dynamic) {
		for (KeyValue<int, LiveMap> &entry : live_maps) {
			if (entry.value.source == p_image->get_instance_id() && tile_channels[entry.key] == p_channel) {
				entry.value.references++;
				base = entry.key;
				patches[p_id].textures[p_channel + 1] = base;
				MaterialData &m = materials.write[p_id];
				if (p_channel < 0) {
					m.atlas = base;
					m.reserved = entry.value.levels;
					m.w = w;
					m.h = h;
				} else {
					m.maps[p_channel][0] = base | (uint32_t(entry.value.levels) << 24);
					m.maps[p_channel][1] = w;
					m.maps[p_channel][2] = h;
				}
				RD::get_singleton()->buffer_update(material_buffer, p_id * sizeof(m), sizeof(m), &m);
				return true;
			}
		}
	}
	if (nx * ny > 0xffffff) {
		return false;
	}
	int levels = 1;
	for (int size = MAX(w, h); size > 1; size >>= 1) {
		levels++;
	}
	int total = 0;
	for (int level = 0; level < levels; level++) {
		total += ((MAX(1, w >> level) + 63) / 64) * ((MAX(1, h >> level) + 63) / 64);
	}
	if (dynamic) {
		int run = 0;
		for (int i = static_tiles; i < tiles.size(); i++) {
			run = tile_channels[i] == -2 ? run + 1 : 0;
			if (run == total || i + 1 == tiles.size()) {
				base = i + 1 - run;
				break;
			}
		}
	}
	if (total + base > 0xffffff) {
		return false;
	}
	MapBake initial;
	bool queued = false;
	if (!dynamic) {
		if (tile_file.is_null()) {
			Error error;
			tile_file = FileAccess::create_temp(FileAccess::WRITE_READ, "cluster_tiles", "rgba", false, &error);
			if (tile_file.is_null()) {
				return false;
			}
		}
		initial.file = tile_file;
		initial.image = p_image;
		initial.base = base;
		if (lighting_build.thread.is_started() && !archive_writer.is_started()) {
			archive_writer.start(bake_archive, this);
		}
		queued = archive_writer.is_started();
		if (queued) {
			MapBake *job = memnew(MapBake);
			job->file = tile_file;
			job->base = base;
			job->expected_tiles = total;
			job->image = p_image->duplicate();
			{
				MutexLock lock(archive_mutex);
				archive_jobs.push_back(job);
			}
			archive_pending.post();
		} else {
			bake_map(&initial);
			if (!initial.complete) {
				return false;
			}
		}
	}
	if (owners.is_empty()) {
		configured_slots = p_slots;
		owners.resize(p_slots);
		owners.fill(-1);
	}
	int required = MAX(int(tiles.size()), base + total);
	tiles.resize(required);
	age.resize(required);
	primary_age.resize(required);
	mip_levels.resize(required);
	tile_channels.resize(required);
	tile_bases.resize(required);
	for (int i = 0; i < total; i++) {
		// Neutral fallback descriptors until the worker publishes the whole chain.
		uint32_t fallback = p_channel == 1 ? 0xffff8080u : 0xffffffffu;
		tiles.write[base + i] = (dynamic || queued) ? Tile{ 0, fallback } : initial.staged[i];
		age.write[base + i] = 0;
		primary_age.write[base + i] = 0;
		mip_levels.write[base + i] = (dynamic || queued) ? 0 : initial.levels[i];
		tile_channels.write[base + i] = p_channel;
		tile_bases.write[base + i] = dynamic ? base : -1;
	}
	if (dynamic) {
		MapBake *job = memnew(MapBake);
		job->image = p_image;
		job->base = base;
		live_maps.insert(base, LiveMap{ p_image->get_instance_id(), 1, total, levels, job, Ref<FileAccess>() });
		patches[p_id].textures[p_channel + 1] = base;
		bakes.push_back(job);
		job->task = WorkerThreadPool::get_singleton()->add_native_task(bake_map, job, false, "Cluster texture mip chain");
		maps_dirty = true;
	}
	if (r_descriptor) {
		*r_descriptor = F4(Vector3(base, w, h), levels);
		return true;
	}
	if (p_channel >= 0) {
		uint32_t *map = materials.write[p_id].maps[p_channel];
		if (!dynamic) {
			static_maps[p_channel].insert(p_image->get_instance_id(), p_id);
		}
		map[0] = base | (uint32_t(levels) << 24);
		map[1] = w;
		map[2] = h;
		if (dynamic) {
			RD::get_singleton()->buffer_update(material_buffer, p_id * sizeof(MaterialData), sizeof(MaterialData), &materials[p_id]);
		}
		return true;
	}
	texture_ids.write[p_id] = p_image->get_instance_id();
	MaterialData &m = materials.write[p_id];
	m.reserved = levels;
	m.atlas = base;
	m.w = w;
	m.h = h;
	if (dynamic) {
		RD::get_singleton()->buffer_update(material_buffer, p_id * sizeof(m), sizeof(m), &m);
	}
	return true;
}

void ClusterRendererRD::texture_feedback(PackedByteArray p_bytes, int64_t p_generation) {
	if (!ready || p_generation != tile_epoch || p_bytes.size() != tiles.size() * 4) {
		return;
	}
	tile_demand_dirty = true;
	tick++;
	const uint32_t *bits = reinterpret_cast<const uint32_t *>(p_bytes.ptr());
	for (int i = 0; i < tiles.size(); i++) {
		if (bits[i]) {
			age.write[i] = tick;
			if (bits[i] & 2) {
				primary_age.write[i] = tick;
			}
		}
	}
}

void ClusterRendererRD::update_tiles() {
	WorkerThreadPool *workers = WorkerThreadPool::get_singleton();
	if (tile_task >= 0) {
		if (!workers->is_task_completed(tile_task)) {
			return;
		}
		workers->wait_for_task_completion(tile_task);
		tile_task = -1;
		if (read_epoch != tile_epoch) {
			tile_reads.clear();
		}
	}
	RD *rd = RD::get_singleton();
	// Feedback from card and reflection passes is interleaved. Preserve a
	// complete sampling cycle instead of evicting the last frame's pages.
	const bool fast = feature_mask & 512;
	auto priority = [&](int p_page) -> int {
		if (p_page < 0) {
			return -1;
		}
		if (fast && primary_age[p_page] && tick - primary_age[p_page] < 4) {
			return 2;
		}
		return age[p_page] && tick - age[p_page] < (fast ? 8u : 1u) ? 1 : 0;
	};
	int changed = 0;
	for (const TileRead &read : tile_reads) {
		int i = read.index;
		if (read.data.size() != 16384 || tiles[i].slot) {
			continue;
		}
		int slot = 0;
		for (int j = 0; j < owners.size(); j++) {
			if (owners[j] < 0) {
				slot = j;
				break;
			}
			if (priority(owners[j]) < priority(owners[slot]) ||
					(priority(owners[j]) == priority(owners[slot]) && age[owners[j]] < age[owners[slot]])) {
				slot = j;
			}
		}
		int old = owners[slot];
		if (old >= 0 && priority(old) >= MAX(1, priority(i))) {
			continue;
		}
		if (old >= 0) {
			tiles.write[old].slot = 0;
			tile_evictions++;
		}
		owners.write[slot] = i;
		uint32_t offset = pool + slot * 4096;
		tiles.write[i].slot = offset;
		rd->buffer_update(albedo, offset * 4, 16384, read.data.ptr());
		changed++;
		tile_uploads++;
		if (tile_channels[i] >= 0) {
			map_uploads[tile_channels[i]]++;
		}
		if (mip_levels[i]) {
			mip_uploads++;
			highest_mip = MAX(highest_mip, uint32_t(mip_levels[i]));
		}
	}
	if (changed) {
		rd->buffer_update(tile_table, 0, tiles.size() * sizeof(Tile), tiles.ptr());
	}
	tile_reads.clear();
	if (!tick) {
		return;
	}
	// Avoid reading the same missing tiles on every frame when all
	// resident slots were touched and none may be evicted.
	uint32_t cold = 0, secondary = 0;
	for (int owner : owners) {
		int rank = priority(owner);
		cold += rank <= 0;
		secondary += rank == 1;
	}
	const uint32_t limit = pressure ? 4u : 16u;
	for (int rank = fast ? 2 : 1; rank > 0; rank--) {
		uint32_t available = rank == 2 ? secondary + cold : cold;
		for (int i = 0; available && i < tiles.size() && tile_reads.size() < limit; i++) {
			if (tile_channels[i] == -2 || tiles[i].slot || age[i] != tick || priority(i) != rank) {
				continue;
			}
			int base = tile_bases[i];
			Ref<FileAccess> file = base < 0 ? tile_file : live_maps[base].file;
			if (file.is_valid()) {
				tile_reads.push_back({ file, i, base < 0 ? i : i - base, PackedByteArray() });
				available--;
				if (cold) {
					cold--;
				}
			}
		}
	}
	if (!tile_reads.is_empty()) {
		read_epoch = tile_epoch;
		tile_task = workers->add_native_task(read_tiles, &tile_reads, true, "Cluster requested mip pages");
		async_batches++;
	}
}

// A bounded DAG in topological order. Registers 0..2 are base, UV and ORM.
bool ClusterRendererRD::set_graph_value(int p_id, int p_node, Color p_value) {
	ERR_FAIL_INDEX_V(p_id, materials.size(), false);
	uint32_t graph = materials[p_id].maps[0][3];
	if (!ready || p_node < 0 || p_node >= int(graph & 255)) {
		return false;
	}
	int index = (graph >> 8) + p_node;
	if (program[index].code != 0) {
		return false;
	}
	program.write[index].value = F4(Vector3(p_value.r, p_value.g, p_value.b), p_value.a);
	RD::get_singleton()->buffer_update(code_buffer, index * sizeof(Op), sizeof(Op), program.ptr() + index);
	history_valid = false;
	return true;
}

bool ClusterRendererRD::set_graph(int p_id, const Array &p_nodes) {
	ERR_FAIL_INDEX_V(p_id, materials.size(), false);
	if (!resources.is_empty() || p_nodes.is_empty() || p_nodes.size() > 61 || program.size() + p_nodes.size() > 65535) {
		return false;
	}
	static const char *names[] = { "constant", "add", "multiply", "mix", "sin", "fract", "albedo", "emission", "roughness", "metallic", "subtract", "divide", "abs", "min", "max", "power", "cos", "floor", "clamp", "smoothstep", "dot", "cross", "normalize", "length", "texture", "position", "normal", "view", "frame", "specular", "clearcoat", "occlusion", "normal_scale", "red", "green", "blue", "alpha", "combine", "step", "sqrt", "one_minus", "reflect", "offset_uv", "saturate", "exp2", "sign", "ceil", "distance", "atan2", "mod", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "log", "exp", "round", "negate", "acosh", "asinh", "atanh", "degrees", "inverse_sqrt", "log2", "radians", "reciprocal", "roundeven", "trunc", "fma", "mix_vector", "refract", "compare", "select", "image", "normal_map" };
	Vector<Op> ops;
	for (int i = 0; i < p_nodes.size(); i++) {
		if (p_nodes[i].get_type() != Variant::DICTIONARY) {
			return false;
		}
		Dictionary node = p_nodes[i];
		String name = node.get("op", "");
		Op op = {};
		while (op.code < sizeof(names) / sizeof(names[0]) && name != names[op.code]) {
			op.code++;
		}
		op.a = int(node.get("a", 0));
		op.b = int(node.get("b", 0));
		op.c = int(node.get("c", 0));
		if (op.code == sizeof(names) / sizeof(names[0]) || MAX(op.a, MAX(op.b, op.c)) >= uint32_t(i + 3)) {
			return false;
		}
		Color value = node.get("value", Color());
		op.value = F4(Vector3(value.r, value.g, value.b), value.a);
		if (name == "image") {
			Ref<Image> image = node.get("image", Variant());
			int slots = node.get("slots", owners.is_empty() ? 128 : int(configured_slots));
			if (!add_virtual(p_id, -2, image, slots, &op.value)) {
				return false;
			}
			if (bool(node.get("linear", false))) {
				op.value.w += 256;
			}
		}
		ops.push_back(op);
	}
	materials.write[p_id].maps[0][3] = (program.size() << 8) | ops.size();
	program.append_array(ops);
	for (const Op &op : ops) {
		dynamic_graph |= op.code == 27 || op.code == 28;
	}
	return true;
}

// Each header holds vertex and shape counts. Each following shape starts
// with its weight and maximum displacement, then interleaved deltas.
bool ClusterRendererRD::set_morphs(int p_id, const Array &p_positions, const Array &p_normals) {
	ERR_FAIL_INDEX_V(p_id, starts.size(), false);
	int count = vertex_counts[p_id];
	if (!resources.is_empty() || !bone_count[p_id] || materials[p_id].offset.w || p_positions.is_empty() ||
			p_positions.size() > 64 || p_positions.size() != p_normals.size() ||
			morphs.size() + 1 + (2LL * count + 1) * p_positions.size() > 8000000) {
		return false;
	}
	int start = morphs.size();
	const Basis basis = original[p_id].basis;
	const Basis normal = basis.inverse().transposed();
	morphs.push_back(F4(Vector3(count, p_positions.size(), 0), 0));
	for (int j = 0; j < p_positions.size(); j++) {
		PackedVector3Array pos = p_positions[j], norm = p_normals[j];
		if (pos.size() != count || norm.size() != count) {
			morphs.resize(start);
			return false;
		}
		int index = morphs.size();
		morphs.push_back(F4(Vector3(), 0));
		float bound = 0;
		for (int i = 0; i < count; i++) {
			Vector3 delta = basis.xform(pos[i]);
			if (!delta.is_finite() || !norm[i].is_finite()) {
				morphs.resize(start);
				return false;
			}
			bound = MAX(bound, delta.length());
			morphs.push_back(F4(delta, 0));
			morphs.push_back(F4(normal.xform(norm[i]), 0));
		}
		morphs.write[index].y = bound;
	}
	materials.write[p_id].offset.w = start + 1;
	return true;
}

bool ClusterRendererRD::set_morph_weights(int p_id, const PackedFloat32Array &p_weights) {
	ERR_FAIL_INDEX_V(p_id, materials.size(), false);
	int start = int(materials[p_id].offset.w) - 1;
	if (!ready || !bone_count[p_id] || start < 0 || p_weights.size() != int(morphs[start].y)) {
		return false;
	}
	for (float w : p_weights) {
		if (!Math::is_finite(w)) {
			return false;
		}
	}
	float radius = 0;
	for (int j = 0; j < p_weights.size(); j++) {
		int k = start + 1 + j * (2 * int(morphs[start].x) + 1);
		radius += Math::abs(p_weights[j]) * morphs[k].y;
		int slot = p_id * 64 + j;
		if (actor_weights[slot] != p_weights[j]) {
			actor_weights.write[slot] = p_weights[j];
			dirty.write[p_id] = 1;
		}
	}
	if (dirty[p_id]) {
		RD::get_singleton()->buffer_update(morph_buffer, p_id * 64 * sizeof(float), p_weights.size() * sizeof(float), p_weights.ptr());
	}
	morph_radius.write[p_id] = radius;
	return true;
}

// Render-thread entry point for the Forward+ compositor. The viewport owns
// the three attachments. Resize or resource invalidation recreates the FB.
bool ClusterRendererRD::composite_scene(RID p_color, RID p_depth, RID p_velocity, Vector2i p_size, float p_near, float p_far, Vector2 p_projection_offset) {
	const bool preserve = feature_mask & 4096;
	if (!ready || !frame || p_size.x <= 0 || p_size.y <= 0 || p_near <= 0 || p_far <= p_near ||
			p_color.is_null() || p_depth.is_null() || ((!preserve || primary_count) && p_velocity.is_null())) {
		return false;
	}
	RD *rd = RD::get_singleton();
	if ((primary_count && (primary_fb.is_null() || !rd->framebuffer_is_valid(primary_fb))) ||
			scene_fb.is_null() || !rd->framebuffer_is_valid(scene_fb) || scene_color != p_color || scene_depth != p_depth || scene_velocity != p_velocity) {
		if (scene_fb.is_valid() && rd->framebuffer_is_valid(scene_fb)) {
			rd->free_rid(scene_fb);
		}
		if (primary_count) {
			if (primary_fb.is_valid() && rd->framebuffer_is_valid(primary_fb)) {
				rd->free_rid(primary_fb);
			}
			primary_fb = rd->framebuffer_create({ p_color, p_velocity, p_depth });
		}
		scene_color = p_color;
		scene_depth = p_depth;
		scene_velocity = p_velocity;
		scene_fb = preserve ? rd->framebuffer_create({ p_color }) : rd->framebuffer_create({ p_color, p_velocity, p_depth });
		if (overlay.bindings.is_valid() && rd->uniform_set_is_valid(overlay.bindings)) {
			rd->free_rid(overlay.bindings);
		}
		overlay.bindings = RID();
		if (scene_fb.is_null() || (primary_count && primary_fb.is_null())) {
			return false;
		}
	}
	Pass &pass = preserve ? overlay : composite;
	if (preserve && overlay.bindings.is_null()) {
		if (overlay.pipeline.is_null() && !setup_pass(overlay, ClusterShaders::fullscreen, {}, ClusterShaders::add_indirect)) {
			return false;
		}
		if (depth_sampler.is_null()) {
			depth_sampler = keep(rd->sampler_create(RD::SamplerState()));
		}
		Vector<RD::Uniform> uniforms;
		for (int i = 0; i < 3; i++) {
			RD::Uniform u;
			u.binding = i;
			u.uniform_type = i != 0 ? RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE : RD::UNIFORM_TYPE_IMAGE;
			if (i != 0) {
				u.append_id(depth_sampler);
			}
			u.append_id(i == 2 ? p_depth : (i == 1 ? depth_out : hdr));
			uniforms.push_back(u);
		}
		overlay.bindings = rd->uniform_set_create(uniforms, overlay.shader, 0);
		if (overlay.bindings.is_null()) {
			return false;
		}
	}
	if ((!preserve || primary_count) && composite.bindings.is_null() && !setup_pass(composite, ClusterShaders::fullscreen, { hdr, depth_out, motion }, ClusterShaders::merge)) {
		return false;
	}
	Push constants = {};
	constants.eye = F4(Vector3(p_size.x, p_size.y, p_near), p_far);
	if (preserve && (composite_camera != static_camera || p_projection_offset != Vector2())) {
		// The perspective projection's third column contains the negative
		// NDC jitter. Match the current depth sample to unjittered rays.
		constants.tint = F4(Vector3(p_projection_offset.x, p_projection_offset.y, 0), 0);
		Transform3D relative = static_camera.affine_inverse() * composite_camera;
		constants.mode = 1;
		constants.right = F4(relative.basis.get_column(0), height * 0.5f / Math::tan(Math::deg_to_rad(static_fov * 0.5f)));
		constants.up = F4(relative.basis.get_column(1), 0);
		constants.forward = F4(relative.basis.get_column(2), 0);
		constants.light = F4(relative.origin, 0);
	}
	// Sample the unmodified Forward+ depth in the overlay, then bind
	// depth for writing only when drawing primary virtual geometry.
	auto list = rd->draw_list_begin(scene_fb);
	rd->draw_list_bind_render_pipeline(list, pass.pipeline);
	rd->draw_list_bind_uniform_set(list, pass.bindings, 0);
	rd->draw_list_set_push_constant(list, &constants, sizeof(constants));
	rd->draw_list_draw(list, false, 1, 3);
	rd->draw_list_end();
	draws++;
	if (primary_count) {
		list = rd->draw_list_begin(primary_fb);
		rd->draw_list_bind_render_pipeline(list, composite.pipeline);
		rd->draw_list_bind_uniform_set(list, composite.bindings, 0);
		rd->draw_list_set_push_constant(list, &constants, sizeof(constants));
		rd->draw_list_draw(list, false, 1, 3);
		rd->draw_list_end();
		draws++;
	}
	return true;
}

void ClusterRendererRD::set_ray_only(int p_id, bool p_enabled) {
	ERR_FAIL_INDEX(p_id, starts.size());
	ray_only.write[p_id] = p_enabled;
	set_instance_transform(p_id, transforms[p_id]);
}

// Rigid single-page copies and shared-pose animated copies share a BLAS. Each
// transform is relative to the geometry supplied to add_mesh.
int ClusterRendererRD::add_instances(int p_source, const Array &p_transforms) {
	ERR_FAIL_INDEX_V(p_source, starts.size(), -1);
	if (!resources.is_empty() || patches.has(p_source) || p_transforms.is_empty() ||
			pages.size() + patches.size() + clone_pages.size() + p_transforms.size() > 0xffffff) {
		return -1;
	}
	int root = -1;
	for (int i = 0; i < pages.size(); i++) {
		if (pages[i].material == uint32_t(p_source)) {
			root = i;
			break;
		}
	}
	bool animated = bone_count[p_source] != 0;
	if (root < 0 || (pages[root].left && !animated)) {
		return -1;
	}
	uint32_t count = animated ? source_count(p_source) : pages[root].count;
	if (extra_triangles - control_capacity + uint64_t(count) * p_transforms.size() > 2000000) {
		return -1;
	}
	int unique = 0;
	Vector<Transform3D> poses;
	for (int i = 0; i < p_transforms.size(); i++) {
		Variant item = p_transforms[i];
		if (item.get_type() == Variant::DICTIONARY) {
			if (!animated) {
				return -1;
			}
			item = Dictionary(item).get("transform", Variant());
			unique++;
		}
		if (item.get_type() != Variant::TRANSFORM3D) {
			return -1;
		}
		Transform3D t = item;
		if (!t.is_finite() || Math::is_zero_approx(t.basis.determinant())) {
			return -1;
		}
		poses.push_back(t);
	}
	if (unique && (leaves.size() + proxies.size() + uint64_t(unique) * count > 4000000 ||
			bones.size() + uint64_t(unique) * bone_count[p_source] > 2000000)) {
		return -1;
	}
	int first = materials.size();
	MaterialData prototype = materials[p_source];
	for (int i = 0; i < poses.size(); i++) {
		int id = first + i;
		bool independent = p_transforms[i].get_type() == Variant::DICTIONARY;
		clone_pages.push_back(root);
		materials.push_back(prototype);
		ray_only.push_back(0);
		transforms.push_back(Transform3D());
		int length = independent ? bone_count[p_source] : 0;
		bone_count.push_back(length);
		bone_base.push_back(independent ? bones.size() : 0);
		copy_first.push_back(independent ? uint32_t(leaves.size()) : starts[p_source]);
		if (ray_shaders.has(p_source)) {
			String body = ray_shaders[p_source];
			ray_shaders.insert(id, body);
		}
		if (independent) {
			for (int j = 0; j < length; j++) {
				Bone bone = bones[bone_base[p_source] + j];
				bones.push_back(bone);
			}
			for (uint32_t j = 0; j < count; j++) {
				Triangle t = leaves[starts[p_source] + j];
				for (F4 &point : t.position) {
					point.w = id;
				}
				leaves.push_back(t);
			}
			pose_triangles += count;
			independent_count++;
		}
		set_instance_transform(id, poses[i]);
		extra_triangles += count;
		animated_copies += animated ? 1 : 0;
	}
	return first;
}
