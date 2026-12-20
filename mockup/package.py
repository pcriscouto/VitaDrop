"""Bundle the prototype for offline viewing. Run with python3 mockup/package.py."""
from pathlib import Path

root = Path(__file__).resolve().parent
def read(name):
    return (root / name).read_text(encoding="utf-8")

page = read("index.html").replace('<link rel="stylesheet" href="style.css">', '<style>\n' + read('style.css') + '</style>')
for name in ['icons.js', 'scene.js', 'app.js']:
    page = page.replace(f'<script src="{name}"></script>', '<script>\n' + read(name) + '\n</script>')
page += '\n<!-- Lucide icons\n' + read('LUCIDE-LICENSE.txt') + '\n-->\n'
(root / "VitaDrop.html").write_text(page, encoding="utf-8")
