Code.require_file("run.exs", __DIR__)

# Runs every test, and each with a control that must fail. IMAGE_3D=<image-3d checkout> adds upstream's captures and
# reference renders. The render tests need a GPU and open a window; OFFSCREEN=1 gives them a compositor of their own.
repo = Path.expand("..", __DIR__)
build = Path.expand(System.get_env("BUILD_DIR") || Path.join(repo, "build"))
godot = System.get_env("GODOT") || Run.fail("set GODOT=<the double-precision editor with the Sandbox module>")
dav1d = System.get_env("DAV1D_DIR") || Run.fail("set DAV1D_DIR=<dav1d checkout at the commit in CITATION.cff>")
basisu = System.get_env("BASISU_DIR") || Run.fail("set BASISU_DIR=<basis_universal checkout at the commit in CITATION.cff>")
upstream = System.get_env("IMAGE_3D")
elf = Path.join(build, "impostor.elf")
File.exists?(elf) || Run.fail("no #{elf}: run tools/build.exs first")

result = fn text -> text |> String.split("\n") |> Enum.filter(&String.starts_with?(&1, "RESULT:")) |> List.last() end

passes = fn label, {code, text} ->
  case {code, result.(text)} do
    {0, "RESULT: PASS" <> _} ->
      for line <- String.split(text, "\n"), String.starts_with?(line, "ok  "), do: IO.puts("  " <> line)
      IO.puts("#{label}: pass")

    {code, line} ->
      rows = text |> String.split("\n") |> Enum.reject(&(&1 =~ ~r/dbus|libmutter|Gdk-Message/)) |> Enum.join("\n")
      Run.fail("#{label} exited #{inspect(code)} with #{inspect(line)}\n#{Run.tail(rows, 40)}")
  end
end

fails = fn label, {code, text} ->
  case {code, result.(text)} do
    {1, "RESULT: FAIL" <> _ = line} -> IO.puts("control: #{label} fails (#{line})")
    {code, line} -> Run.fail("control #{label}: wanted exit 1 with RESULT: FAIL, got #{inspect(code)} and #{inspect(line)}\n#{Run.tail(text, 30)}")
  end
end

native = Path.join(build, "native")

for args <- [["-S", repo, "-B", native, "-G", "Ninja", "-DNATIVE_TEST=ON", "-DDAV1D_DIR=" <> dav1d, "-DBASISU_DIR=" <> basisu], ["--build", native]] do
  case Run.cmd("cmake", args) do
    {0, _} -> :ok
    {_, out} -> Run.fail("native build\n#{Run.tail(out, 25)}")
  end
end

published = if upstream, do: [Path.join(upstream, "demo/public")], else: []
passes.("native", Run.cmd(Path.join(native, "native_test"), [Path.join(repo, "tests/data") | published]))
fails.("native without its data", Run.cmd(Path.join(native, "native_test"), [build]))

project = Path.join(build, "project")
shots = Path.join(build, "shots")
File.rm_rf!(project)
Enum.each([project, shots], &File.mkdir_p!/1)

# With Docker off, a guest fault is reported at once and not after a search for a container.
File.write!(Path.join(project, "project.godot"), "config_version=5\n\n[application]\nconfig/name=\"impostor-check\"\n\n[sandbox]\ntoolchain/docker_enabled=false\n")
for name <- ~w(sphere.gd check.gd lit.gd chart.gd quality.gd), do: File.cp!(Path.join([repo, "tests", name]), Path.join(project, name))
File.cp!(elf, Path.join(project, "impostor.elf"))

# The pinned editor crashes at start without a Vulkan renderer when a Vulkan driver is installed, so those runs hide the driver.
no_vulkan = [{"VK_DRIVER_FILES", "/dev/null"}, {"VK_ICD_FILENAMES", "/dev/null"}]
check = fn extra -> Run.cmd(godot, ["--headless", "--path", project, "-s", "res://check.gd", "--", "res://impostor.elf"] ++ extra, env: no_vulkan, deadline_ms: 180_000) end
passes.("engine", check.(if(upstream, do: ["--captures=" <> upstream], else: [])))
fails.("engine --plant", check.(["--plant"]))

{wrap, display} =
  if System.get_env("OFFSCREEN") == "1",
    do: {[Path.join(repo, "tools/offscreen.sh"), godot], ["--display-driver", "x11"]},
    else: {[godot], []}

gpu = if index = System.get_env("GPU_INDEX"), do: ["--gpu-index", index], else: []

render = fn method, script, args ->
  [exe | rest] = wrap
  env = if method == "gl_compatibility", do: no_vulkan, else: []
  Run.cmd(exe, rest ++ display ++ gpu ++ ["--rendering-method", method, "--resolution", "64x64", "--path", project, "-s", "res://" <> script, "--"] ++ args, env: env, deadline_ms: 180_000)
end

for method <- ~w(forward_plus mobile gl_compatibility), do: passes.("lit, " <> method, render.(method, "lit.gd", ["res://impostor.elf", shots]))
for method <- ~w(forward_plus mobile gl_compatibility), do: passes.("colour, " <> method, render.(method, "chart.gd", ["res://impostor.elf", Path.join(repo, "tests/data"), shots]))
fails.("lit --plant", render.("forward_plus", "lit.gd", ["res://impostor.elf", shots, "--plant"]))

# The shader's text is in the ELF, so a mutant is the same file with one expression replaced by another of its length.
mutant = fn name, from, to ->
  bytes = File.read!(elf)
  to = String.pad_trailing(to, byte_size(from))
  (length(:binary.matches(bytes, from)) == 1 and byte_size(to) == byte_size(from)) || Run.fail("control #{name}: the shader does not hold #{inspect(from)} once")
  File.write!(Path.join(project, "mutant.elf"), :binary.replace(bytes, from, to))
end

mutant.("carrier depth", "float depth = clip.z / clip.w;", "float depth = FRAGCOORD.z;")
fails.("a shader that writes the box's depth", render.("forward_plus", "lit.gd", ["res://mutant.elf", shots]))
mutant.("carrier light position", "LIGHT_VERTEX = hit_view;", "LIGHT_VERTEX = VERTEX;")
fails.("a shader that lights the box", render.("forward_plus", "lit.gd", ["res://mutant.elf", shots]))

mutant.("linear colour", "color_map : source_color, filter_linear", "color_map : filter_linear")
fails.("a shader that reads the colours as linear", render.("forward_plus", "chart.gd", ["res://mutant.elf", Path.join(repo, "tests/data"), shots]))

if upstream do
  models = "owl-512,owl-1024,watch-512,watch-1024,decor-512,decor-1024,motorcycle-512,motorcycle-1024,boat-512,boat-1024,owl-512+xuastc,owl-1024+xuastc,motorcycle-1024+xuastc"
  passes.("upstream's references", render.("forward_plus", "quality.gd", ["res://impostor.elf", upstream, shots, models]))
  mutant.("coarse depth", "vec2(uv.x * 0.5, uv.y), 0.0).rg, vec2(65280.0, 255.0)", "vec2(uv.x * 0.5, uv.y), 0.0).rg, vec2(61000.0, 255.0)")
  fails.("a shader that scales depth by 0.93", render.("forward_plus", "quality.gd", ["res://mutant.elf", upstream, shots, "owl-512", "--stride=6"]))
else
  IO.puts("skipped: IMAGE_3D is not set, so upstream's captures and reference renders were not compared")
end

IO.puts("RESULT: PASS native, engine and render checks, with their controls")
