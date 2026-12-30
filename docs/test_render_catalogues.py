"""Run with: python3 -m unittest discover -s docs -p 'test_*.py'."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import render_catalogues as renderer


class OutputPathTests(unittest.TestCase):
    def test_all_catalogues_render_as_pdf(self):
        sources = renderer._catalogue_sources()
        self.assertEqual(len(sources), 4)
        self.assertEqual(
            {source.name for source in sources},
            {
                "Catalogue-Unicore-customer.md",
                "Catalogue-uBlox-customer.md",
                "Catalogue-Unicore-inside.md",
                "Catalogue-uBlox-inside.md",
            },
        )
        renderer.fonts()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            with patch.object(renderer, "ROOT", root):
                for source in sources:
                    with self.subTest(catalogue=source.name):
                        output = root / source.with_suffix(".pdf").name
                        renderer.render(source, output)
                        self.assertTrue(output.read_bytes().startswith(b"%PDF-"))

    def test_output_paths_stay_inside_docs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / "docs"
            root.mkdir()
            outside = Path(directory) / "docs-other"
            outside.mkdir()
            try:
                (root / "escape").symlink_to(outside, target_is_directory=True)
            except OSError as exc:
                if getattr(exc, "winerror", None) == 1314:
                    self.skipTest("Windows developer symlink privilege is unavailable")
                raise
            with patch.object(renderer, "ROOT", root):
                for value in ("docs", "preview"):
                    with self.subTest(allowed=value):
                        self.assertTrue(renderer._output_directory(value).is_relative_to(root))
                for value in ("..", "../docs-other", str(outside), "escape/nested", "."):
                    with self.subTest(rejected=value):
                        with self.assertRaises(ValueError):
                            renderer._output_directory(value)
                self.assertFalse((outside / "nested").exists())

                (root / "preview").symlink_to(outside, target_is_directory=True)
                with self.assertRaises(ValueError):
                    renderer._output_directory("preview")

    def test_render_rejects_output_file_symlink_before_reading_source(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / "docs"
            root.mkdir()
            outside = Path(directory) / "sentinel.pdf"
            outside.write_bytes(b"unchanged")
            try:
                (root / "catalogue.pdf").symlink_to(outside)
            except OSError as exc:
                if getattr(exc, "winerror", None) == 1314:
                    self.skipTest("Windows developer symlink privilege is unavailable")
                raise
            with patch.object(renderer, "ROOT", root):
                for output in (root / "catalogue.pdf", outside):
                    with self.subTest(output=output):
                        with self.assertRaises(ValueError):
                            renderer.render(root / "missing.md", output)
            self.assertEqual(outside.read_bytes(), b"unchanged")

    def test_image_paths_reject_traversal_and_symlinks(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / "docs"
            root.mkdir()
            try:
                (root / "image.png").symlink_to(Path(directory) / "outside.png")
            except OSError as exc:
                if getattr(exc, "winerror", None) == 1314:
                    self.skipTest("Windows developer symlink privilege is unavailable")
                raise
            for value in ("../outside.png", "image.png"):
                with self.subTest(value=value):
                    with self.assertRaises(ValueError):
                        renderer._resolve_asset(root, value)


if __name__ == "__main__":
    unittest.main()
