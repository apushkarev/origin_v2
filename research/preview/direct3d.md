# Direct3D 12 preview and export on Windows

Origin 0.24.0 · 28 December 2026 · [Build and reproduce](../../BUILD.md#windows-preview-checks)

## Direct3D Plus · sensor flags, camera LUTs, Auto Curves, scopes and Linear DNG

[Portable Windows x64 ZIP](../../build/windows/Origin-2-0.24.0-d3d12-plus-x64.zip) · [D3500 screenshot](../../build/windows/Origin-2-Direct3D-Plus.png)

### Measurements

Ryzen 9 7950X and RTX 5060 Ti. DSC_9435 at 1,728 × 1,152 with Guided recovery. The first three rows are medians over nine warm calls. Each scope uses the same 995,328 samples, low pass enabled, including GPU readback. Times exclude widget painting and monitor latency. The Auto Curves row includes the whole preview with Direct3D display in both runs. The profile row compares complete profile builds over the same 3,192 camera and illuminant combinations in separate runs.

| Work | CPU stage | Direct3D stage |
| --- | ---: | ---: |
| RGB waveform, 640 × 360 | 141.05 ms | 7.03 ms |
| Vectorscope, 360 × 360 at 2× | 124.41 ms | 6.36 ms |
| Find dark/light colors and render | 62.96 ms | 24.06 ms |
| Camera fit including 33³ LUT | 19.04 ms | 14.66 ms |

### Data flow and accuracy

- [Site classification](../../src/classify.hlsl) counts clipped and below-black sites and retains the upload for demosaicing. Linear DNG counts follow the active crop. Tests compare every flag on odd Bayer and linear RGB rasters. LibRaw still unpacks the file. The CPU groups connected highlight regions and prepares their color hints.
- [Camera profiling](../../src/profiling.hlsl) evaluates the radial spline on GPUs with double precision. OpenBLAS still solves the system. All 323,433 output values for P4570, Sun-50 and D50 matched the CPU. Peak error against the independent spectral probes was 7.29 × 10⁻¹⁰ in the standalone run.
- [Auto Curves](../../src/analysis.hlsl) evaluates the post-curve display codes and ranks the outer 0.1% using 4,096 bins. A four-bin margin retains nearby colors for CPU tie handling. The CPU checks candidate values in raster order. Spatial edits outside film need the reference neighborhood on the analysis grid. The tests check both modes and preserve the same endpoints across preview sizes.
- [Scopes](../../src/direct_scopes.cpp) share a GPU copy of the sample grid. Corrected samples upload on first use. The [waveform kernel](../../src/wave_kernel.h) shares the filtering, trace and palette calculations with Metal and C++. The vectorscope uses the last contributing sample for hue, regardless of dispatch order. Corrected division avoids a one-bin drift near pixel boundaries. Tests require exact histogram counts and vectorscope alpha. Qt paints axes and labels.
- [Linear DNG](../../src/direct_export.cpp) reduces signed XYZ bounds across full or fitted strips. The host calculates a single BlackLevel and exposure, then the [packing shader](../../src/dng.hlsl) rounds to 16 bits. Origin retains up to 256 MiB of XYZ strips per photo on the device and stages additional strips in host memory. The CPU builds the small sRGB thumbnail from selected samples, writes metadata and handles codecs and file I/O. The spline and DNG packer use CPU fallback if the adapter lacks double precision.

### Package verification

All nine Windows suites passed with GPU requirements enabled. The UI suite passed 41 checks and skipped eight for disabled HDR or absent optional photos. Separate preview runs passed with CPU analysis and scopes, CPU camera conversion and full CPU preview. A separate MSVC build with `ORIGIN_D3D12=OFF` also passed preview and export. All 15 configured Mac suites passed with Metal required.

The extracted ZIP launched with the Windows and offscreen Qt plugins. The D3500 preview and a fitted 1,920 × 1,280 Publish TIFF differed from their CPU references by at most one 8-bit and one 16-bit step respectively. The 6,000 × 4,000 XYZ DNG matched the previous Studio file byte for byte and reopened as Linear DNG. The 10-bit JPEG XL export passed. Windows rejected HDR. Color and scaling on a physical Windows monitor still need a visual check.

## Direct3D Studio · spatial filters, Trichromate and export

[Portable Windows x64 ZIP](../../build/windows/Origin-2-0.24.0-d3d12-studio-x64.zip) · [D3500 screenshot](../../build/windows/Origin-2-Direct3D-Studio.png)

### What runs where

- [Spatial filters](../../src/direct_spatial.cpp) share the [filter equations](../../src/spatial_kernel.h) with Metal. Guarded Guided uses a guide in scene stops and up to two cached radii. The six EQ bands use a luminance pyramid. Adjusting an amount can reuse the guide and pyramid. Changing exposure or contrast invalidates the affected guide. Large strips discard the cache after use.
- [Film simulation](../../src/direct_film.cpp) runs the scene adjustments and Pre-simulation CAT before the film curve. The [shader](../../src/film.hlsl) uses the [generated Trichromate equations](../../cmake/FilmHlsl.cmake), calibrated shaper, tricubic 33³ Oklab lookup, presentation and trims. The final Scene curve and Post-conversion CAT run afterward. [Preview and file output](../../src/display_pass.hlsli) share OpenDRT, manual Display curves and the final automatic stretch.
- [Export](../../src/direct_export.cpp) keeps the intermediate RGB camera and film strips on the GPU. The strip planner fits whole rows, filter support, EQ alignment and bicubic taps into a 16,777,216-pixel working limit. With a fixed-height strip, the middle of the 6,000 × 4,000 chart exceeded that limit when the 1% frequency band was enabled. The new planner reduces the number of output rows while preserving the margin. If a pass fails, Origin restarts the whole photo on CPU.
- [Fit](../../src/export.hlsl) resamples in linear light. The two scene formats keep linear AP1 through Fit. Scene TIFF applies ACEScct, while Open EXR copies float32 samples before ZIP compression. Linear DNG uses conversion-only XYZ D50 and bypasses all creative edits. [Publish](../../src/publish.hlsl) runs at the final display dimensions with the [same filter math](../../src/publish_kernel.h) as the CPU and Metal. RGB output supports 8, 10, 12 and 16-bit packing. Windows stays SDR-only.
- In the Studio build the CPU handled LibRaw unpacking, clip analysis, fitting profiles, choosing Auto Curves endpoints, scope drawing, Qt presentation, DNG range packing, codecs and file I/O. Previews retain CPU copies for histogram data and mixed rendering. Fit with Publish assembles the final floating-point strips before sharpening across strip boundaries. Preview and export workers share the [Direct3D queue](../../src/direct3d.cpp).

### RTX 5060 Ti timings

Nikon D3500 DSC_9435 with Guided recovery. Each preview row below covers 24 warm slider changes at 1,728 × 1,152. Camera and display stayed on Direct3D in both runs. Each CPU column switches only the named stage. The times include obtaining scope samples and preparing the Qt image. They exclude widget painting and monitor latency.

| Slider and active edits | CPU median | Direct3D median | CPU p95 | Direct3D p95 |
|---|---:|---:|---:|---:|
| Shadows with Highlights and all six EQ bands | 42.03 ms | 12.64 ms | 42.62 ms | 30.76 ms |
| Film Density with Pre-simulation CAT and a curve | 105.15 ms | 27.08 ms | 116.55 ms | 28.57 ms |

The [export measurement](../../tests/test_export.cpp) used the same chart, shadow and highlight correction, two EQ bands, film and a pre-simulation curve. Both versions wrote uncompressed sRGB TIFFs. The Fit row includes Publish. These are single runs with a decoded RAW and the camera profile already available. Timing includes encoding and disk writes. Errors compare every RGB value in 16-bit code steps.

| Output | CPU | Direct3D | Mean absolute error | Largest difference |
|---|---:|---:|---:|---:|
| 6,000 × 4,000 | 6.002 s | 0.689 s | 0.009264 | 10 |
| 1,920 × 1,280 | 6.071 s | 0.476 s | 0.005063 | 1 |

### Verification

- All nine Windows suites passed with Direct3D required, including 41 UI cases with eight optional cases skipped. All eight Mac suites passed with Metal required. Independent CPU overrides passed for spatial filters, film and export. Tests force GPU strip failures and check that the resulting pixels match the CPU reference.
- All 68 [film and paper pairs](../../tests/test_film.cpp) ran on the GPU. The largest AP1 channel error divided by `1 + abs(reference)` was 3.732 × 10⁻⁶ and the mean was 6.176 × 10⁻⁸. The final preview frames in both slider tests stayed within one 8-bit step of the CPU.
- The [export suite](../../tests/test_export.cpp) covers geometry, local edits, film, conversion-only DNG, ACEScct, SDR formats, RGB tails at each precision and the Export renderer switch in [Qt](../../tests/test_window.cpp). On the synthetic target, the maximum XYZ error was 0.00006654 for a DNG step of 0.00013098. The ACEScct film mean difference was 0.004385 of a 16-bit step.
- The extracted ZIP ran with both Qt Windows and offscreen plugins. The offscreen D3500 capture matched the preceding Sensor build exactly. Against the CPU, 59 of 4,104,000 channel values differed, each by one step. The default Fit 1920 TIFF differed by at most one 16-bit step from CPU. The forced CPU TIFF matched the preceding version byte for byte. The packaged app also produced 10-bit JPEG XL through the Direct3D renderer and rejected HDR. Physical monitor color and interactive scaling remain unverified.

## Sensor reconstruction and recovery · previous build

[Portable ZIP](../../build/windows/Origin-2-0.24.0-d3d12-sensor-x64.zip) · [D3500 screenshot](../../build/windows/Origin-2-Direct3D-Sensor.png)

The [Direct3D sensor pass](../../src/sensor.hlsl) shares [parameters](../../src/sensor_params.h), [sampling](../../src/sensor_kernel.h) and [recovery](../../src/recovery_kernel.h) with Metal. It subtracts black per site, preserves negative noise, demosaics Bayer samples or normalizes linear RGB, and repairs flagged channels before white balance. It respects both the camera orientation and the edit, including perspective, crop, quarter-size CFA averaging and fractional Fit. Zoom and pan strips use whole-image coordinates.

LibRaw decoding, site flags and the low-resolution connected-component map for broad highlights stay on the CPU. The [worker](../../src/direct3d.cpp) uploads those immutable planes once per photo cache. Guided reconstruction uses the map when available and otherwise uses the same local 9 × 9 donor search and conservative fallback as the CPU. With recovery enabled, a change in WB recomputes the samples from these planes. Profile EV or a light change with fixed WB can reuse RGB. The [camera pass](../../src/camera.hlsl) reads the reconstructed RGB directly on the GPU. Only the original clipping bitset and error status come back from reconstruction during preview. A copy of the subsequent AP1 output is still needed for CPU processing.

### Measurement on the RTX 5060 Ti

Nikon D3500 DSC_9435, 1,728 × 1,152, measured Sun, Guided recovery, sRGB, film off. The [benchmark](../../tests/test_preview.cpp) changed sampled red gain from 0.88 to 1.11 times the as-shot gain in steps of 0.01. Each path started with a warmed cache. All 24 Direct3D changes reused the uploaded RAW. Camera conversion and display ran on the same GPU in both tests.

| Sensor processing | Median render | 95th percentile |
|---|---:|---:|
| CPU | 86.59 ms | 93.24 ms |
| Direct3D 12 | 22.60 ms | 23.52 ms |

This is a 3.83× speedup for the complete warm render including scope samples and Qt canvas conversion. Decode took 582.15 ms and the first preview after decode took 266.58 ms. Warm Profile EV and Scene Exposure medians were 19.41 and 9.51 ms. The chart measures an ordinary photo workload. Recovery on a large clipped region can cost more. The test excludes widget painting and monitor latency.

### Verification

- The [shared sensor cases](../../tests/sensor_cases.h) checked camera RGB against the CPU before profiling. For 460,800 oriented samples the maximum absolute error was 3.991 × 10⁻⁷. For 110,979 samples covering an isolated clipped channel, a broad colored highlight and a fully clipped core, it was 6.676 × 10⁻⁷. All clipping masks matched. Independently rendered subregions matched the corresponding whole-frame pixels.
- The preview tests cover all four Bayer patterns, signed data, Linear DNG, Off, Conservative, Guided, incremental pans and mixed CPU/GPU fallback. The Windows geometry tests also required Direct3D at Fit and zoom. All nine Windows and eight macOS test suites passed. The Windows UI suite passed 41 cases and skipped eight optional cases.
- The extracted package ran with the Windows and offscreen Qt plugins. Of 4,104,000 RGB values in matching offscreen screenshots, 59 differed from CPU and 20 differed from the previous Direct3D build. The largest difference was one 8-bit step. A 1,920-pixel 16-bit uncompressed TIFF matched the previous package byte for byte. That version used CPU file export and disabled HDR. Interactive monitor presentation still needs a desktop check.

## Camera conversion · previous build

[Portable ZIP](../../build/windows/Origin-2-0.24.0-d3d12-camera-x64.zip) · [Windows screenshot](../../build/windows/Origin-2-Direct3D-Camera.png)

The [camera shader](../../src/camera.hlsl) shares the [NN-B and JzAzBz kernel](../../src/camera_kernel.h) and [parameter packing](../../src/preview_params.h) with Metal. The CPU still fits each camera and light pair, decodes the RAW, demosaics, restores highlights and samples the viewport. For preview pixels, the GPU applies WB, Profile EV, Planckian tint, the 19-term NN-B fit, the full 4 × 4 × 4 Catmull–Rom lookup on the 33³ grid and linear AP1 conversion. It blends to the signed linear matrix near the profile limits. Embedded-matrix Linear DNGs bypass the profile cube.

The [worker](../../src/direct3d.cpp) retains two light tables keyed by profile ownership. Each scene owns its unbalanced camera RGB and AP1 buffers. A WB change reuses camera RGB only if recovery is off. The [scene cache](../../src/develop.cpp) invalidates the samples on geometry, viewport, resolution or recovery changes. The display shader reads the AP1 buffer directly. A CPU copy of AP1 is still needed for the film-input histogram, spatial filters and Trichromate. Ill-conditioned scope samples outside film mode are checked against the original camera transform in double precision.

### Timings

Nikon D3500 DSC_9435, 1,728 × 1,152, Sun, As shot, Guided, sRGB, film off. Each path warmed its own cache before 24 changes from −0.60 to +0.55 EV. The RTX 5060 Ti ran both GPU stages. The test measured rendering through the Qt canvas, excluding painting, scope drawing and physical display latency.

| Control | Camera conversion | Display | Median | p95 |
|---|---|---|---:|---:|
| Profile EV | CPU | Direct3D | 196.99 ms | 202.24 ms |
| Profile EV | Direct3D | Direct3D | 19.44 ms | 20.20 ms |
| Scene Exposure | Cached CPU AP1 | CPU | 62.40 ms | 64.05 ms |
| Scene Exposure | Cached GPU AP1 | Direct3D | 9.41 ms | 10.08 ms |

All 24 Profile EV changes reused RGB. The CPU comparison includes its original camera sampling work. The 10.1× gain covers the complete render and cache change. RAW decode took 580.14 ms and the first preview after decode took 309.61 ms.

### Checks

- [Camera test](../../tests/test_camera_direct3d.cpp) and [common inputs](../../tests/camera_cases.h) covered 58 camera entries and 3,307 camera–light combinations. The 5,205,218 samples include signed colors, neutrals, bright values and reproducible random patches with and without gains and a tint matrix. All per-pixel extension flags matched. The error metric is the largest absolute AP1 channel error divided by the greater of one and the peak absolute reference component. The weighted mean was 2.03 × 10⁻⁷ and the maximum was 2.61 × 10⁻⁵ or less.
- The D3500 render differed by at most one 8-bit code step. Matched offscreen screenshots differed in 49 of 4,104,000 RGB values, each by one. Maximum normalized scene-scope error on the signed stress ramp was 0.000256 or less against the existing 0.001 bound.
- Windows passed all eight suites with both GPU stages required. The CPU-camera override and full CPU override passed separately. macOS passed all eight Metal suites. The extracted Windows package launched with the native and offscreen Qt plugins. A 1,920-pixel, 16-bit uncompressed SDR TIFF matched the previous release byte for byte. HDR remained disabled. Physical display behavior and interactive latency still need desktop validation.

## First preview pass · initial build

The Windows renderer accepts the same signed, linear AP1 pixels and curve segments as Metal. The CPU reconstructs RAW samples, applies the camera matrix and 33³ correction, and computes spatial gains. With film enabled it also grades the film input and performs the simulation. The [preview shader](../../src/preview.hlsl) applies the remaining scene grade, manual scene curves, CAT, OpenDRT, manual display curves and automatic endpoints. The shader also generates the optional skin monitor and samples for the CPU scopes. Output is SDR. Publish and file export stay on the CPU.

The [Direct3D worker](../../src/direct3d.cpp) chooses a [high-performance hardware adapter](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_6/nf-dxgi1_6-idxgifactory6-enumadapterbygpupreference). The immutable AP1 buffer lives with its scene. The viewer and filmstrip share a serialized compute queue, scratch buffers and a fence. A single [readback](https://learn.microsoft.com/en-us/windows/win32/direct3d12/readback-data-using-heaps) supplies Qt with packed pixels, scope samples and any overlay. Panning renders exposed strips and reuses overlap. A failed device, shader or dispatch, non-finite output or input larger than 16,777,216 pixels uses CPU fallback. The UI identifies the active renderer in Photo info.

## Measurement

NVIDIA GeForce RTX 5060 Ti, driver 32.0.16.2147, MSVC 2022 x64 Release, Qt 6.11.1. The fixture was the Nikon D3500 DSC_9435 chart, sRGB, camera defaults, film disabled, 1,728 × 1,152. The [benchmark](../../tests/test_preview.cpp) timed 24 successive changes to Scene Exposure per renderer from −0.60 to +0.55 EV. Both paths included the scope sample array and Qt canvas conversion. These timings exclude widget painting, rendering the scope plots and display latency.

| Warm exposure render | Median | 95th percentile |
|---|---:|---:|
| CPU | 61.93 ms | 63.62 ms |
| Direct3D 12 | 9.30 ms | 9.65 ms |

RAW decode took 583.90 ms. The first preview after decode took 387.70 ms, including 23.21 ms inside the Direct3D pass after device initialization. The first AP1 upload was 23,887,872 bytes. All 24 warm renders reused it. Each frame read back 43,919,108 bytes, including 35,831,808 bytes of scope samples. This makes scope processing on the GPU a useful way to reduce traffic in a later pass.

## Accuracy and remaining work

- At 0 and +0.55 EV the chart differed by at most one 8-bit code step per channel. Maximum absolute normalized scene and display scope errors were 8.95 × 10⁻⁸ and 6.56 × 10⁻⁷ or less.
- The signed stress test exposed cancellation when a very small channel remains beside bright saturated channels. The GPU marks those samples in a bit mask and the CPU reevaluates only their scene coordinates in double precision. Explicit clamps keep the log scope endpoints exact. The peak scene error on the ramp fell from 0.00304 with strict GPU arithmetic to 0.000247 or less, under the existing 0.001 limit.
- The [portable app](../../build/windows/Origin-2-0.24.0-d3d12-x64.zip) opened the RAW using the Windows and offscreen Qt plugins in a noninteractive session. Matched offscreen screenshots differed in 32 of 4,104,000 RGB values, all by one step. The package exported SDR TIFF and rejected an HDR request.
- Testing did not cover physical monitor color, Windows desktop scaling or end-to-end mouse latency. Qt reported a DPI awareness warning in the noninteractive Windows session. The integrated GPU was enumerated but the measurements used NVIDIA. Forced CPU preview passed separately.
