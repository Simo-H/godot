#pragma once

namespace ClusterShaders {
static const char *common = R"glsl(
#version 460
vec2 fold_oct(vec2 v) {
	return (1.-abs(v.yx))*mix(vec2(-1.),vec2(1.),greaterThanEqual(v,vec2(0)));
}
// Signed, nonzero integers through 1024 round-trip exactly in RGBA16F.
// The sign selects the probe filter and the magnitude holds a 5+5 bit normal.
float gi_tag(vec3 n,bool probe) {
	n/=max(dot(abs(n),vec3(1)),1.e-7);
	uvec2 xy=uvec2(round(clamp((n.z<0.?fold_oct(n.xy):n.xy)*15.5+15.5,0.,31.)));
	float tag=float(1u+xy.x+(xy.y<<5u));
	return probe ? tag : -tag;
}
vec3 gi_normal(uint code) {
	vec2 xy=vec2(code&31u,(code>>5u)&31u)/15.5-1.;
	vec3 n=vec3(xy,1.-abs(xy.x)-abs(xy.y));
	if(n.z<0.) n.xy=fold_oct(n.xy);
	return normalize(n);
}
uint gi_code(float tag) { return uint(abs(tag))-1u; }
uint block_pixel(uint block_id, uint lane_id, ivec2 extent) {
	// Each complete workgroup shades one 8x8 tile. Odd sizes retain
	// linear groups so partial tiles need no extra storage.
	if(((extent.x|extent.y)&7)!=0) return block_id*64u+lane_id;
	uint stride=uint(extent.x)/8u;
	return (block_id/stride*8u+lane_id/8u)*uint(extent.x)+(block_id%stride)*8u+lane_id%8u;
}
layout(push_constant, std430) uniform View {
	vec4 eye;       // w = focal length in pixels
	vec4 right;     // w = width
	vec4 up;        // w = height
	vec4 forward;   // w = allowed error in pixels
	vec4 light;
	vec4 power;
	uint clusters, surfaces, frame, mode;
	uint pool_size, base_pages, sun, probe_width;
} v;
struct Triangle { vec4 p[3]; vec4 n[3]; vec4 uv[2]; };
struct Material { vec4 color; vec4 emission; vec4 offset; uvec4 tex; vec4 axis[3]; vec4 pbr; uvec4 maps[2]; };
mat3 basis_of(Material m) { return mat3(m.axis[0].xyz,m.axis[1].xyz,m.axis[2].xyz); }
vec3 world_pos(Material m,vec3 p) { return basis_of(m)*p+m.offset.xyz; }
Triangle transform_triangle(Material m,Triangle t) {
	mat3 normal_matrix=transpose(inverse(basis_of(m)));
	for(int j=0;j<3;j++) {
		t.p[j].xyz=world_pos(m,t.p[j].xyz);
		t.n[j].xyz=normal_matrix*t.n[j].xyz;
	}
	return t;
}
vec3 camera(vec3 world) {
	vec3 d = world - v.eye.xyz;
	return vec3(dot(v.right.xyz,d), -dot(v.up.xyz,d), dot(v.forward.xyz,d));
}
vec2 screen_size() { return vec2(v.right.w,v.up.w); }
vec2 project_point(vec3 p) { return p.xy*v.eye.w/p.z+screen_size()*0.5; }
uint tile_index(ivec2 xy,uint level) {
	uint base=0;
	ivec2 size=(ivec2(screen_size())+3)/4;
	for(uint j=0u;j<level;j++) {
		base+=uint(size.x*size.y);
		size=(size+1)/2;
	}
	return base+uint(xy.x+xy.y*size.x);
}
)glsl";

static const char *reduce = R"glsl(
layout(local_size_x=64) in;
layout(binding=0,rgba32f) uniform readonly image2D visibility;
layout(std430,binding=1) buffer Hierarchy { float farthest[]; };
layout(std430,binding=2) readonly buffer Candidates { uint count; } pending;
layout(std430,binding=3) writeonly buffer OcclusionDispatch { uint x,y,z; } dispatch_size;
void main() {
	// No second-pass candidates means no consumer of any pyramid level.
	// Still retire last frame's indirect dispatch before returning.
	if(pending.count==0u) {
		if(v.mode==0u && gl_GlobalInvocationID.x==0u && gl_GlobalInvocationID.y==0u) {
			dispatch_size.x=0u;
			dispatch_size.y=1u;
			dispatch_size.z=1u;
		}
		return;
	}
	int side=4<<int(v.mode);
	ivec2 size=imageSize(visibility);
	ivec2 grid=(size+side-1)/side;
	int i=int(gl_GlobalInvocationID.x+gl_GlobalInvocationID.y*gl_NumWorkGroups.x*64u);
	if (i>=grid.x*grid.y) return;
	ivec2 tile=ivec2(i%grid.x,i/grid.x);
	float depth=0.0;
	if(v.mode==0u) {
		// Publish the compact second pass alongside depth reduction.
		if(i==0) {
			uint rows=max(1u,(pending.count+65534u)/65535u);
			dispatch_size.x=(pending.count+rows-1u)/rows;
			dispatch_size.y=rows;
			dispatch_size.z=1u;
		}
		for(int y=0;y<4;y++) for(int x=0;x<4;x++) {
			ivec2 p=tile*4+ivec2(x,y);
			if(any(greaterThanEqual(p,size))) continue;
			vec4 hit=imageLoad(visibility,p);
			// One hole makes this entire cell unusable as an occluder.
			if(hit.w==0.0) {
				farthest[i]=1e30;
				return;
			}
			depth=max(depth,camera(hit.xyz).z);
		}
	} else {
		for(int y=0;y<2;y++) for(int x=0;x<2;x++) {
			ivec2 p=tile*2+ivec2(x,y);
			if(any(greaterThanEqual(p*(side/2),size))) continue;
			depth=max(depth,farthest[tile_index(p,v.mode-1u)]);
		}
	}
	farthest[tile_index(tile,v.mode)]=depth;
}
)glsl";

static const char *cull = R"glsl(
layout(local_size_x=64) in;
struct Page { vec4 sphere; uint first, count; int parent; float error; uint material,left,right,source; };
layout(std430,binding=0) readonly buffer Tree { Page pages[]; };
layout(std430,binding=1) buffer Draw { uint args[]; };
layout(std430,binding=2) writeonly buffer Visible { uint ids[]; };
layout(std430,binding=3) readonly buffer Objects { Material obj[]; };
layout(std430,binding=4) readonly buffer Geometry { Triangle tri[]; };
layout(std430,binding=5) buffer Feedback { uint wants[]; };
layout(std430,binding=6) readonly buffer Hierarchy { float farthest[]; };
layout(std430,binding=7) writeonly buffer Micro { uint tiny[]; };
layout(std430,binding=8) buffer Tessellation { uint generated[]; };
layout(std430,binding=9) buffer MicroDispatch { uint micro_groups; };
layout(std430,binding=10) buffer Candidates { uint count; uint ids[]; } pending;
bool refine(Page p) {
	float scale=obj[p.material].axis[0].w;
	float near_z=max(0.01,camera(world_pos(obj[p.material],p.sphere.xyz)).z-p.sphere.w*scale);
	return p.left!=0u && p.error*scale*v.eye.w>near_z*v.forward.w;
}
bool available(Page p) {
	return pages[p.left].first!=0xffffffffu && pages[p.right].first!=0xffffffffu;
}
bool hidden(vec3 center,float r) {
	if ((uint(v.light.w)&1u)==0u || center.z-r<=0.05) return false;
	vec2 pixel=project_point(center);
	vec2 radius=(1.0+abs(center.xy)/center.z)*r*v.eye.w/(center.z-r)+1.0;
	ivec2 a=ivec2(clamp(pixel-radius,vec2(0),screen_size()-1.0));
	ivec2 b=ivec2(clamp(pixel+radius,vec2(0),screen_size()-1.0));
	uint level=uint(clamp(floor(log2(max(radius.x,radius.y)/2.0)),0.0,4.0));
	int side=4<<int(level);
	for(int y=a.y/side;y<=b.y/side;y++) for(int x=a.x/side;x<=b.x/side;x++) {
		if(farthest[tile_index(ivec2(x,y),level)]+0.002>=center.z-r) return false;
	}
	return true;
}
bool small(uint id,Material instance_data) {
	vec2 lo=vec2(1e20),hi=-lo;
	for(int j=0;j<3;j++) {
		vec3 p=camera(world_pos(instance_data,tri[id].p[j].xyz));
		if(p.z<=0.05) return false;
		vec2 q=project_point(p);
		lo=min(lo,q);
		hi=max(hi,q);
	}
	return all(lessThanEqual(hi-lo,vec2(5.0)));
}
shared uint draw_page;
void main() {
	uint id=gl_WorkGroupID.x+gl_WorkGroupID.y*gl_NumWorkGroups.x;
	if(v.mode==11u) {
		if(id>=pending.count) return;
		id=pending.ids[id];
	}
	if(id>=v.clusters) return;
	uint lane=gl_LocalInvocationID.x;
	Page page=pages[id];
	Material instance_data=obj[page.material];
	if(id>=v.base_pages && page.right!=0xffffffffu && instance_data.maps[1].w!=0u) page.sphere=pages[page.right].sphere;
	if(id>=v.base_pages && page.error<0.) {
		uint address=page.first*8u;
		uint count=generated[address];
		if(lane==0u && v.mode!=11u) generated[address+3u]=0u;
		if(lane==0u && v.mode!=11u && page.count>0u && instance_data.axis[1].w<=-2. && instance_data.axis[1].w!=-3.) {
			float scale=instance_data.axis[0].w;
			float distance_to_eye=length(world_pos(instance_data,page.sphere.xyz)-v.eye.xyz);
			float demand=-page.error*scale*v.eye.w/max(0.01,distance_to_eye-page.sphere.w*scale);
			float prior=round(sqrt(float(count/page.count)));
			// Retain the current factor within the coarsening dead band.
			float factor=max(ceil(demand),min(prior,ceil(demand/0.85)));
			generated[address+3u]=page.count;
			generated[address+1u]=page.left;
			generated[address+2u]=uint(clamp(factor,1.,float(v.surfaces)));
		}
		if(instance_data.axis[1].w!=-2.) return;
		page.count=count;
		page.source+=uint(instance_data.axis[2].w);
		if(page.count==0u) return;
	} else if(instance_data.axis[1].w<0.) return;
	if(lane==0u) {
		draw_page=0u;
		vec3 local=camera(world_pos(instance_data,page.sphere.xyz));
		float r=page.sphere.w*instance_data.axis[0].w;
		bool needed=true;
		if(v.mode==11u) {
			// The first pass has already checked frustum and ancestor LOD.
			if(hidden(local,r)) {
				atomicAdd(args[8],1u);
				needed=false;
			}
		} else {
			vec2 slope=screen_size()*(0.5/v.eye.w);
			needed=local.z+r>=0.05 && all(lessThanEqual(abs(local.xy),local.z*slope+r*sqrt(1.0+slope*slope)));
			for(int a=page.parent;needed && a>=0;a=pages[a].parent) {
				if(!refine(pages[a])) needed=false;
			}
			if(needed && v.mode==10u && r<=0.36*local.z) {
				pending.ids[atomicAdd(pending.count,1u)]=id;
				needed=false;
			}
		}
		if(needed) {
			if(refine(page)) {
				// Siblings are always resident together. Other groups may
				// concurrently request different pairs in the same word.
				atomicOr(wants[page.left>>5u],1u<<(page.left&31u));
				if(!available(page)) atomicAdd(args[11],2u);
				else needed=false;
			}
			if(needed && page.first!=0xffffffffu) {
				atomicAdd(args[0],page.count*3u);
				atomicAdd(args[4],1u);
				draw_page=1u;
				if(id>=v.base_pages) {
					atomicAdd(args[32],1u);
					if(instance_data.maps[1].w!=0u) atomicAdd(args[54],1u);
				}
			}
		}
	}
	barrier();
	if(draw_page==0u) return;
	for(uint j=lane;j<page.count;j+=64u) {
		uint t=page.first+j;
		if(id>=v.base_pages) {
			ids[atomicAdd(args[v.mode==11u?16:12],3u)/3u]=page.source+j;
		} else if((uint(v.light.w)&2u)!=0u && small(t,instance_data)) {
			// Both culling phases append to the same queue. The physical
			// page pool bounds the dispatch to at most 15625 groups.
			uint index=atomicAdd(args[9],1u);
			tiny[index]=t;
			if((index&63u)==0u) atomicAdd(micro_groups,1u);
		} else {
			ids[atomicAdd(args[v.mode==11u?16:12],3u)/3u]=t;
		}
	}
}
)glsl";

// Turn this frame's per-light demand into three indirect dispatches.
// Keep the command buffer separate from the SSBOs used during shading.
static const char *shadow_plan = R"glsl(
layout(local_size_x=1) in;
layout(std430,binding=0) readonly buffer Table { uint directory[]; };
layout(std430,binding=1) writeonly buffer Dispatch { uint args[]; };
void main() {
	uint total=0u, peak=0u, lights=1u;
	for(uint j=0u;j<32u;j++) {
		uint n=directory[4194304u+j];
		total+=n;
		peak=max(peak,n);
		if(n!=0u) lights=j+1u;
	}
	uint pages=min(total,v.surfaces);
	args[0]=(min(peak,v.surfaces)+63u)/64u;
	args[1]=lights;
	args[2]=1u;
	args[3]=(pages+63u)/64u;
	args[4]=1u;
	args[5]=1u;
	// Four 64-lane groups per 16x16 page. Use 2 or 4 rows when
	// needed so X fits Vulkan's minimum guaranteed dispatch limit.
	uint rows=pages>32767u?4u:(pages>16383u?2u:1u);
	args[6]=pages*4u/rows;
	args[7]=rows;
	args[8]=1u;
}
)glsl";

// Compact both newly covered and retiring tiles. A tile absent for two
// consecutive views needs neither a visibility read nor a depth clear.
static const char *resolve_plan = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) buffer Coverage { uint activity[]; };
layout(std430,binding=1) buffer Dispatch { uint columns, rows, depth; };
shared uint count;
shared uint base;
void main() {
	uint tile=gl_GlobalInvocationID.x;
	if(gl_LocalInvocationIndex==0u) count=0u;
	barrier();
	bool emit=tile<v.surfaces && activity[tile]!=0u;
	uint offset=0u;
	if(emit) offset=atomicAdd(count,1u);
	barrier();
	if(count==0u) return;
	if(gl_LocalInvocationIndex==0u) {
		base=atomicAdd(activity[v.surfaces],count);
		// Allocate only the additional columns required by this batch.
		atomicAdd(columns,(base+count+rows-1u)/rows-(base+rows-1u)/rows);
	}
	barrier();
	if(emit) activity[v.surfaces+1u+base+offset]=tile;
}
)glsl";

static const char *micro = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Geometry { Triangle tri[]; };
layout(std430,binding=1) readonly buffer Objects { Material obj[]; };
layout(std430,binding=2) readonly buffer Micro { uint tiny[]; };
layout(std430,binding=3) buffer Draw { uint args[]; };
#ifdef PACKED_VISIBILITY
layout(std430,binding=4) buffer Winners { uint64_t win[]; };
#else
layout(std430,binding=4) buffer Winners { uvec2 win[]; };
#endif
layout(binding=5,rgba32f) uniform image2D visibility;
layout(binding=6,r32f) uniform writeonly image2D linear_depth;
layout(std430,binding=7) buffer Dispatch { uint groups_x, groups_y, groups_z, probe_groups; };
layout(std430,binding=8) buffer Blocks { uint blocks[]; };
layout(binding=9,rgba8) uniform writeonly image2D background;
layout(std430,binding=10) writeonly buffer ProbeValidity { vec4 probe_data[]; };
layout(std430,binding=11) buffer TileCoverage { uint activity[]; };
shared uint covered;
shared uint touched;
float edge(vec2 a,vec2 b) { return a.x*b.y-a.y*b.x; }
void main() {
	uint group=gl_WorkGroupID.x+gl_WorkGroupID.y*gl_NumWorkGroups.x;
	uint i=group*64u+gl_LocalInvocationIndex;
	ivec2 size=imageSize(visibility);
	if(v.mode==2u || v.mode==3u) {
		uint block_count=(uint(size.x*size.y)+63u)/64u;
		if(v.mode==3u) {
			if(group>=activity[block_count]) return;
			group=activity[block_count+1u+group];
		}
		if(group>=block_count) return;
		bool compact=(uint(v.light.w)&512u)!=0u;
		if(compact) {
			bool sparse=(uint(v.light.w)&65536u)!=0u;
			if(gl_LocalInvocationIndex==0u) {
				covered=0u;
				// Bit 0 comes from either rasterizer. Bit 1 retires last
				// view's depth and probe once when a tile leaves the view.
				if(sparse) {
					touched=activity[group];
					activity[group]=(touched&1u)<<1u;
				}
			}
			barrier();
			i=block_pixel(group,gl_LocalInvocationIndex,size);
			if(sparse && (touched&1u)==0u) {
				if(touched!=0u || (uint(v.light.w)&131072u)!=0u) {
					imageStore(linear_depth,ivec2(i%uint(size.x),i/uint(size.x)),vec4(0));
					if(gl_LocalInvocationIndex==36u) probe_data[3u*group]=vec4(0);
				}
				return;
			}
		}
		bool inside=i<uint(size.x*size.y);
		ivec2 px=ivec2(int(i)%size.x,int(i)/size.x);
		float z=0.;
		if(inside) {
			vec4 old=imageLoad(visibility,px);
			z=old.w==0.0 ? 0.0 : camera(old.xyz).z;
			// Each pixel is visited exactly once. Retire even occluded hits
			// here, avoiding a separate full-screen clear on the next view.
#ifdef PACKED_VISIBILITY
			uvec2 hit=unpackUint2x32(win[i]).yx;
			if(hit.y!=0u) win[i]=uint64_t(0);
#else
			uvec2 hit=win[i];
			if(any(notEqual(hit,uvec2(0)))) win[i]=uvec2(0);
#endif
			if(hit.y!=0u) {
				float d=1.0/uintBitsToFloat(hit.x);
				if(z==0.0 || d<z) {
					vec2 xy=(vec2(px)+0.5-screen_size()*0.5)*d/v.eye.w;
					vec3 p=v.eye.xyz+v.forward.xyz*d+v.right.xyz*xy.x-v.up.xyz*xy.y;
					imageStore(visibility,px,vec4(p,float(hit.y)));
					z=d;
					atomicAdd(args[10],1u);
				}
			}
			imageStore(linear_depth,px,vec4(z));
		}
		if(compact) {
			// One lane per complete 8x8 tile owns the center. Invalidate
			// empty probes so neighboring samples cannot reuse stale light.
			if(gl_LocalInvocationIndex==36u && (uint(v.light.w)&16400u)==16400u && ((size.x|size.y)&7)==0) {
				uint tile=group;
				if(z==0.) probe_data[3u*tile]=vec4(0);
				else {
					uint count=uint(size.x*size.y)/64u;
					uint index=atomicAdd(blocks[count],1u);
					blocks[count+1u+index]=tile;
					if((index&63u)==0u) atomicAdd(probe_groups,1u);
				}
			}
			if(z!=0.) atomicOr(covered,1u);
			else if(inside && (uint(v.light.w)&16384u)==0u) imageStore(background,px,vec4(0.055,0.07,0.105,1));
			barrier();
			if(gl_LocalInvocationIndex==0u && covered!=0u) {
				if(groups_y==1u) blocks[atomicAdd(groups_x,1u)]=group;
				else {
					// One indirect column per four occupied blocks. Keep the
					// exact count after the probe list to reject padded lanes.
					uint idx=atomicAdd(blocks[2u*block_count+1u],1u);
					blocks[idx]=group;
					if((idx&3u)==0u) atomicAdd(groups_x,1u);
				}
			}
		}
		return;
	}
	if(i>=args[9]) return;
	uint id=tiny[i];
	Triangle t=tri[id];
	Material m=obj[uint(t.p[0].w)];
	vec3 a=camera(world_pos(m,t.p[0].xyz)), b=camera(world_pos(m,t.p[1].xyz)), c=camera(world_pos(m,t.p[2].xyz));
	// Quantize to the Vulkan subpixel grid before testing triangle coverage.
	vec2 A=round(project_point(a)*256.0)/256.0;
	vec2 B=round(project_point(b)*256.0)/256.0;
	vec2 C=round(project_point(c)*256.0)/256.0;
	float area=edge(B-A,C-A);
	if(area==0.0) return;
	ivec2 lo=max(ivec2(ceil(min(A,min(B,C))-0.5)),ivec2(0));
	ivec2 hi=min(ivec2(floor(max(A,max(B,C))-0.5)),size-1);
	for(int y=lo.y;y<=hi.y;y++) for(int x=lo.x;x<=hi.x;x++) {
		vec2 q=vec2(x,y)+0.5;
		vec3 weights=vec3(edge(B-q,C-q),edge(C-q,A-q),edge(A-q,B-q))/area;
		if(any(lessThan(weights,vec3(0)))) continue;
		uint depth=floatBitsToUint(dot(weights,1.0/vec3(a.z,b.z,c.z)));
		uint idx=uint(y*size.x+x);
		if(v.mode==0u && (uint(v.light.w)&65536u)!=0u) {
			atomicOr(activity[uint(y/8)*v.probe_width+uint(x/8)],1u);
		}
#ifdef PACKED_VISIBILITY
		// Inverse depths are positive. High bits select nearest, low bits
		// preserve the original highest-triangle-ID tie break at equal depth.
		atomicMax(win[idx],packUint2x32(uvec2(id+1u,depth)));
#else
		if(v.mode==0u) atomicMax(win[idx].x,depth);
		else if(win[idx].x==depth) atomicMax(win[idx].y,id+1u);
#endif
	}
}
)glsl";

static const char *vertex = R"glsl(
layout(std430,binding=0) readonly buffer Geometry { Triangle tri[]; };
layout(std430,binding=1) readonly buffer Visible { uint ids[]; };
layout(std430,binding=2) readonly buffer Objects { Material obj[]; };
layout(std430,binding=3) readonly buffer Aliases { uvec2 refs[]; };
layout(std430,binding=4) readonly buffer Posed { Triangle posed[]; };
layout(std430,binding=5) readonly buffer LiveGeometry { Triangle live_faces[]; };
layout(location=0) out vec3 position;
layout(location=1) flat out uint triangle;
void main() {
	triangle = ids[gl_VertexIndex / 3];
	uvec2 ref;
	uint live_base=refs[0].x;
	if(triangle>=live_base) ref=uvec2((triangle-live_base)|0x40000000u,uint(live_faces[triangle-live_base].p[0].w));
	else if(triangle>=v.pool_size) ref=refs[1u+triangle-v.pool_size];
	else ref=uvec2(triangle,uint(tri[triangle].p[0].w));
	vec3 local;
	if((ref.x&0x80000000u)!=0u) local=posed[ref.x&0x7fffffffu].p[gl_VertexIndex%3].xyz;
	else if((ref.x&0x40000000u)!=0u) local=live_faces[triangle-live_base].p[gl_VertexIndex%3].xyz;
	else local=tri[ref.x].p[gl_VertexIndex%3].xyz;
	position=world_pos(obj[ref.y],local);
	vec3 p = camera(position);
	gl_Position = vec4(2.0*v.eye.w*p.xy / vec2(v.right.w,v.up.w),0.05,p.z);
}
)glsl";

static const char *fragment = R"glsl(
layout(location=0) in vec3 position;
layout(location=1) flat in uint triangle;
layout(location=0) out vec4 surface;
layout(early_fragment_tests) in;
layout(std430,binding=6) buffer TileCoverage { uint activity[]; };
void main() {
	if((uint(v.light.w)&65536u)!=0u) {
		uvec2 tile=uvec2(gl_FragCoord.xy)/8u;
		atomicOr(activity[tile.y*v.probe_width+tile.x],1u);
	}
	surface=vec4(position,float(triangle+1u));
}
)glsl";

// Append only blocks containing changed actors. Keep indirect
// arguments separate from the storage buffer read by the skin shader.
static const char *hierarchy = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Local { mat4 joint[]; };
layout(std430,binding=1) readonly buffer Bind { mat4 bind_data[]; };
layout(std430,binding=2) writeonly buffer Palette { mat4 bone[]; };
void main() {
	uint i=gl_GlobalInvocationID.x;
	if(i>=v.base_pages) return;
	mat4 world=bind_data[2u*i];
	int parent=int(world[3].w)-1;
	if(parent<0) return;
	world[3].w=1.;
	mat4 result=bind_data[2u*i+1u];
	while(parent>=0) {
		mat4 local=joint[parent];
		parent=int(local[3].w);
		local[3].w=1.;
		result=local*result;
	}
	bone[i]=world*result;
}
)glsl";

// Allocate in stable slot order. Each tile scans in parallel. When a tile
// overflows the refinement budget, preserve the base mesh and spend only
// the available whole split levels. Outputs also form the next BLAS plan.
static const char *allocation = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) buffer Feedback { uint data[]; };
shared uint scan[64];
shared uint cursor, remaining;
uint count_for(uint addr,uint extra) {
	uint base=data[addr+3u];
	if(base==0u) return 0u;
	uint cap=data[addr+4u];
	uint per_face=min(cap & 0xffffffu,base+extra)/base;
	uint side=min(data[addr+2u],uint(sqrt(float(per_face))));
	if((cap&0x40000000u)!=0u) side=1u;
	return base*(side*side-(((cap&0x80000000u)!=0u)?side-1u:0u));
}
void commit_range(uint addr,uint offset,uint count) {
	data[addr+5u]=offset;
	data[addr+6u]=count;
	data[addr+7u]=uint(count!=data[addr]);
}
void main() {
	uint lane=gl_LocalInvocationIndex;
	if(lane==0u) { cursor=0u; remaining=v.base_pages; }
	barrier();
	for(uint start=0u;start<v.surfaces;start+=64u) {
		uint addr=8u*(start+lane);
		bool valid=start+lane<v.surfaces;
		uint base=valid?data[addr+3u]:0u;
		uint count=valid?count_for(addr,remaining):0u;
		scan[lane]=count;
		barrier();
		for(uint stride=1u;stride<64u;stride*=2u) {
			uint addend=lane>=stride?scan[lane-stride]:0u;
			barrier();
			scan[lane]+=addend;
			barrier();
		}
		uint offset=cursor+scan[lane]-count;
		uint total=scan[63];
		barrier();
		scan[lane]=base;
		barrier();
		for(uint span=32u;span!=0u;span/=2u) {
			if(lane<span) scan[lane]+=scan[lane+span];
			barrier();
		}
		bool fits=total-scan[0]<=remaining;
		barrier();
		if(fits) {
			if(valid) commit_range(addr,offset,count);
			if(lane==0u) { cursor+=total; remaining-=total-scan[0]; }
		} else if(lane==0u) {
			for(uint k=0u;k<min(64u,v.surfaces-start);k++) {
				uint at=8u*(start+k);
				uint n=count_for(at,remaining);
				commit_range(at,cursor,n);
				cursor+=n;
				remaining-=n-data[at+3u];
			}
		}
		barrier();
	}
}
)glsl";

static const char *tess_schedule = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Jobs { uvec4 jobs[]; };
layout(std430,binding=1) writeonly buffer Dispatch { uint commands[]; };
void main() {
	uint i=gl_GlobalInvocationID.x;
	if(i>=v.surfaces) return;
	uvec4 job=jobs[i];
	uint side=job.z;
	uint faces=job.y*(side*side-job.w*(side-1u));
	uint pos=job.x*3u;
	commands[pos]=(faces+63u)/64u;
	commands[pos+1u]=1u;
	commands[pos+2u]=1u;
}
)glsl";

static const char *subdivide = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer InputFaces { Triangle control[]; };
layout(std430,binding=1) readonly buffer Field { float elevation[]; };
layout(std430,binding=2) buffer Faces { Triangle faces[]; };
layout(std430,binding=3) writeonly buffer Vertices { vec4 points[]; };
layout(std430,binding=4) writeonly buffer Stats { uint sizes[]; };
layout(std430,binding=5) writeonly buffer LiveCards { vec4 cards[]; };
void main() {
	uint i=gl_GlobalInvocationID.x;
	if(i>=v.surfaces) return;
	uint factor=v.surfaces/v.base_pages;
	if(i==0u) sizes[8u*v.mode]=factor*v.base_pages;
	uint dst=v.clusters+i;
	// Invalidate both banks when an output range moves or changes owner.
	for(uint j=0u;j<8u;j++) cards[dst*8u+j]=vec4(0.);
	Triangle t=control[min(i/factor,v.base_pages-1u)];
	// Row r contains 2*r+1 microtriangles and starts at r*r.
	// Build integer barycentrics first so neighboring faces agree on edges.
	uint local=i%factor;
	int side=int(round(sqrt(float(factor))));
	// An anchored patch never introduces edge vertices. Its inner
	// triangular grid joins each original edge with a fan. Neighboring
	// patches can therefore change resolution independently, even across
	// duplicated UVs and hard normals. Each corner has one shared offset.
	bool anchored=v.sun!=0u;
	int grid=anchored ? max(0,side-2) : side;
	ivec3 a,b,c;
	if(anchored && side==1) {
		a=ivec3(1,0,0); b=ivec3(0,1,0); c=ivec3(0,0,1);
	} else if(anchored && int(local)>=grid*grid) {
		int strip=int(local)-grid*grid;
		int edge=strip/(grid+1), segment=strip%(grid+1);
		int next=(edge+1)%3;
		side+=1;
		a=ivec3(0); a[edge]=side;
		b=ivec3(1); c=ivec3(1);
		if(segment==0) {
			b=ivec3(0); b[next]=side;
			c[next]+=grid;
		} else {
			b[edge]+=segment-1; b[next]+=grid-segment+1;
			c[edge]+=segment; c[next]+=grid-segment;
		}
	} else {
		int row=int(floor(sqrt(float(local))));
		int part=int(local)-row*row, col=part/2;
		a=ivec3(grid-row,row-col,col);
		if(anchored) { a+=ivec3(1); side+=1; }
		b=a+ivec3(-1,1,0); c=a+ivec3(-1,0,1);
		if((part&1)!=0) {
			b=c;
			c=a+ivec3(0,-1,1);
		}
	}
	Triangle result;
	result.uv[1]=vec4(0.,0.,float(dst*4u),2.);
	for(int j=0;j<3;j++) {
		vec3 w=vec3(j==0?a:(j==1?b:c))/float(side);
		vec2 uv=t.uv[0].xy*w.x+t.uv[0].zw*w.y+t.uv[1].xy*w.z;
		vec3 pos=t.p[0].xyz*w.x+t.p[1].xyz*w.y+t.p[2].xyz*w.z;
		vec3 n=t.n[0].xyz*w.x+t.n[1].xyz*w.y+t.n[2].xyz*w.z;
		n=dot(n,n)>1e-10?normalize(n):vec3(0,1,0);
		uvec2 tex=uvec2(fract(uv)*256.);
		if(anchored && any(equal(w,vec3(0.)))) {
			if(v.pool_size!=0u) {
				Triangle edge=control[v.base_pages+i/factor];
				pos+=edge.p[0].xyz*w.x+edge.p[1].xyz*w.y+edge.p[2].xyz*w.z;
			}
		} else if(v.eye.x!=0.) {
			pos+=n*v.eye.x*elevation[tex.y*256u+tex.x];
		}
		result.p[j]=vec4(pos,t.p[0].w);
		result.n[j]=vec4(n,0);
		if(j==0) result.uv[0].xy=uv;
		if(j==1) result.uv[0].zw=uv;
		if(j==2) result.uv[1].xy=uv;
		if(v.frame!=0u) points[3u*i+uint(j)]=result.p[j];
	}
	faces[dst]=result;
}
)glsl";

static const char *playback = R"glsl(
layout(local_size_x=64) in;
struct Channel { uint dst, src, first, count; float rate, phase; };
layout(std430,binding=0) buffer Palette { mat4 bone[]; };
layout(std430,binding=1) buffer Samples { mat4 key[]; };
layout(std430,binding=2) readonly buffer Channels { Channel channel[]; };
void main() {
	uint id=gl_GlobalInvocationID.x;
	if(id>=v.base_pages) return;
	Channel c=channel[id];
	float cursor;
	if(c.src!=0xffffffffu) {
		uint head=v.frame%c.count;
		key[c.first+head]=bone[c.src];
		cursor=float(head)-min(float(v.frame),c.phase);
	} else {
		cursor=v.eye.w*c.rate+c.phase;
	}
	float pos=mod(cursor,float(c.count));
	uint lo=uint(floor(pos))%c.count;
	uint hi=(lo+1u)%c.count;
	float blend=fract(pos);
	bone[c.dst]=key[c.first+lo]*(1.-blend)+key[c.first+hi]*blend;
}
)glsl";

static const char *schedule = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Rays { Triangle ray[]; };
layout(std430,binding=1) readonly buffer Updates { uint dirty[]; };
layout(std430,binding=2) buffer Arguments { uint count; };
layout(std430,binding=3) writeonly buffer Queue { uint jobs[]; };
shared uint needed;
void main() {
	uint i=gl_GlobalInvocationID.x;
	if(gl_LocalInvocationIndex==0u) needed=0u;
	barrier();
	if(i<v.surfaces && dirty[uint(ray[i].p[0].w)]!=0u) atomicOr(needed,1u);
	barrier();
	if(gl_LocalInvocationIndex==0u && needed!=0u) {
		uint slot=atomicAdd(count,1u);
		jobs[slot]=gl_WorkGroupID.x;
	}
}
)glsl";

static const char *skin = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer BindPages { Triangle page[]; };
layout(std430,binding=1) readonly buffer BindRays { Triangle ray[]; };
layout(std430,binding=2) writeonly buffer Pages { Triangle posed[]; };
layout(std430,binding=3) writeonly buffer Rays { Triangle surfaces[]; };
layout(std430,binding=4) readonly buffer Materials { Material mat[]; };
struct Influence { uvec4 indices[2]; vec4 weights[2]; };
layout(std430,binding=5) readonly buffer Weights { Influence influence[]; };
layout(std430,binding=6) readonly buffer Palette { mat4 bone[]; };
layout(std430,binding=7) readonly buffer Shapes { vec4 shapes[]; };
layout(std430,binding=8) readonly buffer MorphWeights { float weights_by_actor[]; };
layout(std430,binding=9) readonly buffer Queue { uint jobs[]; };
Triangle deform(Triangle t) {
	uint morph=uint(mat[uint(t.p[0].w)].offset.w);
	uint base=mat[uint(t.p[0].w)].maps[1].w;
	uint delta=uint(max(0.,-mat[uint(t.p[0].w)].axis[2].w));
	if(base!=0u) for(int j=0;j<3;j++) {
		Influence inf=influence[base-1u+uint(t.n[j].w)];
		mat4 blend=mat4(0);
		if(morph!=0u) {
			uvec2 desc=uvec2(shapes[morph-1u].xy);
			for(uint h=0u;h<desc.y;h++) {
				uint block=morph+h*(2u*desc.x+1u);
				float w=weights_by_actor[64u*uint(t.p[0].w)+h];
				if(w!=0.) {
					uint idx=block+1u+2u*uint(t.n[j].w);
					t.p[j].xyz+=w*shapes[idx].xyz;
					t.n[j].xyz+=w*shapes[idx+1u].xyz;
				}
			}
		}
		for(int l=0;l<2;l++) for(int k=0;k<4;k++) blend+=inf.weights[l][k]*bone[inf.indices[l][k]+delta];
		t.p[j].xyz=(blend*vec4(t.p[j].xyz,1)).xyz;
		mat3 b=mat3(blend);
		if(abs(determinant(b))>1e-8) t.n[j].xyz=normalize(transpose(inverse(b))*t.n[j].xyz);
	}
	return t;
}
void main() {
	uint i=gl_GlobalInvocationID.x;
	if(v.mode==0u) {
		if(i<v.clusters) posed[i]=deform(page[i]);
		return;
	}
	i=jobs[gl_WorkGroupID.x]*64u+gl_LocalInvocationIndex;
	// A scheduled group may straddle the boundary between an actor and
	// a cached patch. Never overwrite an unskinned neighbor.
	if(i<v.surfaces && mat[uint(ray[i].p[0].w)].maps[1].w!=0u) {
		Triangle t=deform(ray[i]);
		surfaces[i]=t;
	}
}
)glsl";

static const char *fullscreen = R"glsl(
void main() {
	vec2 corner=vec2((gl_VertexIndex<<1)&2,gl_VertexIndex&2);
	gl_Position=vec4(corner*2.-1.,0.,1.);
}
)glsl";
static const char *merge = R"glsl(
layout(binding=0,rgba16f) uniform readonly image2D hdr;
layout(binding=1,r32f) uniform readonly image2D linear_depth;
layout(binding=2,rgba32f) uniform readonly image2D velocity;
layout(location=0) out vec4 color;
layout(location=1) out vec2 speed;
void main() {
	ivec2 p=ivec2(gl_FragCoord.xy*vec2(imageSize(hdr))/v.eye.xy);
	float z=imageLoad(linear_depth,p).x;
	if(z<v.eye.z || z>=v.eye.w) discard;
	gl_FragDepth=v.eye.z*(v.eye.w-z)/(z*(v.eye.w-v.eye.z));
	color=imageLoad(hdr,p);
	if(color.a==0.) discard;
	speed=imageLoad(velocity,p).xy;
}
)glsl";

// Forward+ owns the opaque material, direct light, depth and motion.
static const char *add_indirect = R"glsl(
layout(binding=0,rgba16f) uniform readonly image2D hdr;
layout(binding=1) uniform sampler2D linear_depth;
layout(binding=2) uniform sampler2D scene_depth;
layout(location=0) out vec4 color;
void main() {
	vec2 size=vec2(imageSize(hdr));
	vec2 sample_point=gl_FragCoord.xy*size/v.eye.xy;
	float d=texelFetch(scene_depth,ivec2(gl_FragCoord.xy),0).r;
	float scene_z=v.eye.z*v.eye.w/(v.eye.z+d*(v.eye.w-v.eye.z));
	if(v.mode==0u) {
		ivec2 p=ivec2(sample_point);
		float z=texelFetch(linear_depth,p,0).x;
		if(d<=0. || z<v.eye.z || abs(scene_z-z)>max(0.002,0.0001*z)) discard;
		vec4 sample_color=imageLoad(hdr,p);
		if(sample_color.a>0.) discard;
		color=sample_color;
		return;
	}
	vec2 xy=(sample_point+(v.power.xy-1.)*size*0.5)*vec2(1.,-1.)/v.right.w;
	vec3 q=mat3(v.right.xyz,v.up.xyz,v.forward.xyz)*vec3(xy,-1.)*scene_z+v.light.xyz;
	float z=-q.z;
	vec2 uv=q.xy*vec2(1.,-1.)*(v.right.w/max(z,0.0001))+size*0.5-0.5;
	// Estimate surface slope from the live depth before testing taps.
	vec2 slope=clamp(vec2(dFdx(z),dFdy(z))*v.eye.xy/size,vec2(-3.*z/v.right.w),vec2(3.*z/v.right.w));
	if(d<=0. || z<v.eye.z || z>v.eye.w) discard;
	// Gather at the center of the 2x2 footprint. GLSL returns BL, BR, TR, TL.
	vec4 depths=textureGather(linear_depth,(floor(uv)+1.)/size).wzxy;
	if(all(lessThanEqual(depths,vec4(0)))) discard;
	vec4 sum=vec4(0);
	for(int k=0;k<4;k++) {
		ivec2 p=ivec2(floor(uv))+ivec2(k&1,k>>1);
		if(any(lessThan(p,ivec2(0))) || any(greaterThanEqual(p,ivec2(size)))) continue;
		vec2 delta=vec2(p)-uv;
		float depth=depths[k];
		if(depth<=0. || abs(depth-z-dot(slope,delta))>max(0.002,0.35*z/v.right.w)) continue;
		vec2 w=1.-abs(delta);
		vec4 sample_color=imageLoad(hdr,p);
		if(sample_color.a>0.) continue;
		sum+=vec4(sample_color.rgb,1.)*(w.x*w.y);
	}
	if(sum.w<0.01) discard;
	color=vec4(sum.rgb/sum.w,0.);
}
)glsl";

// Reconstruct the previous pose at current barycentric coordinates.
static const char *temporal = R"glsl(
layout(local_size_x=64) in;
layout(binding=0,rgba32f) uniform readonly image2D visibility;
layout(binding=1,rgba16f) uniform image2D diffuse;
layout(std430,binding=2) buffer Positions { vec2 depth_key[]; };
layout(std430,binding=3) buffer Samples { uvec2 samples[]; };
uvec2 encode_sample(vec3 rgb,float age,uint normal_code) {
	uint meta=(normal_code<<16u)|(uint(age)<<28u);
	return uvec2(packHalf2x16(rgb.rg),packHalf2x16(vec2(rgb.b,0.))|meta);
}
vec4 decode_sample(uvec2 encoded) {
	return vec4(unpackHalf2x16(encoded.x),unpackHalf2x16(encoded.y).x,float(encoded.y>>28u));
}
layout(std430,binding=4) readonly buffer Pages { Triangle pages[]; };
layout(std430,binding=5) buffer Stats { uint counts[]; };
void record_stat(int index,uint amount) {
	if((uint(v.light.w)&512u)==0u) atomicAdd(counts[index],amount);
}
layout(std430,binding=6) readonly buffer Objects { Material objects[]; };
layout(std430,binding=7) buffer LastFrame { vec4 points[]; };
layout(binding=8,rgba32f) uniform writeonly image2D velocity;
layout(std430,binding=9) readonly buffer Aliases { uvec2 refs[]; };
layout(std430,binding=10) readonly buffer Posed { Triangle posed[]; };
layout(std430,binding=11) readonly buffer LiveGeometry { Triangle live_faces[]; };
layout(std430,binding=12) readonly buffer Blocks { uint blocks[]; };
uint occupied_block(ivec2 size) {
	uint group=gl_WorkGroupID.x+gl_WorkGroupID.y*gl_NumWorkGroups.x;
	if(gl_NumWorkGroups.y>1u) {
		uint count=(uint(size.x*size.y)+63u)/64u;
		if(group>=blocks[2u*count+1u]) return 0xffffffffu;
	}
	return blocks[group];
}
Triangle resolve(uint idx) {
	if(idx<v.pool_size) return pages[idx];
	uint live_base=refs[0].x;
	if(idx>=live_base) return live_faces[idx-live_base];
	uvec2 ref=refs[1u+idx-v.pool_size];
	Triangle t;
	if((ref.x&0x80000000u)!=0u) t=posed[ref.x&0x7fffffffu];
	else t=pages[ref.x];
	t.p[0].w=float(ref.y);
	return t;
}
void main() {
	uint id=gl_GlobalInvocationID.x+gl_GlobalInvocationID.y*gl_NumWorkGroups.x*64u;
	if(v.mode==3u) {
		if(id>=v.clusters) id+=v.pool_size-v.clusters;
		if(id>=v.pool_size+v.base_pages) return;
		Triangle t=resolve(id);
		Material m=objects[uint(t.p[0].w)];
		for(uint k=0u;k<3u;k++)
			points[id*3u+k]=vec4(world_pos(m,t.p[k].xyz),uintBitsToFloat(uint(t.n[k].w)^(uint(t.p[0].w)*2654435761u)));
		return;
	}
	ivec2 size=imageSize(visibility);
	uint total=uint(size.x*size.y);
	bool sparse_history=(uint(v.light.w)&16896u)==16896u;
	if(v.mode<=1u && v.base_pages!=0u) {
		uint tile=occupied_block(size);
		if(tile==0xffffffffu) return;
		id=block_pixel(tile,gl_LocalInvocationIndex,size);
	}
	if(id>=total) return;
	ivec2 p=ivec2(id%uint(size.x),id/uint(size.x));
	uint dst=id+(v.frame&1u)*total;
	vec4 g=imageLoad(visibility,p);
	if(v.mode==2u) {
		// Every previous-frame read finished in the prior dispatch.
		depth_key[id]=g.w<0.5 ? vec2(0) : vec2(camera(g.xyz).z,resolve(uint(g.w)-1u).p[0].w+1.);
		if(g.w<0.5) {
			imageStore(velocity,p,vec4(0));
			return;
		}
		// Preserve the probe interpolation tag independently of history age.
		imageStore(diffuse,p,vec4(decode_sample(samples[dst]).rgb,imageLoad(diffuse,p).a));
		return;
	}
	if(v.mode!=4u && g.w<0.5) return;
	imageStore(velocity,p,vec4(0));
	if(v.mode==4u) return;
	float key=resolve(uint(g.w)-1u).p[0].w+1.;
	vec4 current=imageLoad(diffuse,p);
	vec3 color=current.rgb;
	uint normal_code=gi_code(current.a);
	samples[dst]=encode_sample(color,1.,normal_code);
	if(v.mode==0u) return;
	vec3 before=g.xyz;
	if(v.base_pages!=2u) {
		uint index=uint(g.w)-1u;
		Triangle t=resolve(index);
		Material m=objects[uint(key-1.)];
		vec3 a=world_pos(m,t.p[0].xyz);
		vec3 e=world_pos(m,t.p[1].xyz)-a, f=world_pos(m,t.p[2].xyz)-a;
		vec3 normal=cross(e,f), rel=g.xyz-a;
		vec2 b=vec2(dot(cross(rel,f),normal),dot(cross(e,rel),normal))/max(1e-24,dot(normal,normal));
		vec3 weights=vec3(1.-b.x-b.y,b);
		before=vec3(0);
		if(index<v.pool_size && index>=v.surfaces) return;
		for(uint k=0u;k<3u;k++) {
			vec4 prior=points[index*3u+k];
			if(floatBitsToUint(prior.w)!=(uint(t.n[k].w)^(uint(key-1.)*2654435761u))) return;
			before+=weights[k]*prior.xyz;
		}
	}
	vec3 q=camera(before);
	if(q.z<=0.05) return;
	vec2 uv=project_point(q);
	vec2 speed=(uv-vec2(p)-0.5)/vec2(size);
	imageStore(velocity,p,vec4(speed,0,0));
	if(any(lessThan(uv,vec2(0))) || any(greaterThanEqual(uv,vec2(size)))) return;
	uint src=uint(uv.x)+uint(uv.y)*uint(size.x)+(1u-(v.frame&1u))*total;
	if(sparse_history) {
		uvec2 xy=uvec2(uv);
		uint tile=((size.x|size.y)&7)==0 ? (xy.y/8u)*(uint(size.x)/8u)+xy.x/8u : (xy.y*uint(size.x)+xy.x)/64u;
		uint last=v.frame-1u;
		if(depth_key[total+tile]!=vec2(float(last&65535u),float(last>>16u)+1.)) return;
	}
	vec2 old=depth_key[uint(uv.x)+uint(uv.y)*uint(size.x)];
	vec2 xy=(floor(uv)+0.5-screen_size()*0.5)*(old.x/v.eye.w);
	if(old.y!=key || distance(vec3(xy,old.x),q)>max(0.001,1.8*q.z/v.eye.w)) {
		record_stat(29,1u);
		return;
	}
	// Depth and instance identity alone cannot distinguish a crease or
	// a rotating surface. A rejected link also retraces its reflection.
	uvec2 previous_sample=samples[src];
	vec3 surface_normal=gi_normal(normal_code);
	float alignment=dot(surface_normal,gi_normal(previous_sample.y>>16u));
	if(alignment<0.95) {
		record_stat(29,1u);
		return;
	}
	if(alignment>=0.985) imageStore(velocity,p,vec4(speed,float(src+1u),1.));
	vec3 lo=color,hi=color;
	for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
		ivec2 r=clamp(p+ivec2(x,y),ivec2(0),size-1);
		vec4 neighbor=imageLoad(visibility,r);
		if(neighbor.w<0.5 || distance(neighbor.xyz,g.xyz)>4.*q.z/v.eye.w) continue;
		vec4 nearby=imageLoad(diffuse,r);
		if(dot(surface_normal,gi_normal(gi_code(nearby.a)))<0.9) continue;
		vec3 c=nearby.rgb;
		lo=min(c,lo);
		hi=max(c,hi);
	}
	vec4 h=decode_sample(previous_sample);
	float n=(uint(v.light.w)&262144u)!=0u?1.:min((uint(v.light.w)&1048576u)!=0u?3.:12.,h.a+1.);
	samples[dst]=encode_sample(mix(clamp(h.rgb,lo,hi),color,1./n),n,normal_code);
	record_stat(28,1u);
}
)glsl";

// Reduce 256 requests per group. Only winners can survive the next round.
// Layout: owners, triangle offsets, per-source sizes, two banks of (rank, ID).
static const char *rank_rays = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) buffer Demand { uint score[]; };
layout(std430,binding=1) buffer Schedule { uint schedule[]; };
shared uvec2 ranks[256];
shared uint prior[64], retained[64], incoming[64], bases[64], lengths[64];
shared uvec2 gaps[65];
shared uint following[65];
uint faces(uint owner) {
	return owner==0u ? 0u : schedule[2u*v.clusters+owner-1u];
}
bool better(uvec2 a,uvec2 b) {
	return a.x>b.x || (a.x==b.x && a.y<b.y);
}
void main() {
	uint lane=gl_LocalInvocationIndex;
	uint group=gl_WorkGroupID.x+gl_WorkGroupID.y*gl_NumWorkGroups.x;
	uint slots=v.clusters;
	// Larger plans sample only eligible sources. No shared-array indexing
	// or workgroup barrier is needed for the asynchronous score snapshot.
	if(slots>64u) {
		uint i=group*64u+lane;
		if(i>=slots) return;
		uint id=schedule[slots+i];
		uint hits=score[id]&0x7fffffffu;
		schedule[i]=v.mode!=0u?hits:0u;
		score[id]=0x80000000u|(hits>>1u);
		return;
	}
	if(group*256u>=v.surfaces) return;
	if(v.mode!=0u && lane<slots) prior[lane]=schedule[lane];
	barrier();
	for(uint j=lane;j<256u;j+=64u) {
		uint id=group*256u+j;
		uvec2 item=uvec2(0);
		if(id<v.surfaces) {
			if(v.pool_size==0u) {
				uint raw=score[id], hits=raw&0x7fffffffu;
				bool eligible=(raw&0x80000000u)!=0u;
				score[id]=eligible ? 0x80000000u|(hits>>1u) : 0u;
				if(v.mode!=0u && eligible && hits!=0u) {
					for(uint k=0u;k<slots;k++) {
						if(prior[k]==id+1u) hits+=hits/4u;
					}
					item=uvec2(hits,id+1u);
				}
			} else {
				uint offset=v.pool_size+2u*id;
				item=uvec2(schedule[offset],schedule[offset+1u]);
			}
		}
		ranks[j]=item;
	}
	if(v.mode==0u) {
		if(group==0u && lane<slots) {
			schedule[lane]=0u;
			schedule[slots+lane]=0u;
		}
		return;
	}
	barrier();
	// Bitonic sorting network, descending hits then ascending source ID.
	for(uint width=2u;width<=256u;width<<=1u) {
		for(uint gap=width>>1u;gap!=0u;gap>>=1u) {
			for(uint pair=lane;pair<128u;pair+=64u) {
				uint a=2u*pair-(pair&(gap-1u)), b=a+gap;
				uvec2 x=ranks[a], y=ranks[b];
				if((a&width)==0u ? better(y,x) : better(x,y)) {
					ranks[a]=y; ranks[b]=x;
				}
			}
			barrier();
		}
	}
	if(v.base_pages!=0u) {
		// Carry runners-up into the next round as budget fallbacks.
		// Two candidates per lease still halve a full 256-entry group.
		for(uint j=lane;j<2u*slots;j+=64u) {
			uint offset=v.base_pages+2u*(group*2u*slots+j);
			schedule[offset]=ranks[j].x;
			schedule[offset+1u]=ranks[j].y;
		}
		return;
	}
	// Admit the hottest cuts that fit. A large rejected cut must not
	// prevent a smaller one later in the shortlist from using the tail.
	if(lane==0u) {
		uint space=v.sun, admitted=0u;
		for(uint k=0u;k<256u && admitted<slots && space>0u;k++) {
			uint owner=ranks[k].y;
			if(owner==0u) break;
			uint size=faces(owner);
			if(size>space) continue;
			space-=size;
			ranks[admitted++].y=owner;
		}
		for(uint k=admitted;k<slots;k++) ranks[k].y=0u;
	}
	barrier();
	// Only the final group writes leases. Keep existing winners in place.
	if(lane<slots) {
		uint owner=prior[lane], pick=ranks[lane].y;
		retained[lane]=0u;
		incoming[lane]=pick;
		for(uint k=0u;k<slots;k++) {
			if(ranks[k].y==owner) retained[lane]=owner;
			if(prior[k]==pick) incoming[lane]=0u;
		}
	}
	barrier();
	if(lane<slots) {
		bases[lane]=retained[lane]!=0u ? schedule[slots+lane] : 0u;
		lengths[lane]=faces(retained[lane]);
	}
	barrier();
	// Each retained interval contributes one following gap, plus the head.
	for(uint j=lane;j<=slots;j+=64u) {
		uint start=0u, end=v.sun, successor=slots+1u;
		if(j>0u) {
			start=bases[j-1u]+lengths[j-1u];
			if(lengths[j-1u]==0u) end=0u;
		}
		for(uint k=0u;k<slots;k++) {
			if(lengths[k]!=0u && bases[k]>=start && bases[k]<end) {
				end=bases[k];
				successor=k+1u;
			}
		}
		gaps[j]=uvec2(start,end-start);
		following[j]=successor;
	}
	barrier();
	// Best-fit over at most 65 gaps. Compact only when fragmentation
	// prevents an admitted cut from fitting, as moves require BLAS builds.
	if(lane!=0u) return;
	uint pending=0u;
	uint vacancy=0u;
	for(uint k=0u;k<slots;k++) {
		if(incoming[k]==0u) continue;
		while(vacancy<slots && retained[vacancy]!=0u) vacancy++;
		uint size=faces(incoming[k]);
		retained[vacancy]=incoming[k];
		lengths[vacancy]=size;
		uint best=slots+1u, smallest=v.sun+1u;
		for(uint j=0u;j<=slots;j++) {
			if(gaps[j].y>=size && gaps[j].y<smallest) {
				best=j; smallest=gaps[j].y;
			}
		}
		if(best<=slots) {
			bases[vacancy]=gaps[best].x;
			// Split the gap and splice the new range into physical order.
			gaps[vacancy+1u]=uvec2(gaps[best].x+size,gaps[best].y-size);
			following[vacancy+1u]=following[best];
			following[best]=vacancy+1u;
			gaps[best].y=0u;
		} else {
			bases[vacancy]=v.sun;
			pending+=size;
		}
		vacancy++;
	}
	if(pending!=0u) {
		// Find the shortest run of adjacent gaps that can hold the
		// deferred cuts. Sliding just these ranges leaves other BLAS intact.
		uint left=0u, right=0u, space=0u, span=0u;
		uint first=0u, count=slots+2u;
		while(right<=slots) {
			space+=gaps[right].y;
			span++;
			while(space>=pending) {
				if(span<count) { first=left; count=span; }
				space-=gaps[left].y;
				left=following[left];
				span--;
			}
			right=following[right];
		}
		uint cursor=gaps[first].x;
		for(uint i=1u;i<count;i++) {
			first=following[first];
			bases[first-1u]=cursor;
			cursor+=lengths[first-1u];
		}
		for(uint k=0u;k<slots;k++) {
			if(bases[k]!=v.sun) continue;
			bases[k]=cursor;
			cursor+=lengths[k];
		}
	}
	// Sparse high offsets can pin a mostly empty physical pool. Pack in
	// lease order only when the span is more than twice the live payload.
	uint used=0u, high=0u;
	for(uint k=0u;k<slots;k++) {
		used+=lengths[k];
		high=max(high,bases[k]+lengths[k]);
	}
	uint cursor=0u;
	for(uint k=0u;k<slots;k++) {
		if(high>2u*used && retained[k]!=0u) bases[k]=cursor;
		cursor+=lengths[k];
		schedule[k]=retained[k];
		schedule[slots+k]=bases[k];
	}
}
)glsl";

// Only runs when a rigid ray cut is promoted. The fixed cut owns the
// radiance charts. Independent simplification can reorder or flip edges.
static const char *match_cards = R"glsl(
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Proxy { Triangle proxy[]; };
layout(std430,binding=1) buffer Detail { Triangle detail[]; };
float edge_distance2(vec3 d,vec3 e) {
	vec3 r=d-e*clamp(dot(d,e)/max(dot(e,e),1e-24),0.,1.);
	return dot(r,r);
}
void main() {
	uint i=gl_GlobalInvocationID.x;
	if(i>=v.surfaces) return;
	i+=v.base_pages;
	vec3 a=detail[i].p[0].xyz, b=detail[i].p[1].xyz, c=detail[i].p[2].xyz;
	vec3 center=(a+b+c)/3.;
	vec3 normal=cross(b-a,c-a);
	normal*=inversesqrt(max(dot(normal,normal),1e-24));
	float scale=max(dot(b-a,b-a),max(dot(c-a,c-a),dot(b-c,b-c)));
	float best=3.402823e38;
	uint match=v.pool_size;
	for(uint j=v.pool_size;j<v.pool_size+v.clusters;j++) {
		vec3 d=center-proxy[j].p[0].xyz;
		vec3 e=proxy[j].p[1].xyz-proxy[j].p[0].xyz;
		vec3 f=proxy[j].p[2].xyz-proxy[j].p[0].xyz;
		vec3 n=cross(e,f);
		float nn=dot(n,n);
		if(nn<1e-24) continue;
		// Prefer the correct side of thin walls, even at seams.
		float cost=scale*0.25*(1.-clamp(dot(normal,n)*inversesqrt(nn),-1.,1.));
		float h=dot(d,n);
		if(cost+h*h/nn>=best) continue;
		float u=dot(cross(d,f),n), w=dot(cross(e,d),n);
		if(u>=0. && w>=0. && u+w<=nn) cost+=h*h/nn;
		else cost+=min(edge_distance2(d,e),min(edge_distance2(d,f),edge_distance2(d-e,f-e)));
		if(cost<best) { best=cost; match=j; }
	}
	// Detail-only metadata. Leave position, material UVs and normals intact.
	detail[i].uv[1].z=float(match);
}
)glsl";

static const char *trace = R"glsl(
#extension GL_EXT_ray_query : require
layout(local_size_x=64) in;
layout(std430,binding=0) readonly buffer Geometry { Triangle tri[]; };
layout(std430,binding=1) readonly buffer Materials { Material mat[]; };
layout(std430,binding=2) buffer Radiance { vec4 cache[]; };
layout(binding=3) uniform accelerationStructureEXT scene;
layout(binding=4,rgba32f) uniform readonly image2D visibility;
layout(binding=5,rgba8) uniform writeonly image2D result;
layout(std430,binding=6) buffer Stats { uint counts[]; };
void record_stat(int index,uint amount) {
	if((uint(v.light.w)&512u)==0u) atomicAdd(counts[index],amount);
}
layout(binding=7,rgba16f) uniform image2D diffuse;
layout(std430,binding=8) readonly buffer RasterPages { Triangle raster_tri[]; };
layout(std430,binding=9) readonly buffer Atlas { uint pixels[]; };

struct Light { vec4 position, power, direction; };
layout(std430,binding=10) readonly buffer Lighting { Light lights[]; };
layout(std430,binding=11) readonly buffer TileTable { uvec2 tile[]; };
layout(std430,binding=12) buffer Feedback { uint demand[]; };
struct Op { uvec4 id; vec4 value; };
layout(std430,binding=13) readonly buffer Graph { Op ops[]; };
layout(binding=14,rgba32f) uniform readonly image2D velocity;
// Positive HDR in 11/11/10 bits. Preserve the full hit tag in a
// separate word so reduced radiance precision never aliases surfaces.
layout(std430,binding=15) buffer ReflectionHistory { uvec2 reflected_light[]; };
uint encode_reflection(vec3 rgb) {
	rgb=clamp(rgb,vec3(0.),vec3(64512.));
	uint rg=packHalf2x16(rgb.rg)+0x00080008u;
	uint b=packHalf2x16(vec2(rgb.b,0.))+16u;
	return ((rg>>4u)&2047u)|(((rg>>20u)&2047u)<<11u)|((b>>5u)<<22u);
}
vec3 decode_reflection(uint encoded) {
	uint rg=((encoded&2047u)<<4u)|(((encoded>>11u)&2047u)<<20u);
	return vec3(unpackHalf2x16(rg),unpackHalf2x16((encoded>>22u)<<5u).x);
}
layout(binding=16,rgba16f) uniform writeonly image2D hdr;
layout(std430,binding=17) readonly buffer Aliases { uvec2 refs[]; };
layout(std430,binding=18) buffer ShadowPages { uint directory[]; };
layout(std430,binding=19) buffer ShadowTiles { uint physical[]; };
struct Probe { vec4 point; vec4 normal; vec4 radiance; };
layout(std430,binding=20) buffer ProbeField { Probe field[]; };
layout(std430,binding=21) readonly buffer ShadowChanges { vec4 changes[]; };
struct WorldProbe { vec4 anchor; vec4 lobe[6]; };
layout(std430,binding=22) buffer RadianceVolume { WorldProbe volume[]; };
layout(std430,binding=24) readonly buffer LiveGeometry { Triangle live_faces[]; };
layout(std430,binding=25) buffer LiveCards { vec4 cards[]; };
layout(std430,binding=26) readonly buffer RayDetail { Triangle fine_faces[]; };
layout(std430,binding=27) buffer RayDemand { uint score[]; };
layout(std430,binding=28) readonly buffer Blocks { uint blocks[]; };
uint occupied_block(ivec2 size) {
	uint group=gl_WorkGroupID.x+gl_WorkGroupID.y*gl_NumWorkGroups.x;
	if(gl_NumWorkGroups.y>1u) {
		uint count=(uint(size.x*size.y)+63u)/64u;
		if(group>=blocks[2u*count+1u]) return 0xffffffffu;
	}
	return blocks[group];
}
layout(std430,binding=29) writeonly buffer NextDepth { vec2 next_depth[]; };
layout(std430,binding=30) readonly buffer Filtered { uvec2 filtered[]; };
Triangle ray_face(uint idx) {
	if(idx>=0x800000u) return fine_faces[idx-0x800000u];
	if(idx<v.clusters) return tri[idx];
	return live_faces[idx-v.clusters];
}
Triangle surface_at(uint idx) {
	if(idx<v.pool_size) return raster_tri[idx];
	uint live_base=refs[0].x;
	if(idx>=live_base) return live_faces[idx-live_base];
	uvec2 ref=refs[1u+idx-v.pool_size];
	Triangle t;
	if((ref.x&0x80000000u)!=0u) t=tri[ref.x&0x7fffffffu];
	else t=raster_tri[ref.x];
	t.p[0].w=float(ref.y);
	return t;
}
bool primary_sample=false;
vec3 texel(Material m,ivec2 p,bool request_page) {
	ivec2 size=ivec2(m.tex.yz);
	p=(p+size)%size;
	if(m.tex.w!=0u) {
		uint id=m.tex.x+uint((p.y/64)*((size.x+63)/64)+p.x/64);
		if(request_page) atomicOr(demand[id],primary_sample ? 2u : 1u);
		uvec2 entry=tile[id];
		uint c=entry.y;
		// A missing close-up page may still have a resident parent. Keep
		// requesting the child and prefer that parent to a flat tile mean.
		uint level=m.tex.w&255u;
		while(primary_sample && entry.x==0u && level>1u) {
			uvec2 grid=(m.tex.yz+63u)/64u;
			m.tex.x+=grid.x*grid.y;
			m.tex.yz=max(m.tex.yz/2u,uvec2(1));
			p=min(p/2,ivec2(m.tex.yz)-1);
			id=m.tex.x+uint((p.y/64)*int((m.tex.y+63u)/64u)+p.x/64);
			entry=tile[id];
			level--;
		}
		if(entry.x!=0u) c=pixels[entry.x+uint((p.y%64)*64+p.x%64)];
		vec3 value=unpackUnorm4x8(c).rgb;
		return m.tex.w>=256u ? value : pow(value,vec3(2.2));
	}
	return pow(unpackUnorm4x8(pixels[m.tex.x+uint(p.y*size.x+p.x)]).rgb,vec3(2.2));
}
vec3 bilinear(Material m,vec2 uv) {
	vec2 at=fract(uv)*vec2(m.tex.yz)-0.5;
	ivec2 p=ivec2(floor(at));
	vec2 f=fract(at);
	// The diffuse pass repeats the final pass material footprint. Issue
	// feedback once per distinct page, including wrapped NPOT edges.
	bool request_page=v.mode!=4u && (v.mode!=0u || (uint(v.light.w)&128u)!=0u);
	bool edge_x=(p.x&63)==63 || p.x+1==int(m.tex.y);
	bool edge_y=(p.y&63)==63 || p.y+1==int(m.tex.z);
	return mix(mix(texel(m,p,request_page),texel(m,p+ivec2(1,0),request_page && edge_x),f.x),
			mix(texel(m,p+ivec2(0,1),request_page && edge_y),texel(m,p+1,request_page && edge_x && edge_y),f.x),f.y);
}
void next_level(inout Material m) {
	uvec2 tiles=(m.tex.yz+63u)/64u;
	m.tex.x+=tiles.x*tiles.y;
	m.tex.w--;
	m.tex.yz=max(m.tex.yz/2u,uvec2(1));
}
vec3 sample_base(Material m,Triangle t,vec2 uv,float bias) {
	if(m.tex.y==0u) return vec3(1);
	if((m.tex.w&255u)<2u) return bilinear(m,uv);
	vec2 a=(t.uv[0].zw-t.uv[0].xy)*vec2(m.tex.yz);
	vec2 b=(t.uv[1].xy-t.uv[0].xy)*vec2(m.tex.yz);
	float area=abs(a.x*b.y-a.y*b.x);
	vec3 n=cross(t.p[1].xyz-t.p[0].xyz,t.p[2].xyz-t.p[0].xyz);
	vec3 d=(t.p[0].xyz+t.p[1].xyz+t.p[2].xyz)/3.-v.eye.xyz;
	float z=max(0.01,dot(d,v.forward.xyz));
	float screen=max(1e-8,abs(dot(n,d))*v.eye.w*v.eye.w/(z*z*z));
	float lod=clamp(0.5*log2(max(1e-8,area/screen))+bias,0.,float((m.tex.w&255u)-1u));
	for(int i=0;i<int(lod);i++) next_level(m);
	vec3 color=bilinear(m,uv);
	if(fract(lod)>0.001) {
		next_level(m);
		color=mix(color,bilinear(m,uv),fract(lod));
	}
	return color;
}
vec3 sample_map(Material m,Triangle t,uvec4 src,vec2 uv) {
	if((src.x>>24u)!=0u) {
		m.tex=uvec4(src.x&0xffffffu,src.yz,256u+(src.x>>24u));
		return sample_base(m,t,uv,0.);
	}
	uvec2 xy=min(uvec2(fract(uv)*vec2(src.yz)),src.yz-1u);
	return unpackUnorm4x8(pixels[src.x+xy.y*src.y+xy.x]).xyz;
}
vec2 coordinates(Triangle t, vec3 p) {
	vec3 a=t.p[1].xyz-t.p[0].xyz, b=t.p[2].xyz-t.p[0].xyz, d=p-t.p[0].xyz;
	vec3 n=cross(a,b);
	return vec2(dot(cross(d,b),n),dot(cross(a,d),n))/max(dot(n,n),1e-24);
}
Material textured(Material m,Triangle t,vec2 bary) {
	m.emission.w=1.0;
	vec2 uv=t.uv[0].xy*(1.0-bary.x-bary.y)+t.uv[0].zw*bary.x+t.uv[1].xy*bary.y;
	m.color.rgb*=sample_base(m,t,uv,0.0);
	if(/*ORM*/ && m.maps[0].y!=0u) {
		uvec4 src=m.maps[0];
		vec3 orm=sample_map(m,t,src,uv);
		m.emission.w=orm.r;
		m.color.a*=orm.g;
		m.pbr.x*=orm.b;
	}
	uint graph=m.maps[0].w;
	if(/*GRAPH*/ && graph!=0u) {
		vec4 reg[64];
		vec3 point=t.p[0].xyz*(1.-bary.x-bary.y)+t.p[1].xyz*bary.x+t.p[2].xyz*bary.y;
		reg[0]=m.color;
		reg[1]=vec4(uv,0,1);
		reg[2]=vec4(m.emission.w,m.color.a,m.pbr.x,1);
		for(uint i=0u;i<(graph&255u);i++) {
			Op op=ops[(graph>>8)+i];
			vec4 a=reg[op.id.y], b=reg[op.id.z], result=a;
			vec4 c=reg[op.id.w];
			switch(op.id.x) {
				case 10u: result=a-b; break;
				case 11u: result=a/max(abs(b),vec4(1e-6))*sign(b); break;
				case 12u: result=abs(a); break;
				case 13u: result=min(a,b); break;
				case 14u: result=max(a,b); break;
				case 15u: result=pow(max(abs(a),vec4(1e-6)),clamp(b,vec4(-8),vec4(8))); break;
				case 16u: result=cos(a); break;
				case 17u: result=floor(a); break;
				case 18u: result=clamp(a,min(b,c),max(b,c)); break;
				case 19u: result=smoothstep(a,max(a+vec4(1e-5),b),c); break;
				case 20u: result=vec4(dot(a.xyz,b.xyz)); break;
				case 21u: result=vec4(cross(a.xyz,b.xyz),1); break;
				case 22u: result=vec4(a.xyz/max(length(a.xyz),1e-6),1); break;
				case 23u: result=vec4(length(a.xyz)); break;
				case 24u: result=vec4(sample_base(m,t,a.xy,op.value.r),1); break;
				case 25u: result=vec4(point,1); break;
				case 26u: result=vec4(normalize(t.n[0].xyz*(1.-bary.x-bary.y)+t.n[1].xyz*bary.x+t.n[2].xyz*bary.y),1); break;
				case 27u: result=vec4(normalize(v.eye.xyz-point),1); break;
				case 28u: result=vec4(float(v.frame)); break;
				case 29u: m.pbr.y=clamp(a.x,0.,1.); break;
				case 30u: m.pbr.z=clamp(a.x,0.,1.); break;
				case 31u: m.emission.w=clamp(a.x,0.,1.); break;
				case 32u: m.pbr.w=clamp(a.x,-4.,4.); break;
				case 33u: result=vec4(a.r); break;
				case 34u: result=vec4(a.g); break;
				case 35u: result=vec4(a.b); break;
				case 36u: result=vec4(a.a); break;
				case 37u: result=vec4(a.x,b.x,c.x,1); break;
				case 38u: result=step(a,b); break;
				case 39u: result=sqrt(max(vec4(0),a)); break;
				case 40u: result=1.-a; break;
				case 41u: result=vec4(reflect(a.xyz,b.xyz),1); break;
				case 42u: result=vec4(uv*a.xy+b.xy,0,1); break;
				case 43u: result=clamp(a,0.,1.); break;
				case 44u: result=exp2(clamp(a,-32.,32.)); break;
				case 45u: result=sign(a); break;
				case 46u: result=ceil(a); break;
				case 47u: result=vec4(distance(a.xyz,b.xyz)); break;
				case 48u: result=atan(a,b); break;
				case 49u: result=mod(a,max(abs(b),vec4(1e-6))); break;

				case 50u: result=tan(a); break;
				case 51u: result=asin(clamp(a,-1.,1.)); break;
				case 52u: result=acos(clamp(a,-1.,1.)); break;
				case 53u: result=atan(a); break;
				case 54u: result=sinh(a); break;
				case 55u: result=cosh(a); break;
				case 56u: result=tanh(a); break;
				case 57u: result=log(max(a,vec4(1e-8))); break;
				case 58u: result=exp(clamp(a,-32.,32.)); break;
				case 59u: result=round(a); break;
				case 60u: result=-a; break;
				case 61u: result=acosh(max(a,vec4(1))); break;
				case 62u: result=asinh(a); break;
				case 63u: result=atanh(clamp(a,-.99999,.99999)); break;
				case 64u: result=degrees(a); break;
				case 65u: result=inversesqrt(max(a,vec4(1e-8))); break;
				case 66u: result=log2(max(a,vec4(1e-8))); break;
				case 67u: result=radians(a); break;
				case 68u: result=sign(a)/max(abs(a),vec4(1e-8)); break;
				case 69u: result=roundEven(a); break;
				case 70u: result=trunc(a); break;
				case 71u: result=fma(a,b,c); break;
				case 72u: result=mix(a,b,c); break;
				case 73u: result=vec4(refract(a.xyz,b.xyz,c.x),1); break;
				case 74u: result=vec4(lessThan(a,b)); break;
				case 75u: result=mix(c,b,greaterThan(a,vec4(0))); break;
				case 76u: {
					Material src=m;
					src.tex=uvec4(op.value);
					result=vec4(sample_base(src,t,a.xy,0.),1);
					break;
				}
				case 77u: m.maps[1].y=0xffffffffu; m.axis[1].w=a.x; m.axis[2].w=a.y; break;
				case 0u: result=op.value; break;
				case 1u: result=a+b; break;
				case 2u: result=a*b; break;
				case 3u: result=mix(a,b,reg[op.id.w].x); break;
				case 4u: result=sin(a); break;
				case 5u: result=fract(a); break;
				case 6u: m.color.rgb=max(a.rgb,vec3(0)); break;
				case 7u: m.emission.rgb=max(a.rgb,vec3(0)); break;
				case 8u: m.color.a=clamp(a.x,0.,1.); break;
				case 9u: m.pbr.x=clamp(a.x,0.,1.); break;
			}
			reg[3u+i]=result;
		}
	}
	return m;
}
)glsl"
R"glsl(
// Equal-area square-to-triangle parameterization. The inverse selects a
// chart texel directly from a Vulkan ray hit's barycentric coordinates.
vec2 hit_bary=vec2(0.0);
layout(std430,binding=23) readonly buffer Coverage { float mask_data[]; };
uint hit_instance=0u;
bool glass_path=false;
bool sample_demand() {
	return (uint(v.light.w)&2048u)!=0u && (v.mode==1u || v.mode==4u || v.mode==7u) &&
			((gl_GlobalInvocationID.x+v.frame)&15u)==0u;
}
int query_hit(vec3 o, vec3 d, float tmax, out float distance_to_hit) {
	rayQueryEXT q;
	distance_to_hit=0.0;
	rayQueryInitializeEXT(q, scene, /*OPAQUE*/ ? gl_RayFlagsOpaqueEXT : gl_RayFlagsNoneEXT, 255, o, 0.002, d, tmax);
	while(rayQueryProceedEXT(q)) {
		if(/*OPAQUE*/) continue;
		if(rayQueryGetIntersectionTypeEXT(q,false)!=gl_RayQueryCandidateIntersectionTriangleEXT) continue;
		uint actor=rayQueryGetIntersectionInstanceIdEXT(q,false);
		uint index=rayQueryGetIntersectionPrimitiveIndexEXT(q,false)+rayQueryGetIntersectionInstanceCustomIndexEXT(q,false);
		uint addr=uint(mask_data[actor]);
		if(/*GLASS*/ && glass_path && mask_data[addr+4u]>0.) {
			rayQueryConfirmIntersectionEXT(q);
			continue;
		}
		float opacity=mask_data[addr], threshold=mask_data[addr+1u];
		uvec2 size=uvec2(mask_data[addr+2u],mask_data[addr+3u]);
		if(size.x!=0u) {
			Triangle t=ray_face(index);
			vec2 b=rayQueryGetIntersectionBarycentricsEXT(q,false);
			vec2 uv=t.uv[0].xy*(1.-b.x-b.y)+t.uv[0].zw*b.x+t.uv[1].xy*b.y;
			uvec2 pixel=min(uvec2(fract(uv)*vec2(size)),size-1u);
			opacity*=mask_data[addr+9u+pixel.y*size.x+pixel.x];
		}
		if(threshold==0.) {
			uint seed=(gl_GlobalInvocationID.x+4099u*gl_GlobalInvocationID.y+v.frame*65537u+index*17u+actor*1031u);
			seed=(seed^(seed>>16u))*0x7feb352du;
			seed=(seed^(seed>>15u))*0x846ca68bu;
			threshold=float(1u+(seed>>8u))/16777216.;
		}
		if(opacity>=threshold) rayQueryConfirmIntersectionEXT(q);
	}
	if(rayQueryGetIntersectionTypeEXT(q,true) == gl_RayQueryCommittedIntersectionTriangleEXT) {
		distance_to_hit=rayQueryGetIntersectionTEXT(q,true);
		hit_instance=rayQueryGetIntersectionInstanceIdEXT(q,true);
		hit_bary=rayQueryGetIntersectionBarycentricsEXT(q,true);
		uint face=rayQueryGetIntersectionPrimitiveIndexEXT(q,true)+rayQueryGetIntersectionInstanceCustomIndexEXT(q,true);
		// Sample secondary rays only. Baking the entire surface cache must
		// not perpetually request all off-screen geometry.
		if(sample_demand() && (face<v.clusters || face>=0x800000u)) {
			uint source=uint(ray_face(face).p[0].w);
			if(source<uint(score.length())) atomicAdd(score[source],1u);
		}
		return int(face);
	}
	return -1;
}
int trace_ray(vec3 o, vec3 d, float tmax) {
	float t;
	return query_hit(o,d,tmax,t);
}
// Visibility only needs a blocker. Keep nearest-hit traversal for
// residency feedback and for any material requiring a coverage test.
bool visibility_blocked(vec3 o,vec3 d,float tmax) {
	if(!/*OPAQUE*/ || sample_demand()) return trace_ray(o,d,tmax)>=0;
	rayQueryEXT q;
	rayQueryInitializeEXT(q,scene,gl_RayFlagsOpaqueEXT|gl_RayFlagsTerminateOnFirstHitEXT,255,o,0.002,d,tmax);
	while(rayQueryProceedEXT(q)) {}
	return rayQueryGetIntersectionTypeEXT(q,true)==gl_RayQueryCommittedIntersectionTriangleEXT;
}
vec3 normal_at(Triangle t, vec3 p) {
	vec3 a=t.p[1].xyz-t.p[0].xyz, b=t.p[2].xyz-t.p[0].xyz, d=p-t.p[0].xyz;
	vec3 n=cross(a,b);
	float inv=1.0/max(dot(n,n),1e-24);
	vec2 w=vec2(dot(cross(d,b),n),dot(cross(a,d),n))*inv;
	return normalize(t.n[0].xyz*(1.0-w.x-w.y)+t.n[1].xyz*w.x+t.n[2].xyz*w.y);
}
vec3 mapped_normal(Material m, Triangle t,vec3 p,vec3 n) {
	uvec4 src=m.maps[1];
	if(!/*NORMAL*/ || src.y==0u) return n;
	vec2 b=coordinates(t,p);
	vec2 du=t.uv[0].zw-t.uv[0].xy,dv=t.uv[1].xy-t.uv[0].xy;
	float det=du.x*dv.y-du.y*dv.x;
	if(abs(det)<1e-8) return n;
	vec2 uv=t.uv[0].xy+b.x*du+b.y*dv;
	vec2 bump=vec2(m.axis[1].w,m.axis[2].w);
	if(src.y!=0xffffffffu) bump=sample_map(m,t,src,uv).xy;
	bump=bump*2.0-1.0;
	vec3 a=t.p[1].xyz-t.p[0].xyz,c=t.p[2].xyz-t.p[0].xyz;
	vec3 tangent=(a*dv.y-c*du.y)/det;
	tangent-=n*dot(n,tangent);
	if(dot(tangent,tangent)<1e-10) return n;
	tangent=normalize(tangent);
	vec3 bitangent=cross(n,tangent)*sign(dot(cross(a,c),n)*det);
	return normalize(n*sqrt(max(0.0001,1.0-dot(bump,bump)))+m.pbr.w*(tangent*bump.x+bitangent*bump.y));
}
float distribution(float nh,float rough) {
	float a=max(0.035,rough*rough);
	float denom=nh*nh*(a*a-1.0)+1.0;
	return a*a/(3.141593*denom*denom);
}
)glsl"
R"glsl(
// Orthographic sun map, four 2048 square clip levels, 16 square physical pages.
// Use the same basis and texel-snapped origin for requests, fills and lookups.
// High 16 bits of the virtual key select one of eight maps.
const uint tiles_per_frame=/*POOL_SIZE*/;
// Scratch follows the two page tables. Keep the first pool-sized list
// per light, then interleave by request rank so no bank starves.
const uint bank_counts=2u*2097152u;
const uint bank_keys=bank_counts+32u;
const uint depth_offset=tiles_per_frame*2u;
const uint pool_stride=tiles_per_frame*258u;
uint bank=0u;
uint sun_id() {
	return uint(lights[33u+bank/4u].direction[bank%4u]);
}
mat3 sun_axes() {
	vec3 z=-lights[sun_id()].direction.xyz;
	vec3 x=normalize(cross(abs(z.y)<0.95?vec3(0,1,0):vec3(1,0,0),z));
	return mat3(x,cross(z,x),z);
}
uint shadow_level(vec3 p) {
	return uint(clamp(floor(log2(max(1.,distance(p,v.eye.xyz)/4.))),0.,3.));
}
// Page-aligned origins keep the world lattice stable while the camera moves.
vec3 grid_origin(vec3 eye,float scale) {
	vec3 o=transpose(sun_axes())*eye;
	return vec3(floor(o.xy*scale/16.),round(o.z/32.)*32.);
}
uint table_base() { return (v.frame&1u)*2097152u; }
uint pool_base() { return (v.frame&1u)*pool_stride; }
uint page_of(ivec2 tex,uint level) { return bank*65536u+level*16384u+uint(tex.y/16)*128u+uint(tex.x/16); }
// Local maps store radial distance on a folded octahedron. Both hemispheres
// fit in a single 512-square map. Spotlights request only the cone interior.
vec2 local_uv(vec3 v) {
	v/=max(dot(abs(v),vec3(1)),1.e-7);
	return clamp(((v.z<0.?fold_oct(v.xy):v.xy)+1.)*256.,vec2(0),vec2(511.999));
}
vec3 local_dir(vec2 pixel) {
	vec2 xy=pixel/256.-1.;
	vec3 v=vec3(xy,1.-abs(xy.x)-abs(xy.y));
	if(v.z<0.) v.xy=fold_oct(v.xy);
	return normalize(v);
}
void request_shadow(vec3 p) {
	Light l=lights[sun_id()];
	uint key;
	if(l.power.w==1.) {
		uint level=shadow_level(p);
		float scale=float(32u>>level);
		vec2 origin=grid_origin(v.eye.xyz,scale).xy;
		ivec2 tex=ivec2(floor((transpose(sun_axes())*p).xy*scale-origin*16.+1024.));
		if(any(lessThan(tex,ivec2(0))) || any(greaterThanEqual(tex,ivec2(2048)))) return;
		key=page_of(tex,level);
	} else {
		vec3 delta=p-l.position.xyz;
		float dist=length(delta);
		if(dist>=l.position.w || dist<0.01 || (l.power.w==2. && dot(delta,l.direction.xyz)<dist*l.direction.w)) return;
		key=page_of(ivec2(local_uv(delta)),0u);
	}
	if(atomicCompSwap(directory[table_base()+key],0u,0xffffffffu)==0u) {
		atomicAdd(counts[33],1u);
		uint rank=atomicAdd(directory[bank_counts+bank],1u);
		if(rank<tiles_per_frame) directory[bank_keys+bank*tiles_per_frame+rank]=key;
	}
}
uint previous_page(uint key) {
	if(changes[0].w<0.) return 0u;
	bank=key>>16u;
	if(lights[sun_id()].power.w!=1.) {
		uint old_slot=directory[2097152u-table_base()+key];
		if(old_slot==0u || old_slot>tiles_per_frame) return 0u;
		// Octahedral decode has slope <= 3 including normalization. Bound
		// the half-diagonal of a 16x16 tile by 3*sqrt(2)*8/256 radians.
		vec2 pixel=vec2(key%128u,(key/128u)%128u)*16.+8.;
		vec3 axis=local_dir(pixel);
		for(int j=1;j<=int(changes[0].w);j++) {
			vec3 delta=changes[j].xyz-lights[sun_id()].position.xyz;
			float along=max(0.,dot(delta,axis));
			if(length(delta-along*axis)<=changes[j].w+0.14*length(delta)+0.001) return 0u;
		}
		return old_slot;
	}
	uint level=(key/16384u)%4u;
	float scale=float(32u>>level);
	vec3 origin=grid_origin(v.eye.xyz,scale);
	vec3 old=grid_origin(changes[0].xyz,scale);
	if(old.z!=origin.z) return 0u;
	vec2 page=vec2(key%128u,(key/128u)%128u)+origin.xy;
	vec2 prior=page-old.xy;
	if(any(lessThan(prior,vec2(0))) || any(greaterThanEqual(prior,vec2(128)))) return 0u;
	uint slot=directory[2097152u-table_base()+bank*65536u+level*16384u+uint(prior.y)*128u+uint(prior.x)];
	if(slot==0u || slot>tiles_per_frame) return 0u;
	vec2 center=(page-63.5)*16./scale;
	for(int j=1;j<=int(changes[0].w);j++) {
		vec2 caster=(transpose(sun_axes())*changes[j].xyz).xy;
		if(all(lessThanEqual(abs(caster-center),vec2(changes[j].w+8./scale+0.001)))) return 0u;
	}
	return slot;
}
void fill_shadow(uint i) {
	uint page=i/256u;
	if(page>=min(tiles_per_frame,counts[33])) return;
	uint base=pool_base();
	uint src=physical[base+tiles_per_frame+page];
	if(src!=0u) {
		physical[base+depth_offset+i]=physical[pool_stride-base+depth_offset+(src-1u)*256u+i%256u];
		return;
	}
	uint key=physical[base+page];
	bank=key>>16u;
	Light l=lights[sun_id()];
	if(l.power.w!=1.) {
		vec2 pixel=vec2(key%128u,(key/128u)%128u)*16.+vec2(i%16u,(i/16u)%16u)+0.5;
		float depth;
		int hit=query_hit(l.position.xyz,local_dir(pixel),100000.,depth);
		physical[base+depth_offset+i]=floatBitsToUint(hit<0?1.e20:depth);
		return;
	}
	mat3 axes=sun_axes();
	float scale=float(32u>>((key/16384u)%4u));
	vec3 origin=grid_origin(v.eye.xyz,scale);
	vec2 xy=(vec2(key%128u,(key/128u)%128u)+origin.xy-64.)*16.+vec2(i%16u,(i/16u)%16u)+0.5;
	vec3 start=axes*vec3(xy/scale,origin.z+256.);
	float distance_to_hit;
	int id=query_hit(start,-axes[2],512.,distance_to_hit);
	physical[base+depth_offset+i]=floatBitsToUint(id<0?-1.e20:origin.z+256.-distance_to_hit);
}
bool read_depth(ivec2 tex,uint level,out float z) {
	if(any(lessThan(tex,ivec2(0))) || any(greaterThanEqual(tex,ivec2(2048)))) return false;
	uint slot=directory[table_base()+page_of(tex,level)]-1u;
	if(slot>=tiles_per_frame) return false;
	z=uintBitsToFloat(physical[pool_base()+depth_offset+slot*256u+uint(tex.y%16)*16u+uint(tex.x%16)]);
	return true;
}
// Estimate the penumbra from the average blocker separation in light space.
float penumbra(vec2 uv,vec3 s,vec3 normal,float scale,uint level,float tangent) {
	float separation=0.,hits=0.;
	vec2 slope=-normal.xy/(scale*max(normal.z,0.1));
	for(int j=0;j<9;j++) {
		ivec2 tex=ivec2(round(uv))+ivec2(j%3-1,j/3-1)*3;
		float z;
		if(!read_depth(tex,level,z)) continue;
		float delta=z-s.z-dot(slope,vec2(tex)-uv);
		if(delta>0.015) { separation+=delta; hits+=1.; }
	}
	float radius=min(10.,scale*tangent*separation/max(hits,1.));
	if(radius<0.75) return -1.;
	float covered=0.,valid=0.;
	int taps=(uint(v.light.w)&512u)!=0u ? 8 : 16;
	for(int j=0;j<taps;j++) {
		float a=float(j)*2.399963;
		ivec2 tex=ivec2(round(uv+radius*sqrt((float(j)+0.5)/float(taps))*vec2(cos(a),sin(a))));
		float z;
		if(!read_depth(tex,level,z)) continue;
		valid+=1.;
		if(z>s.z+dot(slope,vec2(tex)-uv)+0.012) covered+=1.;
	}
	if(valid<4.) return -1.;
	record_stat(46,1u);
	return covered/valid;
}
float shadowed(int light,vec3 p,vec3 n,vec3 d,float dist) {
	if(v.sun!=0u && light>0) {
		bank=uint(lights[33+(light-1)/4].power[(light-1)%4])-1u;
		if(bank>=32u) return visibility_blocked(p+n*0.008,d,dist-0.005)?1.:0.;
		if(lights[light].power.w!=1.) {
			vec2 uv=local_uv(-d)-0.5;
			vec2 f=fract(uv);
			float blocked=0.,weight=0.;
			for(int j=0;j<4;j++) {
				ivec2 off=ivec2(j&1,j>>1);
				ivec2 tex=ivec2(floor(uv))+off;
				float depth;
				if(any(greaterThanEqual(tex,ivec2(512))) || !read_depth(tex,0u,depth)) continue;
				vec2 w=mix(1.-f,f,vec2(off));
				float denom=dot(n,-local_dir(vec2(tex)+0.5));
				if(denom<0.015) continue;
				float receiver=dist*dot(n,d)/denom;
				weight+=w.x*w.y;
				if(depth+0.012<receiver) blocked+=w.x*w.y;
			}
			if(weight>0.) {
				record_stat(lights[light].power.w==2.?52:51,1u);
				record_stat(34,1u);
				if(bank>0u) record_stat(45,1u);
				return blocked/weight;
			}
			record_stat(35,1u);
			return visibility_blocked(p+n*0.008,d,dist-0.005)?1.:0.;
		}
		uint level=shadow_level(p);
		float scale=float(32u>>level);
		vec3 origin=grid_origin(v.eye.xyz,scale);
		vec3 s=transpose(sun_axes())*p;
		vec2 pixel=s.xy*scale-origin.xy*16.+1024.;
		if(all(greaterThanEqual(pixel,vec2(0))) && all(lessThan(pixel,vec2(2048))) && abs(s.z-origin.z)<255.) {
			// Filter comparisons across virtual page boundaries, ignoring missing taps.
			vec2 uv=pixel-0.5;
			vec2 f=fract(uv);
			float weight=0.,blocked=0.;
			vec3 normal=transpose(sun_axes())*n;
			if(lights[light].direction.w>0.) {
				float soft=penumbra(uv,s,normal,scale,level,lights[light].direction.w);
				if(soft>=0.) {
					record_stat(34,1u);
					if(bank>0u) record_stat(45,1u);
					return soft;
				}
			}
			for(int k=0;k<4;k++) {
				ivec2 off=ivec2(k&1,k>>1);
				ivec2 tex=ivec2(floor(uv))+off;
				if(any(lessThan(tex,ivec2(0))) || any(greaterThanEqual(tex,ivec2(2048)))) continue;
				uint slot=directory[table_base()+page_of(tex,level)]-1u;
				if(slot>=tiles_per_frame) continue;
				vec2 w=mix(1.-f,f,vec2(off));
				uint idx=pool_base()+depth_offset+slot*256u+uint(tex.y%16)*16u+uint(tex.x%16);
				float z=s.z-dot(normal.xy,vec2(off)-f)/(scale*max(normal.z,0.1));
				weight+=w.x*w.y;
				if(uintBitsToFloat(physical[idx])>z+0.012) blocked+=w.x*w.y;
			}
			if(weight>0.) {
				record_stat(34,1u);
				if(bank>0u) record_stat(45,1u);
				return blocked/weight;
			}
		}
		record_stat(35,1u);
	}
	return visibility_blocked(p+n*0.008,d,dist-0.005)?1.:0.;
}
vec3 direct_light(vec3 p,vec3 n,Material m,vec3 eye) {
	vec3 base=m.color.rgb*(1.0-m.pbr.x);
	vec3 sum=m.emission.rgb+base*0.026*m.emission.w;
	float nv=clamp(dot(n,eye),0.0,1.0);
	for(int i=0;i<=int(lights[0].position.w);i++) {
		Light l=lights[i];
		vec3 power=i==0?v.power.rgb:l.power.rgb;
		if(max(power.x,max(power.y,power.z))<=0.0) continue;
		int type=i==0?0:int(l.power.w);
		vec3 delta=(i==0?v.light.xyz:l.position.xyz)-p;
		float dist=type==1?1000.0:max(0.01,length(delta));
		vec3 d=type==1?-l.direction.xyz:delta/dist;
		float nl=clamp(dot(n,d),0.0,1.0);
		if(nl<=0.0) continue;
		float att=type==1?1.0:1.0/(1.0+dist*dist);
		if(i!=0 && type!=1 && l.position.w>0.0) {
			float q=dist/l.position.w;
			att*=pow(max(0.0,1.0-q*q*q*q),2.0);
		}
		if(type==2) att*=smoothstep(l.direction.w,mix(l.direction.w,1.0,0.25),dot(-d,l.direction.xyz));
		if(att==0.0) continue;
		att*=1.-shadowed(i,p,n,d,dist);
		if(att<=0.) continue;
		vec3 brdf=base;
		if(nv>0.001) {
			vec3 h=normalize(d+eye);
			float nh=clamp(dot(n,h),0.0,1.0);
			float vh=clamp(dot(eye,h),0.0,1.0);
			float k=pow(m.color.a+1.0,2.0)*0.125;
			float vis=0.25/(mix(nv,1.0,k)*mix(nl,1.0,k));
			vec3 f0=mix(vec3(0.08*m.pbr.y),m.color.rgb,m.pbr.x);
			vec3 F=mix(f0,vec3(1.0),pow(1.0-vh,5.0));
			brdf=base*(1.0-F)+vis*(F*distribution(nh,m.color.a)+vec3(0.04*m.pbr.z*distribution(nh,0.18)));
		}
		sum+=power*nl*att*brdf;
	}
	return sum;
}
vec3 hemisphere(vec3 n,float seed) {
	vec3 x=normalize(cross(n,abs(n.z)<0.95?vec3(0,0,1):vec3(0,1,0)));
	float t=fract(seed*0.61803399)*6.283185;
	float u=fract(seed*0.75487767);
	return (x*cos(t)+cross(n,x)*sin(t))*sqrt(u)+n*sqrt(1.0-u);
}
// One sample per equal-area annulus of the cosine-weighted disk. Rotate
// each sequence independently so adjacent cards and probes decorrelate.
vec3 diffuse_sample(vec3 n, uint id, uint j, float count) {
	uint h=id*747796405u+v.frame*2891336453u;
	h=((h>>((h>>28u)+4u))^h)*277803737u;
	h=(h>>22u)^h;
	float u=(float(j)+(float(h&65535u)+0.5)/65536.)/count;
	float t=6.2831853*fract(float(h>>16u)/65536.+float(j)*0.61803399);
	vec3 x=normalize(cross(n,abs(n.z)<0.95?vec3(0,0,1):vec3(0,1,0)));
	return (x*cos(t)+cross(n,x)*sin(t))*sqrt(u)+n*sqrt(1.-u);
}
// Inline trusted project hit programs into the ray query compute pipeline.
vec3 shade_hit(uint object_id,Triangle surface,Material material,vec2 bary,vec3 position,vec3 normal,vec3 outgoing,vec3 radiance,bool reflection) {
	vec2 uv=surface.uv[0].xy*(1.-bary.x-bary.y)+surface.uv[0].zw*bary.x+surface.uv[1].xy*bary.y;
	switch(object_id) {
		/*RAY_CASES*/
		default: break;
	}
	return clamp(radiance,vec3(0.),vec3(65504.));
}
// Static cards use two contiguous banks. Dynamic cards interleave banks
// per texel so a patch can invalidate its history during subdivision.
vec4 read_card(uint face,uint index,uint bank) {
	if(face<v.clusters || face>=0x800000u) return cache[bank+index];
	return cards[index*2u+uint(bank!=0u)];
}
void write_card(uint face,uint index,uint bank,vec4 value) {
	if(face<v.clusters) cache[bank+index]=value;
	else cards[index*2u+uint(bank!=0u)]=value;
}
vec3 lookup(int hit,uint slot,vec3 direction) {
	if(hit<0) {
		if(lights[0].position.y==0.) return vec3(0.07,0.09,0.14);
		float u=fract(atan(-direction.x,-direction.z)*0.159154943+1.);
		float vsky=acos(clamp(direction.y,-1.,1.))*0.318309886;
		return lights[41+min(15,int(16.*vsky))*32+min(31,int(32.*u))].power.rgb;
	}
	Triangle t=ray_face(uint(hit));
	vec2 bary=hit_bary;
	if(uint(hit)>=0x800000u) {
		vec3 point=t.p[0].xyz*(1.-bary.x-bary.y)+t.p[1].xyz*bary.x+t.p[2].xyz*bary.y;
		t=tri[uint(t.uv[1].z)];
		bary=max(coordinates(t,point),vec2(0));
		bary/=max(1.,bary.x+bary.y);
	}
	uint face=uint(hit), start=uint(t.uv[1].z), side=uint(t.uv[1].w);
	if(side<=1u) return read_card(face,start,slot).rgb;
	// Invert the equal-area card parameterization. Clamp to texel centers
	// on this face before filtering so adjacent allocations cannot bleed.
	float sum=bary.x+bary.y;
	vec2 uv=vec2(sum*sum,bary.y/max(sum,1e-8));
	vec2 xy=clamp(uv*float(side)-0.5,vec2(0),vec2(float(side-1u)));
	uvec2 lo=uvec2(xy), hi=min(lo+1u,uvec2(side-1u));
	vec2 f=fract(xy);
	uint row0=start+lo.y*side, row1=start+hi.y*side;
	vec3 a=mix(read_card(face,row0+lo.x,slot).rgb,read_card(face,row0+hi.x,slot).rgb,f.x);
	vec3 b=mix(read_card(face,row1+lo.x,slot).rgb,read_card(face,row1+hi.x,slot).rgb,f.x);
	return mix(a,b,f.y);
}
)glsl"
R"glsl(
// Toroidal 16 x 8 x 16 grid. The absolute anchor distinguishes wrapped cells.
uint cell_slot(ivec3 cell) {
	uvec3 c=uvec3(cell)&uvec3(15,7,15);
	return c.x+16u*c.y+128u*c.z;
}
void update_world(uint i,uint slot) {
	uint level=i/2048u;
	i%=2048u;
	float spacing=float(2u<<(level*2u));
	ivec3 cell=ivec3(floor(v.eye.xyz/spacing))+ivec3(i%16u,(i/16u)%8u,i/128u)-ivec3(8,4,8);
	uint id=level*2048u+cell_slot(cell);
	vec3 anchor=(vec3(cell)+0.5)*spacing;
	bool keep=false;
	if(v.mode==9u) keep=all(equal(volume[id].anchor.xyz,anchor));
	// Schedule fast-changing cells four times as often as settled cells.
	// Absolute anchors always win over history when the clipmap moves.
	float prior=keep?volume[id].anchor.w:0.;
	bool moving=(uint(v.light.w)&1048576u)!=0u;
	uint mask=moving || prior>0.22?3u:(prior<0.045?15u:7u);
	if(keep && ((id^(id>>4u)^(id>>7u))&mask)!=(v.frame&mask)) {
		record_stat(43,1u);
		return;
	}
	float volatility=keep?prior*0.5:0.08;
	for(int k=0;k<6;k++) {
		vec3 axis=vec3(0);
		axis[k/2]=(k&1)==0?1.:-1.;
		vec3 energy=vec3(0);
		float second=0.;
		for(int j=0;j<6;j++) {
			vec3 dir=diffuse_sample(axis,id*6u+uint(k),uint(j),6.);
			vec3 sample_light=lookup(trace_ray(anchor,dir,1000.),slot,dir);
			energy+=sample_light;
			second+=dot(sample_light,sample_light);
		}
		energy/=6.;
		// Subtract one estimated standard error of the mean. Otherwise
		// the noisiest of the six lobes can hold a static cell at full rate.
		float noise=sqrt(max(0.,second/6.-dot(energy,energy))/5.);
		energy=min(energy,vec3(16.));
		if(keep) {
			vec3 old=volume[id].lobe[k].rgb;
			float residual=max(0.,length(energy-old)-noise)/(0.25+length(energy)+length(old));
			volatility=max(volatility,residual);
			if(!moving) energy=mix(old,energy,mix(0.3,0.85,smoothstep(0.04,0.5,residual)));
		}
		volume[id].lobe[k]=vec4(energy,1.);
	}
	volume[id].anchor=vec4(anchor,volatility);
	record_stat(42,1u);
}
vec3 gather_level(vec3 p,vec3 n,vec3 local,uint level) {
	float spacing=float(2u<<(level*2u));
	vec3 grid=p/spacing-0.5;
	ivec3 base=ivec3(floor(grid));
	vec3 f=fract(grid);
	vec3 result=vec3(0);
	float total=0.;
	for(int k=0;k<8;k++) {
		ivec3 off=ivec3(k&1,(k>>1)&1,k>>2);
		uint id=level*2048u+cell_slot(base+off);
		vec3 anchor=(vec3(base+off)+0.5)*spacing;
		if(any(notEqual(volume[id].anchor.xyz,anchor))) continue;
		vec3 delta=anchor-p;
		float len=length(delta);
		if(dot(n,delta)<0.015 || len<0.04) continue;
		vec3 w=mix(1.-f,f,vec3(off));
		float weight=w.x*w.y*w.z;
		if(weight<0.001 || visibility_blocked(p+n*0.008,delta/len,len-0.015)) continue;
		for(int j=0;j<3;j++)
			result+=volume[id].lobe[2*j+(n[j]<0.?1:0)].rgb*n[j]*n[j]*weight;
		total+=weight;
	}
	if(total<0.01) return local;
	record_stat(44,1u);
	record_stat(48+int(level),1u);
	return mix(local,result/total,min(0.45,total));
}
vec3 world_gather(vec3 p,vec3 n,vec3 local) {
	vec3 delta=abs(p-v.eye.xyz);
	float radius=max(max(delta.x,delta.z),delta.y*2.);
	uint level=radius<12.?0u:(radius<48.?1u:2u);
	float blend=smoothstep(9.,12.,radius/float(1u<<(level*2u)));
	vec3 fine=gather_level(p,n,local,level);
	if(level==2u || blend==0.) return fine;
	return mix(fine,gather_level(p,n,local,level+1u),blend);
}
void main() {
	uint i=gl_GlobalInvocationID.x+gl_GlobalInvocationID.y*gl_NumWorkGroups.x*64u;
	uint slot=(v.frame&1u)*uint(v.power.w);
	uint prev=uint(v.power.w)-slot;
#if !defined(CARD_PASS) && !defined(RESOLVE_PASS)
	if(v.mode==9u || v.mode==10u) { update_world(i,slot); return; }
#endif
#if !defined(PROBE_PASS) && !defined(RESOLVE_PASS)
	if(v.mode==11u) {
		uint light=gl_WorkGroupID.y, rank=gl_GlobalInvocationID.x;
		if(rank>=directory[bank_counts+light]) return;
		uint idx=0u;
		for(uint j=0u;j<32u;j++) idx+=min(directory[bank_counts+j],rank+uint(j<light));
		if(idx<tiles_per_frame) {
			uint key=directory[bank_keys+light*tiles_per_frame+rank];
			physical[pool_base()+idx]=key;
			directory[table_base()+key]=idx+1u;
		}
		return;
	}
	if(v.mode==8u) {
		if(i<min(tiles_per_frame,counts[33])) {
			uint src=previous_page(physical[pool_base()+i]);
			physical[pool_base()+tiles_per_frame+i]=src;
			record_stat(src==0u?41:40,1u);
		}
		return;
	}
	if(v.mode==6u) { fill_shadow(i); return; }
	if(v.mode==5u) {
		ivec2 dims=imageSize(visibility);
		if((uint(v.light.w)&512u)!=0u) {
			uint tile=occupied_block(dims);
			if(tile==0xffffffffu) return;
			i=block_pixel(tile,gl_LocalInvocationIndex,dims);
		}
		if(i<uint(dims.x*dims.y)) {
			vec4 g=imageLoad(visibility,ivec2(i%uint(dims.x),i/uint(dims.x)));
			if(g.w>0.) for(bank=0u;bank<32u;bank++) {
				if(sun_id()==0u) break;
				request_shadow(g.xyz);
			}
		}
		return;
	}
)glsl"
R"glsl(
	if(v.mode==15u) {
		if(i<uint(v.power.w)) cache[slot+i]=cache[prev+i];
		return;
	}
	if (v.mode==0u || v.mode==12u || v.mode==13u || v.mode==16u) {
		uint cohort=(v.base_pages&0x3fffffffu)>>1u;
		bool parallel=(v.base_pages&0x80000000u)!=0u;
		uint step_size=cohort!=0u ? (parallel ? 4u : 64u) : (parallel ? 16u : 1u);
		uint lane=i&(step_size-1u);
		if ((v.base_pages&0x40000000u)!=0u) {
			// Four texels per lookup. Padded invocations decode to a face
			// outside v.surfaces and take the same bounds check below.
			uint base=2u*uint(v.power.w), phase=v.frame&15u;
			uint entry=floatBitsToUint(cache[base+(phase>>2u)][phase&3u])+(i>>2u);
			uint run=floatBitsToUint(cache[base+(entry>>2u)][entry&3u]);
			lane=(run&63u)*4u+(i&3u);
			step_size=256u;
			i=run>>6u;
		} else {
			i/=step_size;
			if(cohort!=0u) i=i*cohort+(v.frame%cohort);
			else if(v.mode!=0u && v.frame!=0u) i=i*4u+(v.frame&3u);
		}
		if (i>=v.surfaces) return;
		Triangle s=ray_face(i);
		uint start=uint(s.uv[1].z), side=uint(s.uv[1].w);
		// An optional second Jacobi iteration reads only the completed
		// current bank. Commit it in a separate dispatch to avoid races.
		bool extra=v.mode==12u;
		bool selected=cohort!=0u || v.frame==0u || (i&3u)==(v.frame&3u);
		if(v.mode==16u) {
			for(uint j=lane;j<side*side;j+=step_size) cache[prev+start+j]=cache[slot+start+j];
			return;
		}
		if(v.mode==13u) {
			if(selected) {
				for(uint j=lane;j<side*side;j+=step_size) write_card(i,start+j,slot,read_card(i,start+j,prev));
			}
			return;
		}
		if(extra) {
			if(!selected) return;
			uint bank_swap=slot;
			slot=prev;
			prev=bank_swap;
		}
		Material source=mat[uint(s.p[0].w)];
		bool streamed=(v.base_pages&1u)!=0u && (source.tex.w!=0u || source.maps[0].y!=0u || source.maps[1].y!=0u);
		// Edited materials cannot inherit a previous chart, even on a
		// non-selected phase. The optional second bounce reads the new bank.
		bool edited=(uint(v.light.w)&524288u)!=0u || source.emission.w==float(1u+(v.frame&0xffffffu));
		bool valid=extra || (!edited && v.frame>0u && (i<v.clusters || (!streamed && read_card(i,start,prev).a>0.)));
		if (valid && !selected) {
			for(uint j=lane;j<side*side;j+=step_size) write_card(i,start+j,slot,read_card(i,start+j,prev));
			return;
		}
		s=transform_triangle(mat[uint(s.p[0].w)],s);
		for(uint cell=lane;cell<side*side;cell+=step_size) {
		vec2 uv=(vec2(cell%side,cell/side)+0.5)/float(side);
		vec2 b=sqrt(uv.x)*vec2(1.0-uv.y,uv.y);
		vec3 p=s.p[0].xyz*(1.0-b.x-b.y)+s.p[1].xyz*b.x+s.p[2].xyz*b.y;
		vec3 n=normal_at(s,p);
		Material m=textured(mat[uint(s.p[0].w)],s,b);
		n=mapped_normal(m,s,p,n);
		vec3 radiance=direct_light(p,n,m,vec3(0));
		radiance=shade_hit(uint(s.p[0].w),s,m,b,p,n,n,radiance,false);
		if(valid && m.pbr.x<1. && m.emission.w>0. && any(greaterThan(m.color.rgb,vec3(0.)))) {
			vec3 bounce=vec3(0);
			// Alternate complementary strata on successive visits to this
			// chart. The first pass still integrates the complete disk.
			uint rays=extra?4u:8u;
			float sum=0., square=0.;
			for(uint j=0u;j<8u;j++) {
				// Finish the complementary half of a high-variance stratum
				// now rather than waiting another chart refresh interval.
				if(j==4u && extra) {
					if(square*4.-sum*sum<=0.12*sum*sum+0.002) break;
					rays=8u;
				}
				uint parity=((v.frame/max(cohort,4u))^(j>>2u))&1u;
				uint sample_id=extra ? 2u*(j&3u)+parity : j;
				vec3 d=diffuse_sample(n,(start+cell)^(extra?0x9e3779b9u:0u),sample_id,8.);
				vec3 sample_light=lookup(trace_ray(p+n*0.008,d,1000.0),prev,d);
				bounce+=sample_light;
				if(extra && j<4u) {
					float l=dot(sample_light,vec3(0.2126,0.7152,0.0722));
					sum+=l;
					square+=l*l;
				}
			}
			radiance+=0.38*m.emission.w*(1.0-m.pbr.x)*m.color.rgb*bounce/float(rays);
			radiance=mix(read_card(i,start+cell,prev).rgb,radiance,extra?0.5:0.65);
		}
		write_card(i,start+cell,slot,vec4(min(radiance,vec3(32.0)),1.0));
		}
		if(lane==0u) record_stat(5,1u);
		return;
	}
#endif
#ifndef CARD_PASS
	ivec2 size=imageSize(visibility);
#ifndef RESOLVE_PASS
	if(v.mode==7u) {
		uint count=v.probe_width*((uint(size.y)+7u)/8u);
		if((uint(v.light.w)&16912u)==16912u && ((size.x|size.y)&7)==0) {
			if(i>=blocks[count]) return;
			i=blocks[count+1u+i];
		} else if(i>=count) return;
		ivec2 center=min(ivec2(i%v.probe_width,i/v.probe_width)*8+4,size-1);
		vec4 g=imageLoad(visibility,center);
		field[i].point=vec4(0);
		if(g.w==0.) return;
		Triangle t=surface_at(uint(g.w)-1u);
		Material receiver=mat[uint(t.p[0].w)];
		t=transform_triangle(receiver,t);
		vec3 plane=normal_at(t,g.xyz);
		if(receiver.maps[0].w!=0u) receiver=textured(receiver,t,coordinates(t,g.xyz));
		vec3 n=mapped_normal(receiver,t,g.xyz,plane);
		if(dot(plane,v.eye.xyz-g.xyz)<0.) plane=-plane;
		if(dot(n,v.eye.xyz-g.xyz)<0.) n=-n;
		float tol=max(0.01,length(g.xyz-v.eye.xyz)*2./v.eye.w);
		bool edge=false;
		for(int j=0;j<4;j++) {
			ivec2 off=ivec2((j&1)*7-4,(j>>1)*7-4);
			vec4 other=imageLoad(visibility,clamp(center+off,ivec2(0),size-1));
			if(other.w!=g.w || abs(dot(plane,other.xyz-g.xyz))>tol) edge=true;
		}
		vec3 energy=vec3(0);
		float mean=0.,square=0.;
		int rays=edge?((uint(v.light.w)&512u)!=0u?16:24):8;
		for(int j=0;j<32;j++) {
			if(j==8 && square/8.-mean*mean/64.>0.02) rays=32;
			if(j>=rays) break;
			// Complete each eight-ray stratum before the variance decision.
			vec3 dir=diffuse_sample(n,4u*i+uint(j/8),uint(j%8),8.);
			int hit=trace_ray(g.xyz+plane*0.012,dir,1000.);
			vec3 sample_light=lookup(hit,slot,dir);
			float l=dot(sample_light,vec3(.2126,.7152,.0722));
			mean+=l; square+=l*l;
			energy+=sample_light;
			if(hit>=0) record_stat(6,1u);
		}
		field[i].point=vec4(g.xyz,tol);
		field[i].normal=vec4(plane,edge?1.:0.);
		vec3 irradiance=energy/float(rays);
		if((uint(v.light.w)&32u)!=0u) irradiance=world_gather(g.xyz,n,irradiance);
		// Keep the surface plane for leak rejection. The spare float
		// carries the orientation used to integrate the irradiance.
		field[i].radiance=vec4(irradiance,gi_tag(n,false));
		record_stat(36,1u);
		record_stat(37,uint(rays));
		if(rays>8) record_stat(38,1u);
		return;
	}
#endif
	uint occupied=0u;
	if((uint(v.light.w)&512u)!=0u) {
		occupied=occupied_block(size);
		if(occupied==0xffffffffu) return;
		i=block_pixel(occupied,gl_LocalInvocationIndex,size);
	}
	if(i>=uint(size.x*size.y)) return;
	ivec2 pixel=ivec2(i%uint(size.x),i/uint(size.x));
	vec4 g=imageLoad(visibility,pixel);
	// All previous-depth reads completed in the temporal dispatch. Record
	// empty lanes too, including when lane zero is outside the silhouette.
	bool publish=(uint(v.light.w)&16900u)==16900u && (v.mode==1u || v.mode==3u);
	uint frame_pixels=uint(size.x*size.y);
	if(publish && gl_LocalInvocationIndex==0u) {
		next_depth[frame_pixels+occupied]=vec2(float(v.frame&65535u),float(v.frame>>16u)+1.);
	}
	if(g.w<0.5) {
		if(publish) next_depth[i]=vec2(0);
		if((uint(v.light.w)&16384u)==0u) imageStore(result,pixel,vec4(0.055,0.07,0.105,1));
		return;
	}
	Triangle s=surface_at(uint(g.w)-1u);
	if(publish) next_depth[i]=vec2(camera(g.xyz).z,s.p[0].w+1.);
	Material m=mat[uint(s.p[0].w)];
	s=transform_triangle(m,s);
	vec3 p=g.xyz, view=normalize(v.eye.xyz-p);
	// Diffuse tracing only needs the shading normal. Material graphs
	// can modify it, but plain albedo and ORM samples cannot.
	primary_sample=v.mode!=4u;
	if(v.mode!=4u || m.maps[0].w!=0u) m=textured(m,s,coordinates(s,p));
	vec3 plane=normal_at(s,p);
	vec3 n=mapped_normal(m,s,p,plane);
	if(dot(plane,view)<0.) plane=-plane;
	primary_sample=false;
	if(dot(n,view)<0.0) n=-n;
	vec3 o=p+n*0.012;
#ifndef RESOLVE_PASS
	if(v.mode==4u) {
		vec3 gi=vec3(0);
		if((uint(v.light.w)&16u)!=0u) {
			vec2 grid=(vec2(pixel)-4.)/8.;
			float sum=0.;
			for(int k=0;k<4;k++) {
				ivec2 at=ivec2(floor(grid))+ivec2(k&1,k>>1);
				if(any(lessThan(at,ivec2(0))) || any(greaterThanEqual(at,(size+7)/8))) continue;
				Probe probe=field[uint(at.y)*v.probe_width+uint(at.x)];
				if(probe.point.w==0. || dot(plane,probe.normal.xyz)<0.92 ||
						abs(dot(plane,probe.point.xyz-p))>probe.point.w) continue;
				float alignment=dot(n,gi_normal(gi_code(probe.radiance.w)));
				if(alignment<0.92) continue;
				vec2 amount=1.-abs(grid-vec2(at));
				float weight=amount.x*amount.y;
				// Edge probes may be coplanar across a thin wall. Test the
				// actual segment between offset surface points before sharing GI.
				if(weight>0. && (probe.normal.w>0. || imageLoad(visibility,min(at*8+4,size-1)).w!=g.w)) {
					vec3 delta=probe.point.xyz+probe.normal.xyz*0.012-(p+plane*0.012);
					float span=length(delta);
					if(span>0.018 && visibility_blocked(p+plane*0.012,delta/span,span-0.006)) continue;
				}
				weight*=smoothstep(0.92,0.99,alignment);
				gi+=weight*probe.radiance.rgb;
				sum+=weight;
			}
			if(sum>0.1) {
				imageStore(diffuse,pixel,vec4(gi/sum,gi_tag(n,true)));
				record_stat(39,1u);
				return;
			}
			gi=vec3(0);
		}
		uint hsh=i*747796405u+2891336453u;
		hsh=((hsh>>((hsh>>28u)+4u))^hsh)*277803737u;
		// Only reduce fallback strata when the temporal filter is active.
		int strata=(uint(v.light.w)&516u)==516u ? 6 : 12;
		for (int k=0;k<strata;k++) {
			vec3 d=diffuse_sample(n,hsh,uint(k),float(strata));
			int h=trace_ray(o,d,1000.0);
			if(h>=0) record_stat(6,1u);
			gi+=lookup(h,slot,d);
		}
		imageStore(diffuse,pixel,vec4(gi/float(strata),gi_tag(n,false)));
		return;
	}
#endif
#ifndef PROBE_PASS
	bool overlay_only=(uint(v.light.w)&4096u)!=0u && s.p[0].w>=lights[0].position.x;
	vec3 color=overlay_only ? vec3(0) : direct_light(p,n,m,view);
	if(v.mode!=2u) {
		// Reject neighbors off the local plane to preserve silhouette edges.
		vec3 gi=vec3(0);
		float total=0;
		float tolerance=max(0.002,length(v.eye.xyz-p)*0.6/v.eye.w);
		// Interpolated probes already integrate nearby samples. Preserve
		// the wider filter for pixels that fell back to stochastic rays.
		int radius=imageLoad(diffuse,pixel).a>0. ? 1 : 3;
		for(int y=-radius;y<=radius;y++) for(int x=-radius;x<=radius;x++) {
			ivec2 q=clamp(pixel+ivec2(x,y),ivec2(0),size-1);
			vec4 other=imageLoad(visibility,q);
			if(other.w<0.5) continue;
			float dist=dot(other.xyz-p,n)/tolerance;
			float weight=exp(-float(x*x+y*y)*0.08-dist*dist);
			uint code;
			vec3 incoming;
			if(publish) {
				uint offset=uint(q.y*size.x+q.x)+(v.frame&1u)*frame_pixels;
				uvec2 value=filtered[offset];
				incoming=vec3(unpackHalf2x16(value.x),unpackHalf2x16(value.y).x);
				code=value.y>>16u;
			} else {
				vec4 neighbor=imageLoad(diffuse,q);
				incoming=neighbor.rgb;
				code=gi_code(neighbor.a);
			}
			weight*=smoothstep(0.75,0.98,dot(n,gi_normal(code)));
			gi+=weight*incoming;
			total+=weight;
		}
		gi/=max(total,0.001);
)glsl"
R"glsl(
		// History links have already passed the object and depth tests.
		// Bound reuse even when motion follows the rotating refresh pattern.
		bool temporal=(uint(v.light.w)&4u)!=0u;
		uint dst=i+(v.frame&1u)*uint(size.x*size.y);
		uint link=temporal ? uint(imageLoad(velocity,pixel).z) : 0u;
		bool reactive=(uint(v.light.w)&1310720u)!=0u;
		bool reuse=!reactive && (uint(v.light.w)&512u)!=0u && link!=0u && m.color.w>=0.6 && m.pbr.z<0.05 &&
				((uint(pixel.x/8)+2u*uint(pixel.y/8)+v.frame)&3u)!=0u;
		uvec2 prior=uvec2(0);
		if(reuse) {
			prior=reflected_light[link-1u];
			reuse=(prior.y>>24u)<3u;
		}
		vec3 spec;
		if(reuse) {
			spec=decode_reflection(prior.x);
			reflected_light[dst]=uvec2(prior.x,prior.y+0x1000000u);
		} else {
			float hit_t;
			vec3 direction=reflect(-view,n);
			vec3 ray_start=o;
			vec3 throughput=vec3(1.);
			// Stratify a truncated GGX half-vector distribution. Trace one
			// direction with full hit shading. Keep mirrors and coat sharp.
			vec3 other_dir=direction;
			float rough=m.color.w;
			bool glossy=rough>0.12 && rough<0.98 && m.pbr.z<0.05;
			if(glossy) {
				uint h=i*747796405u+(temporal?v.frame:0u)*2891336453u;
				h=((h>>((h>>28u)+4u))^h)*277803737u;
				float u=(float(h&65535u)+0.5)*(0.92/65536.);
				float phi=float(h>>16u)*(6.2831853/65536.);
				vec3 x=normalize(cross(n,abs(n.z)<0.95?vec3(0,0,1):vec3(0,1,0)));
				vec3 slope=(x*cos(phi)+cross(n,x)*sin(phi))*rough*rough*sqrt(u/(1.-u));
				vec3 a=reflect(-view,normalize(n+slope));
				vec3 b=reflect(-view,normalize(n-slope));
				if(dot(a,n)>0. && dot(b,n)>0.) {
					direction=a;
					other_dir=b;
				} else glossy=false;
			}
			glass_path=/*GLASS*/;
			int reflected=query_hit(ray_start,direction,1000.0,hit_t);
			// Parallel dielectric slab. The second interface restores the
			// incident direction but shifts the exit point along the refracted ray.
			uint media[4];
			int depth=0;
			if(/*GLASS*/) for(int pane=0;pane<12 && reflected>=0;pane++) {
				if(depth>0) {
					uint medium=media[depth-1];
					throughput*=pow(vec3(mask_data[medium+6u],mask_data[medium+7u],mask_data[medium+8u]),vec3(hit_t));
				}
				uint addr=uint(mask_data[hit_instance]);
				if(addr==0u || mask_data[addr+4u]==0.) break;
				glossy=false; // Keep the fully refracted sample through glass.
				float ior=mask_data[addr+4u];
				Triangle sheet=transform_triangle(mat[hit_instance],ray_face(uint(reflected)));
				vec3 front=ray_start+direction*hit_t;
				vec3 normal=normal_at(sheet,front);
				if(dot(normal,direction)>0.) normal=-normal;
				if(mask_data[addr+5u]<0.) {
					bool exiting=depth>0 && media[depth-1]==addr;
					if(!exiting && depth>=4) break;
					float from=depth==0?1.:mask_data[media[depth-1]+4u];
					float to=exiting?(depth==1?1.:mask_data[media[depth-2]+4u]):ior;
					vec3 bent=refract(direction,normal,from/to);
					if(dot(bent,bent)<0.00001) {
						direction=reflect(direction,normal);
					} else {
						float ci=max(0.0001,-dot(normal,direction)), ct=max(0.0001,-dot(normal,bent));
						float rs=(from*ci-to*ct)/(from*ci+to*ct);
						float rp=(to*ci-from*ct)/(to*ci+from*ct);
						throughput*=1.-0.5*(rs*rs+rp*rp);
						if(exiting) depth--;
						else media[depth++]=addr;
						direction=bent;
					}
					ray_start=front;
					reflected=query_hit(ray_start,direction,1000.0,hit_t);
					continue;
				}
				vec3 inside=refract(direction,normal,1./ior);
				float cos_i=clamp(-dot(normal,direction),0.,1.);
				float cos_t=max(0.001,-dot(inside,normal));
				float travel=mask_data[addr+5u]/cos_t;
				vec3 tint=vec3(mask_data[addr+6u],mask_data[addr+7u],mask_data[addr+8u]);
				float rs=(cos_i-ior*cos_t)/(cos_i+ior*cos_t);
				float rp=(ior*cos_i-cos_t)/(ior*cos_i+cos_t);
				float trans=1.-0.5*(rs*rs+rp*rp);
				throughput*=trans*trans*pow(tint,vec3(travel));
				ray_start=front+inside*travel;
				reflected=query_hit(ray_start,direction,1000.0,hit_t);
			}
			glass_path=false;
			uint mirror_instance=hit_instance;
			if(reflected>=0) record_stat(7,1u);
			spec=lookup(reflected,slot,direction);
			if(reflected>=0) {
				Triangle hit_surface=ray_face(uint(reflected));
				Material hit_material=mat[hit_instance];
				if(hit_material.maps[0].w!=0u) record_stat(53,1u);
				vec3 hit_p=ray_start+direction*hit_t;
				hit_surface=transform_triangle(hit_material,hit_surface);
				hit_material=textured(hit_material,hit_surface,coordinates(hit_surface,hit_p));
				vec3 hit_n=mapped_normal(hit_material,hit_surface,hit_p,normal_at(hit_surface,hit_p));
				if(dot(hit_n,direction)>0.0) hit_n=-hit_n;
				vec3 hit_light=direct_light(hit_p,hit_n,hit_material,-direction);
				hit_light=shade_hit(mirror_instance,hit_surface,hit_material,coordinates(hit_surface,hit_p),hit_p,hit_n,-direction,hit_light,true);
				spec=mix(hit_light,spec,0.06);
			}
			spec*=throughput;
			if(glossy) {
				// The symmetric sample uses the surface cache, without a
				// second direct lighting or shadow evaluation.
				glass_path=/*GLASS*/;
				float distance_to_hit;
				int other_hit=query_hit(o,other_dir,1000.,distance_to_hit);
				glass_path=false;
				if(!/*GLASS*/ || other_hit<0 || uint(mask_data[hit_instance])==0u || mask_data[uint(mask_data[hit_instance])+4u]==0.) {
					vec3 other=lookup(other_hit,slot,other_dir);
					spec=mix(spec,other,0.5*smoothstep(0.12,0.45,rough));
				}
			}
			if((uint(v.light.w)&4u)!=0u) {
				uint tag=reflected>=0 ? 1u+((uint(reflected)^mirror_instance*2654435761u)&0x7fffffu) : 0u;
				if(link!=0u && reflected>=0) {
					uvec2 packed_history=reflected_light[link-1u];
					vec3 old=decode_reflection(packed_history.x);
					// The same reflected triangle can change emission or be
					// viewed through moving glass. Reject abrupt radiance changes.
					vec3 change=abs(old-spec)/(0.1+max(old,spec));
					// Four reprojected neighbors supply independent glossy
					// samples without reading the bank being written. Restrict
					// support to this receiver, orientation and depth plane.
					if(glossy && !reactive && rough>=0.2 && (packed_history.y&0xffffffu)==tag) {
						vec3 sum=spec;
						float total_weight=1.;
						for(int tap=0;tap<4;tap++) {
							ivec2 q=pixel+ivec2((tap&1)==0?1:0,tap&1)*(tap<2?1:-1);
							if(any(lessThan(q,ivec2(0))) || any(greaterThanEqual(q,size))) continue;
							vec4 near_g=imageLoad(visibility,q);
							if(near_g.w!=g.w || abs(dot(near_g.xyz-p,plane))>tolerance) continue;
							uint neighbor=uint(imageLoad(velocity,q).z);
							if(neighbor==0u) continue;
							if(dot(n,gi_normal(gi_code(imageLoad(diffuse,q).a)))<0.98) continue;
							uvec2 sample_data=reflected_light[neighbor-1u];
							if((sample_data.y&0xffffffu)!=tag) continue;
							vec3 sample_rgb=decode_reflection(sample_data.x);
							float delta=length(sample_rgb-spec)/(0.2+length(spec)+length(sample_rgb));
							float w=smoothstep(0.2,0.55,rough)/(1.+4.*delta*delta);
							sum+=w*sample_rgb;
							total_weight+=w;
						}
						spec=sum/total_weight;
					}
					if(!reactive && (packed_history.y&0xffffffu)==tag && max(change.r,max(change.g,change.b))<0.65) {
						vec3 bound=0.06+0.35*spec;
						spec=mix(spec,clamp(old.rgb,spec-bound,spec+bound),0.75);
						record_stat(30,1u);
					} else record_stat(31,1u);
				}
				reflected_light[dst]=uvec2(encode_reflection(spec),tag);
			}
		}
		float fresnel=0.04+0.96*pow(1.0-clamp(dot(view,n),0.0,1.0),5.0);
		color+=m.color.rgb*gi*0.68*m.emission.w*(1.0-m.pbr.x);
		float reflection=pow(1.0-m.color.w,2.0)*mix(0.42+0.58*fresnel,1.0,m.pbr.x);
		color=mix(color,spec*mix(vec3(1.0),m.color.rgb,m.pbr.x),clamp(reflection+m.pbr.z*fresnel,0.0,1.0));
		if(v.mode==3u) color=gi;
		if((uint(v.light.w)&32768u)!=0u) {
			color=imageLoad(diffuse,pixel).a>0. ? vec3(0,1,0) : vec3(1,0,0);
		}
	}
	imageStore(hdr,pixel,vec4(color,overlay_only?0.:1.));
	if((uint(v.light.w)&16384u)==0u) imageStore(result,pixel,vec4(pow(color/(1.0+color),vec3(1.0/2.2)),1));
#endif
#endif
}
)glsl";
}
