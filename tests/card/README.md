# Tests on the card

These tests need a Mac with the driver installed and an RX 9070 / 9070 XT or RX 9060 XT. They are not part of `make test`
(that one runs on any Mac and in CI, with no GPU).

## `suite/`: the Metal test suite

84 small tests of the Metal features games and applications use: render state, depth / stencil, blending, MSAA, draws, texture
formats, uploads, copies, sampling, compute, Metal Performance Shaders and the Metal 3 / Metal 4 features (mesh shaders,
argument buffers, ray tracing, sparse resources, tensors). Each test renders or computes something small (64x64) on the card,
reads it back and compares it with the value Metal defines.

```bash
cd tests/card/suite
clang -fobjc-arc -O1 -framework Foundation -framework Metal -framework IOKit -framework MetalPerformanceShaders \
  -framework MetalPerformanceShadersGraph -framework MetalFX -o Resolve suite.m
./Resolve list                    # the test names
./Resolve depth_clip_clamp        # one test (one process per test is best: a crash then costs one test)
for t in $(./Resolve list); do ./Resolve "$t"; done | grep -c '^PASS'
```

- The driver gives the GPU only to programs it knows: put the binary into an application bundle in `~/Applications` (recognised within seconds).
- `N48_BUNDLE=<path to a built Navi48Metal.bundle> ./Resolve <test>` runs a test against a bundle that is not installed. This
  is how a changed Metal driver is checked before it is installed.
- `./Resolve bench_mpp` (not in the list) measures matrix multiply / convolution speed.

The result expected for a release is every listed test `PASS`.

## OpenGL index fixup and buffer uploads

Run the standalone test on a Mac with a GPU-enabled Java runtime, a JDK and LWJGL 3.3.3 (core, GLFW,
OpenGL and their native jars). For example, with the libraries installed by Minecraft 1.21.11:

```bash
cd tests/card
libs="$HOME/Library/Application Support/minecraft/libraries/org/lwjgl"
cp_gl="$libs/lwjgl/3.3.3/*:$libs/lwjgl-glfw/3.3.3/*:$libs/lwjgl-opengl/3.3.3/*"
classes=$(mktemp -d)
javac --release 21 -cp "$cp_gl" -d "$classes" GLIndexCheck.java
java -XstartOnFirstThread -cp "$classes:$cp_gl" GLIndexCheck
```

It draws alternating pixels with 16-bit and 32-bit indices. Only the last triangle of each draw is visible,
so stale bindings and missing partial groups both fail readback. The 16-bit draws alternate between naturally
aligned buffers and offsets that need a GPU copy. Run against the installed driver; the expected image is
identical when push descriptors are disabled with `/private/tmp/n48m-noglpush` before launch.

The test also patches one triangle in a 128 KiB vertex buffer and restores it with a buffer copy.
It checks adjacent pixels and CPU readback both before and after the renderer starts reporting
managed writes. To compare host vs device-local storage for 64 KiB to <1 MiB GLD imports, start
a fresh process with `/private/tmp/n48m-nogltwin` present. For timed GL passes, the `vb` and `ib`
fields count requested elements per binding in device-local/host/unknown order, not transfer bytes.

The restored pass groups draws by index type and alignment to exercise consecutive dispatches
with changing sizes, then switches pipelines. Another test changes interleaved attributes and
sampled images at different rates. Every pixel must match, including when a middle vertex slot
still points at the previous triangle. The prefix test varies lengths and source offsets and
checks the last vertex's flat color with independent vertex and fragment uniform offsets.
It also swaps fragment buffers at an unchanged offset. In the interleaved test, the blue
attribute periodically moves to a different buffer at the same relative offset and then
returns. Both transitions have to preserve the other attributes and sampled image.
The mapped upload test updates two 128 KiB buffers, including overlapping, disjoint and
unaligned writes. It draws points from both buffers and checks all four channels after each
round, so the test cannot pass by reading only a correct host copy.
Compare fresh processes with the following switches present before device creation:

- `/private/tmp/n48m-noglbindings`: disable GL binding reuse, vertex binding batches and the heap check shortcut.
- `/private/tmp/n48m-noglindexguard`: keep separate exact-sized tail dispatches. With the switch absent,
  `T1 GL index` reports `merged tails` for eligible 64-wide fixups that needed only one launch.
- `/private/tmp/n48m-noglindexfast`: keep the previous general scan and per-dispatch pipeline binds.
  With the switch absent, `fast` and `skipped binds` count guarded index dispatches and avoided binds.
- `/private/tmp/n48m-nogldrawfast`: walk the full per-stage binding lists without the GL pipeline metadata shortcut.
- `/private/tmp/n48m-noglindexbatch`: disable sharing triangle rotations across adjacent index fixups.
  When enabled, `T1 GL batch` reports logical fixups handled by the batch shader and the number of dispatches avoided.
- `/private/tmp/n48m-noglrefs`: disable the command buffer's recent resource cache and larger allocation step.
- `/private/tmp/n48m-noglrecord`: bind vertex and fragment descriptor sets separately.
- `/private/tmp/n48m-noglupload`: submit each GLD Managed write separately. Without the switch,
  aligned writes of up to 32 KiB can share a 64 KiB upload prefix. In `T1 GL upload`, `writes` counts
  accepted updates, `regions` the resulting GPU updates, `joined` prefixes sharing a submission,
  `standalone` separately drained prefixes, and `fallback` small writes sent down the old path.
  `T1 GL sync` reports resource reuse and presentation waits, excluding background fence retirement.
- `/private/tmp/n48m-noglstage`: rebuild the full descriptor signature even on stable GLD bindings.
- `/private/tmp/n48m-noglpacked`: keep separate vertex bindings for interleaved attributes.
- `/private/tmp/n48m-noglborrow`: use strong temporaries and the regular parameter setters.
- `/private/tmp/n48m-noglprep`: use the general index binding scan and resource class checks on commit.

`T1 GL draw` counts descriptor stages using the short check, including how many needed no
bind, draws using the single interleaved binding, logical vertex slots removed, index
preprocessing scans using verified access metadata, and exact buffer matches at commit.
Slots removed are not Vulkan call counts: consecutive slots can already share a call.

The batch shader only replaces the exact translated 16-bit and 32-bit triangle kernels identified
in `Navi48PipelineStates.m`. To regenerate its header, run the glslang command in
`n48_indexbatch_spv.h` with `-o` pointing to a temporary header, keep the array static and validate
the binary with `spirv-val --target-env vulkan1.1`. Odd 16-bit triangle counts and unknown kernels
keep the original dispatch plan.
