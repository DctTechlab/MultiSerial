"""Regenerate high-DPI Qt style primitives. Pillow is only needed for this tool."""
from pathlib import Path
from PIL import Image, ImageDraw

output = Path(__file__).resolve().parents[1] / "src" / "ui" / "assets"
output.mkdir(parents=True, exist_ok=True)
for name, points, color in [
    ("chevron-down", [(6, 9), (12, 15), (18, 9)], "#607086"),
    ("chevron-up", [(6, 15), (12, 9), (18, 15)], "#607086"),
    ("chevron-down-disabled", [(6, 9), (12, 15), (18, 9)], "#8b97a8"),
    ("chevron-up-disabled", [(6, 15), (12, 9), (18, 15)], "#8b97a8"),
    ("chevron-down-dark", [(6, 9), (12, 15), (18, 9)], "#adb9c9"),
    ("chevron-up-dark", [(6, 15), (12, 9), (18, 15)], "#adb9c9"),
    ("chevron-down-dark-disabled", [(6, 9), (12, 15), (18, 9)], "#778899"),
    ("chevron-up-dark-disabled", [(6, 15), (12, 9), (18, 15)], "#778899"),
]:
    scale = 4
    image = Image.new("RGBA", (24 * scale, 24 * scale))
    draw = ImageDraw.Draw(image)
    draw.line([(x * scale, y * scale) for x, y in points], fill=color, width=2 * scale, joint="curve")
    for x, y in points:
        draw.ellipse(((x - 1) * scale, (y - 1) * scale, (x + 1) * scale, (y + 1) * scale), fill=color)
    image.save(output / f"{name}.png")

# The menus and checkboxes use the same 16 DIP tick, with separate ink for
# a light surface, a dark surface and a filled checkbox.
points = [(2.5, 8.0), (6.1, 11.7), (13.5, 4.2)]
for name, color in [("check", "#ffffff"), ("menu-check", "#334555"), ("menu-check-dark", "#d5e1eb")]:
    for density, suffix in [(1, ""), (2, "@2x")]:
        size = 16 * density
        scale = density * 8
        image = Image.new("RGBA", (16 * scale, 16 * scale))
        draw = ImageDraw.Draw(image)
        draw.line([(round(x * scale), round(y * scale)) for x, y in points],
                  fill=color, width=round(1.9 * scale), joint="curve")
        for x, y in points:
            draw.ellipse(((x - 0.95) * scale, (y - 0.95) * scale,
                          (x + 0.95) * scale, (y + 0.95) * scale), fill=color)
        image.resize((size, size), Image.Resampling.LANCZOS).save(output / f"{name}{suffix}.png")
