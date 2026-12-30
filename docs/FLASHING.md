# Installing LILVO S on a card

Download the image, write it to a microSD card, put the card in your FunKey S. Pick one way to write it:

- [Method 1: balenaEtcher](#method-1-balenaetcher-recommended), a graphical app, recommended
- [Method 2: command line](#method-2-command-line) on a [Mac](#mac) or on [Windows](#windows)

[中文](FLASHING.zh.md)

## Before you start

- **Use a separate microSD card**, 4 GB or larger. **Keep your original card as it is**: put it back and you have the original system again.
- **Writing erases the whole card.** Copy off anything you want to keep.
- You need a card slot or reader that takes microSD.

## Download

1. Open [Releases](https://github.com/yyf19901126/lilvoOS_for_FunkeyS/releases) and download the newest `lilvo-s-….img.zip`.
2. For balenaEtcher, **don't unzip it**. For the command line you unzip it; the commands are below.

The image contains no games and no BIOS files.

## Method 1: balenaEtcher (recommended)

The steps are the same on a Mac and on Windows.

1. Download and install it from [etcher.balena.io](https://etcher.balena.io/).
2. Put the card in the computer and open balenaEtcher.
3. Click **Flash from file** and choose the `.img.zip` you downloaded.
4. Click **Select target** and choose your card. **Check the size** so you don't pick an external drive.
5. Click **Flash!** and enter your computer's password or click Yes when asked.
6. Wait until it has written and checked the card and shows **Flash Complete!**

Your computer may now say it can't read the disk:

- Mac: click **Eject** or **Ignore**, not "Initialize".
- Windows: it offers to format the disk. Click **Cancel**.

This is normal: the card has a Linux partition that your computer doesn't know. Take the card out and go to [First start](#first-start).

## Method 2: command line

> **A wrong disk number erases another drive, and you can't undo it.** Look the number up every time. Don't copy the ones in the examples.

### Mac

1. **Without the card**, open Terminal and run:

   ```
   diskutil list
   ```

2. Put the card in and run it again. The disk that **wasn't there before** is your card, for example `/dev/disk4`. Check its size: a 64 GB card shows about 63.9 GB.

3. Unzip the image (use the name of your download):

   ```
   cd ~/Downloads
   unzip lilvo-s-0.1.0-dev33.img.zip
   ```

   If the file isn't found, your browser may have unzipped it already. Use the `.img` in that folder.

4. Write the card. Replace `N` with your disk number in both lines. Keep the `r` in `rdisk`, it is much faster:

   ```
   diskutil unmountDisk /dev/diskN
   sudo dd if=lilvo-s-0.1.0-dev33.img of=/dev/rdiskN bs=4m
   ```

   Nothing appears while you type your password; press Return after it. There is no progress display; press `Ctrl + T` to see how far it is.

5. A line like `974127104 bytes transferred` means it is done (the number depends on the version). If a message says the disk can't be read, click **Ignore**. Then:

   ```
   diskutil eject /dev/diskN
   ```

If it fails:

| Message | What to do |
|---|---|
| `Resource busy` | Run `diskutil unmountDisk /dev/diskN` again and retry right away |
| `Operation not permitted` | System Settings > Privacy & Security > Full Disk Access: turn on Terminal, reopen it and retry |
| `Permission denied` | `sudo` is missing, or the lock switch on the card adapter is set to LOCK |

### Windows

Windows has no built-in command for writing images, so use our small script [`write-card.ps1`](../tools/write-card.ps1). There is nothing to install. It only writes to USB and SD disks, asks you to confirm, and reads everything back to check it.

1. Download [`write-card.ps1`](../tools/write-card.ps1) (open it and use the download button at the top right) into the same folder as the image, for example Downloads.
2. Right-click Start and choose **Terminal (Admin)** or **Windows PowerShell (Admin)**.
3. Go to that folder and unzip the image (use the name of your download):

   ```
   cd $HOME\Downloads
   Expand-Archive lilvo-s-0.1.0-dev33.img.zip -DestinationPath .
   ```

   If your administrator is a different account, `$HOME` points to that account. Use the full path instead, for example `cd C:\Users\yourname\Downloads`.

4. Put the card in and look up its number:

   ```
   Get-Disk
   ```

   Find your card, check its name and size, and note the `Number` in front.

5. Write the card, with your disk number instead of `N`:

   ```
   powershell -ExecutionPolicy Bypass -File .\write-card.ps1 -Image .\lilvo-s-0.1.0-dev33.img -Disk N
   ```

   It shows the card's name and size. Check them, type the disk number again and press Enter to start.

6. **Done.** means it is finished. If Windows offers to format the disk, click **Cancel**. Eject the card and take it out.

## First start

1. With the console off, put in the new card.
2. Open the lid, or hold MENU for about 1 second.
3. The first start takes longer: the console makes a games partition in the rest of the card. **Don't close the lid or cut the power now.**
4. When the screen says **No games yet**, it is installed.

For Chinese, press MENU to open Settings and change **Language**.

## Adding games

1. Press A on the No games yet screen, or press MENU and open **Settings > Game Manager**.
2. Connect it to your computer with a USB cable that **carries data**.
3. In the computer's browser open <http://lilvo-s.local>, or <http://10.42.1.1> if that doesn't work.
4. Pick a system on the left and drop its games into the page.

The user guide on that page lists the file types and BIOS files for each system. On Windows you need Windows 11, or Windows 10 version 2004 or later.

Once the card is written, **don't put it in a Windows computer to add games**: one wrong click on "Format" erases the system. Use the web page.

## Updating later

You don't need to write the card again. Drop `lilvo-s-update-….tgz` on **System update** on the web page; games and saves stay. Writing the card again erases everything, so first open Saves on the web page and choose Download all.

## Troubleshooting

| Problem | What to do |
|---|---|
| The screen stays black | Turn it off and on again. If it is still black, write the card again or use another card |
| Checking the card fails | Usually the card or the reader. Try another one |
| No files visible on the computer | Normal. After the first start, a Mac shows a disk named `LILVO S` |
| Going back to the original system | Turn the console off and put the original card back |

## Logging in (optional)

With the console on and connected by USB: `ssh root@lilvo-s.local`, password `funkeyfan4`. This password is public. To change it, log in and run `passwd`.
