<p align="right"><a href="README.md">English</a> | <b>简体中文</b></p>

# zf-topbatt — 在尼康 Zf 顶部显示屏上显示电池电量

一个用于 **尼康 Zf（固件 C 3.01）** 的 [Fenestra](https://github.com/WonderLantern/Fenestra) `.wlm` 模块。
它把机身顶部两位数段码显示屏上的光圈值换成电池电量：

| 电量 | 顶部显示 |
|---|---|
| 100 % | `FL` |
| 10–99 % | 两位数字，例如 `87` |
| 0–9 % | 空格 + 一位数字，例如 ` 7` |
| 尚无有效读数 | `--` |

超出 0–100 范围的读数会被忽略，显示屏保持上一次的有效值。

<p align="center"><img src="docs/images/zf-top-display-84.webp" width="420" alt="装有 zf-topbatt 的尼康 Zf 顶部显示屏显示 84（电量 84 %）"></p>
<p align="center"><em>装有 zf-topbatt 的 Zf 顶部显示屏：电量 84 %。</em></p>

模块只改变这两位字符，不会在背屏、EVF 或 HDMI 输出上绘制任何内容。
它可以和其他模块同时加载，包括单独的背屏 / EVF 电量模块。

> [!WARNING]
> 固件模块在相机固件内以完全权限运行。出错时可能导致相机卡死或崩溃、存储卡损坏，
> 或需要取出电池才能恢复。使用风险由你自行承担；请阅读[免责声明](#免责声明)。

## 要求

- 固件为 **C 3.01** 的尼康 Zf。
- 来自 [WonderLantern/Fenestra](https://github.com/WonderLantern/Fenestra) 的 Fenestra，版本
  `v0.1.0-2-g67ca45f`（提交 [`67ca45f`](https://github.com/WonderLantern/Fenestra/commit/67ca45f4a6d49a095ddf7ddb1dccd5954a56c780)），目标 `zf-c301`。
- 一张 exFAT 格式、带有 Fenestra 使用的 `FENESTRA` 文件夹的存储卡。

模块在做任何改动之前会先检查固件：它读取要挂钩的两个代码字，只有在每个都是预期的
C 3.01 指令（或它自己之前装的挂钩）时才继续。否则它会在自己的页面上显示
"Preflight guard (stock kept)"，不改动相机。

## 安装

1. 从 [Releases](../../releases) 页面下载 `zf-topbatt.wlm`（或按下文自行编译）。
2. 把它复制到存储卡上的 `FENESTRA/zf-topbatt.wlm`。
   在 macOS 上复制时不要带扩展属性，并删除 AppleDouble 文件——Fenestra 会把
   `._zf-topbatt.wlm` 当作模块，只要存在这种文件就拒绝加载模块：
   ```sh
   COPYFILE_DISABLE=1 cp -X zf-topbatt.wlm "/Volumes/<card>/FENESTRA/"
   find "/Volumes/<card>/FENESTRA" -name '._*' -delete
   ```
3. 照常在相机上启动 Fenestra。大约半秒内顶部显示屏就会切换为电池电量。

要停用它，把文件改名为 `zf-topbatt.wlm.disabled`，或使用 Fenestra 的模块管理器。

## 菜单

页面 **Top display battery**（相机上的菜单文字为英文）：

- **Top display**：`Battery %`（电量，默认）或 `Aperture (stock)`（原厂光圈显示）。
  切回光圈后大约半秒内生效。
- **Status**：当前电量值，以及两个挂钩是否都已生效。

该选择在关机后仍会保留。每次更改都会新建一个小文件 `FENESTRA/zftbNNNN.sel`
（例如 `zftb0003.sel`，内容 `zf-topbatt m=0`）；启动时在安装挂钩之前应用编号最新的那个。
Fenestra 的存储卡访问只能新建文件，所以旧文件会保留；你可以在电脑上删除它们（保留最新的一个）。
不关机而只重启模块时，模块沿用内存中的选择。

Fenestra 停止该模块时，模块会把光圈值恢复到显示屏上并移除挂钩。

## 工作原理

在 Zf 上，顶部显示屏由机身微控制器（MCU）驱动。主处理器只向它发送一条"顶部显示状态"消息
（MCU 消息 family 8、kind 5），其中包含要显示的两个字符；微控制器在自己的七段字库中查找
这些字符并驱动显示屏。

模块安装两个单指令挂钩，跳转到一段 408 字节的桩代码。桩代码位于一页未使用、全为零的
DRAM 代码区（`0x4127E000`）：

- **A**——位于构建 kind-5 消息的例程末尾（`0x40FE1698`）：用电量字符覆盖光圈字符。
  这条消息的每一次发送都经过这一个例程，因此在相机更新顶部显示屏的所有模式和状态下
  （拍照和视频、所有曝光模式、菜单、回放、更换镜头和改变光圈）显示的都是电量。
- **B**——位于顶部显示屏的更新判断处（`0x408851E8`）：如果显示屏上的字符与期望的不同，
  它让相机自己的更新循环再发送一次消息。因此新的电量值无需等光圈变化就会出现。
  B 自身从不写内存，显示一致后就不再请求发送。

模块每秒读取两次电量（`BatteryCheckService` 百分比），并通过一个 8 字节的邮箱把两个字符
传给桩代码。详情见 [docs/top-display.zh-CN.md](docs/top-display.zh-CN.md)。

资源：Fenestra 服务 `core.translation`、`core.machine` 和 `card.files`（可选：没有它时不会记住选择），
一个 4 KiB 代码页（`0x4127E000`），不分配内存，使用默认栈。

## 编译

使用上面列出的 Fenestra 版本、AArch64 交叉编译器和 AArch64 版 GNU binutils
（2.42 可复现发布的 `.wlm`）进行编译。

```sh
# 可选：重新生成桩代码头文件（已提交在仓库中），并检查你自己的 EG 中的挂钩位置
python3 tools/generate_payload.py --binutils-prefix aarch64-linux-gnu- --eg /path/to/zf-c301.eg.bin

# 在 Fenestra 源码目录中
mkdir -p modules/zf-topbatt && cp /path/to/zf-topbatt/src/* modules/zf-topbatt/
python3 host/build_sdk_module.py modules/zf-topbatt/module.c \
    --id zf-topbatt --target zf-c301 --output-dir build/zf-topbatt
```

`--eg` 需要一个你从自己的固件中提取的、已解密的 Zf C 3.01 EG 负载；本仓库不包含任何尼康固件。

## 测试状态

| 检查项 | 结果 |
|---|---|
| 挂钩位置、桩代码返回点和顶部显示相关代码与 C 3.01 固件一致 | 通过（`tools/generate_payload.py --eg …`） |
| 镜像中只有一个例程构建 kind-5 消息 | 通过（同一工具） |
| `zf-c301` 的 `.wlm` 包校验 | 通过 |
| zf-qemu，由真实机身 MCU 固件绘制显示屏：激活后挂钩生效；电量取代光圈，并在光圈变化（f/16、f/1.2、f/5.6）、拍照 / 视频切换、打开 / 关闭菜单和回放时保持不变（回放画面显示期间显示屏本身关闭，与原厂固件相同） | 通过 |
| zf-qemu，显示屏段码 `FL`、` 7`、`--`、`42`、`63`（来自强制写入的邮箱值和强制电量读数 100 / 7 / 63）；读数 255 被忽略 | 通过 |
| zf-qemu，"Aperture (stock)"：显示屏恢复为带小数点的 `5.6` | 通过 |
| zf-qemu，记住选择：菜单更改写入 `zftb0000.sel`；关机重启后在安装挂钩前应用；7 个文件中最新的一个生效；模块重启后内存副本优先 | 通过 |
| 尼康 Zf C 3.01 + Fenestra（真机） | 通过 |

## 免责声明

这是一个非官方的独立项目，**与尼康株式会社（Nikon Corporation）以及 Fenestra / WonderLantern
的作者均无关联，也未获得其授权或认可**。"Nikon" 和 "Zf" 是其各自所有者的商标，此处仅用于说明兼容性。

本仓库不包含尼康固件、解密或修改过的固件镜像，也不包含尼康代码；只包含原创源代码、
校验挂钩位置所需的少量指令字和地址，以及文档。相机和固件需由你自行提供。

本软件**按"原样"提供，不附带任何形式的担保**。改变相机固件的行为可能使保修失效、损坏数据
或导致相机故障。任何使用后果由你自行负责。请不要在无法承受故障风险的相机上使用。

## 许可证

[CC BY-NC-SA 4.0](LICENSE)，与 Fenestra 相同，并附带 Fenestra 同样适用的
[商业摄影许可](EXCEPTIONS.md)：你可以用自己的相机将本模块用于有偿的拍照和视频工作，
但不得出售本模块，也不得收费为他人安装。参见 [NOTICE.md](NOTICE.md)。

中英文版本如有出入，以英文版本为准；许可证和法律条款以 `LICENSE`、`EXCEPTIONS.md` 和
`NOTICE.md` 的英文原文为准。
