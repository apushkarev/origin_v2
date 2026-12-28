# Publish · Web sharpening inventory

**Goal** — bring out fine texture while keeping changes to strong edges and halos small. Origin 0.20.0 implements [Publish](../../MANUAL.md#publish) using this action inventory.

## Radii in the recorded actions

I compared the two web actions in [Sharpen Tools.atn](</Users/ap/Desktop/Photoshop Backup/Sharpen Tools.atn>). Steps 4–61 are byte-for-byte identical (9,460 bytes) after the respective Fit Image commands. The five active radii are in **pixels of the resized image**.

| Step | Operation | Radius | Other recorded settings |
| ---: | --- | ---: | --- |
| 11 | Gaussian Blur on the shared mask | 1.0 px | Follows Find Edges on a green-channel mask. Output Levels then map to 64–255. |
| 22 | Smart Sharpen on Darken | 0.4 px | Amount 500%, remove Gaussian Blur, More Accurate on, Use Legacy on. |
| 24 | Smart Sharpen on Lighten | 0.3 px | Amount 500%, remove Gaussian Blur, More Accurate on, threshold 0, angle 0°. No explicit Use Legacy flag. |
| 39 | Surface Blur on the inverted copy | 1.0 px | Threshold 32 on the 8-bit scale. The copy is at 50% opacity during the stamp. |
| 57 | High Pass on a fresh background copy | 1.0 px | Overlay mode at 50% opacity. The later Hide command is disabled. |

**Inactive settings.** Step 24 records separate shadow and highlight adjustments. Each has a radius of 1 px and a tonal width of 50%. Both fade amounts are 0%. Find Edges has no recorded radius. The action also stores layer-effects scale metadata, which is separate from filter radii.

## What controls the texture and edges

1. **Input and size.** Convert to 8-bit RGB, fit within 1920 × 1920 or 2560 × 2560 px with Don’t Enlarge, then flatten. The [installed Photoshop 2025 Fit Image script](</Applications/Adobe Photoshop 2025/Presets/Scripts/Fit Image.jsx>) selects standard Bicubic. The action does not request a specific RGB profile. For an A/B test, feed both methods the same resized image to isolate sharpening from differences in resampling.
2. **Shared mask.** Load green as a selection, make a Reveal Selection mask, run Find Edges, soften with Gaussian Blur and set output levels. The mask attenuates strong edges. Its minimum is 64/255, about 25% of full mask strength. Blend mode and Blend If can reduce the final contribution further. The mask is duplicated for the two Smart Sharpen layers.
3. **Directional sharpening.** Darken limits the result to darker channel values and Lighten to lighter ones. Both use Blend If on This Layer, Gray. Darken splits the black slider at 0/127 with white at 255/255. Lighten has black at 0/0 and splits white at 127/255. Underlying Layer is unchanged. This protects very dark tones from more darkening and very bright tones from more lightening.
4. **Surface Blur detail.** The two Smart Sharpen groups are hidden while an inverted, blurred copy is stamped over the resized background. The temporary copy is deleted. The stamp uses Linear Light with a clipped composite curve. Its input→output pairs are **81→0, 114→98, 127→127, 141→134, 255→140**. The curve leaves the middle near neutral and compresses the positive side more strongly. The 50% opacity belongs to the temporary inverse used to form the detail signal. The stamp has no separate recorded opacity reduction.
5. **High Pass.** This uses another copy of the resized background. The action gives this layer its own 50% Overlay opacity. Neither this operation nor the Surface Blur step explicitly creates another copy of the green mask.

The 2560 action merges and flattens at the end. The 1920 action leaves its layers editable, making it the better reference for checking layer placement and soloing contributions. The recording stores move indices 5 and 11. Verify the resulting layer stack in Photoshop before assuming which group contains the Surface Blur pair.

## Mapping to Origin 0.20.0

[Publish](../../src/window.cpp) starts at 100% of the fitted output. It uses the same [native development strips](../../src/develop.cpp) as export and caches a floating-point display image so pan, zoom and slider adjustments can reuse it. Display scopes read the filtered output. Scene scopes retain upstream scene samples. Holding Compare shows the clean resize. The [export dialog](../../src/exportdialog.cpp) and Publish share the long-edge choices.

The [CPU and Metal implementation](../../src/publish_kernel.h) uses the following approximations. The preset records Photoshop commands and parameters but does not supply the algorithms inside the filters.

| Publish control | Default | Origin implementation |
| --- | ---: | --- |
| Lighten | 100% | Positive high-boost response from a 0.3 px Gaussian at 500% with gradual highlight protection. |
| Darken | 100% | Negative high-boost response from a 0.4 px Gaussian at 500% with gradual shadow protection. |
| Texture | 100% | A 1 px range-weighted blur with threshold 32/255 yields a detail residual. A monotone cubic follows the five recorded points, centered for zero change to a flat field. |
| High Pass | 100% | 1 px high-pass residual blended in Overlay mode at 50% opacity. |
| Global | 50% | Mix the combined result with the unsharpened resize. Zero and section bypass preserve the resize. |

Lighten and Darken share an edge mask based on local green-channel range, Gaussian smoothing and the 64–255 output levels. A second check on the largest RGB difference attenuates the combined correction at strong boundaries, including saturated edges with little green contrast. A soft limit controls large excursions. Distances stay in output pixels at all three sizes. The HDR variant uses normalized PQ, returns to the P3 mastering gamut and packs absolute PQ for export. The original Photoshop action is an 8-bit SDR reference.

### D3500 spot check

Compared uncompressed 16-bit sRGB TIFFs of DSC_5630.NEF from 0.19.0 and 0.20.0 at 2560 × 1707 with default settings. For each interior pixel, measure the absolute difference between encoded luma and its four axial neighbors’ mean. Group pixels by the peak-to-peak luma range in a 5 × 5 neighborhood of the clean resize. Luma weights are 0.2126, 0.7152 and 0.0722.

| Local luma range | Samples | Mean absolute detail, clean → sharpened, in 8-bit levels |
| --- | ---: | ---: |
| Below 1% | 896,672 | 0.18 → 0.38 |
| 3–10% | 1,565,785 | 0.84 → 1.28 |
| Above 50% | 7,927 | 8.10 → 8.15 |

The fine-detail group gained about 52% by this measure and the high-contrast group gained 0.65%. Small variations in smooth areas also grew, including possible noise. This is one photo and a local contrast measure. A direct Photoshop comparison would need matched resized inputs and actual Photoshop renders.

## Comparison checklist

- Start with the recorded radii at 1920 and 2560. Try those same output-pixel radii at 3840 as an experiment. There is no 3840 action in this set.
- Compare at 100% zoom on the final output grid. Use hair, fabric or foliage for fine texture, a dark silhouette against sky for halos, and flat shadow areas for noise. Compare texture contrast and the peak light and dark fringes independently.
- Compare the resized input, each group in isolation, the Surface Blur pair alone, the complete action and the proposed 50% global blend. Photoshop’s recorded parameters alone do not establish identical pixel behavior in another renderer.
- Check [CPU export](../../src/develop.cpp) and [Metal fit kernels](../../src/fit_kernel.h) on rotated crops and across strip boundaries. Select **Original size** for an unsharpened full-resolution export. Conversion-only DNG and scene TIFF skip sharpening at every size.

[All 63 recorded steps](../../build/research/web-sharpening/www-2560px.md) · [Decoded descriptors](../../build/research/web-sharpening/www-2560px.json)
