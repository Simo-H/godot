extends SceneTree

# Reproduce a mesh loader waiting for shader work while holding a version
# lock. Each pool worker is already occupied when the inner group starts.
var version_lock := Mutex.new()
var arrived := Semaphore.new()
var start := Semaphore.new()
var counts := PackedInt32Array()
var count_lock := Mutex.new()
var failed := false

func _initialize() -> void:
	run.call_deferred()

func compile_variant(index: int) -> void:
	count_lock.lock()
	counts[index] += 1
	count_lock.unlock()

func load_mesh(high: bool) -> void:
	arrived.post()
	start.wait()
	version_lock.lock()
	var prior := WorkerThreadPool.get_caller_task_id()
	var group := WorkerThreadPool.add_group_task(compile_variant, counts.size(), 2, high)
	WorkerThreadPool.wait_for_group_task_completion(group)
	if WorkerThreadPool.get_caller_task_id() != prior:
		failed = true
	version_lock.unlock()

func run() -> void:
	var workers := int(ProjectSettings.get_setting("threading/worker_pool/max_threads"))
	if workers < 2:
		quit(2)
		return
	counts.resize(37)
	for high in [true, false]:
		counts.fill(0)
		var tasks: Array[int] = []
		for i in workers:
			tasks.append(WorkerThreadPool.add_task(load_mesh.bind(high), true))
		for i in workers:
			arrived.wait()
		print("NESTED GROUP saturated workers=", workers, " high=", high)
		for i in workers:
			start.post()
		for task in tasks:
			WorkerThreadPool.wait_for_task_completion(task)
		for count in counts:
			failed = failed or count != workers
	print("NESTED GROUP FAIL" if failed else "NESTED GROUP PASS")
	quit(1 if failed else 0)
