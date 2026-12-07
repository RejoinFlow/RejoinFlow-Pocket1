"""Shared quiet navigation for local 528 x 792 pages."""
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
from ui_messages import LOCALE
STYLE=json.loads((Path(__file__).resolve().parents[3]/'contracts/contract.json').read_text(encoding='utf-8'))['businessBoard']['visualStyle']

def draw_reading_label(draw, x, y, name, typeface, box, active):
    left, top, right, bottom = box
    width, height = right - left, bottom - top
    mask = Image.new('L', (width, height))
    ImageDraw.Draw(mask).text((-left, -top), name, font=typeface, fill=255)
    # Match the final monochrome quantization for each foreground polarity.
    threshold = 160 if active else 96
    mask = mask.point(lambda value: 255 if value >= threshold else 0, mode='1')
    original = mask.load()
    stronger = mask.copy()
    ink = stronger.load()
    for row in range(height):
        for col in range(width - 2):
            if original[col, row] and not original[col + 1, row] and not original[col + 2, row]:
                ink[col + 1, row] = 255
    draw.bitmap((x, y), stronger, fill=255 if active else 0)

def draw_tabs(draw, active, regular_path, bold_path, *, only_active=False, underline=False, explore=False):
    left=STYLE['inset'];width=STYLE['contentWidth']/5
    serif=ImageFont.truetype('C:/Windows/Fonts/'+'georgia.ttf',24)
    box=draw.textbbox((0,0),'Continue',font=serif)
    draw.text((left-box[0],32-box[1]),'Continue',font=serif,fill=0)
    font=ImageFont.truetype(regular_path,22)
    specialist = ('探索' if LOCALE == 'zh-CN' else 'Explore') if explore else 'OC'
    assistant = ('看山' if LOCALE == 'zh-CN' else 'Kanshan') if explore else 'AI'
    tabs = [(1, 'Sparks'), (2, 'Action'), (3, assistant), (4, specialist), (5, '阅读' if LOCALE == 'zh-CN' else 'Read')]
    for index, (kind, name) in enumerate(tabs):
        if only_active and kind != active:
            continue
        selected = kind == active
        typeface = ImageFont.truetype(bold_path, 24 if underline else 22) if selected else font
        box = draw.textbbox((0,0),name,font=typeface)
        w = box[2]-box[0]
        x = left+index*width
        if selected and underline:
            center = round(x + width / 2)
            draw.rectangle((center - 16, 138, center + 15, 139), fill=0)
        elif selected:
            draw.rectangle((round(x+3),100,round(x+width-3),137),fill=0)
        label_x = round(x + (width - w) / 2)
        top = round(119 - (box[3] - box[1]) / 2) if underline else 110
        inverse = selected and not underline
        if (kind == 5 or (kind in (3, 4) and explore)) and LOCALE == 'zh-CN':
            draw_reading_label(draw, label_x, top, name, typeface, box, inverse)
        else:
            draw.text((label_x-box[0], top-box[1]), name, font=typeface, fill=255 if inverse else 0)
