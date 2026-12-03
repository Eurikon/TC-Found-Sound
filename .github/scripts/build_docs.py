import html
import hashlib
import os
from pathlib import Path
import re
import shutil
import sys

from markdown_it import MarkdownIt

root = Path(__file__).resolve().parents[2]
out = Path(sys.argv[1]).resolve()
if out.exists():
    raise SystemExit('Use a fresh output directory')
out.mkdir(parents=True)
pages = {
    'docs/TC-Found-Sound_manual.md': 'index.html',
    'CHANGELOG.md': 'CHANGELOG.html',
    'LICENSE': 'LICENSE.html',
}
for notice in sorted(root.glob('LICENSE-*')):
    if notice.is_file():
        pages[notice.name] = notice.name + '.html'
nav = [('index.html', 'FOUND SOUND')]
renderer = MarkdownIt('commonmark', {'html': True}).enable('table')
allowed = {'site.css', '.nojekyll'}
images = set()
css_version = hashlib.sha256((root / '.github/scripts/docs.css').read_bytes()).hexdigest()[:12]
for source, target in pages.items():
    path = root / source
    text = path.read_text()
    text = re.sub(r'<!-- repository-only:start -->.*?<!-- repository-only:end -->\n?', '', text, flags=re.S)
    source_text = text
    for image in re.findall(r'<img src="([^"]+)"', text):
        image_path = (path.parent / image).resolve()
        relative = image_path.relative_to(root).as_posix()
        if not relative.startswith('docs/img/') or image_path.suffix != '.png':
            raise SystemExit('Unapproved image: ' + relative)
        images.add(relative)
        text = text.replace(f'<img src="{image}"',
                            f'<img src="{os.path.relpath(relative, Path(target).parent)}"')
    tokens = renderer.parse(text)
    for i, token in enumerate(tokens):
        if token.type == 'heading_open':
            label = tokens[i + 1].content
            token.attrSet('id', re.sub(r'[^a-z0-9 -]', '', label.lower()).replace(' ', '-'))
        for child in token.children or []:
            if child.type == 'link_open':
                href = child.attrGet('href')
                if href and not href.startswith(('https:', 'http:', '#')) and '#' not in href:
                    resolved = (path.parent / href).resolve().relative_to(root).as_posix()
                    if href.endswith('.md') and resolved not in pages:
                        raise SystemExit('Unapproved document link: ' + resolved)
                    if resolved in pages:
                        child.attrSet('href', os.path.relpath(pages[resolved], Path(target).parent))
    content = renderer.renderer.render(tokens, renderer.options, {})
    content = re.sub(r'(<table(?:\s[^>]*)?>.*?</table>)',
                     r'<div class="table-scroll">\1</div>', content, flags=re.S)
    if any(term in content for term in ('/Development/', '/tmp/Rack2/', 'Makefile.local')):
        raise SystemExit('Internal development detail in public page: ' + source)
    relative = lambda p: os.path.relpath(p, Path(target).parent)
    links = ''
    for page, label in nav:
        current = ' aria-current="page"' if page == target else ''
        prefix, suffix = label.split(' ', 1)
        links += (f'<a class="nav-pill" href="{relative(page)}"{current} aria-label="{label}">'
                  f'<span class="pill-prefix">{prefix}</span><span class="pill-fill">{suffix}</span></a>')
    title = next((tokens[i + 1].content for i, t in enumerate(tokens) if t.type == 'heading_open'), source)
    body = f'''<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{html.escape(title)} · Twisted Cable</title>
<link rel="stylesheet" href="{relative('site.css')}?v={css_version}"></head><body>
<header><a class="brand" href="{relative('index.html')}">TWISTED CABLE <span>Found Sound</span></a>
<nav aria-label="Documentation">{links}</nav></header><main>{content}</main>
<footer>Found Sound 2.0.0 · Twisted Cable · <a href="{relative('CHANGELOG.html')}">Changelog</a> · <a href="{relative('LICENSE.html')}">License</a> · <a href="{relative(source)}">Download source document</a></footer>
</body></html>'''
    destination = out / target
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_text(body)
    source_document = out / source
    source_document.parent.mkdir(parents=True, exist_ok=True)
    source_document.write_text(source_text)
    allowed.update((source, target))
for image in images:
    destination = out / image
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(root / image, destination)
    allowed.add(image)
notice = 'res/fonts/Sono/OFL.txt'
(out / notice).parent.mkdir(parents=True, exist_ok=True)
shutil.copyfile(root / notice, out / notice)
allowed.add(notice)
shutil.copyfile(root / '.github/scripts/docs.css', out / 'site.css')
(out / '.nojekyll').touch()
actual = {p.relative_to(out).as_posix() for p in out.rglob('*') if p.is_file()}
if actual != allowed:
    raise SystemExit('Unexpected published files')
for page in out.rglob('*.html'):
    for ref in re.findall(r'(?:href|src)="([^"]+)"', page.read_text()):
        if ref.startswith(('https:', 'http:', '#')):
            continue
        if not (page.parent / ref.split('#')[0].split('?')[0]).is_file():
            raise SystemExit('Broken public link: ' + str(page) + ' ' + ref)
print(f'Built {len(pages)} pages and {len(images)} images; {len(actual)} allowlisted files. No plugin source included.')
