# Origin v2

  

[Download Origin](https://github.com/apushkarev/origin_v2/releases/latest) · [User manual](MANUAL.md) · [Build and verification](BUILD.md) · [Release packaging](BUILD.md#github-release-packages)

  

Origin is a Camera RAW developer based around utilizing camera spectral sensitivity curves. It also has built-in independent analog film+print spectral simulation Trichromate (not based on Spektrafilm)

The app accelerates previews and exports with Metal on macOS and Direct3D 12 on [Windows x64](BUILD.md#build-on-windows-x64), with CPU fallback. The camera’s spectral sensitivity functions (SSFs) determine the development profile for the selected light. Choose a Planckian temperature, D50, measured daylight, blue sky, fluorescent light or LED.

  
Click the Origin logo to [check for updates](MANUAL.md#updating-origin) or enable daily checks on macOS and installed Windows copies. 

  

## How it works

Conversion core computes conversion profile on the fly based on saved SSF curves for supported cameras

Ideas used to create and apply camera profiles:

-  **Neutral Null Mode B (NN-B) matrix** fits the camera’s response to reference colors and keeps neutral tones neutral.

- A **C² Polyharmonic Spline** models the remaining color error using 864 patches from the [CMP chart](https://www.cmp-color.fr/eng%20digital%20target.html) and 100 spectra from the [NIST skin reflectance dataset](https://catalog.data.gov/dataset/reference-data-set-of-human-skin-reflectance). This correction is stored in a **33³ JzAzBz LUT** for the selected camera and light.
- Profile is reused while image is edited and recomputed if different illuminant is selected

> **Choosing Scene light**

>

> In **Conversion Settings → Scene light**, choose the preset that best matches the light that illuminated your subject when you took the photo.

>

> For fluorescent or LED lighting, set white balance to **Follow source** and click through the presets in that group. Compare the previews by eye. Once you find the closest match, keep that preset and switch back to **As shot** or use **Pick** to sample a neutral area in the photo.

  

> **Profile EV** adjusts exposure in stops before Origin applies the camera profile, so it can affect both brightness and color rendering.
  

After conversion, adjust exposure, contrast, shadows, highlights, saturation and local detail in scene-referred color.

**Trichromate** simulates film and print combinations with a shaper and an Oklab LUT. This simulation is created to apply tone/color transformations based on a simulated optical print. It does not include grain/halation/bloom and other physics-motivated features of analog media apart from color/tone transforms.

  
## Output color spaces

| Output | Use |
| --- | --- |
| ACES AP1 / ACEScct | 16-bit TIFF (scene) for further grading |
| ACES AP1 / Linear | Open EXR with 32-bit floating-point channels and ZIP compression |
| sRGB | Standard web and SDR delivery |
| Display P3 | Wide-gamut SDR delivery |
| HDR PQ (macOS only) | ST 2084 at 1,000 nits, P3-D65 colors in a Rec. 2020 container, exported as JPEG XL or AVIF |

Both [scene formats](MANUAL.md#export) default to **Conversion only**. Choose **With corrections** to include the scene grade and film simulation. Both stop before OpenDRT. Linear DNG remains conversion-only XYZ D50.

## Supported cameras

Origin selects a profile from the file’s make and model. Click the filename to see the camera and active revision in **Photo info**. The [camera library](config/data/cameras/index.json) has 58 camera-specific profiles, two test profiles and two proxies.

### Studio profiles

These five profiles use SSFs estimated from studio chart photographs in SSF Works.

| Make | Models |
| --- | --- |
| Leica | M9 |
| Nikon | D3500, Z f |
| Olympus | Stylus 1, XZ-2 |

### RAW-to-ACES profiles

The following 51 models use measurements from the [rawtoaces-data repository](https://github.com/AcademySoftwareFoundation/rawtoaces-data). The library also keeps the [RAW-to-ACES Z f measurement](config/data/cameras/nikon-z-f/058941040e694281.ssf-camera.json) as an alternate. The [studio Z f profile](config/data/cameras/nikon-z-f/04622feb23ae8a67.ssf-camera.json) is active.

| Make | Models |
| --- | --- |
| Arashi Vision | Insta360 X5 |
| ARRI | D21 |
| Canon | Digital Rebel XTi (EOS 400D), EOS 100D, EOS 200D, EOS 200D II (250D), EOS 600D |
| Canon | EOS-1Ds Mark II, EOS-1Ds Mark III, EOS-1D X Mark II, EOS 5D, EOS 5D Mark II, EOS 5D Mark III, EOS 5D Mark IV, EOS 5DS |
| Canon | EOS M, EOS R, EOS R5, EOS R5 Mark II, EOS R6, EOS R6 Mark II, EOS R10, EOS RP, PowerShot S90 |
| Fujifilm | GFX 100, X-T3, X-T4 |
| Hasselblad | L1D-20c, L2D-20c |
| Nikon | D70, D200, D3300, D5100, D5300, D7000, D700, D800E, D810, D850 |
| Panasonic | DC-GX9 |
| Sony | DSC-RX100M4, ILCE-6400, ILCE-7CM2, ILCE-7M3, ILCE-7M4, ILCE-7RM2, ILCE-7RM3, ILCE-7RM4, ILCE-7SM2, ILCE-7SM3, ILCE-9 |

### Image Engineering measurements

| Make | Model | Measurement | Status |
| --- | --- | --- | --- |
| Nikon | [Z6](config/data/cameras/nikon-z6/23cf279869dbe6f8.ssf-camera.json) | [Camera Spectra](https://cameraspectra.alexmihai.org/cameras/nikon-z-6/) | Camera-specific |
| Sony | [α6300 (ILCE-6300)](config/data/cameras/sony-ilce-6300/01a7341a218b878e.ssf-camera.json) | [Camera Spectra](https://cameraspectra.alexmihai.org/cameras/sony-ilce-6300/) | Provisional, pending testing in more lighting conditions |

Both profiles use the April 2024 Image Engineering workbook. Origin uses the RGB sensitivities from 380 to 695 nm at 5 nm intervals. [Camera Spectra lists the upstream license as unknown](https://cameraspectra.alexmihai.org/about/). See the [source notes](licenses/Spectral-reference.txt).

### Test and proxy profiles

These four profiles copy the spectral sensitivities of another camera. Click the filename to see the source camera in **Photo info**.

| Camera | Type | Copied from | Color accuracy |
| --- | --- | --- | --- |
| [Nikon D3400](config/data/cameras/nikon-d3400/bf64ac5588ce8661.ssf-camera.json) | Test | [Nikon D3500](config/data/cameras/nikon-d3500/071a9708462b481a.ssf-camera.json) | Uncalibrated, for [highlight recovery tests](MANUAL.md#nikon-d3400-and-d5600-test-profiles) |
| [Nikon D5600](config/data/cameras/nikon-d5600/1385f8a1b93be06d.ssf-camera.json) | Test | [Nikon D3500](config/data/cameras/nikon-d3500/071a9708462b481a.ssf-camera.json) | Uncalibrated, for [highlight recovery tests](MANUAL.md#nikon-d3400-and-d5600-test-profiles) |
| [Nikon Z5 II](config/data/cameras/nikon-z5-ii/f7c7f35d7c5f15b5.ssf-camera.json) | Proxy | [Nikon Z f](config/data/cameras/nikon-z-f/04622feb23ae8a67.ssf-camera.json) | Provisional, pending a verified Z5 II measurement |
| [Nikon Z6 II](config/data/cameras/nikon-z6-ii/cce4f504ca81dd94.ssf-camera.json) | Proxy | [Nikon Z f](config/data/cameras/nikon-z-f/04622feb23ae8a67.ssf-camera.json) | Provisional, pending a verified Z6 II measurement |

**File support depends on the recording mode.** Origin reads compatible Bayer ARW, CR2, CR3, DNG, NEF, ORF, RAF and RW2 files and integer RGB Linear DNGs. X-T3 and X-T4 require camera RGB Linear DNGs. The D21 profile also needs a compatible DNG. Origin has no ARRIRAW reader. See [input requirements](MANUAL.md#camera-matching-and-file-formats).

## Acknowledgements and license

Origin’s own source code is licensed under the [GNU GPL v3.0 only](LICENSE) (`GPL-3.0-only`).

- [Jed Smith’s OpenDRT 1.1.0](https://github.com/jedypod/open-display-transform/tree/v1.1.0) provides the display transform. [GPL v3](licenses/OpenDRT-GPLv3.txt).
- [Sparkle](https://sparkle-project.org/) and [WinSparkle](https://winsparkle.org/) check GitHub Releases and verify update packages.
- [Qt](https://www.qt.io/development/open-source-lgpl-obligations) provides the user interface. [LibRaw](https://www.libraw.org/about) decodes the RAW samples. See [library licenses](BUILD.md#dependencies-and-licenses).

Third-party code, measurements, photographs and the separate Trichromate project retain their own terms. See [dependency and data notices](BUILD.md#dependencies-and-licenses) before distributing a build.

### Spectral reference data

SSF Works supplies the studio camera profiles and calibration workflow. Thanks to the [Colour Science](https://www.colour-science.org/) contributors for the Colour Python library, which SSF Works used to prepare the CIE reference tables and model daylight.

| Source | Use in Origin |
| --- | --- |
| [RAW-to-ACES camera data](https://github.com/AcademySoftwareFoundation/rawtoaces-data) | Camera sensitivities contributed by the Academy Software Foundation, wetadigital, scitech and Jonathon Irons. See the [Apache 2.0 license](licenses/RAW-to-ACES-data.txt). |
| [CMP Digital Target](https://www.cmp-color.fr/eng%20digital%20target.html) and [NIST skin reflectances](https://catalog.data.gov/dataset/reference-data-set-of-human-skin-reflectance) | 864 chart patches and 100 skin spectra for fitting the camera profile. |
| [CIE D50](https://cie.co.at/datatable/cie-standard-illuminant-d50) and [CIE 1931 2° observer](https://www.cie.co.at/datatable/cie-1931-colour-matching-functions-2-degree-observer) | Reference illuminant and color-matching functions for computing XYZ values from skin spectra. |
| CIE [fluorescent lamps](https://cie.co.at/datatable/relative-spectral-power-distributions-illuminants-representing-typical-fluorescent-lamps) and [LED lamps](https://www.cie.co.at/datatable/relative-spectral-power-distributions-illuminants-representing-typical-led-lamps) | 27 fluorescent and 9 LED spectra for Scene light. |
| [Daylight measurements by Morimoto et al.](https://zenodo.org/records/5217752) | Zenith, Sun, Clear shade and Overcast, resampled to 5 nm and normalized. [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). |
| [CIE daylight components](https://www.cie.co.at/datatable/components-relative-spectral-distribution-daylight) | The Blue sky preset models daylight at 12,000 K. |

Origin calculates Planckian spectra from the selected temperature using Planck’s law. See the [spectral reference credits](licenses/Spectral-reference.txt) for measurement and processing details.
