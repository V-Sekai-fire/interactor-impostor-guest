# interactor-impostor-guest

Needle's Image 3D box impostors as a godot-sandbox guest ELF: it reads a capture and draws it in Godot as a surface with depth, lights and shadows.

## What it is for

An impostor stands in for a detailed mesh at a small, fixed cost. [Image 3D](https://github.com/needle-tools/image-3d) splits an object into a few boxes, stores colour, depth and material for the six sides of each, and traces the surface inside the boxes in a shader. A capture is a `.i3d` file, or a `.webp` that every image viewer shows as an ordinary picture.

`impostor.elf` ports the reader and the tracer. Attach it to a `Node3D` as its script:

```gdscript
var why = $Impostor.load_capture(FileAccess.get_file_as_bytes("res://owl.webp"))
if why != "":
	push_error(why)
```

| Function | Result |
| --- | --- |
| `load_capture(file)` | Shows the capture under the node. Returns an empty string, or why the file was refused; the node then stays as it was. |
| `clear_capture()` | Removes the shown capture. |
| `capture_info(file)` | Checks a capture without showing it: `error`, `baked`, `width`, `height`, `pages`, `atlas_size`, `opaque_boxes`, `blended_boxes`. |
| `resave_lossless(file)` | `error`, and `file`: the capture with its AVIF pictures saved as lossless WebP, so that it loads faster from then on. |
| `fit_camera(aspect, fov_degrees, padding)` | `error`, and the `center` and `distance` at which a camera sees all of the shown capture. |
| `package_webp(file, poster)` | `error`, and `file`: the capture behind a picture of it, as one `.webp`. |

A live capture takes the scene's lights. A baked capture carries its own light and is drawn unshaded.

## Colour formats

Prefer XUASTC, the Basis Universal format: it loads faster than AVIF, and it stays compressed on the GPU, as BC7 or ASTC, in a third of the memory. A GPU with neither gets RGBA. Godot's own Basis Universal is older and does not read XUASTC, so the guest carries the transcoder.

| Capture of the owl | XUASTC | AVIF | PNG |
| --- | --- | --- | --- |
| baked, 512 | 0.3 s, 256 KB | 0.6 s, 768 KB | 0.1 s, 768 KB |
| baked, 1024 | 1.3 s, 1 MB | 2.2 s, 3 MB | 0.1 s, 3 MB |
| live, 512 | 1.5 s, 512 KB | 2.0 s, 1.5 MB | |
| live, 1024 | 5.9 s, 2 MB | 7.0 s, 6 MB | |

The sizes are the colour texture's.

Most of Needle's live XUASTC captures still store their material map as AVIF, and decoding that map is most of their loading time. Resave them once:

```
elixir tools/resave.exs <output directory> <capture> ...
```

The pixels, the boxes and the poster stay the same, and only the AVIF pictures change. The owl then loads in 0.5 s at 512 and 1.7 s at 1024, about a quarter of the time, and a 1024 capture no longer needs more than the default memory. The 25 published captures that this concerns grow by 21 % in all.

## Limits

- It does not make captures. Needle's tool that cuts a mesh into boxes is not in the published source; [Needle Cloud](https://cloud.needle.tools) makes them.
- Compressed images are decoded inside the sandbox, on the thread that calls. The table above has the times. A capture that needs more than the default memory is refused with the `memory_max` to set on the node: 64 for a live 1024 capture with an AVIF map.
- The Compatibility renderer looks shadows up at the boxes and not at the surface, so there a capture casts shadows but receives none.
- Upstream's edge filter, ground shadow and controls are not ported.

## Build and run

```sh
tools/build.sh --out build
```

This writes the ELF with a list of the commits it was built against and the licences of what is linked into it. It finds `contract-runtime-guest` and `repository-riscv64-sysroot` through `GUEST_RUNTIME_ROOT` and `RISCV64_SYSROOT`, or under `WEFT_ROOT`, the goal manifest's workspace. `DAV1D_DIR` and `BASISU_DIR` name checkouts at the commits in `CITATION.cff`.

```
export SYSROOT=<repository-riscv64-sysroot checkout>
export SANDBOX_API=<contract-runtime-guest>/vendor/sandbox-api/cmake
export DAV1D_DIR=<dav1d checkout>
export BASISU_DIR=<basis_universal checkout>
export GODOT=<double-precision editor with the Sandbox module>
export IMAGE_3D=<image-3d checkout>   # optional: adds upstream's captures and reference renders
elixir tools/build.exs && elixir tools/check.exs
```

`CITATION.cff` pins the checkouts. The render checks need a GPU and open a window; `OFFSCREEN=1` gives them a compositor of their own, and `GPU_INDEX` picks the GPU.

## What is checked

Each check has a control that must fail.

- All 290 captures that upstream publishes are read, and damaged ones are refused.
- XUASTC output is byte for byte what Basis Universal gives with its full start-up, for all 63 published images and three layouts. The guest builds only the tables it needs: 0.4 MB in place of 21 MB.
- Four captures show the same pixels before and after they are resaved. All 25 published ones were also checked once by hand: upstream's own reader accepts them, their other images and metadata are the same to the byte, and the material maps equal ffmpeg's decode of the AVIF.
- Ten captures at 36 cameras each score the same against upstream's renders of the source models as upstream's own viewer: the worst silhouette overlap is within 0.0004 and the mean PSNR within 0.02 dB.
- A capture of a sphere is compared with the engine's own sphere, lit and shadowed, in perspective and orthogonal views on all three renderers. The difference is the outline, one capture texel wide.
- A ColorChecker Classic is scored in OKLab on all three renderers. The worst patch is off by 0.004 from PNG and XUASTC and by 0.007 from AVIF; about 0.02 is the smallest difference people see.

On an RTX 3090 in a 1024×1024 view, the owl at 512 costs 3.3 ms of GPU time when it fills the view and 0.6 ms at four times the distance.

## Status

Built and checked on Linux with the double-precision editor. The `guest` workflow builds the ELF and releases it from `main`; it does not run the checks, which need a GPU. The stereo path is written and not tested on a headset.

## Licence

MIT. See [LICENSE](LICENSE). The format reader and the shader are ported from Image 3D, MIT, Needle Tools ([notice](LICENSES/image-3d-MIT.txt)). The ELF contains Basis Universal, Apache-2.0 ([licence](LICENSES/Apache-2.0.txt), [notice](LICENSES/basis_universal-NOTICE.txt)), with its zstd decoder, BSD-3-Clause ([notice](LICENSES/BSD-3-Clause.txt)), and dav1d, BSD-2-Clause ([notice](LICENSES/BSD-2-Clause.txt)). `src/xuastc.cpp` adapts two of Basis Universal's loops.
