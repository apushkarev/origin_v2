# Origin v2 · RAW converter plan

**Goal** — develop RAW photographs from the [supported cameras](README.md#supported-cameras) on macOS and Windows x64 with measured SSFs and on-demand camera profiling. Choose the illuminant, recover clipped channels where evidence remains, edit in linear light, and export a faithful scene master or the same OpenDRT rendering shown in the preview. Keep the CPU reference available for future GPU backends.

[Joint roadmap](../ssf_works/docs/raw_pipeline/plan.md) · [Camera measurements](../ssf_works_v2/PROFILE_PLAN.md) · [Measurement format](../ssf_works_v2/PROFILE_FORMAT.md) · [Research and A/B viewer](../ssf_works/docs/raw_pipeline/research.html)

## Current build and reference

The [interactive mockup](mockup.html) is the reference for layout, default expansion, labels, help, shortcuts and gestures. The [first native window](src/window.cpp) implements that workspace in C++20 and Qt 6 Widgets. See the [build and test guide](BUILD.md). Make future interaction changes in both versions and compare at desktop and compact window sizes.

**Available now.** The native developer opens [compatible Bayer RAW and integer RGB Linear DNG files](MANUAL.md#camera-matching-and-file-formats). It ships with five studio profiles, 51 active RAW-to-ACES profiles and two D3500-based test entries. Cameras with an installed SSF profile start at As shot and Measured daylight → Sun. Choose Honeycomb 4690 K with Follow source to reproduce the DSC_9435 baseline. Other compatible Linear DNGs use the embedded matrix and as-shot neutral. The app provides individual and folder import, automatic source sidecars, explicit Recipe JSON exports, batch paste, Guarded Guided shadows and highlights, two saturation controls, a six-band frequency equalizer, device-pixel Fit, incremental zoom rendering, two Auto Curves modes, input and display clipping, highlight recovery, camera RGB white balance sampling, a Metal preview and waveform on macOS, Direct3D 12 preview, scopes and export on Windows, and original-size or reduced batch export to TIFF, JPEG, JPEG XL, AVIF, PNG and conversion-only Linear DNG. See [current controls and limits](MANUAL.md).

**Next milestone.** Validate the broader decoder set and characterize exposure scale beyond the two measured files. Float DNG, more camera profiles, recovery validation, mixed spectra, standalone recipe import and floating-point linear AP1 export are pending. Keep CPU rendering as the numeric reference for Metal and future backends.

## Decisions and first RAW deliverable

- **Display** — use [OpenDRT 1.1.0](https://github.com/jedypod/open-display-transform/releases/tag/v1.1.0) for preview and SDR delivery, following the visual A/B. Keep the alternative rendering experiments in the research project. Record the exact OpenDRT source, settings and notices. The [upstream implementation](https://github.com/jedypod/open-display-transform/blob/v1.1.0/display-transforms/opendrt/OpenDRT.dctl) and [local NumPy port](../trichromate_dev_v2/src/trichromate/gui/opendrt.py) identify GPLv3. Review distribution and dependency terms before sharing binaries.
- **Camera color** — read a measured SSF, select the scene SPD and fit NN-B plus a JzAzBz C² PHS correction on the CPU. Share the resulting in-memory grid between preview and export. Origin includes the spectral references and requires no Python runtime.
- **First RAW build** — open D3500 DSC_9435 with the matching profile for the assumed 4690 K honeycomb lamp. Show a correctly oriented, zoomable OpenDRT sRGB preview, exposure control, sensor clipping overlay, numeric pixel inspector and a 16-bit sRGB TIFF export. Compare the same saved pixels in an independent color-managed application. Use the matching flat and patch geometry for laboratory comparisons only. The chart image and exported mean patch vectors are two different tests.

## O0 · Native window and processing boundary

Keep the CMake [Qt 6 Widgets](https://doc.qt.io/qt-6/qtwidgets-index.html) shell. It renders immutable settings on a worker, coalesces pending changes and discards superseded results. Prototype a Rust core built by Cargo behind the same interface. Evaluate [CXX](https://cxx.rs/) for a small typed interface carrying image handles, immutable parameters, jobs and results. Keep Qt objects on the GUI thread. Put [LibRaw](https://www.libraw.org/docs/API-CXX.html) and any DNG SDK calls behind narrow native adapters with explicit buffer ownership. Catch errors at the boundary and test cancellation while closing or switching files.

The initial GPU backend uses native Metal compute on macOS behind the Qt worker interface. The production CPU path remains the reference and fallback. The Windows backend uses native Direct3D 12 compute and the same CPU fixtures. Measure readback and monitor conversion before moving presentation to a native texture.

**Windows x64.** The [Windows build](BUILD.md#build-on-windows-x64) uses MSVC, Qt, OpenBLAS and the Mac-generated Trichromate library. It supports sRGB, Display P3, ACEScct TIFF, linear AP1 Open EXR, Linear DNG, SDR JPEG XL and AVIF. Keep HDR PQ preview and export exclusive to macOS until Windows HDR can be tested on a suitable display. Use the [SDR-only checks](BUILD.md#verification) for shared edit files. [Direct3D 12 preview and export](research/preview/direct3d.md) cover sensor flags, reconstruction and recovery, camera conversion, Guarded Guided shadows and highlights, all six frequency bands, Trichromate, manual curves, OpenDRT, Auto Curves ranking, scope traces, Fit, Publish and RGB packing. Double-precision adapters also evaluate the camera spline and pack Linear DNG. The CPU remains the reference and handles LibRaw decoding, broad highlight regions, the profile solve, precise Auto Curves endpoint checks, Qt presentation, codecs and file writes. A failed GPU export restarts the entire image on CPU. Desktop scaling and physical display color still need interactive validation.

**Decision test.** Render one real preview and a test ramp through a 33³ tricubic lookup, scene exposure and OpenDRT. Measure cold startup, warm slider-to-display latency, memory, copies and parity. Try a 2 MP preview with a provisional p95 target of 50 ms for warm exposure updates on a named reference Mac. Ensure a CPU-only build can render the same file. Compile an early Windows build and require a real D3D12 render comparison before claiming parity. Record hardware and drivers. If the Rust bridge or packaging outweighs the benefit, keep the same fixtures and image API in C++/Qt and evaluate wgpu-native. Keep a single production CPU implementation.

### O0a · Main window

| Region | Implementation reference |
|---|---|
| Header | Origin 2, Open, Undo, Redo, Out color space (sRGB, Display P3 and, on macOS, HDR PQ · 1000 nits) and Export. Save the output space per photo and default to sRGB when absent. Show export success for 3.6 seconds in the space between Redo and Out color space. Fade it out without changing the viewer size. |
| Image header | Previous and next, filename, position, camera model, shutter speed, aperture, ISO, hold-to-Compare, clipping and grid. Omit missing capture data. On narrow windows put the capture details under the filename inside the same bar. Click the filename to open Photo info without switching tools. |
| Viewer | Fit to the physical image area with a small margin. At 100% map one image pixel to one device pixel. Support pan, wheel zoom about the pointer, double-click to toggle Fit and 100%. Preserve framing when comparing. |
| Lower toolbar | Filmstrip and hand on the left. Center zoom out, Fit, 100% and zoom in. Place Crop, Perspective correction and Rotate 90° clockwise on the right. The filmstrip opens beneath the viewer with an outlined selection and an edit mark. |
| Right sidebar | Waveform opens by default in a fixed scope area above Adjust, Film and Publish, 85% as tall as the sidebar is wide. The tab row uses the same background as the controls. Only the controls beneath the tabs scroll. Keep scope selection and the active tab when changing photos. |
| Adjust | **Reset all adjustments**, **Conversion Settings**, **Enable film**, **Post-conversion CAT**, **Scene tone**, **Shadows & Highlights**, **Saturation**, **Frequency equalizer**, **Curves** and **Auto Curves**, in that order. Frequency equalizer and Curves start closed. The rest start open. Conversion Settings contains the WB pipette and stays active. Every grading header has a bypass switch. Right-click an interior curve point to remove it. Collapsing a section preserves its effect. |
| Film | **Reset all adjustments**, **Post-conversion CAT**, **Enable film**, film and print selection, **Pre-simulation CAT**, **Pre-simulation curve**, **Print curve tuning**, **Look preset**, **Trims**, then the shared **Curves** and **Auto Curves** sections. Pre-simulation CAT, Print curve tuning and Look preset open initially. |
| Crop and perspective | A contextual bar above zoom offers aspect ratio or guide status, Preview, reset and Done. Turn the image clockwise in quarter turns after camera orientation. Rotate the normalized guides, corrected crop and aspect ratio together. Hold the image still while drawing or moving a guide. Apply the new correction automatically on mouse release. Apply rotation, perspective and crop at camera sampling time for the preview, zoom tiles, Publish and export. |
| Photo info | A separate nonmodal window follows the selected photo and edits. Source and preview sizes, file and camera details, profile, selected light, balance mode, exposures and display path. Hover the RAW viewer for camera RGB before white balance and exposure. |

Use the mockup's charcoal surfaces, amber active state, muted uppercase collapsible headings and brighter mixed-case setting names. Every setting label opens help with its purpose, choices or range, step and reset value as applicable. Use a fixed, centered chevron that rotates when the section opens. Keep section help and reset independent of disclosure. Drag slider labels for continuous changes, allow numeric entry and double-click tracks to reset. Group a drag into one undo step. A click on the CCT/Duv readout opens the active spectrum. Keep the control text, defaults and ranges in [settings.json](assets/settings.json).

**Compare** shows the full original while the mouse button or Y is held. The scopes follow it. Release, Escape, cancellation or window deactivation restores the edit, including after a release outside the button. Comparison changes neither history nor export. For rendered images the original is the loaded rendering. RAW comparison uses the initial development at the same display target. Use F for filmstrip, W for camera WB sampling, H for pan, J for clipping, G for grid, 0 for Fit, ± for zoom and the arrow keys to step through photos outside an active control.

**Folder workflow.** One native macOS Open panel accepts a file, multiple files or a folder. Limit local import to ARW, CR2, CR3, DNG, NEF, ORF, RAF and RW2 across Open, folders, file drops, Finder and the command line. Restore the last successfully opened folder at launch. Provide an empty drop area on first use and when the folder is unavailable. Keep bundled examples behind `--gallery`. Opening a directory shows just its supported photographs, with a single progress dialog across the batch. Open the first readable RAW and collect the remaining previews in parallel, preserving file order. Accept embedded JPEG and packed RGB previews. Report individual failures in the toolbar and keep the existing filmstrip if all files fail. Use the active whole-image render before overlays. Develop other sources in parallel with their own WB, crop and Auto Curves analysis. Use up to four low-priority workers and check the current viewport each time a worker becomes available. Give visible edits priority and finish pasted selections beyond the visible strip. Discard results when the folder, edit or output target has changed. Command-click toggles a selection and Shift-click selects a range. The thumbnail menu opens after button release. Defer loading and pasting until the menu closes. Keep independent history for each destination. Command+0 fits, Command+1 selects 100% and Command+2 selects 50%. Use Ctrl for these shortcuts on Windows.

**Olympus import.** Use the matching Stylus 1 or XZ-2 SSF for ORF and matching camera RGB DNG. Use the LibRaw matrix for other supported Olympus Bayer files without an SSF. Identify the active conversion in Info. When an SSF becomes available, carry over validated same-camera matrix edits in memory and save them on the next edit.

**Linear DNG framing.** Prefer original output dimensions from DNG metadata, then a matching RAW header and verified model dimensions. Use Camera crop by default and honor saved Full DNG, 3∶2 and 4∶3 framing. The crop overlay operates inside this base frame. Use the same geometry for preview, picking, masks and TIFF. All nine DxO D3500 files have valid exported dimensions but unusable original-size fields. Their decoded RGB matched rawpy and each defaulted to 6000 × 4000. On DxO Stylus 1 RGB files, avoid the 16-column mosaic trim. The 77 matched ORF and DNG pairs retain 3968 × 2976 framing with orientation applied.

### DSC_9435 · verified first RAW build

- The D3500 [measurement](config/data/cameras/index.json) includes the original Adaptive PCA 4/5/4 SSF and Honeycomb-4690 spectrum. Both matched the former camera and capture packages sample for sample.
- Both unpacked 6016 × 4016 mosaics matched rawpy byte for byte. The default crop starts at (8,8) and produces 6000 × 4000. Both have zero saturated sites. [Calibration](config/data/d3500-reference.json) uses 398 uncorrected M13 cell samples per file and the capture gains. The flat field is used for estimating the SSF. The image itself keeps the original illumination falloff.
- Native XYZ and AP1 agreed with Python within 1e−8 on 1,742 patch and range vectors. Both tagged TIFFs agreed with the independent calculation to one 16-bit code at each of 864 sampled sites. These tests check implementation parity. They do not establish physical accuracy for an unknown lamp, validate reconstruction or measure absolute scene brightness.
- See the [verification guide](BUILD.md#verification) for the fixtures, assumptions and remaining limitations. The following stages describe the full converter target.

## O1 · Decode and characterize one image

1. Read camera identity, dimensions, orientation, sensor crop, CFA layout, channel black/white, available black deltas, linearization, bad pixels, as-shot WB and any prior corrections. Support Bayer and three-plane LinearRaw DNG as distinct paths. Identify which decoding steps have already run. Report unsupported layouts or required opcodes explicitly.
2. Preserve unpacked source samples and compute per-site saturation and validity in the corresponding sensor coordinates before any WB, lens gain or exposure. Linearize, subtract calibrated black, normalize to a documented common float scale and preserve signed noise and values above 1. Keep separate sensor, input-file and display clipping indicators. Avoid bounded integer development as an intermediate.
3. Propagate validity through defect correction and demosaicing. Establish a CPU baseline using a matched Bayer path with no reconstruction. For an already linear DNG, skip demosaicing and distinguish recorded limits from inferred sensor clipping. Preserve metadata WB state. Unknown camera coordinates require a warning or an explicit compatible profile.
4. Validate the measurement and SSF hashes, camera ID and supported input state. Check D50, Honeycomb and intermediate-temperature vectors against the independent SciPy reference.
5. Convert D50 XYZ to linear [ACEScg](https://docs.acescentral.com/encodings/acescg/) at ACES white. Keep this signed, unbounded buffer available for edits. Provide a 1:1 inspection mode with full-resolution reconstruction.

**Exit test** — reproduce the [decoder experiment](../ssf_works/docs/raw_pipeline/recovery.md) on the [12 Bayer and two linear DNG fixtures](../ssf_works_v2/data/test_images/highlight%20restoration/). The older WB/scaling path produced **835,660** newly white trusted sites. Require zero newly clipped trusted sites through the equivalent scaling stage. Check midtone scale, compare every channel of both LinearRaw inputs to the stored samples and verify unchanged sensor flags while moving WB and exposure. Recheck this independently of profile quality.

## O1a · Install and recognize camera measurements

Keep one active measurement per camera and retain alternate revisions for comparison. Resolve each entry in `config/data/cameras/index.json` to `<camera-id>/<revision>.ssf-camera.json` using the [shared format](../ssf_works_v2/PROFILE_FORMAT.md). Package this data tree for standalone startup.

[Batch import](BUILD.md#import-raw-to-aces-camera-measurements) uses the SSF Works writer. RAW-to-ACES provides 52 measurements including an alternate for the Nikon Z f. Keep the studio Z f revision selected by default. See [profiles by source](README.md#supported-cameras) for the complete list. The original camera fixtures are listed below.

| Camera | Stable ID | Matching and round-trip fixtures |
|---|---|---|
| Canon EOS R5 Mark II | `canon-eos-r5-mark-ii` | Measured RAW-to-ACES `EOS R5m2` sensitivity, CR3 and DxO Linear DNG, 8192 × 5464. |
| Canon EOS R6 Mark II | `canon-eos-r6-mark-ii` | Measured RAW-to-ACES `EOS R6m2` sensitivity, CR3 and DxO Linear DNG, 6000 × 4000. |
| Nikon D3500 | `nikon-d3500` | `NIKON D3500` NEF and Nikon D3500 DNG, starting with DSC_9435. |
| Nikon Z f | `nikon-z-f` | Session 5 `NIKON Z f` NEF. The companion DNG requires unsupported opcodes. |
| Leica M9 | `leica-m9` | `Leica Camera AG` with `M9 Digital Camera` in the native DNG. |
| Olympus Stylus 1 | `olympus-stylus-1` | The installed SSF matches the shared Session 4 `STYLUS1,1s` identifier. The ORF and the Adobe and DxO DNGs open at 3968 × 2976. Confirm identity for other 1s bodies. |
| Olympus XZ-2 | `olympus-xz-2` | Installed SSF from PC170023 and PC170024. Verified the seven studio pairs, matched the 3968 × 2976 camera crop and tested P8221257.ORF. |

Read make, model and DNG UniqueCameraModel from the source. Normalize case and whitespace, then check approved aliases, sensor variant and input coordinates. Show the resolved camera, measurement revision and available lights. Allow a library refresh after installation. Keep loaded photos on their in-memory revision. Resolve the active measurement on reopen. Show the detected model in the toolbar and the profile revision in Info. Where no supported profile or matrix path exists, skip the file and report the reason.

**Exit test** — open one matching studio chart per camera and test every available native/DNG pairing. Compare black subtraction, white levels, scale and WB before comparing the developed patches. Initial SSF Works measurements show different RAW and DNG signal scales for the same exposures. Derive normalization from the decoder and calibration metadata. Avoid hard-coded file ratios. Check the two Olympus cameras cannot select each other's packages. Reopen saved edits after installing a newer revision and after relocating the data directory.

## O2 · Conversion Settings, post-conversion CAT and exposure

Use two independently resettable sections. **Conversion Settings** groups Scene light, source lock, white balance and pipette, the spectrum readout, Profile EV and Recovery. **Post-conversion CAT** adjusts the white of the developed scene with a chromatic adaptation transform (CAT). It works with every light, including a fixed fluorescent or LED preset.

### Scene light · six source groups

Show one group selector and the controls for the active group. Populate it from the shared illuminants and the selected camera’s additional spectra. Place the source lock and CCT/Duv readout below the swatches or Planckian controls. Follow with a single row of white balance buttons for **As shot**, **Follow source** and **Pick**. After a pick, **Sampled** recalls the saved gains. Put **Profile EV** and **Recovery** underneath.

| Group | Lights | Control |
|---|---:|---|
| Planckian | 14 | **CCT (K)** slider with numeric entry, plus **Tint** on a green–magenta axis. The `Planck` anchors span 2200–10000 K. CCT selects the matrix and LUT. Tint applies a CAT before conversion. |
| Fluorescent | 27 | A grid of colored squares, nine columns by three rows where space permits. Wrap at narrower widths. Keep FL1–FL12 followed by FL3.1–FL3.15 in catalog order. |
| Blue Bump LED | 5 | The same square selector for LED-B1–LED-B5. Use the profile family `Blue-pump LED`. |
| Special LED | 4 | The same selector for LED-BH1, LED-RGB1, LED-V1 and LED-V2. |
| D50 | 1 | Select the Daylight D50 profile directly. Keep it distinct from Planckian P5000. |
| Measured daylight | 5 | The same selector for Zenith-04, Sun-50, Shade-clear-111, Shade-cloud-285 and **Blue sky** (`Blue-sky-D12000`). Label the fifth square as a proxy. |

The six groups cover all **56 default lights**. Group Blue sky with Measured daylight in the UI and preserve its ID. Show Honeycomb and Custom separately when available. SSF Works can include a measured SPD with the camera.

**Display-referred squares.** Integrate each packaged SPD against the CIE 1931 2° observer on its full wavelength grid. Start at Y = 0.40 relative to display white and convert XYZ directly to the active sRGB or Display P3 target. All 41 squares fit both gamuts at that luminance in the current library. For future out-of-gamut colors reduce chroma toward display white at constant Y. Apply the target transfer and monitor conversion once each. Keep the squares independent of image WB, both CAT controls, scene edits and OpenDRT.

Put a short ID under every square. At Y = 0.40, FL4 and FL3.1 both round to `#DD9C5C` in 8-bit sRGB despite their different spectra. Use a selection outline and checkmark, keyboard navigation and accessible names. Show the selected ID, CCT and Duv when known, plus the SPD on request. Select the exact matrix and LUT by string ID, keeping FL3.1 distinct from FL3.10.

### Camera conversion

1. **Choose the source.** Use the selected SPD to fit the matrix and residual. Calculate Planckian spectra directly from 2200 to 10000 K. Preserve the exact requested temperature in the lamp ID and CCT control. Keep a bounded, per-revision cache of fitted transforms.
2. **Balance once.** Start with green-normalized metadata gains. In **Follow source** mode, update the gains with the chosen lamp or generated Planckian spectrum. **As shot** is the default. A pick uses unclipped, unbalanced 5 × 5 linear RGB means and sets **Sampled** to `[G/R, 1, G/B]`. Both modes keep their gains when changing lights. Preserve sampled gains in sidecars, undo and same-camera paste. Keep the creative CAT settings and bypass state independent. Account for WB already baked into LinearRaw. Apply Planckian tint to recovered, balanced camera RGB before NN-B and the JzAzBz LUT. Zero tint is identity. Tint leaves the CCT and illuminant SPD unchanged.
3. **Validate the tint transform.** Prototype a Bradford CAT `A` in XYZ for the residual green–magenta correction around the balanced D50 white. Express it in balanced camera coordinates as `M⁻¹ A M`. Test the profile’s 3 × 3 `linear` camera-to-XYZ matrix as `M` for conditioning, neutral accuracy and continuity throughout the CCT range. Verify against chart and skin samples before adopting it. Never apply an XYZ matrix directly to sensor channels.
4. **Profile EV** applies a visible gain to balanced, calibrated camera RGB before NN-B and the JzAzBz LUT. Keep the gain in the converted result. Start at 0 EV, with an optional reference-patch match for controlled sessions. Shutter and ISO alone cannot establish scene reflectance.

### Exposure order and preset compatibility

Given recovered and balanced camera RGB `x` including any Planckian tint, let `F` be the full camera profile. Let `p` be Profile EV and `e` be Scene tone → Exposure.

```text
XYZ_D50     = F(2^p × x)
clean_AP1   = D50_to_AP1(XYZ_D50)
graded_AP1  = SceneGrade(clean_AP1, exposure = 2^e, tone, local, EQ, saturation)
printed_AP1 = Film(pre_curve(pre_CAT(graded_AP1)), look, print_tuning, LUT, trims) if enabled else graded_AP1
scene_out   = post_CAT(scene_curves(printed_AP1))
display_out = auto_curves(display_curves(OpenDRT(scene_out)))
```

Apply each exposure once. A capture one stop below calibration can use **Profile EV +1, Exposure 0**. Leave that gain visible. Raising Exposure to +1 adds another stop. A nonlinear profile may change color with input level, so the two sliders are independent. Only an explicit edit to Exposure can offset the brightness. Neither slider changes sensor clipping evidence.

Record `profileEvMode = visible-pre-profile` with both values. Preserve the historical normalized placement experiments. For a confirmed legacy recipe with compensated placement `p` and scene exposure `e`, retain `p` and use `e − p` for scene exposure to reproduce its brightness where the intervening stages are linear. Flag ambiguous versions or out-of-range translations for review. For Python parity, call `profile.xyz(2**p * x, light, balanced=True)` with its optional placement and exposure at zero. See the [profile contract](../ssf_works_v2/PROFILE_FORMAT.md).

| Setting | Range or choices | Reset |
|---|---|---|
| Camera WB | As shot, Follow source, Pick (Sampled after picking) | As shot |
| Planckian CCT, Tint | 2200–10000 K in 10 K steps, −100…+100 by 1 | 5500 K, 0 |
| Profile EV | −3…+3 EV by 0.1 | 0 |
| Recovery | Off, Conservative, Guided | Guided |
| Pre-simulation CAT and Post-conversion CAT | 2500–10000 K in 10 K steps, tint −100…+100 by 1 | Enabled, 6000 K, 0 and identity |
| Scene tone → Exposure | −4…+4 EV by 0.05 | 0 |
| RGB contrast, Y contrast, Whites, Blacks | −100…+100 by 1 | 0 |
| Amount for each region | −0.80…+0.80 EV by 0.01 | 0 |
| Tonal Width for each region | 2…8 EV by 0.1 | 4 EV |
| Radius for each region | 0.10…5% of the long edge by 0.05 | 1% |
| Pivot | 0.01–0.50 by 0.01 | 0.18 |
| Subtractive and additive saturation | −100…+100 by 1 | 0 |
| Frequency equalizer | −100…+100 for each of 0.05%, 0.1%, 0.16%, 0.3%, 0.55%, 1% of the long edge | 0 |

### Pre-simulation CAT and Post-conversion CAT · CCT and tint

The film-only CAT acts on graded linear AP1 before the pre-simulation curve. The shared Post-conversion CAT follows the manual Scene curve and immediately precedes OpenDRT, including with film disabled. Both feed scene TIFF and EXR exports with corrections. Conversion-only output bypasses both. Provide **CCT (K)** and **Tint** sliders with numeric entry, bypass and reset. Interpret the controls as the scene white to neutralize. Reset to the exact ACES working white and an identity transform. Treat the displayed 6000 K and zero tint as the exact identity preset. Express tint as a signed offset from the working white’s Duv in CIE 1960 uv. Check that increasing Kelvin warms the image and positive tint adds magenta.

Convert linear AP1 to XYZ, adapt the selected white to the ACES white at equal Y, then return to AP1. Cache the composite 3 × 3 matrix. Preserve signed and above-white values. A change here reuses the developed AP1 buffer and leaves RAW gains, lamp, recovery, camera profile and sensor clipping flags untouched. Keep exposure, tone, local adjustments and saturation upstream of both creative CATs.

**Exit tests**

- Verify that the six groups expose all 56 lights exactly once. Select Blue sky under Measured daylight, reopen the edit and check its proxy ID. Test partial packages, keyboard selection, sRGB/P3 squares and a deliberately mismatched camera, including the Z f/D700 reversal in the [old registry](../origin_raw/cameras.json). Compare LED-B4/P5000, FL11/P4000 and D50/P5000 at matched neutrals.
- Check exact Planckian endpoints, continuity across validated intervals, gray picks and WB reset without doubled gains. Compare each stage to Python on the seven D3500 pairs and the Z f. Match the [bracket study](../ssf_works/docs/raw_pipeline/capture_ev.md) under its original 648-patch fit and reference assumptions, then report deviations for the full profile.
- Use an unclipped linear neutral ramp and identity profile to verify gains of 1×, 2× and 4× for (p,e) = (0,0), (+1,0) and (+1,+1). For real profiles compare each value with the reference reader. Confirm changing Exposure reuses the profiled buffer and changing Profile EV invalidates it.
- Test each CAT alone and both together. Check identity at reset, the direction of both axes, neutral ramps, skin and bright saturated samples. On a fixed FL11 profile, changing post-conversion CCT or tint must update the preview and live scopes with no camera-profile evaluation. Reopen the edit and verify the same output.

### Film · Trichromate print simulation

The native tab shares Post-conversion CAT, Auto Curves and Curves with Adjust. Keep the shared CAT above film selection in the UI. Pre-simulation CAT belongs just above the pre-simulation curve. The manual Scene curve follows the print and precedes the shared CAT. The manual Display curve follows OpenDRT. Auto Curves measures that result and runs last. Both tabs start with the same **Reset all adjustments** action. The shared **Enable film** switch follows Conversion Settings on Adjust and CAT on Film. Bypass disables the selectors and five film control groups, preserving their values and local switches. The look preset uses the stored film and paper calibration with no manual exposure, symmetric placement or black lift offsets. The pre-simulation scene curve feeds the calibrated print. The Oklab LUT always samples the full absolute shaper F(Y). Print tuning, shaper strength and normalized density set H(Y) from the same scene Y. Look preset contains Shaper, initially 0.50, and starts expanded. Use a fixed 0.18 reference for normalized luminance. In normalized mode, scale the cube’s brightness contribution along with the print curve. With L equal to the cube output Y and w equal to Shaper × Tone scale, the target is H × (L/F)^w. Keep full residual luminance in Print absolute and neutralize the deepest shadows at constant Y. Origin 0.17.0 and OFX 2.4 use the same v4 catalog with all 68 multi-exposure bakes.

Use the same Oklab catalog and Metal transform as the Trichromate OFX, with the linear AP1 to XYZ D50 bridge in Origin. Cache camera and film output separately. Invalidate the print for Pre-simulation CAT, scene or film changes. Reuse it across Post-conversion CAT, final curves and display changes. Sample the pre-simulation histogram after scene grading and Pre-simulation CAT. Render the visible zoom region with spatial overlap, full-image Auto Curves analysis, thumbnails and full-size RGB exports through the same pipeline. Keep Linear DNG at the camera conversion boundary. Verify the entire catalog against the CPU reference, including print tuning, look overrides, trims, bypass and edit restoration.

At the [film input](src/film_kernel.h), keep signed linear AP1 through the pre-simulation curve. For a positive peak P, set k = P/256 and map each negative channel x to kx/(k − x) before the D50 matrix. This joins the identity with unit slope at zero and bounds the undershoot at −k. The smallest D50 Y coefficient is blue (0.04380648), so the resulting Y exceeds 0.04P. This protects both the Y division and print gain without clipping the high end. A nonpositive peak supplies black. Use the same function on CPU and Metal, without changing the cached camera buffer or the histogram.

## O3 · Recover actual highlight loss

Origin 0.23.2 defaults to Guided for new images, conversion resets and command-line exports. Saved edits keep their recovery mode. Guided uses intact neighbors for single-channel losses. On broad highlights with two clipped channels and a consistent unclipped rim, [RawPhoto::buildHighlightMap](src/raw.cpp) estimates the ratios to the last surviving channel in an upright grid with eight-pixel spacing. [CPU and Metal recovery](src/recovery_kernel.h) use that channel to guide the missing values and hold the estimated color into the fully clipped core. Small or mixed areas retain the local and neutral fallbacks. The clipping mask stays intact.

Keep this in camera space using original evidence, upstream of the nonlinear profile. Use surviving channels and their noise levels. A balanced coordinate system may be used internally if gains are tracked and applied only once. Cache source masks independently of reconstruction. Recompute any WB-dependent fallback when the rendered neutral changes.

- **One or two missing channels** — estimate log color ratios from valid nearby donors using confidence-weighted multiscale filtering and edge direction from surviving channels. Fit brightness from valid components, enforce saturation lower bounds and feather the transition. Protect unmasked samples.
- **All channels lost** — segment connected cores, assess boundary color consistency, area and edge contact. Compare propagation on small coherent cores with a conservative neutral or emitter-color fallback on uncertain regions. Mark inferred tone and color. Texture and peak brightness are unknown here.
- **Inspection** — Off, Conservative and Guided modes, a confidence overlay, per-channel mask, hold-to-Compare at the current zoom and reset. Keep the estimate separate from the Highlights tone slider.

**Exit test** — use [synthetic +1/+2 EV masks and real RAW crops](../ssf_works/docs/raw_pipeline/recovery.md), then registered, unclipped reference exposures when available. Score one, two and three lost channels separately with brightness error in stops, color angle, frame p95, halos, boundary gradients and changes on trusted sites. Compare no recovery, neutral fill, local and multiscale baselines. At +2 EV the previous two-channel median frame error was 0.255 stops. All-channel p95 color angle was worse with soft propagation than neutral fill. Require explicit review of wires, foliage, skin, lamps and bright windows before enabling an automatic mode.

## O4 · Scene edits, preview and session behavior

- [Scene tone](src/scene.cpp) uses linear AP1 Y in stops around Pivot, initially 0.18. Apply RGB contrast per channel, then Y contrast via one gain. Both use the same pivot. Keep Blacks and Whites as ±0.8 EV end trims. Positive Blacks deepens blacks. Preserve the [four fixed zones](tone-zones.html) for older edits until a local method is chosen.
- [Local tone](src/localtone.cpp) uses the exposed and contrasted AP1 Y relative to 18% gray. Filter the mask in stops. Apply the resulting exposure to the original RGB. Independent smooth ramps for Shadows and Highlights share a guard at −10 to −6 EV. Cache the two most recent guided bases by guide and pixel radius.
- Calculate multiscale gains from camera AP1 log Y before either creative CAT. Use half-octave residuals and taper the 1% control to zero by 2%. Ignore earlier EQ settings. Multiply the result into RGB alongside tone, then apply subtractive and additive saturation, optional film and the final scene curves. Keep full-resolution export consistent with the 100% preview. Check bright edges and noise as well as neutral and colored patches.
- Follow the O0a workspace. Keep per-photo history in the editing session and preserve the original for comparison.
- Save the display target and clockwise rotation in each photo’s edit. Default to sRGB and zero turns for older files. Preserve saved spaces in mixed batches when supported and keep batch overrides separate. The current `.origin.json` sidecar checks the filename, size and modification time. Back up an incompatible file on the first new edit and keep external changes protected. Image exports leave the source sidecar in place and write no companion JSON. Future revisions should also pin source and profile hashes in editable sidecars. Save the light family and exact ID or Planckian CCT, source lock, gain mode, actual gains and RAW tint separately from post-conversion CAT enablement, CCT and tint. Preserve the CAT method/version, both exposures and their gain convention, reconstruction, scene edits, display preset and export settings. Older edits open with the new correction bypassed.
- Cache decode, recovery, profile, scene and display separately. Invalidate only dependent stages. Render a quick linear-light proxy while dragging, then refine visible tiles with sufficient border context. Test seams against a full-frame render and preserve global recovery context. Cancel stale jobs and never display an old result over a new file.
- Share a single rendering function for preview and file output. Reproduce [OpenDRT Standard at 100 nits](../ssf_works/docs/raw_pipeline/display.md), with the tested sRGB/Rec.709 dim and P3-D65 bright surrounds. Feed the reference port XYZ D65 from AP1 via the agreed adaptation. Request linear display output. Apply the sRGB transfer once for sRGB and [Display P3](https://www.w3.org/TR/css-color-4/#predefined-display-p3). Tag the target, then apply monitor conversion once for viewing only. Verify [Qt color handling](https://doc.qt.io/qt-6/qcolorspace.html) on actual displays and when moving between monitors.
- Compare the pinned upstream transform, local NumPy reference, CPU and GPU on float patches, gray ramps, saturated primaries, signed AP1 and HDR values. Use the [82 Trichromate TIFFs](../trichromate_dev_v2/test_images/photos/) as AP1/ACEScct by explicit dataset override, including the 17 conflicting tags. Use these for display and edit testing only.

**Metal migration in 0.7.0.** Phase two runs the [camera profile](src/camera_kernel.h) on Metal, including camera gains, tint, NN-B, JzAzBz, the 64-sample cubic lookup, the signed linear extension and conversion to AP1. Camera RGB is cached separately from AP1. The [scene and display pass](src/preview_kernel.h) reads the shared AP1 buffer. The CPU reference remains available for comparison, automatic level analysis and exports. See [phase two results](research/preview/camera.md) and [phase one results](research/preview/metal.md).

**Metal migration in 0.8.0.** Stages 3–5 are in the [preview renderer](research/preview/pipeline.md). Stage 3 accelerates Guarded Guided and the six frequency bands. Stage 4 shares the overview buffer across scopes and ranks the Auto Curves grid on Metal. The CPU checks endpoint colors and prepares the analysis grid when spatial edits are active. Stage 5 reconstructs Bayer and Linear DNG previews, including both recovery modes and area resampling, directly into the camera pass. The Info panel identifies the active paths.

**Output in 0.9.1.** The toolbar and export dialog share a persistent RGB target. Tag the macOS window as Display P3 and convert only the presentation copy to this surface. Keep scope, clipping and export values in the selected space. Store the successful export folder, format, renderer and each format's compression settings. Leave Export available during preview work and snapshot the latest settings when the user saves.

**Publish in 0.20.0.** Preview the full fitted output at one output pixel per physical display pixel. Share the native strip renderer and Bicubic Smoother with export. Cache the floating-point resize for slider changes. Use [the shared CPU and Metal filters](src/publish_kernel.h) after the display grade and resize, before integer packing. Preserve per-photo High Pass, Lighten, Darken, Texture, Global and bypass. Keep original-size, scene and conversion exports free of sharpening. Compare against the clean resize. The [reference notes](research/publish/README.md) document differences from Photoshop.

**Folder switching and export size in 0.19.0.** Keep one Open picker active through the handoff to import. Dismiss the native sheet before progress appears and check the worker directly if the Qt completion signal is delayed. [Fit image](MANUAL.md#export) caps each oriented crop at 1920, 2560 or 3840 px on the long edge. Original size remains the default. CPU and Metal develop at native resolution and share the same bicubic weights in linear light before encoding.

**HDR in 0.18.0** — [Rec.2100 PQ](MANUAL.md#hdr-photographs) renders from AP1 through OpenDRT Standard on CPU and Metal. Manual Display curves and Auto Curves share the 1,000-nit endpoint. The result feeds export and both waveform windows before Mac EDR headroom adaptation. Check physical patch luminance on a reference display and verify third-party playback, including large AVIF grids. The [original study](research/hdr/README.md) covers the preset and white guide.

**Batch export in 0.17.3.** Reserve output names in filmstrip order and snapshot each selected photo’s settings and crop. Run independent full-resolution jobs in a bounded pool with up to four Metal jobs or two JPEG XL or CPU jobs at a time. Track completed jobs in one progress dialog. Report errors in source order after all jobs finish.

**Metal export in 0.9.0.** Use the same reconstruction and floating-point profile as the viewer. Keep export strips independent from the preview and preserve full filter support. Use the [native output branch](research/preview/export.md) for quantization and encoding. Retain CPU reference export and fallback.

**Preview in 0.5.0.** Keep the whole-photo Fit buffer for fallback and scopes, then develop the visible region on the selected zoom raster. Pan by copying the intersection and rendering exposed strips with a border for each local filter. Align the equalizer to global image coordinates. Keep CPU development as the reference. The [M3 Max study](research/preview/README.md) favors Guarded Guided as the first production Metal local-tone pass.

**Local shadows and highlights in 0.9.0.** Use Guarded Guided at 0.55 EV. Reuse all six local settings from earlier A/B edits and preserve fixed zones for legacy files.

### O4a · Live scopes and curves

Use a panel with a height of 85% of its width at the top of the right sidebar with **Histogram / Waveform / Vectorscope**. Display one live trace at a time. Histogram and waveform expand to the available width. Center the circular vectorscope. Default to Histogram, RGB, Display. A dedicated **Scene / Display** switch selects the scope signal independently of the curve editor.

| View | Interaction and signal |
|---|---|
| Histogram | RGB overlay, Luma, Red, Green or Blue. Use the full width for the plot. Mark scene stops relative to 18% and target code values for display. |
| Waveform | Plot interpolated scanlines against level on black. Use the fixed Coral & blue + palette for RGB and Parade. Keep Luma and equal-density overlaps neutral. Default Low pass on, applied only to scope samples. Use the two-arrow expand button or double-click for one resizable live waveform window. Open centered at up to 70% of the available screen, capped at 1040 × 680. Escape closes it. Metal and CPU share the kernel. Offer RGB overlay, Luma and Parade. Use −8 to +4 stops in Scene and 0–100% in Display. Track negative, zero and off-scale sample counts separately. |
| Vectorscope | Density, graticule, labeled color targets, 1×/2×/4× gain and a toggleable skin-tone guide, initially on. Give the vectorscope an independent Low pass switch, initially on, using the waveform filter before chroma projection. Validate primaries, axes and the guide with known vectors for each declared signal. |
| Curves below Frequency equalizer | Keep two independent sets of RGB master, Red, Green and Blue curves. Default to Scene and RGB. Draw the matching histogram and neutral diagonal. Slide endpoints along the bottom and top edges for input levels or vertically for output levels. Click to add, drag to move and delete interior points. Reset only the selected channel and domain. Use a smooth shape-preserving spline. Map scene values to stops around midgray with a defined signed toe. Display uses normalized target codes. |

**Skin monitor in 0.9.5.** Keep **Skin** separate from the vectorscope guide and off initially. Color hues near the guide from red through yellow to green in the viewer and at their original vectorscope coordinates. Use the selected Scene or Display signal. Keep the rest of the image gray and omit those samples from the scope. The overlay follows Compare, zoom and pan. Keep it independent of edits, thumbnails and exports. Exit with Skin, Escape, clipping or a different scope.

**Grading switches in 0.9.4.** Retain the stored edit, including the seven switches, through history, copy and paste, sidecars and export recipes. Resolve an effective grade before analysis, preview, zoom, filmstrip rendering or export. Bypass both local zones together and all manual Scene and Display curves together. Bypassing Auto Curves skips endpoint analysis while retaining the selected mode. Preserve the original CAT state in older edits and enable the six new sections.

**Auto Curves.** Offer Per Channel Contrast and Find Dark/Light Colors in a separate section below the manual curve controls. Each button toggles and only one may be active. [Analyze](src/autocurve.cpp) a fixed proxy of the entire framed image after OpenDRT and the manual Display master and channel curves in the encoded target. Use independent 0.1% tail trims or averaged dark and light RGB colors. Recalculate the automatic endpoints when manual curves change or are bypassed. Keep them fixed across pan and zoom. Save the mode per photo. Keep measured levels in the command-line report and omit the numeric row below the buttons. Treat absent settings as off. Never transfer measured levels through batch paste.

**Signal order.** Tap scene scopes from linear AP1 after scene edits and scene curves, before OpenDRT. Tap display scopes after OpenDRT, the target transfer, manual Display curves and Auto Curves, before monitor ICC conversion or file quantization. Apply an enabled display curve identically to preview and rendered exports. Exclude it from scene masters and linear DNG. Scene curves follow the existing clean versus edited AP1 export choice. Save curve points and active states in the edit sidecar, and panel preferences separately.

**Live updates.** Reuse the current preview buffers and update scopes during RAW WB, light, recovery, post-conversion CAT, EV, tone and curve changes. Coalesce slider events, cancel stale work, and present traces and pixels from the same render revision. Use a sampled full-frame view during dragging, refine when idle and label any viewport-only mode. Update the trace when Compare is pressed and released. Moving the window to another monitor must leave the analysis unchanged.

**Acceptance checks** — use neutral ramps including negative and above-white values, primary and secondary bars, and skin patches. Check horizontal alignment, center neutrality, chroma axes, the skin guide and sRGB/P3 switching. Compare CPU and GPU bins. Measure latency for each view with Curves open, verify identity curves leave exports unchanged and test that an active display curve never reaches AP1 or DNG output.

## O5 · Deliverables and validation

Version 0.25.0 offers clean and corrected AP1 masters on CPU, Metal and Direct3D. Choose 16-bit ACEScct TIFF or 32-bit float linear Open EXR. Both bypass display processing and leave the preview target unchanged. The [camera and Trichromate libraries](MANUAL.md#updating-cameras-and-film-simulations) are separate folders with independent update paths and bundled defaults.

**Exposure and white balance in exports.** Clean AP1 and ACEScct masters include Profile EV. Edited masters and rendered RGB outputs retain it and add scene exposure. Linear DNG delivers one standalone file after camera conversion through XYZ D50. Verify identical samples across different creative grades.

| Output | Branch and checks |
|---|---|
| Linear AP1 | Recovered, white-balanced, characterized ACEScg Open EXR with 32-bit float channels, ZIP and chromaticities. Offer a clean master and an option to bake scene edits. Retain signed values and highlights. Bypass OpenDRT. |
| AP1 / ACEScct | Apply the [ACEScct encoding](https://docs.acescentral.com/encodings/acescct/) to the same AP1 branch. Provide the existing 16-bit TIFF workflow with explicit metadata and out-of-range count, plus float where needed. Verify black ≈ 0.072906, 18% ≈ 0.413588 and unity ≈ 0.554795. No Rec.709 tag or display rendering. |
| Linear DNG | Reconstruct, recover, apply camera WB, Profile EV, tint and the full matrix or SSF transform. Store XYZ D50 as LinearRaw with recoverable headroom. |
| sRGB and Display P3 | Bake the grade and OpenDRT once at the selected crop’s native dimensions. Embed ICC in TIFF (8/16, ZIP or none), JPEG, JPEG XL and PNG. Use color tags in 10-bit AVIF. |
| Rec.2100 PQ (macOS only) | Limit the BT.2020 image to P3-D65 with a 1,000-nit peak, show a 203-nit guide and export absolute ST 2084 as 10/12/16-bit JPEG XL or 10-bit AVIF. |

**DNG interoperability.** The native 16-bit layout uses a D50 neutral and identity ColorMatrix. Check orientation, headroom, profile gains and the absence of double WB. Origin and rawpy round trips and ExifTool validation are covered. Additional developer checks and the [Adobe SDK validator](https://helpx.adobe.com/camera-raw/digital-negative.html) remain useful.

## O6 · Release checks

Run the same fixture suite on CPU, Metal and a real D3D12 device. Report float deviations, preview latency, full-resolution memory, cancellation and export times. Test missing GPUs and safe CPU fallback, truncated inputs, absent profiles, interrupted exports and non-destructive sidecar reopen. Record source versions and third-party notices. Keep custom ODT development, neural synthesis, local mixed-light edits and additional camera layouts outside the first delivery.
