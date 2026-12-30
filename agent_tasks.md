# Origin v2 · Agent task log

The newest work is at the end. The [user guide](MANUAL.md) covers operation and the [plan](PLAN.md) describes the pipeline. The entries through 0.16.0 summarize our earlier discussion, the [SSF Works log](../ssf_works_v2/agent_tasks.md) and Origin history. Dates group related requests by local workday.

## Terminology and code

| Term used in the app or discussion | Meaning in Origin | Implementation |
|---|---|---|
| SSF, development profile | SSF Works exports sensitivity curves and measured lights. Origin fits NN-B and C² PHS on demand. | [profile.cpp](src/profile.cpp) · [profiling.cpp](src/profiling.cpp) · `Profile`, `Anchor`, [camera library](config/data/cameras/) |
| Studio and RAW-to-ACES profiles | Studio SSFs come from chart measurements. RAW-to-ACES supplies measured RGB spectra. Origin uses one active revision per camera, with additional files available for explicit selection through SSF Works. | [Import tool](tools/import_rawtoaces.py) · [active index](config/data/cameras/index.json) · [file matching](src/raw.cpp) |
| C² Polyharmonic Spline | Cubic radial kernel with an affine tail for the residual in normalized JzAzBz. The 33³ LUT holds the sampled correction for one camera and light. | [Spline solver](src/profiling.cpp) · [CPU](src/profile.cpp) · [Metal](src/camera_kernel.h) |
| Temporary Nikon profiles | D3400 and D5600 use D3500 sensitivity curves while keeping their own sensor limits and WB. | [Camera index](config/data/cameras/index.json) · [model mapping](src/raw.cpp) · [test profile source](src/profile.cpp) · `Profile::testSource` |
| Scene light, illuminant | Selects the spectral transform. As shot, Follow source and Sampled control camera RGB gains. | [inspector.cpp](src/inspector.cpp) · `conversion`, [raw.cpp](src/raw.cpp) · `RawPhoto::gains`, `lamp`, `wbMode`, `sampledGains` |
| Profile EV, placement | Visible gain on balanced camera RGB before the NN-B fit and 33³ JzAzBz LUT. Scene Exposure is a separate gain after conversion. | [develop.cpp](src/develop.cpp) · `CameraTransform`, [camera_kernel.h](src/camera_kernel.h), `place` and `ev` |
| Shadow protection, black point margin | Evaluate dark RGB at a common temporary gain and remove it from the profile result. Blend toward the signed matrix when the predicted XYZ is near its training floor. RAW black and white levels stay unchanged. | [Anchor::xyz](src/profile.cpp), [profileLinear](src/camera_kernel.h), [export metadata](src/raw.cpp) · `shadow-scale-v1` |
| Scene tone, local tone, EQ | RGB and Y contrast share a pivot. Guarded Guided shapes shadows and highlights. The equalizer adjusts six bands of log luminance. | [scene.cpp](src/scene.cpp) · `SceneTone`, `Equalizer`, [localtone.cpp](src/localtone.cpp), [spatial_kernel.h](src/spatial_kernel.h) |
| CAT, creative white balance | Bradford chromatic adaptation in linear AP1. Pre-simulation CAT affects the film input. Shared Post-conversion CAT affects the final scene before OpenDRT. | [develop.cpp](src/develop.cpp) · `creativeCat`, `SceneGrade`, `Output`. Film uses `preCatOn/preTemp/preTint`. Shared uses `catOn/temp/tint`. |
| Photo curve before, pre-sim curve | The master and RGB channel curves ahead of the film response. Origin uses −8 to +4 EV about 18% grey. Trichromate's editor uses ACEScct. | [film.cpp](src/film.cpp) · `FilmPass::apply`, [film_kernel.h](src/film_kernel.h), `film.before`, `preScene`, `Frame::preFilm` |
| Update film LUTs | The external Trichromate library holds the film and print combinations. Origin checks the full set and keeps it loaded until exit. | [Update Trichromate.command](<Update Trichromate.command>), [film_assets.py](cmake/film_assets.py), [filmRoot](src/profile.cpp), [FilmLibrary](src/film.cpp) |
| Look preset, Shaper, Density | The calibrated print response feeds the Oklab LUT. Shaper sets the print luminance blend. Density changes normalized brightness in EV before trims. | [film.cpp](src/film.cpp) · `parameters`, `FilmKey`, [Trichromate renderer](../trichromate_dev_v2/native/ofx/look.cpp), `shaperStrength`, `densityOffset` |
| Scene curve, DRT, Display curve, Auto Curves | Final manual scene adjustment, final CAT, OpenDRT, manual display adjustment, then automatic endpoints. | [preview_kernel.h](src/preview_kernel.h) · `sceneGrade`, `beforeDisplay`, `finishDisplay`, [autocurve.cpp](src/autocurve.cpp) |
| Open button, folder picker | Allow one picker at a time, release the native sheet and finish progress when the worker returns. | [openpanel.mm](src/openpanel.mm) · `Window::chooseNativeFiles`, [window.cpp](src/window.cpp) · `chooseFiles`, `fileJob` |
| Open folder, skipped files | The first readable RAW starts the viewer. A bounded pool reads embedded JPEG and RGB previews, preserves file order and reports partial failures. | [window.cpp](src/window.cpp) · `Window::importPhotos`, [raw.cpp](src/raw.cpp) · `RawPhoto::thumbnail`, `checkHeader`, `checkOpcodes` |
| Filmstrip refresh, paste edits | Each destination gets a separate RAW render. The viewer supplies the active photo. The background pool prioritizes visible edits and skips superseded results. | [window.cpp](src/window.cpp) · `Window::paste`, `queueThumbnail`, `refreshThumbnails`, `startThumbnail`, [raw.cpp](src/raw.cpp) · `RawPhoto::filmstripPreview` |
| Release packages, DMG, setup EXE, portable ZIP | `PROJECT_VERSION` names the three local files in `build/release`. The Mac tool deploys Qt, stages the libraries and tests the mounted image. `tools/build_windows.cmd <QtPath> --release` builds both Windows formats from one staged copy. | [Build guide](BUILD.md#github-release-packages) · [Mac](tools/package_macos.py) · [Windows](cmake/WindowsRelease.cmake) · [Installer](cmake/Origin.iss) · [Data checks](cmake/ReleaseData.cmake) |
| Origin menu, Check for Updates, daily checks | The logo menu provides the version and GitHub link. Installed releases add native opt-in checks. `prepareForUpdate` protects active operations and writes pending sidecars before restart. | [Window](src/window.cpp) · [Sparkle](src/updates.mm) · [WinSparkle](src/updates_win.cpp) · [Manual](MANUAL.md#updating-origin) |
| Appcasts, signed downloads | `macos.xml` and `windows.xml` on the latest stable GitHub release identify the versioned DMG and installer. One version covers the app and film library. The portable ZIP uses manual replacement. | [SDKs](cmake/UpdateSDK.cmake) · [Public key](config/update-key.pub) · [Feed generator](tools/update_feeds.py) · [Signing](BUILD.md#sign-updates-for-github-releases) |
| DirectX, Direct3D 12, D3D12 | Windows preview, film, local adjustments and file rendering. Click the filename to check the backend. Use `ORIGIN_PROFILE_CPU=1` for CPU camera conversion or `--cpu-preview` for the full CPU reference. | [Host](src/direct3d.cpp) · [Camera](src/camera.hlsl) · [Display](src/preview.hlsl) · [Shared parameters](src/preview_params.h) · [Tests](tests/test_preview.cpp) |
| Direct3D spatial filters | Guarded Guided and frequency equalizer on cached linear AP1. `ORIGIN_SPATIAL_CPU=1` selects the CPU implementation. | [Filter passes](src/direct_spatial.cpp) · [Shared equations](src/spatial_kernel.h) |
| Trichromate on Direct3D | Film and print transform with pre-CAT, curves, shaper, Oklab cube and trims. `ORIGIN_FILM_CPU=1` forces CPU film. | [Photo kernel](cmake/FilmHlsl.cmake) · [Film shader](src/film.hlsl) · [Host](src/direct_film.cpp) |
| Direct3D Plus, sensor flags | Pixel clipping and below-black counts on Windows. The GPU keeps the upload for reconstruction. | [Site shader](src/classify.hlsl) · [Sensor setup](src/raw.cpp) · `RawPhoto::classifySites` |
| Direct3D camera fit | The CPU solves for the NN-B and spline coefficients. Double-precision adapters evaluate the 33³ LUT. | [Fit](src/profiling.cpp) · [Spline shader](src/profiling.hlsl) · `ORIGIN_FIT_CPU` |
| Auto Curves · Direct3D 12 + CPU | GPU sample ranking after manual curves, then precise endpoint evaluation. | [Ranking](src/analysis.hlsl) · [Host](src/direct_analysis.cpp) · `RawPhoto::autoLevels` |
| Direct3D scopes | Histogram, low-pass waveform, RGB parade and vectorscope with skin isolation. | [Host](src/direct_scopes.cpp) · [Compute](src/scopes.hlsl) · [Shared waveform](src/wave_kernel.h) |
| Direct3D Linear DNG packing | Image-wide signed XYZ range and 16-bit rounding, with a limit on resident strips. | [DirectDng](src/dng.h) · [Packing](src/dng.hlsl) · [Container](src/output.cpp) |
| Origin 2 wordmark | Header text beside the cut-out O. The numeral inherits the title font and keeps its gray color. | [Window::header](src/window.cpp) · [QLabel#brand](assets/style.qss) |
| Direct3D · Auto, Direct3D Studio | Windows automatic export renderer and the portable build that includes it. `--cpu-export` selects reference output. | [Strip planner](src/develop.cpp) · [Compute](src/direct_export.cpp) · [Fit and packing](src/export.hlsl) · [Publish](src/publish.hlsl) |
| Reconstruction, sensor, demosaicing | Convert Bayer or linear RGB sites to signed camera RGB, restore clipped channels and sample the viewport. `ORIGIN_SENSOR_CPU=1` keeps reconstruction on CPU while allowing GPU camera conversion and display. | [Shared sampling](src/sensor_kernel.h) · [GPU parameters](src/sensor_params.h) · [Direct3D](src/sensor.hlsl) · [Metal](src/sensor.mm) · [Sensor checks](tests/sensor_cases.h) |
| Preview, scopes, filmstrip | Fit and zoom share camera data. The waveform, histogram and vectorscope read the frame. The skin monitor is a viewer overlay. | [window.cpp](src/window.cpp) · `Window`, [scopes.cpp](src/scopes.cpp), [preview.mm](src/preview.mm), [skin_kernel.h](src/skin_kernel.h) |
| Tools tabs and Photo info | Geometry is the empty third tab. Publish is the last tab. The filename opens a floating window with metadata and the live camera RGB readout. | [inspector.cpp](src/inspector.cpp) · `geometryTab`, [window.cpp](src/window.cpp) · `PhotoCaption`, `PhotoInfo`, `Window::showPhotoInfo`, `updatePhotoInfo`, `inspect` |
| Highlight recovery, Guided, Conservative | Repair flagged camera channels before profiling. Guided is the default in [Edit](src/processing.h). It uses a consistent unclipped rim and the last surviving channel for broad colored highlights. J shows the original flags. Shadows/Highlights is a separate tone control. | [raw.cpp](src/raw.cpp) · `RawPhoto::buildHighlightMap`, `RawPhoto::recover`, [recovery_kernel.h](src/recovery_kernel.h) · `highlight::rimColor`, `fromRim`, `recover`, [sensor_kernel.h](src/sensor_kernel.h) · `sampleAt` |
| DxO highlight ceiling, detected clipping level | A shared RGB ceiling below declared white sets the clipping flags. Recovery fades in below that level. The declared white still sets the conversion scale. | [raw.cpp](src/raw.cpp) · `dxoCeiling`, `RawPhoto::flagLevels`, `inferredFileCeiling` · [recovery_kernel.h](src/recovery_kernel.h) · `highlight::shoulderMask` · [Photo info](src/window.cpp) · `Window::describeRaw` |
| Bypass, reset, edit JSON | Bypass retains stored controls. Reset restores defaults. Source sidecars end in `.origin.json`. | [processing.cpp](src/processing.cpp) · `Catalog::effective`, `resetGrade`, [edits.cpp](src/edits.cpp) · `restoreSettings`, [controls and help](assets/settings.json) |
| TIFF (scene), Open EXR, Conversion only, With corrections | AP1 masters stop before OpenDRT. Conversion only retains camera settings, framing and Fit. With corrections includes the scene grade and film. | [Dialog](src/exportdialog.cpp) · [ExportOptions](src/output.h) · [developOutput](src/develop.cpp) · [encodeExr](src/output.cpp) |
| Export selected, batch export | Assign names in filmstrip order and export each photo at its chosen size in a bounded worker pool. Report failures together. | [window.cpp](src/window.cpp) · `Window::exportSelection`, `Window::exportFiles`, `photoWorkers`, [output.cpp](src/output.cpp) · `nextExportPath`, `exportPathAvailable` |
| Publish, web sharpening | Inspect a fitted display export at actual pixels and compare with the clean resize. | [Inspector](src/inspector.cpp) · `publishSize`, [Window](src/window.cpp) · `renderPublish`, [development](src/develop.cpp) · `PublishSource` and `developOutput`. |
| High Pass, Lighten, Darken, Texture, Global | Four output-pixel effects and final blend, gated by Web sharpening. Texture is the Surface Blur detail layer. | [Filter reference](research/publish/README.md) · [shared CPU and Metal filter](src/publish_kernel.h) · [GPU dispatch](src/preview.mm). |
| Fit image, long edge, Bicubic Smoother | Limit the longer side of each oriented crop, keeping smaller inputs intact. | [exportdialog.cpp](src/exportdialog.cpp) · `exportFit`, [output.cpp](src/output.cpp) · `ExportOptions::fittedSize`, [fit.cpp](src/fit.cpp) · `FitPlan`, [Metal kernels](src/fit_kernel.h), [develop.cpp](src/develop.cpp) |
| HDR output, PQ, EDR | macOS only. OpenDRT renders P3-D65 in BT.2020 at up to 1,000 nits. PQ is ST 2084. The waveform reads nits before the Mac viewer rolls off highlights to fit its EDR headroom. | [HDR](MANUAL.md#hdr-photographs) · [drt_kernel.h](src/drt_kernel.h), [hdr_kernel.h](src/hdr_kernel.h), [wave_kernel.h](src/wave_kernel.h), [edr.mm](src/edr.mm), [monitor.metal](src/monitor.metal) |
| Linux x86-64 · amd64 · Gentoo | CPU and SDR test build for glibc with system Qt 6.12.1. The portable archive and DEB share an `origin2-test` tree. No Linux update feed. | [Build](BUILD.md#gentoo-x86-64-test-build) · [Packaging](tools/package_linux.py) · [Data](cmake/ReleaseData.cmake) |
| Windows x64 build, portable ZIP | MSVC, Qt, LP64 OpenBLAS and SDR export. Copy the complete CPU or Direct3D application folder. | [Prepare source](tools/pack_windows.py) · [Build](tools/build_windows.cmd) · [Dependencies](cmake/WindowsDeps.cmake) · [Deploy](cmake/WindowsPackage.cmake) · [Instructions](BUILD.md#build-on-windows-x64) |
| SDR-only output | Preview and export a saved HDR grade in sRGB while preserving the source edit’s HDR setting until a new space is chosen. | [output.h](src/output.h) · `hdrOutputEnabled`, [processing.cpp](src/processing.cpp) · `Edit::displayTarget`, [output.cpp](src/output.cpp) · `validateDisplayTarget` |
| JPEG XL precision, AVIF | JPEG XL stores 10-, 12- or 16-bit RGB, with separate HDR and SDR preferences. AVIF uses 10-bit YUV. Both export directly from the floating-point grade. | [exportdialog.cpp](src/exportdialog.cpp) · [develop.cpp](src/develop.cpp), [preview_kernel.h](src/preview_kernel.h), [output.cpp](src/output.cpp), [AVIF build](cmake/build-avif.sh) |
| Linear DNG, scene TIFF, rendered export | DNG stops at XYZ D50 conversion. AP1/ACEScct TIFF includes the scene grade. Display files include OpenDRT and final curves. | [develop.cpp](src/develop.cpp) · `RawPhoto::exportImage`, [output.cpp](src/output.cpp), [exportdialog.cpp](src/exportdialog.cpp) |

## 2026-12-19

### From camera research to a RAW developer

- Chose NN-B and JzAzBz HRBF corrections for camera profiles after comparing the CMP target, measured skin and other materials. Kept Profile EV visible to control the exposure seen by the nonlinear camera transform. The later Oklab choice applies to film simulations.
- Designed the Qt workspace from the [mockup](mockup.html). Grouped illuminants into Planckian, fluorescent, blue-pump LED, special LED, D50 and measured daylight including blue sky. Moved scopes above the controls and curves into Adjust.

## 2026-12-20

### RAW conversion, white balance and grading

- Built the native editor and tested the first SSF Works profile on Nikon D3500 DSC_9435. Added NEF, ORF, mosaic and integer Linear DNG, camera framing, folder import, edit sidecars, multi-photo paste and hold-to-compare.
- Separated camera gains from Scene light. As shot is the default. Follow source links gains to the selected lamp. Sampling reads the original camera channels. Added Stylus 1 and XZ-2 profile support.
- Split Y and RGB contrast, added both saturation controls, curve endpoint dragging, gentler tonal zones and six frequency bands. Compared Surface Blur with Guarded Guided for local shadow and highlight corrections.

### Preview and GPU migration

- Matched Fit to physical display pixels, reused pan overlap and rendered visible tiles with filter margins. Migrated preview, camera conversion, sensor reconstruction, spatial filtering and analysis to Metal. Kept the CPU reference path. Added two mutually exclusive Auto Curves modes.

## 2026-12-21

### Local tone, export and monitoring

- Retained Guarded Guided at a 0.55 EV threshold. The retired Surface Blur used a triangular range weight over log Y with 1.10 EV support and a black guard from −10 to −6 EV. See commit `0fa5502` and the [original notes](../ssf_works_v2/agent_tasks.md#origin-v2--retiring-surface-blur) for the implementation.
- Added full-resolution batch export, TIFF, JPEG, JPEG XL and conversion-only Linear DNG. Persisted choices, matched preview and export color, fixed paste and slider interaction, and updated filmstrip thumbnails after edits. Kept source autosave separate from DNG delivery.
- Made grading sections switchable. Added the separate waveform window, Coral and Blue + palette, low-pass monitoring and skin-hue false color. Viewer overlays stay out of exports.

### Trichromate integration

- Migrated the Trichromate GUI and OFX film lookup to Oklab and brought the rendering into Origin's Film tab on Metal. Deferred Photoshop. Added film selection, pre-curve, print tuning, look preset, trims, master bypass and shared controls.
- Removed redundant exposure and Black Out overrides. Fixed dropped previews during Density drags and clarified which controls depend on normalization.

## 2026-12-22

### Windows feasibility

- Discussed a shared C++/Qt source tree and a Windows x64 build and debug workflow over local SSH. The proposed sequence starts with CPU validation on the PC before Direct3D. Windows implementation remains open.

## 2026-12-23

### Output, curves and film behavior

- Added AP1/ACEScct TIFF and separate camera and Trichromate data folders. Made waveform the default. Compared Gold 200 and Portra Endura on `_A210807`. The source TIFF already included a film pass.
- On `_A170200`, white balance placement and different curve coordinates explained most of the discrepancy with Trichromate. Moved the scene grade ahead of film. Kept linear AP1 and the EV curve grid after the [scene transfer comparison](research/scene-transfer/README.md). Moved Auto Curves after manual Display curves to avoid stretching twice.
- Investigated excessive shadow saturation on PA071546. Separated the full calibrated lookup from the adjustable print luminance blend. Rebuilt 68 film and paper pairs with multi-exposure training and automated deep-black handling. [Print study](../trichromate_dev_v2/docs/print-presentation.md)
- Compared APU_3972 and APU_4009. Adopted the smoother luminance blend in Origin, Trichromate and OFX. Shaper moved from 0.16 through 0.35 to the requested 0.50 default.

## 2026-12-24

### Presentation experiment, controls and Canon cameras

- Exposed Grey anchor and Shaper for A/B testing on `main_experimental_shaper`. Rebuilt 0.12.1 separately from main for comparison. Added Reset all adjustments and the shared Enable film switch to both tabs. Replaced the WB dropdown with three buttons and fixed low-contrast highlighting.
- Built Canon R5 Mark II and R6 Mark II development profiles from the supplied RAW-to-ACES SSFs. Added CR3 recognition and DxO framing in 0.16.0. Verified seven RAW/DNG pairs. Both use scale 2 pending a measured exposure reference.

### Project records

- Started this dated Origin log under [.codex/rules.md](.codex/rules.md). Summarized the earlier decisions and mapped the vocabulary used in our discussions to controls, files and saved settings.

### Origin 0.17.0 · Shaper and two CAT positions

- Requested removal of Presentation after the A/B test and a way to compare chromatic adaptation before and after film. Restored Shaper to the expanded Look preset with default 0.50. Normalized grey is fixed at 0.18. Saved strengths carry over. If the former Presentation switch was off, the saved grade loads with its effective bypass value of 0.50.
- Added independent Film → Pre-simulation CAT after scene grading and before the pre-curve. Film bypass and reset include it. The shared Post-conversion CAT follows the final Scene curve just before OpenDRT. Older CAT settings stay with that control. Earlier grades can render differently. Both controls default to 6000 K and zero tint and have independent reset and bypass.
- Updated CPU and Metal preview, cache keys, spatial guides, scopes, thumbnails, export, example gallery, sidecars, the [guide](MANUAL.md#film) and [plan](PLAN.md). Installed the [signed app](<build/Origin 2.app>) on `main_experimental_shaper` and preserved [0.16.0](<build/previous-0.16.0/Origin 2.app>). Camera and film libraries were left alone.
- Tested all four switch combinations on `_A170200.ORF` with Gold 200, Portra Endura, Shaper 1, 8350 K and +33 tint. Pre-simulation CAT changed 32,400 of 32,400 film-input samples. The shared CAT changed zero film-input samples. All four previews differed and CPU vs Metal differed by at most one 8-bit code. The source edit file was unchanged.
- All 13 suites passed across two runs, including 32 UI cases, 68 looks, export and 77 Olympus pairs. A focused test run exposed a dependency on a window closed by a previous test. Fixed the setup and reran it in that order.
- Two synthetic HDR pixels showed log-scope differences up to 0.00304 with two over-range channels. The Metal camera stage contributes rounding before the final CAT cancels most of the third channel. The stress test now caps both linear AP1 error (0.0001) and normalized log error (0.004) in that case. Observed maximum linear error was 0.000061 there. A separate same-input test enforces the original 0.001 log tolerance on every sample.

### Origin 0.17.1 · Folder import and automatic camera profiles

- Requested faster Leica M9 imports and reliable opening of mixed folders. The M9 files contain packed 320 × 216 RGB previews. The JPEG-only path had developed every full RAW. Origin now opens the first readable photo, then uses up to six workers for the rest in stable input order. When embedded previews are unavailable, at most two full decodes run together. Visible previews still refresh with each photo’s own grade.
- Reproduced the interruption in `D3500_test/sel/_ldng`. The previous build blocked on a warning for the Z 8 file `_DIM8823.NEF`. It retained the supported images after dismissal. The updated build opened all 23 D3500 DNGs directly and reported one skip in the toolbar. Hover reveals names and reasons for up to eight skips. A wholly failed batch preserves the current filmstrip and last folder.
- Requested removal of the Camera profile selector. Removed it from the inspector, gallery and [interface reference](mockup.html). Adjust now goes straight from Reset all adjustments to Conversion Settings. Camera matching, matrix fallbacks, Info and saved profile identity remain intact.
- Timed the Release window from folder open to the first ready viewer on the same 81 DNGs in `LM9/1/_ldng`, using isolated settings and copied sidecars. The baseline took 33.60 s. Three final runs took 1.224, 1.219 and 1.212 s. These timings exclude subsequent background thumbnail refreshes. The 84-file parent folder also opened. First-view pixels matched the old build in both the Leica and D3500 tests. Checksums for all 91 copied sidecars stayed unchanged across repeat imports.
- All 13 suites passed, including 33 UI cases. Added an RGB thumbnail fixture and mixed-folder tests covering ordering, leading and trailing failures, all-failed imports, restoration and navigation. Signed and smoke-tested [0.17.1](<build/Origin 2.app>) on `main_experimental_shaper`. Preserved [0.17.0](<build/previous-0.17.0/Origin 2.app>).

### Origin 0.17.2 · Parallel filmstrip refreshes

- Requested parallel thumbnail updates, including edits pasted to multiple images. Added a dedicated pool of up to four low-priority workers. Keep the short initial delay to combine rapid edits, then refill each slot immediately. Visible paste targets come first, followed by other visible previews and then the remaining paste targets.
- Each worker takes a snapshot of the destination settings and renders its own RAW. The GUI checks the request number before displaying a result. Newer edits, a different output space and a replacement folder invalidate older requests. A failed source leaves the other jobs running.
- Thumbnail decoding skips export-only checksums. Retained the D3500 file check and sensor verification for matching calibrated captures. Tested both DSC_9435 inputs against full development at preview resolution.
- Timed the Release window with temporary settings and copied edit files. In the 81-photo Leica M9 folder the initial eight background previews took 0.23 s, down from 3.90 s. Pasting to the other 80 took 2.21 s, down from 41.23 s. The eight visible targets refreshed in 0.20 s, down from 3.95 s. Pasting to nine D3500 Linear DNGs took 4.11 s, down from 18.76 s. All thumbnail pixels matched both baselines. Peak process memory rose from 1,035 to 1,313 MiB on Leica and from 1,177 to 2,176 MiB on Nikon.
- Scrolled to the end during the Leica paste. The next free workers took rows 72–80 (zero-based) before returning to row 5. The larger Linear DNG on row 78 finished later than the surrounding photos. The complete strip matched the stationary run.
- All 13 suites passed, including 34 UI cases. Added coverage for simultaneous refreshes, repeated paste, undo, a missing source, hidden and offscreen targets, and folder replacement while work is running. Signed and smoke-tested [0.17.2](<build/Origin 2.app>) on `main_experimental_shaper`. Kept [0.17.1](<build/previous-0.17.1/Origin 2.app>) as a backup.

### Origin 0.17.3 · Parallel batch export

- Requested parallel export of selected photos. The [exporter](src/window.cpp) snapshots each source, framing and grade. On this Mac up to four workers decode, render and encode independent full-resolution photos. JPEG XL and explicit CPU exports run two at a time because each image already uses multiple threads. Single images use the existing direct path.
- Reserve [filenames](src/output.cpp) in filmstrip order, including case and Unicode aliases. Recheck for existing outputs and sidecars when each job starts. Keep errors in per-photo slots and report them in input order. The shared progress dialog counts completed jobs. Added tests for mixed successes, duplicate basenames, protected JSON files and a second batch in the same folder.
- Measured Release builds on the same inputs, using isolated settings and copied sidecars. Eight Leica M9 JPEGs took 1.26 s, down from 4.01 s. Four 16-bit ZIP TIFFs took 3.10 s, down from 10.83 s. Three Linear DNGs took 0.79 s, down from 1.32 s. Two lossless JPEG XL files took 7.00 s, down from 10.26 s.
- Four D3500 Linear DNGs exported to JPEG in 2.79 s, down from 6.96 s. These grades include different film stocks, local tone and both Auto Curves modes. Peak process memory rose from 1,119 to 2,304 MiB. All 21 images and 18 JSON records in the short runs matched the sequential build byte for byte.
- The complete 81-photo Leica M9 folder took 14.59 s for full-size Metal JPEG export, down from 46.27 s. Peak process memory rose from 841 to 1,165 MiB. All 81 JPEGs and 81 records matched the sequential exports byte for byte.
- All 13 suites passed, including 35 UI cases. Signed and smoke-tested [0.17.3](<build/Origin 2.app>) on `main_experimental_shaper`. Preserved [0.17.2](<build/previous-0.17.2/Origin 2.app>) as a backup.

### HDR output feasibility · Origin 0.17.3

- Investigated OpenDRT PQ, white placement, HDR viewing, JPEG XL and AVIF, and a logarithmic nit waveform. Recommend a 1,000-nit P3-D65 limited BT.2020 master, with a 203-nit reference guide. Documented the [measurements and implementation sequence](research/hdr/README.md), including target-aware display curves.
- Made full-size experimental files from the D3500 handrail photo through an ACEScct intermediate and separate CPU HDR transform. JPEG XL round-tripped all 72 million component codes. libavif produced 10-bit 4:4:4. macOS decoded both as Rec.2100 PQ. The lossless result reached 516.1 nits Y.
- Verified an offscreen float EDR Metal layer on the M3 Max and observed changing display headroom. Actual panel luminance remains unverified. Tested all 12 [waveform views](build/research/hdr/index.html) at two widths. Kept samples and probe code in the local build directory. No changes to app behavior or saved edits.

### Origin 0.18.0 · HDR preview, waveform and export

- The request was to implement the HDR study and offer smaller JPEG XL files. Added **HDR PQ · 1000 nits** in the toolbar, Export and CLI. CPU and Metal use OpenDRT 1.1.0 Standard. Display curves run before Auto Curves across the normalized 1,000-nit range. The encoder writes absolute PQ.
- Mac EDR uses half-float linear Display P3 for Fit, Compare, 100% and incremental pan. The viewer indicates available headroom or an SDR proof. Both Display waveforms plot linear components or luminance on a logarithmic scale above 1 nit, with a 203-nit reference. Scene stays in stops.
- JPEG XL defaults to 12 bits in HDR and 16 in SDR. On the D3500 handrail photo at 6,000 × 4,000, 10/12/16-bit lossless at effort 7 measured 27.1/43.9/79.3 MiB. All 72 million samples at each lower depth matched 16-bit within rounding. 12-bit lossy at distance 0.3 used 5.6 MiB. AVIF at quality 92, speed 7 and 4:4:4 used 2.7 MiB. macOS decoded all as Rec.2100 PQ, including the 8,192 × 5,464 Canon AVIF grid. [Local files and test logs](build/research/hdr/0.18.0/)
- All 13 suites passed, including 37 UI cases. Added file checks for decoded JPEG XL samples and AVIF headers and reran preview and export on CPU and Metal. Verified live EDR at 2.67× and the offscreen SDR proof. Physical panel luminance and external grading software remain unverified.
- Ad-hoc signed and installed [0.18.0](<build/Origin 2.app>) on `main_experimental_shaper`. Kept [0.17.3](<build/previous-0.17.3/Origin 2.app>) as a backup. The installed app reproduced the 12-bit lossless reference byte for byte. Its 10-, 12- and 16-bit SDR exports kept the sRGB profile and also matched within rounding.

### Origin 0.19.0 · Folder switching and Fit image

- The user reported that Open could stop responding after a folder import and requested Bicubic Smoother long-edge export at 1920, 2560 and 3840 px.
- Reproduced a stall with rapid consecutive Open calls. The import worker had finished while its progress loop was still waiting. Guard the picker through completion or cancellation, dismiss the AppKit sheet before importing and check the future directly alongside Qt’s completion signal. A macOS test opened two folders, then canceled a third sheet. It set the initial directories and completed the first two sheets programmatically. The Qt test also tries a second click, cancellation and reopening.
- Added **Export → Fit image** and `--fit`. Original size is the initial setting. Image exports remember the last successful choice. The CPU and Metal implementations share a scale-aware Mitchell–Netravali filter (B = C = ⅓), operate in linear light before quantization and preserve the conversion-only boundary for XYZ DNG.
- The D3500 DSC_5630.NEF yielded 1920 × 1280, 2560 × 1707 and 3840 × 2560. macOS recognized both resized HDR codecs as Rec.2100 PQ. Metal and CPU differed by at most one code per channel in the 16-bit P3 TIFF. The 10-bit HDR lossless Original size JPEG XL matched 0.18.0 byte for byte. A mixed batch reduced a 256 × 2048 portrait to 240 × 1920 and kept the second photo at 160 × 100.
- All 13 suites passed, including 38 UI cases. Repeated preview and export tests with Metal required and with CPU forced. Ad-hoc signed and installed [0.19.0](<build/Origin 2.app>) and kept [0.18.0](<build/previous-0.18.0/Origin 2.app>) as a backup. A 1920-pixel HDR JXL from the installed app matched the staged file byte for byte.

## 2026-12-25

### Photoshop web sharpening reference

- The user asked to read **www 2560px** from their Sharpen Tools action set. Decoded the five actions without executing them. Saved the [63-step sequence](build/research/web-sharpening/www-2560px.md) and [decoded settings](build/research/web-sharpening/www-2560px.json). No renderer changes.
- Both web sizes sharpen after Fit Image. They use the same green-derived mask, paired Darken and Lighten Smart Sharpen layers, Surface Blur detail with a clipped curve, and a 50% Overlay High Pass layer. Only the 2560 action merges and flattens at the end. The installed Photoshop 2025 Fit Image script chooses standard Bicubic. Origin’s [Fit image](src/fit.cpp) uses a linear-light Mitchell–Netravali filter.


### Publish · Web sharpening inventory

- The user requested a settings inventory before developing a Publish tab for fine texture with minimal change to edge contrast. Documented [filter radii, Blend If, masks, detail curve and control defaults](research/publish/README.md). High Pass, Lighten and Darken start at 100% and Global at 50% in the proposal.
- Verified identical Photoshop steps 4–61 for 1920 and 2560 px. Both use five active filter radii and two inactive 1 px tonal fade radii. Flagged the separate Surface Blur treatment for a decision about its strength. No Photoshop action ran and no UI or renderer code changed.

### Origin 0.20.0 · Publish

- The user requested a Publish tab, an independent Texture control at 100%, GPU sharpening and an actual-pixel preview of the fitted export.
- Added High Pass, Lighten, Darken and Texture at 100%, Global at 50%, bypass, reset, help, history and sidecar persistence. Long edge offers 1920, 2560 and 3840 px. The initial size follows the last fitted export or defaults to 2560. The viewer opens at 100%, allows zoom and pan, then restores the previous zoom on exit. Compare shows the clean resize.
- Shared the floating-point resize and sharpening code between preview and fitted display exports. Slider edits reuse the resized raster. Metal and CPU use the same [filter approximations](research/publish/README.md). Original size, conversion-only DNG and AP1/ACEScct TIFF bypass the filters.
- All 13 suites passed. Checked the Metal and CPU paths, rotated output, mask behavior, bypass and HDR. On DSC_5630.NEF at 2560 × 1707, the adjusted preview matched PNG exactly at both 1× and 2× screen scaling. The CPU and GPU TIFFs differed by at most one 16-bit code value. The [spot check](research/publish/README.md#d3500-spot-check) also found increased variation in smooth areas.
- Installed the locally signed [0.20.0 app](<build/Origin 2.app>) and retained [0.19.0](<build/previous-0.19.0/Origin 2.app>). Verified identical TIFF pixels from the installed and development builds and identical HDR JPEG XL bytes from the staged and development builds. Saved a [Publish screenshot](build/research/web-sharpening/publish-0.20.0.png).

### Origin 0.20.1 · Temporary Nikon recovery profiles

- The user copied D3500 profiles for D3400 and D5600 highlight testing. Added both models to RAW identification and profile validation. Repaired the camera IDs, profile IDs, revisions, manifest checksums and both camera index entries with SSF Works. All 56 illuminants and LUTs match the donor for each body.
- Info and export metadata identify Nikon D3500 as the test source. Each NEF supplies WB, sensor levels and clipping. The corrected D3400 capture and reference copies stay inactive. The measured DSC_9435 calibration remains exclusive to D3500. Remove the two test camera entries to disable the profiles.
- All 11 configured suites passed. Tested Off, Conservative and Guided on all three NEFs with Metal previews and full-size TIFF exports. D3400 6699654687.nef had 217,358 clipped photosites. D5600 3525027580.nef and 5763610563.nef had 1,383 and 30,603.
- Installed the signed [0.20.1 build](<build/Origin 2.app>) and preserved the previous app with its edited resources in [previous-0.20.0](build/previous-0.20.0/). Verified both cameras from the installed build. D3400 Guided TIFF pixels matched the staged build exactly.

### Submenu request withdrawn

- The user clarified that the submenu fade belongs to another project. Restored the original scope controls, UI tests and version 0.20.1 from the pre-change copies. Verified the installed app signature and camera profiles. The experimental build stayed in temporary storage.

### Origin 0.20.2 · D3400 highlight recovery

- Investigated false color and repeated edges in 4963990888.nef, 7628400460.nef and 8756957687.nef at their saved Guided exposures of −2.95, −2.30 and −3.15 EV. The [comparison](build/research/d3400-recovery/index.html) includes Off, Conservative, Guided and additional Guided renders at 0 and −2 EV.
- A lone dark sample up to 32 pixels away could duplicate a wire across the sky. Guided now needs several local matches in a 9 × 9 area. Both modes ease into clipping, retain measured channel bounds, avoid a fixed 2× ceiling under strong white balance and guard the dark side of mixed Bayer edges. CPU and Metal share the calculation. Fully clipped areas still use a neutral estimate. Some fringing extends into the intact wire pixels.
- All 13 suites passed, including new recovery checks. At the saved settings, the 95th percentile green–magenta step across smooth clipping boundaries dropped from 15.47 to 4.65 in the window, 11.74 to 2.91 on the street and 8.95 to 1.31 in the sky. Simulated +1 and +2 EV clipping reduced mean camera color error on all three photos with the revised algorithm.
- Off stayed identical. Revised Guided and Conservative matched Off at every unmasked pixel. Full-size Guided CPU and Metal TIFFs agreed within one 16-bit value. Verified the [locally signed build](<build/Origin 2.app>) against the test render and kept [0.20.1](<build/previous-0.20.1/Origin 2.app>). Original NEFs and edit sidecars stayed unchanged.

### Origin 0.20.3 · Geometry and Photo info

- Replaced the Info tab with an empty Geometry page after Publish. Clicking the filename in the second toolbar opens one resizable, nonmodal Photo info window. It follows photo selection, edits and preview changes while keeping the current tool active.
- Kept the camera RGB readout visible under the scrollable metadata. In Publish, it maps the resized coordinates back to the RAW crop. Changing photos clears the last sample. The header preserves the full filename in the tooltip and accessible name.
- All 13 test suites passed, including 41 native UI checks. Checked the [compact tab row](build/research/photo-info/tabs.png) at 1× and 2×, [RAW metadata](build/research/photo-info/metadata.png), live readings, navigation, reopening, and returning from Publish to Geometry. Installed the [locally signed 0.20.3 app](<build/Origin 2.app>) and retained [0.20.2](<build/previous-0.20.2/Origin 2.app>).

### Origin 0.20.4 · Tools tab order and spacing

- Moved Publish to the last position after Geometry. The resized preview follows the Publish page when switching tools. `toolTab` adds three logical pixels between each tab icon and its label while keeping the icons and label text intact.
- Checked the [standard layout](build/research/tools-tabs/tabs-1x.png) and [compact Retina layout](build/research/tools-tabs/tabs.png). The native UI test checks the order and fit of all four tabs at the minimum sidebar width.
- All 13 suites passed, including 41 native UI checks. Installed the [locally signed app](<build/Origin 2.app>) with [0.20.3](<build/previous-0.20.3/Origin 2.app>) retained.

### Origin 0.20.4 · Trichromate library refresh

- Updated all 68 film and print combinations in the [external library](config/data/trichromate/). Used 67 reviewed pairs from Trichromate `7309e1b` and the [Ektar 100 + 2383 repair](../trichromate_dev_v2/experiments/ektar_2383_20261225/configs/). The main Trichromate catalog still contains the earlier Ektar bake. A refresh from that catalog alone would replace this repair.
- Verified every packed look and its source hashes. The signed [0.20.4 app](<build/Origin 2.app>) loaded the updated library automatically. Ektar + 2383 and Gold 200 + Portra Endura rendered pixel-identical previews to the staged library on a copy of 0611868028.nef. Both differed from the [previous library](build/trichromate-backup-20261225-104851-305631/). The original NEF, sidecar and camera profiles are unchanged.

## 2026-12-26

### Origin 0.21.0 · On-demand camera profiling

- Replaced 564 stored camera LUTs and the separate capture packages with [nine indexed sensors](config/data/cameras/index.json) and one inactive Z f measurement. All eight distinct normalized SSF hashes match the old packages. The Z f still uses Adaptive 3/4/4. The inactive 4/5/4 estimate is preserved. D3400 and D5600 retain their test labels and donor curves. Only the D3500 uses the exact DSC_9435 calibration records.
- Added the [multithreaded CPU fit](src/profiling.cpp) and [shared reference generation](cmake/profiling_data.py). Planckian temperatures use the requested spectrum, including intermediate values such as P4570. The 12 most recent transforms per measurement stay in memory. The camera library shrank from 248,398,378 bytes to 72,399 bytes. Shared surface reflectances and targets add 516,704 bytes to the application resources.
- Checked seven distinct active SSFs at 56 standard lamps and 4570 K against [independent SciPy probes](tests/phs_reference.py). The 399 uncached fits on the M3 Max took a median 5.4–5.6 ms and a 95th percentile of 6.2–6.6 ms in isolated Release runs. These times exclude RAW decoding and image rendering. The two calibrated captures matched the [reference](tests/reference.py) within 5 × 10⁻¹³ on 1,742 balanced test vectors.
- Improved Metal camera precision with offsets relative to a central LUT sample and fused operations. All 15 suites passed with Metal required, including 41 native UI cases and 77 paired ORF and Linear DNG renders. Repeated profiling, camera, export and preview suites with CPU rendering forced.
- Installed the [signed app](<build/Origin 2.app>) and backed up [0.20.4](<build/previous-0.20.4/Origin 2.app>). Verified sRGB, Display P3 and ACEScct TIFFs at 864 sites within one 16-bit code. Reinstalling the same spectrum as Custom via SSF Works produced an identical TIFF. The installed and standalone builds produced identical 4570 K PNGs. The signed app includes the existing 68 Trichromate looks.

### Origin 0.22.0 · Crop and guided perspective

- Moved [Crop and Perspective correction](src/window_geometry.cpp) to the right of the zoom controls. Removed the empty sidebar tab and the Linear DNG framing selector. New photos use Camera crop. Earlier framing overrides still load.
- Added a [crop frame and guide editor](src/geometry_editor.cpp). Drag corners, edges, circles or whole guides. Right-click a guide to reclassify or delete it. Each release makes one undoable edit. The two resets are independent. Sidecars and recipes store the frame, selected aspect ratio and guides. Copying a grade preserves framing on the destination.
- [Rectification](src/geometry.cpp) uses orientation-aware coordinates and homogeneous vanishing points. [CPU](src/develop.cpp) and [Metal](src/sensor_kernel.h) apply the inverse mapping while sampling the upright RAW. The full-resolution path uses cubic interpolation, with stratified sampling for smaller previews. Unwarped crops retain existing area sampling and direct pixel reads.
- Checked the [compact crop controls](build/research/geometry-0.22.0/cropCompact.png), [four guides](build/research/geometry-0.22.0/rawGuides.png) and [rectified Nikon chart](build/research/geometry-0.22.0/rawCorrected.png). The 64:25 frame measured 5952 × 2325 and the 1920 px Publish and PNG outputs both measured 1920 × 750. Tested legacy DNG framing through reset and reopening.
- Installed the [signed application](<build/Origin 2.app>) after checking the [Mac gallery](build/research/geometry-0.22.0/standalone.png). The [0.21.0 backup](<build/previous-0.21.0/Origin 2.app>) retains the previous application. Both bundles have identical camera and film data.
- All 15 suites passed with Metal required, including [44 UI cases](build/research/geometry-0.22.0/native_ui.log) after checking the zoom renderer in Photo info. Repeated the [preview and export suites with CPU processing](build/research/geometry-0.22.0/cpu.log).

### Origin 0.22.1 · Mac cursor crash on perspective guides

- Reproduced both 0.22.0 crash reports on Cocoa by moving across a single vertical guide. Qt reached `QImage::toCGImage` while constructing the four-way move cursor, and CoreGraphics trapped during color space validation.
- [Guide and crop hover](src/geometry_editor.cpp) now use the native open hand for movable targets. The crosshair still marks drawing areas and the closed hand marks dragging. The viewer changes the cursor only when its shape changes.
- The [regression test](tests/test_window.cpp) sends hover events between drag gestures. Run `QT_QPA_PLATFORM=cocoa build/dev/origin_tests geometryCursor` on Mac to exercise native cursor creation. Checked pairs of vertical guides, one vertical plus one horizontal, both preview states, crop handles, saved edits and Nikon RAW zoom and export in the [native run](build/research/geometry-0.22.1/cocoa-suite.log).
- Installed the signed [0.22.1 app](<build/Origin 2.app>) and retained [0.22.0](<build/previous-0.22.0/Origin 2.app>). Verified camera and film data against the previous bundle.

### Origin 0.22.2 · Live perspective correction

- Project the uncropped viewer image and zoom tile on every guide movement. The active handle and magnifier use the view from mouse-down. On release the guide follows the rectified edge and the next gesture maps back to source coordinates through that correction. Clean preview and Done retain the camera renderer and final crop.
- [Checked on macOS](build/research/geometry-0.22.2/cocoa.log) with both cursor regression cases and the Nikon target. The new test samples pixels away from the guides before release, reverses the drag, cancels it, moves a handle and a whole guide, and checks both undo steps.
- [While drawing](build/research/geometry-0.22.2/drawingVertical.png), [all four guides](build/research/geometry-0.22.2/rawGuides.png) and [clean preview](build/research/geometry-0.22.2/rawCorrected.png). Installed the [signed 0.22.2 app](<build/Origin 2.app>) and kept [0.22.1](<build/previous-0.22.1/Origin 2.app>).

### Origin 0.22.3 · Apply perspective on mouse release

- Kept the last accepted projection fixed while drawing and dragging. Only the guide, magnifier and guide status follow the mouse. Releasing applies the new correction in the editor. Escape cancels the drag without changing history.
- The [native Mac tests](build/research/geometry-0.22.3/native.log) checked a horizon, paired verticals, endpoint and whole-line adjustments, cancellation and undo. They compare a patch of the photograph away from the guides [during a drag](build/research/geometry-0.22.3/verticalDragging.png) and [after release](build/research/geometry-0.22.3/verticalReleased.png).
- Installed the signed [0.22.3 app](<build/Origin 2.app>) and retained [0.22.2](<build/previous-0.22.2/Origin 2.app>). The camera and film data match the previous installation.

### Origin 0.22.4 · Saturated lights with Film enabled

- Reproduced black centres, rings and speckles on the blue lights in DSC_9418.NEF. The D3500 profile can produce signed linear AP1 values that give nonpositive D50 Y. The print then sets the gain to zero. This affected both clipped and unclipped sensor samples.
- Added a shared [CPU and Metal film input](src/film_kernel.h) after the pre-simulation curve. Negative channels roll off toward −1/256 of the peak. The signed working buffer, nonnegative channels, Film bypass, original black and Linear DNG are unchanged. [Regression tests](tests/test_film.cpp) cover black, signed ramps, exposure scaling, saturated lights and all 68 print combinations.
- Compared full-resolution 8-bit sRGB exports with the film-off rendering. Among pixels with B ≥ 128 and B above both R and G, Gold 200 on Portra Endura went from 85,999 black pixels to zero. Endura Premier went from 85,997 to zero. CPU and Metal differed by at most one code. All 132,208 bright blue samples with a negative input channel retained blue as the strongest channel for every pair in the installed library.
- All 15 suites passed with Metal required, including 46 UI checks. Installed the signed [0.22.4 app](<build/Origin 2.app>) and retained [0.22.3](<build/previous-0.22.3/Origin 2.app>). Both bundles have identical film and camera data.

### Origin 0.23.0 · Per-photo output color and clockwise rotation

- Saved Out color space with the [photo edits](src/edits.cpp). New photos and older edits without this field start in sRGB. Single-photo Export updates the edit. Mixed batches keep saved spaces by default for compatible formats and allow an override for the export.
- Added [Rotate 90° clockwise](src/window_geometry.cpp) beside Crop and Perspective. Crops, locked ratios and guide corrections turn with the photo. CPU and Metal map the rotated pixels back to the source for sampling, picking, zoom and export. Copy Edits includes the output space and preserves each destination’s framing.
- All 15 suites passed with Metal required, including 47 UI checks. CPU-only preview and export checks passed. On a temporary copy of DSC_9418.NEF, verified HDR viewing and a cropped Publish export that turned from 1920 × 750 to 750 × 1920.
- Installed the signed [0.23.0 app](<build/Origin 2.app>) and retained [0.22.4](<build/previous-0.22.4/Origin 2.app>). Verified the installed version, signature and matching camera and film data.

## 2026-12-28

### Origin 0.23.0 · Guided recovery experiment for 168581

- Investigated the yellow ring and gray center in `ND5600/_ldng/168581-raw-original.dng`. The DxO Linear DNG and the matching NEF both identify a Nikon D3500. Reproduced the problem with the saved Kodak Gold 200 / Portra Endura grade and with Film off at −2 EV. Red and green clip together across 1,013,028 DNG pixels while blue still varies. The WB-based estimate steps up green, then the all-channel fallback abruptly forces neutral.
- Built a separate [Guided test app](<build/research/highlight-168581/Origin Highlight Test.app>) and [A/B viewer](build/research/highlight-168581/index.html). In the [experimental patch](build/research/highlight-168581/guided-highlight.patch), `RawPhoto::buildHighlightMap` samples the bright unclipped rim of broad connected highlights. `highlight::rimColor` and `highlight::fromRim` use those local ratios in the CPU and Metal camera paths. A consistent surviving channel guides the estimate through partial clipping. The fully clipped core holds the color estimate at the boundary. Its true intensity and texture are unknown. Small or mixed regions use existing recovery.
- For this DNG at −2 EV with Film off, the 95th percentile of the largest adjacent RGB step at the two sky boundaries fell from 16.88 to 3.26 and 20.62 to 0.72 on a 0–255 scale. In a simulated 0.50 EV reduction of the clipping limit, mean absolute relative error on withheld red and green values fell from 12.30% to 1.44%. At 0.75 and 1 EV the rim varied too much and the existing method took over.
- All 15 suites passed with Metal required, including added recovery and orientation checks. CPU and Metal exports were within one 16-bit code value. Guided renders of the three previous D3400 samples and Off and Conservative on this DNG were unchanged. Verified original photo and edit hashes, the test app signature, matching installed camera and film data, and a full-resolution export. The regular app and production source remain unchanged. Test on more colored lights and mixed reflections before integration.

### Origin 0.23.1 · Guided highlight recovery in the regular build

- After testing the prototype on more clipped photos, the user requested integration into the regular app. Moved the tested color estimate into the CPU and Metal paths for Guided previews and exports. Saved Guided edits use it automatically. Off and Conservative keep their previous behavior, and Conservative remains the default. Updated the Recovery popup, [user guide](MANUAL.md) and [pipeline plan](PLAN.md).
- Added tests for partially and fully clipped highlights, mixed rim colors, the original clipping mask, crop and rotation. The Nikon regression test checks the D3500 photos stored in the ND5600 folder against their actual profile. All 15 suites passed with Metal required, including 47 UI checks and all 60 Nikon samples across three recovery modes.
- The release reproduced the prototype’s saved Gold 200 / Portra Endura preview and full-resolution Guided exports of the 168581 Linear DNG and NEF at −2 EV pixel for pixel. CPU and Metal agreed within one 16-bit code. Off and Conservative on the DNG and Guided on the three previous D3400 problem images matched 0.23.0. Verified the original file and sidecar hashes.
- Installed the signed [0.23.1 app](<build/Origin 2.app>) with the existing camera and film libraries. Verified both bundles and kept [0.23.0](<build/previous-0.23.0/Origin 2.app>) for rollback.

### Origin 0.23.2 · Guided default and Trichromate refresh

- Made Guided the default for new photos, Reset Conversion Settings, Reset All and command-line exports. Previously saved Off, Conservative and Guided choices remain intact. Updated help, the mockup and the user guide. Tests now verify the Guided default and reset, reloading a saved Conservative choice, and the differences between explicit recovery modes.
- Repacked the full Trichromate library for the project and the app bundle. Verified all 68 pairings against the source LUTs. Kodak Gold 200 with Kodak Portra Endura and Kodak Ektar 100 with Kodak 2383 changed. The other 66 combinations and all camera profiles are unchanged.
- Both updated looks matched the freshly packed library pixel for pixel in previews of the 168581 Linear DNG. Its full-resolution Metal export with no recovery argument matched explicit Guided and differed from Conservative. All 15 suites passed with Metal required.
- Installed the signed [0.23.2 app](<build/Origin 2.app>). Retained the signed [0.23.1 app](<build/previous-0.23.1/Origin 2.app>) and its matching [film library](build/previous-0.23.1/config/data/trichromate/).

### Origin 0.24.0 · RAW-to-ACES camera library and documentation

- The request was to cover rawtoaces-data, retain the studio Nikon Z f as the default and list studio work separately. Added 49 camera models from revision `e9b8503`. The two existing Canon Mark II files already matched. Added Z f `058941040e694281` alongside the two studio revisions and left `04622feb23ae8a67` active. Checked all 52 input hashes and the 60 stored revision names. The [importer](tools/import_rawtoaces.py) preserves existing choices and supports a read-only `--check`.
- Extended Open, Finder, drops, folders and the CLI to ARW, CR2, RAF and RW2. Checked regional aliases and corrected the Hasselblad `-FFF` normalization. Supported sensor layouts remain Bayer and three-channel integer Linear DNG. X-Trans needs a camera RGB Linear DNG. The GFX 100 has a 110 MP input allowance.
- The larger test set exposed rounding errors for saturated colors in the one-cell LUT edge blend. Metal now uses compensated NN-B evaluation there and retains the low bits of the boundaries. Worst normalized AP1 difference fell from 0.000247 to 0.0000262 with the existing limits. All extension counts matched across 5,205,218 samples. The 3,192 independent SciPy comparisons peaked at 1.18 × 10⁻⁹.
- All 15 suites passed, including 48 Qt checks. The standalone app selected the expected profiles in 70 synthetic DNG and alias exports. Checked real Canon EOS 5D Mark II and III CR2, Nikon D700 and D850 NEF, Panasonic GX9 RW2, Sony ILCE-7RM3 ARW and D700 Linear DNG. The earlier D850 NEF and Linear DNG pair passed the development build. After the sample folder changed, all 16 replacement NEFs passed the standalone build. Verified the RAW-to-ACES Z f in an isolated data root and the active studio revision in the installed app.
- Split the [overview](README.md), [build and verification](BUILD.md) and [manual](MANUAL.md). Included C² Polyharmonic Spline, profile provenance, codec and data credits, and [GPL-3.0-only](LICENSE) for Origin’s own code. Trichromate, calibration data and photographs retain separate terms.
- Checked 133 local documentation links and verified each camera against its documented source group. Metal exports of DSC_9435 in sRGB, Display P3 and AP1 / ACEScct each matched the reference within one 16-bit code value at all 864 sites.
- Installed the locally signed [0.24.0 app](<build/Origin 2.app>). Preserved the signed [0.23.2 app](<build/previous-0.23.2/Origin 2.app>) and its [matching data](build/previous-0.23.2/config/data/). Verified both signatures and versions. The 68 film pairings are unchanged.

### CMP chart reference

- Linked the CMP chart in the [README](README.md) to the manufacturer’s Digital Target page.

### Camera and skin data links

- Linked the NIST skin reflectance dataset beside the CMP chart in the [README](README.md). Named the rawtoaces-data repository in the camera list and linked it separately from the license in the acknowledgements.

### Spectral dataset link review

- Reviewed which dataset links belong in the README. The 100 skin reflectances in the [surface library](assets/surfaces.json) match the resampled NIST forearms in SSF Works. The README already links the dataset.
- Checked all 56 [light spectra](assets/lights.json) against Colour 0.4.7, Planck’s law and the four field spectra in SSF Works. Peak-normalized differences were below 5 × 10⁻¹¹. The Blue Sky preset is a CIE D-series model at 12,000 K.
- Recommended linking [Morimoto et al.](https://zenodo.org/records/5217752) in the overview and keeping the CIE tables in the detailed spectral credits. Left the README and credits unchanged pending a decision.

### Spectral reference data and Colour Science

- Added a [spectral reference table](README.md#spectral-reference-data) to the acknowledgements and credited Colour Science for the Python library used in SSF Works. Linked the camera, chart, skin, observer and light sources and distinguished the four measured daylight presets from modeled Blue sky and Planckian light.

### Choosing Scene light

- Added a tip to the [README overview](README.md) on matching Scene light to the lighting at capture. For fluorescent and LED presets, compare previews with Follow source, then keep the chosen preset and return to As shot or use Pick.

### Profile EV in the overview

- Explained in the [README](README.md) that Profile EV adjusts exposure before the camera profile and can affect both brightness and color rendering.

### Windows x64 build workflow revisited

- Recovered the earlier Mac-to-PC SSH plan and reviewed the [current build](CMakeLists.txt) against the reported Windows tools. The PC has OpenSSH, Visual Studio Community 2022, MSVC x64, the Windows SDK, Qt 6 for MSVC 2022 x64 and CMake. Exact versions and access remain unverified. No connection or Windows build was attempted.
- Keep one C++20 and Qt source tree. The current working copy is 0.24.0, while commit 8a7cb3f is 0.23.2. Include the current camera files and Trichromate inputs in a local source snapshot for the first build. Verify Qt 6.6+, CMake 3.22+, LibRaw, TurboJPEG, zlib and LP64 LAPACK with CBLAS for on-demand profiles.
- Run CPU tests and compare DSC_9435 chart exports with macOS before porting GPU work to Direct3D 12. Use the interactive Windows desktop for display scaling, color and HDR validation.

### Read-only Windows inventory and macOS-only HDR

- Verified SSH access and the requested future workspace `E:\_ap`. The PC runs Windows 11 Pro x64 on a Ryzen 9 7950X with a GeForce RTX 5060 Ti. Confirmed Visual Studio Community 2022 17.14, MSVC 19.44 x64, Windows SDK 10.0.26100.0 with DXC, CMake 4.5.2 and Qt 6.11.1 MSVC x64 with Widgets, Concurrent, Test, offscreen and deployment support. The extra math and codec libraries still need confirmation or setup. Kept the PC read-only. No transfer, installation or Windows build.
- Limited HDR PQ preview, export and the CLI option to macOS. Documented the Windows scope in the [plan](PLAN.md) and added [SDR-only build instructions](BUILD.md#verification). The output selector, filmstrip, scopes, Publish and per-photo batch exports use sRGB for a saved HDR edit when HDR is unavailable. Other adjustments keep the original HDR setting in the source sidecar. Choosing a replacement space updates it.
- Both separate Mac builds passed all eight default CTest suites with Metal access. Covered mixed sRGB fallback and Display P3 batch export, explicit HDR rejection without file creation and reopening a saved grade. Additional D3500 Publish tests passed in both builds and the default build passed the HDR zoom test. The SDR-only CLI omitted and rejected `--hdr`. The two 1920 px, 12-bit Display P3 JPEG XL exports of DSC_9435 matched byte for byte. The normal Mac build also exported 12-bit ST 2084 at 1,000 nits.

### Windows x64 release after the shaper merge

- Continued the Windows build on `windows-port` from merged `main` at `a740ca1`. Built Origin 2 version 0.24.0 on the Windows PC under `E:\_ap\origin_v2`. Launch `out\Origin 2\Origin 2.exe`. The [portable ZIP](build/windows/Origin-2-0.24.0-win-x64.zip) and [Windows screenshot](build/windows/Origin-2-Windows.png) are also in the Mac build folder. No change to the installed Mac application.
- Staged LibRaw 0.22, the current Trichromate renderer and the Mac-generated kernels and catalog. Added repeatable source, dependency, MSVC x64, CTest and deployment steps. The Windows build uses Qt 6.11.1, OpenBLAS 0.3.34 LP64 and the CPU renderer. Added Windows icon and version resources, Unicode RAW paths and Windows-safe test fixtures. Kept HDR PQ on macOS. No Direct3D processing yet.
- The first offscreen run had missing glyphs and two layout failures. Pointed Qt at the system font folder and set Segoe UI for Windows snapshots. Set UTF-8 during configuration and build so Ninja tracks headers with localized MSVC messages. Confirmed 219 dependencies for `raw.cpp`.
- All seven Windows CTest suites passed, including the optional DSC_9435 UI cases. Qt reported 41 passed, 8 skipped for unavailable optional camera samples and macOS HDR. All eight default Mac suites passed. Windows compared 3,192 independent SciPy probes with a peak error of 1.178 × 10⁻⁹. Verified all 58 active camera measurements and 68 film looks against the Mac inputs.
- Extracted the ZIP separately, restricted the process search path to Windows system directories, started Qt offscreen and through the Windows platform plugin in the noninteractive SSH session, and exported TIFF, JPEG, 12-bit Display P3 JPEG XL, 10-bit SDR AVIF, ACEScct TIFF and Linear DNG. The CLI rejected `--hdr` without creating an output. The full 6000 × 4000 ACEScct TIFF matched the Mac CPU export byte for byte. At 1920 × 1280, the Honeycomb-4690 Follow source sRGB TIFF differed by at most one 16-bit code value, with 99.87% of RGB channel samples identical. Removed the temporary chart and renders from the PC. Physical monitor color, scaling and interactive performance remain to be checked.

### Direct3D 12 preview on Windows

- After the first CPU build opened a RAW and applied corrections on the PC, started the Windows GPU port on `windows-port`. Built [Origin 2 Direct3D](build/windows/Origin-2-0.24.0-d3d12-x64.zip) in `E:\_ap\origin_v2\out\Origin 2 Direct3D` and preserved the existing CPU package. [Test screenshot](build/windows/Origin-2-Direct3D.png) · [measurement notes](research/preview/direct3d.md).
- Shared the grade parameters, curve interpolation, skin monitor and OpenDRT code with Metal. Added cached AP1, Fit, zoom and pan, filmstrip previews, scope samples, a Photo info indicator and automatic CPU fallback. The GPU runs after the CPU camera transform or the CPU film print. Local filters, automatic endpoint analysis, scope drawing, Publish and export stay on CPU. HDR stays macOS-only.
- Fixed near-zero scene scope cancellation and exact log endpoints without relaxing tolerances. All seven Windows suites passed with Direct3D required, including 41 native UI cases with eight optional skips. Forced CPU preview and all eight Mac suites with Metal required passed. On the RTX 5060 Ti, 24 warm 1,728 × 1,152 D3500 exposure renders took a median 9.30 ms versus 61.93 ms CPU. Maximum chart error was one 8-bit step.
- Confirmed the extracted portable app with both Qt plugins, saved an SDR TIFF and verified explicit HDR rejection. The Windows desktop, scaling and monitor still need interactive checks. The next GPU stage is camera conversion.

### Direct3D 12 camera conversion

- Continued the preview migration through camera RGB, WB, Profile EV, tint, NN-B, JzAzBz, 33³ tricubic correction and linear AP1. Added the embedded Linear DNG matrix path, reusable sensor and light buffers, GPU-to-GPU display handoff and the camera indicator in Photo info. The CPU still fits the camera profiles and handles reconstruction, recovery, spatial filters, film, Publish and file export.
- Shared camera math, parameters and accuracy fixtures with Metal. Extended the double-precision check for rare scene scope cancellations. On the RTX 5060 Ti all 5,205,218 sampled extension flags matched across 58 camera entries and 3,307 camera–light combinations. The largest normalized AP1 error was 2.61 × 10⁻⁵ or less.
- Measured 24 D3500 Profile EV changes with a warm cache for each renderer. Median time fell from 196.99 to 19.44 ms at 1,728 × 1,152 with Direct3D display in both cases. The [measurement notes](research/preview/direct3d.md) describe the tested paths.
- All eight Windows and eight Mac suites passed. Windows also passed the camera-only and full CPU overrides. The extracted build used both GPU passes with DSC_9435, kept the previous SDR TIFF byte-identical and rejected HDR. Interactive monitor behavior remains unverified. Kept the older builds and placed the [new portable release](build/windows/Origin-2-0.24.0-d3d12-camera-x64.zip) in `E:\_ap\origin_v2\out\Origin 2 Direct3D Camera` on the PC.

### Direct3D 12 demosaicing, sensor reconstruction and highlight recovery

- Continued the Windows migration with signed Bayer and Linear DNG sampling, Off, Conservative and Guided recovery, crop, rotation, projection, Fit and incremental zoom tiles. The sensor pass shares its math with Metal, preserves the clipping overlay and passes camera RGB to the profile shader on the GPU. Photo info now reports the reconstruction backend. LibRaw, site flags, regional highlight map preparation and Windows exports stay on CPU.
- Compared 571,779 sensor samples to the CPU, with maximum absolute error below 6.68 × 10⁻⁷. The new [tests](tests/sensor_cases.h) also exercise isolated and regional clipping. On the RTX 5060 Ti, 24 D3500 Guided WB changes at 1,728 × 1,152 took 22.60 ms median with Direct3D reconstruction versus 86.59 ms with CPU reconstruction. See the [measurements](research/preview/direct3d.md).
- Passed all nine Windows suites, three fallback configurations and eight Mac suites. The extracted app launched on Windows, matched CPU screenshots within one code step, matched the previous TIFF byte for byte and rejected HDR. Desktop monitor appearance remains unverified. Preserved earlier editions and deployed the [portable Sensor build](build/windows/Origin-2-0.24.0-d3d12-sensor-x64.zip) to `E:\_ap\origin_v2\out\Origin 2 Direct3D Sensor`.

### Direct3D 12 spatial filters, film simulation and export

- Requested the Windows migration in that order. Added a shared compute queue for dependent passes, Guarded Guided, all six frequency bands and Trichromate preview, zoom and filmstrip rendering. The filename popup identifies the active spatial and film processors.
- Added Direct3D · Auto and CPU export selection. Camera, spatial and film processing feed the display or scene output, Fit, Publish and RGB packing. Linear DNG stops at XYZ D50. Wide spatial edits on DSC_9435 exposed a GPU fallback on middle strips. The planner now adjusts output rows to preserve full filter margins. A failed GPU strip restarts the entire export on CPU.
- Verified all 68 stock and paper pairs, nine Windows suites and eight Metal suites. Median 1,728 × 1,152 slider times on the RTX 5060 Ti fell from 42.03 to 12.64 ms for spatial edits and from 105.15 to 27.08 ms for film. Full-size TIFF took 0.689 s against 6.002 s on CPU. See the [measurements, pixel comparisons and remaining CPU work](research/preview/direct3d.md).
- Deployed [Origin 2 Direct3D Studio](build/windows/Origin-2-0.24.0-d3d12-studio-x64.zip) in `E:\_ap\origin_v2\out\Origin 2 Direct3D Studio` alongside prior builds. The extracted ZIP passed preview, TIFF and 10-bit JPEG XL checks. Windows HDR remains disabled. Interactive monitor color and scaling still need a desktop check.

### Direct3D 12 analysis, scopes, camera LUT and Linear DNG

- Continued porting the remaining CPU image operations on `windows-port`. Direct3D now classifies decoded Bayer and Linear DNG sites, ranks Auto Curves candidates after the manual curves and draws the RAW histogram, waveform and vectorscope traces. Double-precision adapters evaluate the camera spline and pack Linear DNG. RAW decoding, connected highlight regions, least-squares and Cholesky solves, exact Auto Curves endpoint handling, Qt presentation, codecs and file I/O remain on CPU. See [coverage and performance](research/preview/direct3d.md).
- On DSC_9435 the filtered waveform went from 141.05 to 7.03 ms, vectorscope from 124.41 to 6.36 ms, and Dark/light with preview from 62.96 to 24.06 ms. The camera fit median over 3,192 cases fell from 19.04 to 14.66 ms. Fixed a bin-boundary rounding difference and verified exact histogram counts and vector opacity.
- Passed nine Windows suites with the new GPU stages required, three fallback configurations and the preview and export suites in a separate build without Direct3D. The extracted [Direct3D Plus ZIP](build/windows/Origin-2-0.24.0-d3d12-plus-x64.zip) produced a 6,000 × 4,000 DNG identical to Studio’s and reopened it. Preview and 16-bit Publish TIFF each stayed within one code value of CPU. Verified 10-bit JXL and Windows HDR rejection. Deployed to `E:\_ap\origin_v2\out\Origin 2 Direct3D Plus` alongside earlier builds. Physical Windows display behavior still needs an interactive check.

### Toolbar numeral

- Matched the size of the “2” to “Origin” by removing the 14 px override. Both inherit the 20 px header font. The numeral remains `#a4a6ad`. Checked the [Mac toolbar](build/windows/Origin-2-Wordmark.png) and [Windows capture](build/windows/Origin-2-Direct3D-Plus.png).
- All 15 configured Mac suites passed. Rebuilt the [development app](<build/dev/Origin 2.app>), updated the [locally signed app](<build/Origin 2.app>) and preserved the [previous bundle](<build/previous-0.24.0-wordmark/Origin 2.app>). Verified both standalone signatures.

### GitHub releases and automatic updates

- Reviewed packaging and automatic update options for Origin. The user accepts that updated film data may change earlier edits during experimentation. This is a proposal only. No code, release or repository visibility changed.
- Package the Apple silicon app as a drag-to-Applications DMG with [Sparkle 2](https://sparkle-project.org/documentation/publishing/). Wrap the deployed Windows x64 directory in a [per-user Inno Setup installer](https://jrsoftware.org/ishelp/topic_setup_privilegesrequired.htm) with [WinSparkle](https://winsparkle.org/guides/publishing-updates/). Keep the portable ZIP for manual testing. Before public distribution, review [source and asset permissions](BUILD.md#dependencies-and-licenses), sign and notarize the Mac build and sign the Windows installer and application.
- Increment `PROJECT_VERSION` for each release, even for film-only changes. For public hosting, attach both packages and consistently named `macos.xml` and `windows.xml` feeds to each stable [GitHub release](https://docs.github.com/en/repositories/releasing-projects-on-github/linking-to-releases). Use the latest link for feeds and versioned links for signed packages. For private releases, start with manual downloads or add [per-user authentication](https://docs.github.com/en/rest/releases/assets#get-a-release-asset). Never ship a shared GitHub token.
- After one manual installation, offer daily background checks and **Check for Updates…**. Show changed film and paper pairs, request confirmation, wait for exports, flush edits and verify the package before installation. Test upgrades from a previous build on both platforms.
- Keep `filmStock` and `filmPrint` IDs stable in [sidecars](src/edits.cpp). Ship the updated library with Origin and retain previous releases for comparison. [Film lookup](src/profile.cpp) can prefer an external manifest over bundled data. Show the active library in Info, keep intentional development overrides and avoid overwriting local data.

### Origin 0.24.0 · GitHub release packaging

- Requested a macOS disk image, Windows Inno Setup installer and portable ZIP. Publisher signing can wait. Built all three in [build/release](build/release) with SHA-256 files and documented [repeatable packaging](BUILD.md#github-release-packages). Retained the current version. No tag, upload, update feed or app update code.
- [Mac packaging](tools/package_macos.py) uses a separate Apple silicon Release build. The existing codecs targeted macOS 27. Rebuilt a [private static SDK](cmake/build-macos-codecs.sh) and set the app minimum to macOS 13.3 for Accelerate. Staged Qt, notices and data, used local ad hoc signing and made a drag-to-Applications DMG. Removed a Finder extension flag that invalidated verification after copying. All 15 suites passed. Verified the mounted bundle with strict code signature checks, opened the gallery and rendered DSC_9435 via Metal to TIFF, JPEG, JXL and AVIF. Tested on macOS 27.2.1. Launch on 13.3 remains unverified.
- [Windows packaging](cmake/WindowsRelease.cmake) uses Inno Setup 7.1.1 in portable mode under `build\deps\inno`. The per-user installer has a stable app ID. Both packages include private runtime DLLs and plugins. All nine suites passed. Extracted the ZIP, installed twice in a disposable directory and verified uninstall. All 207 payload files matched. Both copies opened the gallery and produced identical 1920 × 1280 16-bit TIFFs from DSC_6010 using Direct3D 12 with development paths removed. Tests were offscreen.
- Compared all 131 data files across the DMG and ZIP byte for byte, including the active 58 cameras and 68 film and paper pairs. Confirmed a corrupt film file fails staging. Switched Windows checksums to LF so Mac `shasum` accepts them. Checked all three release hashes after transfer. Public distribution still needs the [asset and source review](BUILD.md#dependencies-and-licenses).

## 2026-12-29

### Origin 0.25.0 · Display and scene exports

- Requested separate display and scene outputs, conversion-only defaults, linear 32-bit Open EXR and a GitHub draft from `main`. Fast-forwarded the local main branch to include the Windows and packaging work. Leave publication to the maintainer.
- Reordered the nine choices in [Export](MANUAL.md#export). TIFF (display) now has only sRGB and Display P3. Restored prior ACEScct preferences as TIFF (scene). This format and Open EXR each start on **Conversion only** when the dialog opens. **With corrections** reproduces the previous edited scene workflow. Added `--with-corrections` for the CLI.
- Camera processing retains recovery, WB, light, tint and Profile EV. CPU, Metal and Direct3D keep Fit in linear AP1, then encode ACEScct TIFF or write signed float32 Open EXR with ZIP and AP1 chromaticities. Both skip OpenDRT, Display curves, Auto Curves and Publish sharpening.
- Passed all 15 macOS and 9 Windows CTest suites. [Independent decoding](tests/verify_scene.py) on 864 D3500 chart sites measured a peak linear error below 0.0000007. TIFF differed by at most one 16-bit code. The ZIP and mounted DMG produced 2560 × 1707 corrected EXRs within 0.000003 per channel of each other on the same DNG.
- Built the [DMG, Windows installer and portable ZIP](BUILD.md#github-release-packages). Verified all three SHA-256 hashes and all 131 bundled camera and film data files across platforms. A temporary Windows install produced the same conversion-only EXR bytes as the ZIP at different scene EV settings. Removed the test install. The Mac app uses ad hoc signing and the Windows packages are unsigned.

### Linux x86-64 packaging feasibility

- The maintainer reported publishing 0.25.0 and asked whether a Linux DEB or RPM requires a local VM. Reviewed Qt, CPU rendering, LAPACK, image codecs, the separate Trichromate build inputs and the missing Linux installation rules.
- Recommended [WSL 2](https://learn.microsoft.com/en-us/windows/wsl/compare-versions) on the existing x64 build PC for a first CPU and SDR build. Use the requester’s distribution and release to choose [DEB](https://cmake.org/cmake/help/latest/cpack_gen/deb.html) or [RPM](https://cmake.org/cmake/help/latest/cpack_gen/rpm.html), then verify installation, color and export on a real target desktop. The Linux port remains untested. No software installed or release changed.

### Origin 0.26.0 · Automatic updates

- Requested GitHub updates and approved a dedicated Origin key in the Mac login Keychain. Created an Ed25519 identity for `local.origin.v2`. Only the public key goes in the project and Windows build. OS publisher signing and notarization remain separate.
- Added a version menu to the logo, a manual check and optional daily checks in the packaged Mac app and per-user Windows installation. The user chooses when to install. Development builds and the portable ZIP link to releases. CLI exports and snapshots skip the updater.
- Protected restarts during file work, dialogs and sidecar conflicts. Sparkle 2.11.1 verifies the signed, bundle-specific feed and DMG. WinSparkle 0.9.4 verifies the signed installer. Origin checks its internal version and uses fixed Inno Setup options for the installed path.
- Prepared [local 0.26.0 packages, two feeds and checksums](build/release). The previous ZIP comparison flagged Agfa Vista 200 + Fuji Crystal Archive DPII in the current Trichromate build. Both feeds mention it. Documented [publishing](BUILD.md#sign-updates-for-github-releases) and [updating](MANUAL.md#updating-origin).
- Passed 15 macOS CTest suites, 9 Windows suites and 4 [offline feed tests](tests/test_update_feeds.py). Repeated both native UI suites with the new unsaved-edit conflict test. Verified hashes for all five release assets. An isolated Inno Setup install of 0.25.0 upgraded to 0.26.0, launched the gallery and uninstalled cleanly.
- Used loopback test clients on both platforms. Each recognized the current version and accepted the newer download. Each rejected a modified package. Sparkle also rejected a modified feed and reached ready-to-install with the good image. Canceled before Mac replacement and intercepted the Windows installer callback in the download test. No push or publication. The first updater-enabled release needs one manual install. A live GitHub update and relaunch still require a subsequent published version.

### Origin 0.26.0 · GitHub draft release

- Requested a draft after committing the updater. Confirmed local and GitHub main both pointed to [d7fa6db](https://github.com/apushkarev/origin_v2/commit/d7fa6dbd7a45dec2b5c04d77e42d59566c028448). Created [Origin 2 v0.26.0 draft](https://github.com/apushkarev/origin_v2/releases/tag/untagged-66c26aaecfad4d31d85a) at that commit. The notes explain the first manual upgrade, the portable ZIP and the Agfa Vista 200 + Fuji Crystal Archive DPII change.
- Rechecked the three Ed25519 signatures with the committed public key and passed all four offline feed tests. Verified the draft notes and all six uploaded SHA-256 digests against the local DMG, setup EXE, portable ZIP, both XML feeds and checksum list. The draft remains unpublished. The latest public release is still v0.25.0.

### Origin 0.26.0 · Gentoo x86-64 test build

- The maintainer published 0.26.0 and requested a separate x86-64 build for a Gentoo user with Qt 6.12.1. That version satisfies [Origin's Qt 6.6 minimum](CMakeLists.txt). Retried SSH after the lease renewal. The Windows PC had no installed WSL distribution and remained unchanged.
- Used a temporary Linux VM on the Mac with Rosetta for amd64 execution, a Debian 13 amd64 build root and a separate Gentoo amd64 glibc root. Used the released camera and film data. Specified the [Qt drag event point type](tests/test_window.cpp) for Qt 6.12 and widened the [vectorscope gain selector](src/scopes.cpp) to fit Linux fonts.
- Created [local test packages](build/linux-test) with a [reusable packager](tools/package_linux.py) and [build notes](BUILD.md#gentoo-x86-64-test-build). The archive and DEB include the same x86-64 binaries and private math and codec libraries. Qt and its plugins come from the desktop. CPU rendering, SDR, no automatic updates. The published release and feeds stayed unchanged.
- All seven [Linux suites](build/linux-verification/ctestFinal.log) passed. On Gentoo Qt 6.12.1, [43 UI checks passed](build/linux-verification/gentooSuite.log) and eight requiring HDR or extra RAW fixtures skipped. Tested a regular user on headless [X11](build/linux-verification/gentoo-xcb.png) and [Wayland](build/linux-verification/gentoo-wayland.png). Verified DSC_9435 NEF and DNG calibration, along with JPEG, JPEG XL, AVIF, AP1 OpenEXR and ACEScct TIFF exports.
- Re-extracted and compared both packages and verified SHA-256 on the Mac. All 131 data files for 58 cameras and 68 film/print combinations matched the Windows 0.26.0 package byte for byte. Removed the temporary builder. Physical x86-64 desktop testing remains with the tester.

### Sony α6400 · Highlight recovery and shared RAW collection

- Investigated `4148623373.arw` and `9010934129.arw` with their matching DxO Linear DNGs. Origin 0.26.0 flags the ARWs. Both DNGs declare 65,535 but stop at 65,360 and 65,095, leaving Guided inactive. Replayed the saved DNG edits and tested all three modes at −2 EV.
- Collected 32 distinct RAW files in [Highlight Recovery](../../_profile_works/_test_pics/Highlight%20Recovery/README.md) and verified each copy against its source by SHA-256. Left source edits in place. The set includes 14 original samples, 10 Nikon recovery files, both Sony pairs and four controls. Two archived Minolta MRWs are outside Origin’s supported formats.
- Built a separate [Mac test app](<build/research/highlight-sa6400/Origin Highlight Test.app>) and [interactive comparison](build/research/highlight-sa6400/index.html). The detector triggered only on the two Sony DNGs among 30 supported files. Blending over five percentage points below the inferred ceiling reduced strong magenta counts in the sleeve and wheel crops from 10,613 to 65 and 38,100 to 26. [Measurements](build/research/highlight-sa6400/measurements.json) count artifacts. The original clipped colors are unknown.
- All 15 Mac suites passed. The test app reproduced both final Metal renders. CPU and Metal agreed within one 16-bit code. Native Guided and DNG Off matched 0.26.0 pixel for pixel. Windows remains untested. Kept the production code and regular app unchanged. Linux release is on hold.

## 2026-12-30

### Origin 0.26.1 · DxO highlight recovery on main

- After reviewing the Sony experiment across the collection, the user requested the tested behavior on `main`. Integrated the detector and five percentage point blend into Guided and Conservative on CPU and in the shared Metal and Direct3D shader. Photo info shows the detected clipping level. The J overlay uses that level, and Off keeps recorded values. Updated the [manual](MANUAL.md) and [CPU](tests/test_raw.cpp) and [GPU](tests/sensor_cases.h) cases.
- All 15 [macOS suites](build/verify-0.26.1/ctest.log) passed with Metal required. All 34 [full-resolution checks](build/verify-0.26.1/full-frames.json) passed at −2 EV. Both Sony DNGs matched the reviewed prototype in Guided and Conservative, and 0.26.0 in Off. Guided matched 0.26.0 for the other 28 supported files. The 11 existing edit sidecars stayed unchanged. Confirmed both Sony levels and the unchanged ARW input limit in Photo info. Windows execution remains unverified.
- Built the [local Mac app](<build/Origin 2.app>) from the recovery changes alone and verified its local signature, 58 cameras and 68 film and print combinations. Kept the [previous project build](<build/previous-0.24.0/Origin 2.app>). Left Applications, GitHub releases and the pending Linux work untouched.

### Origin 0.27.0 · Shadow color and DxO highlights

- Investigated a purple cast on shaded blue paint in a Sony α7R III file. At Profile EV 0 the pre-LUT XYZ floor affected 7,679 of 7,680 sampled pixels. The [study](build/research/sony-shadows/README.md) found positive local LUT determinants. The user requested the tested correction on main, the DxO fix from 0.26.1 and a [stable Mac and Windows release](https://github.com/apushkarev/origin_v2/releases/tag/v0.27.0) after verification.
- Added [shadow protection](BUILD.md#on-demand-camera-profiling) to CPU, Metal and Direct3D 12. Kept the SSFs, fitted cubes, decoder levels and edit settings intact. Updated the [chart replay](tests/reference.py), CPU and GPU tests, and [user guide](MANUAL.md). None of the 49,248 simulated exposure ramps reversed brightness, down from 12,815.
- Verified the packaged Mac app with [full-resolution exports](build/verify-0.27.0/package.log). Moving +1.5 stops between Exposure and Profile EV reduced the blue patch mean chromaticity difference from 0.04746 to 0.000036 in D50 u′v′. Guided matched 0.26.1 in the two measured Sony α6400 highlight regions. Counts above the magenta threshold fell from 10,613 and 38,100 with recovery off to 65 and 26 with Guided.
- Passed 15 [Mac suites](build/verify-0.27.0/macos.log), nine [Windows suites](build/verify-0.27.0/release-027.log) and four offline feed tests. [Independent decoders](build/verify-0.27.0/chart.log) checked 864 Nikon chart sites within one 16-bit code. Both Windows packages produced identical synthetic DNG exports. All 131 library files matched across the packages and 0.26.0.
- Verified an isolated Windows upgrade from 0.26.0 and clean removal. Both update clients accepted the new signed packages and rejected modified downloads in loopback trials. Sparkle also rejected a modified feed. Stopped the Mac trial before replacement and intercepted the Windows installer callback. Updated the [project app](<build/Origin 2.app>) and retained [0.26.1](<build/previous-0.26.1/Origin 2.app>).
