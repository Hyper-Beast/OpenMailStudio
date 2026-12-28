"""Windows-only QA helpers for a caller-supplied, offline Outlook WordEditor.

No Outlook startup, message lookup, link updates or disk writes. Only pass
metafiles returned directly by the editor, never EMF attachments. Requires
Pillow, NumPy and OpenCV in the local QA environment.
"""

import ctypes as c
import struct
from ctypes.wintypes import RECT
from dataclasses import dataclass

import cv2
import numpy as np
from PIL import Image


def _bind(name, result, *args):
    fn = getattr(_gdi, name)
    fn.restype = result
    fn.argtypes = args
    return fn


_gdi = c.WinDLL("gdi32", use_last_error=True)
_ptr, _int, _uint = c.c_void_p, c.c_int, c.c_uint
_open = _bind("SetEnhMetaFileBits", _ptr, _uint, c.c_char_p)
_close = _bind("DeleteEnhMetaFile", _int, _ptr)
_create_dc = _bind("CreateCompatibleDC", _ptr, _ptr)
_delete_dc = _bind("DeleteDC", _int, _ptr)
_select = _bind("SelectObject", _ptr, _ptr, _ptr)
_dib = _bind("CreateDIBSection", _ptr, _ptr, _ptr, _uint, c.POINTER(_ptr), _ptr, _uint)
_delete = _bind("DeleteObject", _int, _ptr)
_play = _bind("PlayEnhMetaFile", _int, _ptr, _ptr, c.POINTER(RECT))
_flush = _bind("GdiFlush", _int)


def _geometry(data):
    if not 88 <= len(data) <= 100_000_000 or data[40:44] != b" EMF":
        raise ValueError("Invalid WordEditor range")
    if struct.unpack_from("<I", data, 48)[0] != len(data):
        raise ValueError("Incomplete WordEditor range")
    left, top, right, bottom, x0, y0, x1, y1 = struct.unpack_from("<8i", data, 8)
    px, py, mmx, mmy = struct.unpack_from("<4i", data, 72)
    if min(px, py, mmx, mmy) <= 0 or right < left or bottom < top:
        raise ValueError("Invalid recording device or bounds")
    # rclFrame is in 0.01 mm, rclBounds is inclusive ink in device pixels.
    # The ink can extend outside the page. Expand the bitmap while keeping
    # the destination rectangle at the physical size of the recorded page.
    fw = round((x1 - x0) * px / (100 * mmx))
    fh = round((y1 - y0) * py / (100 * mmy))
    dx, dy = max(0, -left), max(0, -top)
    w, h = max(fw, right + 1) + dx, max(fh, bottom + 1) + dy
    if min(fw, fh) <= 0 or max(w, h) > 32_000 or w * h > 18_000_000:
        raise ValueError("Unsupported WordEditor range size")
    return w, h, RECT(dx, dy, dx + fw, dy + fh)


def render_range(word_range):
    data = bytes(word_range.EnhMetaFileBits)
    w, h, dest = _geometry(data)
    info = struct.pack("<IiiHH6I", 40, w, -h, 1, 32, 0, 0, 0, 0, 0, 0)
    bits = _ptr()
    doc = dc = bmp = old = None
    try:
        doc = _open(len(data), data)
        dc = _create_dc(None)
        if not dc or not doc:
            raise OSError("Cannot initialize metafile playback")
        bmp = _dib(dc, info, 0, c.byref(bits), None, 0)
        if not bmp or not bits.value:
            raise OSError("Cannot create reference bitmap")
        old = _select(dc, bmp)
        if not old or old == _ptr(-1).value:
            raise OSError("Cannot select reference bitmap")
        c.memset(bits, 255, w * h * 4)
        if not _play(dc, doc, c.byref(dest)) or not _flush():
            raise OSError("Cannot render WordEditor range")
        return Image.frombytes("RGB", (w, h), c.string_at(bits, w * h * 4), "raw", "BGRX")
    finally:
        if old and old != _ptr(-1).value:
            _select(dc, old)
        if bmp:
            _delete(bmp)
        if dc:
            _delete_dc(dc)
        if doc:
            _close(doc)


def picture_score(source, screenshot, width, height):
    """Normalized correlation at Word's display size, allowing edge rounding."""
    if min(width, height) < 10 or width > screenshot.width + 5 or height > screenshot.height + 5:
        return 0.0
    rgba = source.convert("RGBA")
    bg = Image.new("RGB", source.size, "white")
    bg.paste(rgba, mask=rgba.getchannel("A"))
    image = np.asarray(bg.convert("L"))
    scale = min(1, 540 / max(width, height))
    screen = np.asarray(screenshot.convert("L"))
    screen = cv2.resize(screen, None, fx=scale, fy=scale, interpolation=cv2.INTER_AREA)
    screen = cv2.GaussianBlur(screen, (3, 3), .7)
    best = 0.0
    for dx, dy in [(0, 0), (-1, 0), (0, -1), (-1, -1), (1, 0), (0, 1),
                   (1, 1), (-2, -2), (2, 2), (1, -1), (-1, 1)]:
        w, h = round(width * scale) + dx, round(height * scale) + dy
        if min(w, h) < 8:
            continue
        template = cv2.resize(image, (w, h), interpolation=cv2.INTER_AREA)
        template = cv2.GaussianBlur(template, (3, 3), .7)
        x, y = max(3, w // 18), max(3, h // 18)
        template = template[y:h-y, x:w-x]
        if min(template.shape) < 4 or np.std(template) < 4:
            continue
        if any(t > s for t, s in zip(template.shape, screen.shape)):
            continue
        scores = cv2.matchTemplate(screen, template, cv2.TM_CCOEFF_NORMED)
        best = max(best, cv2.minMaxLoc(scores)[1])
        if best > .94:
            break
    return best


@dataclass
class Reference:
    image: Image.Image
    start: int
    end: int
    score: float

    @property
    def picture_only(self):
        return self.end == self.start + 1


def capture_inline(document, shape, source, threshold=.68):
    """Find a verified reference for an already matched embedded image.

    Match CID and attachment bytes before calling. The attachment is used
    only for scoring. A miss means inconclusive, including animated frames.
    """
    if shape.Type not in (3, 4) or not 0 < threshold <= 1:
        raise ValueError("Expected a picture and a valid score threshold")
    pos, end = shape.Range.Start, document.Content.End
    if not 0 <= pos < end:
        raise ValueError("Picture outside document")
    width, height = round(shape.Width * 4 / 3), round(shape.Height * 4 / 3)
    seen = set()
    for before, after in [(180, 240), (80, 80), (50, 60), (12, 12), (0, 0)]:
        span = max(0, pos - before), min(end, pos + after + 1)
        if span in seen:
            continue
        seen.add(span)
        try:
            image = render_range(document.Range(*span))
        except (ValueError, OSError):
            continue
        score = picture_score(source, image, width, height)
        if score >= threshold:
            return Reference(image, *span, score)
    return None
