extends RefCounted
## Split long world-space edges before sampling a rigid proxy's height map.
## The shared midpoint table keeps adjacent triangles on the same edge cut.
const MAX_FACES := 65536

static func refine(arrays: Array, basis: Basis, limit: float) -> Array:
	if not is_finite(limit) or limit<=0 or arrays[Mesh.ARRAY_TEX_UV]==null or arrays[Mesh.ARRAY_NORMAL]==null:
		return arrays
	var points: PackedVector3Array=arrays[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array=arrays[Mesh.ARRAY_NORMAL]
	var uv: PackedVector2Array=arrays[Mesh.ARRAY_TEX_UV]
	var pending := PackedInt32Array()
	if arrays[Mesh.ARRAY_INDEX]!=null:
		pending=arrays[Mesh.ARRAY_INDEX].duplicate()
	else:
		pending.resize(points.size())
		for i in points.size():
			pending[i]=i
	if pending.size()%3!=0 or pending.size()>MAX_FACES*3:
		return arrays
	var done := PackedInt32Array()
	var midpoints := {}
	var threshold := limit*limit
	while not pending.is_empty():
		var n := pending.size()
		var a := pending[n-3]
		var b := pending[n-2]
		var c := pending[n-1]
		pending.resize(n-3)
		var ab := (basis*(points[a]-points[b])).length_squared()
		var bc := (basis*(points[b]-points[c])).length_squared()
		var ca := (basis*(points[c]-points[a])).length_squared()
		if maxf(ab,maxf(bc,ca))<=threshold:
			done.append(a)
			done.append(b)
			done.append(c)
			continue
		if done.size()+n>=MAX_FACES*3:
			push_warning("Ray subdivision exceeded its triangle budget. Using the original surface.")
			return arrays
		if bc>ab and bc>=ca:
			var old := a
			a=b
			b=c
			c=old
		elif ca>ab:
			var old := a
			a=c
			c=b
			b=old
		var key := Vector2i(mini(a,b),maxi(a,b))
		if not midpoints.has(key):
			var position := (points[a]+points[b])*0.5
			if position==points[a] or position==points[b]:
				return arrays
			midpoints[key]=points.size()
			points.append(position)
			normals.append((normals[a]+normals[b]).normalized())
			uv.append((uv[a]+uv[b])*0.5)
		var middle: int=midpoints[key]
		pending.append_array(PackedInt32Array([a,middle,c,middle,b,c]))
	var result := []
	result.resize(Mesh.ARRAY_MAX)
	result[Mesh.ARRAY_VERTEX]=points
	result[Mesh.ARRAY_NORMAL]=normals
	result[Mesh.ARRAY_TEX_UV]=uv
	result[Mesh.ARRAY_INDEX]=done
	return result
