#!/bin/sh
# winboot-gui 安装脚本：用户级二进制 + 系统级提权脚本 + 图标/桌面入口 + sudoers 白名单
set -e
SRC=$(cd "$(dirname "$0")" && pwd)
BIN="$HOME/.local/bin/winboot-gui"
SYS_BIN="/usr/local/bin/winboot"

# 1) 构建（若无现成二进制）
if [ ! -f "$SRC/winboot-gui" ]; then
    gcc -Wall -O2 "$SRC/src/winboot-gui.c" -o "$SRC/winboot-gui" \
        $(pkg-config --cflags --libs gtk+-3.0)
fi

# 2) 用户级二进制与图标
mkdir -p "$HOME/.local/bin" \
         "$HOME/.local/share/applications" \
         "$HOME/.local/share/icons/hicolor/scalable/apps"
install -m 755 "$SRC/winboot-gui" "$BIN"
install -m 644 "$SRC/data/winboot.svg" \
         "$HOME/.local/share/icons/hicolor/scalable/apps/winboot.svg"

# 3) 系统级提权脚本（需 sudo）
sudo install -m 755 "$SRC/scripts/winboot" "$SYS_BIN"

# 4) 桌面入口（Exec 替换为实际绝对路径）
sed "s|@EXEC@|$BIN|" "$SRC/data/winboot.desktop" \
    > "$HOME/.local/share/applications/winboot.desktop"
command -v update-desktop-database >/dev/null 2>&1 && \
    update-desktop-database "$HOME/.local/share/applications" || true

# 5) sudoers 白名单（@USER@ 替换为当前用户）
if [ -w /etc/sudoers.d ] || [ "$(id -u)" = 0 ]; then
    sed "s|@USER@|$(id -un)|" "$SRC/etc/sudoers.winboot" \
        | sudo install -m 440 /dev/stdin /etc/sudoers.d/winboot
    sudo visudo -c >/dev/null && echo "sudoers ok"
else
    echo "sudoers 片段请手动安装："
    sed "s|@USER@|$(id -un)|" "$SRC/etc/sudoers.winboot" \
        | sudo tee /etc/sudoers.d/winboot >/dev/null
    sudo chmod 440 /etc/sudoers.d/winboot && sudo visudo -c
fi

echo "安装完成：$BIN"