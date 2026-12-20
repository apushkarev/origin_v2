# Origin 2

Origin is a native Qt 6 Widgets RAW developer. It develops **Nikon D3500 Bayer NEF and DNG** and **three-channel integer Linear DNG** files. See the [implementation plan](PLAN.md) and [interface reference](mockup.html).

## Open photographs

Launch `build/Origin 2.app`. When the DSC_9435 DNG is present in the local `2026.12.17 ND3500 REV 1/src/dng` session, Origin opens it automatically. Set `ORIGIN_REFERENCE_RAW` to choose another startup file, or use `--gallery` for the 13 rendered examples. Use **Open** or drop files to add photographs. **Open Folder**, dropping one folder or passing its path at launch replaces the visible filmstrip with supported files directly inside that folder. Subfolders and sidecars are skipped. There is one progress dialog for the batch. Embedded previews keep the filmstrip light. Origin unpacks the selected RAW before processing or exporting it. The app reads the originals without changing them.

1. **Conversion Settings** starts on **Measured daylight → Sun** with **Follow source** for the D3500 profile. Select **Honeycomb 4690 K** to reproduce the DSC_9435 chart experiment. Planckian CCT snaps to 14 anchors. Click the Kelvin readout for the spectrum. **As shot** uses the camera’s green-normalized gains.
2. **Profile EV** scales balanced input before the camera profile. Its effect stays visible. **Scene tone → Exposure** changes brightness independently after the optional post-conversion CAT. For a capture one stop low, try Profile EV +1 with Exposure at 0. Click a setting name for help, drag it to adjust, type values or double-click a slider to reset.
3. **Fit** averages 4 × 4 blocks in linear light. Zoom above 25% for full-resolution camera RGB. Only Bayer inputs need bilinear demosaicing. **100%** maps one image pixel to one Qt logical pixel. Open **Info** and move over the image to inspect camera RGB, calibration, profile revision and clipping. The Scene and Display scope switches are independent of the curve editor.
4. **Export** offers a full-resolution 16-bit RGB TIFF with an embedded sRGB or Display P3 profile, an 8-bit PNG of the current render, or a JSON recipe with the RAW fingerprint, gains, profile revisions and adjustments. Display overlays are excluded. TIFF uses the selected framing at full resolution. The two example renders in `build/examples` include JSON diagnostics.
5. Right-click a thumbnail and choose **Copy Edits**. Select the first destination, then Command-click additional photos or Shift-click a range. Right-click a selected thumbnail and choose **Paste Edits**. Each destination keeps its camera, calibration, framing and independent undo history. Edits and undo history are kept in memory per photo. Save a recipe before quitting if you need a record. Recipe import and automatic session saving are pending.

| Shortcut | Action |
|---|---|
| Hold Y or Compare | Original development and its scopes, release to return |
| F, ←, → | Toggle filmstrip, previous and next photo |
| W, H, Escape | Sample a neutral for post-conversion CAT, pan, cancel |
| Command+0, Command+1, Command+2 | Fit, 100%, 50% |
| Command+Shift+O | Open Folder |
| Command+C, Command+V, Command+A | Copy active edits, paste to selection, select all thumbnails |
| J, Shift+J | Sensor or Linear DNG file saturation, display clipping |
| G, 0, −, + | Toggle grid, fit, zoom out and in |
| ? | Shortcut help |

Use Ctrl in place of Command on Windows. Right-click an interior curve point to remove it. Positive **Blacks** deepens the darkest tones. Negative values lift them.

## Linear DNG and framing

The Linear DNG reader takes unpacked RGB directly, respects the row pitch, subtracts channel black and divides by each usable range. The camera profile supplies the chosen WB on D3500 camera RGB. For other models or a unit neutral, Origin uses the embedded DNG ColorMatrix, any associated calibration and analog balance, and the recorded neutral. This is a single-matrix approximation. It cannot reproduce another converter’s proprietary rendering. Missing metadata, unsupported opcodes and unsupported layouts produce an error. A DNG may have lost the original sensor saturation flags. **J** marks clipping in the recorded file.

Use the framing menu above the image. **Camera crop** prefers a valid original size in the DNG. When the original size fields are blank, Origin checks for a same-stem camera RAW in the same or parent directory, matching camera and timestamp where available. Verified fallback sizes are D3500 6000 × 4000, Z f 6048 × 4032 and Dynax 5D 3008 × 2000. Unknown or too-small inputs retain their DNG default. **Full DNG** preserves the entire visible RGB area. **3∶2** and **4∶3** fit the largest centered rectangle of that ratio. These options crop without stretching or upscaling and apply before orientation.

DxO PhotoLab 9.2 exported DSC_5630 as 6143 × 4000 with zero original-size tags. Its matching NEF specifies 6000 × 4000. Origin trims 71 columns on the left and 72 on the right for Camera crop. Prior lens correction can still change the field of view. The recipe records the crop source and rectangle. All nine test exports yielded 6000 × 4000 by default. The unpacked RGB triples matched rawpy byte for byte.

## White balance, highlights and scopes

- The **Post-conversion CAT** pipette samples a 5 × 5 patch after camera conversion and before CAT, scene tone or OpenDRT. Choose an unclipped midtone. Origin enables CAT and fits the closest available CCT and tint, keeping scene light, profile and RAW gains fixed. Repeat sampling uses the same pre-CAT data.
- **Recovery** defaults to Off. Conservative estimates clipped channels from a surviving channel and the conversion white balance. Guided uses ratios from intact nearby pixels out to 32 pixels, falling back to the conservative estimate. Both preserve unmasked observations and the original clip mask. Entirely saturated pixels retain their recorded values. These are estimates and can introduce color errors near edges. Use Compare and inspect at 100%. Rendered examples only simulate a highlight shoulder.
- **Waveform** offers RGB, Luma and Parade in Scene or Display. Double-click the plot for a larger live view. **Low pass** starts enabled and filters the sampled image before interpolating scanlines and accumulating density. Switch it off to inspect fine extremes. The scope uses a shared Metal and CPU implementation. Set `ORIGIN_WAVEFORM_CPU=1` to force the CPU path. Scope processing never affects exports. Compare waveform levels only with matching input, grade and output transform.

## D3500 processing and calibration

[LibRaw](cmake/LibRaw.cmake) unpacks and linearizes the mosaic. [raw.cpp](src/raw.cpp) retains the unpacked samples and a mask computed before exposure, WB or demosaicing. The denominator is the common white level minus mean CFA black. Negative samples survive. The capture scale `k` comes from `1 / mean(M13 × capture WB)`. Both session files use a measured 398-cell chart interior. No flat correction is baked into developed photographs.

| DSC_9435 | Black | White | Saturation limit | M13 scale | Clipped photosites |
|---|---:|---:|---:|---:|---:|
| DNG | 150 | 3972 | 3972 | 2.04500709 | 0 |
| NEF | 150 | 4095 | 3827 | 2.08764313 | 0 |

[Calibration records](config/data/d3500-reference.json) are keyed by file SHA-256. The sensor digest and levels must also match. Other D3500 shots start with a provisional scale of 2, Sun and Follow source. Adjust the source and Profile EV manually. A renamed file with the same bytes keeps its original calibration.

The [camera library](config/data/cameras/index.json) contains the supplied 56-light `Nikon D3500.ssf-profile` unchanged. It excludes the chart lamp. The separate [capture package](config/data/capture/index.json) adds Honeycomb-4690. It was generated by SSF Works from `sessions/D3500.ssf-session.json` using Adaptive PCA 4/5/4, the same 100 skin samples, held-out rows and hierarchical RBF settings. The normalized sensitivities match the supplied hash. A repeated D50 fit matched every matrix, bound and cube value. Only the supplemental lamp is added to the active library. Honeycomb is the assumed session light.

[profile.cpp](src/profile.cpp) verifies the package and cube hashes, transform schema and embedded reference values. It applies NN-B, the normalized 33³ JzAzBz cube with replicated-edge Catmull–Rom interpolation, the signed range extension and D50 XYZ to AP1 transform. [develop.cpp](src/develop.cpp) caches clean float AP1 and applies post-CAT, Exposure, monotonic scene tone, scene curves, [OpenDRT 1.1.0 Standard](src/display.cpp), the target transfer and display curves. A preview change after conversion reuses the clean AP1 buffer. The viewer uses an sRGB presentation copy. A tagged P3 export retains the selected P3 output. The display transform follows the local Trichromate port of Jed Smith's OpenDRT. See [third-party notices](licenses/).

The app prefers the adjacent `config/data` library, then its embedded copy. `ORIGIN_DATA` can point to a complete alternate data directory. Camera packages are pinned while photos are open. Relaunch after installing a new revision.

## Command line and verification

```sh
app="build/Origin 2.app/Contents/MacOS/Origin 2"
src="$HOME/Documents/_profile_works/2026.12.17 ND3500 REV 1/src"
"$app" --lamp Honeycomb-4690 --tiff /tmp/chart.tif "$src/dng/DSC_9435.dng" > /tmp/chart.json
"$app" --lamp Honeycomb-4690 --p3 --tiff /tmp/chart-p3.tif "$src/dng/DSC_9435.dng" > /tmp/chart-p3.json
"$app" --lamp D50 --profile-ev 0 --exposure 0 --tiff /tmp/chart-nef.tif "$src/nef/DSC_9435.NEF"
"$app" --crop camera --recovery Guided --tiff /tmp/5630.tif "$HOME/Documents/_buffer/D3500_test/sel/_ldng/DSC_5630.dng"
"$app" --snapshot /tmp/origin-window.png
```

CLI TIFF export requires a new output path. Use `--crop camera|full|3:2|4:3` and `--recovery Off|Conservative|Guided`. The optional [Python verification](tests/verify_tiff.py) runs with the existing SSF Works environment. Neither Python nor the profile solver is needed at runtime.

```sh
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart.tif
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart-p3.tif --p3
```

Both outputs matched the independent decoder, SSF Works and Trichromate reference calculations within one 16-bit code at the 864 sampled sites per image. [reference.py](tests/reference.py) regenerates the committed CSV fixtures and calibration record from the adjacent projects and the original captures. It first checks that the supplemental D50 matches the installed package. These checks establish numerical parity. Physical color accuracy depends on the capture light, chart and calibration.

## Build on macOS

Use CMake 3.22+, a C++20 compiler, Qt 6.6+ Widgets, Concurrent and Test, and LibRaw 0.22. This build used Qt 6.11.1 and the adjacent LibRaw source at revision `a4a4a0a2fa29b5f5fd19c9fbb0e198b8e77b0d5a`. CMake reads its source list without changing that checkout. Set `LIBRAW_SOURCE_DIR` if needed. The optional `ORIGIN_D3500_DIR` enables the integration tests with both original files. Add `-DORIGIN_TEST_FOLDER="$HOME/Documents/_buffer/D3500_test/sel"` for the DSC_5630 folder and its `_ldng` files.

```sh
cmake -S . -B build/dev -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PWD/../trichromate_dev_v2/build/qt-sdk/6.11.1/macos" \
  -DORIGIN_D3500_DIR="$HOME/Documents/_profile_works/2026.12.17 ND3500 REV 1/src"
cmake --build build/dev --parallel 6
ctest --test-dir build/dev --output-on-failure
open "build/dev/Origin 2.app"
```

## Scope of this build

Bilinear demosaicing is the CPU baseline. Floating-point Linear DNG, arbitrary DNG opcodes, additional camera-specific profiles, calibrated exposure for other files, continuous profile interpolation, GPU development, linear DNG and AP1/ACEScct master exports remain planned. The rendered JPEG/PNG and example gallery path keeps the original interaction demo, capped at 1440 pixels and separate from camera development. AP1/ACEScct TIFFs from Trichromate require a future scene input path.
