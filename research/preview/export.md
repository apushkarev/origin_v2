# Native-resolution export

## What goes into each file

[Export](../../MANUAL.md#export) snapshots each selected file's edit and framing. The dimensions come from the upright crop in source pixels. The fit scale, pan rectangle and preview resolution have no bearing on output. For a DNG, choose **Full DNG** to retain the whole available raster. [Batch export](../../src/window.cpp) assigns names in filmstrip order before starting parallel work. It checks for existing images and source sidecars. RGB exports also check the destination of their edit record. A case-folded, normalized set reserves names across the selection, including files that have yet to be written.

Each worker opens its own RAW or reuses the active photo, processes full-width strips, encodes the file and writes any associated record. The pool limits concurrency to four jobs on Metal and two for JPEG XL, AVIF, EXR or explicit CPU rendering, with lower limits on smaller processors. Completed jobs increment a shared counter. Errors stay with their source and appear together in filmstrip order.

The [renderer](../../src/develop.cpp) requests full-width strips of at least 512 rows, except at the end of a frame. Each strip reads extra rows for the two guided passes and the equalizer. The pyramid starts on a common grid so the join has the same filter support as the interior. Metal runs reconstruction, camera conversion and the applicable grade. The [output kernel](../../src/preview_kernel.h) quantizes directly from floating point before monitor color management. A fitted display export with [Publish](../../MANUAL.md#publish) enabled first assembles the full fitted raster in floating point. The [Publish kernel](../../src/publish_kernel.h) can then read pixels across strip boundaries and pack each sharpened pixel at the chosen precision. The viewer uses the same filter on a cached copy of the fitted raster. The two scene formats and original-size exports retain their own paths. If Metal fails, Origin retries the image on CPU. The RGB export record and command-line report identify the renderer that finished the job.

The [writers](../../src/output.cpp) embed sRGB or Display P3 profiles in SDR display files. TIFF defaults to ZIP at 16 bits. JPEG defaults to quality 95 with 4:4:4 sampling and progressive off. JPEG XL defaults to lossless at effort 7 with 16-bit RGB input. Lossy mode adds a distance control. See the [libjxl encoder interface](https://libjxl.github.io/libjxl/api_encoder.html). LibRaw decoding, file encoding and storage run on CPU. Strips limit the working set for filters. The final RGB or XYZ frame still needs space in memory.

### Scene files

The camera pass always uses the photo’s conversion parameters. **Conversion only** supplies a neutral downstream grade to CPU, Metal and Direct3D. **With corrections** passes the active scene grade. Neither branch runs the DRT or Publish. A fitted scene TIFF encodes ACEScct after resampling. EXR keeps signed float32 AP1 samples through the final write.

[encodeExr](../../src/output.cpp) writes a single-part [OpenEXR scanline file](https://openexr.com/en/latest/OpenEXRFileLayout.html) in increasing Y order. The header carries AP1 chromaticities and ACES white. Each block holds up to 16 lines of planar B, G and R samples. The ZIP predictor and zlib compression use one block of scratch space at a time. The writer preserves the original bytes for a block if compression would expand it. [verify_scene.py](../../tests/verify_scene.py) checks the result using the independent OpenEXR Python reader.

## Preview and output color

The toolbar and display exports share one RGB target. The full-resolution renderer reads a snapshot of the edits and the selected target while the preview can finish independently. Changing zoom and dragging sliders leave the Export button available. The last successful export updates the file settings. These choices and the output space live in app preferences, separate from each photo's edit file.

The original macOS window inherited the calibrated display profile. It received unconverted sRGB codes, including a reduced copy of P3 previews. Origin 0.9.1 requests a tagged P3 raster window and maps the rendered image into that space once. The [Qt Cocoa view](https://github.com/qt/qtbase/blob/v6.11.1/src/plugins/platforms/cocoa/qnsview_drawing.mm) receives the requested surface format and the [Cocoa backing store](https://github.com/qt/qtbase/blob/v6.11.1/src/plugins/platforms/cocoa/qcocoabackingstore.mm) tags its buffers with the view's profile. The preview, zoomed detail, Compare view, thumbnails and scene-light swatches use the same presentation space. The output file bypasses this step.

For DSC_5630.NEF at 100% zoom, a native Qt window test compared 9,919 source positions per target to full-size, ICC-tagged PNGs. The captured viewer codes agreed exactly with the exports converted to window space. Comparing the window path and direct file path through the same monitor ICC transform gave a maximum difference of one 8-bit code for sRGB and zero for P3. This measures the digital path for this test image and display profile. It does not measure the physical screen or other programs' rendering.

## Linear DNG

Export writes one standalone Linear DNG. The camera step writes XYZ D50 directly after recovery, sensor white balance, Profile EV, conversion tint and the NN-B matrix and JzAzBz LUT. A matrix-only camera uses its embedded conversion.

The first directory holds a small sRGB thumbnail. Its SubIFD holds three unsigned 16-bit linear channels. The file identifies the data as Origin XYZ D50 and uses the identity color matrix, D50 calibration and D50 neutral. Origin recognizes this representation on import and avoids a second camera profile. See the [Adobe DNG specification](https://helpx.adobe.com/camera-raw/digital-negative.html) for the tag definitions.

One shared scale preserves channel ratios. With extremes taken over the entire frame, `e = ceil(log2(max(1, maximum)))` and `m = min(0, minimum)`. The writer stores `BaselineExposure = e`, `WhiteLevel = 65535` and `BlackLevel = ceil(-m × 65535 / (2^e - m))`. Decode a sample as

```
XYZ = (code - BlackLevel) × 2^e / (65535 - BlackLevel)
```

This allocates room for negative values and highlights above unity. A large outlier costs precision across the frame. Other readers can apply their own black clipping or rendering. Compare decoded linear samples when checking the result.

## Checks

- [Export tests](../../tests/test_export.cpp) exercise the codecs, a rotated crop with spatial adjustments, CPU and Metal output, and DNG range and conversion isolation. [Window tests](../../tests/test_window.cpp) cover the defaults, multiple selection, independent grades, filename collisions and progress.
- On DSC_9435 with Honeycomb-4690 and source WB, the 6000 × 4000 sRGB and Display P3 TIFFs each differed from the chart reference by at most one 16-bit step at the 864 sample sites. This measures agreement between renderers at the sampled sites.
- On DSC_5630.NEF with Guided recovery and +0.25 Profile EV, the DNG held three stops above unity and a black level of 446. ExifTool validation passed. Origin and rawpy both read the file. No Adobe application was tested.
- Lossless JPEG XL decoded to exactly the same pixels as a 16-bit TIFF from the same render.

## Build

The packaged macOS app has the codecs built in. To rebuild, use zlib and libjpeg-turbo with the TurboJPEG 3.1 ICC functions. For a fresh macOS checkout, run the following from the repository root before configuring CMake. Skip the script if `build/codecs` is already present.

```sh
brew install jpeg-turbo lcms2
bash cmake/build-jxl.sh
```

The [helper](../../cmake/build-jxl.sh) verifies pinned archives for libjxl 0.11.2, Highway and Brotli and assembles the static libraries with Little CMS. [CMake](../../cmake/Codecs.cmake) also accepts an alternate `ORIGIN_CODEC_DIR` or a pkg-config installation of libjxl and libjxl_threads. With no encoder or with `-DORIGIN_JXL=OFF`, the dialog omits JPEG XL.
