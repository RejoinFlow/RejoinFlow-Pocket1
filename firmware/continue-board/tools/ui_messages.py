"""Shared device UI copy. User-authored content must never pass through this module."""
import json
import os
import re
from pathlib import Path
ROOT = Path(__file__).resolve().parents[3]
LOCALE = os.environ.get('INK_UI_LOCALE', 'zh-CN')
if LOCALE not in ('zh-CN', 'en'):
    raise ValueError('INK_UI_LOCALE must be zh-CN or en')
MESSAGES = json.loads((ROOT / 'contracts/ink-ui.messages.json').read_text(encoding='utf-8'))

def tr(source):
    if source in MESSAGES:
        entry = MESSAGES[source]
        if set(entry) != {'zh-CN', 'en'} or not all(isinstance(v, str) and v for v in entry.values()):
            raise ValueError(f'Incomplete device UI message: {source!r}')
        if set(re.findall(r'\{\w+\}', entry['zh-CN'])) != set(re.findall(r'\{\w+\}', entry['en'])):
            raise ValueError(f'Message placeholder mismatch: {source!r}')
        return entry[LOCALE]
    if re.search('[\u4e00-\u9fff]', source):
        raise ValueError(f'Missing device UI message: {source!r}')
    return source

def asset_path(path):
    path = Path(path)
    out = os.environ.get('INK_UI_OUTPUT')
    if out:
        path = Path(out) / path.name
        path.parent.mkdir(parents=True, exist_ok=True)
    return path

def preview_path(path):
    path = Path(path)
    out = os.environ.get('INK_UI_OUTPUT')
    if out:
        path = Path(out) / 'preview' / path.name
    return path

def fit_font(draw, text, font, width, minimum=18):
    """Fit system labels at generation time; never silently clip a translation."""
    size = font.size
    while draw.textbbox((0, 0), text, font=font)[2] - draw.textbbox((0, 0), text, font=font)[0] > width:
        size -= 1
        if size < min(minimum, font.size):
            raise ValueError(f'Device label too wide ({width}px): {text!r}')
        font = font.font_variant(size=size)
    return font
