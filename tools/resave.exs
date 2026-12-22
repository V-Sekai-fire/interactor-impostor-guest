Code.require_file("run.exs", __DIR__)

# Saves the AVIF pictures of captures as lossless WebP: elixir tools/resave.exs <output directory> <capture> ...
repo = Path.expand("..", __DIR__)
build = Path.expand(System.get_env("BUILD_DIR") || Path.join(repo, "build"))
godot = System.get_env("GODOT") || Run.fail("set GODOT=<the double-precision editor with the Sandbox module>")
elf = Path.join(build, "impostor.elf")
File.exists?(elf) || Run.fail("no #{elf}: run tools/build.exs first")

{out, files} =
  case Enum.map(System.argv(), &Path.expand/1) do
    [out | [_ | _] = files] -> {out, files}
    _ -> Run.fail("usage: elixir tools/resave.exs <output directory> <capture> ...")
  end

# The output takes the input's file name, so two inputs of one name, or an output on top of an input, would lose data.
names = Enum.map(files, &Path.basename/1)
names == Enum.uniq(names) || Run.fail("two captures have the same file name: #{Enum.join(names -- Enum.uniq(names), ", ")}")
for file <- files, Path.dirname(file) == out, do: Run.fail("the output directory holds the capture #{file}")

project = Path.join(build, "resave")
Enum.each([project, out], &File.mkdir_p!/1)
File.write!(Path.join(project, "project.godot"), "config_version=5\n\n[sandbox]\ntoolchain/docker_enabled=false\n")
File.cp!(elf, Path.join(project, "impostor.elf"))
File.cp!(Path.join(__DIR__, "resave.gd"), Path.join(project, "resave.gd"))

# The pinned editor crashes at a headless start when a Vulkan driver is installed, so the driver is hidden.
env = [{"VK_DRIVER_FILES", "/dev/null"}, {"VK_ICD_FILENAMES", "/dev/null"}]
{code, text} = Run.cmd(godot, ["--headless", "--path", project, "-s", "res://resave.gd", "--", out | files], env: env, deadline_ms: 60_000 + 60_000 * length(files))
text |> String.split("\n") |> Enum.filter(&String.starts_with?(&1, ["ok ", "FAIL", "RESULT:"])) |> Enum.each(&IO.puts/1)
if code != 0, do: System.halt(1)
