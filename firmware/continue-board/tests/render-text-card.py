"""Render the actual portable firmware layout with real per-glyph font data."""
from pathlib import Path
import sys,subprocess
from PIL import Image,ImageDraw,ImageFont
root=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(root/'server'))
from app.text_preview import glyph,font
out=root/'docs/design/assets/ui-20261106';out.mkdir(parents=True,exist_ok=True)
work=root/'tmp/native-text-fixture';work.mkdir(exist_ok=True)
title='很多平凡的人，值得被看见'
previous='我想写一篇关于普通人的文章。先不决定发布平台，把真实的细节记下来。'
text='刚才想到，可以从每天同一时间出门的邻居写起。\n他总会停下来，扶正楼道里的那盆植物。\n这不是一个宏大的故事，却让我记得很久。\n\n我想保留这些小事，而不是急着总结一个道理。\n再补充一个场景：傍晚回家时，楼道里留下了一小片阳光。\n下一次继续问自己：究竟是哪个动作，让我想写这个人？'
for name,value in [('title',title),('previous',previous),('text',text)]: (work/name).write_bytes(value.encode('utf-8'))
chars=set(title+previous+text+'本次追加前文已省略0123456789 /')-{'\n'}
(work/'glyphs').write_bytes(b''.join(glyph(ord(c)) for c in sorted(chars)))
for page in range(2):
    raw=work/f'page-{page}.bin'
    subprocess.run([str(root/'tmp/text-card-test.exe'),str(work/'glyphs'),str(work/'title'),str(work/'previous'),str(work/'text'),str(raw),str(page)],check=True)
    image=Image.frombytes('1',(528,792),raw.read_bytes()).convert('RGB')
    d=ImageDraw.Draw(image);f=font()
    for x,label in [(65,'首页'),(232,'灵感'),(392,'待思考')]:d.text((x,112),label,font=f,fill='black')
    d.line((234,146,280,146),fill='black')
    d.text((40,22),'设备本地排版 · 源码渲染验证',font=f,fill='black')
    image.save(out/f'native-text-card-{page+1}.png')
