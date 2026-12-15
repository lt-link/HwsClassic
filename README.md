# HwsClassic Linux 驱动

本工程把 `Linux/old` 的四套驱动和新增的 HwsSDVideo 后端合入一个内核模块，构建目标为 `HwsClassic.ko`，版本 1.3.2。维护和后续构建使用本目录内的 `src`，无需引用旧工程、Windows 工程或交接压缩包。已在 Ubuntu 上初步验证安装、卸载和 HwsVideoPro 雷电重插，其他型号和内核仍需分别验证。

## 从 Windows 打包，在 Linux 编译

Windows 双击本目录的 `make-package.bat`。脚本用系统自带的 Windows PowerShell 读取 `src/dkms.conf`，核对模块版本，按文件清单生成 `dist/HwsClassic-1.3.2-20261215/`、同名 ZIP 和 `.zip.sha256`。文件名使用产品名、驱动版本和打包日期。同日重复打包追加时分秒，保留旧包。新增源码或脚本后应同步更新打包清单。包内包含打包脚本、五个后端和测试工具，不包含编译产物、日志或签名密钥。

打包成功后，脚本将本次发布目录中的清单文件同步到相对工程根目录的 `..\github\HwsClassic`。只更新内容不同的同名文件，不删除仓库其他文件，不复制 `dist`、`SHA256SUMS`、ZIP 或构建产物。脚本不执行 Git 暂存、提交或推送。请在源工程维护清单内的文件，清单移除的旧文件需在仓库中单独核对。

只更新本地仓库时运行 `make-package.bat --sync-only`，不会生成发布包。同步要求目标已有 `.git`。独立下载的源码如果没有相邻的 `github` 目录，默认只在本地打包。直接从 Git 仓库获取源码时，可在仓库根目录安装下列依赖后直接执行 `bash test.sh list` 和 `bash build.sh`，跳过 ZIP 解压及校验步骤。

将 ZIP 和校验文件复制到 Linux 本地可写目录。Ubuntu 示例

```bash
sudo apt update
sudo apt install unzip build-essential linux-headers-$(uname -r) kmod pciutils v4l-utils alsa-utils
# 请按实际包名替换下方日期及可选的时间后缀
sha256sum -c HwsClassic-1.3.2-20261215.zip.sha256
unzip HwsClassic-1.3.2-20261215.zip
cd HwsClassic-1.3.2-20261215
sha256sum -c SHA256SUMS
bash test.sh list
bash build.sh
```

脚本使用 Bash 调用，无需更改可执行权限。构建在临时目录进行，检查名称、版本、目标内核和 23 个 PCI 别名后输出 `build/$(uname -r)/HwsClassic.ko`。指定内核可用 `bash build.sh --kernel RELEASE -j 4`，需要对应的内核开发包。虚拟机可以编译，实机采集还需在 Linux 的 `lspci -nnk` 中看到对应板卡。

## 临时试用

```bash
sudo bash load.sh
bash test.sh list
bash test.sh video
bash test.sh multiapp
bash test.sh all
bash test.sh audio
sudo bash src/rmmod.sh
```

根目录 `load.sh` 临时加载本次构建结果。单独调用 `src/load.sh` 只加载依赖。视频使用 YUYV，音频仅在存在对应 ALSA 采集节点时测试。节点选择、预览、SD 各模式及并发验证见 [测试步骤](doc/TEST_PLAN.md)。测试用户需有对应视频和音频设备的访问权限。卸载前关闭采集应用。src/rmmod.sh 会记录当前 sudo 用户的桌面服务状态，临时停止运行中的 WirePlumber，再尝试卸载。如果卸载失败且模块仍有引用，仅在该用户的 PipeWire 主进程持有本驱动节点或疑似残留的已删除视频、音频设备时，才暂停原先活动的 PipeWire、PipeWire Pulse 和对应套接字，重试一次。已删除节点无法完全确认原驱动归属。此步骤短暂中断桌面音视频。请以脚本最后的退出状态为准。

卸载、--reload 重载、失败退出或收到 HUP、INT、TERM 时，脚本尝试恢复原先活动的服务并检查状态。服务恢复失败会提示手动恢复命令并返回非零状态。--diagnose 只检查占用。脚本不会强制卸载、结束采集应用或修复执行前已经停用的服务。

停止 WirePlumber 后，若模块还有引用，脚本最多轮询约 1 秒，给 PipeWire 时间释放设备，减少不必要的桌面音视频中断。可以在 src 目录先执行 sudo sh ./rmmod.sh，返回成功后再执行 sudo insmod ./HwsClassic.ko。也可以执行 sudo sh ./rmmod.sh --reload，按同样顺序先恢复桌面服务，再加载模块。退出时仍会重试未完成的服务恢复。

仅 --reload 在原先 PipeWire 与 WirePlumber 均运行并可获取用户会话时增加两次限时检查。加载前检查 WirePlumber 是否连上 PipeWire，加载后按采集节点路径检查视频源，并在相机门户运行且有 gdbus 时查询相机是否可见。检查依赖 timeout、python3、pw-dump，各限时约 5 秒，输出相对每次检查开始的时间。超时仅警告，不改变模块操作结果，也不会自动重启门户。源已发布和门户有响应仍不代表相机已收到首帧。

## Ubuntu 系统相机发现检查

在登录桌面的终端运行 bash test.sh camera，无需 sudo。可直接检查当前已加载的模块。脚本列出 V4L2 设备、PipeWire 视频源、桌面门户、隐私开关和最近的相关日志，不设置采集格式、不启停服务。分享输出前检查设备标识和日志内容。

## 雷电设备热拔插

拔出后驱动注销该卡节点并停止采集，旧文件句柄与映射保留到应用关闭。模块可继续服务其他板卡和新插入的设备。重新插入后检查 PCI 枚举及新的视频、音频节点，应用需重新打开设备，节点编号可能变化。旧句柄仍在时手动卸载模块可能返回 in use。

在工程根目录执行 sudo sh src/rmmod.sh --diagnose 可只读查看模块版本、引用数、设备句柄和映射。输出包含其他驱动的设备，注意 (deleted) 和 PID。旧版本如已卡在移除阶段，先退出持有旧节点的应用，必要时保存工作并重启后再换版本。不要强制卸载。

## 正式安装、修复和卸载

运行 `sudo bash setup.sh` 选择安装方式。安装会重新构建模块，默认加载并配置开机加载。先使用各旧版安装包卸载与本产品重叠的模块。切换安装方式前先卸载，修复时选择原方式。

| 命令 | 用途 |
|---|---|
| `sudo bash install.sh --manual` | 普通安装至目标内核的 extra 目录，内核升级后重新安装 |
| `sudo bash dkms-install.sh --install-deps` | 安装构建依赖并注册 DKMS，源码位于 /usr/src/HwsClassic-1.3.2 |
| `sudo bash Kylin-install.sh` | 麒麟 systemd 兼容模式，保留 /opt/HwsClassic 下的模块副本 |
| `sudo bash repair.sh --manual` | 重建并修复普通安装，其他方式使用 --dkms 或 --kylin |
| `sudo bash uninstall.sh` | 删除本版本的 DKMS 注册及其所有内核实例，普通或麒麟安装针对当前内核 |
| `sudo bash test.sh log` | 收集诊断信息，默认在 logs 下 |

直接运行 `install.sh` 有 DKMS 时优先使用，缺少时选择普通方式。安装可传 `--kernel RELEASE`、`--no-load`、`--no-autoload`，后两项仅跳过本次主动加载及创建自启动配置。卸载指定内核可用 `uninstall.sh --kernel RELEASE`，保留共享源码和自启动配置。卸载保留日志和已复制的管理工具 `/usr/local/share/HwsClassic/`。同版本 DKMS 源码不同需先卸载原版本。

若加载报签名错误，先查看 `mokutil --sb-state` 和内核日志。DKMS 使用发行版签名配置，普通安装可附加 `--sign-key KEY.pem --sign-cert CERT.der`，证书须已获目标内核信任。脚本不会导入密钥或更改 Secure Boot 设置。

## 可变帧率和固定帧率

在 src/hws_config.h 中只设置一次 VideoLive，五个产品后端共用。默认 0。切换后重新编译并重新加载模块。用以下命令确认刚构建的文件，加载后也可以查看设备启动日志中的 VideoLive 值。

~~~bash
bash build.sh
modinfo -F videolive "build/$(uname -r)/HwsClassic.ko"
~~~

| 宏值 | 输出行为 |
|---|---|
| 0 | 跟随硬件完成的帧送出，不按 APP 请求补帧或限速。无信号时沿用各产品原轮询节奏。 |
| 1 | 每个打开的文件按协商帧率定时读取最近完成的画面。输入快时跳过旧画面，慢时重复上一帧，无信号显示 No Video。 |

同一通道共用 YUYV 尺寸，帧率按每个文件句柄独立协商。S_PARM 在该产品及尺寸的枚举列表中选最近的整数帧率，零值恢复默认。G_PARM 返回该句柄的协商值，实际速度需测量。固定模式改帧率先停止流，重新设置后再启动。单独运行一次 v4l2-ctl --set-parm 后关闭，不会影响其他 APP。SD 硬件继续按当前尺寸的默认帧率配置，软件按句柄独立送帧。

固定模式每个运行通道额外分配两帧 YUYV 缓存，1080p 约 7.9 MiB，3840×2160 约 31.6 MiB。定时器只调度工作线程。应用未归还缓冲、CPU 或内存带宽不足均可能造成漏帧。重复帧不会增加源画面细节。

## Line In 和多卡拨码

每个支持型号额外注册一张独立的 ALSA 录音卡，48 kHz 双声道 PCM16。按 Windows DDK 的设备号启用，实际 PCI 厂商和子系统匹配仍以本驱动的设备表为准。

| 产品 | 支持 Line In 的设备号（十六进制） | 拨码值 |
|---|---|---|
| HwsVideoPro | 9534、6524、8524、8532、8521 | 0–3 |
| HwsUHDX1Pro | 8591 | 0–15 |

视频和嵌入音频编号从“拨码值 × 本卡视频路数 + 1”开始，Line In 编号为“拨码值 + 1”。例如两张四路卡拨码为 0、1 时，视频与嵌入音频分别为 1–4、5–8，Line In 分别为 1、2。UHD 使用寄存器 88 的第 24–27 位，其余型号使用第 24–25 位。

建议同机使用不同拨码。混插不同路数或拨码重复时逻辑编号可能相同，使用 PCI 地址核对物理卡。系统分配的 videoN 和 hw:N,0 可随启动顺序变化。Line In 的 ALSA ID 包含 HLI、两位逻辑编号和 PCI 域、总线、设备功能号。运行以下命令，按 list 的实际输出替换 hw:3,0。

~~~bash
bash test.sh list
bash test.sh linein hw:3,0 linein.wav
aplay linein.wav
~~~

只有一个 Line In 时可省略参数，多卡时必须指定。普通 audio 命令默认跳过 Line In。升级前请关闭采集程序，用原版本卸载脚本移除旧驱动，再安装新版。

硬件通道 4 使用第一块 DMA 尾部前 20 KiB 处的两个 4096 字节包。保留 Linux 4 MiB 块及尾部前 10 KiB 的原嵌入音频位置。Windows 使用 5 MiB 块，Linux 的布局与并发录音效果待上板确认。

## 无信号提示

五个后端在无视频信号时统一输出黑底居中的白色 No Video，沿用参考驱动的抗锯齿字模，字高约为输出高度的 10%。恢复信号后按原采集路径出图。SD 480 转 576 的上下黑边保持纯黑。

## 设备覆盖

原四套后端同时核对厂商 ID、设备 ID、子系统厂商 ID 和子系统设备 ID。HwsSDVideo 按 Windows INF 仅匹配厂商和设备 ID，项目中没有确认其子系统编号的资料。下表的设备列按厂商分组，数值均为十六进制。

| Linux 后端 | Windows HwsClassic 产品 | 1F33 设备 | 8888 设备 | 子系统 | 视频路数 | ALSA 默认 |
|---|---|---|---|---|---|---|
| hws | HwsVideoPro | 6502、6524、8504、8524、8534、8554 | 6504、8501、8504、8512、8521、8524、8532、9534 | 8888:0007 | 1、2 或 4 | 开 |
| hwsuhdX1 | HwsUHDX1Pro | 8581 | 8581、8591、85A1 | 8888:0007 | 1 | 开 |
| ahd | AHD_XCH_1080P_PCIEX1 | — | 5502、5504 | 8888:0008 | 2 或 4 | 关 |
| ahdX8 | AHD_8CH720P_PCIEX1 | — | 8508 | 8888:0008 | 8 | 关 |
| HwsSDVideo | HwsSDVideo | — | 5301 | 不限 | 1 | 1 路 |
| HwsSDVideo | HwsSDVideo | — | 5304 | 不限 | 4 | 关 |

Windows 的 `DDK/HwsClassic/DDK/Common/BoardMatch.h` 有 29 组厂商和设备 ID。上表覆盖旧 Linux 的全部 21 组及新增 SD 的 2 组，共 23 组。另有 6 组未注册，分两类处理。

- HwsVideoPro 的 `1F33:8532` 和 HwsUHDX1Pro 的 `1F33:8591` 在 Windows 已有对应产品。Linux 原表中相同设备号只登记在厂商 8888 下。扩展前需核对子系统 ID 和硬件版本。
- HDMI_4K_2CH 的 `8888:8582`，HDMI_4K30_4CH 的 `1F33:8544`，HDMI_SDI_8CH 的 `8888:8518`，AHD_8CH1080P_PCIEX4 的 `8888:5508` 缺少对应的 Linux 后端。需先适配各自的寄存器、DMA、IRQ、解包和音频能力。两种八路 AHD 不能按路数互相替代。

## HwsSDVideo

硬件参考为 `DDK/HwsClassic/DDK/Products/HwsSDVideo`。新增源码位于 `src/products/HwsSDVideo/`，其中 `hws.h` 定义设备结构，`sd_hw.h` 管理寄存器、信号和 DMA，`sd_frames.h` 处理 IRQ、半帧和图像，`sd_audio.h` 提供 PCM，`hws_video.c` 对接 V4L2 和统一入口。

- 两个型号都按 Windows 申请四块 5 MiB 一致性 DMA 区，独立于对外视频节点数量。每块必须落在同一个 512 MiB 地址窗口内。分配失败或跨窗口时拒绝启动并打印区号。5301 的音频地址位于第零块末尾前 40 KiB，两个 4096 字节包交替，48 kHz 双声道 PCM16。5304 不注册声卡。
- 按寄存器 88 读取版本和传输打包标志。支持 0、1、2 三种原传输布局，未知值拒绝启动。版本大于 121 才配置扩展尺寸及帧率，版本大于 122 才开放硬件颜色控制。中断按通道、上下半帧和 16 位帧号匹配，丢弃不完整的帧。
- V4L2 采用现有 Linux 的 YUYV 接口，默认 720×480，支持 720×480@30/60、720×576@25/50、640×480@60 及软件放大的 1440×1080@25/30/50/60。480i、576i 按场复制行，480 到 576 上下各留 48 行黑边。输出节奏由 VideoLive 统一控制，无源时显示黑底白字 No Video。未增加 Windows 的 RGB、NV12 应用输出或管理工具。
- 实机优先核对两款卡的子系统 ID、DMA 分配、不同打包标志下的色度和场序、PAL/NTSC 切换、5301 音频连续性、5304 四路并发及混插重开。帧率列表表示可协商的目标值。

## 源码结构

- `src/classic_pci.c` 是唯一 PCI 注册入口。静态表选择后端，确认匹配后申请并映射 BAR0。每块卡的 `pci_set_drvdata` 保存独立的 `classic_card`，卸载沿用该实例原先选定的后端。
- `src/classic.h` 定义分派接口。五个后端独立编译，各自只提供一个只读操作表。其余函数和全局数据使用文件内链接，避免同名符号相互覆盖。
- `src/classic_lifecycle.h` 在各后端内部使用本产品的私有结构。统一初始化、MSI 失败回退 INTx、V4L2 节点注册、失败清理及停止流程。按成功注册的数量回收节点，停止线程、IRQ、tasklet 和工作队列后释放 DMA。视频节点内嵌于设备对象，移除时会等最后一个打开的句柄释放。应用持续持有句柄可能延长解绑时间。
- `src/products/<后端>/` 中原四套后端保留独立的 `hws.h`、`hws_reg.h`、`hws_video.c`，包括原通道数、芯片版本判断、DMA 分配与地址、帧解包、格式和音频处理。共用 `src/hws_compat.h`。维持原 Linux 的传输格式选择，不根据 PCIe 链路速率切换 NV12。
- `src/Makefile` 和 `src/dkms.conf` 对应同一个模块。后续在 Linux 构建时以 `src` 为工作目录，默认内核构建目录为 `/lib/modules/$(uname -r)/build`，可通过 `KERNELDIR` 指定。DKMS 源码根目录同为 `src`。

## 后续验证重点

1. 在目标发行版的内核头文件下核对模块链接、依赖、23 个 PCI 别名及 DKMS 构建。旧模块 HwsCapture、HwsUHDX1Capture、HwsAHDCapture、HwsAHDX8Capture 与本模块有重叠的 PCI 别名，验证时应确认实际绑定的驱动。
2. 分别验证五类产品的节点数量、V4L2 枚举、单路和满通道采集、多应用并发、停止重开。重点检查 UHD 单通道、八路 AHD 成对 DMA、两套 AHD 默认无 ALSA 节点，以及带音频型号的声画对应。
3. 混插不同型号并验证两块卡独立开关流、单卡解绑和重新绑定。检查 MSI 与 INTx、资源不足和节点注册失败时的回收，以及打开句柄期间解绑的行为。实际热拔插和目标内核兼容性仍需实机确认。
