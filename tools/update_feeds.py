"""Prepare local GitHub release assets on the signing Mac. Never uploads files."""
import argparse
import base64
from datetime import datetime, timezone
from email.utils import format_datetime
import hashlib
from html import escape
import json
from pathlib import Path
import re
import subprocess
import tempfile
from xml.etree import ElementTree as ET
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/release'
APP = 'local.origin.v2'
RELEASES = 'https://github.com/apushkarev/origin_v2/releases'
SPARKLE = 'http://www.andymatuschak.org/xml-namespaces/sparkle'
ET.register_namespace('sparkle', SPARKLE)
PLATFORMS = {'macos': ('macos-arm64.dmg', '13.3'), 'windows': ('windows-x64-setup.exe', '10.0.17763')}
MANIFEST = 'Origin 2/resources/config/data/trichromate/manifest.json'


def version_tuple(version):
    if not re.fullmatch(r'(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}', version):
        raise ValueError(f'Expected major.minor.patch, got {version!r}')
    return tuple(map(int, version.split('.')))


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def checked_digest(package):
    digest = sha256(package)
    if package.with_name(package.name + '.sha256').read_text().split() != [digest, package.name]:
        raise ValueError(f'Package checksum mismatch for {package.name}')
    return digest


def film_pairs(manifest):
    films = {entry['id']: entry['label'] for entry in manifest['films']}
    paper = {entry['id']: entry['label'] for entry in manifest['prints']}
    return {(look['film'], look['media']):
            (look, f"{films[look['film']]} + {paper[look['media']]}")
            for look in manifest['looks']}


def film_notes(old, current):
    before, after = film_pairs(old), film_pairs(current)
    notes = []
    for action, ids, catalog in [
        ('Added', after.keys() - before.keys(), after),
        ('Updated', [k for k in before.keys() & after.keys() if before[k][0] != after[k][0]], after),
        ('Removed', before.keys() - after.keys(), before),
    ]:
        if ids:
            notes.append(action + ' film combinations — ' + ', '.join(sorted(catalog[k][1] for k in ids)) + '.')
    if notes:
        notes.insert(0, 'Existing edits using the changed film combinations may render differently.')
    return notes


def feed(platform, version, notes, signature, length, when):
    suffix, minimum = PLATFORMS[platform]
    version_tuple(version)
    if len(base64.b64decode(signature, validate=True)) != 64 or length <= 0:
        raise ValueError('Expected an Ed25519 signature and a nonempty package')
    ns = '{' + SPARKLE + '}'
    root = ET.Element('rss', version='2.0')
    channel = ET.SubElement(root, 'channel')
    ET.SubElement(channel, 'title').text = 'Origin 2'
    ET.SubElement(channel, 'link').text = RELEASES
    ET.SubElement(channel, 'description').text = 'Origin 2 stable releases'
    ET.SubElement(channel, ns + 'bundleIdentifier').text = APP
    item = ET.SubElement(channel, 'item')
    ET.SubElement(item, 'title').text = 'Origin ' + version
    ET.SubElement(item, 'pubDate').text = format_datetime(when)
    ET.SubElement(item, ns + 'version').text = version
    ET.SubElement(item, ns + 'shortVersionString').text = version
    ET.SubElement(item, ns + 'minimumSystemVersion').text = minimum
    # The clients display inline HTML. Escape the maintainer's plain text and
    # the film labels before the XML serializer encodes the description.
    ET.SubElement(item, 'description').text = ''.join(f'<p>{escape(p)}</p>' for p in notes)
    enclosure = ET.SubElement(item, 'enclosure', type='application/octet-stream', length=str(length),
                              url=f'{RELEASES}/download/v{version}/Origin-{version}-{suffix}')
    enclosure.set(ns + 'edSignature', signature)
    if platform == 'windows':
        enclosure.set(ns + 'os', 'windows-x64')
    ET.indent(root)
    return ET.tostring(root, encoding='utf-8', xml_declaration=True) + b'\n'


def run(tool, *args):
    return subprocess.check_output([tool, '--account', APP, *args], text=True).strip()


def prepare(previous, notes):
    source = (ROOT / 'CMakeLists.txt').read_text()
    version = re.search(r'project\(Origin VERSION (\S+)', source)[1]
    if version_tuple(previous) >= version_tuple(version):
        raise ValueError('Supply the last stable release, earlier than ' + version)
    if not notes:
        raise ValueError('Provide release notes as plain text')
    prefix = f'Origin-{version}-'
    packages = {os: OUT / (prefix + suffix) for os, (suffix, _) in PLATFORMS.items()}
    portable = OUT / (prefix + 'windows-x64-portable.zip')
    hashes = {p.name: checked_digest(p) for p in [*packages.values(), portable]}
    public = (ROOT / 'config/update-key.pub').read_text().strip()
    with ZipFile(OUT / f'Origin-{previous}-windows-x64-portable.zip') as old, ZipFile(portable) as new:
        if ('Origin 2/WinSparkle.dll' not in new.namelist() or
                public.encode() not in new.read('Origin 2/Origin 2.exe')):
            raise ValueError('Windows build must include WinSparkle and the matching public key')
        manifest = json.loads(new.read(MANIFEST))
        if manifest != json.loads((ROOT / 'build/macos-arm64/film/trichromate/manifest.json').read_bytes()):
            raise ValueError('Windows and Mac film libraries differ')
        notes = notes + film_notes(json.loads(old.read(MANIFEST)), manifest)
    sdk = re.search(r'set\(archive (Sparkle-[\d.]+)\.tar\.xz\)', (ROOT / 'cmake/UpdateSDK.cmake').read_text())[1]
    tools = ROOT / 'build/deps' / sdk / 'bin'
    if run(tools / 'generate_keys', '-p') != public:
        raise ValueError('Origin signing identity does not match config/update-key.pub')
    sign = tools / 'sign_update'
    when = datetime.now(timezone.utc)
    with tempfile.TemporaryDirectory(dir=OUT) as work:
        work = Path(work)
        for platform, package in packages.items():
            signature = run(sign, '-p', package)
            run(sign, '--verify', package, signature)
            target = work / (platform + '.xml')
            target.write_bytes(feed(platform, version, notes, signature, package.stat().st_size, when))
            if platform == 'macos':
                run(sign, target)  # Embeds Sparkle's signature in the feed itself.
                run(sign, '--verify', target)
            hashes[target.name] = sha256(target)
        sums = work / (prefix + 'SHA256SUMS.txt')
        sums.write_text(''.join(f'{digest}  {name}\n' for name, digest in sorted(hashes.items())))
        for name in ['macos.xml', 'windows.xml', sums.name]:
            (work / name).replace(OUT / name)
    print('\n'.join(notes))
    print(f'Prepared {OUT} for v{version}. Review the three packages, both feeds and {sums.name}.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', required=True, help='Previous stable version with its portable ZIP in build/release')
    parser.add_argument('--notes', required=True, type=Path, help='Plain text, one paragraph per line')
    args = parser.parse_args()
    prepare(args.previous, [line.strip() for line in args.notes.read_text(encoding='utf-8').splitlines() if line.strip()])
