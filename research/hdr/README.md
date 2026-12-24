# HDR stills in Origin 2

Feasibility study · 24 December 2026 · Origin 0.17.3

**Use Rec.2100 PQ, P3-D65 limited in BT.2020, a 1,000-nit target and a 203-nit white guide.** JPEG XL is the first format I would ship. AVIF also worked with a dedicated encoder. The main application work is an HDR image surface and a common output transform for export, monitoring and scopes.

[Interactive waveform](../../build/research/hdr/index.html) · [16-bit lossless JPEG XL](../../build/research/hdr/DSC_5630.jxl) · [10-bit AVIF](../../build/research/hdr/DSC_5630.avif) · [Grey ramps](../../build/research/hdr/ramps/)

These are local research outputs in the ignored build folder. The installed app, source RAW, edits and display settings are unchanged.

## PQ and reference white

PQ is the transfer function specified in [SMPTE ST 2084](https://pub.smpte.org/pub/st2084/st2084-2014.pdf#page=7). Its EOTF takes a signal to absolute display light in cd/m² (nits). Export uses the inverse. [BT.2100](https://www.itu.int/dms_pubrec/itu-r/rec/bt/R-REC-BT.2100-3-202502-I!!PDF-E.pdf#page=6) combines this with BT.2020 primaries for the PQ system. OpenDRT’s P3 limit describes the rendered colors. Signal range and chroma subsampling are independent choices.

| Level | PQ signal | Full-range 10-bit RGB code | Stops to 1,000 |
|---|---:|---:|---:|
| 100 nits | 50.81% | 520 | 3.32 |
| 203 nits | 58.07% | 594 | 2.30 |
| 1,000 nits | 75.18% | 769 | 0 |
| 10,000 nits | 100% | 1023 | Outside this target |

**203 nits** is a useful reference for a diffuse white surface in typical lighting, consistent with [ITU-R BT.2408 §2.1](https://www.itu.int/dms_pub/itu-r/opb/rep/R-REP-BT.2408-8-2024-PDF-E.pdf#page=8) and [Apple’s guidance for HDR photos](https://developer.apple.com/videos/play/wwdc2023/10181/). It leaves a factor of 4.93 for brighter material. Keep 100 as a second guide for SDR comparisons. There is no hard transition at either value. Switching the guide on the study page changes the readout only.

The [OpenDRT 1.1.0 Standard preset](https://github.com/jedypod/open-display-transform/blob/v1.1.0/display-transforms/opendrt/OpenDRT.dctl#L830-L897) separately sets the scene-to-display relationship. The CPU experiment used the Rec.2100 PQ setting, 1,000-nit peak, grey boost 0.13 and HDR purity 0.5. Neutral AP1 samples gave the following results.

| Linear AP1 | 0.18 | 0.9 | 1.0 | 2.0 | 4.0 | 8.0 | 16.0 | 128.0 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Nits | 14.3 | 130.9 | 147.7 | 295.9 | 488.2 | 673.6 | 813.0 | 977.4 |

Start with that rendering and a 203-nit marker. Forcing 1.0 to 203 by changing grey boost alone would also raise middle grey to about 22.5 nits. This warrants a separate visual test if a brighter rendering is desired.

## Full-size photo test

Used the Nikon D3500 handrail photo `DSC_5630.NEF`, 6,000 × 4,000. Origin exported its AP1/ACEScct 16-bit TIFF on Metal with As shot WB, Sun-50 and Conservative recovery. Film and display edits were off. A separate CPU test decoded the TIFF to linear AP1, adapted Origin’s OpenDRT kernel to the HDR preset, transformed linear P3-D65 to BT.2020, guarded channels to 0–1,000 nits and encoded PQ. The intermediate TIFF reported 39 pixels outside its representable range. Production should read the floating-point scene directly. The prototype has yet to be compared pixel by pixel with the original DCTL in Resolve.

| Output | Result on this Mac |
|---|---|
| JPEG XL, 79 MiB | Origin’s libjxl 0.11.2 preserved all 72 million 16-bit component codes exactly. Used D65, primaries 9 and transfer 16. The decoded intensity target of 10,000 describes the PQ signal range. See [libjxl color encoding](https://github.com/libjxl/libjxl/blob/main/lib/include/jxl/color_encoding.h). |
| AVIF, 2.7 MiB | libavif 1.4.0 and libaom, 10-bit 4:4:4 full-range, BT.2020 non-constant luminance, CICP 9/16/9, quality 92, speed 7. Lossy round trip averaged 2.16 codes of absolute RGB error, with a maximum of 96 out of 1023. |
| Native decode | macOS ImageIO decoded both at full size as `kCGColorSpaceITUR_2100_PQ` and reported 4.926× content headroom. This indicates interpretation of the files. Actual pixel maxima are below the mastering peak. |

Decoded lossless data peaked at **516.1 nits Y** and **570.3 nits in the brightest component**. 10.60% of pixels exceeded 100 nits Y and 2.09% exceeded 203. A photo does not need to reach the mastering peak.

The three calibration strips have patches at 0, 0.1, 1, 10, 18, 100, 203, 400, 600 and 1,000 nits. Both 4:2:0 and 4:4:4 AVIF ramps decoded successfully. Apple’s ImageIO advertised AVIF writing here, but failed to finalize the 16-bit PQ ramp in both tested modes. Bundle libavif with an AV1 encoder for predictable output. Test large photos with recipient apps. The [AVIF Baseline and Advanced profiles](https://aomediacodec.github.io/av1-avif/latest-approved.html) allow 8,912,896 and 35,651,584 pixels per coded image respectively. Use grids where a larger image needs to fit a particular profile, including 45 MP photos for Advanced. These profile limits still allow larger images through other arrangements.

## Viewer and waveform

Origin currently computes the preview on Metal and presents 8-bit Qt images in [develop.cpp](../../src/develop.cpp) and [widgets.cpp](../../src/widgets.cpp). Both current [OpenDRT targets](../../src/drt_kernel.h) are 100-nit SDR. Display P3 changes primaries and the existing path cannot show the HDR highlights.

The M3 Max produced an offscreen `rgba16Float` drawable on a `CAMetalLayer` with extended linear Display P3 and EDR enabled. The built-in screen reported **16× potential headroom**. Live readings changed from **2.67× to 1.20×**. These are relative ratios. No panel luminance was measured. A reference mapping with 203 nits at EDR 1.0 needs 4.93× for a 1,000-nit highlight. The test frame alone needs about 2.54× for its peak luminance, before allowing for component peaks.

- Retain Qt controls and put fit, tile, pan and compare image content on a native [EDR Metal surface](https://developer.apple.com/videos/play/wwdc2022/10114/). Update on window moves and headroom changes. Roll off highlights for constrained displays and mark an SDR proof visibly. Keep the master, export and scopes unaffected.
- For absolute grading, verify the patches in [HDR Video (P3-ST 2084) reference mode](https://support.apple.com/en-us/108321) on supported hardware and check the system’s reference scaling. An offscreen drawable and file decode do not establish physical accuracy.
- In both Display waveforms, read the finished master before screen adaptation. Use linear RGB in nits, decoding PQ per component when necessary. Luminance is `Y = 0.2627 R + 0.6780 G + 0.0593 B`. RGB and parade show component levels. Keep Scene in stops.
- Run the [existing low-pass filter](../../src/wave_kernel.h) on linear samples, then project. Use a linear toe from 0 to 1 nit and equal log₁₀ decades to 10, 100 and 1,000. For luminance L in nits, normalized height is `L / (1 + ln(1000))` through 1 nit, then `(1 + ln(L)) / (1 + ln(1000))`. This avoids log zero and keeps a continuous slope. Flag excursions above the target.
- The study uses a 1,500 × 1,000 sampling grid, six traces from Origin’s CPU waveform kernel and unfiltered full-frame statistics. The page is an SDR visualization. Its 12 combinations and PQ cursor were checked at 560 and 1,380 pixels wide.

## Implementation order

1. Introduce a named HDR output in [window.cpp](../../src/window.cpp) and [exportdialog.cpp](../../src/exportdialog.cpp). Preserve the existing SDR choices and sidecars. Share the HDR transform across CPU and Metal from the final AP1 scene after film, scene curves and CAT. Leave Linear DNG and ACEScct TIFF unchanged.
2. Adapt [Display curves and Auto Curves](../../src/preview_kernel.h) to the actual target. Use 0–PQ(1,000) as the editing range and retain manual before automatic. Never stretch automatically to PQ 1.0. Check gamut and peak excursions after curves. Test saturated LEDs, skin, specular highlights and very dark images against the DCTL.
3. Feed the final master to both [scopes](../../src/scopes.cpp) and [export](../../src/output.cpp). Start with lossless JPEG XL and numeric ramp checks. Validate Metal parity and EDR presentation before offering HDR grading. Add AVIF with 4:4:4 and 4:2:0, large-image compatibility checks and bounded batch encoding.

[Local experiment sources and logs](../../build/research/hdr/probe/) are specific to this fixture. The photo test reads this exact uncompressed TIFF layout, and the waveform test reads its lossless JPEG XL. They are independent of the shipping app.
