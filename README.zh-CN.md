# Neroli

<p align="center"><img src="assets/icon-512.png" width="160" alt="Neroli 橙花"></p>

[English](README.md) | [简体中文](README.zh-CN.md)

## 项目简介

**Neroli 是运行在 Anbernic RG DS 上的 BananaOS 原生 Nintendo 3DS 前端。** 它在
Mali-G52 上运行 Azahar libretro 核心及其 Vulkan 渲染器，并通过自有的
Vulkan + KMS 前端显示 3DS 的上下两块屏幕。

它是一个自包含的应用：启动器、GPU 交接、安装器、游戏选择器、快捷菜单、每游戏
独立存档和设置都属于本项目，而不是通用的 RetroArch 方案。游戏运行期间，它从
Panfrost 接管 GPU，加载与内核匹配的 `mali_kbase.ko` 和随包携带的 Mali 用户态
驱动；退出时（包括发生故障时）始终恢复 Panfrost、时钟和菜单。

名字来自橙花——橙花油的来源，也是 Azahar 得名的花；模拟器核心仍然是 Azahar。

## 技术栈

| 层级 | 技术 |
| --- | --- |
| 平台 | Anbernic RG DS、BananaOS、aarch64 Linux、内核 `7.2.7-banana` |
| 模拟 | Azahar libretro 核心（Citra 分支）、C++、Vulkan 渲染器 |
| 前端 | C、libretro API、Vulkan、DRM/KMS、libdrm、evdev、ALSA |
| GPU | Mali-G52；ARM libmali 29.1.0；自行构建的 Rocknix `mali_kbase.ko`；Panfrost 交接 |
| 输入 | evdev 手柄、下屏触摸、I²C 上的 ICM-42607-P 六轴传感器 |
| 运行 | Python 3 启动器与安装器、Shell 脚本 |
| 构建 | aarch64 GCC 交叉工具链；核心使用 CMake/Ninja |
| UI | 1-bit 位图界面，Pixelify Sans 与 Fusion Pixel 12px |

## 主要功能

- **双屏 Vulkan 输出。** 两块 640×480 面板通过 Mali Vulkan 驱动显示 3DS 画面；
  前端把 DRM dumb buffer 导入为 Vulkan 图像，每块面板三个扫描缓冲，不做 CPU
  拷贝。
- **安全的 GPU 交接。** 启动器先检查内核与模块，再应用性能配置；退出或崩溃后
  都会恢复 Panfrost、时钟和菜单。
- **BananaDS 风格快捷菜单与存档。** 继续、保存、读取、快捷设置、重启、退出；
  每游戏 8 个槽位，带 256×384 截图和相对时间，覆盖、重启、退出前确认；读取时
  显示加载卡片，成功后自动返回游戏。
- **直达核心的设置。** 上下屏独立分辨率、纹理过滤、3DS 机型、区域、语言、CPU
  时钟与 JIT、着色器缓存、音频模拟、输入、触摸、面板布局、帧数显示和低延迟
  模式。值保存在 `userdata/config/neroli.conf` 并实时传给核心。
- **输入、触摸与体感。** 方向键、双摇杆和所有按键经由 evdev 读取；下屏触摸驱动
  3DS 触摸指针；ICM-42607-P 陀螺仪和加速度计由前端直接读取，并带重力校准、
  左右翻转和图形化实时测试页。
- **音画同步的音频。** 声音按模拟视频时钟生成，重采样进 48 kHz ALSA 队列，带
  漂移校正和 xrun 恢复，长时间游玩不会累积音画延迟。
- **游戏架与安装。** 选择器、BananaOS 3DS 货架、SMDH 图标、`gamelist.xml`、
  每游戏独立存档目录、从 `/data/roms/3ds/cia` 安装 `.cia`，以及中文/韩文共享
  字体。`.cia` 文件不会作为游戏显示在货架上。

## 快速开始

**要求：** Anbernic RG DS（Mali-G52，两块 640×480 DSI 面板），运行 aarch64
BananaOS 和内核 `7.2.7-banana`；3DS 游戏放在 `/data/roms/3ds`，CIA 安装包放在
`/data/roms/3ds/cia`。无需单独安装驱动：安装包自带 Mali 内核模块和用户态驱动。

发布二进制不在仓库中。从源码检出开始：

```sh
git submodule update --init --recursive
sh scripts/build-native.sh
sh scripts/build-mali-kbase.sh
sh scripts/build-core.sh
sh scripts/make-package.sh
sh scripts/install-dev.sh
```

较大的本地构建输入和商店打包流程见 [WORKSPACE.md](WORKSPACE.md)、
[docs/package.md](docs/package.md) 和 [docs/mali-kbase.md](docs/mali-kbase.md)。

## 致谢

Neroli 建立在许多项目的工作之上，界面也受益于此前的双屏掌机前端。感谢：

- [Azahar](https://github.com/azahar-emu/azahar) 和
  [Citra](https://github.com/citra-emu/citra)：3DS 模拟器核心与 Vulkan 渲染器。
- [libretro](https://github.com/libretro) 和 RetroArch：libretro API 与相关约定。
- **BananaOS**、**BananaDS**、**SuperDrastic** 和 **ROCKNIXDS Pixel**：宿主
  平台，以及菜单、选择器布局和配色灵感。BananaDS 的字体和菜单是 Neroli 界面的
  参考。
- [ROCKNIX](https://github.com/ROCKNIX/distribution) 和
  [EasyCast](https://github.com/artmanul7/easycast)：Rocknix `mali_kbase` 源码
  和验证过的 libmali 软件包；ARM 与 Rockchip：Mali 用户态驱动和 libmali hook。
- [Pixelify Sans](https://github.com/eifetx/Pixelify-Sans) 和
  [Fusion Pixel](https://github.com/TakWolf/fusion-pixel-font)：界面字体。

完整组件与许可列表见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 文档

- [docs/architecture.md](docs/architecture.md) —— 启动流程、显示、输入、音频和
  失败处理。
- [docs/settings.md](docs/settings.md) —— 所有设置项和环境变量。
- [docs/package.md](docs/package.md) —— 构建、安装器、商店条目和驱动许可。
- [docs/validation.md](docs/validation.md) —— 驱动、显示、输入和音频验证。
- [docs/performance.md](docs/performance.md) —— 性能基准和核心实验。
- [docs/mali-kbase.md](docs/mali-kbase.md) —— 自行构建的 Mali 内核模块。
- [docs/reinstall.md](docs/reinstall.md) —— BananaOS 重装后的恢复。
- [STATUS.md](STATUS.md) 和 [ROADMAP.md](ROADMAP.md) —— 当前状态与里程碑。

## 许可

Azahar 核心为 GPL-3.0-or-later；包内还包含 MIT、BSD、Apache、LGPL、zlib、OFL 等
组件。组件列表和必需声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)；
完整许可文本见 [LICENSES/](LICENSES/)。

应用自身的前端和启动器代码尚无许可文件；再分发前请选择许可（由于核心为
GPL-3.0-or-later，建议使用兼容许可）。自行构建的 `mali_kbase` 内核模块为
GPL-2.0。ARM 用户态 libmali 为专有软件，按 Mali EULA 随包分发；随包 libmali
hook 的 GPL 源码在 [third_party/mali-hook/](third_party/mali-hook/) 和源码包中。
每次复制都应保留 EULA 和通知。对应源码由 `scripts/make-source-package.sh`
生成。
