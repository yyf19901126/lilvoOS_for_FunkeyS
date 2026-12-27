// i18n.h —— 界面语言（24）：英文 / 中文。启动器和模拟器共用；网页自己有一份字典（www/index.html），语言读同一个文件。
//   程序里一律写英文原文，显示前过一下 T()；中文模式下查表，表里没有就照原文显示。平台名、OK、AUTO、主题名不翻。
//   设置存在 /var/lib/fkds/lilvo/s-lang（en / zh），没有这个文件 = 英文。
#pragma once
extern int lang_zh;
void lang_load(void);
void lang_save(void);
const char *T(const char *en);
