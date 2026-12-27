# 写卡教程

把 LILVO S 装进 FunKey S：下载镜像，写进一张 microSD 卡，插卡开机。两种写法选一种：

- [方法一：balenaEtcher](#方法一balenaetcher推荐)，图形界面，推荐
- [方法二：命令行](#方法二命令行)，[Mac](#mac) 或 [Windows](#windows)

[English](FLASHING.md)

## 开始之前

- **准备一张另外的 microSD 卡**，4 GB 或更大。**原装卡收好别动**，插回去就能回到原来的系统。
- **写卡会清空整张卡。** 卡里有要留的东西，先拷出来。
- 电脑能读 microSD 的卡槽或读卡器。

## 下载

1. 打开 [Releases](https://github.com/yyf19901126/lilvoOS_for_FunkeyS/releases)，下载最新的 `lilvo-s-….img.zip`。
2. 用 balenaEtcher 的话**不用解压**。用命令行的话要解压，下面有命令。

镜像里没有游戏，也没有 BIOS。

## 方法一：balenaEtcher（推荐）

Mac 和 Windows 步骤一样。

1. 从 [etcher.balena.io](https://etcher.balena.io/) 下载并安装。
2. 把卡插进电脑，打开 balenaEtcher。
3. 点 **Flash from file**，选刚下载的 `.img.zip`。
4. 点 **Select target**，选你的卡。**看清楚容量**，别选成移动硬盘。
5. 点 **Flash!**，按提示输入电脑密码或点"是"。
6. 等它写完并校验完，显示 **Flash Complete!**。

这时电脑可能弹窗说磁盘无法读取：

- Mac：点**推出**或**忽略**，不要点"初始化"。
- Windows：问要不要格式化，点**取消**。

这是正常的，卡里有电脑不认识的 Linux 分区。把卡拔出来，接着看[第一次开机](#第一次开机)。

## 方法二：命令行

> **盘号写错会清掉别的硬盘，而且救不回来。** 每次都要重新看盘号，不要照抄例子里的数字。

### Mac

1. **先不插卡**，打开"终端"，运行：

   ```
   diskutil list
   ```

2. 插上卡，再运行一次。**新多出来的那个**就是你的卡，例如 `/dev/disk4`。核对容量，64 GB 的卡会显示约 63.9 GB。

3. 解压镜像（文件名换成你下载的）：

   ```
   cd ~/Downloads
   unzip lilvo-s-0.1.0-dev32.img.zip
   ```

   如果提示找不到文件，可能是浏览器已经自动解压了，直接用文件夹里的 `.img`。

4. 写卡。把两处 `N` 换成你的盘号，`rdisk` 前面的 `r` 要保留，这样快很多：

   ```
   diskutil unmountDisk /dev/diskN
   sudo dd if=lilvo-s-0.1.0-dev32.img of=/dev/rdiskN bs=4m
   ```

   输入密码时屏幕上不显示字符，输完按回车。写的时候没有进度，按 `Ctrl + T` 可以看写了多少。

5. 出现 `974127104 bytes transferred` 这样的一行就是写完了（数字随版本变）。弹窗说磁盘无法读取的话，点**忽略**。然后：

   ```
   diskutil eject /dev/diskN
   ```

出错时：

| 提示 | 处理 |
|---|---|
| `Resource busy` | 再运行一次 `diskutil unmountDisk /dev/diskN`，马上重试 |
| `Operation not permitted` | 系统设置 > 隐私与安全性 > 完全磁盘访问权限，打开"终端"，重开终端再试 |
| `Permission denied` | 前面漏了 `sudo`；或者卡套侧面的锁拨到了 LOCK |

### Windows

Windows 没有自带写镜像的命令，用仓库里的小脚本 [`write-card.ps1`](../tools/write-card.ps1)，不用装别的软件。它只肯写 USB 或 SD 卡，写之前会让你再确认一次，写完逐块读回来核对。

1. 下载 [`write-card.ps1`](../tools/write-card.ps1)（打开后点右上角的下载按钮），和镜像放在同一个文件夹，例如"下载"。
2. 右键点"开始"，选**终端（管理员）**或 **Windows PowerShell（管理员）**。
3. 进入那个文件夹，解压镜像（文件名换成你下载的）：

   ```
   cd $HOME\Downloads
   Expand-Archive lilvo-s-0.1.0-dev32.img.zip -DestinationPath .
   ```

   如果管理员是另一个账号，`$HOME` 会指向那个账号，请写完整路径，例如 `cd C:\Users\你的用户名\Downloads`。

4. 插上卡，查盘号：

   ```
   Get-Disk
   ```

   找到你的卡，核对名字和容量，记下最前面的 `Number`。

5. 写卡，把 `N` 换成盘号：

   ```
   powershell -ExecutionPolicy Bypass -File .\write-card.ps1 -Image .\lilvo-s-0.1.0-dev32.img -Disk N
   ```

   它会显示这张卡的名字和容量，核对后再输入一次盘号，按回车开始。

6. 显示 **Done.** 就是写完了。Windows 问要不要格式化，点**取消**。弹出卡，拔出来。

## 第一次开机

1. 掌机关机，换上写好的卡。
2. 打开上盖，或按住 MENU 约 1 秒开机。
3. 第一次会用卡上剩下的空间建一个放游戏的分区，比平时慢一些。**这时不要合盖、不要断电。**
4. 屏幕显示 **No games yet**，就装好了。

默认是英文。换中文：按 MENU 打开设置，把 **Language** 改成中文。

## 放游戏

1. 在 No games yet 界面按 A，或者按 MENU 打开 **设置 > 游戏管理**（Settings > Game Manager）。
2. 用**能传数据的** USB 线连接电脑。
3. 电脑浏览器打开 <http://lilvo-s.local>，打不开就用 <http://10.42.1.1>。
4. 左边选平台，把游戏拖进网页。

每个平台支持的文件和 BIOS，看网页里的使用手册。Windows 需要 Windows 11，或 Windows 10 的 2004 及以上版本。

写好之后，**不要再把卡插到 Windows 电脑上放游戏**，点错格式化会清掉系统。用网页就行。

## 以后升级

不用重新写卡。在网页的 **系统升级** 里拖进 `lilvo-s-update-….tgz`，游戏和存档都会留着。重新写卡会清空一切，之前先在网页的"存档"里点"全部下载"。

## 常见问题

| 现象 | 处理 |
|---|---|
| 开机后屏幕一直是黑的 | 关机再开一次。还是黑的就重新写一遍，或换一张卡 |
| 写完提示校验失败 | 多半是卡或读卡器的问题，换一个再试 |
| 电脑上看不到卡里的文件 | 正常。开过一次机后，Mac 上会多出一个叫 `LILVO S` 的盘 |
| 想换回原来的系统 | 关机，把原装卡插回去 |

## 登录系统（可选）

掌机开着、USB 连着电脑时：`ssh root@lilvo-s.local`，密码 `funkeyfan4`。这个密码是公开的，想改就登录后运行 `passwd`。
