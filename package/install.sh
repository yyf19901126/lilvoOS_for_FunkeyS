#!/bin/sh
# LILVO S 更新包 @N@（@DATE@）。网页的 System update 会解包并运行它；LILVO_ROOT=目录 可以在电脑上试装。
#   需要 dev 22 或以上。装完：网页点 "Power off console"，等屏幕灭了按 MENU 开机。
R=${LILVO_ROOT:-}
export PATH=/opt/fkds/bin:/opt/fkds/bb:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
N=@N@; V="LILVO S @VERSION@ (dev @N@, @DATE@)"; B=$R/var/lib/fkds/backup; F=$R/opt/fkds
[ -n "$R" ] || grep -q "lilvo,funkey-s" /proc/device-tree/compatible 2>/dev/null || { echo "this package is for LILVO S (FunKey S) only"; exit 1; }
cur=$(cat $F/etc/version 2>/dev/null); dev=$(echo "$cur" | sed -n 's/^LILVO S .*(dev \([0-9]*\),.*/\1/p')
[ "${dev:-0}" -ge 22 ] && [ "$dev" -le $N ] || { echo "needs LILVO S dev 22 to $N (this console has: $cur)"; exit 1; }
md5sum -c MD5SUMS > /dev/null 2>&1 || { echo "the package is damaged - upload it again"; exit 1; }
free=$(df -k $F | awk 'END{print $4}'); [ "${free:-0}" -gt 60000 ] || { echo "not enough space on the system partition ($free KB free)"; exit 1; }
put() { cp "files/$1" "$2.new" && chmod $3 "$2.new" && mv "$2.new" "$2" || { echo "installing $1 failed"; exit 1; }; }
mkdir -p $B $F/share $F/www
[ -f $B/fkds_webd.before-$N ] || cp $F/bin/fkds_webd $B/fkds_webd.before-$N
[ -d $B/www.before-$N ] || cp -r $F/www $B/www.before-$N
for d in files/licenses/*/; do d=$(basename $d); mkdir -p $F/share/licenses/$d; for f in files/licenses/$d/*; do put licenses/$d/${f##*/} $F/share/licenses/$d/${f##*/} 644; done; done
put lilvo-zh.bin $F/share/lilvo-zh.bin 644
for f in files/s-emu/*; do put s-emu/${f##*/} $F/s-emu/${f##*/} 755; done
for f in files/www/*; do put www/${f##*/} $F/www/${f##*/} 644; done
for f in files/bin/*; do put bin/${f##*/} $F/bin/${f##*/} 755; done
rm -f "$R/var/lib/fkds/lilvo/rtc-cal" "$R/var/lib/fkds/lilvo/rtc-ref" "$R/var/lib/fkds/lilvo/rtc-taint"      # dev 22–24 用过的走时修正，现在不要了
# 32：默认 root 密码换成新的（见 README）。只换还在用旧默认密码的，自己改过的不动
S=$R/etc/shadow; OLD='$6$zhFFhXoJ8uG7J3if$Suclicig2.dVDy5CbQ0CQSwO7UJhAgc/wIjflYI.mwwgH7cP6UElV9NqgBS5tQQd1eEldhewjeRE4EAhptJwN1'
if [ "$(sed -n 's/^root:\([^:]*\):.*/\1/p' $S 2>/dev/null)" = "$OLD" ]; then
  cp -p $S $S.new && sed "s|^root:[^:]*:|root:$(cat files/root-password):|" $S > $S.new && [ $(wc -l < $S.new) = $(wc -l < $S) ] && mv $S.new $S && echo "root password: changed to the new default" || { rm -f $S.new; echo "root password NOT changed"; }
fi
echo "$V" > $F/etc/version
sync
echo "installed: $V"
echo "now: Power off console, wait for the screen to go dark, then press MENU"
exit 0
