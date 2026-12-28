# Metal camera conversion in Origin 2 · 0.7.0

Open a RAW and check **Info → Preview renderer**. **Metal · camera, scene and display** means both passes ran on the GPU. If the camera pass cannot run, the CPU can still supply the [scene and display pass](metal.md). Launch with `--cpu-preview` to compare the entire preview against the CPU reference.

## What changed

[RAW reconstruction](../../src/develop.cpp) writes signed, unbalanced camera RGB into a shared Metal buffer. The camera pass applies WB, input scale, Profile EV, Planckian tint, the 19 NN-B terms, JzAzBz conversion, a 33³ profile cube and the conversion to linear AP1. It also supports the matrix path for cameras without an SSF profile. [The second pass](../../src/preview_kernel.h) reads the same AP1 allocation. There is no intermediate image upload between passes.

- Changes to Profile EV, lamp and Planckian tint reuse samples unless the change also alters a gain used for highlight recovery. Recovery, crop, resolution or region changes invalidate the samples. The sensor clipping overlay follows the original samples.
- Post-conversion edits reuse AP1. A pan preserves the overlap and processes exposed strips with padding for local filters. The [worker](../../src/preview.mm) keeps up to two cube buffers, keyed by the owning profile anchor so identical light names on different cameras cannot collide.
- One camera buffer adds 12 bytes per sampled pixel, about 28 MiB at 1920 × 1280. A region can hold a separate buffer. The CPU can read AP1 directly to compute the spatial gain planes. The command queue completes each pass before dependent work begins.
- RAW decoding, demosaicing, resampling, highlight reconstruction, Shadows & Highlights masks, the frequency equalizer and automatic level analysis remain on CPU. PNG and TIFF use the reference path. The waveform has its own backend.

## D3500 timing

Apple M3 Max, Release build, `DSC_5630.NEF`. Both columns use Metal for the scene and display pass. The first column forces the 0.6.0 division of work with `ORIGIN_PROFILE_CPU=1`. The second enables the camera pass and its sensor cache. Each number is the median of five runs after a warm-up, alternating the order of the two paths.

| Operation in order | CPU camera | Metal camera | Speedup |
| --- | ---: | ---: | ---: |
| First Fit, 1920 × 1280 | 116.40 ms | 44.84 ms | 2.6× |
| Profile EV +0.35 | 118.90 ms | 7.37 ms | 16.1× |
| Scene light, Sun to D50 | 117.73 ms | 4.96 ms | 23.7× |
| As shot to Follow source, Recovery Off | 118.72 ms | 4.90 ms | 24.2× |
| First native zoom, 2048 × 1280 | 89.51 ms | 7.31 ms | 12.2× |
| Diagonal pan, 171 × 67 pixels | 15.18 ms | 4.44 ms | 3.4× |

The benchmark clears the photo caches before each sequence. It times the renderer through completion, including scope sampling for Fit. Decode, shader compilation, file I/O, Qt painting and scope drawing are outside the timer. Scene Exposure is set to +0.25 before the first zoom. That change reuses AP1 on both paths. The pan processes 344,639 newly visible pixels.

## Color checks

The [camera shader](../../src/camera_kernel.h) uses 32-bit floats throughout. The CPU composes consecutive matrices in double precision and prepares two small one-dimensional transfer tables from the [reference PQ functions](../../src/profile.cpp). Centering PQ around 0.5 limits cancellation in the opponent channels. The forward table has 2,048 intervals per binary octave from 2⁻¹⁰ to 2⁴. The inverse has 16,384 intervals over normalized PQ. Values outside the tables use the analytic extension. The color cube itself retains the full 4 × 4 × 4 Catmull–Rom interpolation, replicated edges and smooth transition to the linear matrix.

[Direct camera tests](../../tests/test_camera_metal.cpp) checked 354,150 conversions on 225 anchors, including the D3500 capture lamp. Inputs include each package’s probes, signed values, grays, HDR and reproducible random samples. Each set runs with identity settings and again with gains and a nonidentity matrix. Error is the largest absolute channel deviation divided by the greater of 1 and the reference pixel’s peak absolute AP1 component. All extension counts matched.

| Profile | Lights | Mean error | Maximum error |
| --- | ---: | ---: | ---: |
| Nikon D3500 | 57 | 2.12 × 10⁻⁷ | 2.78 × 10⁻⁵ |
| Nikon Z f | 56 | 2.08 × 10⁻⁷ | 2.21 × 10⁻⁵ |
| Olympus Stylus 1 | 56 | 2.24 × 10⁻⁷ | 5.41 × 10⁻⁵ |
| Olympus XZ-2 | 56 | 2.25 × 10⁻⁷ | 4.19 × 10⁻⁵ |

[Preview checks](../../tests/test_preview.cpp) include switching lamps and WB with both recovery algorithms, signed and HDR ramps, manual and automatic curves, clipping masks, local filters, EQ and overlapping zoom regions. The largest normalized scene-scope deviation was below 0.000505 against a limit of 0.001.

The [full-image comparisons](renderer.cpp) covered D3500 `DSC_5630.NEF`, `DSC_9435.dng`, linear `DSC_5630.dng`, Z f `can-1.NEF`, XZ-2 `P8221257.ORF`, Stylus 1 `_7310009.ORF` and matrix-based `PICT0035_ldng.dng`. The Z f studio DNG requires unsupported RAW opcodes, so the comparison uses the corresponding NEF. Across 33 comparisons, 11,233 of 82,229,760 pixels differed, each by at most one 8-bit code per channel. Clip masks and automatic endpoints matched. At Exposure +0.45, Profile EV +0.12 and Conservative recovery, both 6000 × 4000 TIFFs of `DSC_5630.NEF` matched 0.6.0 byte for byte in sRGB and Display P3.

## Reproduce

Configure the [Release build](../../BUILD.md#build-on-macos), then run on a Mac with Metal. Append more files to the last command for additional image comparisons.

```sh
cmake --build build/dev --parallel 6 --target camera_metal_tests preview_tests preview_bench
export ORIGIN_REQUIRE_METAL=1 ORIGIN_REQUIRE_CAMERA_METAL=1
build/dev/camera_metal_tests
build/dev/preview_tests
photo="$HOME/Documents/_buffer/D3500_test/sel/DSC_5630.NEF"
ORIGIN_PREVIEW_TRACE=1 build/dev/preview_bench --camera "$photo"
build/dev/preview_bench "$photo"
```

Set `ORIGIN_PREVIEW_TRACE=1` for a launch to inspect camera RGB reuse, AP1 use and region sizes. The switches affect the process only. The stored edits are unchanged.
