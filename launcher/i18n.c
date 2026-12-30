// i18n.c —— 见 i18n.h。改了这张表要重新跑 tools/gen_ttyzh.py（TTY 游戏内菜单用的小字库只收这里出现的字）
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "i18n.h"
int lang_zh;
#define F "/var/lib/fkds/lilvo/s-lang"
void lang_load(void) {
    char l[8] = ""; const char *e = getenv("LILVO_S_LANG");
    if (e) snprintf(l, sizeof l, "%s", e); else { FILE *f = fopen(F, "r"); if (f) { if (fscanf(f, "%7s", l) != 1) l[0] = 0; fclose(f); } }
    lang_zh = !strcmp(l, "zh");
}
void lang_save(void) { FILE *f = fopen(F ".tmp", "w"); if (!f) return; fprintf(f, "%s\n", lang_zh ? "zh" : "en"); if (!fclose(f)) rename(F ".tmp", F); }
static const char *const Z[][2] = {
    /* 主页、列表 */
    { "Recently Played", "最近玩过" }, { "%d GAME", "%d 个游戏" }, { "%d GAMES", "%d 个游戏" },
    { "No games yet", "还没有游戏" }, { "Press A to open Game Manager and add games from a computer.", "按 A 打开游戏管理，就能用电脑添加游戏。" }, { "ADD GAMES", "添加" },
    /* 游戏管理 */
    { "Game Manager", "游戏管理" }, { "GAME MANAGER", "游戏管理" }, { "CLOSE", "关闭" }, { "or", "或" }, { "Connect to a computer by USB", "用 USB 线连接电脑" }, { "Open this in its browser:", "在电脑浏览器里打开：" },
    { "Waiting for the USB cable", "等待插入 USB 线" }, { "Cable in, no computer found yet", "已插线，还没认到电脑" }, { "Connected to the computer", "已连上电脑" }, { "Page is open on the computer", "电脑上已打开网页" }, { "Receiving files...", "正在接收文件..." }, { "Computer found, no network yet", "认到电脑了，网络还没通" },
    { "Still working. Press B again to stop", "还没传完，再按 B 强制关闭" },
    { "No games here yet", "这里还没有游戏" }, { "Buttons not found", "没找到按键芯片" }, { "No picture", "没有画面" },
    /* 底部按键提示 */
    { "SETTINGS", "设置" }, { "OPEN", "打开" }, { "BACK", "返回" }, { "PLAY", "开始" }, { "CHANGE", "切换" }, { "ADJUST", "调节" }, { "ON/OFF", "开 / 关" }, { "SLOT", "换位置" },
    /* 设置 */
    { "Volume", "音量" }, { "Brightness", "亮度" }, { "Theme", "主题" }, { "Language", "语言 Language" }, { "Systems", "平台" }, { "SYSTEMS", "平台" }, { "%d of %d", "%d / %d" },
    { "Rescan games", "重新扫描游戏" }, { "About", "关于" }, { "ABOUT", "关于" }, { "Power off", "关机" },
    { "%d game found", "找到 %d 个游戏" }, { "%d games found", "找到 %d 个游戏" }, { "Turn AUTO off first", "请先关掉 AUTO" }, { "Keep at least one system", "至少要留一个平台" },
    { "ON", "开" }, { "OFF", "关" },
    /* 关于 */
    { "System", "系统" }, { "Build", "版本" }, { "Games", "游戏" }, { "Free space", "剩余空间" }, { "Battery", "电池" }, { "  charging", "  充电中" }, { "Web (USB)", "网页 (USB)" },
    /* 开游戏 */
    { "Resume", "接着玩" }, { "Start game", "从头开始" }, { "Resuming...", "正在恢复..." }, { "Loading...", "正在载入..." },
    { "Saved in slot %d", "存档位 %d" }, { "Saved when you quit", "退出时的存档" }, { "  -  %d h %d min", "  -  %d 小时 %d 分" }, { "  -  %d min", "  -  %d 分钟" },
    { "%s emulator not installed yet", "还没装 %s 模拟器" }, { "Could not start the game", "没能打开游戏" }, { "%s emulator could not start", "%s 模拟器没能启动" },
    { "This game could not be loaded", "这个游戏读取失败" }, { "The .bin file is missing", "缺少 .bin 文件" }, { "This is a BIOS, not a game", "这是 BIOS，不是游戏" }, { "The disc image is incomplete", "光盘镜像不完整" }, { "Not a PlayStation disc image", "不是 PS1 光盘镜像" }, { "The game stopped (code %d)", "游戏意外停止 (代码 %d)" },
    /* 游戏内菜单 */
    { "Continue", "继续游戏" }, { "Save state", "存档" }, { "Load state", "读档" }, { "Screen", "画面" }, { "Exit game", "退出游戏" },
    { "SLOT %d", "位置 %d" }, { "SLOT %d  EMPTY", "位置 %d  空" }, { "FIT", "等比" }, { "FULL", "全屏" }, { "DON'T SAVE", "不存档" }, { "SAVE FIRST", "先存档" },
    { "Saving", "正在存档" }, { "Save failed", "存档失败" }, { "This slot is empty", "这个位置是空的" }, { "Load failed", "读档失败" },
    { "SAVED", "已存档" }, { "LOADED", "已读档" }, { "RESUMED", "已恢复" }, { "Could not resume - started normally", "恢复失败，已从头开始" },
    /* 按键服务发来的电量提醒（keyd 只写英文，显示时再翻） */
    { "Battery 5%. Plug in now", "电量 5%，请马上充电" }, { "Battery 10%. Plug in to charge", "电量 10%，请充电" }, { "Battery empty. Powering off", "电量用完，正在关机" },
    /* TTY 主题的零碎 */
    { "Started display service", "显示服务已启动" }, { "Started key service", "按键服务已启动" }, { "Mounted game card", "游戏卡已挂载" }, { "Loaded game list", "游戏列表已读取" },
    { " no picture ", " 没有画面 " }, { " Loading", " 正在载入" }, { "volume", "音量" }, { "brightness", "亮度" },
};
const char *T(const char *en) {
    if (!lang_zh || !en) return en;
    for (unsigned i = 0; i < sizeof Z / sizeof *Z; i++) if (!strcmp(Z[i][0], en)) return Z[i][1];
    return en;
}
