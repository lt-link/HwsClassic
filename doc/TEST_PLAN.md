# HwsClassic 验证步骤

先接稳定信号源，关闭其他采集程序。用 `bash test.sh list` 核对 PCI 地址、设备号、绑定驱动、视频节点和录音设备。多卡时记录对应关系，以下示例中的 video2 和 hw:3,0 需按实际输出替换。省略节点时，视频和音频分别选择首个绑定到 HwsClassic 的节点，混插时可能属于不同的卡。

| 产品 | 默认视频测试 | 实机核对 |
|---|---|---|
| HwsVideoPro | 1920×1080 @60 | 1、2 或 4 路，声画通道对应 |
| HwsUHDX1Pro | 1920×1080 @60 | 单路，切换 UHD 输入后验证输出、音频 |
| AHD 5502 / 5504 | 1920×1080 @30 | 2 或 4 路，默认无录音 |
| AHD 8508 | 1280×720 @30 | 八路同时采集，检查相邻通道和丢帧，默认无录音 |
| SD 5301 / 5304 | 720×480 @60 | 5301 单路带音频，5304 四路无音频 |

## 视频与并发

```bash
v4l2-ctl -d /dev/video2 --list-formats-ext
bash test.sh video /dev/video2
bash test.sh multiapp /dev/video2
bash test.sh all
bash test.sh play /dev/video2
bash test.sh play2 /dev/video2
```

- 单路默认读取 120 帧，校验 YUYV、尺寸和总字节数。表中帧率是请求值。G_PARM 反映当前打开句柄协商值。留意输出中的帧率和实际速度。黑帧也有完整长度，需预览检查画面、颜色和场序。采集超时先查输入信号、权限、占用和内核日志。
- multiapp 使用同一节点和同一格式，第二个客户端关闭后第一个应继续完成。all 同时启动所有已绑定视频通道，每路单独记录结果。并发日志目录在命令输出中列出。测试前先确认节点总数符合插卡情况。
- 预览任选其一，需桌面环境及 FFmpeg 或 GStreamer 工具和对应插件。退出预览后重复开关流，检查切源、无源及恢复。无源启动和采集中断开信号均应看到黑底居中白字 No Video，恢复后不应残留文字。多路时检查其余有信号通道不受影响。

## SD 专项示例

```bash
bash test.sh video /dev/video2 YUYV 720 480 30 120
bash test.sh video /dev/video2 YUYV 720 576 50 150
bash test.sh video /dev/video2 YUYV 720 576 25 100
bash test.sh video /dev/video2 YUYV 640 480 60 120
bash test.sh video /dev/video2 YUYV 1440 1080 50 150
bash test.sh play /dev/video2 yuyv422 720x576 50
```

检查 NTSC 480 行转 576 行时上下各 48 行黑边、PAL/NTSC 切换和 5304 四路并发。记录固件版本及 DMA 分配错误。

## 音频及故障定位

```bash
bash test.sh audio hw:3,0 sample.wav
aplay sample.wav
sudo bash test.sh log
```

录制 10 秒双声道 48 kHz PCM16。输出文件须不存在。检查音量、声道、杂音、连续性和视频同步，确认关闭后能再次打开。日志目录包含环境信息、过滤后的内核日志、节点信息和可找到的构建安装记录。分享前检查主机和设备标识。并发测试和录音文件需另行保存。

## Line In 和多卡

1. 运行 bash test.sh list 和 arecord -l，核对 Hws LineIn、DIP 和 PCI 地址。无 Line In 型号不得新增录音节点。模块升级后先核对 /sys/module/HwsClassic/version。
2. 不开视频，给模拟口接独立音源。用 bash test.sh linein hw:3,0 analog.wav 录制，声卡号以实际为准。另开终端用 bash test.sh audio hw:2,0 embedded.wav 录制不同嵌入音源。试听左右声道和连续性，单独停止和重开，确认互不串音。再加入视频并发、断开视频信号和切源。
3. 双卡分别设置拨码 0、1，验证对应关系。UHD 再验证 4、15 对应 5、16。相同拨码混插用 PCI 地址和独立音源确认各卡，省略设备的 linein 命令应拒绝猜测。重启后按 list 再次核对。
4. 关闭全部应用，检查卸载、重载、占用中解绑与关闭的内核日志，关注 DMA 窗口、IRQ、音频丢包及模块引用。

## VideoLive 两种构建

分别将 src/hws_config.h 中的 VideoLive 设为 0 和 1，重新构建、卸载旧模块并加载刚编译的模块。两次源码版本相同，若使用 DKMS 请先卸载前一份。用 modinfo -F videolive 检查目标 .ko 文件，启动日志确认实际加载的模式。

用支持 1080p30/60 的设备，替换实际节点。第一次接 60 fps 信号，第二次接 30 fps 信号。

~~~bash
bash test.sh video /dev/video2 YUYV 1920 1080 30 300
bash test.sh video /dev/video2 YUYV 1920 1080 60 600
bash test.sh multiapp /dev/video2
~~~

- 模式 0 的两次吞吐应接近 60 和 30，模式 1 应接近 30 和 60。使用带计数器的输入图像核对跳帧、重复帧和时间戳。吞吐估算包含启动时间，完成字节数检查并不代表帧率达标。
- 同节点双应用日志 A/B 对比 60 和 30，AHD 采用 30 和 25。模式 1 应各自按协商帧率送出。SD 在 720×480 测 60/30，720×576 测 50/25。未枚举的请求需核对取近结果。
- 检查无信号启动、断开及恢复、多个应用先后退出、停止后重设帧率、多卡并发、Line In 同时录音和关闭后卸载。固定模式尤其关注长时间运行及满通道的内存占用和漏帧。

## 雷电热拔插和模块卸载

1. 确认 cat /sys/module/HwsClassic/version 为 1.3.2。运行 sudo dmesg -w，记录采集卡 PCI 地址、拨码及视频和音频节点。
2. 分别在空闲、双通道同时采集、同一通道两个应用、嵌入音频及 Line In 录音时拔出。保持应用打开，检查旧流停止，日志出现 remove begin、hardware released 和 remove complete。仍有 video/audio refs 时也应完成移除。另一张卡应继续工作。
3. 不卸载模块，重新插入并检查 lspci -nn、v4l2-ctl --list-devices 和 arecord -l。确认出现新的 HwsClassic 初始化日志。按新节点打开音视频，旧句柄不应恢复送帧。再关闭旧应用，验证不影响新采集。
4. 用 sudo sh src/rmmod.sh --diagnose 核对残留句柄和映射。退出全部相关应用后再试卸载、重载。两种 VideoLive 构建分别反复拔插，检查卡死、内核警告、超时、引用和内存增长。若只有 Thunderbolt 枚举而没有 PCI 端点，保留完整内核日志和 lspci -nn 结果。

## GNOME Camera 找不到设备

先关闭其他视频应用，在桌面终端用普通用户运行 bash test.sh camera。可先用此脚本检查 1.3.1，再比较 1.3.2。保留一次冷启动、一次热插拔后的输出，避免检查前重启桌面服务而丢失现场。检查以下各层。

1. HwsClassic 节点、读写权限、udev 的 ID_V4L_CAPABILITIES 与 v4l2-ctl 的 Video Capture、Streaming、YUYV。
2. PipeWire 视频源与采集卡节点是否对应，检查旧节点 (deleted)。门户 IsCameraPresent 只表示有任一摄像头，不能单独证明采集卡已发布。检查 GNOME 相机隐私开关和程序授权。
3. 用 sudo dmesg -w 记录单独启动相机时的 HwsClassic 日志。区分 v4l2-ctl 探测和桌面服务的 OPEN、QUERYCAP、S_FMT、REQBUFS、EXPBUF、STREAMON、first DQBUF。日志有限频，缓冲导出是可选路径。再对照 OBS 和 VLC 单独采集以及并发情况。验证重插、退出、重复开启与卸载。
