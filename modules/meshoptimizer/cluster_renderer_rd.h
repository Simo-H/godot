#pragma once

#include "core/io/image.h"
#include "core/object/worker_thread_pool.h"
#include "core/io/file_access.h"
#include "scene/resources/mesh.h"
#include "servers/rendering/rendering_device.h"
#include "core/os/thread.h"
#include "core/os/semaphore.h"
#include "virtual_mesh_3d.h"

// Scene preparation runs before initialize(). Only thread-safe shader and pipeline creation runs off the render thread.
class ClusterRendererRD : public RefCounted {
	GDCLASS(ClusterRendererRD, RefCounted);
	struct F4 {
		float x, y, z, w;
		F4() = default;
		F4(Vector3 v, float a) : x(v.x), y(v.y), z(v.z), w(a) {}
	};
	struct Triangle {
		F4 position[3], normal[3], uv[2];
	};
	struct Cluster {
		F4 sphere;
		uint32_t first, count;
		int parent;
		float error;
		uint32_t material, left, right, source;
	};
	struct MaterialData {
		F4 color, emission, offset;
		uint32_t atlas, w, h, reserved;
		F4 axes[3], pbr;
		uint32_t maps[2][4];
	};
	struct Push {
		F4 eye, right, up, forward, light, tint;
		uint32_t clusters, surfaces, frame, mode;
		uint32_t pool_size, base_pages, sun, probe_width;
	};
	struct Pass {
		RID shader, pipeline, bindings;
		Vector<uint8_t> bytecode;
		String variant;
		Vector<RID> inputs;
	};
	struct DiskPage {
		uint64_t offset = 0;
		uint32_t length = 0;
		PackedByteArray raw;
		uint32_t last_used = 0;
		bool cold = false;
		bool prefetched = false;
	};
	struct ReadJob {
		int page;
		uint64_t offset;
		uint32_t length, bytes;
		PackedByteArray result;
	};
	struct Light {
		F4 position, power, direction;
	};
	struct Influence {
		uint32_t index[8];
		float weight[8];
	};
	struct Bone { F4 columns[4]; };
	struct Op { uint32_t code, a, b, c; F4 value; };
	struct Tile { uint32_t slot, fallback; };
	Vector<Influence> influences;
	Vector<Bone> bones;
	struct Track {
		int source = 0;
		bool live = false;
		float expansion = 0, stretch = 1;
	};
	struct Channel {
		uint32_t dst, src, first, count;
		float rate, phase;
	};
	HashMap<int, Track> tracks;
	Vector<Channel> channels;
	Vector<Bone> samples;
	Pass playback, hierarchy, subdivide, tess_schedule, allocation;
	RID mask_buffer, tess_plan, tess_queue;
	uint32_t live_masks = 0;
	struct Rig { int offset, count; float margin; };
	HashMap<int, Rig> rigs;
	Vector<Bone> locals, bindings;
	RID joint_buffer;
	struct Patch {
		int textures[3] = { -1, -1, -1 };
		uint32_t limit = 0, gpu_split = 0;
		uint32_t plan_offset = 0, plan_faces = 0;
		bool plan_build = false;
		Cluster page = {};
		RID control, height, bindings, vertices;
		RID idle_blas, idle_vertices;
		uint32_t idle_count = 0, idle_age = 0;
		bool idle_glass = false;
		uint32_t offset = UINT32_MAX, requested = 0;
		Ref<Image> batch_image;
		Vector<uint8_t> height_snapshot;
		Vector2i image_size;
		Image::Format image_format = Image::FORMAT_MAX;
		uint32_t bytes = 0, height_bytes = 0, active_faces = 0;
		int slot = 0;
		int count = 0;
		float scale = 0, pixels = 0, edge = 0;
		bool changed = false;
		bool has_edges = false;
		bool glass = false, volume = false, stitched = false, blas_glass = false;
	};
	HashMap<int, Patch> patches;
	uint32_t virtual_faces = 0;
	uint32_t control_capacity = 0, cached_faces = 0, cache_hits = 0;
	RID tess_counts, live_faces, live_cache, old_points;
	bool replace_buffers(const Vector<RID> &p_old, const Vector<RID> &p_new, bool p_retain = false);
	uint32_t live_draw_base() const { return capacity + extra_triangles - control_capacity; }
	uint32_t tile_epoch = 0, tile_capacity = 0, tile_slots = 0;
	int static_tiles = 0;
	bool maps_dirty = false;
	struct MapBake {
		Ref<Image> image;
		Ref<FileAccess> file;
		Vector<Tile> staged;
		Vector<int> levels;
		int base = 0, expected_tiles = 0;
		int64_t task = -1;
		bool complete = false;
	};
	struct TileRead {
		Ref<FileAccess> file;
		int index = 0, page = 0;
		PackedByteArray data;
	};
	// A single writer owns the static tile file until registration finishes.
	Thread archive_writer;
	Mutex archive_mutex;
	Semaphore archive_pending;
	Vector<MapBake *> archive_jobs;
	bool archive_failed = false;
	static void bake_archive(void *p_data);
	bool finish_archive();
	Vector<MapBake *> bakes;
	Vector<TileRead> tile_reads;
	Vector<int> tile_bases;
	int64_t tile_task = -1;
	uint32_t read_epoch = 0, baked_maps = 0, discarded_maps = 0, async_batches = 0;
	static void bake_map(void *p_data);
	static void read_tiles(void *p_data);
	void finish_texture_jobs(bool p_wait);
	struct LiveMap {
		ObjectID source;
		int references = 0, count = 0, levels = 0;
		MapBake *pending = nullptr;
		Ref<FileAccess> file;
	};
	HashMap<int, LiveMap> live_maps;
	void drop_maps(int p_id);
	bool sync_maps();
	Vector<uint32_t> ray_offsets;
	uint32_t fixed_faces = 0, live_capacity = 0, live_count = 0, live_resizes = 0;
	int append_source(const Transform3D &p_transform, int p_vertices, bool p_slot);
	bool resize_live_faces(uint32_t p_size);
	uint32_t live_limit = 1000000, split_limit = 8, retain_frames = 0, quiet_frames = 0, idle_tiles = 0;
	uint32_t next_revision = 0, lod_updates = 0, lod_discards = 0, admitted = 0;
	bool plan_valid = false, plan_dirty = true;
	uint32_t plan_frames = 0, plan_builds = 0, plan_reads = 0;
	int64_t plan_epoch = 0;
	Transform3D plan_camera;
	float plan_fov = 0;
	void invalidate_plan() {
		plan_valid = false;
		plan_dirty = true;
		plan_epoch++;
	}
	void detail_feedback(PackedByteArray p_bytes, int64_t p_generation, int64_t p_frame, int64_t p_epoch);
	uint32_t last_detail_frame = 0;
	uint32_t patch_builds = 0;
	uint32_t idle_ray_faces = 0, reused_ray_buffers = 0;
	void release_idle_ray(Patch &p_patch);
	void free_patch(Patch &p_patch);
	RID make_bindings(RID p_shader, const Vector<RID> &p_inputs);
	int volume_count = 0;
	float clip_time = 0;
	int glass_count = 0;
	Vector<int> bone_base, bone_count;
	Vector<Op> program;
	bool dynamic_graph = false;
	Vector<Tile> tiles;
	Vector<int> owners;
	Vector<uint32_t> age, primary_age;
	Ref<FileAccess> tile_file;
	uint32_t tile_uploads = 0, tile_evictions = 0, tick = 0, pool = 0;
	RID tile_table, tile_requests, code_buffer;
	void texture_feedback(PackedByteArray p_bytes, int64_t p_generation);
	void update_tiles();
	Pass skin, temporal, composite, overlay;
	RID depth_sampler;
	Vector<int> clone_pages;
	Vector<uint32_t> copy_first;
	Vector<Cluster> copy_bounds;
	uint32_t pose_triangles = 0, independent_count = 0;
	uint32_t source_count(int p_id) const {
		return (p_id + 1 < starts.size() ? starts[p_id + 1] : uint32_t(leaves.size()) - pose_triangles) - starts[p_id];
	}
	HashMap<int, String> ray_shaders;
	uint32_t shadow_capacity = 4096;
	uint32_t map_ids[32] = {};
	uint32_t last_maps[32] = {};
	Vector<uint8_t> ray_only, full_detail;
	uint32_t extra_triangles = 0, sun_index = 0;
	RID shadow_dispatch, shadow_table, shadow_pool, probes, shadow_changes, world_probes;
	Vector<AABB> caster_bounds;
	Vector3 shadow_eye, shadow_direction[32];
	F4 shadow_positions[32] = {};
	uint32_t animated_copies = 0;
	Vector<F4> posed_bounds;
	uint32_t previous_suns = 0;
	bool world_valid = false;
	bool relight = false, edited_material = false;
	uint32_t card_work[16] = {};
	bool rolling_cards = false;
	uint32_t dynamic_refresh = 0;
	bool shadow_valid = false;
	F4 shadow_updates[65];
	uint32_t dirty_count = 0;
	RID motion, hdr, primary_fb, scene_fb, scene_color, scene_depth, scene_velocity;
	uint32_t draws = 0, map_uploads[2] = {};
	Vector<int> tile_channels;
	bool add_virtual(int p_id, int p_channel, const Ref<Image> &p_image, int p_slots, F4 *r_descriptor = nullptr);
	Push previous = {};
	bool history_valid = false;
	Transform3D static_camera, composite_camera;
	uint32_t projected_frames = 0;
	Vector3 static_light;
	Color static_power;
	float static_fov = 0, static_error = 0;
	uint32_t static_features = 0, steady_frames = 0, stable_cards = 0, reuse_age = 0, reused_frames = 0, reused_visibility = 0, render_calls = 0;
	uint32_t single_pass_frames = 0, visibility_draws = 0;
	bool static_dirty = true;
	Vector<F4> morphs;
	Vector<float> morph_radius;
	RID morph_buffer, animation_queue, dirty_buffer;
	Pass schedule;
	Vector<float> actor_weights;
	Vector<uint32_t> dirty;
	Vector<float> coverage;
	HashMap<int, int> coverage_info;
	int displaced = 0;
	Vector<int> mip_levels;
	uint32_t mip_uploads = 0, highest_mip = 0;
	RID bind_pages, bind_rays, palette;
	bool loaded = false;
	Vector<DiskPage> archive;
	// Shared only during a rigid build. Retain the original packed arrays
	// to keep their storage alive and detect any copy-on-write edits.
	struct MeshCut {
		PackedVector3Array vertices;
		PackedInt32Array indices;
		Vector<VirtualMesh3D::Page> pages;
	};
	HashMap<const Vector3 *, MeshCut> mesh_cuts;
	Vector<ReadJob> reads;
	Ref<FileAccess> backing;
	int64_t task = -1;
	bool disk = false;
	uint64_t archive_bytes = 0;
	uint32_t disk_reads = 0, input_faces = 0;
	static bool valid_triangle(const Triangle &p_triangle, uint32_t p_material, int p_vertices);
	void read_batch();
	void finish_reads();
	struct PageEncoder;
	bool store_page(const Triangle *p_source, uint32_t p_count, bool p_root, PageEncoder &p_encoder);
	Vector<Transform3D> transforms;
	Vector<Vector<int>> remaps;
	Vector<Transform3D> original;
	Vector<int> vertex_counts;
	RID light_buffer;
	Vector<Light> lights;
	// First N registered rigid surfaces own depth and motion. Subsequent
	// surfaces receive indirect lighting over their Forward+ materials.
	int primary_count = 0;
	PackedColorArray scene_sky;
	Vector<Triangle> leaves, proxies;
	Vector<Cluster> pages;
	Vector<MaterialData> materials;
	Vector<uint32_t> starts;
	Vector<RD::AccelerationStructureInstance> instances;
	bool moved = false;
	RID indirect;
	Vector<RID> resources;
	RID triangles, metadata, material_buffer, commands, visible, cache, world, gbuffer, framebuffer, output;
	Pass resolve_plan, shadow_plan, select, raster, lighting, reduce, tiny, match_cards, rank_rays;
	RID resolve_queue, candidates_buffer, occlusion_queue, tile_coverage;
	bool coverage_valid = false;
	bool queued_resolve = false;
	RID raster_pages, requests, pyramid, micro_ids, micro_queue, lighting_queue, lit_blocks, winners, albedo, depth_out;
	Vector<Cluster> table;
	Vector<uint32_t> wanted;
	static constexpr int DEMAND_FRAMES = 8;
	Vector<uint32_t> demand_window;
	uint32_t identical_requests = 0;
	int demand_cursor = 0;
	bool stream_dirty = true, tile_demand_dirty = true;
	uint32_t stream_policy = 0;
	Vector<uint32_t> pixels;
	// Scene-thread only. The rendering thread receives value deltas, never Nodes.
	struct RigidWatch {
		ObjectID node;
		int id = 0;
		Transform3D origin, delta;
		bool visible = true;
		int copy = -1;
		ObjectID source;
		uint64_t revision = 0;
		Transform3D local;
	};
	Vector<RigidWatch> rigid_watch;
	Vector<ObjectID> texture_ids;
	HashMap<ObjectID, int> static_maps[2];
	Vector<Ref<Image>> images;
	uint32_t budget = 100000, capacity = 0, generation = 0, feature_mask = 7;
	uint32_t uploads = 0, evictions = 0, resident = 0;
	void feedback(PackedByteArray p_bytes, int64_t p_generation);
	Vector3 last_eye, predicted_eye;
	bool eye_valid = false, forecast_pending = false;
	uint32_t predicted_reads = 0, prediction_hits = 0, preserved_pages = 0, repacks = 0;
	void forecast_pages(Vector3 p_eye);
	void stream();
	void update_pressure();
	// Additional complete cuts for frequently hit rigid archive surfaces.
	struct RaySlot {
		uint32_t base = 0, faces = 0;
		int owner = -1;
		RID blas;
		RID vertices;
	};
	struct RayBuffers {
		RID vertices, indices;
	};
	Vector<RayBuffers> retired_vertices;
	Vector<uint32_t> cut_sizes, eligible_cuts;
	uint32_t trim_age = 0, ray_migrations = 0;
	RID build_ray_blas(uint32_t p_base, uint32_t p_faces);
	uint32_t ray_allocated = 0, ray_resizes = 0, ray_batch_peak = 0;
	bool resize_ray_pool(uint32_t p_target);
	Vector<RaySlot> ray_slots;
	Vector<Vector<int>> ray_cuts;
	uint32_t ray_budget = 65536, cut_limit = 4096, cut_depth = 3;
	uint32_t upload_batches = 0, skipped_stream_scans = 0;
	Vector<RID> fallback_blas;
	Vector<uint32_t> requested_cuts;
	RID ray_detail, ray_scores, ray_schedule, ray_indices;
	uint32_t ray_resident = 0, ray_faces = 0, ray_peak = 0, ray_peak_faces = 0;
	uint32_t ray_capacity = 0, ray_largest = 0, ray_builds = 0, ray_drops = 0, ray_plans = 0, ray_stamp = 0;
	void ray_feedback(PackedByteArray p_bytes, int64_t p_generation, int64_t p_frame);
	void stream_rays(Vector<uint8_t> &r_keep);
	void switch_ray_cut(int p_source, RID p_blas, uint32_t p_offset);
	uint32_t configured_slots = 0, headroom_mb = 0, heap_budget_mb = 0, transitions = 0;
	bool pressure = false, budget_supported = false, budget_checked = false;
	void draw(const Push &p_view, bool p_first);
	uint32_t frame = 0, width = 0, height = 0, card_texels = 0;
	bool ready = false;
	// The render pump can pick up pool jobs while yielding. Driver compilation
	// must not run there, even when the rest of the worker pool is busy.
	struct PipelineBuild {
		Thread thread;
		SafeFlag complete;
		Vector<uint8_t> bytecode;
		String variant;
		RID shader, pipeline;
		const Pass *target = nullptr;
		RD::FramebufferFormatID format = RD::INVALID_ID;
		static void run(void *p_data);
		void start(const Pass &p_pass);
		void discard();
		~PipelineBuild();
	} lighting_build, card_build, probe_build, static_builds[9];
	Pass card_lighting, probe_lighting;
	bool split_lighting = false;
	Thread visibility_builder;
	SafeFlag visibility_prepared;
	bool visibility_ok = false;
	static void build_visibility(void *p_data);
	bool prepare_visibility();
	bool join_visibility();
	bool packed_visibility = false;
	int startup_phase = 0;
	int allocation_step = 0;
	Vector<RID> startup_blas;
	RID startup_aliases, startup_depth, startup_diffuse, startup_specular;
	bool allocate_scene(Vector2i p_resolution);
	bool allocate_instances();
	bool initialize_pass(int p_phase);
	RID keep(RID p_id);
	bool compile_pass(Pass &p_pass, const char *p_code, const char *p_fragment = nullptr, bool p_orm = false, bool p_normal = false);
	bool setup_pass(Pass &p_pass, const char *p_code, const Vector<RID> &p_inputs, const char *p_fragment = nullptr);
	void compute(const Pass &p_pass, const Push &p_push, uint32_t p_count, bool p_compact = false);

protected:
	static void _bind_methods();

public:
	bool set_ray_geometry(int p_id, const Ref<Image> &p_alpha, float p_opacity, float p_cutoff, const Ref<Image> &p_height, float p_scale);
	bool set_ray_shader(int p_id, const String &p_body);
	bool set_shadow_capacity(int p_pages);
	void set_ray_only(int p_id, bool p_enabled);
	int add_instances(int p_source, const Array &p_transforms);
	RID get_motion() const { return ready ? motion : RID(); }
	bool composite_scene(RID p_color, RID p_depth, RID p_velocity, Vector2i p_size, float p_near, float p_far, Vector2 p_projection_offset = Vector2());
	bool set_virtual_map(int p_id, int p_channel, const Ref<Image> &p_image, int p_slots);
	bool set_morph_weights(int p_id, const PackedFloat32Array &p_weights);
	bool set_morphs(int p_id, const Array &p_positions, const Array &p_normals);
	bool set_graph_value(int p_id, int p_node, Color p_value);
	bool set_graph(int p_id, const Array &p_nodes);
	bool set_virtual_texture(int p_id, const Ref<Image> &p_image, int p_slots);
	bool set_joint_tree(int p_id, const PackedInt32Array &p_parents, const PackedInt32Array &p_indices, const Array &p_inverse, float p_margin);
	bool set_local_pose(int p_id, const Array &p_pose);
	int add_surface_slot(int p_triangles);
	bool reserve_surface(int p_id);
	bool configure_patch(int p_id, bool p_stitched, float p_opacity, Color p_tint, float p_ior, float p_thickness, bool p_volume);
	bool upload_surface(int p_id, const PackedVector3Array &p_vertices, const PackedVector3Array &p_normals, const PackedVector2Array &p_uv, const Ref<Image> &p_height, float p_scale, float p_pixels, const PackedVector3Array &p_edges = PackedVector3Array());
	bool set_ray_volume(int p_id);
	bool set_pose_track(int p_id, const Array &p_frames, float p_rate, float p_phase);
	void set_clip_time(float p_seconds);
	bool set_ray_transmission(int p_id, Color p_tint, float p_ior, float p_thickness);
	bool set_pose(int p_id, const Array &p_pose);
	bool set_skin(int p_id, const PackedInt32Array &p_indices, const PackedFloat32Array &p_weights, int p_bones);
	bool load_archive(const String &p_path);
	bool save_archive(const String &p_path);
	void watch_scene_source(int p_id, Object *p_node, int p_copy, Transform3D p_origin);
	void watch_rigid_instance(int p_id, Object *p_node, Transform3D p_origin, Transform3D p_delta);
	void poll_rigid_instances(uint32_t p_mask, Dictionary p_poses, Dictionary p_visibility);
	bool prepare_static_shaders();
	bool prepare_rigid_lighting(bool p_orm, bool p_normal);
	int add_mesh_arrays(const Array &p_arrays, const Transform3D &p_transform, Color p_color, Color p_emission, float p_roughness);
	int add_mesh(const Ref<Mesh> &p_mesh, const Transform3D &p_transform, Color p_color, Color p_emission, float p_roughness);
	int initialize_step(Vector2i p_resolution);
	bool initialize(Vector2i p_resolution);
	~ClusterRendererRD() { join_visibility(); finish_archive(); finish_reads(); finish_texture_jobs(true); }
	void set_out_of_core(bool p_enabled);
	void set_instance_enabled(int p_id, bool p_enabled);
	void set_instance_transform(int p_id, Transform3D p_transform);
	void deform(int p_id, const PackedVector3Array &p_positions, const PackedVector3Array &p_normals);
	bool configure_scene(const PackedColorArray &p_sky, int p_primary);
	void set_lights(const Array &p_lights);
	void set_surface(int p_id, float p_metallic, float p_specular, float p_clearcoat, float p_normal_scale);
	void set_map(int p_id, int p_channel, const Ref<Image> &p_image);
	void set_texture(int p_id, const Ref<Image> &p_image);
	void set_budget(int p_triangles);
	bool set_ray_stream_budget(int p_total, int p_per_mesh, int p_depth);
	void set_live_budget(int p_triangles, int p_split, int p_retention);
	void set_features(int p_mask) { feature_mask = p_mask & 65535; }
	RID get_depth() const { return ready ? depth_out : RID(); }
	void set_material(int p_id, Color p_color, Color p_emission, float p_roughness);
	void set_offset(int p_id, Vector3 p_offset);
	RID render(Transform3D p_camera, float p_fov, float p_error, Vector3 p_light, Color p_power, int p_mode);
	PackedInt32Array counters();
	void release();
};
