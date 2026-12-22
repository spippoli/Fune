#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""docs/MANUAL.md as the pages of the GitHub wiki (hugelton/Fune.wiki), one page per ## section.

    python3 tools/make_wiki.py [outdir]        (default build/wiki; needs Pillow)

MANUAL.md stays the one source: write there, then run this and copy outdir into a clone of the wiki.
- Home.md: the guide's opening and a list of the pages; _Sidebar.md: the same list; _Footer.md: where the text comes from.
- Images: screens/x.png -> images/x.png. The device shots (240 x 240, 320 x 170) are scaled 2x, nearest neighbour, so their
  pixels stay sharp; the web shots are copied as they are.
- Links to the other public docs go to the repository; a sentence pointing at a doc that is not public is left out.
"""
import os, re, shutil, sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS = os.path.join(ROOT, 'docs')
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build', 'wiki')
REPO = 'https://github.com/hugelton/Fune/blob/main/docs/'
PUBLIC_DOCS = {'CONTROLLERS.md', 'FM1_INSTALL.md', 'MANUAL.md', 'PLUGIN_SDK.md', 'TRANSFER.md'}   # memos/public_sync

# A section's title -> the wiki page's name (also its file name, spaces as hyphens).
PAGE = {
    "The FM-1's controls": 'Controls',
    'First start': 'First start',
    'Tracks and the mixer': 'Tracks and the mixer',
    'Playing and recording': 'Playing and recording',
    'The sequencer (SEQ)': 'Sequencer',
    'Scenes and the song (GLO)': 'Scenes and the song',
    'Sounds': 'Sounds',
    'Effects': 'Effects',
    'Tools': 'Tools',
    'Saving': 'Saving',
    'Settings (HOME held + GLO)': 'Settings',
    'MIDI': 'MIDI',
    'Ableton Link': 'Ableton Link',
    'On a computer': 'On a computer',
    'The web app': 'Web app',
    "The web app as the FM-1's big screen (Link)": 'Web app with the FM-1',
    'On the Cardputer Zero and on handhelds': 'Cardputer Zero and handhelds',
    'When something goes wrong': 'Troubleshooting',
}
# *Name* in the text that means another section -> that page.
XREF = {'Tools': 'Tools', 'Scenes and the song': 'Scenes and the song'}


def slug(name):
    return name.replace(' ', '-')


IMG = re.compile(r'!\[([^\]]*)\]\((screens/[^)]+)\)')


def images(text, used):
    """As <img> with a width, so a line of shots sits side by side: a device shot 320 wide, a web shot 720 alone
    on its line and 360 beside another."""
    def line(l):
        shots = IMG.findall(l)
        def one(m):
            alt, src = m.group(1), m.group(2)
            used.add(src)
            w = (720 if len(shots) == 1 else 360) if src.startswith('screens/web/') else 320
            return '<img src="images/%s" width="%d" alt="%s" title="%s">' % (
                os.path.basename(src), w, alt.replace('"', '&quot;'), alt.replace('"', '&quot;'))
        return IMG.sub(one, l)
    return '\n'.join(line(l) for l in text.split('\n'))


def links(text):
    def doc(m):
        label, target = m.group(1), m.group(2)
        return '[%s](%s%s)' % (label, REPO, target) if target in PUBLIC_DOCS else label
    text = re.sub(r'(?<!!)\[([^\]]+)\]\(([A-Z0-9_]+\.md)\)', doc, text)
    # a sentence that only points at a doc that is not public
    text = re.sub(r' (More|Details and limits): `docs/([A-Z0-9_]+\.md)`\.',
                  lambda m: '' if m.group(2) not in PUBLIC_DOCS else ' %s: [%s](%s%s).' % (m.group(1), m.group(2), REPO, m.group(2)), text)
    for word, page in XREF.items():
        text = text.replace('see *%s*' % word, 'see [%s](%s)' % (word, slug(page)))
    return text


def main():
    src = open(os.path.join(DOCS, 'MANUAL.md'), encoding='utf-8').read()
    parts = re.split(r'^## (.+)\n', src, flags=re.M)
    head, sections = parts[0], list(zip(parts[1::2], parts[2::2]))
    missing = [t for t, _ in sections if t not in PAGE]
    if missing:
        sys.exit('make_wiki: no page name for: ' + ', '.join(missing) + ' (add them to PAGE)')

    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    os.makedirs(os.path.join(OUT, 'images'))
    used = set()
    names = [PAGE[t] for t, _ in sections]
    toc = '\n'.join('- [%s](%s)' % (n, slug(n)) for n in names)

    for i, (title, body) in enumerate(sections):
        nav = []
        if i > 0:
            nav.append('← [%s](%s)' % (names[i - 1], slug(names[i - 1])))
        if i + 1 < len(names):
            nav.append('[%s](%s) →' % (names[i + 1], slug(names[i + 1])))
        page = '%s\n\n---\n%s\n' % (links(images(body, used)).strip(), ' · '.join(nav))   # the wiki shows the page's name as its title
        open(os.path.join(OUT, slug(names[i]) + '.md'), 'w', encoding='utf-8').write(page)

    intro = re.sub(r'^# .*\n', '', head).strip()
    home = '# Fune\n\n%s\n\n## The guide\n\n%s\n' % (links(images(intro, used)), toc)
    open(os.path.join(OUT, 'Home.md'), 'w', encoding='utf-8').write(home)
    open(os.path.join(OUT, '_Sidebar.md'), 'w', encoding='utf-8').write('**[Fune](Home)**\n\n' + toc + '\n')
    open(os.path.join(OUT, '_Footer.md'), 'w', encoding='utf-8').write(
        'This guide is made from [docs/MANUAL.md](%sMANUAL.md). Corrections go there.\n' % REPO)

    for s in sorted(used):
        path = os.path.join(DOCS, s)
        if not os.path.exists(path):
            sys.exit('make_wiki: missing image ' + s)
        dst = os.path.join(OUT, 'images', os.path.basename(s))
        if s.startswith('screens/web/'):
            shutil.copyfile(path, dst)
        else:
            im = Image.open(path).convert('RGB')
            im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(dst, optimize=True)
    print('make_wiki: %d pages, %d images in %s' % (len(names) + 1, len(used), OUT))


if __name__ == '__main__':
    main()
