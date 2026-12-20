#pragma once

#include "core/object/class_db.h"
#include "core/io/file_access.h"

#include "scene/3d/mesh_instance_3d.h"

class VirtualMesh3D : public Node3D {
	friend class ClusterRendererRD;
	GDCLASS(VirtualMesh3D, Node3D);

	struct Page {
		AABB bounds;
		Vector<int> indices;
		int triangles = 0;
		uint64_t offset = 0;
		int packed_size = 0;
		int raw_size = 0;
		int left = -1;
		int right = -1;
		float error = 0;
		bool split = false;
		int last_use = -1;
		int visible_frame = -1;
		MeshInstance3D *instance = nullptr;
	};

	Ref<Mesh> source;
	Ref<FileAccess> cache;
	bool disk_paging = false;
	Array compact(const Page &p_page) const;
	bool write_cache();
	Array read_page(const Page &p_page) const;
	Array arrays;
	Vector<Page> pages;
	Vector<float> positions;
	Vector<int> active;
	int frame = 0;
	int uploads = 0;
	int triangles = 0;
	float pixel_error = 1.0f;
	bool dirty = false;
	void source_changed() { dirty = true; }

	int build(const int *p_indices, int p_count);
	void rebuild();
	void build_arrays(const Array &p_arrays);
	bool request(int p_id);
	void select_pages(int p_id, const Vector<Plane> &p_planes, const Transform3D &p_view, float p_scale, bool p_ortho);

protected:
	static void _bind_methods();
	void _notification(int p_what);

public:
	void set_disk_paging(bool p_enabled) { disk_paging = p_enabled; dirty = true; }
	bool is_disk_paging() const { return disk_paging; }
	bool has_page_cache() const { return cache.is_valid(); }
	void set_source_mesh(const Ref<Mesh> &p_mesh);
	Ref<Mesh> get_source_mesh() const { return source; }
	void set_pixel_error(float p_error) { pixel_error = CLAMP(p_error, 0.01f, 100.0f); }
	float get_pixel_error() const { return pixel_error; }
	int get_visible_triangles() const { return triangles; }
	int get_visible_pages() const { return active.size(); }
	int get_page_count() const { return pages.size(); }
	VirtualMesh3D() { set_process_internal(true); }
};
