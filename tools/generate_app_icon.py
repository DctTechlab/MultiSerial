"""Generate the Windows and Qt application icon assets.

Pillow is only required to regenerate assets. Every icon size is rendered
independently so the small taskbar icons keep distinct connector contacts.
"""
from io import BytesIO
from pathlib import Path
from struct import pack
from PIL import Image, ImageDraw

OUTPUT = Path(__file__).resolve().parents[1] / "src" / "ui" / "assets"
SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)
TILE = "#125c79"
SOCKET = "#ffffff"
SUPERSAMPLE = 8


def render(size: int) -> Image.Image:
    # Coordinates are on a 16-unit grid. The contact holes are enlarged on
    # small icons to survive downsampling; the overall mark stays identical.
    unit = size * SUPERSAMPLE / 16
    canvas = Image.new("RGBA", (size * SUPERSAMPLE, size * SUPERSAMPLE), (0, 0, 0, 0))
    draw = ImageDraw.Draw(canvas)

    def box(coords):
        return tuple(round(value * unit) for value in coords)

    draw.rounded_rectangle(box((0.35, 0.35, 15.65, 15.65)),
                           radius=round(3.25 * unit), fill=TILE)
    # A D-shaped socket and short mounting flanges distinguish the connector
    # from a speech bubble even at taskbar size.
    draw.rounded_rectangle(box((1.9, 7.0, 14.1, 9.0)),
                           radius=round(0.5 * unit), fill=SOCKET)
    draw.polygon([tuple(round(v * unit) for v in pt) for pt in
                  ((3.0, 4.7), (13.0, 4.7), (12.0, 11.3), (4.0, 11.3))],
                 fill=SOCKET)
    radius = 0.72 if size <= 24 else 0.64
    for x in (5.0, 8.0, 11.0):
        draw.ellipse(box((x - radius, 8.0 - radius, x + radius, 8.0 + radius)), fill=TILE)
    return canvas.resize((size, size), Image.Resampling.LANCZOS)


def write_ico(images: dict[int, Image.Image], path: Path) -> None:
    # ICO images are encoded separately, preserving the size-specific geometry.
    payloads = []
    for size, image in images.items():
        data = BytesIO()
        image.save(data, format="PNG")
        payloads.append((size, data.getvalue()))
    offset = 6 + 16 * len(payloads)
    with path.open("wb") as ico:
        ico.write(pack("<HHH", 0, 1, len(payloads)))
        for size, data in payloads:
            dimension = size if size < 256 else 0
            ico.write(pack("<BBBBHHII", dimension, dimension, 0, 0, 1, 32, len(data), offset))
            offset += len(data)
        for _, data in payloads:
            ico.write(data)


if __name__ == "__main__":
    OUTPUT.mkdir(parents=True, exist_ok=True)
    images = {size: render(size) for size in SIZES}
    for size, image in images.items():
        image.save(OUTPUT / f"app-{size}.png")
    write_ico(images, OUTPUT / "app.ico")
