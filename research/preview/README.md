# Origin 2 · Viewport and Metal study

See [full-size exports in 0.9.0](export.md) and [preview stages 3–5 in 0.8.0](pipeline.md). The earlier measurements below record the original experiments. Only the guided kernel remains in the measurement program. Earlier measurements cover [camera conversion in 0.7.0](camera.md) and [scene and display in 0.6.0](metal.md). This study covers the original 0.5.0 experiments.

**Recommendation.** Keep Surface Blur as the default while judging the look. Port Guarded Guided first for interactive local tone. A direct Surface Blur shader is short, but the cost of looking at every neighbor grows quickly with radius. The four guided passes stayed below 2 ms at every tested radius on this M3 Max. A fast CPU preview has value even before the rest of the pipeline moves to Metal.

Origin 0.5.0 ships the viewport renderer and Auto Curves on CPU. Metal already handles the waveform on supported Macs. The two compute kernels here run only in the optional [measurement program](measure.mm).

## What panning saves

This is a single Release run on a Nikon D3500 NEF, `DSC_5630.NEF`, 6000 × 4000. The settings were As shot, Sun, Exposure +0.35 EV, Y contrast +10, Additive +8, Shadows +0.8 EV, Highlights −0.8 EV, widths 4 EV and radii 1%. Find Dark/Light Colors ran after OpenDRT sRGB. The measurements cover the edited frame after RAW decoding. UI, original-for-Compare, file I/O and monitor presentation are excluded.

| CPU render | Surface Blur | Guarded Guided |
| --- | ---: | ---: |
| Fit at 1920 × 1280, including whole-photo auto analysis | 360.8 ms | 291.7 ms |
| First native 2048 × 1280 region | 318.4 ms | 206.9 ms |
| Pan 256 pixels right, same zoom | 51.9 ms | 39.5 ms |
| Entire 6000 × 4000 frame, reusing auto analysis | 3268.9 ms | 1509.9 ms |

The pan reused 87.5% of the prior rectangle and developed 327,680 new output pixels. Both methods matched every 8-bit RGB code of the corresponding full-frame crop after the pan. Filter input includes additional pixels around the exposed strip. The benchmark requests an exact rectangle. The UI prefetches a narrow margin, so the amount of work changes in steps. Repeating a small motion entirely within the same rectangle requires no new development.

The [viewer](../../src/widgets.cpp) multiplies the exposed image size by the window's device pixel ratio. At 100%, each camera pixel occupies one physical pixel. Above 100%, magnification reuses native samples. A zoom or pan can display the whole-photo preview under the last completed detail buffer while waiting for the next one. The original takes the same path for Compare. A change to scene settings refreshes the whole Fit proxy for scopes and the visible detail. CPU decoding still unpacks the RAW once.

The [renderer](../../src/develop.cpp) evaluates area footprints at global image coordinates. Surface Blur needs one radius of context. The two guided averages need two. The frequency equalizer aligns its pyramid to the photograph and includes support for reduction and expansion. A very wide radius or a viewport close to the full image can consume much of the usual savings. Sensor clipping and RAW recovery continue to read the source at absolute positions.

## Two GPU experiments

Both [Metal kernels](masks.metal) receive the same 1500 × 1000 float guide. For this isolated timing the harness takes every fourth pixel at offset (2, 2) of the profiled image, then computes log₂(Y / 0.18). It uses a shared radius for both masks, width 4 stops, amounts +0.8 and −0.8 EV, and the production black guard. Each cell is the median of five warm calls with the CPU mask cache bypassed. Metal times include copying in and out of shared buffers, submission and waiting. Buffer creation, shader compilation and guide generation are excluded.

| Radius | Surface CPU | Surface Metal | Guided CPU | Guided Metal |
| ---: | ---: | ---: | ---: | ---: |
| 8 px | 9.61 ms | 2.82 ms | 2.63 ms | 1.69 ms |
| 15 px | 24.31 ms | 4.27 ms | 2.50 ms | 0.78 ms |
| 30 px | 40.69 ms | 15.83 ms | 2.67 ms | 0.86 ms |
| 60 px | 76.80 ms | 60.58 ms | 2.18 ms | 0.93 ms |

**Guarded Guided.** Four directional passes compute local moments and then average the fitted coefficients. Each work item advances a 32-sample rolling sum and transposes its output for the next pass. This preserves the 0.55 EV regularization and the current variance guard. Maximum absolute CPU to Metal error was 0.00000119 EV or less. See [He, Sun and Tang on guided filtering](https://kaiminghe.github.io/publications/eccv10guidedfilter.pdf). The [subsampled variant](https://arxiv.org/abs/1505.00996) is another option if larger buffers become limiting.

**Surface Blur.** Each GPU output evaluates the 1.10 EV triangular range weight for its own center against (2r + 1)² samples. The center dependence prevents simply splitting this kernel into two box passes. The production CPU filter uses a sliding histogram above 16 pixels. The direct Metal and CPU algorithms differed by at most 0.00000023 EV at the two smaller radii. At 60 pixels the mean absolute difference was 0.00000675 EV and the peak was 0.00549 EV or less. The large-radius result compares two different implementations. A range-binned GPU approximation could change the ranking and needs a new quality comparison.

These times isolate mask gains. They cannot predict whole-app speedups. Amount and width changes can already reuse filtered CPU bases. Distinct shadow and highlight radii need distinct bases. Neither prototype includes that cache, independent settings, tiling, profiles, recovery or the display renderer.

## Migration sequence

1. Keep LibRaw decode, camera detection, metadata, settings and file writing on CPU. Upload linear samples and clip bits once per open photo. Reuse the current device-pixel rectangles and filter margins.
2. Keep camera conversion, the 33³ cubic profile, scene tone, CAT, curves, OpenDRT and output encoding resident in float buffers. Use separate neighborhood passes for demosaicing, recovery, local tone and the equalizer. Preserve negative values and profile extrapolation. Check subnormal behavior and interpolation against the CPU reference.
3. Start with the guided kernel. Cache bases by guide, method and radius. Share equal radii. Stage [Metal threadgroups](https://developer.apple.com/documentation/metal/creating-threads-and-threadgroups) for the target device. Avoid a GPU wait between passes.
4. Analyze the same whole-photo proxy for automatic display levels. Reduce per-group histograms, then apply the resulting six values to every tile ahead of manual Display curves. Keep zoom and pan out of this cache key. Transfer only the final preview and scope statistics.
5. Require agreement on the [tile and auto tests](../../tests/test_preview.cpp), signed ramps, dark noise, high-contrast edges, both output spaces and full TIFF comparisons before making a GPU backend selectable. Keep the CPU fallback and the existing Surface Blur look.

## Repeat the measurement

Use the [Release build instructions](../../BUILD.md#build-on-macos) with testing enabled on macOS and the D3500 profile installed. The target is excluded from the normal app build. It reads one local photo and prints the measurements without writing edits.

```sh
cmake --build build/dev --target preview_study --parallel 6
build/dev/preview_study "$HOME/Documents/_buffer/D3500_test/sel/DSC_5630.NEF"
ctest --test-dir build/dev -R 'preview_and_auto|native_ui' --output-on-failure
```

The CPU test includes diagonal movement, revisiting a region, reaching the image boundary, odd raster sizes, clipping flags, independent radii, active equalizer bands, both auto modes and an export comparison. The optional study checks the count of newly rendered output pixels and a maximum difference of one 8-bit code against the full frame.
