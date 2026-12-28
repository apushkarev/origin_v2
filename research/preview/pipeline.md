# Origin 2 · Metal preview stages 3–5 in 0.8.0

**Check the active renderer in Info → Preview renderer.** Reconstruction shows how Origin produced camera RGB for the visible region. Spatial filters and Auto Curves show their own processors when enabled. The photo, crop, current zoom and active radii determine which work can run on Metal. The update preserves existing settings, including the Surface Blur default.

## Renderer timings

Apple M3 Max, Release builds, Nikon D3500 `DSC_5630.NEF`. Both columns use Metal for camera conversion and the scene and display transforms. The table compares the 0.7.0 and 0.8.0 executables on the same machine. Results are medians of five runs after a warm-up. They include waiting for the renderer and collecting overview samples, excluding file access, LibRaw decode, shader compilation, scope drawing and Qt painting.

| Operation | 0.7.0 | 0.8.0 |
| --- | ---: | ---: |
| First Fit at 1920 × 1280 after clearing the photo caches | 44.50 ms | 12.16 ms |
| First native zoom at 2048 × 1280 | 7.44 ms | 5.48 ms |
| Pan by 171 × 67 pixels at native zoom | 3.97 ms | 3.22 ms |
| Fit, exposure change with a grade | 4.27 ms | 3.09 ms |
| Fit, grade with Guarded Guided and EQ | 43.92 ms | 6.72 ms |
| Fit, grade with Auto Curves | 82.96 ms | 6.13 ms |
| Fit, grade with Guarded Guided, EQ and Auto Curves | 137.19 ms | 36.04 ms |
| Native zoom, cached grade update | 3.34 ms | 4.07 ms |

The first three rows use the `--camera` sequence with Recovery off. The pan reuses the overlapping rectangle. The remaining rows change exposure with cached AP1. The grade includes post-conversion CAT, Y and RGB contrast, tonal trims, saturation and scene and display curves. The local preset uses Shadows +0.60 and Highlights −0.55 with 0.16% EQ at +18 and 1% EQ at −12. Auto Curves uses Find Dark & Light Colors. In the combined test, the CPU still prepares the spatially adjusted analysis grid. The small cached zoom update was slower in this run. These measurements do not predict input-to-screen latency.

## Stage 3 · Shadows & Highlights and frequency equalizer

The [spatial pass](../../src/spatial.mm) reads the camera pass's linear AP1 buffer. It derives the tone guide after CAT, exposure and contrast, and derives EQ luminance independently. The [kernels](../../src/spatial_kernel.h) combine the two gains before scene and display rendering.

- Guarded Guided uses four transposed box passes with a 0.55 EV threshold. The same black anchor and edge guard apply during zoom and pan. Each zone has its own radius. Equal radii share a base.
- Surface Blur uses a direct Metal neighborhood through a radius of 16 pixels at the current render resolution. Above that threshold the reference uses a sliding histogram. If either active radius exceeds 16 pixels, the CPU computes both Surface Blur masks. EQ can still run on Metal. For example, 1% of a 1920 px edge rounds to 19 px.
- The six EQ controls use 0.05%, 0.1%, 0.16%, 0.3%, 0.55% and 1% of the full raster's long edge. A log-luminance pyramid splits each octave into two weighted contributions. Padded strips use the full image's grid alignment so a pan preserves the spatial phase.
- Each immutable AP1 region of at most 8,388,608 pixels can retain its guide, two filtered bases and pyramid levels. Amount and Tonal Width can reuse the bases. Changes to the guide invalidate them. Large regions use temporary buffers.

## Skin hue monitor

The [shared CPU and Metal classifier](../../src/skin_kernel.h) projects Cb and Cr onto the positive guide ray (−0.5, 0.8660254) and its perpendicular. Their ratio gives the signed tangent of the hue offset. The center stays yellow within 3°. Shifts reach full red or green at 13°. A smooth mask fades from 14° to zero at 21°. A second ramp suppresses near-neutrals using distance along the guide from 0.019 to 0.052 in Display, with half those thresholds for the narrower stop-encoded Scene signal. These are visual defaults. The mask selects hues without identifying people or judging whether a complexion needs correction.

The monitor reads the same stop-encoded scene or rendered display channels used for scope samples. With Skin on, the preview worker writes a separate RGB surface for the fit image and each visible tile. Display brightness carries image texture in both modes. Pan reuses overlapping diagnostic pixels. The vectorscope classifies its grid after optional low-pass filtering and before magnification, retaining measured coordinates and weighting density by mask coverage. The rim shows the direction of each shift. Histograms, waveform, filmstrip, pickers, saved settings and exports keep their original sources.

## Grading switches

[Catalog::effective](../../src/processing.cpp) resolves disabled sections to their identity settings on a copy of the stored edit. The overview, visible tile, filmstrip and export renderers use the same operation before constructing transforms or comparing analysis keys. Disabling Shadows & Highlights turns off both local zones and the older fixed-zone variant. Disabling Curves removes manual Scene and Display points from the render. Auto Curves can still analyze that image. Disabling Auto Curves skips the whole-photo analysis. Export recipes retain each value and switch.

## Stage 4 · Scopes and automatic display levels

The [scope implementation](../../src/waveform.mm) reads the overview's shared Metal sample buffer. One histogram calculation counts and merges RGB and luma for Scene and Display. The vectorscope records hit counts and the last sample in raster order to keep overlaps deterministic. The waveform reads the same allocation. In 0.9.3 the waveform and vectorscope use the same separable tent filter on the sampled RGB grid, with independent switches. Filtering precedes waveform interpolation or vectorscope chroma projection. The histogram reads the original grid. Qt draws the scales and labels. Each scope retains a CPU path.

The shared [waveform kernel](../../src/wave_kernel.h) colors the resolved density after filtering and binning. It keeps the common RGB component gray and mixes the remaining channel contributions with a screen blend. The single Coral & blue + palette uses `#FF4A2B`, `#57F56F` and `#267AFF` in overlay and Parade. Luma keeps the original gray response. The palette has no effect on the measured values, image rendering or other scopes.

[Auto Curves](../../src/develop.cpp) uses the entire crop, independent of pan and zoom. Its analysis grid is native through 2048 px on the long edge, otherwise one quarter of each dimension. [Metal](../../src/analysis_kernel.h) applies the grade, OpenDRT and manual Display curves, builds eight partial 4096-bin histograms per channel or for luma, then finds both 0.1% tails. Four extra bins around each cutoff protect against rounding near the boundary.

The CPU checks the selected colors in raster order, using the original population and fractional contributions for ties. With local tone or EQ enabled, the CPU also computes reference AP1 and spatial gains on the analysis grid so each candidate has its full neighborhood. The visible preview can still use Metal filters. As of 0.12.1 the CPU also applies the manual Display curves when checking candidates. The final stretch uses the resulting levels, so changing a manual curve invalidates the whole-photo analysis. The CPU export and preview analysis caches use distinct keys.

## Stage 5 · Reconstruction

LibRaw decodes the file on CPU. [Sensor buffers](../../src/sensor.mm) retain one copy of the decoded samples and clipping flags for the active photo. [Reconstruction](../../src/sensor_kernel.h) handles crop and orientation, signed black subtraction, normalization, bilinear Bayer demosaicing or Linear DNG sampling, Conservative or Guided recovery, area resampling and the clipping overlay. Its unbalanced RGB feeds the [camera transform](camera.md) directly. A change to WB during recovery triggers fresh sampling. The original clip mask remains available. Fully saturated samples still lack measured detail.

PNG and TIFF rendering keep the CPU reference. If a Metal stage fails, the renderer can retry on CPU. The Info panel reports the path used for the resulting preview.

## Verification

- All 10 configured CTest suites passed, including 18 native UI cases and 77 Olympus ORF and Linear DNG pairs. The [sensor and profile test](../../tests/test_camera_metal.cpp) checked 73,728 oriented sensor samples across the three recovery settings. The peak absolute channel error was 1.34 × 10⁻⁷. Clipping masks matched. Camera profile checks covered 225 light anchors on four cameras.
- The [preview tests](../../tests/test_preview.cpp) cover both local filters, EQ, automatic endpoints, display targets, cache invalidation and padded pans. Histogram counts matched the CPU for identical scope samples. Waveform and vectorscope results stayed within one 8-bit code, with vectorscope checks at 1×, 2× and 4×.
- Seven files supplied 61 CPU versus Metal comparisons across 116,660,470 pixels. Of these, 14,268 pixels differed, with at most one 8-bit step in any RGB channel. Automatic endpoints and sensor masks matched on the tested inputs. The D3500 NEF and its Linear DNG had 15,813 and 25,435 clipped samples respectively.
- Inputs were D3500 `DSC_5630.NEF`, `DSC_9435.dng` and `DSC_5630.dng`, XZ-2 `P8221257.ORF`, Stylus 1 `_7310009.ORF`, Z f `can-1.NEF` and matrix-only `PICT0035_ldng.dng`.
- Full-resolution 6000 × 4000 sRGB and Display P3 TIFFs from `DSC_5630.NEF` matched 0.7.0 byte for byte at Exposure +0.45, Profile EV +0.12 and Conservative recovery.

## Reproduction and diagnostics

From the [project's configured Release build](../../BUILD.md#build-on-macos), use the [renderer benchmark](renderer.cpp). Set `photo` to the D3500 NEF. Extra paths after the first file run additional image comparisons.

```sh
cmake --build build/dev --target preview_bench --parallel 6
build/dev/preview_bench --camera "$photo"
build/dev/preview_bench "$photo"
build/dev/preview_bench --recovery "$photo"
```

To require Metal in the relevant tests on a supported Mac, build the test targets first and run the following from the project directory.

```sh
ORIGIN_REQUIRE_METAL=1 ORIGIN_REQUIRE_CAMERA_METAL=1 \
ORIGIN_REQUIRE_SENSOR_METAL=1 ORIGIN_REQUIRE_SPATIAL_METAL=1 \
ORIGIN_REQUIRE_AUTO_METAL=1 ORIGIN_REQUIRE_SCOPES_METAL=1 \
ctest --test-dir build/dev --output-on-failure
```

Use `ORIGIN_PREVIEW_TRACE=1` for per-pass diagnostics. Launch the app with `--cpu-preview` to compare the photo against the reference. The waveform has its own switch. Set any of these environment variables to `1` for one launch.

| Switch | CPU work |
| --- | --- |
| `ORIGIN_SENSOR_CPU` | Sensor reconstruction only |
| `ORIGIN_SPATIAL_CPU` | Local tone and EQ gain generation |
| `ORIGIN_AUTO_CPU` | Whole-photo Auto Curves analysis |
| `ORIGIN_SCOPES_CPU` | Histogram and vectorscope |
| `ORIGIN_WAVEFORM_CPU` | Waveform |
| `ORIGIN_PROFILE_CPU` | Reconstruction, camera conversion and spatial gains |

The first four switches together approximate the stage 2 division of work. Unset switches to restore automatic selection.
