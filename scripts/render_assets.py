# Renders the icon assets. The .ico ships in-repo, so in CI this is a no-op;
# when an asset is missing it regenerates: cairosvg renders the SVG when
# available, the committed 512px PNG is the fallback source, and Pillow does
# every resize and the multi-size .ico on any platform.
import os

from PIL import Image

if os.path.exists('assets/wish.ico') and os.path.exists('assets/wish-logo.png'):
    print('assets present, skipping render')
    raise SystemExit(0)

if not os.path.exists('assets/wish-logo.png'):
    try:
        import cairosvg
    except ImportError:
        raise SystemExit('assets/wish-logo.png missing and cairosvg unavailable to render it')
    svg = open('assets/wish-logo.svg', 'rb').read()
    cairosvg.svg2png(bytestring=svg, write_to='assets/wish-logo.png',
                     output_width=512, output_height=512)

img = Image.open('assets/wish-logo.png').convert('RGBA')
img.resize((256, 256), Image.LANCZOS).save('assets/wish-logo-256.png')
img.resize((128, 128), Image.LANCZOS).save('assets/wish-logo-128.png')
img.resize((64, 64), Image.LANCZOS).save('assets/wish-logo-64.png')
img.resize((32, 32), Image.LANCZOS).save('assets/wish-logo-32.png')
img.resize((16, 16), Image.LANCZOS).save('assets/wish-logo-16.png')
img.save('assets/wish.ico', sizes=[(16, 16), (32, 32), (64, 64), (128, 128), (256, 256)])
print('assets rendered')
