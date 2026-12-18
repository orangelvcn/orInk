"""Local PDF compositor. The input contains only the public board."""
import struct
import sys
from pathlib import Path

import pymupdf as pdf


def native_path(path):
    if sys.platform != "win32" or len(path) < 248 or path.startswith("\\\\?\\"):
        return path
    full = str(Path(path).absolute())
    return "\\\\?\\UNC\\" + full[2:] if full.startswith("\\\\") else "\\\\?\\" + full


def merge(overlay, layout, destination):
    """Optional preservation of the original text and vector background."""
    def read(fmt):
        fmt = "<" + fmt
        return struct.unpack(fmt, layout.read(struct.calcsize(fmt)))

    path = layout.read(2 * read("I")[0]).decode("utf-16le")
    count, = read("I")
    with pdf.open(native_path(path)) as source, pdf.open(overlay, filetype="pdf") as output:
        if len(output) != count:
            raise ValueError("overlay page count changed")
        for j, page in enumerate(output):
            index, width, orig, scale, n = read("iffdI")
            gaps = [read("ff") for _ in range(n)]
            if index < 0:
                continue
            ref = source[index]
            if ref.rotation:
                ref.remove_rotation()
            if abs(orig - width * ref.rect.height / ref.rect.width) > 2:
                raise ValueError("source size changed")
            offset = top = 0
            for end, gap in gaps + [(orig, 0)]:
                if end > top:
                    clip = pdf.Rect(0, top / orig * ref.rect.height, ref.rect.width,
                                    end / orig * ref.rect.height)
                    rect = pdf.Rect(0, (top + offset) * scale, width * scale, (end + offset) * scale)
                    page.show_pdf_page(rect, source, index, clip=clip, keep_proportion=False, overlay=False)
                top = end
                offset += gap
        output.save(destination, garbage=3, deflate=True)
    with pdf.open(destination, filetype="pdf") as check:
        if len(check) != count:
            raise ValueError("page count changed")


if __name__ == "__main__":
    with Path(sys.argv[2]).open("rb") as stream:
        merge(sys.argv[1], stream, sys.argv[3])
