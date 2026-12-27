# 生成 lilvo-zh.bin：LILVO S 的中日韩字形（界面 + 游戏名）。格式同 DS Micro 的 lilvo-cjk.bin（LVCJK1，4 位灰度）
#   14 px：小字；18 px：列表；24 px：NEON 主页大字（只含常用字 GB2312）。字体 Noto Sans CJK SC（SIL OFL）
#   用法：genzh.py <旧 lilvo-cjk.bin（取字表和拼音首字母）> <输出>
import struct,sys
from PIL import Image,ImageDraw,ImageFont
D='/usr/share/fonts/opentype/noto/NotoSansCJK-%s.ttc'
old=open(sys.argv[1],'rb').read(); px,asc,n,ot,ob=struct.unpack('<HHIII',old[12:28]); ini={}
for i in range(n):
    cp,w,h,ox,oy,adv,it,pad,off=struct.unpack('<IBBbbBBHI',old[ot+16*i:ot+16*i+16]); ini[cp]=it
full=sorted(c for c in ini if not(0x3400<=c<=0x4DBF))          # 不要扩展 A（极生僻）
gb=set()
for a in range(0xA1,0xF8):
    for b in range(0xA1,0xFF):
        try: gb.add(ord(bytes([a,b]).decode('gb2312')))
        except Exception: pass
S=[(14,'Bold',full),(18,'Bold',full),(24,'Black',sorted(gb&set(ini)))]
hd=b'LVCJK1\0\0'+struct.pack('<I',len(S)); pos=12+16*len(S); blobs=[]; hdr=b''
for px,wt,cps in S:
    f=ImageFont.truetype(D%wt,px,index=2,layout_engine=ImageFont.Layout.BASIC); A=round(px*.88); tab=[]; bm=bytearray()
    for cp in cps:
        ch=chr(cp); adv=max(1,min(255,round(f.getlength(ch)))); im=Image.new('L',(px*3,px*3)); ImageDraw.Draw(im).text((px,px+A),ch,font=f,fill=255,anchor='ls'); bb=im.getbbox()
        if not bb: tab.append(struct.pack('<IBBbbBBHI',cp,0,0,0,0,adv,ini[cp],0,len(bm))); continue
        g=im.crop(bb); w,h=g.size; p=g.tobytes(); tab.append(struct.pack('<IBBbbBBHI',cp,w,h,bb[0]-px,bb[1]-px,adv,ini[cp],0,len(bm)))
        for y in range(h):
            r=[(v+8)//17 for v in p[y*w:y*w+w]]+[0]*(w&1); bm+=bytes(r[i]<<4|r[i+1] for i in range(0,len(r),2))
    t=b''.join(tab); hdr+=struct.pack('<HHIII',px,A,len(cps),pos,pos+len(t)); pos+=len(t)+len(bm); pad=-pos%4; pos+=pad; blobs+=[t,bytes(bm),b'\0'*pad]; print(px,len(cps),len(t)+len(bm))
open(sys.argv[2],'wb').write(hd+hdr+b''.join(blobs)); print(pos)
