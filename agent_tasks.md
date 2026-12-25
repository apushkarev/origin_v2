# Origin v2 · Agent task log

The newest work is at the end. The [user guide](README.md) covers operation and the [plan](PLAN.md) describes the pipeline. The entries through 0.16.0 summarize our earlier discussion, the [SSF Works log](../ssf_works_v2/agent_tasks.md) and Origin history. Dates group related requests by local workday.

## Terminology and code

| Term used in the app or discussion | Meaning in Origin | Implementation |
|---|---|---|
| SSF, development profile | Camera spectral sensitivities are inputs to SSF Works. Origin loads the resulting camera transforms for each illuminant. | [profile.cpp](src/profile.cpp) · `Profile`, `Anchor`, [camera library](config/data/cameras/) |
| Scene light, illuminant | Selects the spectral transform. As shot, Follow source and Sampled control camera RGB gains. | [inspector.cpp](src/inspector.cpp) · `conversion`, [raw.cpp](src/raw.cpp) · `RawPhoto::gains`, `lamp`, `wbMode`, `sampledGains` |
| Profile EV, placement | Visible gain on balanced camera RGB before the NN-B fit and 33³ JzAzBz LUT. Scene Exposure is a separate gain after conversion. | [develop.cpp](src/develop.cpp) · `CameraTransform`, [camera_kernel.h](src/camera_kernel.h), `place` and `ev` |
| Scene tone, local tone, EQ | RGB and Y contrast share a pivot. Guarded Guided shapes shadows and highlights. The equalizer adjusts six bands of log luminance. | [scene.cpp](src/scene.cpp) · `SceneTone`, `Equalizer`, [localtone.cpp](src/localtone.cpp), [spatial_kernel.h](src/spatial_kernel.h) |
| CAT, creative white balance | Bradford chromatic adaptation in linear AP1. Pre-simulation CAT affects the film input. Shared Post-conversion CAT affects the final scene before OpenDRT. | [develop.cpp](src/develop.cpp) · `creativeCat`, `SceneGrade`, `Output`. Film uses `preCatOn/preTemp/preTint`. Shared uses `catOn/temp/tint`. |
| Photo curve before, pre-sim curve | The master and RGB channel curves ahead of the film response. Origin uses −8 to +4 EV about 18% grey. Trichromate's editor uses ACEScct. | [film.cpp](src/film.cpp) · `FilmPass::apply`, [film_kernel.h](src/film_kernel.h), `film.before`, `preScene`, `Frame::preFilm` |
| Look preset, Shaper, Density | The calibrated print response feeds the Oklab LUT. Shaper sets the print luminance blend. Density changes normalized brightness in EV before trims. | [film.cpp](src/film.cpp) · `parameters`, `FilmKey`, [Trichromate renderer](../trichromate_dev_v2/native/ofx/look.cpp), `shaperStrength`, `densityOffset` |
| Scene curve, DRT, Display curve, Auto Curves | Final manual scene adjustment, final CAT, OpenDRT, manual display adjustment, then automatic endpoints. | [preview_kernel.h](src/preview_kernel.h) · `sceneGrade`, `beforeDisplay`, `finishDisplay`, [autocurve.cpp](src/autocurve.cpp) |
| Open button, folder picker | Allow one picker at a time, release the native sheet and finish progress when the worker returns. | [openpanel.mm](src/openpanel.mm) · `Window::chooseNativeFiles`, [window.cpp](src/window.cpp) · `chooseFiles`, `fileJob` |
| Open folder, skipped files | The first readable RAW starts the viewer. A bounded pool reads embedded JPEG and RGB previews, preserves file order and reports partial failures. | [window.cpp](src/window.cpp) · `Window::importPhotos`, [raw.cpp](src/raw.cpp) · `RawPhoto::thumbnail`, `checkHeader`, `checkOpcodes` |
| Filmstrip refresh, paste edits | Each destination gets a separate RAW render. The viewer supplies the active photo. The background pool prioritizes visible edits and skips superseded results. | [window.cpp](src/window.cpp) · `Window::paste`, `queueThumbnail`, `refreshThumbnails`, `startThumbnail`, [raw.cpp](src/raw.cpp) · `RawPhoto::filmstripPreview` |
| Preview, scopes, filmstrip | Fit and zoom share camera data. The waveform, histogram and vectorscope read the frame. The skin monitor is a viewer overlay. | [window.cpp](src/window.cpp) · `Window`, [scopes.cpp](src/scopes.cpp), [preview.mm](src/preview.mm), [skin_kernel.h](src/skin_kernel.h) |
| Bypass, reset, edit JSON | Bypass retains stored controls. Reset restores defaults. Source sidecars end in `.origin.json`. | [processing.cpp](src/processing.cpp) · `Catalog::effective`, `resetGrade`, [edits.cpp](src/edits.cpp) · `restoreSettings`, [controls and help](assets/settings.json) |
| Export selected, batch export | Assign names in filmstrip order and export each photo at its chosen size in a bounded worker pool. Report failures together. | [window.cpp](src/window.cpp) · `Window::exportSelection`, `Window::exportFiles`, `photoWorkers`, [output.cpp](src/output.cpp) · `nextExportPath`, `exportPathAvailable` |
| Publish, web sharpening | Inspect a fitted display export at actual pixels and compare with the clean resize. | [Inspector](src/inspector.cpp) · `publishSize`, [Window](src/window.cpp) · `renderPublish`, [development](src/develop.cpp) · `PublishSource` and `developOutput`. |
| High Pass, Lighten, Darken, Texture, Global | Four output-pixel effects and final blend, gated by Web sharpening. Texture is the Surface Blur detail layer. | [Filter reference](research/publish/README.md) · [shared CPU and Metal filter](src/publish_kernel.h) · [GPU dispatch](src/preview.mm). |
| Fit image, long edge, Bicubic Smoother | Limit the longer side of each oriented crop, keeping smaller inputs intact. | [exportdialog.cpp](src/exportdialog.cpp) · `exportFit`, [output.cpp](src/output.cpp) · `ExportOptions::fittedSize`, [fit.cpp](src/fit.cpp) · `FitPlan`, [Metal kernels](src/fit_kernel.h), [develop.cpp](src/develop.cpp) |
| HDR output, PQ, EDR | OpenDRT renders P3-D65 in BT.2020 at up to 1,000 nits. PQ is ST 2084. The waveform reads nits before the Mac viewer rolls off highlights to fit its EDR headroom. | [HDR](README.md#hdr-photographs) · [drt_kernel.h](src/drt_kernel.h), [hdr_kernel.h](src/hdr_kernel.h), [wave_kernel.h](src/wave_kernel.h), [edr.mm](src/edr.mm), [monitor.metal](src/monitor.metal) |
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
- Updated CPU and Metal preview, cache keys, spatial guides, scopes, thumbnails, export, example gallery, sidecars, the [guide](README.md#film) and [plan](PLAN.md). Installed the [signed app](<build/Origin 2.app>) on `main_experimental_shaper` and preserved [0.16.0](<build/previous-0.16.0/Origin 2.app>). Camera and film libraries were left alone.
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
