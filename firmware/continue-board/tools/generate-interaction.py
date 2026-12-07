from ui_messages import tr, asset_path, preview_path, fit_font
"""Generate recording status and navigation hints at the real panel resolution."""
import argparse, json, hashlib
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
from page_tabs import draw_tabs
from bitmap_pack import pack_bits
p=argparse.ArgumentParser();p.add_argument('--check',action='store_true');a=p.parse_args()
root=Path(__file__).resolve().parents[1]
normal=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',24)
bold=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',26)
heading=ImageFont.truetype('C:/Windows/Fonts/msyhbd.ttc',32)
def text(im,s,x,y,font=bold):
 s=tr(s)
 d=ImageDraw.Draw(im);font=fit_font(d,s,font,496-x);box=d.textbbox((0,0),s,font=font);assert x+box[2]-box[0]<=496 and y+box[3]-box[1]<=im.height-12
 d.text((x-box[0],y-box[1]),s,font=font,fill=0)
def centered(im,label,y,font):
 d=ImageDraw.Draw(im)
 label=tr(label)
 font=fit_font(d,label,font,im.width-64)
 left,top,right,bottom=d.textbbox((0,0),label,font=font)
 assert y+bottom-top<=im.height
 d.text(((im.width-right+left)//2-left,y-top),label,font=font,fill=0)
def mono(im):return im.point(lambda v:255 if v>=160 else 0,mode='1')
def array(name,images):
 values=[mono(im).tobytes() for im in images];n=len(values[0]);assert all(len(v)==n for v in values)
 lines=[f'static const unsigned char {name}[{len(values)}][{n}]={{']
 for v in values:lines+=['{']+['  '+','.join('0x%02x'%b for b in v[i:i+24])+',' for i in range(0,n,24)]+['},']
 return '\n'.join(lines+['};'])
recording=[]
for label,detail in [
 ('录音中 · 松开结束',None),
 ('持续录音 · 单击停止',None),
 ('正在准备录音…','指示灯亮起后开始说话'),
 ('提问中 · 松开发送',None),
 ('录音已锁定 · Action 发送',None),
]:
 im=Image.new('L',(528,112),255);d=ImageDraw.Draw(im)
 label=tr(label)
 font=fit_font(d,label,bold,im.width-128)
 x0,y0,x1,y1=d.textbbox((0,0),label,font=font)
 width=x1-x0+64
 left=(im.width-width)//2
 d.rounded_rectangle((left,4,left+width-1,53),radius=25,outline=0,width=2)
 mic=left+26
 d.rounded_rectangle((mic-5,15,mic+5,34),radius=5,fill=0)
 d.arc((mic-9,21,mic+9,39),0,180,fill=0,width=2)
 d.line((mic,39,mic,44),fill=0,width=2)
 d.line((mic-5,44,mic+5,44),fill=0,width=2)
 d.text((left+48-x0,29-(y1-y0)//2-y0),label,font=font,fill=0)
 if detail:centered(im,detail,62,normal)
 recording.append(im)
live_hints=[]
for label in ['录音结束后上传转写','实时转写暂不可用 · 保留原音','连接暂未就绪 · 保留原音','正在连接语音识别…','','录音继续 · 实时文字暂不可用','未配置语音识别 · 保留原音']:
 im=Image.new('L',(528,44),255);text(im,label,40,5,normal);live_hints.append(im)
after_hints=[]
for label in ['等待接收端转写','实时识别暂不可用','等待联网转写','等待文字…','','实时转写中断 · 等待补传','未配置语音识别','已追加到这篇 Spark','已保存到 Sparks','已存设备 · 等待同步','已同步 · 正文需联网']:
 im=Image.new('L',(528,44),255);text(im,label,40,5,normal);after_hints.append(im)
cards=[];state_hints=[]
for variant,label in enumerate(['','','','','未配置语音识别','转写未完成 · 原音已保留','录音未完成','','']):
 im=Image.new('L',(528,792),255);d=ImageDraw.Draw(im)
 draw_tabs(d,3 if variant==8 else 1,'C:/Windows/Fonts/msyh.ttc','C:/Windows/Fonts/msyhbd.ttc')
 text(im,'AI 对话' if variant==8 else 'Spark' if variant==7 else '记录',52,184,heading)
 d.rounded_rectangle((32,160,496,664),radius=12,outline=0,width=1)
 if label:text(im,label,52,244,normal)
 cards.append(im)
 hint=Image.new('L',(528,112),255)
 if label:text(hint,label,32,694-680,normal)
 state_hints.append(hint)
pending_action=Image.new('L',(528,112),255)
text(pending_action,'此条正文还在同步，请稍候',32,8,normal)
text(pending_action,'长按侧键可先浏览其他记录',32,52,normal)
nav=Image.new('L',(528,112),255);text(nav,'长按左右键切换页面',32,10);text(nav,'短按用于选择条目或翻正文',32,52,normal)
standby=Image.new('L',(528,792),255);d=ImageDraw.Draw(standby)
text(standby,'把想法留在手边',40,340,heading)
text(standby,'让每一个念头，',40,412,normal)
text(standby,'都有下一次继续。',40,452,normal)
d.line([(48,660),(146,625),(205,653),(297,594),(371,638),(480,614)],fill=0,width=2)
d.line([(48,676),(173,648),(239,675),(320,633),(406,661),(480,646)],fill=0,width=1)
f=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',20)
text(standby,'续行 continue',48,700,f)
for rec_line in ('按住 REC 追加','按住 REC 新建笔记'):
 actions=Image.new('L',(528,792),255)
 text(actions,'本条录音',48,144,heading)
 for y,label in [(254,rec_line),(330,'按住 Action 提问'),(456,'Action 返回正文'),(528,'Back 收起录音')]:
  text(actions,label,54,y,normal)
 cards.append(actions)
oc_header=cards[8].copy();d=ImageDraw.Draw(oc_header)
d.rectangle((0,0,527,153),fill=255)
draw_tabs(d,4,'C:/Windows/Fonts/msyh.ttc','C:/Windows/Fonts/msyhbd.ttc')
cards.append(oc_header)
oc_actions=Image.new('L',(528,792),255)
text(oc_actions,'OC · MindShell',52,164,heading)
text(oc_actions,'Action 开始新对话',52,246,bold)
text(oc_actions,'旧问题与历史保留',52,290,normal)
text(oc_actions,'按住 Action 继续本轮',52,384,normal)
text(oc_actions,'Back 返回正文',52,620,normal)
cards.append(oc_actions)
oc_new=Image.new('L',(528,792),255)
draw_tabs(ImageDraw.Draw(oc_new),4,'C:/Windows/Fonts/msyh.ttc','C:/Windows/Fonts/msyhbd.ttc')
text(oc_new,'新的 OC 对话',52,184,heading)
centered(oc_new,'按住 Action 或 REC 说话',330,bold)
text(oc_new,'Back 返回 · 尚未发送',52,620,normal)
cards.append(oc_new)
def packed_standby(im):
 # The status header has its own renderer. Store only the rows the cover paints.
 body=im.crop((0,98,im.width,im.height))
 return 'static const unsigned char cb_ui_standby_packed[]={'+','.join(map(str,pack_bits(mono(body).tobytes())))+'};'

glyphs=[]
mono_font=ImageFont.truetype('C:/Windows/Fonts/consola.ttf',24)
for i in range(32,127):
 im=Image.new('L',(16,26),255);d=ImageDraw.Draw(im);d.text((0,-2),chr(i),font=mono_font,fill=0);glyphs.append(im)
def pack_white_runs(pixels):
 # The renderer begins with a white strip. Omit the blank tail and keep
 # explicit values only for non-white PackBits runs.
 source=pack_bits(pixels.rstrip(b'\xff'))
 packed=bytearray()
 i=0
 while i<len(source):
  tag=source[i]
  i+=1
  if tag<128:
   end=i+tag+1
   packed.append(tag)
   packed.extend(source[i:end])
   i=end
  else:
   value=source[i]
   i+=1
   if value==255:packed.append(tag)
   else:packed.extend((128,tag,value))
 return packed

def packed_strips(name,images,pack=pack_bits):
 arrays=[]
 names=[]
 sizes=[]
 for index,image in enumerate(images):
  if image is None:
   names.append('0')
   sizes.append('0')
   continue
  bitmap=name+'_'+str(index)
  names.append(bitmap)
  sizes.append('sizeof('+bitmap+')')
  packed=pack(mono(image).tobytes())
  arrays.append('static const unsigned char '+bitmap+'[]={'+','.join(map(str,packed))+'};')
 return '\n'.join(arrays)+'\nstatic const unsigned char *const '+name+'[]={'+','.join(names)+'};\nstatic const unsigned '+name+'_size[]={'+','.join(sizes)+'};'

spark_list=[]
for i,label in enumerate(['本机记录','已存设备 · 等待同步','原音已同步 · 联网获取文字','录音已保存到设备',
                          '已同步 · 正文需联网','转写排队中','正在转写','已转写 · 联网获取正文',
                          '未识别到语音 · 原音在接收端','转写未完成 · 原音在接收端','等待转写服务 · 原音在接收端',
                          '原音已送达 · 正文不可用','Action 删除本机录音','删除未完成 · 请重试',
                          '录音时间','录音时间未知','录音时长','已转写','正在同步原音','已存设备 · 请联网同步',
                          '已见文字 · 原音待同步', 'Action 发送到其他设备', '原音同步后可发送']):
 im=Image.new('L',(528,50),255)
 text(im,label,42,6 if i==0 else 2,normal.font_variant(size=20) if i==0 else normal)
 spark_list.append(im)
spark_header=asset_path(root/'main/spark_list.generated.h')
spark_content='/* GENERATED by tools/generate-interaction.py. Do not edit. */\n#pragma once\n'+packed_strips('cb_ui_spark_list',spark_list,pack_white_runs)+'\n'
if a.check:assert spark_header.read_text(encoding='utf-8')==spark_content
else:spark_header.write_text(spark_content,encoding='utf-8',newline='\n')

# Keep every public variant index while sharing only byte-identical bitmaps.
# Blank status variants intentionally draw the same base card; storing their
# complete RLE data four times wastes Flash without changing any visible state.
card_sources={};card_refs=[];card_arrays=[]
for i,im in enumerate(cards):
 pixels=mono(im).tobytes()
 if pixels not in card_sources:
  name='cb_ui_card_'+str(i);card_sources[pixels]=name
  packed=pack_bits(pixels)
  card_arrays.append('static const unsigned char '+name+'[]={'+','.join(str(v) for v in packed)+'};')
 card_refs.append(card_sources[pixels])
card_content='\n'.join(card_arrays)+'\nstatic const unsigned char *const cb_ui_cards_rle[]={'+','.join(card_refs)+'};\nstatic const unsigned cb_ui_cards_size[]={'+','.join('sizeof('+name+')' for name in card_refs)+'};'

content='/* GENERATED by tools/generate-interaction.py. Do not edit. */\n#pragma once\n#define CB_UI_GLYPH_W 16\n#define CB_UI_GLYPH_H 26\n#define CB_UI_GLYPH_STRIDE 2\n'+packed_strips('cb_ui_state_hint',state_hints)+'\n'+packed_strips('cb_ui_live_hint',live_hints)+'\n'+packed_strips('cb_ui_after_hint',after_hints)+'\n'+packed_strips('cb_ui_recording',recording)+'\n'+card_content+'\n'+array('cb_ui_pending_action_data',[pending_action])+'\n#define cb_ui_pending_action cb_ui_pending_action_data[0]\n'+array('cb_ui_ascii',glyphs)+'\n'+packed_strips('cb_ui_navigation',[nav])+'\n'+packed_standby(standby)+'\n'
record_lock=[]
for label in ('Action 锁定 · 松开 REC 结束','录音已锁定 · Action 发送'):
 im=Image.new('L',(528,28),255)
 centered(im,label,4,normal.font_variant(size=19))
 record_lock.append(im)
content+=packed_strips('cb_ui_record_lock',record_lock)+'\n'
wait_labels=[]
for value in ['处理中','回复中','保存中','待上传','正在转写','正在生成']:
 im=Image.new('L',(176,30),255)
 ImageDraw.Draw(im).text((0,0),tr(value),font=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',20),fill=0,anchor='lt')
 wait_labels.append(im)
content+='\n'+packed_strips('cb_ui_ai_wait',wait_labels)+'\n'
errors=[]
for message in ['未识别到语音，请重新提问','AI 额度不足，请检查账户','AI 响应超时，提问已保存','AI 凭据失效，请检查设置','原会话待确认 · 长按 Back 新对话','问题已更新 · 请回原会话查看','原会话处理中 · 长按 Back 新对话','原会话待确认 · 长按 Action 新对话','原会话处理中 · 长按 Action 新对话','AI 暂无回复，原音已保存','AI 服务暂不可用，请稍后重试','AI 未能完成回复，原音已保存']:
 im=Image.new('L',(528,46),255)
 text(im,message,36,3,normal)
 errors.append(im)
content+='\n'+packed_strips('cb_ui_ask_error',errors)+'\n'
oc_continue=Image.new('L',(528,46),255)
text(oc_continue,'按住 REC 继续本轮',52,3,normal)
content+=packed_strips('cb_ui_v3_oc_continue',[oc_continue])+'\n'
writing_hints=[]
for label in ['等待写入 Obsidian','已写入 Obsidian','写入受阻 · 记录已保留']:
 im=Image.new('L',(528,28),255);d=ImageDraw.Draw(im);label=tr(label)
 font=fit_font(d,label,normal.font_variant(size=19),424);x0,y0,x1,y1=d.textbbox((0,0),label,font=font)
 assert x1-x0<=424 and y1-y0<=22
 d.text((52-x0,3-y0),label,font=font,fill=0);writing_hints.append(im)
content+=packed_strips('cb_ui_writing_hint',writing_hints)+'\n'
offline_saved=[]
for title,line in [('未联网 · 原音已保存','联网后自动转写'),('原音已保存','上传已暂停'),('录音已保存到设备','等待连接接收端'),('录音已保存到设备','转写完成后可在 Sparks 查看')]:
 im=Image.new('L',(528,112),255)
 ImageDraw.Draw(im).line((32,1,496,1),fill=0,width=1)
 centered(im,title,15,bold)
 centered(im,line,61,normal)
 offline_saved.append(im)
content+=packed_strips('cb_ui_offline_saved',offline_saved)+'\n'
def content_tabs(underline=False):
 strips=[]
 for variant,active in enumerate((1,2,3,4,5,0,5,0) if underline else (1,2,3,4,5,0,5)):
  sheet=Image.new('L',(528,154),255)
  draw_tabs(ImageDraw.Draw(sheet),active,'C:/Windows/Fonts/msyh.ttc','C:/Windows/Fonts/msyhbd.ttc',
            only_active=variant==6,underline=underline,explore=variant==7)
  strips.append(sheet.crop((0,98,528,154)))
 return strips

tab_strips=content_tabs()
kanshan_title=Image.new('L',(160,52),255)
text(kanshan_title,'看山',4,6,heading)
kanshan_hint=Image.new('L',(528,88),255)
text(kanshan_hint,'按住 REC 向看山提问',52,4,bold)
text(kanshan_hint,'Action 打开最近对话',52,42,normal)
content+='#ifdef CB_BOARD_V3_NON_TOUCH\n'+packed_strips('cb_ui_content_tabs',content_tabs(True))+'\n'
content+=packed_strips('cb_ui_kanshan_title',[kanshan_title])+'\n'
content+=packed_strips('cb_ui_kanshan_hint',[kanshan_hint])+'\n#else\n'
content+=packed_strips('cb_ui_content_tabs',tab_strips)+'\n#endif\n'
native_home=Image.new('L',(528,260),255)
draw=ImageDraw.Draw(native_home)
for top,label in [(0,'Sparks'),(80,'Action')]:
 draw.line((52,top,475,top),fill=0,width=1)
 text(native_home,label,52,top+23,heading)
 text(native_home,'已缓存',238,top+27,normal)
 text(native_home,'›',455,top+29,normal)
content+=packed_strips('cb_ui_native_home',[native_home])+'\n'
def v3_cover_labels():
 assets=[];entries=[];names=[]
 title=heading.font_variant(size=38);guide=normal.font_variant(size=20)
 key_font=heading.font_variant(size=21)
 shutdown_text=guide.font_variant(size=18)
 power_title=heading.font_variant(size=46)
 for key,label,font,width in [
  ('SHUTDOWN_STATUS','关机',power_title,424),('BOOT_STATUS','开机中',power_title,424),
  ('SHUTDOWN_ON','按电源键开机',normal,424),('SHUTDOWN_CUE','关机 · 按电源键开机',guide,432),
  ('POWER_KEY','顶部电源',key_font,104),('POWER_HOME','双击首页',shutdown_text,128),
  ('POWER_BACK','单击进入/返回',shutdown_text,128),('POWER_OFF','长按关机',shutdown_text,128),
  ('ACTION_NAV','首页进设置',shutdown_text,120),('ACTION_CHORD','双翻页键同按可代替 Action',shutdown_text,328),
  ('HOME_BROWSE','选择首页卡片',heading.font_variant(size=26),192),
  ('HOME_CONTENT','进入内容',heading.font_variant(size=26),144),
  ('HOME_SETTINGS','打开设置',heading.font_variant(size=26),144),
  ('HOME_PAGE_KEYS','单击任一翻页键',guide,272),
  ('HOME_SETTINGS_KEYS','双翻页键同按 / Action',guide,272),
  ('HOME_READING','继续阅读',heading.font_variant(size=26),200),
  ('HOME_LIBRARY','打开书架',normal,224),
  ('REC_HOLD','默认按住录音',shutdown_text,128),('REC_RELEASE','松开保存',shutdown_text,128),
  ('PAGE_TAP','短按翻页',shutdown_text,128),
  ('PAGE_HOLD','长按切栏目',shutdown_text,128),
  ('BRAND','续行',heading,184),
  ('TIME_WAIT','等待校时',guide,256),
  ('PAGE_UPPER','上翻页键',shutdown_text,112),
  ('PAGE_LOWER','下翻页键',shutdown_text,112),
  ('USB','USB-C 供电/数据',shutdown_text,184),
  ('TF','TF 卡 · 书架与存储',shutdown_text,320),
  ('GET_APP','获取续行',heading.font_variant(size=28),224),('SCAN_APP','手机联网后扫码',guide,224),
  ('AFTER_POWER_WIFI','开机后 Action → 手机配网',shutdown_text,224),
 ]:
  image=Image.new('L',(width,64),255);draw=ImageDraw.Draw(image);label=tr(label)
  font=fit_font(draw,label,font,width);x0,y0,x1,y1=draw.textbbox((0,0),label,font=font)
  row=(x1-x0+7)//8;rows=y1-y0
  assert row*8<=width and 0<rows<=image.height
  draw.text((-x0,-y0),label,font=font,fill=0)
  bits=pack_bits(mono(image.crop((0,0,row*8,rows))).tobytes())
  name='cb_ui_v3_'+key.lower();constant='CB_COVER_'+key
  assets.append('static const unsigned char '+name+'[]={'+','.join(map(str,bits))+'};')
  entries.append(f' [{constant}]={{{name},sizeof({name}),{row},{rows}}},')
  names.append(constant)
 logo=Image.open(root/'assets/rejoinflow-mark.png').convert('L').resize((40,40),Image.Resampling.LANCZOS)
 bits=pack_bits(logo.point(lambda value:255 if value>=100 else 0,mode='1').tobytes())
 assets.append('static const unsigned char cb_ui_v3_logo[]={'+','.join(map(str,bits))+'};')
 entries.append(' [CB_COVER_LOGO]={cb_ui_v3_logo,sizeof(cb_ui_v3_logo),5,40},')
 names.append('CB_COVER_LOGO')
 return '\n'.join(['#ifdef CB_BOARD_V3_NON_TOUCH',*assets,'enum { '+','.join(names)+' };',
                  'static const struct { const unsigned char *data; unsigned short bytes; unsigned char row,rows; } cb_ui_v3_labels[]={',
                  *entries,'};','#endif'])+'\n'
content+=v3_cover_labels()

note_badge=Image.new('L',(96,28),255)
d=ImageDraw.Draw(note_badge)
d.rounded_rectangle((1,2,22,19),radius=3,outline=0,width=2)
d.line((6,19,6,23,11,19),fill=0,width=2)
font=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',18)
d.text((30,0),tr('批注'),font=font,fill=0,anchor='lt')
content+=packed_strips('cb_ui_note_badge',[note_badge])+'\n'
saved_strips=[]
note_strip_font=ImageFont.truetype('C:/Windows/Fonts/msyhbd.ttc',20)
note_control_font=note_strip_font.font_variant(size=18)
note_inline_font=note_strip_font.font_variant(size=17)
for index,label in enumerate(('批注已存设备','已存设备 · 等待同步','正在准备批注','批注录音中 · 松开 REC 结束','批注录音中 · 按 REC 结束','正在保存批注',None,'原音已送达 · 正在转写','这段未识别到语音','转写失败 · 原音已保留',None,'已存设备 · 请联网同步',
              '批注实时转写','返回 · 回到原页','原音已保存 · 等待转写','Action 完成 · 长按 REC 继续批注',
              '长按 REC 继续批注 · 返回原页','批注已保存','批注未存入 · 请检查存储',
               'Action 完成 · 长按侧键展开 · 长按 REC 追加')):
 # Retired note strips keep their slots so runtime state indices are stable.
 if label is None:
  saved_strips.append(None)
  continue
 im=Image.new('L',(528,28),255)
 face=note_inline_font if index==19 else note_strip_font if index==17 else note_control_font if index in (13,15,16) else font
 centered(im,label,4,face)
 saved_strips.append(im)
content+=packed_strips('cb_ui_note_saved',saved_strips)+'\n'
header=asset_path(root/'main/interaction.generated.h')
if a.check:assert header.read_text(encoding='utf-8')==content
else:
 header.write_text(content,encoding='utf-8',newline='\n');out=preview_path(root/'build/interaction-preview');out.mkdir(exist_ok=True,parents=True)
 for i,im in enumerate(offline_saved):mono(im).save(out/f'offline-saved-{i}.png')
 for i,im in enumerate(cards):mono(im).save(out/f'card-{i}.png')
 for i,im in enumerate(recording):mono(im).save(out/f'recording-{i}.png')
 for i,im in enumerate(live_hints):mono(im).save(out/f'live-hint-{i}.png')
 for i,im in enumerate(after_hints):mono(im).save(out/f'after-hint-{i}.png')
 mono(errors[7]).save(out/'v3-oc-pending.png')
 home=Image.new('L',(528,792),255)
 home.paste(tab_strips[5],(0,98))
 home.paste(native_home,(0,220))
 ImageDraw.Draw(home).rectangle((32,237,35,278), fill=0)
 mono(home).save(out/'compact-home.png')
 mono(nav).save(out/'short-key.png');mono(standby).save(out/'standby.png')
print(json.dumps({'checked':a.check,'sha256':hashlib.sha256(content.encode()).hexdigest()}))

shelf=Image.new('L',(528,792),255)
text(shelf,'我的书架',32,168,heading)
text(shelf,'左右选书 · Action 阅读 · Back 首页',32,720,normal)
def shelf_labels(labels, width, height, font):
 images=[]
 for label in labels:
  im=Image.new('L',(width,height),255)
  text(im,label,0,0,font);images.append(im)
 return images
shelf_titles=shelf_labels(['续行','导入的书籍'],224,44,bold)
shelf_sources=shelf_labels(['内置书籍','设备存储','TF 卡'],176,36,normal.font_variant(size=20))
shelf_status=[]
for label in ('正在读取书架','TF 卡未就绪'):
 im=Image.new('L',(528,39),255)
 text(im,label,32,0,normal)
 shelf_status.append(im.crop((0,0,528,27)))
error_page=Image.new('L',(528,792),255)
text(error_page,'暂时无法打开这本书',32,210,heading)
text(error_page,'书籍数据或存储暂不可用',32,310,normal)
text(error_page,'返回书架后，可以选择其他书籍',32,360,normal)
text(error_page,'Action 重试 · Back 返回书架',32,700,normal)
reading='/* GENERATED by tools/generate-interaction.py. Do not edit. */\n#pragma once\n'
def rle_array(name,im):
 data=mono(im).tobytes();encoded=[];start=0
 if name.startswith(('cb_reading_','cb_nearby_','cb_route_')):
  encoded=pack_bits(data)
  return f'static const unsigned char {name}[]={{'+','.join(str(v) for v in encoded)+'};\n'
 while start<len(data):
  end=start+1
  while end<len(data) and data[end]==data[start] and end-start<65535:end+=1
  n=end-start;encoded.extend([n&255,n>>8,data[start]]);start=end
 return f'static const unsigned char {name}[]={{'+','.join(str(v) for v in encoded)+'};\n'
reading += rle_array('cb_reading_shelf_rle',shelf)
reading += ''.join(rle_array(f'cb_reading_shelf_status_{i}',im) for i,im in enumerate(shelf_status))
reading += array('cb_reading_shelf_titles',shelf_titles)+'\n'
reading += array('cb_reading_shelf_sources',shelf_sources)+'\n'
reading += rle_array('cb_reading_error_rle',error_page)

menu=Image.new('L',(528,792),255)
text(menu,'阅读菜单',32,128,heading)
for i,label in enumerate(['目录','语音批注','书籍信息','分享当前章节','分享整本书','接收附近的书籍','切换全屏','回看本次批注']):text(menu,label,70,220+i*66,bold)
text(menu,'左右选择 · Action 打开 · Back 返回',32,720,normal)
reading+=rle_array('cb_reading_menu_rle',menu)
info=Image.new('L',(528,792),255)
text(info,'书籍信息',32,128,heading)
text(info,'本书已保存在设备，离线可读',32,225,normal)
text(info,'阅读位置',32,310,bold)
text(info,'版本',32,440,bold)
text(info,'Back 返回阅读菜单',32,720,normal)
reading+=rle_array('cb_reading_info_rle',info)
upload_hints=[]
for label in ['Action · 上传原书到私人书架','Action · 仅上传已安装书页']:
 im=Image.new('L',(464,44),255)
 text(im,label,0,0,normal)
 upload_hints.append(im)
reading+=array('cb_reading_upload_hint',upload_hints)+'\n'
nearby_templates=[]
for label,detail in [('附近分享','正在准备，请稍候'),('选择附近设备','左右选择 · Action 连接'),('确认分享','核对双方相同的 6 位数字'),('正在传输','传输完成前请保持两台设备靠近'),('传输完成','书籍已完整保存'),('分享已取消','没有继续扫描或发送'),('暂时无法分享','请查看错误信息后重试'),('等待附近设备','请在另一台设备开始分享或接收'),('书籍需要更新','请在电脑重新排版后再分享')]:
 im=Image.new('L',(528,792),255)
 text(im,label,32,128,heading);text(im,detail,32,198,normal)
 text(im,'Back 取消 / 返回',32,720,normal);nearby_templates.append(im)
reading+=''.join(rle_array(f'cb_nearby_ui_{i}',im) for i,im in enumerate(nearby_templates))
reading+='static const unsigned char *const cb_nearby_templates[]={'+','.join(f'cb_nearby_ui_{i}' for i in range(len(nearby_templates)))+'};\n'
reading+='static const unsigned cb_nearby_sizes[]={'+','.join(f'sizeof(cb_nearby_ui_{i})' for i in range(len(nearby_templates)))+'};\n'

reading_header=asset_path(root/'main/reading.generated.h')
if a.check:assert reading_header.read_text(encoding='utf-8')==reading
else:reading_header.write_text(reading,encoding='utf-8',newline='\n')

if not a.check:
 mono(shelf).save(out/'bookshelf-base.png')
 shelf_loading=shelf.copy()
 shelf_loading.paste(tab_strips[4],(0,98))
 shelf_loading.paste(shelf_status[0],(0,269))
 shelf_loading.paste(255,(0,720,528,747))
 mono(shelf_loading).save(out/'bookshelf-loading.png')
 mono(error_page).save(out/'reading-error.png')
 mono(menu).save(out/'reading-menu.png')
 for i,im in enumerate(nearby_templates):mono(im).save(out/f'nearby-{i}.png')

route_labels=['保持原归属','Sparks','Action','待办','自定义页面 1','自定义页面 2','自定义页面 3','自定义页面 4','先同步此条，再更改归属','分类未保存，Action 重试','Action 选择分类']
route_images=[]
for i,label in enumerate(route_labels):
 im=Image.new('L',(528,112),255);d=ImageDraw.Draw(im);d.line((32,0,496,0),fill=0,width=2)
 text(im,label,48,14,bold)
 text(im,'左右继续浏览 · 随时开始下一段' if i==10 else '左右选择 · Action 确认 · Back 跳过' if i<8 else '原音已保存，Back 保持原归属',32,67,normal)
 route_images.append(im)
routing='/* GENERATED by tools/generate-interaction.py. Do not edit. */\n#pragma once\n'
routing+=''.join(rle_array(f'cb_route_{i}',im) for i,im in enumerate(route_images))
routing+='static const unsigned char *const cb_routing_templates[]={'+','.join(f'cb_route_{i}' for i in range(len(route_images)))+'};\n'
routing+='static const unsigned cb_routing_sizes[]={'+','.join(f'sizeof(cb_route_{i})' for i in range(len(route_images)))+'};\n'
routing_header=asset_path(root/'main/routing.generated.h')
if a.check:assert routing_header.read_text(encoding='utf-8')==routing
else:
 routing_header.write_text(routing,encoding='utf-8',newline='\n')
 for i,im in enumerate(route_images):mono(im).save(out/f'category-{i}.png')
