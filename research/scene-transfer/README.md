# Scene controls and transfer functions

[Open the local comparison](../../build/research/scene-transfer/index.html) · [Read the measurements](../../build/research/scene-transfer/measurements.json)

## Recommendation

Keep a scene-linear AP1 image between stages. An edit can use a nonlinear coordinate system locally and still return linear AP1. The strongest reason to add ACEScct is the shared curve editing experience with Trichromate. Origin already spaces its two scene editors in log₂ stops. On their current grid middle gray is at 66.7% of the width, compared with 41.4% for ACEScct and 33.6% for DaVinci Intermediate (DI).

On the four saved Origin knots from _A170200, matching physical stops and holding the spline rules constant gave middle-gray lifts of +0.793, +0.792 and +0.796 EV respectively. Coordinates alone can make it hard to reproduce the same edit by eye. The earlier Trichromate example also used different control points, white adaptation and endpoint slopes.

| Operation | Existing math | Recommendation |
| --- | --- | --- |
| Post-conversion CAT | Linear AP1 matrix after camera development | Apply it once before scene grading and film. |
| Exposure | Multiply RGB by 2 raised to the EV value | Keep exact gain. A constant ACEScct or DI offset calibrated at gray raises black and overexposes deep shadows. |
| RGB contrast | Log₂ of each channel magnitude relative to the pivot, with a bounded stop offset | Keep signed ratios. A direct encoded offset turned 1.01% of all channel samples from positive to negative on _A210807 at +25 in ACEScct. |
| Y contrast | Linear AP1 luminance, then a shared gain derived in stops | Keep the current pivot and common gain. Computing Y from encoded RGB would change the luminance measure. |
| Shadows and Highlights | Guarded guided base in log₂ Y after contrast, masks and gains in EV | Keep 0.55 EV edge sensitivity and the −10 to −6 EV black guard. A code-based guide compresses dark edge distances. |
| Frequency | Multiscale log₂ Y residuals | Keep the current guide. No frequency trial was included in the numerical comparison. |
| Additive saturation | Scale distance from linear Y | Keep Y fixed. At +50 on _A210807 the encoded alternatives shifted Y by 4.74% in ACEScct and 4.56% in DI at the 95th percentile. |
| Subtractive saturation | Power of the ratio to peak for positive strength, peak blend for negative | Keep this density behavior. Only positive strength was varied here. |
| Pre-simulation and final Scene curves | Master then individual RGB curves on a −8 to +4 EV axis | Prototype an ACEScct grid and histogram first. For exact parity also match Trichromate’s endpoint rules. Keep manual Display curves in display code values. |

The recommendation concerns the behavior of Origin's tools. The DI trials use only the [published transfer function](https://documents.blackmagicdesign.com/InformationNotes/DaVinci_Resolve_17_Wide_Gamut_Intermediate.pdf?_v=1607414410000#page=4) on the same AP1 primaries. The [ACEScct specification](https://docs.acescentral.com/encodings/acescct/) defines the log segment and the toe. The study does not reproduce Resolve’s grading operators.

## Experiment design

Two freshly developed Olympus Stylus 1 frames use as-shot WB, Sun-50, Conservative recovery, the camera crop and zero profile and scene EV. The older _A210807-origin.tif already had film baked in, so both starting TIFFs were exported from the ORFs. The ungraded _A170200 export matched the existing scene TIFF in every 16-bit RGB code. Film and the creative grade stay off during the single-control experiments.

[study.py](study.py) uses Trichromate’s scene reader, OpenDRT and the adjacent Python environment. It models [scene tone](../../src/scene.cpp), [local masks](../../src/localtone.cpp) and the [curve slopes](../../src/processing.cpp) numerically. Each trial isolates one edit and holds the primaries, white, scene exposure and display transform fixed. The contrast tangent and guide scale match at middle gray. The exposure offset maps 18% to 36%. The Y calculation stays linear. Color differences quantify a change in appearance. They cannot establish a preferred rendering.

Run from the Origin project root. Use a fresh directory for the TIFF exports.

    out=build/research/repeat
    mkdir -p "$out"
    bin="build/Origin 2.app/Contents/MacOS/Origin 2"
    photos="$HOME/Documents/_profile_works/_test_pics/OS1/src"
    for id in _A170200 _A210807; do
      "$bin" --acescct --no-zip --wb shot --lamp Sun-50 --recovery Conservative --export "$out/$id.tif" "$photos/$id.ORF"
    done
    PYTHONPATH=../trichromate_dev_v2/src ../trichromate_dev_v2/venv/bin/python research/scene-transfer/study.py "$out/_A170200.tif" "$out/_A210807.tif" "$out/report"

The optional native order comparison is separate. The local report includes the original 0.11.0 and 0.12.0 Metal previews of the same saved _A170200.ORF edit. Each used RawPhoto::renderFit at 1322 × 992. Full-size, 16-bit sRGB TIFFs came from RawPhoto::exportImage. To include these extra checks, pass --native with a folder containing old0.png and new0.png for the saved edit, the same names with 1 for CAT reset and 2 for film disabled, and old.tif, new.tif and new-cpu.tif. No personal photos are tracked.

## Next experiment

After recording 0.12.0 as the reference, use a short-lived branch for an optional ACEScct curve editor. Handle both curve axes, histograms, clipping and signed values consistently on CPU and Metal. Preserve EV as the default for unversioned curve records and store the chosen mode per curve set. Test matched input knots before comparing edits made by hand. Keep the rest of the scene pipeline fixed.
