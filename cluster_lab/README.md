# Godot 4.8 rendering prototype

This branch builds on [Godot 4.8-stable](https://github.com/godotengine/godot/tree/4.8-stable). The engine changes live in the parent source tree. This folder contains the companion samples, build scripts and GPU checks.

## Windows quick start

From the repository root, run the following commands in PowerShell with Visual Studio C++ tools, a Windows SDK and Python installed.

~~~powershell
cd cluster_lab
python -m pip install scons zstandard
.\build-godot.ps1 -Target editor
.\Run-Scene-RTX.cmd
~~~

For the full suite, also run `./build-godot.ps1 -Target runtime` and `./build-managed.ps1`, then `./test-renderer.ps1`. The optional warehouse tests use a local warehouse.glb in this directory. No external model is included.

## Following Godot updates

For a new clone of the fork, add the official remote once with `git remote add upstream https://github.com/godotengine/godot.git`. On the renderer branch, run `git fetch upstream 4.8`, inspect `git log --oneline HEAD..upstream/4.8`, then merge the reviewed fixes with `git merge upstream/4.8`. Rebuild and run the regression suite before pushing. The 4.8 maintenance branch may diverge from the development branch.

## C# and .NET

Use **Open-CSharp-Editor.cmd** to edit the sample, or **Run-CSharp-RTX.cmd** to run it. Both launch the custom .NET editor. Install .NET 10 or place the SDK under cluster_lab/.dotnet. The C# sample in managed-demo/Main.cs uses the generated Godot.ClusterRendererRD API directly. See managed-demo/NuGet.Config for the local package source under ../bin/GodotSharp/Tools/nupkgs. Stock GodotSharp packages with the same version lack these custom bindings. Keep the package cache isolated.

To rebuild, run .\build-managed.ps1 -Python followed by your Python executable path. This builds the Mono editor, generates glue, builds GodotSharp and the editor tools, and compiles the C# sample. It requires .NET 10, SCons, zstandard, Visual Studio C++ tools and NuGet access on first restore. The desktop editor build and in-editor C# execution were tested. Standalone .NET exports and project migration are outside this test.

## Launch the GPU demos

- **Run-Streamed-Rig.cmd** combines disk-backed geometry, eight bone influences, GPU morphs, an emissive texture graph, virtual albedo, normal and ORM mips, motion vectors and temporal lighting. Escape exits.
- **Run-Animation-RTX.cmd** shows a deforming, rotating torus with normal and packed material maps lit by point, spot and directional lights.
- **Run-Disk-Warehouse.cmd** builds a content-addressed archive on the first run and reopens it on later runs. The demo shares a 128-slot albedo pool across surfaces.
- **Run-Scene-RTX.cmd** runs a normal Godot scene with a moving orange Forward+ mesh passing around a clustered blue sphere.
- **Run-Warehouse-RTX.cmd** shows the local warehouse with its UV albedo texture. Space switches detail thresholds.
- **Run-RTX.cmd** runs the sphere lighting lab. Use 1 for full lighting, 2 for direct light and shadows, and 3 for cached indirect light. Escape closes each demo.

These demos use Vulkan inline ray queries. The custom editor includes glTF. The minimal runtime runs the sphere lab. Use the editor for importing assets.

## Add the renderer to a regular scene

1. Open a copy of your project in the custom 4.8 editor. Copy demo/addons/cluster_renderer into the project's addons directory. This custom build and the script are both needed.
2. Attach cluster_layer.gd to a Node3D. Parent the desired MeshInstance3D nodes beneath it or assign its Targets array. Only eligible opaque triangle meshes present at setup are collected. Leave ordinary Forward+ meshes outside that subtree.
3. Assign an OmniLight3D to Key Light, optionally add up to 32 omni, directional or spot lights to Extra Lights, then add a current perspective Camera3D and run. See demo/scene_test.tscn. The script follows camera motion, light changes and mesh transforms. Enable Animate Vertices for GPU skinning and blend shapes, including both on the same surface. Out Of Core supports these animated meshes. Virtual Texture Slots configures the shared tile pool. Pixel Error controls detail and Raster Budget controls the raster triangle pool. The default budget is 100,000, with room always reserved for all root pages.
4. The script temporarily hides original visual layers while the cluster pass is active. Collision nodes are unchanged. It restores the layers on exit or if camera or mesh transforms become unsupported.

Native Composition defaults to enabled. On a single-view perspective Forward+ camera without MSAA, XR or an existing compositor, the bridge attaches a CompositorEffect at POST_SKY. Its callback calls the C++ composite_scene method with the viewport attachments. A depth-tested fullscreen triangle writes linear half-float HDR color, reversed depth and previous-minus-current UV velocity before transparent rendering. The native pass uses the viewport's existing attachments and preserves nearer Forward+ objects. is_native() reports successful submission. Disable Native Composition for the previous depth-writing quad. This fallback reconstructs color from the 8-bit display image.

The bridge remains opt-in. It captures the cluster render size at startup. It falls back to ordinary meshes for singular transforms, orthographic views and unsupported materials. Composition does not populate the earlier depth prepass or normal/roughness buffer. Enable Share Shadows to keep the original casters in Godot shadow maps. Ordinary meshes require explicit registration in Ray Sources to participate in the ray scene. Composition uses standard perspective near and far planes. Jitter, off-center frusta and dynamic view changes can cause alignment errors.

## Shared scenes and large environments

Enable these independently on the cluster layer. The defaults preserve the original rendering path.

- **Ray Sources** keeps selected opaque MeshInstance3D nodes visible in Forward+ while adding their geometry to the ray scene. This lets them block directional light, appear in reflections and feed the surface cache without a second primary draw. Supply low-poly proxies for complex actors. The layer follows transforms and can animate supported skinned sources. **Share Shadows** switches clustered casters to shadows-only while the layer is active and restores their original settings on exit. Ordinary Forward+ receivers keep using Godot lighting. The two renderers do not share a single lighting buffer.
- **Batch Rigid Meshes** groups small single-surface meshes with matching mesh and material resources. Unsubdivided BoxMesh nodes can share a prototype across different sizes. A compute pass tests each copy against the camera and depth hierarchy and writes indices for indirect drawing. Each copy has a separate TLAS transform and shares its prototype BLAS. The direct API takes add_instances(source_id, transforms) after adding and configuring all prototype meshes. Transforms are deltas from the prototype. The return value is the first copy ID, or -1 for an unsupported batch. Use set_instance_transform for subsequent movement. The pool allows 65,535 total pages plus copies and at most two million additional triangle references. Each reference needs 8 bytes for lookup and 48 bytes for previous vertices. Clones use hardware rasterization, share prototype radiance charts and require a single resident page. Save geometry archives before adding copies and reapply transforms after loading.
- **Joint-driven ray proxies** approximate a moving actor with low-poly capsules. Immediately after adding the layer to the tree, before deferred preparation, call `layer.add_ray_segment(skeleton, "UpperArm", "Forearm", 0.06)` for each segment. Use an empty end name for a sphere at the first joint. The optional fifth argument accepts a StandardMaterial3D. The method returns false for missing joints or an invalid radius. The radius uses world units. Layer-zero proxies follow the joint positions while staying out of Forward+ color and shadow draws. They participate in ray queries and invalidate the affected sun pages as rigid objects. They approximate limbs and omit clothing and fine silhouette detail. Keep the skeleton in the scene with stable bone indices for the layer's lifetime.
- **Virtual Sun Shadows** uses up to four directional lights with nonzero direction vectors from Extra Lights. Each gets an independent page table and all share a physical pool. Additional lights, point lights and spotlights use direct ray queries. Visible receivers request pages in four camera-centered orthographic levels. Each level covers 2,048 square texels at 32, 16, 8 or 4 texels per world unit. A GPU page table maps demand into 1,024 physical 16 by 16 tiles. The GPU copies matching depth tiles from the previous frame and traces new or invalidated pages against the shared TLAS. Page-aligned origins allow reprojection across camera movement. Four bilinearly weighted depth comparisons filter shadow edges across tile boundaries with receiver-plane depth correction. Missing taps are ignored and the remaining weights are normalized. If all taps are missing, a direct shadow ray handles the sample. For soft directional shadows, set Light Angular Distance on DirectionalLight3D or supply `angular_size` in degrees in the light dictionary. Zero keeps the four-tap filter. The renderer clamps the angular diameter to 15 degrees. A nine-tap blocker search estimates receiver separation and scales a 16-tap disk up to ten texels. Page pressure can truncate penumbrae and the direct fallback is a hard shadow.

  Moving rigid casters invalidate the projected bounds of their previous and current poses. The cache rebuilds after a sun direction change, a change of the 32-unit light-space depth slab, a CPU deformation, more than 32 combined rigid changes and animated surfaces or a frame with paging disabled. Animated surfaces invalidate their old and new envelopes each frame. These bounds combine the bind box transformed by every bone and include morph displacement. This can invalidate extra pages. Only the previous frame is retained. Two sets of directories and depth tiles use about 4 MiB per renderer.
- **Adaptive Probes** places diffuse radiance samples on an 8 by 8 screen grid. Each valid center uses eight rays, increasing to 24 at depth edges or 32 for high variance. Nearby pixels interpolate compatible samples by position and normal. Rejected samples use the original per-pixel gather. The screen grid is regenerated each frame.
- **World Radiance** enables adaptive probes and a persistent 16 by 8 by 16 world grid with two-unit spacing. The grid moves in whole cells and uses wrapped storage. Newly exposed cells initialize immediately. Each stable frame refreshes 256 cells with 36 rays per cell, storing six directional radiance averages. Screen probes sample up to eight neighboring cells with trilinear weights, normal weighting and ray-tested visibility. The contribution is capped at 45 percent. This single volume can lag fast lighting changes. Outside the volume the renderer uses screen sampling. Direct-only frames reset volume history.
- **Full Animated Rays** keeps all leaf triangles of skinned and morph meshes in the ray scene, including in disk mode. Raster pages can still stream. Add an actor to Ray Sources and enable Animate Vertices to keep its Forward+ draw and update its ray geometry. For unsupported ShaderMaterial sources, set Ray Material Override to a StandardMaterial3D for the opaque ray representation. The original visible shader remains active. Vertex displacement from custom shaders and alpha cutouts are unsupported. Full geometry consumes resident memory and requires rebuilding each animated BLAS every frame. The renderer still limits the ray scene to one million triangles.

Use inspect_frame only for diagnostics because it synchronously reads GPU counters. Read last_stats after the first rendered frame. Indices 41 through 50 contain visible copies, requested shadow pages, shadow-map reads, fallback rays, valid probes, probe rays, refined probes, pixels using probe interpolation, registered copies and prototype BLAS count. Indices 51 and 52 count reused and freshly traced shadow pages. Their sum is capped at 1,024 per frame. Indices 53 through 58 report refreshed world cells, retained cells, screen probes using world radiance, secondary shadow-map samples, soft-filter evaluations and animated ray triangles. The world test moves a ray-only blocker and compares near and wide views over 10,000 instances. The shared scene test checks native depth ordering and retained Forward+ casters.

## Native rendering path

ClusterRendererRD is implemented in ../modules/meshoptimizer/cluster_renderer_rd.cpp and cluster_shaders.h. For direct API use, see demo/rt_lab.gd and demo/asset_lab.gd.

- Before adding any meshes, call set_out_of_core(true) to activate disk streaming. The renderer compresses pages independently into a temporary Zstandard archive during add_mesh. Parent roots stay pinned. A worker reads and decompresses batches of up to 128 pages in response to delayed GPU feedback. Only sibling pairs enter the active raster pool. By default disk mode retains a depth-two ray proxy for each surface. Fine reflections, occlusion and shadows can diverge from the visible mesh. The original source mesh still has to fit in memory during preparation. Godot nodes can retain it for fallback. Use save_archive and load_archive below for reuse across launches. Page transfers still go through CPU memory.
- Call add_mesh for each triangle surface with transform, linear color, emission and roughness. Preserve its returned ID. Optionally use set_texture with an sRGB Image and set_budget with a triangle count. Base-color images share a packed atlas by Image identity. The longest image side is capped at 2,048 pixels. The atlas limit is 16,777,216 pixels. Sampling uses repeating UVs and bilinear filtering.
- On the render thread, initialize the viewport, then call render with a camera transform, vertical FOV, pixel error, light position, power and mode. The color and get_depth RIDs can be displayed through Texture2DRD. Use set_offset for translations and set_material for constant parameters. Detach output textures and call release on the render thread. Reading counters stalls the GPU and is only intended for diagnostics.
- set_instance_transform takes a delta relative to the transform passed to add_mesh. Use current_global * initial_global.affine_inverse(). The delta affects culling, hardware and compute rasterization, shading and ray instances. deform accepts positions and normals in original vertex order for fixed topology in memory mode. It remaps all detail levels, updates bounds, uploads affected triangles and rebuilds the ray structures. Simplification errors still come from the bind pose.
- set_surface controls metallic, specular, clearcoat and normal scale. set_map accepts channel 0 for linear RGB occlusion/roughness/metallic and 1 for tangent-space normal data. Set maps before initialization. Resident normal and ORM maps use nearest sampling, albedo uses bilinear sampling. The scene bridge reads BaseMaterial3D constants, albedo, enabled normal maps and packed ORMMaterial3D textures. The shader uses GGX highlights and a simplified clearcoat lobe. set_lights accepts up to 32 dictionaries alongside the primary point light. Each contains position, linear power, range, direction, type (0 point, 1 directional, 2 spot) and cos_angle. Range zero disables range cutoff. Each contributing light can launch a shadow ray.
- GPU cluster traversal requests detail through a per-page feedback buffer. Asynchronous readback drives CPU uploads from memory. Siblings enter the bounded raster pool together in breadth-first order and the parent provides coverage until they fit. Unrequested pages expire after eight feedback cycles. Compaction can reupload pages. In memory mode the CPU retains geometry and the full-detail ray geometry stays resident. Disk mode uses the smaller ray cut described above.
- Large projected bounds feed a first indirect draw. A five-level hierarchy reduces current-frame depth into 4, 8, 16, 32 and 64 pixel tiles. Clear pixels prevent false occlusion. A second pass rejects conservatively hidden bounds. Triangles with both projected dimensions at most five pixels and clear of the near plane use a compute rasterizer. Atomic inverse-depth selection, a second tie-breaking pass and depth resolve merge tiny triangles with the hardware draw. set_features accepts a bit mask with bit 0 for occlusion and bit 1 for compute rasterization and bit 2 for motion generation and temporal diffuse and reflection filtering. Bits 3 and 4 enable virtual sun shadows and adaptive probes respectively. Bit 5 adds world radiance when bit 4 is active. The default mask is 7. Use 63 for all six render features. Bit 6 is sampled by add_mesh to retain full-detail rays for that surface in disk mode. Set it before adding a mesh and restore the desired mask for subsequent meshes. Passing the old mask of 3 disables the temporal pass.
- Surface cards are per-triangle radiance charts with equal-area square mapping. The charts range from 2Ã—2 up to 16Ã—16 for larger textured triangles, sharing a four-million-texel budget. UV albedo affects direct light, cached bounces and reflection hits. Ray hits use barycentric coordinates to locate the matching chart texel. The first frame lights all charts, then a quarter refresh per frame using two buffers. Twelve diffuse rays per visible pixel feed a plane-aware filter. Reflections use direct hit-point shading and a cached component. The top-level acceleration structure is rebuilt after transform changes.
- Vulkan skips the optional re-spirv optimizer for shaders with acceleration structures. The device allows zero hit-table offsets for inline queries. Pipeline-based callers remain responsible for valid hit shader ranges.

The renderer caps combined in-memory leaf and proxy triangles at one million. Disk mode applies the million-triangle cap to the ray cut and separately to the raster pool. It caps page count at 65,535 and dimensions at 2,048 pixels per axis with at most 4,194,240 pixels total. Driver and memory limits may be lower. The implementation lacks independent hardware-ray residency control, multi-object surface-card placement, arbitrary shader translation and automatic scene-wide lighting registration. Fine edges, lighting noise and delayed cache response remain possible. This is a prototype and does not establish full Unreal Engine parity.

## Reusing geometry and skinning streamed pages

In disk mode call save_archive(path) after all add_mesh and set_skin calls, before initialize. Supply a new filename. On later runs call load_archive(path) on a fresh renderer. The archive contains surface order, initial transforms, hierarchy, compressed triangles, original vertex IDs and any four- or eight-weight skin data. CRG3 stores full ray detail in the high bit of each surface bone count. Old CRG3 archives retain their coarse setting. Earlier readers reject archives with the new flag. Regenerate older archives from the source. Morph targets must be supplied again after loading. Reapply material settings in the same order. The loader reconstructs the pinned roots and the ray cut before requesting fine pages. Use trusted local data with the same engine build and precision. This native cache has no authentication or cross-version compatibility guarantee.

The warehouse launcher stores geometry and a companion file containing scene bounds, material colors and PNG data under user:// using the GLB SHA-256 digest. Only the demo uses that cache policy. The generic scene layer prepares its own geometry each time. A changed GLB gets a new cache key. Old files remain on disk.

Use set_skin(id, indices, weights, bone_count) before initialization with four or eight index and weight entries per original vertex. After initialization send set_pose(id, transforms) on the render thread with mesh-local skin matrices in bind order. The scene bridge builds these matrices from the current global bone poses and inverse binds. Compute shaders read immutable triangles and skin the resident raster cut and the selected ray geometry every frame before rebuilding the animated acceleration structures. The skeleton palette and vertex weights stay resident. Conservative bind-sphere expansion can overestimate visibility. Large bone excursions and changing silhouette detail can expose bind-pose simplification errors.

set_morphs(id, positions, normals) takes arrays of position and normal deltas in original vertex order after set_skin and before initialize. The scene bridge converts normalized targets to deltas and gives morph-only surfaces an identity joint. Each frame call set_morph_weights(id, weights) before set_pose so culling includes the new displacement. The compute shader applies deltas before skinning on both raster and ray geometry. Shape data stays resident across page evictions. Limits are 64 targets per surface, 8 million float4 records for all morphs and 2 million skinned vertices. Animated acceleration structures are rebuilt each frame.

## Virtual material textures and graphs

set_virtual_texture(id, image, slots) accepts a source Image before initialization. All virtual textures share the same 1 to 2,048 physical slots. Reusing the same albedo Image shares its tile set. The renderer generates the full mip chain and writes each level as 64 by 64 RGBA8 tiles to a temporary file. The GPU estimates the texture footprint from triangle UV area and projected area, then trilinearly samples adjacent levels. This isotropic estimate can blur or alias at grazing angles. GPU feedback from visible pixels and reflections drives up to 16 synchronous tile reads per frame. Missing tiles sample the tile average. When the pool is full, tiles requested in the latest feedback stay pinned and other slots are recycled by age. Oversubscribed views can remain blurry. This path requires the source image during setup. Use set_virtual_map(id, channel, image, slots) before initialization for linear ORM on channel 0 and linear tangent-space normal data on channel 1. Both use the shared pool and trilinear mip sampling. The normal shader reconstructs Z from XY. The bridge automatically selects this path when Virtual Texture Slots is positive and falls back to resident set_map if registration fails. Repeated normal, ORM and graph inputs may duplicate tile data. Counters 36 and 37 count ORM and normal uploads. Counters 28 through 31 report tile uploads, replacements, palette size and graph instruction count. Counters 32 and 33 report cumulative non-base mip uploads and the highest mip index uploaded.

Call set_graph(id, nodes) before initialize or set cluster_graph metadata on a BaseMaterial3D in the scene bridge. Supply 1 to 61 dictionaries in dependency order. Registers 0, 1 and 2 contain textured linear albedo with roughness in alpha, UV, and occlusion/roughness/metallic. Node i writes register i+3. Keys a, b and c refer to earlier registers. The shader runs the same graph for direct shading, cached radiance and reflected hits. Scalar outputs use a.x. The supported operations are grouped below.

| Group | Operations |
| --- | --- |
| Sources | constant (Color value), texture (a.xy UV and value.r mip bias), image (independent virtual RGB input), position, normal, view, frame |
| Math | add, subtract, multiply, divide, mix, min, max, abs, power, sin, cos, fract, floor, ceil, clamp, smoothstep, step, sqrt, one_minus, saturate, exp2, sign, atan2, mod, tan, asin, acos, atan, sinh, cosh, tanh, log, exp, round, negate, acosh, asinh, atanh, degrees, inverse_sqrt, log2, radians, reciprocal, roundeven, trunc, fma, compare, select |
| Vectors | dot, cross, normalize, length, distance, reflect, red, green, blue, alpha, combine, offset_uv, mix_vector, refract |
| Outputs | albedo, emission, roughness, metallic, specular, clearcoat, occlusion, normal_scale, normal_map |

For an image node provide keys image (Godot Image), a (UV register), slots (shared capacity, default 128) and linear (true for data). RGB is sampled and alpha is one. set_graph_value(id, node, color) updates a constant by zero-based node index on the render thread and resets temporal history. The graph limit is 61 instructions per surface, drawn from 78 operations.

The VisualShader adapter in demo/addons/cluster_renderer/visual_graph.gd handles a subset of opaque spatial fragment graphs. It translates multiple texture inputs, UV, scalar and vector functions, math, vector channels, reroutes, mix, clamp, smoothstep and selected parameters. Numeric and color parameter changes propagate at runtime. Supported outputs include albedo, metallic, roughness, specular, emission, AO, clearcoat, tangent normal maps and normal depth. See demo/graph_test.gd. Graph structure and texture changes require rebuilding. Numeric conversions are approximate. Unsupported node types, custom shader code, transparency, vertex and light graphs remain on the ordinary renderer.

## Motion and temporal lighting

The temporal shader retains three previous world-space vertices per resident triangle. It checks vertex and material identity at each raster slot, then reconstructs the previous position from current barycentric coordinates. This includes rigid motion, bone deformation, blend shapes and camera movement. A changed triangle after page compaction skips reuse. get_motion() returns an RGBA32F texture. XY is the previous UV minus the current UV. ZW are internal reprojection data. First frames, direct-only frames and disabled temporal filtering output zero velocity.

The diffuse pass compares the reprojected surface and world-space location, clamps history to a 3 by 3 neighborhood and accumulates up to twelve frames. Reflections reuse 75 percent of a clamped previous sample only when the primary reprojection is valid and the reflected primitive is unchanged. Direct lighting remains current. History can still trail rapidly changing shading. Three double-buffered float4 histories plus the motion texture cost 112 bytes per pixel, about 55.4 MiB at 960 by 540, plus 48 bytes per raster triangle for previous vertices. Counters 34 and 35 report diffuse history acceptance and rejection, 38 counts native composite draws and 39 and 40 report matched and mismatched reflected hits.

See demo/residency_test.gd for a two-process archive example that alternates a skinned sphere with a rigid sphere and forces texture replacement. The graph adds green emission to the first sphere.

## Verification on the RTX 3080

Run .\test-renderer.ps1 from cluster_lab. The script checks return codes, expected PASS markers and Godot errors. It refreshes local logs and demo captures. The three warehouse checks run when warehouse.glb is present. All 24 checks passed with NVIDIA driver 572.70.

| Check | Observed result |
| --- | --- |
| Runtime and editor lighting lab | 1,408 raster triangles resident at startup and 33,722 after feedback. The near view selected 17,740 triangles across 68 clusters. 9,256 took the tiny-triangle path and supplied 15,509 pixels. |
| Streaming and visibility | A 24,000-triangle budget peaked at 23,751 resident triangles. The wall hid the sphere, 92 pages expired and the revealed sphere went from 256 triangles to 11,976. Three 640Ã—360 direct-light comparisons against hardware-only rendering found zero pixels differing by over 5/255 on any RGB channel. |
| Surface cards | Two textured panels behind the camera exchanged positions. The receiver's red/blue indirect light switched sides. 2,736 chart texels were allocated. |
| Regular scene | A standard box occluded the clustered sphere and disappeared behind it. The sphere remained clustered while rotating. |
| Warehouse | 70 surfaces, one texture, 75,025 source triangles. With the ground and a 0.75-pixel threshold the selected counts were 49,632 near and 33,985 far. No hierarchy rejections occurred in these warehouse views. |
| Original Forward+ | Disk paging, reload, frustum, orthographic and lighting checks passed. |
| Disk streaming | 25,932 input triangles produced a 1,032-triangle ray proxy. 92 pages loaded, expired, then loaded again. The warehouse with ground retained 53,175 ray triangles from 75,037 inputs. |
| Animation and materials | Deforming the torus changed reflection hits from 252,194 to 274,703 and back. Separate light and material changes affected the image. Restoring both recovered the direct-light reference. |
| Godot rig | A skeleton and a separate morph target moved to the expected screen positions and returned without leaving clustered rendering. |
| C# | The managed project built with zero errors or warnings. The typed C# demo rotated a disk-backed object on the RTX 3080 and recovered the original reflection count. |
| Persistent archive and GPU skinning | A second process loaded two spheres with a two-bone skin on the first. Raster detail increased from 256 to 9,408 triangles. The test logged 186 page reads, 124 geometry evictions, 12 tile uploads and 8 tile replacements. It checked the rendered pose, graph emission and checker contrast after returning to the first sphere. |
| Warehouse reload | Skipped glTF import. The 128-slot cache logged 195 tile uploads and 67 replacements by frame 32. The archive served 274 geometry reads. Tile counts can vary with feedback timing. |
| C# graph | A separate run after regenerating bindings verified a two-node roughness graph and 74,937 / 26,357 / 74,937 reflection hits. |
| Combined scene rig | An eight-influence surface on disk used a VisualShader multiply graph. The eighth bone and normalized morph each contributed 0.8 units of vertical movement. Both meshes remained on the cluster path. |
| Mips and temporal history | The filter scene used a 19-instruction graph. The highest mip increased from 4 to 6. The filter accepted 43,608 static samples and rejected 6,972 when a panel moved away. History reset after a direct-only frame. |
| Streamed ring | The eight-joint morph demo reached mip 6. Reflection hits changed from 254,658 to 272,521 and returned to 254,658. |
| Native composition | A standard box occluded the clustered sphere, passed behind it and returned. The test checks successful native submissions and repeats with a pre-existing world compositor on the fallback path. |
| Graph updates | Two independent texture nodes fed a mix driven by a live float parameter through a square root. The native output changed red to blue and back. |
| Motion and reflections | Horizontal camera and object velocities were +0.011364 and -0.024355 UV. Deforming the streamed ring rejected 55,746 mismatched reflection hits and moving back rejected 37,470. Both linear texture channels uploaded seven tiles each. |
| Shared rigid geometry | Of 10,000 copies, the near view drew 208 and the wide view drew 6,704. The wide view requested 526 shadow pages and refined 1,561 of 1,997 probes. Moving a ray-only blocker increased the center green channel from 0.275 to 0.831. |
| Shadow cache | A stable near view reused 418 of 418 pages. Moving the blocker refreshed 50 pages. A camera shift reused 383 of 423 pages. Changing sun direction refreshed every page. After moving the camera and blocker together, the direct-light RGBA8 output matched a cold render byte for byte. |
| World radiance and directional shadows | A 2.1-unit camera shift refreshed 368 cells and retained 1,680. The stationary view refreshed 256 cells and retained 1,792. A second directional light sampled its own map. A four-map stress case requested 1,648 pages and exercised direct fallback beyond the 1,024-page pool. A seven-degree light changed the direct-light image and triggered 22,155 soft-filter evaluations. |
| Full animated ray geometry | The archive reload kept 9,408 skinned triangles active for rays at a 256-triangle raster cut. A separate ray-only caster test moved the skinned sphere and returned it. The floor green channel changed from 0.188 to 0.827 and back to 0.188. |
| GPU timestamps | The final 960x540 moving sphere test measured 2.390 ms median and 2.942 ms p95 across 240 samples after 60 warmup frames. A separate repeat measured 2.116 ms median and 2.559 ms p95. Both runs were slower than the earlier 1.847 ms median. These timings cover the GPU render pass and exclude initialization, CPU work, disk I/O, presentation and the rest of the frame. |

Logs include rt-test.log, rt-editor.log, stream_test.log, card_test.log, scene_test.log, rt-asset.log, demo.log and rt-benchmark.log. Counters 0, 4â€“7 report selected vertices, selected pages, updated charts and diffuse and specular hits. Counters 8â€“11 report rejected hierarchy nodes, micro triangles, resolved micro pixels and missing child requests. Counters 19â€“23 report chart texels, resident triangles, cumulative uploads, cumulative evictions and capacity. Counters 24–27 report completed page reads, ray triangle count, input triangles and archive bytes. See animation_test.log, rig_test.log, stream_test_extra.log, asset_lab_extra.log, csharp.log and csharp-editor.log for the added tests.

## Original Forward+ demo

Double-click demo/lab.exe. Keep it beside project.godot, lab.tscn and lab.gd. The camera moves automatically. The title shows the current triangle and page counts. G switches the diffuse trace pass, R switches Godot reflections, F switches SDFGI and Escape exits. For editing, run this command from cluster_lab in PowerShell.

```powershell
..\bin\godot.windows.editor.x86_64.exe --editor --path .\demo
```

Use this custom editor for the prototype. The demo runtime is a minimal Windows debug template with GDScript, dummy physics and Vulkan. The editor has the standard native modules. The separate .mono.exe editor and C# launchers include the managed bindings.

## Original CPU geometry path

Add a VirtualMesh3D node, assign a Mesh to source_mesh and set pixel_error. Smaller values retain more triangles. Use one indexed static triangle surface with 3D positions. Normals, tangents, colors, UVs, UV2 and the surface material are carried through. Unindexed triangles are accepted but unshared boundaries can prevent reduction. Skinning, custom vertex channels, multiple surfaces and blend shapes are unsupported.

The meshoptimizer module spatially orders triangles and builds a binary tree with up to 384 triangles per leaf. Parent pages target 256 triangles with locked borders, so the actual count may be higher. A CPU traversal tests frustum bounds and projects meshoptimizer error into pixels with hysteresis. Both children must be resident before replacing a parent. Each node uploads up to eight pages per frame and evicts unused instances after 45 frames. The counters report selected geometry before hardware clipping.

Enable disk_paging to generate a temporary Zstandard cache per node on rebuild. This releases the extra source array references and page indices after encoding. The original Mesh remains resident. Startup, file reads and uploads are synchronous. There is no persistent import cache, shared memory budget, GPU traversal, hierarchical occlusion or specialized rasterizer. Per-page draw calls and CPU work can dominate. Camera-based selection can omit off-screen shadow casters. Test with representative assets before using this in a game.

## Original Forward+ lighting path

Use Forward+ and enable rendering/environment/ssil/hybrid_tracing in project settings. It defaults to false. Enable SSIL on the Environment. Enable SDFGI for world-space indirect lighting and SSR for reflections as in the demo. The new compute branch casts cosine-weighted hemisphere rays against the depth buffer, rejects backfaces and invalid projected hits, samples previous-frame radiance and outputs confidence-weighted light through the existing bilateral filtering and resolve. SSIL radius limits ray length. Hybrid intensity saturates at 1. The old SSIL normal rejection control does not affect this branch.

Misses preserve underlying ambient or probe lighting. Existing Godot SDFGI and SSR provide the fallback lighting and specular effects. There is no per-miss world ray query, dynamic surface-card cache or hardware RT path. Screen edges, disocclusion and rapid movement can cause noise or ghosting. [Godot SDFGI](https://docs.godotengine.org/en/stable/tutorials/3d/global_illumination/using_sdfgi.html) has limited support for changing occluders and emissive surfaces.

Design references include Epic's [Nanite overview](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-virtualized-geometry-in-unreal-engine) and [Lumen technical details](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine). These are independent experiments using Godot and its bundled meshoptimizer.

## Build and verify

Run from this directory with Visual Studio 2022 C++ tools, a Windows SDK, Python 3.12 and SCons. On a fresh machine install them with the first command. Pass -Python followed by a full interpreter path to build-godot.ps1 if needed.

```powershell
python -m pip install --target build-tools scons==4.11.1 zstandard
.\build-godot.ps1 -Target runtime
.\build-godot.ps1 -Target editor
.\demo\lab.console.exe --headless -- --test
.\demo\lab.console.exe --headless -- --test --memory
.\demo\lab.console.exe --rendering-driver vulkan -- --test
```

Look for PASS and exit code 0. GPU tests overwrite demo/hybrid.png and demo/fallback.png. The second capture disables SSIL and keeps SDFGI and SSR. Frames come from different points in the lighting history, so the pixel difference is a smoke check only. The unoptimized build is unsuitable for performance benchmarks.

| Test | Near | Far | Facing away | Reloaded | Orthographic |
| --- | ---: | ---: | ---: | ---: | ---: |
| RTX 3080 Vulkan Forward+ | 25,534 | 2,556 | 0 | 25,534 | 14,332 |
| Headless, disk and memory | 6,908 | 2,044 | 0 | 6,908 | 5,884 |

Both paths built 255 pages. Counts depend on viewport dimensions. See demo.log and editor-test.log. For licenses see ../LICENSE.txt and ../COPYRIGHT.txt.
