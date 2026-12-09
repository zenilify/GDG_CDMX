#!/usr/bin/env python3
"""Gafetes DIY para organizadores de DevFest CDMX 2026 (con QR a la guía web).

uv run --with qrcode --with pillow --with reportlab python badges/make_badges.py [--url URL] [--csv archivo.csv]

Salida: badges/badges.pdf (carta, 4 por hoja, con líneas de corte), badges/png/*.png, badges/qr-guide.png
"""
import argparse, csv, io, pathlib, re, unicodedata

QR_URL = "https://zenilify.github.io/GDG_CDMX/web/"

import qrcode
from qrcode.constants import ERROR_CORRECT_M
from PIL import Image, ImageDraw, ImageFont
from reportlab.lib.pagesizes import letter
from reportlab.lib.units import cm
from reportlab.lib.utils import ImageReader
from reportlab.pdfgen import canvas

HERE = pathlib.Path(__file__).resolve().parent
PINK, AMBER, DARK = (0xEC, 0x48, 0x99), (0xF5, 0x9E, 0x0B), (0x0B, 0x0F, 0x14)
HEADER = "DevFest CDMX 2026"
CTA = "Escanéame: ¿a dónde voy?"
BW, BH = 9 * cm, 13 * cm  # tamaño del gafete
QS_CM = 5.6  # lado del QR


def qr_image(url, box=20):
    q = qrcode.QRCode(error_correction=ERROR_CORRECT_M, box_size=box, border=2)
    q.add_data(url); q.make(fit=True)
    return q.make_image(fill_color="black", back_color="white").convert("RGB")


def read_people(path):
    with open(path, newline="", encoding="utf-8-sig") as f:
        return [{"name": (r.get("name") or "").strip(), "role": (r.get("role") or "").strip()} for r in csv.DictReader(f)]


def fit(c, text, font, max_size, max_w):
    size = max_size
    while size > 10 and c.stringWidth(text, font, size) > max_w:
        size -= 1
    return size


def draw_badge(c, x, y, person, qr_reader):
    """Dibuja un gafete con esquina inferior izquierda en (x, y)."""
    m = 0.6 * cm
    # banda superior rosa + ranura para el lanyard
    c.setFillColorRGB(*[v / 255 for v in PINK]); c.rect(x, y + BH - 2.6 * cm, BW, 2.6 * cm, stroke=0, fill=1)
    c.setFillColorRGB(1, 1, 1); c.setStrokeColorRGB(0.2, 0.2, 0.2); c.setLineWidth(0.8); c.setDash(2, 2)
    c.roundRect(x + BW / 2 - 1.0 * cm, y + BH - 0.95 * cm, 2.0 * cm, 0.45 * cm, 0.22 * cm, stroke=1, fill=1)
    c.setDash()
    c.setFillColorRGB(1, 1, 1); c.setFont("Helvetica-Bold", 20)
    c.drawCentredString(x + BW / 2, y + BH - 1.9 * cm, HEADER)
    # nombre (o línea para escribir a mano)
    name, role = person["name"], person["role"]
    ny = y + BH - 3.8 * cm
    c.setFillColorRGB(*[v / 255 for v in DARK])
    if name:
        s = fit(c, name, "Helvetica-Bold", 30, BW - 2 * m)
        c.setFont("Helvetica-Bold", s); c.drawCentredString(x + BW / 2, ny, name)
    else:
        c.setStrokeColorRGB(0.35, 0.35, 0.35); c.setLineWidth(1); c.line(x + m, ny - 2, x + BW - m, ny - 2)
        c.setFont("Helvetica", 8); c.setFillColorRGB(0.45, 0.45, 0.45)
        c.drawCentredString(x + BW / 2, ny - 0.4 * cm, "nombre")
    # rol en ámbar
    if role:
        c.setFillColorRGB(*[v / 255 for v in AMBER])
        rw = c.stringWidth(role.upper(), "Helvetica-Bold", 13) + 0.8 * cm
        c.roundRect(x + (BW - rw) / 2, ny - 1.45 * cm, rw, 0.8 * cm, 0.4 * cm, stroke=0, fill=1)
        c.setFillColorRGB(*[v / 255 for v in DARK]); c.setFont("Helvetica-Bold", 13)
        c.drawCentredString(x + BW / 2, ny - 1.18 * cm, role.upper())
    # QR grande
    qs = QS_CM * cm
    c.drawImage(qr_reader, x + (BW - qs) / 2, y + 1.3 * cm, qs, qs)
    c.setFillColorRGB(*[v / 255 for v in DARK]); c.setFont("Helvetica-Bold", 13)
    c.drawCentredString(x + BW / 2, y + 0.75 * cm, CTA)
    c.setFont("Helvetica", 7); c.setFillColorRGB(0.4, 0.4, 0.4)
    c.drawCentredString(x + BW / 2, y + 0.35 * cm, "Guía del evento · Los Devins")


def cut_lines(c, xs, ys):
    c.setStrokeColorRGB(0.6, 0.6, 0.6); c.setLineWidth(0.4); c.setDash(4, 3)
    pw, ph = letter
    for x in xs: c.line(x, 0, x, ph)
    for y in ys: c.line(0, y, pw, y)
    c.setDash()


def make_pdf(people, qr_png, out):
    pw, ph = letter
    gx, gy = (pw - 2 * BW) / 2, (ph - 2 * BH) / 2  # márgenes para centrar la rejilla 2x2
    slots = [(gx, gy + BH), (gx + BW, gy + BH), (gx, gy), (gx + BW, gy)]
    qr_reader = ImageReader(qr_png)
    c = canvas.Canvas(str(out), pagesize=letter)
    c.setTitle(HEADER + " · gafetes")
    for i in range(0, len(people), 4):
        cut_lines(c, [gx, gx + BW, gx + 2 * BW], [gy, gy + BH, gy + 2 * BH])
        for (x, y), p in zip(slots, people[i:i + 4]):
            draw_badge(c, x, y, p, qr_reader)
        c.setFont("Helvetica", 7); c.setFillColorRGB(0.5, 0.5, 0.5)
        c.drawString(gx, 0.4 * cm, "Corta por las líneas punteadas. Perfora la ranura de arriba para el lanyard.")
        c.showPage()
    c.save()


def font(size, bold=True):
    for p in ["/System/Library/Fonts/Supplemental/Arial Bold.ttf" if bold else "/System/Library/Fonts/Supplemental/Arial.ttf",
              "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]:
        if pathlib.Path(p).exists():
            return ImageFont.truetype(p, size)
    return ImageFont.load_default(size)


def make_png(person, qr, out, dpi=300):
    px = lambda v_cm: int(round(v_cm / 2.54 * dpi))
    W, H = px(9), px(13)
    im = Image.new("RGB", (W, H), "white"); d = ImageDraw.Draw(im)
    d.rectangle([0, 0, W, px(2.6)], fill=PINK)
    d.rounded_rectangle([W // 2 - px(1), px(0.5), W // 2 + px(1), px(0.95)], radius=px(0.22), fill="white", outline=(60, 60, 60), width=2)
    d.text((W // 2, px(1.75)), HEADER, font=font(px(0.72)), fill="white", anchor="mm")
    ny = px(3.8)
    if person["name"]:
        s = px(1.05)
        while s > 20 and d.textlength(person["name"], font=font(s)) > W - 2 * px(0.6): s -= 4
        d.text((W // 2, ny), person["name"], font=font(s), fill=DARK, anchor="ms")
    else:
        d.line([px(0.6), ny, W - px(0.6), ny], fill=(90, 90, 90), width=3)
        d.text((W // 2, ny + px(0.4)), "nombre", font=font(px(0.3), False), fill=(110, 110, 110), anchor="mm")
    if person["role"]:
        r = person["role"].upper(); f = font(px(0.46))
        rw = d.textlength(r, font=f) + px(0.8)
        top = ny + px(0.65)
        d.rounded_rectangle([(W - rw) / 2, top, (W + rw) / 2, top + px(0.8)], radius=px(0.4), fill=AMBER)
        d.text((W // 2, top + px(0.4)), r, font=f, fill=DARK, anchor="mm")
    qs = px(QS_CM)
    im.paste(qr.resize((qs, qs), Image.NEAREST), ((W - qs) // 2, H - px(1.3) - qs))
    d.text((W // 2, H - px(0.85)), CTA, font=font(px(0.46)), fill=DARK, anchor="mm")
    d.text((W // 2, H - px(0.4)), "Guía del evento · Los Devins", font=font(px(0.25), False), fill=(100, 100, 100), anchor="mm")
    d.rectangle([0, 0, W - 1, H - 1], outline=(170, 170, 170), width=2)
    im.save(out, dpi=(dpi, dpi))


def make_poster_qr(url, out):
    qr = qr_image(url, box=40)
    W = qr.width; pad = 220
    im = Image.new("RGB", (W, W + pad), "white"); im.paste(qr, (0, 0))
    d = ImageDraw.Draw(im)
    d.text((W // 2, W + 60), CTA, font=font(90), fill=DARK, anchor="mm")
    d.text((W // 2, W + 160), HEADER + " · guía del evento", font=font(54, False), fill=PINK, anchor="mm")
    im.save(out)


def slug(s):
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode()
    return re.sub(r"[^a-z0-9]+", "-", s.lower()).strip("-") or "x"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--url", default=QR_URL, help=f"URL del QR (por defecto {QR_URL})")
    ap.add_argument("--csv", default=str(HERE / "organizers.csv"))
    a = ap.parse_args()
    people = read_people(a.csv)
    qr = qr_image(a.url)
    buf = io.BytesIO(); qr.save(buf, "PNG"); buf.seek(0)
    make_pdf(people, buf, HERE / "badges.pdf")
    pngdir = HERE / "png"; pngdir.mkdir(exist_ok=True)
    for old in pngdir.glob("*.png"): old.unlink()
    for i, p in enumerate(people, 1):
        make_png(p, qr, pngdir / f"{i:02d}-{slug(p['name'] or p['role'])}.png")
    make_poster_qr(a.url, HERE / "qr-guide.png")
    print(f"OK: {len(people)} gafetes -> badges.pdf, png/, qr-guide.png · QR = {a.url}")


if __name__ == "__main__":
    main()
