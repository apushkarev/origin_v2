"""Isolate transfer functions in Origin's scene tools on two AP1/ACEScct TIFFs."""
import argparse
import json
import shutil
from pathlib import Path

import colour
import numpy as np
import tifffile
from PIL import Image, ImageCms
from scipy.ndimage import uniform_filter
from scipy.interpolate import CubicHermiteSpline, PchipInterpolator

from trichromate.gui import images

GRAY = .18
Y = np.array([.2722287168, .6740817658, .0536895174])
CCT = 'cct'
DI = 'di'
CURRENT = 'origin'
SPACES = (CURRENT, CCT, DI)
# The saved Origin pre-curve on _A170200, expressed in stops for all trials.
POINTS = np.array([[-8, -8], [-2.2296130952380953, -3.6735321969696972],
                   [.12589285714285658, .9554924242424239], [4, 4]])
PROFILE = ImageCms.ImageCmsProfile(ImageCms.createProfile('sRGB')).tobytes()


def encode(x, space):
    x = np.asarray(x, dtype=np.float64)
    if space == CURRENT:
        return np.log2(np.maximum(x / GRAY, 2. ** -20))
    if space == CCT:
        return images.lin_to_acescct(x)
    return np.where(x <= .00262409, 10.44426855 * x,
                    (np.log2(np.maximum(1e-12, x + .0075)) + 7) * .07329248)


def decode(x, space):
    if space == CURRENT:
        return GRAY * np.exp2(x)
    if space == CCT:
        return images.acescct_to_lin(x)
    return np.where(x <= .02740668, x / 10.44426855,
                    np.exp2(x / .07329248 - 7) - .0075)


# Code units per stop at the pivot, for matching a local slope or threshold.
STEP = {CURRENT: 1., CCT: 1. / 17.52, DI: .07329248 * GRAY / (GRAY + .0075)}


def axis(x, space):
    return (encode(x, space) - encode(GRAY, space)) / STEP[space]


def exposure(x, space):
    if space == CURRENT:
        return 2 * x
    return decode(encode(x, space) + (encode(2 * GRAY, space) - encode(GRAY, space)), space)


def contrast(x, space):
    # Match the Origin contrast pivot, tangent and four-stop roll-off.
    d = axis(np.abs(x) if space == CURRENT else x, space)
    shift = 4 * (2 ** .25 - 1) * np.tanh(d / 4)
    if space == CURRENT:
        return x * np.exp2(shift)
    return decode(encode(x, space) + STEP[space] * shift, space)


def y_contrast(rgb, space):
    y = (rgb @ Y)[..., None]
    target = contrast(y, space)
    return rgb * np.divide(target, y, out=np.ones_like(y), where=y > 0)


def smooth(x):
    v = np.clip(x, 0., 1.)
    return v * v * (3 - 2 * v)


def local(rgb, space, shadows):
    """Port the guarded filter in localtone.cpp. Vary only the guide and width units."""
    y = rgb @ Y
    ev = encode(y, CURRENT)
    guide = axis(y, space)
    radius = round(.01 * max(y.shape))
    def box(x):
        return uniform_filter(x, 2 * radius + 1, mode='nearest')
    m = box(guide)
    var = np.maximum(0., box(guide * guide) - m * m)
    eps = .55 ** 2
    slope = var / (var + eps / (1 + (var / eps) ** 2))
    base = box(slope) * guide + box((1 - slope) * m)
    sign = 1 if shadows else -1
    delta = sign * 1.25 * smooth(-sign * base / 4.) * smooth((ev + 10) / 4.)
    return rgb * np.exp2(delta[..., None])


def saturation(rgb, space, subtract):
    peak = rgb.max(axis=-1, keepdims=True)
    if space == CURRENT:
        if subtract:
            return np.where(rgb > 0, rgb * np.sqrt(np.maximum(0, rgb) / np.maximum(peak, 1e-12)), rgb)
        return np.where(peak > 0, rgb + .5 * (rgb - (rgb @ Y)[..., None]), rgb)
    v = encode(rgb, space)
    center = v.max(axis=-1, keepdims=True) if subtract else (v @ Y)[..., None]
    out = decode(v + .5 * (v - center), space)
    return np.where((rgb if subtract else peak) > 0, out, rgb)


def scene_curve(rgb, space):
    # Use the same physical points and the same slope convention as curveSlopes.
    x, y = encode(GRAY * np.exp2(POINTS.T), space)
    slopes = PchipInterpolator(x, y).derivative()(x)
    slopes[[0, -1]] = (np.diff(y) / np.diff(x))[[0, -1]]
    spline = CubicHermiteSpline(x, y, slopes)
    u = encode(rgb, space)
    mapped = decode(spline(np.clip(u, x[0], x[-1])), space)
    return np.where((u > x[0]) & (u < x[-1]), mapped, rgb)


CASES = {
    'curve': scene_curve,
    'rgb': contrast,
    'luma': y_contrast,
    'exposure': exposure,
    'shadows': lambda rgb, s: local(rgb, s, True),
    'highlights': lambda rgb, s: local(rgb, s, False),
    'add': lambda rgb, s: saturation(rgb, s, False),
    'sub': lambda rgb, s: saturation(rgb, s, True),
}


def display(rgb):
    xyz = rgb @ (images._CAT_D50_D65 @ images.AP1_TO_XYZ_D50).T
    linear = images.opendrt.transform(xyz, 'rec1886', encode=False)
    return np.clip(images.pipeline.encode_srgb(linear), 0., 1.)


def lab(srgb):
    # Fixed one-in-four sampling in each dimension, before display quantization.
    return colour.XYZ_to_Lab(colour.sRGB_to_XYZ(srgb[::4, ::4]))


def analyze(src, stem, out):
    data = images.load_image(src, max_w=1000) @ images.XYZ_D50_TO_AP1.T
    raw_y = data @ Y
    ev = encode(raw_y, CURRENT)
    stats = {'size': list(data.shape[:2][::-1]), 'ev': np.percentile(ev, [1, 50, 99]).tolist(),
             'toe': 100 * np.mean(data <= .0078125)}
    for name, calc in CASES.items():
        result = stats[name] = {}
        for space in SPACES:
            trial = calc(data, space)
            assert np.isfinite(trial).all()
            shown = display(trial)
            color = lab(shown)
            im = Image.fromarray(np.rint(255 * shown).astype(np.uint8))
            im.save(out / f'{stem}-{name}-{space}.png', icc_profile=PROFILE)
            y = trial @ Y
            if space == CURRENT:
                ref, base = color, y
            else:
                de = colour.delta_E(ref, color, method='CIE 2000')
                result[space] = {
                    'mean': float(de.mean()), 'p95': float(np.percentile(de, 95)),
                    'y': float(np.percentile(np.abs(y - base) / np.maximum(base, 1e-6), 95) * 100),
                    'negative': float(np.mean(trial < 0) * 100),
                }
            if name == 'add':
                result[space + 'Drift'] = float(np.percentile(abs(y / raw_y - 1), 95) * 100)
            if name in ('rgb', 'luma', 'curve'):
                result[space + 'Below'] = float(np.mean((data > 0) & (trial < 0)) * 100)
        print(stem, name, *(round(result[s]['p95'], 3) for s in (CCT, DI)), flush=True)
    return stats


def ramp():
    table = {}
    for space in SPACES:
        x = GRAY * np.exp2(np.array([-6., -3., 0., 3.]))
        np.testing.assert_allclose(decode(encode(x, space), space), x, atol=1e-8)
        np.testing.assert_allclose(scene_curve(GRAY * np.exp2(POINTS[:, 0]), space),
                                   GRAY * np.exp2(POINTS[:, 1]), atol=1e-8)
        table[space] = {
            'positions': ((encode(x, space) + 8) / 12 if space == CURRENT else encode(x, space)).tolist(),
            'stops': np.log2(exposure(x, space) / x).tolist(),
            'black': float(exposure(0., space)),
            'threshold': (axis(x * 2 ** .55, space) - axis(x, space)).tolist(),
            'curve': np.log2(scene_curve(x, space) / GRAY).tolist(),
            'contrast': contrast(x, space).tolist(),
        }
    return table


def order(folder, out):
    def preview(prefix, index):
        return np.array(Image.open(folder / f'{prefix}{index}.png').convert('RGB'), dtype=np.int16)
    for index in (1, 2):
        np.testing.assert_array_equal(preview('old', index), preview('new', index))
    for prefix in ('old', 'new'):
        shutil.copyfile(folder / f'{prefix}0.png', out / f'{prefix}.png')
    baseline = tifffile.imread(folder / 'new.tif').astype(np.int32)
    cpu = abs(baseline - tifffile.imread(folder / 'new-cpu.tif'))
    change = abs(baseline - tifffile.imread(folder / 'old.tif'))
    return dict(peak=int(cpu.max()), mean=float(cpu.mean()), difference=float(change.mean() / 257),
                size=list(baseline.shape[:2][::-1]))


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('mountain', type=Path)
    p.add_argument('second', type=Path)
    p.add_argument('out', type=Path)
    p.add_argument('--native', type=Path, help='Directory with before/after renderer outputs')
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    results = {'ramp': ramp(), 'knots': POINTS.tolist()}
    if args.native:
        results['order'] = order(args.native, args.out)
    for key in ('mountain', 'second'):
        results[key] = analyze(getattr(args, key), key, args.out)
    payload = json.dumps(results, indent=2, allow_nan=False)
    (args.out / 'measurements.json').write_text(payload + '\n')
    html = Path(__file__).with_name('viewer.html').read_text()
    (args.out / 'index.html').write_text(html.replace('__MEASUREMENTS__', payload))
