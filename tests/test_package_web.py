#!/usr/bin/env python3
"""tools/package_web.py: the browser build's packages (docs/web.md "The launcher")."""
import importlib.util
import pathlib
import plistlib
import struct
import tarfile
import tempfile
import unittest
import unittest.mock
import zipfile

TOOL = pathlib.Path(__file__).resolve().parent.parent / 'tools' / 'package_web.py'
spec = importlib.util.spec_from_file_location('hailstone_package_web', TOOL)
package_web = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_web)


class PackageTest(unittest.TestCase):
    def pack(self, platform):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        site = pathlib.Path(work.name) / 'web'
        site.mkdir()
        for name in package_web.PROGRAM:
            (site / name).write_text(name)
        with unittest.mock.patch.object(package_web, 'build_launcher', lambda system, machine, out: f'{system} {machine}'.encode()):
            return package_web.pack(platform, site, pathlib.Path(work.name))

    def test_the_folders(self):
        with tarfile.open(self.pack('linux-x64')) as archive:
            files = {entry.name.partition('/')[2]: entry for entry in archive}
        self.assertEqual(files['Hailstone'].mode, 0o755)
        self.assertEqual(files['README.txt'].mode, 0o644)
        for name in ('program/index.html', 'program/hailstone-client.wasm', 'ui/modern/ui.ini', 'fonts/Roboto-Regular.ttf',
                     'LICENSE.txt', 'licenses/go.txt', 'CHANGELOG.md'):
            self.assertIn(name, files)
        with zipfile.ZipFile(self.pack('windows-x64')) as archive:
            files = {name.partition('/')[2] for name in archive.namelist()}
        self.assertLessEqual({'Hailstone.exe', 'program/index.html', 'ui/modern/ui.ini'}, files)

    def test_the_macos_app(self):
        with zipfile.ZipFile(self.pack('macos')) as archive:
            entries = {entry.filename.partition('/')[2]: entry for entry in archive.infolist()}
            info = plistlib.loads(archive.read(entries['Hailstone.app/Contents/Info.plist']))
        program = entries['Hailstone.app/Contents/MacOS/' + info['CFBundleExecutable']]
        self.assertEqual(program.external_attr >> 16, 0o100755)
        self.assertIn('Hailstone.app/Contents/Resources/' + info['CFBundleIconFile'], entries)
        self.assertIn('Hailstone.app/Contents/Resources/program/index.html', entries)
        self.assertIn('ui/modern/ui.ini', entries)  # beside the app: how it knows its folder (findPlaces)

    def test_a_program_for_both_processors(self):
        parts = [('arm64', b'a' * 20000), ('amd64', b'x' * 5)]
        whole = package_web.universal(parts)
        magic, count = struct.unpack_from('>II', whole)
        self.assertEqual((magic, count), (0xCAFEBABE, 2))
        for i, (_, program) in enumerate(parts):
            _, _, at, size, align = struct.unpack_from('>IIIII', whole, 8 + 20 * i)
            self.assertEqual(at % (1 << align), 0)
            self.assertEqual(whole[at:at + size], program)


if __name__ == '__main__':
    unittest.main()
