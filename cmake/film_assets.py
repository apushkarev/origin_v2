"""Pack the same validated Oklab catalog used by the Resolve OFX."""
import json
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

from trichromate.gui.images import AP1_TO_XYZ_D50, XYZ_D50_TO_AP1

root, dest = map(Path, sys.argv[1:])
sys.path.insert(0, str(root / 'native/ofx'))
import export_look

export_look.export(root, dest, dest, include_metal=False)
manifest = json.loads((dest / 'manifest.json').read_text())
assert manifest['encoding'] == 'Oklab-D65-v1'
assert len(manifest['looks']) == len(manifest['films']) * len(manifest['prints'])
(dest / 'simulation.metal').write_text(export_look.metal_source(linear_xyz=True))

def matrix(m):
    return '{' + ','.join('{' + ','.join(map(repr, map(float, row))) + '}' for row in m) + '}'

(dest / 'film_matrices.inc').write_text(
    'constexpr Matrix ap1ToFilm = ' + matrix(AP1_TO_XYZ_D50) + ';\n'
    'constexpr Matrix filmToAP1 = ' + matrix(XYZ_D50_TO_AP1) + ';\n')
tree = ET.Element('RCC')
res = ET.SubElement(tree, 'qresource', prefix='/film')
for name in ['manifest.json', 'simulation.metal', *(r['resource'] for r in manifest['looks'])]:
    ET.SubElement(res, 'file').text = name
ET.ElementTree(tree).write(dest / 'catalog.qrc')
