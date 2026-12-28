import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile


SCRIPT = Path(__file__).resolve().parents[1] / "package-release.py"


class PackageReleaseTest(unittest.TestCase):
    def run_package(self, root, files):
        manifest = root / "artifacts.json"
        manifest.write_text(json.dumps({"files": files}))
        return subprocess.run(
            [sys.executable, str(SCRIPT), str(manifest), str(root / "apps.zip")],
            capture_output=True, text=True,
        )

    def test_packages_images_and_resources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            image = root / "app"
            image.write_bytes(b"\x7fELFapp")
            resource = root / "settings"
            resource.write_text("settings")
            result = self.run_package(root, {
                "System/app.elf": str(image), "System/PROGMAN.INI": str(resource),
            })
            self.assertEqual(result.returncode, 0, result.stderr)
            with ZipFile(root / "apps.zip") as archive:
                self.assertEqual(archive.read("System/app.elf"), b"\x7fELFapp")
                self.assertEqual(archive.read("System/PROGMAN.INI"), b"settings")

    def test_rejects_missing_or_invalid_entries(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            image = root / "app"
            image.write_bytes(b"not an ELF")
            for files, error in (
                ({"System/app.elf": str(image)}, "Not an ELF image"),
                ({"System/missing.txt": str(root / "missing")}, "Missing application artifact"),
                ({"System/../app": str(image)}, "Invalid application destination"),
            ):
                with self.subTest(error=error):
                    result = self.run_package(root, files)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(error, result.stderr)
                    self.assertFalse((root / "apps.zip").exists())


if __name__ == "__main__":
    unittest.main()
