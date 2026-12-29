"""Offline release checks. These never open Keychain or contact GitHub."""
import base64
from datetime import datetime, timezone
from pathlib import Path
import sys
import tempfile
import unittest
from xml.etree import ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import update_feeds as updates


class UpdateFeeds(unittest.TestCase):
    def test_release(self):
        ns = '{' + updates.SPARKLE + '}'
        signature = base64.b64encode(bytes(range(64))).decode()
        for platform, suffix in [('windows', 'windows-x64-setup.exe'), ('macos', 'macos-arm64.dmg')]:
            xml = updates.feed(platform, '0.26.0', ['One & <two>'], signature, 1024, datetime.now(timezone.utc))
            channel = ET.fromstring(xml).find('channel')
            self.assertEqual(channel.findtext(ns + 'bundleIdentifier'), 'local.origin.v2')
            item = channel.find('item')
            self.assertEqual(item.findtext('description'), '<p>One &amp; &lt;two&gt;</p>')
            self.assertEqual(item.findtext(ns + 'version'), '0.26.0')
            asset = item.find('enclosure')
            self.assertEqual(asset.get(ns + 'edSignature'), signature)
            self.assertEqual(asset.get('url'), 'https://github.com/apushkarev/origin_v2/releases/'
                             'download/v0.26.0/Origin-0.26.0-' + suffix)
            self.assertEqual(asset.get('length'), '1024')
            self.assertEqual(asset.get(ns + 'os'), 'windows-x64' if platform == 'windows' else None)

    def test_invalid_metadata(self):
        for bad in ['v1.2.3', '1.2', '0.2.3-beta', '1.2.3/other', '1.2.03']:
            with self.assertRaises(ValueError):
                updates.version_tuple(bad)
        with self.assertRaises(ValueError):
            updates.feed('windows', '0.26.0', ['Test'], 'AAAA', 50, datetime.now(timezone.utc))
        with self.assertRaises(ValueError):
            updates.prepare('999.0.0', ['Rollback'])

    def test_modified_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'setup.exe'
            path.write_bytes(b'approved')
            digest = updates.sha256(path)
            (Path(tmp) / 'setup.exe.sha256').write_text(digest + '  setup.exe\n')
            self.assertEqual(updates.checked_digest(path), digest)
            path.write_bytes(b'modified')
            with self.assertRaises(ValueError):
                updates.checked_digest(path)

    def test_changed_films(self):
        def catalog(**entries):
            return dict(films=[dict(id=k, label=k.upper()) for k in entries],
                        prints=[dict(id='p', label='Paper')],
                        looks=[dict(film=k, media='p', resource_sha256=v) for k, v in entries.items()])
        old = catalog(a='original', b='old', c='same')
        new = catalog(d='new', c='same', a='modified')
        self.assertFalse(updates.film_notes(old, old))
        changes = updates.film_notes(old, new)
        self.assertIn('Added film combinations — D + Paper.', changes)
        self.assertIn('Removed film combinations — B + Paper.', changes)
        self.assertIn('Updated film combinations — A + Paper.', changes)
        self.assertNotIn('C + Paper', ' '.join(changes))


if __name__ == '__main__':
    unittest.main()
