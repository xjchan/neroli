# Neroli

<p align="center"><img src="assets/icon-512.png" width="160" alt="Neroli 橙花"></p>

[English](README.md) | [简体中文](README.zh-CN.md)

**Neroli 是 BananaOS 上的 Nintendo 3DS 前端。** 它在 Mali GPU 上运行 **Azahar**
libretro 核心的 Vulkan 渲染器，并通过自有的 Vulkan + KMS 前端把 3DS 的上下两块
画面显示出来。游戏运行期间，它把 GPU 从 Panfrost 手中接管：卸载 Panfrost、加载
与内核匹配的 `mali_kbase.ko`，并使用随包携带的 Mali 用户态 Vulkan 驱动；退出时
（包括发生故障时）重新加载 Panfrost 并恢复时钟配置。

Neroli 是商店应用，而不是安装在 `/usr/lib/peel` 下的 libretro 核心：启动器、驱动
交接、安装器、游戏选择器、快捷菜单、设置和退出路径都是它自己的。名字来自橙花
——酿造橙花油的花，也是 Azahar 得名的花（az-zahr，“花”）；模拟器核心仍然是
Azahar。

## 特性

- **双屏，一条 GPU 路径。** `neroli` 把核心的 400×480 画面显示在 RG DS 的两块面板
  上：上屏缩放到 640×384 并留黑边，显示在 DSI-2；下屏以 640×480 显示在 DSI-1。
  前端把 DRM dumb buffer 作为 Vulkan 图像导入，在 GPU 上完成 blit；每块面板有三
  个扫描输出缓冲，上一帧的翻转不再占用渲染路径。没有 CPU 拷贝；默认路径增加一帧
  显示延迟。
- **Mali 上的 Vulkan。** Azahar 的 Vulkan 渲染器通过随包携带的 Mali 用户态驱动
  （libmali 29.1.0）和 Neroli 自行构建的 `mali_kbase.ko` 运行在 Mali-G52 上；
  内核模块来自 Rocknix 源码，关闭了 runtime PM。构建里禁用了两个在当前 libretro
  加载器上入口点为空的扩展，核心的 GPU 命令解码线程默认开启。
- **安全的驱动交接。** `run.py` 在卸载任何模块前检查 aarch64 和模块的 vermagic，
  所以 BananaOS 更换内核时会给出明确拒绝，而不是黑屏。它应用性能配置（CPU
  governor、GPU 最高 800 MHz），并在 `finally` 路径中卸载 `mali_kbase`、恢复
  Panfrost 和时钟限制。前端崩溃也走同一条清理路径。
- **BananaDS 风格快捷菜单。** 功能键（Menu/F）或 Select+Start 会暂停游戏，并在
  两块面板上打开菜单：继续游戏、保存游戏、读取游戏、快捷设置、重启游戏、退出游戏
  以及亮度行。它自行读取手柄和下屏触摸；保存/读取有 8 个槽位，带 256×384 截图和
  日期；覆盖已用槽位、重启和退出都会先询问。R 键仍留给游戏。
- **每游戏独立存档槽。** 每个游戏在 `userdata/states/<rom-name>-<hash>/` 下有 8
  个槽位。306 MB 的存档保存约需 2.5 s，读取约需 3.8 s（zstd，四个工作线程）；旧
  的共享槽位会移入第一个游戏的目录。
- **设置直达核心。** 应用内设置界面同时修改核心的 libretro 变量和前端的选项：
  上下屏分辨率可独立设置（下屏默认 1×）、纹理过滤、3DS 机型、区域、系统语言、CPU
  频率/JIT、着色器缓存、音频模拟、右摇杆模式、死区、触摸光标、交换面板、拉伸、
  帧数显示和低延迟模式。值写入 `userdata/config/neroli.conf`，核心会重新读取；
  JIT 和机型改动需要重启游戏。界面文字跟随 BananaOS 的系统语言（`zh-*` 为中文，
  其余为英文；`NEROLI_LANG` 可覆盖）。
- **操作、触摸与音频。** 方向键、两个摇杆、按键和 Start/Select 都直接从 evdev
  读取；摇杆范围会缩放到核心的 ±32767。下屏触摸驱动 `RETRO_DEVICE_POINTER` 和
  核心的准星，快捷菜单与设置界面也能点按。音频重采样到 48 kHz 后进入 ALSA 队列
  （默认 170 ms，低延迟模式 85 ms），带漂移校正和 xrun 恢复。
- **原生货架集成。** 安装器写入运行时、应用货架磁贴、3DS 货架的 `run` 行和
  `[3ds]` 扩展，并一次性迁移 Peel 的存档/系统文件。3DS 货架直接启动游戏；应用
  货架磁贴在未带游戏时会启动唯一游戏或打开选择器。启动时还会提取 SMDH 图标并写入
  `gamelist.xml` 供货架使用。
- **CIA 安装与共享字体。** 选择器会把 `.cia` 安装到模拟 NAND；`INSTALL CIA...`
  安装 `/data/roms/3ds/cia` 中的所有 `.cia`。放在 `roms/3ds/fonts/` 的
  `shared_font.bin` 会在启动时安装并被核心优先使用，中文/韩文汉化无需 SSH。加密
  CIA 会被拒绝。

## 要求

- 带两块 640×480 DSI 面板的 Anbernic RG DS，运行 aarch64 版 BananaOS，内核
  `7.2.7-banana`（在 BananaOS 0.7.0 上验证）。包内的 Mali 内核模块按该内核构建；
  BananaOS 更换内核后，启动器会拒绝启动，直到构建出匹配的模块。
- 无需另行安装驱动：应用包同时携带 Mali 内核模块和用户态 `libmali`。用户态
  驱动是 ARM 的专有驱动，按 Mali EULA 随包分发；许可文本和通知已包含在包中。
- 3DS 转储放在 `/data/roms/3ds`（`.3ds`、`.cci`、`.cxi`），`.cia` 安装包放在
  `/data/roms/3ds/cia`。加密的 CIA 必须先解密。

## 安装

安装包是没有顶层目录的商店载荷，由它自己的安装器（`neroli_update.py --setup`）
完成实际安装。`store/` 中的商店条目指向这个安装器，所以商店安装和手动安装执行同一
套代码。安装器会：

- 把 `runtime/<version>` 复制到 `/data/banana/neroli`，更新 `current` 并把旧版本
  保留在 `previous`；
- 创建 `userdata/{save,system,config,home,data,logs}`，不覆盖已有文件；
- 写入应用货架磁贴（`/data/store/tiles/Neroli.sh`、其 `gamelist.xml` 条目和图片）
  以及 3DS 货架切换（`[3ds] run = ...` 和 `ext`）；
- 一次性复制 Peel 的存档/系统文件，不覆盖已有文件，并留下 `.peel-migrated` 标记。

从源码构建并安装：

```sh
sh scripts/make-package.sh
sh scripts/install-dev.sh
```

`install-dev.sh` 通过 SSH 把包复制到手持设备并运行安装器。设备默认是
`root@192.168.1.121`，可用 `DEVICE=...` 或 `KEY=...` 修改。本地商店测试和目录
条目见 [store/README.md](store/README.md) 和 [docs/package.md](docs/package.md)。

3DS 货架启动器是 `/data/banana/neroli/neroli-3ds`。安装器把
`/data/banana/systems.conf` 指向它，并让货架把原生转储（`.3ds`、`.cci`、`.cxi`、
`.cia`）与 Pocket Native 的 `.sh` 启动器列在一起；后者会交回镜像自带的
`run-3ds`。菜单只在启动时读取系统列表，所以切换后要重启菜单。要恢复 Peel：

```sh
python3 "/data/banana/neroli/runtime/$(cat /data/banana/neroli/current)/neroli_update.py" --revert-3ds
```

## 使用

### 启动与选择器

从 3DS 货架选择的游戏会直接传给 Neroli。应用货架磁贴不带游戏参数：如果启动器只找到
一个游戏，就直接启动它，否则打开选择器。

选择器列出 `/data/roms/3ds` 中的 `.3ds`、`.cci`、`.cxi` 和 `.cia` 文件。它的第
一行 `INSTALL CIA...` 会安装 `/data/roms/3ds/cia` 中的所有 `.cia`；在列表中选中
的 `.cia` 会被安装而不是启动。UP/DOWN 选择，A 启动或安装，START 打开设置界面，
B 或功能键返回菜单。

### 游戏内快捷菜单

功能键（Menu/F）或 Select+Start 会暂停游戏，并在两块面板上打开快捷菜单：继续
游戏、保存游戏、读取游戏、快捷设置、重启游戏、退出游戏以及亮度行。方向键移动，
A 确认，B 或 Start 返回，功能键关闭。保存和读取有 2×4 共 8 个槽位，每槽显示
256×384 截图和日期；覆盖已用槽位、重启和退出都会先询问。快捷设置包含音量（ALSA
`Master`）、亮度（两块面板的背光）和游戏设置。

### 设置

设置界面可从选择器按 START 打开，或在游戏中通过 快捷菜单 → 快捷设置 → 游戏设置
打开。UP/DOWN 选择行，LEFT/RIGHT 或 A 修改值，B 保存并关闭。它也响应下屏点按。
文件为 `userdata/config/neroli.conf`（每行一个 `key = value`）；核心会收到重新
读取变量的通知，所以大多数选项下一帧生效。

列表覆盖上下屏独立分辨率、纹理过滤、3DS 机型、区域、系统语言、CPU 频率、CPU
JIT、着色器缓存、音频模拟、右摇杆模式、死区、触摸光标、交换面板、拉伸、帧数显示和
低延迟模式。`语言` 行设置的是**被模拟的 3DS** 的语言；应用自身文字则跟随 BananaOS
的系统语言。

界面字符串在 `vk_kms.c`，字形表在 `ui_font.h`。修改字符串后，用下面的命令重新
生成字形表：

```sh
python3 scripts/make-ui-font.py
```

它使用 Pixelify Sans（拉丁字符）和 Fusion Pixel 12px（中文），只包含字符串实际
用到的字符；两种字体均为 SIL OFL 1.1。

### 操作

| 输入 | 作用 |
|---|---|
| 方向键 | 3DS 方向键 |
| 左摇杆 | 3DS Circle Pad（evdev 范围缩放到 ±32767） |
| 右摇杆 | C 摇杆，或按右摇杆设置作为触摸指针 |
| A/B/X/Y、L/R、Start/Select | 3DS 的对应按键 |
| 下屏触摸 | 3DS 触摸屏指针；快捷菜单和设置界面可点按 |
| 功能键（Menu/F）或 Select+Start | 在游戏中打开快捷菜单 |

在选择器中，UP/DOWN 选择，A 启动，START 打开设置，B 返回。默认触摸设备是
`fe5e0000.i2c` 上的 Goodix；`NEROLI_TOUCH` / `VK_KMS_TOUCH` 可选择其他节点。

默认显示路径比核心晚一帧（约 16.7 ms）。低延迟模式会等待当前帧的 blit 并立即翻转，
同时把 ALSA 缓冲减半到 85 ms，代价是错过 vblank 时可能重复一帧。
`NEROLI_AUDIO_MS` 和 `NEROLI_AUDIO_FILL` 覆盖音频缓冲和目标队列；见
[docs/settings.md](docs/settings.md)。

### CIA 安装与共享字体

把 CIA 文件放在 `/data/roms/3ds/cia`，然后在选择器中选择 `INSTALL CIA...` 全部
安装，或在列表中直接选一个 `.cia`。传给 `run.py` 的 `.cia` 参数会被安装，然后直接
退出，不启动游戏。安装写入模拟 NAND，可用于更新、DLC 和系统标题。加密 CIA 会被
拒绝，必须先解密。

Azahar 内置的共享字体只有拉丁/日文。部分中文和韩文汉化需要主机字体：把字库工具的
`shared_font.bin` 放到 `roms/3ds/fonts/shared_font.bin`（或
`roms/3ds/shared_font.bin`），启动一次 Neroli。`run.py` 会校验它，并安装到
`userdata/system/shared_font.bin` 和核心的 sysdata；核心会优先使用它而不是内置
字体。也可以直接放在 `userdata/system/shared_font.bin`。

### 存档与日志

所有用户可见数据都在 `/data/banana/neroli/userdata` 下：

- `save/` —— 核心的存档目录（`NEROLI_SAVE`）；
- `system/` —— 系统文件，包括已安装的共享字体（`NEROLI_SYSTEM`）；
- `config/neroli.conf` —— 设置；
- `states/<rom-name>-<hash>/` —— 每游戏独立的存档槽目录（`slotN.state`、
  `slotN.pic`）；
- `home/`、`data/` —— 核心的 XDG 目录；
- `logs/` —— `run-*.log` 和 `frontend-*.log`。

更新保留 `userdata`。启动器保留最近 10 个启动日志和 5 个前端日志。Peel 的
`save/` 和 `system/` 文件由安装器一次性复制，且不覆盖 Neroli 已有的文件。

## 工作原理

```text
run.py
  ├─ 检查 aarch64 和 Mali 模块的 vermagic
  ├─ rmmod panfrost → insmod mali_kbase.ko → /dev/mali0
  ├─ 应用性能配置（CPU governor，GPU 800 MHz）
  ├─ 启动 neroli（Vulkan + KMS 前端）→ Azahar 核心（运行在 libmali 上的 Vulkan）
  └─ finally：rmmod mali_kbase → 恢复 Panfrost 和时钟
```

- `neroli` 在 Vulkan 设备创建前取得 DRM master：libmali 会在创建设备时自己占用，
  之后再请求会失败。
- Mali ICD 能导入 dma-buf，但不能导出。前端把 DRM dumb buffer 注册为 `ABGR8888`，
  用 `VK_EXT_external_memory_dma_buf` 导入，然后在 GPU 上把核心画面 blit 进去。
  每块面板三个缓冲，晚一帧翻转。
- Vulkan 队列与核心的 GPU 工作线程共享；前端的 `lock_queue`/`unlock_queue` 回调
  是真正的互斥锁。
- ARM 构建为这套 libretro 加载器禁用了 `VK_KHR_timeline_semaphore` 和
  `VK_EXT_external_memory_host`；核心的 GPU 解码线程（`NEROLI_GPU_DECODER=1`）
  默认开启。清除陈旧 GPU 写入页的补丁 0017 也已默认开启；
  `NEROLI_READ_CLEAR_WRITTEN=0` 恢复旧行为。
- 内核不匹配时不碰任何模块。加载失败会恢复 Panfrost；前端崩溃会经 `SIGSEGV`
  处理器退出，并由启动器的清理路径恢复。

细节和测量见 [docs/architecture.md](docs/architecture.md)、
[docs/validation.md](docs/validation.md)、[docs/performance.md](docs/performance.md)
和 [patches/README.md](patches/README.md)。

## 构建

发布用二进制不在仓库中。完整构建使用 `output/vulkan-feasibility/` 下的 aarch64
工具链、libretro 头文件和宿主工具，以及 `third_party/azahar` 子模块中的 Azahar
核心 fork；构建 Mali 内核模块需要 `.work/mali-kbase/` 下的 Linux 与 Rocknix
`mali_kbase` 源码树；随包的用户态驱动来自 `output/vendor-gpu/mali/lib/`。这些
大体积输入不被 Git 跟踪；见 [WORKSPACE.md](WORKSPACE.md) 和
[docs/mali-kbase.md](docs/mali-kbase.md)。构建前先初始化核心子模块：
`git submodule update --init --recursive`。

```sh
sh scripts/build-native.sh          # build/vk_kms 和测试程序
sh scripts/build-mali-kbase.sh      # 自行构建的 mali_kbase.ko（7.2.7-banana）
sh scripts/build-core.sh            # LTO Azahar 核心（约 16 分钟）
LTO=0 sh scripts/build-core.sh      # build/core 中的非 LTO 核心
sh scripts/make-package.sh          # dist/neroli-<version>-bananaos-aarch64.tar.gz
sh scripts/make-source-package.sh   # dist/neroli-<version>-source.tar.gz
```

`make-package.sh` 需要 `artifacts/mali-kbase/` 中关闭 runtime PM 的模块（或设置
`MALI_KBASE=...`）以及 `output/vendor-gpu/mali/lib/` 中的用户态驱动（或设置
`MALI_LIB=...`）。两者都会打包进应用包；用户态驱动适用 ARM 的 Mali EULA。

无需设备的测试：

```sh
python3 scripts/test-compat.py
python3 scripts/test-3ds-conf.py
python3 scripts/test-package.py
```

设备辅助脚本（手持设备默认 `root@192.168.1.121`）：

```sh
sh scripts/verify-driver.sh                 # 10 帧驱动冒烟测试
sh scripts/probe-teardown.sh                # 卸载探针
sh scripts/run-kms.sh                       # 前端在两块面板上运行
sh scripts/install-dev.sh                   # 安装应用包
sh scripts/test-launcher.sh                 # 带游戏的启动器测试
sh scripts/test-tile.sh [--down]            # 磁贴、选择器、游戏
sh scripts/bench-mk7-2x.sh                  # 可重复的 MK7 帧时间测试
```

要在不替换已安装核心的情况下测试候选核心，把 `NEROLI_CORE_CANDIDATE` 指向它；
`run.py` 会检查它是否是 >= 1 MiB 的 ELF，缺失或损坏时回退到已安装的
`neroli_vk.so`：

```sh
NEROLI_CORE_CANDIDATE=/data/banana/neroli/userdata/candidate/neroli_vk.so \
GAME="/data/roms/3ds/Mario Kart 7-decrypted.cci" sh scripts/test-launcher.sh
```

BananaOS 重装后，见 [docs/reinstall.md](docs/reinstall.md) 和
`scripts/reinstall-after-bananaos.sh`。

## 当前状态与限制

截至 2026-12-17，应用已安装并运行在 Anbernic RG DS 的 BananaOS 0.7.0、内核
`7.2.7-banana` 上：

- 两块面板、输入、音频、触摸、快捷菜单、存档槽、设置、选择器、CIA 安装和共享字体
  均可工作；前端和核心干净退出并恢复 Panfrost。
- 应用包同时携带 Mali 内核模块和用户态驱动：安装后的 10 帧测试从
  `runtime/0.1.0/` 加载 `mali_kbase.ko` 和 `libmali`（VK_DRIVER: Mali-G52
  29.1.0），退出码为 0 并恢复 Panfrost；不再需要安装 EasyCast。
- Mario Kart 7 2x/1x 的实机测量为 p50 16.7 ms、p95 16.8–17.1 ms；30 分钟压力
  测试保持 p95 16.94 ms 并干净退出。正式的 16.7 ms p95 目标和 LTO 压力测试/PGO
  仍未完成。
- 首帧约需 230 ms 创建管线；首次使用纹理或着色器仍会卡顿
  （[issues/0005](issues/0005-texture-hitches.md)）。
- 还没有公开的商店发布或更新界面；目录条目目前只在本地
  （[issues/0004](issues/0004-store-release.md)）。
- Mali 用户态驱动已按 Mali EULA 随包分发；启动器和安装器不再在应用运行时中
  查找 EasyCast。
- BananaOS 镜像里仍有 Peel，恢复出厂的卡会回到 Peel
  （[issues/0003](issues/0003-3ds-shelf-hook.md)）。

完整历史和逐项测试结果见 [STATUS.md](STATUS.md)；里程碑见
[ROADMAP.md](ROADMAP.md)。

## 文档

- [STATUS.md](STATUS.md) —— 当前状态、未完成项和历史。
- [ROADMAP.md](ROADMAP.md) —— 里程碑。
- [WORKSPACE.md](WORKSPACE.md) —— 工作区布局和构建输入。
- [docs/architecture.md](docs/architecture.md) —— 启动流程、显示和失败行为。
- [docs/validation.md](docs/validation.md) —— 驱动、显示、输入和音频验证。
- [docs/performance.md](docs/performance.md) —— 对照 Peel 的基准和核心实验。
- [docs/settings.md](docs/settings.md) —— 所有设置项和环境变量。
- [docs/package.md](docs/package.md) —— 打包、安装器、商店条目和驱动许可。
- [docs/mali-kbase.md](docs/mali-kbase.md) —— 自行构建的 Mali 内核模块。
- [docs/bottom-screen-1x.md](docs/bottom-screen-1x.md)、
  [docs/pica-threading.md](docs/pica-threading.md)、
  [docs/reinstall.md](docs/reinstall.md) —— 下屏分辨率工作、渲染线程笔记和重装
  恢复。
- [patches/README.md](patches/README.md) —— 核心补丁。
- [store/README.md](store/README.md) —— 商店目录条目和本地商店测试。
- [third_party/mali-hook/README.md](third_party/mali-hook/README.md) —— 随包
  Rockchip libmali hook 的源码与来源。

## 许可

Azahar 核心为 GPL-3.0-or-later；包内还包含 MIT、BSD、Apache、LGPL、zlib、OFL 等
组件。组件列表与必需的声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)；
完整许可文本见 [LICENSES/](LICENSES/)。`scripts/make-package.sh` 会把两者放进包中
（`runtime/<version>/licenses/`），对应的源码由 `scripts/make-source-package.sh`
打包。

应用自身的前端和启动器代码尚无许可文件；再分发前请先选择（由于核心为
GPL-3.0-or-later，建议使用与之兼容的许可）。自行构建的 `mali_kbase` 内核模块为
GPL-2.0。ARM 用户态 libmali 为专有软件，按 Mali EULA 随包分发；随包 libmali
hook 的 GPL 源码在 [third_party/mali-hook/](third_party/mali-hook/) 和源码包中。
每次复制都应保留 EULA 和通知。见 [docs/mali-kbase.md](docs/mali-kbase.md)。
