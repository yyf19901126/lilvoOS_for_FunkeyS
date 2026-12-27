# LILVO S

给原版 [FunKey S](https://www.funkey-project.com/) 钥匙扣掌机（全志 V3s、64 MB 内存、240×240 屏）做的小系统，基于主线 Linux 6.18。

[English](README.md)

![BASIC、TTY、NEON 三个主题](docs/images/themes.png)

## 功能

- **一个启动器，12 个平台**：Game Boy、Game Boy Color、Game Boy Advance、NES、Super Nintendo、Mega Drive、Master System、Game Gear、PC Engine、PlayStation、Neo Geo Pocket、WonderSwan；另有 Atari Lynx（没用真游戏测过）。
- **三个主题**：BASIC（纯列表）、TTY（终端）、NEON（一屏一台主机，3D 线框）。
- **合盖就走**：合盖自动存状态并关机，开盖接着玩。
- **浏览器里管理游戏**：插上 USB，打开 `http://lilvo-s.local`（或 `http://10.42.1.1`），加游戏、封面、BIOS，管理存档，装系统更新。不用拔卡。
- **中文和英文**，掌机和网页都有。
- **卡上有两个内核**：新内核连续 3 次没开成功，U-Boot 自动退回上一个。

不带任何游戏和 BIOS，请用自己的。

## 安装

从 [Releases](https://github.com/yyf19901126/lilvoOS_for_FunkeyS/releases) 下载镜像，照[写卡教程](docs/FLASHING.zh.md)做：balenaEtcher 或命令行，Mac 和 Windows 都有。请用另外一张卡，原装卡留着。

想让 AI 帮忙改代码，先让它读 [AGENTS.md](AGENTS.md)。

## 目录

| 目录 | 内容 |
|---|---|
| `launcher/` | 启动器、主题、字体、绘图库、翻译 |
| `emulator/` | libretro 前端，每个内核编成一个静态程序 |
| `cores/` | 上游版本（`cores.txt`）、我们的补丁、编译脚本 |
| `display/` | 显示服务：通过 SPI 推屏（ST7789V），和屏的 TE 信号对齐 |
| `system/` | 按键 / 电池 / 合盖（`lilvo_s_keyd`）、硬件工具、混音器、看门狗、mDNS、存储卡检查 |
| `web/` | 网页服务和 Game Manager 页面 |
| `kernel/`、`u-boot/`、`boot/` | 设备树、内核配置、U-Boot 补丁、启动菜单 |
| `rootfs/` | 盖在基础系统上的文件 |
| `package/` | 做网页更新包 |
| `docs/` | [编译](docs/BUILDING.md)、[硬件](docs/HARDWARE.md) |

## 编译

Ubuntu 24.04 或类似系统：

```
sudo apt install build-essential git gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf
make                  # 第一次会下载并编译所有模拟器内核
make package V=33     # 得到 build/lilvo-s-update-33.tgz，在网页的 System update 里装
```

基础根文件系统（精简的 Debian 13，带 busybox、dropbear、exFAT 工具）太大，不放进 git，作为 `lilvo-s-base-rootfs.tar.xz` 附在发布页，那里也有做好的整卡镜像。做法见 [docs/BUILDING.md](docs/BUILDING.md)。

## 安全

掌机开着 SSH，网页没有密码。两者都只能通过 USB 线访问，但插上线的人就有全部权限。你对自己的机器有 root 权限：`ssh root@lilvo-s.local`，密码 `funkeyfan4`。这个密码是特意公开的，想改就用 `passwd`，以后的更新会保留你自己改的密码。

## 许可证

见 [THIRD_PARTY.md](THIRD_PARTY.md)。snes9x2005 和 PicoDrive 两个内核**不允许商用**。LILVO 自己的代码无偿分享给机友，还没选定正式的许可证。

LILVO S 是独立项目，和 FunKey Project 没有关联。
