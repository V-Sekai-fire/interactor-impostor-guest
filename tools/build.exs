Code.require_file("run.exs", __DIR__)

repo = Path.expand("..", __DIR__)
build = Path.expand(System.get_env("BUILD_DIR") || Path.join(repo, "build"))
sysroot = System.get_env("SYSROOT") || Run.fail("set SYSROOT=<repository-riscv64-sysroot checkout>")
api = System.get_env("SANDBOX_API") || Run.fail("set SANDBOX_API=<contract-guest-runtime>/vendor/sandbox-api/cmake")
dav1d = System.get_env("DAV1D_DIR") || Run.fail("set DAV1D_DIR=<dav1d checkout at the commit in CITATION.cff>")
# The sysroot's pixi env holds the clang and lld that know riscv64.
bin = Path.join(sysroot, ".pixi/envs/default/bin")
File.dir?(bin) || Run.fail("no #{bin}: run `pixi install` in the sysroot checkout once")
env = [{"PATH", bin <> ":" <> System.get_env("PATH", "")}]
elf = Path.join(build, "impostor.elf")

basisu = System.get_env("BASISU_DIR") || Run.fail("set BASISU_DIR=<basis_universal checkout at the commit in CITATION.cff>")

for {name, dir} <- [{"videolan/dav1d", dav1d}, {"BinomialLLC/basis_universal", basisu}] do
  pin = Run.pin(repo, name)

  case Run.cmd("git", ["-C", dir, "rev-parse", "HEAD"]) do
    {0, head} -> String.trim(head) == pin || Run.fail("#{dir} is at #{String.trim(head)}, CITATION.cff pins #{pin}")
    _ -> Run.fail("not a git checkout: #{dir}")
  end
end

configure = [
  "-S", repo, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
  "-DCMAKE_TOOLCHAIN_FILE=" <> Path.join(sysroot, "toolchain.cmake"), "-DSANDBOX_API=" <> api, "-DDAV1D_DIR=" <> dav1d, "-DBASISU_DIR=" <> basisu
]

for {label, args} <- [configure: configure, build: ["--build", build]] do
  case Run.cmd("cmake", args, env: env, cd: repo) do
    {0, _} -> IO.puts("#{label}: ok")
    {code, out} -> Run.fail("cmake #{label} exited #{inspect(code)}\n#{Run.tail(out, 25)}")
  end
end

bytes = File.read!(elf)
<<0x7F, "ELF", 2, 1, _::binary-size(12), machine::little-16, _::binary>> = bytes
machine == 243 || Run.fail("not a RISC-V ELF")
:binary.match(bytes, "/ld-linux") == :nomatch || Run.fail("the ELF is not static")
# The engine is a double-precision build, so the guest's Variant must say 40 bytes.
:binary.match(bytes, "SBXV" <> <<40, 0, 0, 0>>) != :nomatch || Run.fail("the Variant size is not 40")

for name <- ~w(abi_version load_capture clear_capture capture_info package_webp resave_lossless fit_camera) do
  :binary.match(bytes, <<0, name::binary, 0>>) != :nomatch || Run.fail("no export named #{name}")
end

IO.puts("RESULT: PASS #{elf} (#{div(byte_size(bytes), 1024)} KiB)")
