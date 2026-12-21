#!/usr/bin/env python3
"""Writes a small 2-page PDF (page 1 portrait, page 2 landscape; big black text and a black corner square) with no libraries."""
import sys

def build(path):
    objs = []
    def add(body): objs.append(body); return len(objs)
    cat = add(None); pages = add(None)
    font = add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold >>")
    def page(w, h, text, size):
        # text in the middle, and a small black square in the bottom-left corner of the page
        content = "BT /F1 %d Tf 40 %d Td (%s) Tj ET 0 0 0 rg 0 0 20 20 re f" % (size, h // 2, text)
        c = add("<< /Length %d >>\nstream\n%s\nendstream" % (len(content), content))
        return add("<< /Type /Page /Parent %d 0 R /MediaBox [0 0 %d %d] /Resources << /Font << /F1 %d 0 R >> >> /Contents %d 0 R >>" % (pages, w, h, font, c))
    p1 = page(400, 600, "HELLO", 90)
    p2 = page(800, 450, "SLIDE TWO", 90)
    objs[cat - 1] = "<< /Type /Catalog /Pages %d 0 R >>" % pages
    objs[pages - 1] = "<< /Type /Pages /Kids [%d 0 R %d 0 R] /Count 2 >>" % (p1, p2)
    out = bytearray(b"%PDF-1.4\n")
    offsets = []
    for i, body in enumerate(objs, 1):
        offsets.append(len(out))
        out += ("%d 0 obj\n%s\nendobj\n" % (i, body)).encode("latin-1")
    xref = len(out)
    out += ("xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)).encode()
    for o in offsets:
        out += ("%010d 00000 n \n" % o).encode()
    out += ("trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, cat, xref)).encode()
    open(path, "wb").write(out)

build(sys.argv[1] if len(sys.argv) > 1 else "test.pdf")
