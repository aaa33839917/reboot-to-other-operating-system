# reboot-to-other-operating-system

reboot to other operating system —— Windows / Linux 双启（以及任意 EFI 启动项）的**一次性启动切换**桌面工具。
基于 `efibootmgr` 的 `BootNext`：只生效一次，重启后自动恢复原启动顺序，不需要改 `BootOrder`。

> 实现命名：GUI 二进制 `winboot-gui`，root 侧提权脚本 `/usr/local/bin/winboot`。

![收起态](docs/screenshot-collapsed.png)

## 特性

- **自动识别启动项**：解析 `efibootmgr`，按 family 分类（windows / linux / macos / android / ios / 其他标签），按 `BootOrder` 去重。
  - ≥3 个 family：胶囊（pill）选择条；
  - =2 个 family：问句「是否一次性启动到 X？」+ [设置并重启] / [取消]；
  - =1 个 family：仅信息文本。
- **启动项列表可折叠**：默认收起（窗口紧凑贴内容，无留白）；展开后列表带滚动条，右上角[复制]按钮把 `efibootmgr` 全文送剪贴板；折叠条内部承载复制按钮，收起即隐藏。
- **单实例锁**：按桌面会话（`WAYLAND_DISPLAY` → `DISPLAY` → `XDG_SESSION_ID`）`flock` 加锁，同会话重复启动静默退出；不同会话互不影响。
- **权限分离**：GUI 进程不持有 root；提权只经 `sudo -n` 调 `/usr/local/bin/winboot`（sudoers NOPASSWD 白名单，见 `etc/sudoers.winboot`）。
- **窗口行为**：宽度固定 560；高度贴内容自然高，展开/收起自动长高缩回。

## 架构

```
winboot-gui (GTK3, 无特权)
   │  sudo -n /usr/local/bin/winboot --bootnext <id> [--reboot]
   ▼
/usr/local/bin/winboot (bash, root)
   │  efibootmgr --bootnext <id> [--create ...]
   ▼
UEFI NVRAM
```

## 构建

依赖：`gcc`、`gtk+-3.0`、`efibootmgr`（运行期）。

```sh
gcc -Wall -O2 src/winboot-gui.c -o winboot-gui $(pkg-config --cflags --libs gtk+-3.0)
```

调试布局时可用 `WINBOOT_DEBUG=1 winboot-gui`，stderr 打印各子控件自然高。

## 安装

```sh
./install.sh
```

`install.sh` 做四件事（见脚本注释）：

1. 二进制装到 `~/.local/bin/winboot-gui`；
2. `scripts/winboot` 装到 `/usr/local/bin/winboot`（需 sudo）；
3. 图标装到 `~/.local/share/icons/hicolor/scalable/apps/winboot.svg`，生成 `~/.local/share/applications/winboot.desktop`（Exec 替换为实际绝对路径）；
4. sudoers 片段（`etc/sudoers.winboot`，`@USER@` 替换为当前用户）装到 `/etc/sudoers.d/winboot` 并 `visudo -c` 校验。

sudoers 片段内容：

```
@USER@ ALL=(root) NOPASSWD: /usr/local/bin/winboot, /usr/local/bin/winboot *
```

## 使用

- 桌面图标 / 应用菜单启动 → 问句区点 [设置并重启]（写 BootNext 后立即重启）或 [取消]。
- 命令行等价：`sudo /usr/local/bin/winboot --bootnext Boot0001 --reboot`。

## 许可

[![License: MITNC-1.1](https://img.shields.io/badge/License-MITNC--1.1-red.svg)](https://github.com/the-shop/mitnc/blob/v1.1/LICENSE)

**MITNC-1.1**（MIT + No Capture License，源码可用许可，非 OSI 认证）：对除 Excluded Party 之外的所有人授予 MIT 式权利（使用/复制/修改/合并/发布/分发/再许可/出售）；NC = No Capture，**不是** Creative Commons 的 NonCommercial——商用、fork、转售对未排除实体完全免费。排除对象为"训练公开知识后锁死公开研究或 VIP 门控前沿模型"的 AI 实验室（ Conduct-based，30 天纠正自动恢复权利）。保留全部 TDM 权（EU 2019/790 Art. 4(3)）。全文见 [LICENSE](LICENSE)（SPDX: `LicenseRef-MITNC-1.1`）。