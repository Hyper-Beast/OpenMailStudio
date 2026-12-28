"""Create an offline, self-contained mail layout specimen. Never sends mail."""
from email.message import EmailMessage
from email.policy import SMTP
from pathlib import Path
import struct
import sys
import zlib

SUBJECT = "OpenMailStudio 渲染对照 01｜字体、表格、图片与附件"
CID = "layout-bars-01@sample.invalid"
HTML = """<!doctype html><html lang="zh-CN"><head><meta charset="utf-8"></head>
<body style="font:11pt 'Microsoft YaHei',Arial,sans-serif;color:#243448">
<p style="font: bold 17pt 'Microsoft YaHei',Arial;color:#183e68;margin:0">邮件排版校样 · 01</p>
<p style="color:#586577">用 Outlook 和 OpenMailStudio 打开收件箱里的同一封信，在相同窗宽、100% 缩放下逐段对照。</p>
<hr>
<p><b>01　字形和段落</b></p>
<p>常规中文 Aa 0123　<b>粗体 Bold</b>　<i>斜体 Italic</i>　<u>下划线</u>　<s>删除线</s><br>
<span style="font:14pt Georgia,serif;color:#8c3c23">Georgia 14pt · Field notes</span> ／
<span style="font:10pt Consolas,monospace;background-color:#fff1aa">ID-0042</span> ／ H<sub>2</sub>O ／ x<sup>2</sup></p>
<p style="margin:12pt 0 4pt">这是一段会随着窗口宽度自动换行的正文。换行后，中文、English words 和数字 12345 不应挤在一起。</p>
<p style="text-align:right">这一段靠右对齐。</p>
<p><b>02　表格和列表</b></p>
<table cellpadding="6" cellspacing="0" border="1" style="border-collapse:collapse;width:90%;border:1px solid #8498aa">
<tr style="background-color:#dcebf6"><th align="left">项目</th><th align="left" colspan="2">检查点（合并两列）</th></tr>
<tr><td rowspan="2" valign="middle">数据 A</td><td>第一行</td><td align="right">1,024.50</td></tr>
<tr><td style="background-color:#e8f3e9">浅绿单元格</td><td align="right">42.00</td></tr></table>
<ol><li>一级编号<ul><li>二级圆点</li><li>第二个子项</li></ul></li><li>恢复一级编号</li></ol>
<p><b>03　内嵌图片和附件</b></p>
<p><img src="cid:layout-bars-01@sample.invalid" width="180" height="36" alt="三条长度不同的蓝绿色横条"></p>
<p>上图来自本封邮件。另有 <b>layout-check.pdf</b> 和 <b>校样数据.csv</b> 两个普通附件。</p>
<p><b>04　签名和引用</b></p>
<p style="margin-bottom:0">Regards,<br><span style="color:#265b79">Mail Layout Desk</span><br>
<span style="font:9pt Arial;color:#657481">Offline rendering specimen</span></p>
<div style="margin-top:16pt;border-top:1px solid #9faab5;padding-top:6pt">
<b>From:</b> 校样组<br><b>Subject:</b> RE: 引用段落示例</div>
<blockquote style="margin:8pt 0 8pt 14pt;padding-left:10pt;border-left:3px solid #5683a4">
<p>这是第一层引用，应当和上方签名分开。</p>
<blockquote style="border-left:2px solid #a1b3bf;padding-left:8pt">这是第二层引用。</blockquote></blockquote>
<p style="color:#586577">— 校样结束 —</p></body></html>"""

def bars():
    def chunk(tag, data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data))
    colors = [(35,91,143),(40,135,140),(99,156,119)]
    raw = bytearray()
    for y in range(36):
        raw.append(0)
        for x in range(180):
            raw.extend(colors[y//12] if y%12<9 and x<(167,116,69)[y//12] else (241,245,248))
    return b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>2I5B',180,36,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw))+chunk(b'IEND',b'')

def proof_pdf():
    stream=b'BT /F1 16 Tf 48 740 Td (OpenMailStudio layout specimen 01) Tj ET'
    objs=[b'<</Type/Catalog/Pages 2 0 R>>', b'<</Type/Pages/Count 1/Kids[3 0 R]>>',
          b'<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]/Resources<</Font<</F1 4 0 R>>>>/Contents 5 0 R>>',
          b'<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>',b'<</Length %d>>\nstream\n'%len(stream)+stream+b'\nendstream']
    doc=bytearray(b'%PDF-1.4\n'); offsets=[]
    for i,obj in enumerate(objs,1):
        offsets.append(len(doc));doc.extend(b'%d 0 obj\n'%i+obj+b'\nendobj\n')
    start=len(doc);doc.extend(b'xref\n0 6\n0000000000 65535 f \n')
    for n in offsets:doc.extend(b'%010d 00000 n \n'%n)
    return bytes(doc)+b'trailer\n<</Size 6/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF\n'%start

def generate(root):
    root.mkdir(parents=True,exist_ok=True)
    sample=EmailMessage(policy=SMTP)
    sample['Subject']=SUBJECT
    sample['X-Unsent']='1'
    sample.set_content("邮件排版校样 01（纯文本备选）。HTML 正文包含四组对照内容。")
    sample.add_alternative(HTML,subtype='html')
    png=bars()
    sample.get_payload()[-1].add_related(png,maintype='image',subtype='png',cid='<'+CID+'>',disposition='inline',filename='layout-bars.png')
    for name,blob,mime in [('layout-check.pdf',proof_pdf(),'application/pdf'),
                            ('校样数据.csv','项目,数量\r\n数据 A,42\r\n'.encode('utf-8-sig'),'text/csv')]:
        (root/name).write_bytes(blob)
        major,minor=mime.split('/')
        sample.add_attachment(blob,maintype=major,subtype=minor,filename=name)
    (root/'layout-bars.png').write_bytes(png)
    (root/'layout-proof.eml').write_bytes(sample.as_bytes())

if __name__=='__main__':
    generate(Path(sys.argv[1]))
