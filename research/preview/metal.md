# Metal preview in Origin 2 · 0.6.0

[Stage 2 in 0.7.0](camera.md) adds camera conversion. The measurements below describe the first stage.

Open a RAW and check **Info → Preview renderer**. **Metal · scene and display** means the visible result used the Metal compute pass. The application chooses CPU when Metal is unavailable. Use `--cpu-preview` on a fresh launch to compare the two paths. The waveform still has its own switch.

## Measurements on Apple M3 Max

Exposure updates on Nikon D3500 `DSC_5630.NEF`, Release build. The first pass loads the current view into the camera conversion cache, compiles the shader and uploads the AP1 input. The table reports median time for five subsequent exposure values. The benchmark calls the editor's rendering functions directly and waits for completion. These timings include the final image and generation of scope samples for Fit, plus evaluation of the selected corrections. They exclude RAW decoding, initial camera conversion, Qt painting, drawing scopes, Compare and file I/O.

| Work for one edit | CPU | Metal preview | Speedup |
| --- | ---: | ---: | ---: |
| Fit 1920 × 1280, tone and curves | 124.73 ms | 4.96 ms | 25.1× |
| Zoom 2048 × 1280, tone and curves | 129.24 ms | 4.90 ms | 26.4× |
| Fit with Guarded Guided and EQ added | 160.94 ms | 52.02 ms | 3.1× |
| Fit with Find Dark/Light Colors added | 207.94 ms | 105.01 ms | 2.0× |
| Fit with all the above | 290.56 ms | 153.90 ms | 1.9× |

The common grade uses As shot, Sun, post-conversion CAT, RGB and Y contrast, black and white trims, both saturation controls, a manual scene curve and a manual green display curve. The zoom measurement times a complete native region with its AP1 input cached. A zoomed edit can also refresh the overview. A pan changes which camera pixels are needed, so its timing is different.

The remaining cost depends on the control. Changing the profile, white balance or Profile EV rebuilds the camera buffer on CPU. Local masks and EQ need CPU neighborhood processing. Exposure changes with Auto Curves active also cause a separate whole-photo analysis. That path uses the CPU reference to preserve the same measured black and white points in the preview and export.

## Execution and checks

1. [Camera conversion](../../src/develop.cpp) produces signed linear AP1 floats. The immutable scene buffer owns the matching Metal input. A new input is uploaded when the camera buffer changes. Previously developed overlap survives panning.
2. [The Metal worker](../../src/preview.mm) reuses the compute pipeline and temporary buffers. A single [kernel](../../src/preview_kernel.h) reads AP1 and optional CPU gain planes. It evaluates CAT, RGB contrast, exposure and Y contrast around the pivot, tonal trims including legacy settings, local gains, both saturation controls and manual scene curves. It then applies [OpenDRT](../../src/drt_kernel.h), manual Display curves and optional automatic levels (order updated in 0.12.1). The CPU and Metal implementations share spline slopes and OpenDRT math. The GPU uses precise single-precision functions.
3. The worker sends the finished display codes and sampled scene/display values to Qt only after a successful command. A failed dispatch leaves the output unpublished so the CPU can render the same area. The existing CPU monitor conversion, overlays and scope drawing still run. The waveform has its own Metal implementation. Both PNG and TIFF export use the CPU reference.
4. Checks covered `DSC_5630.NEF`, `DSC_9435.dng`, the `DSC_5630.dng` linear export, XZ-2 `P8221257.ORF` and Stylus 1 `_7310009.ORF`. In 25 comparisons covering Fit, native detail, diagonal pans and Display P3, 4,739 of 64,307,200 pixel comparisons differed. The largest RGB difference was one 8-bit step. The fixture tests also cover signed inputs, HDR, both local filters, legacy edits, off-center curve endpoints and CPU override.
5. The 6000 × 4000 TIFFs of `DSC_5630.NEF` with Exposure +0.45, Profile EV +0.12 and Conservative recovery matched the bytes from 0.5.0 for both sRGB and Display P3.

## Repeat

Use the [Release configuration](../../BUILD.md#build-on-macos) on a Mac with Metal. The [benchmark](renderer.cpp) times the first file and checks subsequent input files without writing sidecars. The two local-tone shaders in the [earlier study](README.md) remain optional experiments.

```sh
cmake --build build/dev --target preview_bench preview_tests --parallel 6
ORIGIN_REQUIRE_METAL=1 build/dev/preview_tests
build/dev/preview_bench "$HOME/Documents/_buffer/D3500_test/sel/DSC_5630.NEF"
```

To see AP1 uploads, reuse and region sizes, launch with `ORIGIN_PREVIEW_TRACE=1`. The preview switch applies to this process only. It has no effect on saved adjustments or the waveform.
