# Origin 2

Origin is a native Qt 6 Widgets RAW developer. It develops **Canon EOS R5 Mark II and R6 Mark II CR3 and DNG**, **Nikon D3500 NEF and DNG**, **Nikon Z f NEF**, **Leica M9 DNG**, **Olympus Stylus 1 and XZ-2 ORF and DNG**, and **three-channel integer Linear DNG** files. See the [implementation plan](PLAN.md) and [interface reference](mockup.html). See the [task log and glossary](agent_tasks.md) for earlier decisions and code locations.

## Open photographs

Launch `build/Origin 2.app`. Press **?** to check the version (0.23.2) or use `--version`. **Open**, drag and drop, Finder’s **Open With** and the command line accept CR3, ORF, NEF and DNG, including Linear DNG. JPEG, TIFF, PNG, HEIC and other rendered images are skipped.

Origin reopens the last folder opened successfully. On first launch or if the folder is empty or unavailable, drop photos or click **Open**. The macOS dialog accepts one RAW, multiple RAWs or a folder. Passing files at launch takes priority. A valid `ORIGIN_REFERENCE_RAW` overrides normal startup. Use `--gallery` to explore the 13 rendered examples. Use **Open** or drop files to add photographs. Choosing a folder, dropping one or passing its path at launch replaces the visible filmstrip with supported files directly inside that folder. Origin skips subfolders and loads matching edit sidecars. One progress dialog covers the batch. The first readable photo opens in the viewer. Origin loads the other previews in parallel and preserves file order. Embedded JPEG and RGB previews, including Leica M9 thumbnails, appear while Origin develops the visible edits. Processing and export always use the original RAW.

If some RAWs are unsupported or unreadable, hover over the **Skipped** count in the top bar for filenames and reasons. If none can open, the current filmstrip and last folder stay unchanged. Origin matches camera measurements automatically. The camera model appears beside the filename. Click the filename to check the measurement revision in **Photo info**.

1. **Conversion Settings** starts with **As shot** white balance and **Measured daylight → Sun** for cameras with the supplied SSFs. Changing Scene light selects the color transform. As shot keeps the camera’s green-normalized gains. **Follow source** explicitly links the gains to the chosen illuminant. To reproduce DSC_9435, choose **Honeycomb 4690 K** with **Follow source**. Planckian CCT fits the selected temperature from 2200 to 10000 K in 10 K steps. Click the Kelvin readout for the spectrum.
2. **Profile EV** scales balanced input before the camera profile. Its effect stays visible. **Scene tone → Exposure** changes brightness independently after conversion, before film and both creative CAT stages. For a capture one stop low, try Profile EV +1 with Exposure at 0. Click a setting name for help, drag it to adjust, type values or double-click a slider to reset.
3. **Fit** renders in linear light at the physical size of the photo in the viewer, including Retina scaling, up to the camera resolution. Zooming develops the visible region with a small margin. **100%** maps one source pixel to one physical display pixel. **50%** maps two source pixels across each display pixel. Pan to reuse the overlap. Click the filename in the second toolbar to open **Photo info**. Move over the image to inspect camera RGB before white balance and exposure. The Scene and Display scope switches are independent of the curve editor.
4. **[Publish](#publish)** previews sharpening on a resized image. Choose the long edge and inspect texture at 100%. Hold **Compare** to check the unsharpened resize.
5. **[Export](#export)** defaults to the entire crop at its original size. **Fit image** can limit its long edge to 1920, 2560 or 3840 px. Select several photos in the filmstrip to export them to a folder in one pass.
6. Right-click a thumbnail and choose **Copy Edits**. Select the first destination, then Command-click additional photos or Shift-click a range. Right-click a selected thumbnail and choose **Paste Edits**. The grade includes the output color space. Each destination keeps its camera, calibration, framing, rotation and independent undo history. The current edit and framing persist across launches. Undo and redo history live only in the current session.

The image toolbar shows the camera model, shutter speed, aperture and ISO when recorded. At narrow widths they move under the filename within the same bar. The **Photo info** window follows the current photo and edits. It stays open while you use the viewer, including in Publish. Press Esc in that window to close it.

The sidebar has **Adjust**, **Film** and **Publish** tabs. Find [Crop, Perspective and Rotate](#crop-and-perspective) at the right end of the zoom bar. The scope panel uses 85% of the sidebar width as its height. Histogram and waveform keep their full width.

The active thumbnail follows the edited whole image even while zoomed or holding Compare. Up to four background workers refresh the filmstrip. After a paste, each selected photo is developed from its own source. Visible photos get priority as you scroll, and the rest of the selection finishes in the background. Hiding the filmstrip pauses new work until you show it again.

| Shortcut | Action |
|---|---|
| Hold Y or Compare | Show the original development. In Publish, show the graded resize with sharpening off. Release to return. |
| F, ←, → | Toggle filmstrip, previous and next photo |
| W, H, Escape | Sample camera white balance, pan, cancel |
| Command+0, Command+1, Command+2 | Fit, 100%, 50% |
| Command+O or Command+Shift+O | Open RAW photos or a folder |
| Command+C, Command+V, Command+A | Copy active edits, paste to selection, select all thumbnails |
| J, Shift+J | Sensor or Linear DNG file saturation, display clipping |
| G, 0, −, + | Toggle grid, fit, zoom out and in |
| ? | Shortcut help |

Use Ctrl in place of Command on Windows. Drag the black point right on the bottom edge and the white point left on the top edge to increase contrast. Drag either endpoint vertically along its side to set the output level. Right-click an interior curve point to remove it. Positive **Blacks** deepens the darkest tones. Negative values lift them.

## Canon Mark II measurements

The EOS R5 Mark II and EOS R6 Mark II use separate SSF Works measurements. Open the original **CR3** or a matching DxO **Linear DNG** and check **Photo info** for the camera and revision. Origin only selects these sensors for the Mark II models.

Each camera uses the RAW-to-ACES sensitivities from wetadigital, sampled at 5 nm from 380 to 695 nm. The measurement records the SSF filename and checksums. See the [data notice](licenses/RAW-to-ACES-data.txt).

There is no Canon M13 exposure measurement in these files. Origin uses the usual provisional scale of 2. Adjust **Profile EV** to change placement before conversion. A DxO file may already include lens corrections, noise reduction and different signal scaling, so the two renderings can differ even with the same profile and white balance.

## Olympus profiles

The supplied Stylus 1 profile covers the camera’s `STYLUS1,1s` identifier in ORF, Adobe DNG and camera RGB DxO Linear DNG files. Check **Photo info** for the active profile. The XZ-2 has its own measured SSF. Its December 17 studio ORF and Adobe Bayer DNG both open at 3968 × 2976 with a crop origin of (8, 10). Origin retains the sensor geometry and flags the optional post-demosaic lens warp as pending. The two formats carry different white levels, so exposure can differ by about 0.07 EV.

Other three-channel Olympus Bayer ORFs with usable LibRaw color data can open with **LibRaw matrix** when there is no installed SSF. Matrix conversion supports As shot and Sampled WB and creative CAT. The spectral Scene light choices require a matching SSF.

## Crop and perspective

Click **Rotate 90° clockwise** at the right end of the zoom bar to turn the current photo. The crop, aspect ratio and guides turn with it. Each click adds one undo step. Four clicks return to the starting orientation. Rotation is saved with the photo and applied to exports. The original RAW stays untouched.

For **Crop** and **Perspective correction**, click the active icon again, choose **Done** or press Enter to return to the finished image. Each mouse release saves one edit for the current photo. Undo and redo work one drag at a time. Escape cancels a drag or leaves the tool if idle. Use the wheel to zoom and the middle mouse button to pan. Opening a tool from Publish returns to the last Adjust or Film tab.

**Crop** shows the whole perspective-corrected image. Drag a corner or edge, or draw inside the initial full frame. Drag inside a smaller frame to move it. Shift-drag to replace it. Choose **free**, **1:1**, **3:2**, **4:3**, **8:5**, **16:9**, **64:25**, **2:3**, **3:4**, **5:8**, **9:16** or **25:64**. Locked ratios use whole pixel multiples where possible. The readout gives the dimensions before any export resize. **Reset crop** restores the starting frame and free aspect without removing guides.

**Perspective correction** keeps the photo still as you draw a guide, move an endpoint or drag a whole line. The guide and magnifier follow your pointer. Release the mouse to apply the correction automatically. You can immediately place the next guide on the corrected photo. Press Escape during a drag to cancel it.

**Clean preview** hides the guides and shows your final crop using the full rendering pipeline. Click it again to resume editing on the uncropped image. Right-click a guide and choose **Horizontal**, **Vertical** or **Delete**. There can be two guides of each orientation. **Reset guides** clears the correction and retains your crop.

| Guides | Result |
|---|---|
| One horizontal (gold) | Level the horizon |
| Two vertical (blue) | Correct vertical perspective |
| Two horizontal | Correct horizontal perspective |
| Two vertical and one horizontal | Correct vertical perspective and level the horizon |
| Two vertical and two horizontal | Correct both perspective axes |

A single vertical guide waits for its partner. Horizontal corrections still apply while it waits. If two guides of the same orientation coincide or converge inside the photograph, move them apart. Origin holds the previous correction during an invalid drag and shows the source if you release with invalid guides. It scales the rectified view to fill the frame without blank corners, then applies the crop.

Preview, Compare, Publish and exported pixels share the selected framing. The overlay editing surface uses an SDR proof for HDR photos. Preview or finish the edit to see the HDR result. Copying a grade leaves each destination’s rotation, crop and guides intact.

## Linear DNG and framing

The Linear DNG reader takes unpacked RGB directly, respects the row pitch, subtracts channel black and divides by each usable range. Origin uses the matching installed profile for supported camera RGB. For an unprofiled camera or a unit neutral it uses the embedded DNG ColorMatrix, any associated calibration and analog balance, and the recorded or sampled neutral. This is a single-matrix approximation. It cannot reproduce another converter’s proprietary rendering. Missing metadata, unsupported opcodes and unsupported layouts produce an error. A DNG may have lost the original sensor saturation flags. **J** marks clipping in the recorded file.

New edits start with **Camera crop**. Origin honors the framing saved with older edits. Camera crop prefers a valid original size in the DNG. When the original size fields are blank, Origin checks for a same-stem camera RAW in the same or parent directory, matching camera and timestamp where available. Verified fallback sizes are R5 Mark II 8192 × 5464, R6 Mark II 6000 × 4000, D3500 6000 × 4000, Stylus 1 and XZ-2 3968 × 2976, Z f 6048 × 4032 and Dynax 5D 3008 × 2000. Unknown or too-small inputs retain their DNG default. For older sidecars and the command line, **Full DNG** preserves the entire visible RGB area. **3∶2** and **4∶3** fit the largest centered rectangle of that ratio. These options crop without stretching or upscaling and apply before orientation.

An earlier DxO PhotoLab 9.2 export of DSC_5630 had a 6143 × 4000 canvas and zero original-size tags. Its matching NEF specifies 6000 × 4000. For that export, Camera crop trims 71 columns on the left and 72 on the right. A 6000 × 4000 export already matches the camera. Prior lens correction can still change the field of view. The recipe records the crop source and rectangle. All nine test exports yielded 6000 × 4000 by default. The unpacked RGB triples matched rawpy byte for byte.

Some DxO Stylus 1 exports lose 16 columns if LibRaw’s mosaic trim is also applied to decoded RGB. Origin recognizes this specific trim and validates the decoded row pitch when recovering those columns. In a check of 77 ORF and Linear DNG pairs, Camera crop matched at 3968 × 2976 or 2976 × 3968 after rotation.

## Saved edits

Editing a source creates a neighboring file such as `DSC_5630.dng.origin.json`. The suffix includes the original extension to keep NEFs and DNGs separate. Origin saves changes after a short pause, before switching folders and when closing. Reopening the source restores the camera, light, exposure, recovery, CAT, scene controls, both sets of curves, output color space, Linear DNG framing, rotation, crop rectangle, aspect ratio and perspective guides. It checks the source filename, file size and modification time. Opening a photo leaves existing files untouched. If Origin cannot apply an older edit, the first new adjustment preserves that file as `.origin.json.bak` and saves the current edit at the usual path. Existing backups keep their names. Origin stops and warns if a file changes externally or a save fails.

When a matching SSF becomes available, Origin restores a validated matrix-based edit using the new profile’s default light. WB, EV, CAT, framing and other adjustments carry over. Color can change with the new transform. The status bar reports this change. Import leaves the old sidecar intact until you edit the photo again.

Existing **Follow source** edits retain that choice. Select **As shot** to change just WB. **Reset Conversion Settings** also restores the default lamp, recovery and Profile EV, and clears the stored sample. Older sidecars retain their Y contrast and other edits. The new RGB contrast and all six EQ bands start at zero when opening a grade from before 0.3.0.

A rendered RGB export also writes a record such as `DSC_5630-origin.tif.edits.json`. This describes the baked adjustments and display target. Manual Recipe JSON and export records are for reference. Direct import of these standalone records is still pending. Command-line exports use their explicit options independently of source edits.

## Publish

Open **Publish** to inspect web sharpening. **Long edge** offers **1920**, **2560** and **3840 px**. The first visit uses the last fitted export size if available, otherwise **2560 px**. The dimensions below the menu show the actual crop after rotation and resizing. Smaller images keep their size.

The viewer opens at **100%**, with one output pixel per physical screen pixel. Pan to an area with both fine detail and a clear edge. Hold **Y** or **Compare** to see the same crop and grade with sharpening off. You can zoom or use **Fit** at any time. Leaving Publish restores the editing zoom.

| Control | Default | Effect |
| --- | ---: | --- |
| High Pass | 100% | Adds a 1 px high-pass layer with 50% Overlay opacity at full strength. |
| Lighten | 100% | Brightens fine detail with a 0.3 px filter and fades toward white. |
| Darken | 100% | Deepens fine detail with a 0.4 px filter and fades toward black. |
| Texture | 100% | Extracts detail with a 1 px Surface Blur approximation and an asymmetric curve. |
| Global | 50% | Blends the sharpened result with the clean resize. Set to zero for a clean resize. |

The **Web sharpening** switch preserves all five values when off. The switch and sliders follow each photo through undo, sidecars and Copy/Paste Edits. The long edge is a shared export setting. Export opens with the size selected in Publish. A successful image export remembers the chosen size.

**Fit image** applies sharpening to display exports, including batches and HDR. **Original size**, **Linear DNG** and **AP1 / ACEScct TIFF** skip sharpening. The preview precedes file quantization and compression. Codec artifacts can change the saved result.

See [the Photoshop action inventory and Origin approximations](research/publish/README.md) for the filter details.

## Export

Click **Export** for one photo. The button stays available during slider changes. Each export captures the current edit values even if a preview is still rendering. Command-click individual thumbnails or Shift-click a range to export a selection. Choose a folder for a batch. When photos have different output spaces, **Use each photo’s saved color space** is checked by default for compatible formats. Uncheck it to choose one space for the batch. A batch override leaves the individual edits intact. For mixed SDR and HDR output, choose JPEG XL or AVIF.

Origin captures each photo’s edits and crop and assigns filenames in filmstrip order. It adds `-origin` to each name and appends `-2`, `-3` and so on to avoid collisions.

**Fit image** defaults to **Original size**. Choose **1920**, **2560** or **3840 px** to cap the long edge. Origin uses each photo’s crop and orientation, rounds the short edge to the nearest pixel and leaves smaller photos alone. For example, 6000 × 4000 becomes 2560 × 1707 and a portrait crop of 3000 × 4000 becomes 1920 × 2560. The setting applies to all image formats and is remembered after a successful export. Recipe JSON has no size option.

Origin exports up to four photos at a time on Metal. JPEG XL, AVIF and CPU exports use up to two workers because they also process each image on multiple threads. Files can finish in any order. The progress dialog counts completed jobs. If a photo fails, the rest continue and Origin lists the failures together at the end.

After a successful save, the top bar shows **Exported** for about 3.6 seconds. The viewer stays in place. A zoomed view, clipping overlay, grid or held Compare button never changes the exported extent or settings.

| Format | Choices |
| --- | --- |
| TIFF | sRGB and Display P3 support 8 or 16 bits. AP1 / ACEScct uses 16 bits. All three support ZIP or uncompressed output. Defaults to 16-bit with ZIP. |
| JPEG | Quality 1–100, 4:4:4, 4:2:2 or 4:2:0 subsampling and a Progressive checkbox. Defaults to quality 95, 4:4:4 and baseline encoding. |
| JPEG XL | 10, 12 or 16 bits. HDR defaults to 12 bits and SDR to 16 bits. Lossless by default at effort 7. Lossy distance ranges from 0.1 to 10. Smaller distances favor fidelity. Higher effort (1–9) spends more time encoding. |
| AVIF | 10 bits. Quality 1–100, speed 0–10 and 4:4:4 or 4:2:0. Defaults to quality 92, speed 7 and 4:4:4. |
| Linear DNG | 16-bit XYZ D50, upright with the selected crop, a LinearRaw subimage at the chosen size and a separate thumbnail. |
| PNG | 8 bits per channel. |
| Recipe JSON | Source identity, settings, framing and profile details. |

Origin remembers the last successful export folder and format, renderer, TIFF scene export choice, display depth and compression, JPEG quality, subsampling and progressive flag, JPEG XL mode, distance, effort and separate SDR and HDR bit depths, and AVIF quality, speed and sampling across launches. If the folder is unavailable, the source folder is used. Canceling an export keeps the previous file settings.

**AP1 / ACEScct** is available under **Export → TIFF → Color space**. It saves the scene in a full-range 16-bit RGB TIFF for Trichromate or a grading application. Choose ACEScct as the input encoding in the receiving application. The toolbar and preview retain their display setting.

The exported scene includes camera white balance, recovery, Profile EV, the camera transform and all enabled scene edits, including post-conversion CAT, film and scene curves. It stops before OpenDRT, manual Display curves and Auto Curves. The [ACEScct transfer](https://docs.acescentral.com/encodings/acescct/) preserves small negative values and above-white highlights. Encoded values outside 0–1 are clipped when written. The accompanying JSON counts each affected pixel once in `outOfRangePixels`. TIFF tags describe the encoding, AP1 primaries and ACES white. This scene TIFF has no display ICC profile.

**Out color space** is saved per photo. New photos and older edits without a saved space start in **sRGB**. Choosing **sRGB**, **Display P3** or **HDR PQ** in the toolbar or the single-photo Export dialog updates the preview and the edit immediately, even if you later close the dialog. Undo restores the previous space. Linear DNG always uses XYZ D50. On macOS, Origin converts the display copy to the window's tagged Display P3 space. The operating system handles the monitor profile. The file, scopes, Auto Curves and clipping thresholds all use the selected output space. Compare at 100% in a color-managed viewer for a check without Fit resampling.

For display exports Origin applies the complete grade, OpenDRT, manual Display curves and Auto Curves, then tags the selected color space. The examples in `--gallery` support PNG and JSON only.

**Linear DNG** writes a single XYZ D50 file after demosaicing, selected recovery, camera WB, Profile EV, conversion tint, NN-B and the JzAzBz LUT. For matrix-only files, the embedded conversion takes the place of the camera profile. Origin opens its exports via the XYZ matrix to avoid applying the SSF twice.

**Metal · Auto** is the default on macOS. The [export renderer](src/develop.cpp) develops full-width strips with extra rows for local filters. The optional [Bicubic Smoother filter](src/fit.cpp) uses a Mitchell–Netravali cubic with B = C = ⅓. Its sampling radius grows with the reduction ratio. CPU and Metal use the same weights across strip boundaries. Origin grades at native resolution, resizes in linear light, applies any enabled Publish sharpening to the fitted display signal and then rounds to the selected file precision. Display images use the finished display colors, scene TIFF uses linear AP1 and Linear DNG uses conversion-only XYZ. The DNG path requests XYZ directly from the camera kernel. GPU failure retries the whole render on CPU. Choose **CPU** in the dialog for the reference path. LibRaw decoding, DNG range packing, file compression and disk writes stay on CPU. Check `renderer` in the RGB export record or command-line report.

See [file layout, tests and codec setup](research/preview/export.md).

## HDR photographs

Open a RAW file and select **Out color space → HDR PQ · 1000 nits**. In **Export**, choose **JPEG XL** or **AVIF** and check that **HDR PQ** is selected. In single-photo Export, choosing a display TIFF, JPEG or PNG switches an HDR photo to sRGB. The scene TIFF and Linear DNG keep their own processing paths. The rendered example gallery only supports SDR.

OpenDRT 1.1.0 Standard renders a 1,000-nit Rec.2100 PQ master with P3-D65 colors in BT.2020. The 203-nit guide marks reference white. OpenDRT determines the actual exposure mapping. An ungraded linear AP1 neutral at 0.18 lands near 14.3 nits and 1.0 near 147.7 nits. Manual Display curves and Auto Curves operate in that order across 0–1,000 nits of PQ. The exporter encodes absolute ST 2084, where 1,000 nits maps to about 0.7518.

- **Viewer** — On a Mac, the value next to the zoom controls shows live EDR headroom. Reference white corresponds to 1× and the full peak needs 4.93×. Origin rolls off highlights if the screen has less room. **SDR proof** indicates a standard-range preview. Filmstrip thumbnails and inspection overlays also use a standard-range view. The waveform and export remain independent of display brightness.
- **Waveform** — Switch to **Display** for nits. The main and expanded scopes show RGB, luminance or parade. The scale is linear from zero to 1 nit and logarithmic up to 1,000. The dashed line marks 203. Low pass filters linear levels before plotting. **Scene** stays in stops.
- **JPEG XL** — Lossless encoding preserves the codes at the chosen depth. Reducing bit depth rounds finer steps away. On the 24 MP D3500 sample, 16, 12 and 10 bits took 79.3, 43.9 and 27.1 MiB at effort 7. For smaller copies, 12-bit lossy at distance 0.3 took 5.6 MiB on that photo. Check gradients and dark textures at 100% when choosing compression.
- **AVIF** — The encoder uses full-range 10-bit data and writes BT.2020 primaries, PQ transfer and BT.2020 non-constant luminance for HDR. Very large photos can use an AVIF grid. Check the receiving viewer for grid and HDR support.

See the [HDR study](research/hdr/README.md) for the neutral ramp, waveform scale and reference-white rationale. Display headroom is a ratio. Physical luminance requires checking the particular display and its reference settings.

## Grading switches

Use the switch at the right of a section header to compare a photo with and without that correction. Amber means enabled. Off dims the controls and keeps your settings. The arrow just folds the controls away. Conversion Settings stays active for RAW development.

Post-conversion CAT, Scene Tone, Shadows & Highlights, Saturation, Frequency Equalizer, Auto Curves and Curves each have a switch. **Curves** controls all manual channels in both Scene and Display. Its reset button clears only the selected curve. **Auto Curves** keeps your selected method when bypassed.

Switches follow the photo through undo, redo, copy and paste, sidecars and export recipes. Earlier edits keep their CAT state and start with the other sections enabled. Previews, scopes, filmstrip thumbnails and rendered RGB exports use the enabled corrections. Linear DNG remains conversion-only.

## Film

Open **Film** between **Adjust** and **Geometry**. The two chromatic adaptation controls affect different parts of the scene. Each has independent CCT, Tint, bypass and reset. Both start at 6000 K and zero tint.

- **Pre-simulation CAT** belongs to Film. It acts on the graded scene just before the pre-simulation curve. It changes the light reaching the film and the histogram behind that curve. Disabling Film bypasses it.
- **Post-conversion CAT** is shared with Adjust. It acts after film, trims and the manual Scene curve, immediately before OpenDRT. It stays active with Film off. It leaves the film input and camera WB untouched.

**Compare the two positions.** Enable Film and turn Auto Curves off. Put 8350 K and +33 tint on both CATs, then enable just one at a time. Compare the change in the shadows and the pre-simulation histogram. Leaving both enabled applies both transforms.

**Reset all adjustments** is the first row on both Adjust and Film. It restores the current photo’s defaults, including conversion, grading and film settings. Undo restores the previous edit.

**Enable film** is the same switch on both tabs. It sits below Conversion Settings on Adjust and below Post-conversion CAT on Film. The small reset arrow next to this switch resets only film settings. New photos start with Film off and Kodak Gold 200 on Kodak Portra Endura selected. Turning Film off bypasses the look and disables its controls. Turning it back on restores the selected pair, slider values, curves and individual section switches. Post-conversion CAT, Auto Curves and Curves remain independently adjustable in both states.

| Section | What it does |
|---|---|
| Pre-simulation CAT | Adapt the film input after the scene grade. This section starts open. |
| Pre-simulation curve | Shape the scene in stops before the film response, using RGB and individual channel curves. The histogram shows the graded input to this curve. |
| Print curve tuning | Adjust Gamma, Shadows and Highlights from the measured print response. This section starts open. |
| Look preset | Choose Stock default, Print absolute or Normalized. Adjust Shaper, Color, Tone scale, Density and Taper. This section starts open. |
| Trims | Refine black, white and gamma overall or adjust red and blue relative to green. |

**Existing edits in 0.17.0.** The saved shared CAT settings follow Post-conversion CAT to the end of the scene pipeline. Pre-simulation CAT starts neutral. Older edits can look different if CAT was active or Grey anchor differed from 0.18. The experimental Presentation controls have been removed. The normalized response uses 18% grey. Existing strengths carry over unless Presentation was switched off, in which case Origin uses the previous bypass strength of 0.50. Look preset now bypasses and resets Shaper along with its other settings.

**Shaper** starts at 0.50. Double-click the Shaper slider to reset that control alone. Film colour always uses the full absolute print response F(Y) at the original scene luminance. In Stock default and Normalized, the slider blends the complete print luminance with scene luminance in stops. This includes the brightness change from the LUT. With neutral tuning, 0 keeps scene luminance and film colour, and 1 gives full normalized print contrast. Print absolute keeps its previous response. With stock settings, the deepest shadows fade toward D50 between Y = 2⁻⁷ and 2⁻⁹ while preserving their luminance.

**Density** works in normalized mode, including all 68 stock defaults. +1 EV doubles luminance after the LUT and before output trims. −1 EV halves it. Print absolute disables Density and Tone scale and keeps their values for the next switch back.

**Saturated lights in 0.22.4.** Intense blue lights could turn black with Film enabled. After the pre-simulation curve, Origin now gently limits negative channels in the copy sent to Film. Positive channels keep their original values, including highlights above white. Existing film edits can change where the camera or grade produced negative channels. The working image, Film off and Linear DNG are unchanged. No slider adjustment or film library update is needed.

**Existing edits in 0.14.0.** Normalized film grades can look different at the same saved strength. The previous rendering applied the LUT’s entire brightness effect even with Shaper set to zero. For a direct comparison see the [Vyborg study](build/research/shaper-vyborg/index.html) on the development Mac.

**Existing edits in 0.13.0.** The film controls and saved edits retain their values. Film-enabled images can look different with the calibrated lookup and the new multi-exposure cubes. The new app requires catalog v4 (TCLOOK03). To reproduce an earlier grade, use the previous app with its matching catalog.

Origin 0.10.1 ignores the former Symmetric, Exposure and Black out offsets in saved Look Presets. Other settings and the pair’s own calibration are preserved. Profile EV and Scene tone Exposure remain available under Adjust.

Origin uses Trichromate's 17 films and four print media. Its Metal pass takes the graded linear AP1 image through Pre-simulation CAT, the pre-simulation curve, the calibrated shaper, the Oklab 33³ LUT with tricubic interpolation, print presentation and trims. The manual Scene curves follow the print. Post-conversion CAT, OpenDRT, manual Display curves and Auto Curves finish the image in that order. The same film transform runs for Fit, zoom, filmstrip and RGB export. The CPU renderer is available as a reference and fallback. Linear DNG stops at camera conversion.

**Existing edits in 0.12.0.** Saved values and curve coordinates are preserved. Film edits with active CAT or scene adjustments can look different because those controls now change the light reaching the simulated film. The curve axes still use −8 to +4 stops around 18% gray. The [scene controls study](research/scene-transfer/README.md) compares this grid with ACEScct and DaVinci Intermediate.

## Scene tone and color

### Shadows & Highlights

In **Adjust → Shadows & Highlights**, adjust each region independently. Both amounts start at zero.

| Independent control for each region | Range | Default | Effect |
|---|---|---|---|
| Amount | −0.80 to +0.80 EV | 0 EV | Positive lifts the region and negative darkens it. Zero bypasses that region. |
| Tonal Width | 2 to 8 EV | 4 EV | Distance from 18% gray to full strength. At 4 EV, a region 2 stops from gray receives half the adjustment. Increase the width to protect more midtones. |
| Radius | 0.10% to 5% | 1% | Neighborhood radius as a percentage of the longer image dimension, rounded to at least one pixel. On a 6000-pixel image, 1% gives 60 pixels. |

Each region has a reset button. Resetting the section restores both regions. Existing Surface Blur edits retain all six settings and now use Guarded Guided. Their appearance can change slightly.

[Local tone](src/localtone.cpp) builds masks from log₂ luminance after exposure and both contrasts, before either creative CAT. **Guarded Guided** uses a self-guided linear fit with a 0.55 EV threshold and less smoothing near strong edges. It applies one gain to linear RGB, tapers the adjustment between −6 and −10 EV to protect black and leaves the upper end open. **Recovery** acts separately on clipped sensor channels.

Fit estimates the effect at preview resolution. The 100% view and rendered exports use the full-resolution image.

Older sidecars with nonzero Shadows or Highlights reopen with their [fixed zones](tone-zones.html) and an inspector notice. Click **Convert fixed zones to local masks** to carry those peak amounts into the local controls. Undo restores the earlier method. Origin saves the method and both sets of controls in source sidecars and export records.

### Other scene controls

- **RGB contrast** applies the same slope independently to each linear AP1 channel and can change saturation. **Y contrast** then adjusts luminance with a shared gain to preserve channel ratios. Both use the exposed **Pivot**, initially 0.18. In [Scene tone](src/scene.cpp), positive Blacks deepens the darkest tones and positive Whites lifts the brightest tones. These two trims reach ±0.8 EV at full travel.
- **Saturation** applies Subtractive first. Increasing it holds the strongest positive channel and darkens weaker ones. Reducing it moves the channels toward the maximum. Additive then scales the distance from neutral while preserving Y. Check the display for gamut clipping with large changes.
- **Frequency equalizer** has six overlapping controls at 0.05%, 0.1%, 0.16%, 0.3%, 0.55% and 1% of the long edge. At 6000 pixels these correspond to about 3, 6, 9.6, 18, 33 and 60 pixels. Each pyramid octave is split in two for finer spacing. The largest band tapers to zero at 2%. Judge fine detail at 100%. TIFF development uses the same full-resolution spatial correction and needs additional memory while this section is active. Fit mode estimates the effect at preview resolution. Strong settings can emphasize noise or create halos.

## Auto Curves

In **Adjust** and **Film**, **Auto Curves** follows **Curves**. Both automatic modes analyze the image after OpenDRT and all enabled manual Display curves, then apply the final adjustment in the selected output space. Turn on one, switch directly to the other, or click the active button to bypass. Both start off. Use the separate **Curves** section to edit manual Scene and Display points.

| Mode | How Origin sets the black and white inputs |
| --- | --- |
| Per Channel Contrast | Trim 0.1% of each tail of each RGB channel independently. Stretch each remaining range to fill the available codes. This can move the overall color balance. |
| Find Dark/Light Colors | Rank pixels by display brightness and average the complete RGB colors of the darkest 0.1% and brightest 0.1%. Map those two colors to black and white. A colored light source at either extreme can tint the result. |

For analysis, Origin uses 4096 bins and a fixed whole-photo sample at one quarter of each native dimension for photos over 2048 pixels on the long edge. Smaller images use native resolution. Channels spanning less than 1% pass through unchanged. These are Origin's implementations of [Adobe's documented modes](https://helpx.adobe.com/nz/photoshop/using/making-quick-tonal-adjustments.html), using the [0.1% convention](https://helpx.adobe.com/photoshop/desktop/adjust-color/color-corrections/apply-auto-tone-auto-contrast-and-auto-color.html). There is no separate midpoint neutralization.

Changing or bypassing a manual curve recalculates the levels. Scene edits, framing and display target can also change them. Panning, zooming and resizing the window leave them fixed. Display scopes, preview and rendered RGB exports include the result. The sidecar saves the mode. An active correction also records normalized endpoints in the export JSON. Pasting an edit recalculates them from the destination photo. Edits without a saved mode open with Auto Curves off.

**Existing edits in 0.12.1.** Photos with both a manual Display curve and Auto Curves enabled can render differently. Setting the white point to 90% input first stretches the manual curve. Auto Curves now measures that result. A straight stretch can largely cancel out when the automatic correction normalizes the range. Neither mode can recover detail already clipped by a manual curve.

## Preview performance

During a drag, the viewer and scopes show completed frames for the current adjustment even if the slider has already moved again. Origin renders the latest requested position next. Releasing the slider settles on the final value. Undo restores the entire drag in one step.

On macOS, check **Photo info → Preview renderer** while viewing a RAW.

- **Metal · camera, scene and display** runs the SSF camera profile or embedded matrix on Metal. Changing Scene light, Profile EV or Planckian tint reuses the sampled camera RGB. Changing WB can also reuse it when Recovery is Off. With recovery enabled, a change to the gains requires fresh sampling.
- **Metal · scene and display** means the CPU supplied linear AP1. Both Metal paths reuse AP1 for post-conversion edits, apply spatial gains, OpenDRT and automatic and manual curves, and return scope samples. This covers Fit, zoom, newly exposed strips and Compare.
- **CPU** is the reference renderer. Origin uses it automatically if the display pass cannot run. A camera pass failure can still leave scene and display processing on Metal.

**Reconstruction** identifies the processor used for sensor normalization, demosaicing, recovery and resampling. **Spatial filters** and **Auto Curves** appear when active. Guarded Guided and all six frequency bands can run on Metal.

Histogram, waveform and vectorscope share the Metal overview samples. Auto Curves uses Metal to locate the darkest and lightest pixels and the CPU to check their exact colors. When spatial edits are active, the CPU also prepares the whole-photo analysis grid. LibRaw decoding stays on CPU. The Export dialog has its own processor choice.

To compare previews against the CPU reference, launch from the project folder.

```sh
"build/Origin 2.app/Contents/MacOS/Origin 2" --cpu-preview
```

The override lasts for that launch. The waveform has a separate switch. See [stages 3–5, timings and individual CPU switches](research/preview/pipeline.md), [camera conversion](research/preview/camera.md) and [scene and display](research/preview/metal.md).

The [viewport and Metal study](research/preview/README.md) measures first zoom, a pan and the original Shadows & Highlights experiments on one D3500 NEF. The whole-photo preview stays visible while zoom detail arrives. Changing an edit updates this overview for scopes. At a fixed zoom and grade, panning reuses the previous rectangle and computes exposed strips with extra context for local corrections. Exports always use the full crop at native size. The optional local-tone Metal experiments remain separate from the app.

## White balance, highlights and scopes

- In **Conversion Settings**, choose **As shot**, **Follow source** or **Pick**. To sample, click **Pick** or press **W**, then click an evenly lit gray midtone. **Esc** cancels and restores the previous selection. The picker averages a 5 × 5 patch of linear camera RGB before WB, recovery, the profile and creative edits. It rejects clipped donors and dark patches. **Sampled** stores gains `[G/R, 1, G/B]`. Changes to Scene light leave them fixed. Switch back to As shot and return to Sampled without picking again. Click the selected **Sampled** button again or press **W** to replace the sample. Hover over Sampled or open **Photo info** to see the gains.
- **Post-conversion CAT** independently adjusts warmth and tint in the developed scene. Sampling leaves its values and bypass state untouched. Reset CAT for a neutral view.
- **Recovery** defaults to **Guided** for new photos, conversion resets and command-line exports. **Off** uses the recorded samples. Conservative estimates flagged channels from white-balanced camera data and eases in near the sensor limit.
  - Where one channel clips, **Guided** looks for intact neighbors with similar brightness and color in a 9 × 9 area. For broad highlights with a consistent color around the unclipped edge, it estimates the missing channels from that color and the remaining channel’s brightness. Where the last channel clips, it holds the estimated edge color. With insufficient evidence it uses Conservative, which treats fully clipped pixels as neutral.
  - Both recovery modes preserve unflagged channels and the original clipping mask. Press **J** to check the mask and inspect at 100%. Fully clipped pixels have no recorded detail or reliable peak brightness. Lower **Scene Tone → Exposure** to inspect the transition. Rendered examples only simulate a highlight shoulder.
  - Version 0.23.2 preserves the recovery mode in saved edits. Reset **Conversion Settings** to return to Guided. The same estimate applies to previews and exports.
- **Waveform** opens by default and offers RGB, Luma and Parade in Scene or Display. RGB and Parade use the fixed Coral & blue + colors in both windows. Equal RGB density and Luma remain neutral. Click the two outward arrows beside **Low pass** or double-click the plot to open a separate live window. It starts centered at up to 70% of the available width and height, capped at 1040 × 680. Resize it freely. Escape closes it. **Low pass** starts enabled and filters the sampled image before interpolating scanlines and accumulating density. Switch it off to inspect fine extremes. The scope uses a shared Metal and CPU implementation. Set `ORIGIN_WAVEFORM_CPU=1` to force the CPU path. Scope processing never affects exports. Compare waveform levels only with matching input, grade and output transform.
- **Vectorscope** has its own **Low pass** switch, enabled by default. It applies the same two-pass filter to the Scene or Display samples before plotting chroma. Switch it off to see fine color variation and noise. Magnification, the skin tone guide and the waveform filter are independent. Set `ORIGIN_SCOPES_CPU=1` to run histogram and vectorscope on the CPU.

### Monitor skin hues

Choose **Vectorscope → Skin** to check the photo against the skin-tone guide. The adjacent line button independently shows or hides the guide.

- **Yellow** marks hues within 3° of the guide. Red and green show which way the hue departs from it. The colored arc on the scope follows the same scale.
- The viewer keeps nearby hues in false color against a gray photo. The scope isolates them at their measured angles and distances. Very weak chroma fades out. Hair, wood and other objects of similar hue can also light up.
- **Display** checks the selected output after the display transform and curves. **Scene** checks the scene scope signal before the display transform. **Low pass** filters only the scope. Gain changes its magnification. The viewer keeps fine detail at either setting.
- Hold **Compare** to check the original with the same monitor. Click **Skin** again or press **Esc** to return. Choosing another scope or enabling clipping also exits. Monitoring starts off and leaves grades, saved edits, thumbnails and exports unchanged.

## Nikon D3400 and D5600 test profiles

The temporary D3400 and D5600 entries borrow the Nikon D3500 SSF for highlight recovery experiments. **Photo info** names the donor camera. RGB export records include `testProfileSource`. Color accuracy is unverified on both bodies. Each NEF supplies its own black and saturation levels and as-shot white balance. The DSC_9435 chart calibration applies only to the original D3500 files.

Each has a separate [camera index entry](config/data/cameras/index.json) and measurement checksum. They retain a snapshot of the D3500 sensitivity curves. Installing a new D3500 estimate leaves both test sensors unchanged.

## D3500 processing and calibration

[LibRaw](cmake/LibRaw.cmake) unpacks and linearizes the mosaic. [raw.cpp](src/raw.cpp) retains the unpacked samples and a mask computed before exposure, WB or demosaicing. The denominator is the common white level minus mean CFA black. Negative samples survive. The capture scale `k` comes from `1 / mean(M13 × capture WB)`. Both session files use a measured 398-cell chart interior. No flat correction is baked into developed photographs.

| DSC_9435 | Black | White | Saturation limit | M13 scale | Clipped photosites |
|---|---:|---:|---:|---:|---:|
| DNG | 150 | 3972 | 3972 | 2.04500709 | 0 |
| NEF | 150 | 4095 | 3827 | 2.08764313 | 0 |

[Calibration records](config/data/d3500-reference.json) are keyed by file SHA-256. The sensor digest and levels must also match. Other D3500 shots start with a provisional scale of 2, Sun and As shot. Adjust the source and Profile EV manually. A renamed file with the same bytes keeps its original calibration.

## On-demand camera profiling

Origin 0.21 reads [camera measurements](config/data/cameras/index.json) exported by SSF Works 2.1. Each revision contains 64 RGB sensitivity samples on a 380–695 nm grid, source information and any additional measured lights. Origin supplies the 56 standard SPDs and the [shared spectral reference](assets/surfaces.json). The D3500 measurement also carries the Honeycomb-4690 spectrum used for DSC_9435.

[profile.cpp](src/profile.cpp) verifies identifiers, spectral grids and file and sample checksums. [profiling.cpp](src/profiling.cpp) integrates the selected spectrum against the SSF and 864 CMP patches plus 100 NIST skin spectra. It computes neutral gains and M13 normalization, solves the 19-term NN-B matrix and signed linear fallback, then models the remaining color error in normalized JzAzBz with a C² polyharmonic spline. The cubic kernel uses an affine tail, a 0.0001 ridge and distance damping beyond 0.35. The Planckian family shares a domain derived from 14 reference lights. The selected temperature determines the actual SPD.

The multithreaded CPU solver uses Accelerate, Grand Central Dispatch and double-precision SIMD on Apple Silicon. It samples a 33³ float grid for the current light. CPU and Metal rendering share this grid, Catmull–Rom interpolation, the signed range extension and the D50 XYZ to AP1 transform. No camera LUTs or fitted matrices are written to disk. White balance can be calculated directly from the spectra without waiting for a fit.

Origin keeps the 12 most recent fits per sensor revision in memory and retains four recently opened camera revisions. Concurrent exports of the same combination share one solve. An active render keeps its own reference through cache eviction. Changes to WB mode, tint, Profile EV, framing, output space and subsequent grading reuse the fit. [develop.cpp](src/develop.cpp) also caches the clean linear AP1 image for downstream edits.

**Earlier edits.** Camera names, lamp IDs and edit controls carry forward. Photos reopen using the active measurements and current solver. Colors can change from the earlier HRBF rendering. RGB export diagnostics include the solver, measurement revision, SSF hash and selected SPD. Keep a rendered master if you need the exact earlier appearance.

## Updating cameras and film simulations

The two libraries can be updated independently without compiling Origin.

- **Camera measurements** live in [config/data/cameras](config/data/cameras/). In SSF Works 2.1 choose **Export camera measurements… → Install in Origin…**, or **File → Install camera measurements in Origin…** for a saved `.ssf-camera.json`. Select this project and reopen the photo folder in Origin. The installer keeps earlier measurement revisions. For a manual copy, keep the index and referenced files together. The two D3500 laboratory captures also need [d3500-reference.json](config/data/d3500-reference.json) and the matching SSF and Honeycomb spectrum. See the [exchange format](../ssf_works_v2/PROFILE_FORMAT.md).
- **Film simulations** live in `config/data/trichromate`. After baking looks in the adjacent Trichromate v2 project, double-click [Update Trichromate.command](<Update Trichromate.command>) and restart Origin. It checks the catalog format, stages the complete update and backs up the previous folder under `build/trichromate-backup-*` when the contents change. On a fresh checkout, the command creates the folder. To use an already packed library, replace the folder with its `manifest.json` and all referenced `.bin` files together. Only the data changes. A new processing algorithm or incompatible schema still requires a new app build.

Origin reads each library from `config/data` beside the app, then from the project, then from the bundled defaults. A standalone copy works on its own. Keep updates outside the signed app. The active film catalog is checked at startup and stays fixed until restart. If an update fails validation, move the external Trichromate folder aside to use the bundled copy or restore a backup.

`ORIGIN_DATA` selects a data root containing `cameras/index.json` and optionally `trichromate/manifest.json`. `ORIGIN_TRICHROMATE` can select a separate film folder directly.

### Camera notes

The **Nikon Z f** profile was checked with `can-1.NEF`. The companion `can-1.dng` requires unsupported RAW image opcodes and stops before camera conversion.

The installed **Olympus XZ-2** measurement uses PC170023 / PC170024, Adaptive PCA 4/5/4 and the 4690 K Honeycomb capture spectrum assumption. See the [measurement notes](../ssf_works_v2/results/XZ-2/README.md). As with the Stylus 1, the absolute input scale remains provisional.

The installed **Olympus Stylus 1** SSF uses the shared light library. The Session 4 ORF, Adobe Bayer DNG and DxO Linear DNG share the STYLUS1,1s identifier and open at 3968 × 2976. The DNG labels differ between 1 and 1s. Check the selected profile in **Photo info**. Origin keeps the Adobe file in its original sensor geometry and reports the unapplied rectilinear lens warp. The DxO file retains its baked geometry. These files use a provisional input scale of 2 pending a measured M13 calibration.

## Command line and verification

```sh
app="build/Origin 2.app/Contents/MacOS/Origin 2"
src="$HOME/Documents/_profile_works/2026.12.17 ND3500 REV 1/src"
"$app" --wb source --lamp Honeycomb-4690 --tiff /tmp/chart.tif "$src/dng/DSC_9435.dng" > /tmp/chart.json
"$app" --wb source --lamp Honeycomb-4690 --p3 --tiff /tmp/chart-p3.tif "$src/dng/DSC_9435.dng" > /tmp/chart-p3.json
"$app" --lamp D50 --profile-ev 0 --exposure 0 --tiff /tmp/chart-nef.tif "$src/nef/DSC_9435.NEF"
"$app" --crop camera --recovery Guided --tiff /tmp/5630.tif "$HOME/Documents/_buffer/D3500_test/sel/_ldng/DSC_5630.dng"
"$app" --wb source --lamp Honeycomb-4690 --acescct --export /tmp/chart-aces.tif "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart-8.tif --bits 8 --zip "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart.jpg --quality 95 --subsampling 444 --progressive "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart.jxl --distance 1 --effort 7 "$src/dng/DSC_9435.dng"
"$app" --fit 2560 --export /tmp/chart-2560.jpg "$src/dng/DSC_9435.dng"
"$app" --hdr --bits 12 --export /tmp/chart-pq.jxl "$src/dng/DSC_9435.dng"
"$app" --hdr --quality 92 --speed 7 --subsampling 444 --export /tmp/chart-pq.avif "$src/dng/DSC_9435.dng"
"$app" --export /tmp/chart-xyz.dng --profile-ev 0.25 "$src/dng/DSC_9435.dng"
"$app" --snapshot /tmp/origin-window.png"
```

CLI export requires a new output path. Use `--no-zip` for uncompressed TIFF, omit `--distance` for lossless JPEG XL, and add `--cpu-export` for the CPU renderer. WB defaults to `--wb shot` even with `--lamp`. Use `--wb source` to follow the selected light. Use `--crop camera|full|3:2|4:3` and `--recovery Off|Conservative|Guided`. The optional [Python verification](tests/verify_tiff.py) runs with the existing SSF Works environment. The native solver is built into Origin. Use `--lamp P4570` for a 4570 K Planckian light, or `--lamp Custom` for an SPD included in the installed camera measurement.

```sh
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart.tif
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart-p3.tif --p3
../ssf_works_v2/venv/bin/python tests/verify_tiff.py /tmp/chart-aces.tif --acescct
```

All three outputs matched the independent decoder, SSF Works and Trichromate reference calculations within one 16-bit code at the 864 sampled sites per image. [reference.py](tests/reference.py) regenerates the committed CSV fixtures and calibration record from the adjacent projects and the original captures. It checks the measured Honeycomb spectrum and uses an independent SciPy cubic spline. [phs_reference.py](tests/phs_reference.py) regenerates separate probes for all seven sensors at the 56 standard lights and 4570 K. These checks establish numerical parity. Physical color accuracy depends on the capture light, chart and calibration.

## Build on macOS

The camera solver links against Accelerate on macOS. Other development platforms require LP64 LAPACK and CBLAS. Ordinary builds use the checked-in reference data. To refresh it explicitly from the sibling SSF Works v2 project, run `../ssf_works_v2/venv/bin/python cmake/profiling_data.py`. See the [spectral data credits](licenses/Spectral-reference.txt).

CMake reads the adjacent Trichromate v2 checkout and its Python environment. Set `TRICHROMATE_ROOT` and `TRICHROMATE_PYTHON` to override those paths. The build packages the default Oklab looks as ordinary data files and compiles the OFX renderer into Origin. Use the [library updater](#updating-cameras-and-film-simulations) for subsequent look changes. The finished app needs neither Python nor an installed OFX plugin.

For JPEG and ZIP use libjpeg-turbo with the TurboJPEG 3.1 ICC API and zlib. To enable JPEG XL on a fresh checkout, see [codec setup](research/preview/export.md#build). For AVIF, run `cmake/build-avif.sh` from a fresh checkout before configuring the app. It verifies and builds static libavif 1.4.0 and libaom 3.13.1 in `build/avif`. CMake also detects a system libavif via pkg-config. The standalone Mac build includes both encoders. Use `ORIGIN_EDR_OFF=1` to test the SDR proof on a Mac with EDR.

To test the Nikon profiles, configure with `-DORIGIN_NIKON_DIR="$HOME/Documents/_profile_works/_test_pics"` and run `ctest -R nikon_samples` in the build directory. This checks the ND3400 and ND5600 folders with all three recovery modes.

For the optional Canon integration test, set `-DORIGIN_CANON_DIR="$HOME/Documents/_profile_works/_test_pics"`. Run `ctest -R canon_pairs` in the build directory. It opens CR3 files from `CR5II` and `CR6II` and expects same-stem Linear DNGs in each `_ldng` subfolder. The test reads the photographs without saving edits.

Use CMake 3.22+, a C++20 compiler, Qt 6.6+ Widgets, Concurrent and Test, and LibRaw 0.22. This build used Qt 6.11.1 and the adjacent LibRaw source at revision `a4a4a0a2fa29b5f5fd19c9fbb0e198b8e77b0d5a`. CMake reads its source list without changing that checkout. Set `LIBRAW_SOURCE_DIR` if needed. The optional `ORIGIN_D3500_DIR` enables the integration tests with both original files. Add `-DORIGIN_TEST_FOLDER="$HOME/Documents/_buffer/D3500_test/sel"` for the DSC_5630 folder and its `_ldng` files. Set `ORIGIN_OS1_DIR` to the Session 4 OS1 source directory for the three Stylus files and mixed-camera tests. Set `ORIGIN_OLYMPUS_FOLDER` to a directory of Stylus 1 ORFs with matching `_ldng` files for the paired render and filmstrip checks. Set `ORIGIN_XZ2_TEST` to an XZ-2 ORF to check the GUI and `ORIGIN_XZ2_DIR` to the December 17 studio `src` folder to test the ORF, equivalent Bayer DNG and a temporary profile-free library.

```sh
cmake -S . -B build/dev -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$PWD/../trichromate_dev_v2/build/qt-sdk/6.11.1/macos" \
  -DORIGIN_D3500_DIR="$HOME/Documents/_profile_works/2026.12.17 ND3500 REV 1/src"
cmake --build build/dev --parallel 6
ctest --test-dir build/dev --output-on-failure
open "build/dev/Origin 2.app"
```

## Scope of this build

Bilinear demosaicing is the CPU baseline. Floating-point Linear DNG, arbitrary DNG opcodes, additional camera-specific profiles, calibrated exposure for other files, mixed scene illuminants, and floating-point linear AP1 exports remain planned. The built-in example gallery is an interaction demo capped at 1440 pixels. AP1/ACEScct TIFFs from Trichromate require a future scene input path.
