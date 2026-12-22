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
| `fit_camera(aspect, fov_degrees, padding)` | `error`, and the `center` and `distance` at which a camera sees all of the shown capture. |
| `package_webp(file, poster)` | `error`, and `file`: the capture behind a picture of it, as one `.webp`. |

A live capture takes the scene's lights. A baked capture carries its own light and is drawn unshaded.

## Limits

- It does not make captures. Needle's tool that cuts a mesh into boxes is not in the published source; [Needle Cloud](https://cloud.needle.tools) makes them.
- XUASTC (`image/ktx2`) captures are refused. Use the native version of the capture.
- AVIF images are decoded inside the sandbox, on the thread that calls: about 2 s for a 512 capture and 5 s for a 1024 one, against 0.1 s for PNG and WebP. A 1024 AVIF capture also needs `memory_max = 64` on the node, and the guest says so.
- The Compatibility renderer looks shadows up at the boxes and not at the surface, so there a capture casts shadows but receives none.
- Upstream's edge filter, ground shadow and controls are not ported.

## Build and run

```
export SYSROOT=<repository-riscv64-sysroot checkout>
export SANDBOX_API=<contract-guest-runtime>/vendor/sandbox-api/cmake
export DAV1D_DIR=<dav1d checkout>
export GODOT=<double-precision editor with the Sandbox module>
export IMAGE_3D=<image-3d checkout>   # optional: adds upstream's captures and reference renders
elixir tools/build.exs && elixir tools/check.exs
```

`CITATION.cff` pins the checkouts. The render checks need a GPU and open a window; `OFFSCREEN=1` gives them a compositor of their own, and `GPU_INDEX` picks the GPU.

## What is checked

Each check has a control that must fail.

- All 290 captures that upstream publishes are read, and damaged ones are refused.
- Ten captures at 36 cameras each score the same against upstream's renders of the source models as upstream's own viewer: the worst silhouette overlap is within 0.0004 and the mean PSNR within 0.02 dB.
- A capture of a sphere is compared with the engine's own sphere, lit and shadowed, in perspective and orthogonal views on all three renderers. The difference is the outline, one capture texel wide.
- A ColorChecker Classic is scored in OKLab on all three renderers. The worst patch is off by 0.004 from PNG and 0.007 from AVIF; about 0.02 is the smallest difference people see.

On an RTX 3090 in a 1024×1024 view, the owl at 512 costs 3.3 ms of GPU time when it fills the view and 0.6 ms at four times the distance.

## Status

Built and checked on Linux with the double-precision editor. CI does not build it yet, and no ELF is shipped from here. The stereo path is written and not tested on a headset.

## Licence

MIT. See [LICENSE](LICENSE). The format reader and the shader are ported from Image 3D, MIT, Needle Tools ([notice](LICENSES/image-3d-MIT.txt)). The ELF contains dav1d, BSD-2-Clause ([notice](LICENSES/BSD-2-Clause.txt)).
