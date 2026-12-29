extends Node

# Run after frame startup. Queue first uploads before issuing any readback.
func _ready():
	for i in 4:
		await get_tree().process_frame
	RenderingServer.call_on_render_thread(check)

func check():
	var rd := RenderingServer.get_rendering_device()
	var buffers := []
	var valid := true
	for size in [4, 240, 4096, 4100]:
		var data := PackedByteArray()
		data.resize(size)
		for i in size:
			data[i] = (i * 13 + size / 4) & 255
		for buffer in [rd.storage_buffer_create(size, data), rd.vertex_buffer_create(size, data), rd.index_buffer_create(size / 4, RenderingDevice.INDEX_BUFFER_FORMAT_UINT32, data)]:
			if not buffer.is_valid():
				valid = false
				continue
			buffers.append([buffer, data])
	for pair in buffers:
		var actual := rd.buffer_get_data(pair[0])
		valid = valid and actual == pair[1]
		rd.free_rid(pair[0])
	print("UPLOAD PASS" if valid else "UPLOAD FAIL")
	get_tree().quit.call_deferred(0 if valid else 1)
