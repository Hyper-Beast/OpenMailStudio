"""Synthetic tests for the optional Windows Outlook QA helper."""
import struct
import unittest
from types import SimpleNamespace
from unittest.mock import patch

import numpy as np
from PIL import Image

import outlook_reference as ref


def header(left=0, right=804):
    data = bytearray(88)
    data[40:44] = b" EMF"
    struct.pack_into("<I", data, 48, len(data))
    struct.pack_into("<8i", data, 8, left, 0, right, 743, 0, 0, 15810, 20391)
    struct.pack_into("<4i", data, 72, 1920, 1080, 527, 296)
    return data


class OutlookReferenceTest(unittest.TestCase):
    def test_ink_overhang_does_not_stretch_the_page(self):
        w, h, rect = ref._geometry(header())
        self.assertEqual((w, h), (805, 744))
        self.assertEqual((rect.left, rect.right), (0, 576))

    def test_negative_origin_preserves_both_edges(self):
        w, h, rect = ref._geometry(header(-9, 794))
        self.assertEqual((w, h), (804, 744))
        self.assertEqual((rect.left, rect.right), (9, 585))

    def test_invalid_ranges_do_not_allocate_a_bitmap(self):
        for data in (b"", header()[:-1], header(right=100_000)):
            with self.assertRaises(ValueError):
                ref._geometry(data)

    def test_retry_returns_actual_capture_and_keeps_context(self):
        source = Image.fromarray(np.random.default_rng(9).integers(0, 256, (80, 120), dtype="uint8"))
        missing = Image.new("RGB", (360, 240), "white")
        found = missing.copy()
        found.paste(source, (80, 120))
        doc = SimpleNamespace(Content=SimpleNamespace(End=500), Range=lambda a, b: (a, b))
        shape = SimpleNamespace(Type=4, Range=SimpleNamespace(Start=200), Width=90, Height=60)
        with patch.object(ref, "render_range", side_effect=[missing, found]):
            result = ref.capture_inline(doc, shape, source)
        self.assertIs(result.image, found)
        self.assertEqual((result.start, result.end), (120, 281))
        self.assertFalse(result.picture_only)
        self.assertGreater(result.score, .95)
        with patch.object(ref, "render_range", return_value=missing):
            self.assertIsNone(ref.capture_inline(doc, shape, source))

    def test_flat_picture_cannot_verify_a_reference(self):
        plain = Image.new("RGB", (100, 100), "white")
        self.assertEqual(ref.picture_score(plain, plain, 100, 100), 0)


if __name__ == "__main__":
    unittest.main()
