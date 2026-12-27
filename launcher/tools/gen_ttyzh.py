# 在 launcher/ 目录里跑：python3 tools/gen_ttyzh.py（改了 i18n.c 之后）
# 从 tty_font12.c（Fusion Pixel 12px，OFL）里挑出 i18n.c 用到的非 ASCII 字，写成 tty_zh12.h（模拟器里不带整个字库）
import re
s=open('tty_font12.c').read(); cps=list(map(int,re.search(r'tty12_cp\[\d+\] = \{(.*?)\}',s,re.S)[1].replace('\n','').strip(',').split(',')))
bm=re.findall(r'\{([^{}]*)\}',s[s.index('tty12_bm['):s.index('tty12_half[')].split('= {',1)[1]); ix={c:i for i,c in enumerate(cps)}
u=sorted({ord(c) for c in open('i18n.c').read().split('Z[][2]')[1] if ord(c)>126}); miss=[chr(c) for c in u if c not in ix]; assert not miss,miss
open('tty_zh12.h','w').write('/* tools/gen_ttyzh.py 生成，不要手改 */\nstatic const struct { unsigned short cp, r[12]; } tty_zh12[%d] = {\n'%len(u)+''.join('{%d,{%s}},\n'%(c,bm[ix[c]].strip(',\n ')) for c in u)+'};\n'); print(len(u),'chars')
