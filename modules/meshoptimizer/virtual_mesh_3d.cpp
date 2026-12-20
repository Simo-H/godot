#include "virtual_mesh_3d.h"

#include "core/io/compression.h"
#include "core/io/marshalls.h"
#include "core/object/callable_mp.h"
#include "scene/3d/camera_3d.h"
#include "scene/main/viewport.h"
#include "scene/resources/material.h"

#include <thirdparty/meshoptimizer/meshoptimizer.h>

void VirtualMesh3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_disk_paging", "enabled"), &VirtualMesh3D::set_disk_paging);
	ClassDB::bind_method(D_METHOD("is_disk_paging"), &VirtualMesh3D::is_disk_paging);
	ClassDB::bind_method(D_METHOD("has_page_cache"), &VirtualMesh3D::has_page_cache);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "disk_paging"), "set_disk_paging", "is_disk_paging");
	ClassDB::bind_method(D_METHOD("set_source_mesh", "mesh"), &VirtualMesh3D::set_source_mesh);
	ClassDB::bind_method(D_METHOD("get_source_mesh"), &VirtualMesh3D::get_source_mesh);
	ClassDB::bind_method(D_METHOD("set_pixel_error", "pixels"), &VirtualMesh3D::set_pixel_error);
	ClassDB::bind_method(D_METHOD("get_pixel_error"), &VirtualMesh3D::get_pixel_error);
	ClassDB::bind_method(D_METHOD("get_visible_triangles"), &VirtualMesh3D::get_visible_triangles);
	ClassDB::bind_method(D_METHOD("get_visible_pages"), &VirtualMesh3D::get_visible_pages);
	ClassDB::bind_method(D_METHOD("get_page_count"), &VirtualMesh3D::get_page_count);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "source_mesh", PROPERTY_HINT_RESOURCE_TYPE, "Mesh"), "set_source_mesh", "get_source_mesh");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "pixel_error", PROPERTY_HINT_RANGE, "0.01,100,0.01"), "set_pixel_error", "get_pixel_error");
}

void VirtualMesh3D::set_source_mesh(const Ref<Mesh> &p_mesh) {
	if (source.is_valid()) {
		source->disconnect_changed(callable_mp(this, &VirtualMesh3D::source_changed));
	}
	source = p_mesh;
	if (source.is_valid()) {
		source->get_rid();
		source->connect_changed(callable_mp(this, &VirtualMesh3D::source_changed));
	}
	dirty = true;
}

int VirtualMesh3D::build(const int *p_indices, int p_count) {
	int id = pages.size();
	pages.push_back(Page());
	Page page;
	PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
	page.bounds.position = vertices[p_indices[0]];
	for (int i = 0; i < p_count; i++) {
		page.bounds.expand_to(vertices[p_indices[i]]);
	}
	page.indices.resize(p_count);
	if (p_count <= 384 * 3) {
		memcpy(page.indices.ptrw(), p_indices, sizeof(int) * p_count);
	} else {
		int mid = (p_count / 6) * 3;
		page.left = build(p_indices, mid);
		page.right = build(p_indices + mid, p_count - mid);
		// Simplify from the original surface subset, locking shared edges
		// so neighboring branches can refine independently.
		int count = meshopt_simplify(page.indices.ptrw(), p_indices, p_count,
				positions.ptr(), vertices.size(), 3 * sizeof(float), 256 * 3, FLT_MAX,
				meshopt_SimplifyLockBorder | meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute, &page.error);
		if (count == 0) {
			memcpy(page.indices.ptrw(), p_indices, sizeof(int) * p_count);
			page.error = FLT_MAX;
		} else {
			page.indices.resize(count);
		}
		page.error = MAX(page.error, MAX(pages[page.left].error, pages[page.right].error));
	}
	page.triangles = page.indices.size() / 3;
	pages.write[id] = page;
	return id;
}

void VirtualMesh3D::rebuild() {
	dirty = false;
	for (const Page &page : pages) {
		if (page.instance) {
			page.instance->hide();
			page.instance->queue_free();
		}
	}
	pages.clear();
	cache.unref();
	active.clear();
	arrays = Array();
	triangles = 0;
	if (source.is_null()) {
		return;
	}
	ERR_FAIL_COND_MSG(source->get_surface_count() != 1 || source->surface_get_primitive_type(0) != Mesh::PRIMITIVE_TRIANGLES || source->get_blend_shape_count(), "VirtualMesh3D requires one static triangle surface.");
	build_arrays(source->surface_get_arrays(0));
}

void VirtualMesh3D::build_arrays(const Array &p_arrays) {
	arrays = p_arrays;
	ERR_FAIL_COND(arrays.size() != Mesh::ARRAY_MAX || arrays[Mesh::ARRAY_VERTEX].get_type() != Variant::PACKED_VECTOR3_ARRAY);
	for (int slot = Mesh::ARRAY_CUSTOM0; slot < Mesh::ARRAY_INDEX; slot++) {
		ERR_FAIL_COND_MSG(arrays[slot].get_type() != Variant::NIL, "Custom channels and skinning are unsupported.");
	}
	PackedVector3Array vertices = arrays[Mesh::ARRAY_VERTEX];
	Vector<int> indices = arrays[Mesh::ARRAY_INDEX];
	if (indices.is_empty()) {
		indices.resize(vertices.size());
		for (int i = 0; i < vertices.size(); i++) {
			indices.write[i] = i;
		}
	}
	ERR_FAIL_COND(indices.is_empty() || indices.size() % 3 != 0);
	for (int index : indices) {
		ERR_FAIL_INDEX(index, vertices.size());
	}
	positions.resize(3 * vertices.size());
	for (int i = 0; i < vertices.size(); i++) {
		for (int j = 0; j < 3; j++) {
			positions.write[3 * i + j] = vertices[i][j];
		}
	}
	Vector<int> ordered;
	ordered.resize(indices.size());
	meshopt_spatialSortTriangles(ordered.ptrw(), indices.ptr(), indices.size(), positions.ptr(), vertices.size(), 3 * sizeof(float));
	build(ordered.ptr(), ordered.size());
	positions.clear();
	if (disk_paging && !write_cache()) {
		cache.unref();
		WARN_PRINT("VirtualMesh3D could not build the temporary cache. Keeping pages in memory.");
	}
}

template <typename T>
static Vector<T> gather_channel(const Vector<T> &p_source, const Vector<int> &p_ids, int p_width = 1) {
	Vector<T> result;
	result.resize(p_ids.size() * p_width);
	T *dst = result.ptrw();
	for (int id : p_ids) {
		for (int j = 0; j < p_width; j++) {
			*dst++ = p_source[id * p_width + j];
		}
	}
	return result;
}

Array VirtualMesh3D::compact(const Page &page) const {
	HashMap<int, int> remap;
	Vector<int> ids;
	Vector<int> local;
	for (int index : page.indices) {
		if (!remap.has(index)) {
			remap.insert(index, ids.size());
			ids.push_back(index);
		}
		local.push_back(remap[index]);
	}
	Array channels;
	channels.resize(Mesh::ARRAY_MAX);
	channels[Mesh::ARRAY_VERTEX] = gather_channel<Vector3>(arrays[Mesh::ARRAY_VERTEX], ids);
	channels[Mesh::ARRAY_INDEX] = local;
	if (arrays[Mesh::ARRAY_NORMAL].get_type() != Variant::NIL) {
		channels[Mesh::ARRAY_NORMAL] = gather_channel<Vector3>(arrays[Mesh::ARRAY_NORMAL], ids);
	}
	if (arrays[Mesh::ARRAY_TANGENT].get_type() != Variant::NIL) {
		channels[Mesh::ARRAY_TANGENT] = gather_channel<float>(arrays[Mesh::ARRAY_TANGENT], ids, 4);
	}
	if (arrays[Mesh::ARRAY_COLOR].get_type() != Variant::NIL) {
		channels[Mesh::ARRAY_COLOR] = gather_channel<Color>(arrays[Mesh::ARRAY_COLOR], ids);
	}
	for (int slot = Mesh::ARRAY_TEX_UV; slot <= Mesh::ARRAY_TEX_UV2; slot++) {
		if (arrays[slot].get_type() != Variant::NIL) {
			channels[slot] = gather_channel<Vector2>(arrays[slot], ids);
		}
	}
	return channels;
}

bool VirtualMesh3D::write_cache() {
	Error error;
	cache = FileAccess::create_temp(FileAccess::WRITE_READ, "virtual_mesh", "bin", false, &error);
	if (cache.is_null()) {
		return false;
	}
	// Only release CPU arrays after the whole file has been written.
	for (int i = 0; i < pages.size(); i++) {
		Page &page = pages.write[i];
		Array channels = compact(page);
		Vector<uint8_t> raw;
		if (encode_variant(channels, nullptr, page.raw_size) != OK || raw.resize(page.raw_size) != OK ||
				encode_variant(channels, raw.ptrw(), page.raw_size) != OK) {
			return false;
		}
		Vector<uint8_t> packed;
		packed.resize(Compression::get_max_compressed_buffer_size(page.raw_size));
		page.packed_size = Compression::compress(packed.ptrw(), raw.ptr(), page.raw_size);
		page.offset = cache->get_position();
		if (page.packed_size <= 0 || !cache->store_buffer(packed.ptr(), page.packed_size)) {
			return false;
		}
	}
	cache->flush();
	if (cache->get_error() != OK) {
		return false;
	}
	for (int i = 0; i < pages.size(); i++) {
		pages.write[i].indices.clear();
	}
	arrays = Array();
	return true;
}

Array VirtualMesh3D::read_page(const Page &page) const {
	if (cache.is_null()) {
		return compact(page);
	}
	cache->seek(page.offset);
	Vector<uint8_t> packed = cache->get_buffer(page.packed_size);
	Vector<uint8_t> raw;
	raw.resize(page.raw_size);
	ERR_FAIL_COND_V(packed.size() != page.packed_size, Array());
	ERR_FAIL_COND_V(Compression::decompress(raw.ptrw(), page.raw_size, packed.ptr(), packed.size()) != page.raw_size, Array());
	Variant channels;
	ERR_FAIL_COND_V(decode_variant(channels, raw.ptr(), page.raw_size) != OK, Array());
	return channels;
}

bool VirtualMesh3D::request(int p_id) {
	Page &page = pages.write[p_id];
	page.last_use = frame;
	if (page.instance) {
		return true;
	}
	if (!uploads) {
		return false;
	}
	uploads--;
	Array channels = read_page(page);
	if (channels.size() != Mesh::ARRAY_MAX) {
		return false;
	}
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, channels);
	mesh->surface_set_material(0, source->surface_get_material(0));
	page.instance = memnew(MeshInstance3D);
	page.instance->set_mesh(mesh);
	page.instance->hide();
	add_child(page.instance, false, INTERNAL_MODE_BACK);
	return true;
}

void VirtualMesh3D::select_pages(int p_id, const Vector<Plane> &p_planes, const Transform3D &p_view, float p_scale, bool p_ortho) {
	Page &page = pages.write[p_id];
	AABB world = get_global_transform().xform(page.bounds);
	for (const Plane &plane : p_planes) {
		if (plane.is_point_over(world.get_support(-plane.normal))) {
			return;
		}
	}
	if (page.left >= 0) {
		float depth = p_ortho ? 1.0f : MAX(0.001f, float(-p_view.xform(page.bounds).get_end().z));
		float threshold = pixel_error * (page.split ? 0.85f : 1.0f);
		page.split = page.error * p_scale > threshold * depth;
		if (page.split && request(page.left) && request(page.right)) {
			select_pages(page.left, p_planes, p_view, p_scale, p_ortho);
			select_pages(page.right, p_planes, p_view, p_scale, p_ortho);
			return;
		}
	}
	active.push_back(p_id);
	page.visible_frame = frame;
	triangles += page.triangles;
}

void VirtualMesh3D::_notification(int p_what) {
	if (p_what != NOTIFICATION_INTERNAL_PROCESS) {
		return;
	}
	if (dirty) {
		rebuild();
	}
	if (pages.is_empty()) {
		return;
	}
	frame++;
	uploads = 8;
	triangles = 0;
	Vector<int> previous = active;
	active.clear();
	Camera3D *camera = get_viewport()->get_camera_3d();
	if (is_visible_in_tree() && !camera && request(0)) {
		// An editor viewport can display this world without a scene camera.
		active.push_back(0);
		pages.write[0].visible_frame = frame;
		triangles = pages[0].triangles;
	} else if (camera && is_visible_in_tree() && request(0)) {
		Projection projection = camera->get_camera_projection();
		int scale = get_global_transform().basis.get_scale().abs().max_axis_index();
		float pixels = get_viewport()->get_visible_rect().size.y * 0.5f * Math::abs(projection[1][1]);
		select_pages(0, camera->get_frustum(), camera->get_camera_transform().affine_inverse() * get_global_transform(),
				pixels * get_global_transform().basis.get_scale().abs()[scale], projection.is_orthogonal());
	}
	for (int id : active) {
		pages[id].instance->show();
	}
	for (int id : previous) {
		if (pages[id].visible_frame != frame) {
			pages[id].instance->hide();
		}
	}
	for (int i = 0; i < pages.size(); i++) {
		Page &page = pages.write[i];
		if (page.instance && frame - page.last_use > 45) {
			page.instance->queue_free();
			page.instance = nullptr;
		}
	}
}
