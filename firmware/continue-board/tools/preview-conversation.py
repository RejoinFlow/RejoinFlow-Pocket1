"""Synthetic UX previews from the production glyph, text and card renderers."""
from pathlib import Path
import os, subprocess, sys, json, base64
from PIL import Image
repo=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(repo/'server'))
from app.text_preview import glyph
from app.device_card import wrap
work=repo/'firmware/continue-board/build/conversation-preview'
output=repo/'docs/design/assets/ui-20261107/conversation-91'
work.mkdir(parents=True,exist_ok=True);output.mkdir(parents=True,exist_ok=True)
scenes={
 'thinking':('AI 对话','我\n角色为什么决定离开故乡？',0,'ai-thinking'),
 'streaming':('AI 对话','我\n角色为什么决定离开故乡？\n\nAI\n可以给他一个具体的目标：他收到一封来自旧友的信，决定去寻找',0,'ai-streaming'),
 'dialogue':('AI 对话','我\n角色为什么决定离开故乡？\n\nAI\n让一封旧友的来信成为出发的理由。\n\n我\n他还可以害怕什么？\n\nAI\n他担心回来时，故乡已经没有人在等他。',0,'ai-direct-answer'),
 'sparks':('Spark','\n\n'.join('想法 '+str(i+1)+'\n'+v for i,v in enumerate(['故事从一封没有署名的信开始。','主角认出了旧友的字迹，却不敢确认。','他准备动身，父亲把一把钥匙交给他。','钥匙开的是一座已经消失的房子。','结尾回到故乡，让第一封信有新的意义。'])),1,'record-direct-text')
}
with (work/'render.log').open('w',encoding='utf-8') as log:
 for name,(title,text,page,result) in scenes.items():
  text='\n'.join(wrap(text))
  for key,value in {'title':title,'previous':'','text':text}.items():(work/(key+'.txt')).write_text(value,encoding='utf-8',newline='\n')
  chars=title+text+'本次追加前文已省略0123456789 /'
  codes=sorted(set(map(ord,chars))-{10})
  if '--container-fonts' in sys.argv:
   command="import sys,json,base64;from app.text_preview import glyph;print(base64.b64encode(b''.join(glyph(c) for c in json.load(sys.stdin))).decode())"
   encoded=subprocess.check_output(['docker','exec','-i','continue-cloud-validation-api-1','python','-c',command],input=json.dumps(codes).encode())
   raw=base64.b64decode(encoded)
  else:raw=b''.join(glyph(c) for c in codes)
  (work/'glyphs.bin').write_bytes(raw)
  subprocess.run([str(repo/'firmware/continue-board/build/host/text-card-test.exe'),*[str(work/p) for p in ['glyphs.bin','title.txt','previous.txt','text.txt','body.bin']],str(page)],check=True,stdout=log)
  subprocess.run([str(repo/'firmware/continue-board/build/host/display/record-ui-test.exe')],env=dict(os.environ,CB_RECORD_PREVIEW=str(work),CB_RECORD_TEXT_FRAME=str(work/'body.bin')),check=True,stdout=log)
  Image.open(work/(result+'.pgm')).save(output/(name+'.png'))
print(output)
