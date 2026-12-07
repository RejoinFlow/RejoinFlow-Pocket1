"""Render synthetic copy with the production glyphs, C layout and recording UI.
Run the host suites first. This produces code previews, never device photographs.
"""
from pathlib import Path
import os
import subprocess
import sys
from PIL import Image

repo = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(repo / 'server'))
from app.text_preview import glyph

work = repo / 'firmware/continue-board/build/quiet-preview'
work.mkdir(parents=True, exist_ok=True)
output = repo / 'docs/design/assets/ui-20261106/quiet-recording'
output.mkdir(parents=True, exist_ok=True)
copy = {
    'title': '把想法留在手边',
    'previous': '先把正在想的事情记下来，之后再慢慢整理。',
    'text': '说完以后，文字就留在这张卡片里。\n\n继续按 REC，可以沿着这个想法往下说。翻到前一页阅读时，新文字不会把页面抢走。',
}
for name, text in copy.items():
    (work / (name + '.txt')).write_text(text, encoding='utf-8', newline='\n')
chars = ''.join(copy.values()) + '本次追加前文已省略0123456789 /'
(work / 'glyphs.bin').write_bytes(b''.join(glyph(c) for c in sorted(set(map(ord, chars)) - {10})))
subprocess.run([str(repo / 'firmware/continue-board/build/host/text-card-test.exe'),
    str(work / 'glyphs.bin'), str(work / 'title.txt'), str(work / 'previous.txt'),
    str(work / 'text.txt'), str(work / 'body.bin'), '0'], check=True)
env = dict(os.environ, CB_RECORD_PREVIEW=str(work), CB_RECORD_TEXT_FRAME=str(work / 'body.bin'))
subprocess.run([str(repo / 'firmware/continue-board/build/host/display/record-ui-test.exe')], env=env, check=True)
for name in ['record-direct-text', 'record-quiet-wait', 'record-quiet-error', 'record-text-offline']:
    Image.open(work / (name + '.pgm')).save(output / (name + '.png'))
print(output)
