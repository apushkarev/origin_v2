# Local shadows and highlights

[Open the offline comparison](../../build/research/shadows-highlights.html) to inspect four RAW photos, switch the matching rule, and test the mask width on a ramp. This is an offline experiment. Origin 0.3.0 keeps its existing shadows and highlights.

## Recommendation

Prototype a shadow amount and a highlight amount in EV. Give each a tonal width and radius, initially linked at 4 stops and 1% of the longer dimension. Keep the existing Blacks and Whites available as separate trims during evaluation. Estimate the correction on an edge-aware base in log₂ Y relative to 18% gray. Multiply the original linear AP1 by one exposure gain before OpenDRT. This protects channel ratios and preserves true black. The trial attenuates the correction from −6 to −10 EV, and reaches a constant gain above +4 EV. No fixed scene white is required.

I would compare Surface 1.10 against the guarded 0.55 EV guided filter first. Surface uses a local triangular weight with zero contribution at differences of 1.10 EV or more. Its response is an independent approximation motivated by Adobe’s [Shadows/Highlights controls](https://helpx.adobe.com/photoshop/desktop/repair-retouch/adjust-light-tone/adjust-shadow-and-highlight-detail.html) and [Surface Blur](https://helpx.adobe.com/sk/photoshop/using/filter-effects-reference.html). Adobe documents those operations separately.

The [self-guided filter](https://people.csail.mit.edu/kaiming/publications/eccv10guidedfilter.pdf) uses ε = 0.55² EV². The experimental guard lowers ε where local variance v is high, using ε / (1 + (v/ε)²). Both guided variants use box means. A smooth four-stop mask at ±0.8 EV has a minimum slope of 0.70 on a smooth ramp. Reducing the transition to one stop gives −0.20. A global slope check cannot guarantee local ordering near an edge.

| Trial | Fine contrast, matched | Largest edge error, EV | Error at a 4 EV edge | Reversals per million |
|---|---:|---:|---:|---:|
| Origin 0.3 | 83.8% | 0 | 0 | 0 |
| Global, four stops | 78.9% | 0 | 0 | 0 |
| Guided 0.55 | 91.5% | 0.095 | 0.068 | 1.1 |
| Surface 0.55 | 86.9% | 0.025 | 0 | 2.5 |
| Surface 1.10 | 92.0% | 0.049 | 0 | 8.1 |
| Guided 0.30 | 86.8% | 0.053 | 0.023 | 0 |
| Guided with guard | 89.8% | 0.079 | 0.004 | 0 |

Fine contrast measures the projected change of adjacent luminance differences between 0.02 and 0.20 stops, normalized to the Guided 0.55 mean absolute EV change for each photo. It includes noise. The other columns use the same peak amount of 0.8 EV. Edge error is the largest deviation from each flat side of 216 synthetic steps. Reversals count sign changes on adjacent pairs at least 0.02 stops apart between −6 and +4 EV. Zeros mean none observed in this set. The cameras, revisions, per-photo numbers and synthetic sweeps are in [metrics.json](metrics.json). The report links primary sources and explains the masks, ACEScc and ACEScct, and further tests.

## Reproduce locally

Build the optional target in an Origin build configured with `BUILD_TESTING=ON`. Use a new local output name for each run. The JSON contains private previews. Generated reports belong under the ignored build directory. The numbers in [the report](template.html) describe this run with the four source files in the order below. Keep those captions and conclusions in sync when changing the study set.

```sh
cmake --build build/dev --target tone_study --parallel 6
mkdir -p build/research
./build/dev/tone_study build/research/trials.json \
  "../ssf_works_v2/data/test_images/highlight restoration/P8221257.ORF" \
  "$HOME/Documents/_buffer/D3500_test/sel/DSC_5630.NEF" \
  "$HOME/Documents/_buffer/2026.07.30 KLD/sel/_7310009.ORF" \
  "$HOME/Documents/_buffer/D3500_test/sel/DSC_6010.NEF"
node research/shadows/report.mjs build/research/trials.json build/research/reproduced.html build/research/reproduced-metrics.json
```

[study.cpp](study.cpp) uses Origin’s decoder, profile lookup and OpenDRT directly. The Bayer preview averages 4 × 4 blocks. The comparison uses default input scale, As shot gains, Sun-50, no recovery, and no sidecars. Full-resolution cost, preview parity and perceptual preference remain open. The direct surface blur is a numerical reference and scales quadratically with radius.
