extends SceneTree

# See tools/resave.exs. Arguments: <output directory> <capture> ...

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var node := Node3D.new()
	node.set_script(load("res://impostor.elf"))
	root.add_child(node)
	await process_frame
	# Room for a live capture with a 2048 atlas.
	node.memory_max = 256
	var bad := 0
	for path in args.slice(1):
		var file := FileAccess.get_file_as_bytes(path)
		var saved = node.call("resave_lossless", file)
		var why: String = saved.error if saved is Dictionary else "the guest stopped"
		if why == "":
			var out := FileAccess.open(args[0].path_join(path.get_file()), FileAccess.WRITE)
			if out == null or not out.store_buffer(saved.file):
				why = "cannot write to " + args[0]
			else:
				print("ok   %s: %d KB, now %d KB" % [path, file.size() / 1024, saved.file.size() / 1024])
		if why != "":
			bad += 1
			print("FAIL ", path, ": ", why)
	print("RESULT: ", "PASS %d captures" % (args.size() - 1) if bad == 0 else "FAIL %d captures" % bad)
	quit(0 if bad == 0 else 1)
