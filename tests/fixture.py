"""Synthetic lecture with searchable text. No real lesson files."""
import sys
import pymupdf as pdf

if len(sys.argv) == 1:
    doc = pdf.open()
    page = doc.new_page(width=550, height=750)
    page.insert_text((35,55), "01    Plot the graph of y = x + 2.", fontsize=18)
    page.insert_text((35,455), "02    Find the slope of the line.", fontsize=18)
    page.draw_rect((60,500,100,540), fill=(0,0,1))
    page = doc.new_page(width=550, height=750)
    page.insert_text((35,55), "03    Check your work.", fontsize=18)
    doc.save("lecture.pdf")
    other = pdf.open()
    other.new_page(width=600, height=440).insert_text((20,30), "Replacement")
    other.save("different.pdf")
else:
    for k in [1, 2, 4]:
        dash = pdf.Pixmap(f"dash{k}.png")
        center = dash.height // 2
        thickness = sum(dash.pixel(80*k, y)[0]<128 for y in range(dash.height))
        assert thickness == k*10, (k, thickness)
        assert dash.pixel(105*k, center)[0] < 64
        assert dash.pixel(136*k, center)[0] > 240
        assert dash.pixel(170*k, center)[0] < 64
    print("[PASS] Rendered dashes have 10, 20 and 40 pixel thickness and proportional spacing")
    wide = pdf.open("wide.pdf")
    assert any(path["fill"] and len(path["items"])>=5 for path in wide[0].get_drawings())
    huge = pdf.open("huge-gap.pdf")
    assert len(huge)==1 and abs(huge[0].rect.height-14000)<1 and huge[0].rect.width>=3
    assert "Replacement" in huge[0].get_text()
    print("[PASS] Large gap page size and tapered pressure outline retained in PDF")
    public = pdf.Pixmap("public.png")
    assert 210 < public.width < 250 and public.height < 120
    large = pdf.Pixmap("large.png")
    assert (large.width, large.height) == (4400, 6800)
    print("[PASS] Public image excludes distant private strokes. 4x export is 4400 x 6800")
    assert pdf.Pixmap("chalk.png").pixel(1,1)[:3] == (16,61,54)
    assert pdf.Pixmap("print.png").pixel(1,1)[:3] == (255,255,255)
    print("[PASS] Chalkboard and white print export have distinct backgrounds")
    offline = pdf.open("offline.pdf")
    assert len(offline)==3 and not offline[0].get_text().strip() and offline[0].get_drawings()
    assert abs(offline[1].rect.width-550)<.01 and abs(offline[1].rect.height-750)<.01
    background = offline[0].get_pixmap()
    assert background.pixel(80,620)==(0,0,255) and background.pixel(80,520)==(255,255,255)
    assert background.pixel(250,300)==(255,255,255)
    assert all(abs(v-ref)<=3 for v,ref in zip(background.pixel(310,130),(227,175,143)))
    print("[PASS] Native fallback preserves vector paths, gap, blank sheet, private isolation and color")
    curve = pdf.open("curve.pdf")
    page = curve[0]
    assert page.get_drawings() and not page.get_images()
    actual = pdf.Pixmap("curve.png")
    scale = actual.width / page.rect.width
    vector = page.get_pixmap(matrix=pdf.Matrix(scale,scale),colorspace=pdf.csGRAY)
    reference = pdf.Pixmap(pdf.csGRAY, actual)
    w = min(vector.width,reference.width)
    h = min(vector.height,reference.height)
    def pixels(p):
        data=p.samples
        return b"".join(data[y*p.stride:y*p.stride+w*p.n:p.n] for y in range(h))
    ink1,ink2 = pixels(vector),pixels(reference)
    union = overlap = 0
    for v,r in zip(ink1,ink2):
        union += min(v,r)<190
        overlap += max(v,r)<190
    print(f"Self-crossing pressure path ink mask IoU at 4x: {overlap/union:.4%}")
    assert overlap / union > .975
    print("[PASS] Native self-crossing pressure path compared with Direct2D")
    doc = pdf.open("annotated.pdf")
    assert len(doc)==3
    assert abs(doc[1].rect.width-550)<.01 and abs(doc[1].rect.height-750)<.01
    print("[PASS] Inserted blank matches original 550 x 750 pt page")
    a=doc[0]
    assert "Plot the graph" in a.get_text() and "Find the slope" in a.get_text()
    assert "Check your work" in doc[2].get_text()
    assert abs(a.rect.height-850)<.5 and len(a.get_drawings())>2
    image=a.get_pixmap()
    sample = image.pixel(310, 130)
    print("50% alpha RGB on white:", sample)
    assert all(abs(v-ref)<=3 for v,ref in zip(sample, (227,175,143)))
    paths = a.get_drawings()
    assert any(abs((p["width"] or 0)-8)<.01 for p in paths)
    assert any(0.32 < (p.get("fill_opacity") or 0) < 0.35 for p in paths)
    print("[PASS] Premultiplied mixed color, pressure radius and chalk grain in output PDF")
    assert image.pixel(80,620)==(0,0,255)
    assert image.pixel(80,520)==(255,255,255)
    assert image.pixel(250,300)==(255,255,255)
    assert image.pixel(350,400)==(255,255,255)
    assert len(a.get_images()) and image.pixel(400,140)[1]>180
    print("[PASS] PDF page order, searchable text, gap, image, public ink and private ink isolation")
    for file in ["annotated.png","full.png","batch-1.png"]:
        raster=pdf.Pixmap(file)
        assert raster.width==1100 and raster.height==1700
        assert raster.pixel(160,1240)[:3]==(0,0,255)
        assert raster.pixel(500,600)[:3]==(255,255,255)
        assert raster.pixel(700,800)[:3]==(255,255,255)
    print("[PASS] Single-page, batch and restored PNG match source page geometry")
