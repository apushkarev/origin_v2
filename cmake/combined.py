"""Add neutral-aligned print highlights to Origin’s Trichromate look library."""
import hashlib
import json
from pathlib import Path

import numpy as np
from trichromate import deploy
from trichromate.gui.state import Session
from trichromate.pairs import pair_stem


def add_paper_tables(root: Path, library: Path):
    index = library / 'manifest.json'
    manifest = json.loads(index.read_text())
    for look in manifest['looks']:
        name = pair_stem(look['film'], look['media'])
        session = Session(root / 'configs' / (name + '.toml'))
        if session.lut_stale or session.print_highlights is None:
            raise ValueError(f'Missing print bake for {name}')
        paper = session.print_highlights
        # One extra packed_float3 array follows the cubic lookup in GPU
        # memory. Reuse the existing upload and lifetime of each look.
        data = np.zeros((1 + 33**3, 3), dtype='<f4')
        data[0, :2] = paper.start, paper.end
        data[1:, :2] = paper.grid.reshape(-1, 2)
        raw = data.tobytes()
        (library / (look['resource'] + '.paper')).write_bytes(raw)
        look['paper_sha256'] = hashlib.sha256(raw).hexdigest()
    manifest['version'] = 5
    manifest['paper_encoding'] = 'EV-aL-bL-33-v1'
    index.write_text(json.dumps(manifest, indent=2) + '\n')


def before_trims(*, metal):
    """Insert the same D50 operation in the CPU and Metal photo kernels."""
    scalar = 'float' if metal else 'double'
    literal = deploy._f if metal else lambda x: format(float(x), '.17g')
    size = 'gridSize' if metal else 'look.size'
    grid = 'grid' if metal else 'look.grid'

    def multiply(matrix, var):
        return ', '.join(' + '.join(f'{literal(c)}*{var}.{axis}' for c, axis in zip(row, 'xyz'))
                         for row in matrix)

    return f"""
    // Print colour is sampled from scene EV and the incoming Oklab
    // chromaticity. The scalar shaper gain cancels in a/L and b/L.
    const int paperOffset = {size}*{size}*{size};
    const {scalar} startEV = {grid}[paperOffset].x;
    const {scalar} endEV = {grid}[paperOffset].y;
    const {scalar} ev = _log2f(scene_y / 0.18f);
    if (color_strength > 0 && ev > startEV && oxyz.y > 1e-10f) {{
        const {scalar} l = _fmaxf(lightness, 1e-8f);
        const {scalar} e = _clampf(4*(ev-1), 0.f, 32.f);
        const {scalar} a = _clampf(32*(labA/l+.5f), 0.f, 32.f);
        const {scalar} b = _clampf(32*(labB/l+.625f), 0.f, 32.f);
        const int ie = e >= 32 ? 31 : int(e);
        const int ia = a >= 32 ? 31 : int(a);
        const int ib = b >= 32 ? 31 : int(b);
        const int ix = paperOffset + 1 + (ie*33 + ia)*33 + ib;
        {scalar} ca = 0, cb = 0;
        for (int i=0; i<2; ++i) for (int j=0; j<2; ++j) {{
            const int k = ix + 1089*i + 33*j;
            const {scalar} w = (i ? e-ie : 1-(e-ie))*(j ? a-ia : 1-(a-ia));
            ca += w*({grid}[k].x + (b-ib)*({grid}[k+1].x-{grid}[k].x));
            cb += w*({grid}[k].y + (b-ib)*({grid}[k+1].y-{grid}[k].y));
        }}
        const {scalar} t = _clampf((ev-startEV)/(endEV-startEV), 0.f, 1.f);
        const {scalar} w = t*t*(3-2*t)*_clampf(color_strength, 0.f, 1.f);
        float3 cone = make_float3({multiply(deploy.M_JAB_IN, 'oxyz')});
        cone = make_float3(signed_root(cone.x), signed_root(cone.y), signed_root(cone.z));
        float3 lab = make_float3({multiply(deploy.M_IAB, 'cone')});
        lab.y += w*(ca*lab.x-lab.y);
        lab.z += w*(cb*lab.x-lab.z);
        float3 root = make_float3({multiply(deploy.M_IAB_INV, 'lab')});
        cone = make_float3(root.x*root.x*root.x, root.y*root.y*root.y, root.z*root.z*root.z);
        float3 trial = make_float3({multiply(deploy.M_JAB_OUT, 'cone')});
        if (trial.y > 1e-10f) {{
            const {scalar} ratio = oxyz.y/trial.y;
            oxyz.x = _fmaxf(trial.x, 0.f)*ratio;
            oxyz.z = _fmaxf(trial.z, 0.f)*ratio;
        }}
    }}
"""
