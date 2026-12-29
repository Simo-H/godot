extends SceneTree

# Run with --script res://pacing_test.gd. Optionally set GODOT_PACE_IDLE
# and supply the expected effective value with -- --forced=0 (or 1 or 2).
func _initialize() -> void:
	check.call_deferred()

func check() -> void:
	var forced := -1
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--forced="):
			forced = arg.trim_prefix("--forced=").to_int()
	var startup: int = ProjectSettings.get_setting("rendering/driver/threads/idle_frame_pacing")
	var modes := [Engine.IDLE_FRAME_PACING_OFF, Engine.IDLE_FRAME_PACING_BOUNDED, Engine.IDLE_FRAME_PACING_FULL]
	var ok := Engine.idle_frame_pacing == (startup if forced < 0 else forced)
	for mode in modes + [Engine.IDLE_FRAME_PACING_OFF]:
		Engine.idle_frame_pacing = mode
		await process_frame
		ok = ok and Engine.idle_frame_pacing == (mode if forced < 0 else forced)
		ok = ok and ProjectSettings.get_setting("rendering/driver/threads/idle_frame_pacing") == startup
	print("PACING PASS" if ok else "PACING FAIL")
	quit(0 if ok else 1)
