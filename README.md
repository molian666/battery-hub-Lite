# battery-hub-Lite

Windows 10/11 x64 原生版本。从 [Releases](https://github.com/molian666/battery-hub-Lite/releases/latest) 下载 `battery-hub-Lite.exe`，双击即可运行。程序使用 C++20 和 Win32，运行时无需 Electron、Node.js、Python 或额外的第三方 DLL。首次运行不会设置开机启动。

## 使用

- 默认在任务栏时钟附近并排显示设备图标和百分比。点击组件打开菜单，选中设备子菜单中的「设备颜色」，可选择自动配色或八种固定颜色。自动模式优先区分不同设备，品牌配色可单独开启。手动选择优先。
- 任务栏空间有限时，可切换到单设备滚轮模式，或选择托盘图标。纯托盘模式用彩色数字标明电量，悬停可查看名称和充电状态。Windows 可能将新图标收入隐藏区域，可从箭头菜单拖出。读数暂时缺失时会淡化上一次的数字。
- 右键菜单可立即刷新、调整顺序、隐藏设备、切换语言或设置开机自启动。刷新间隔可选 30、60、120、300 秒，默认 60 秒。设备插拔和唤醒会提前触发读取。任务栏模式通过红色电量条标记低电量，托盘模式还提供低电量气泡提醒。
- 运行时只使用其中一个版本，避免两套程序争用同一个 USB 接收器。请先从菜单退出再移动或替换 EXE。
- 设置存放在当前用户的 HKCU\Software\battery-hub-Lite。不会导入 Electron 的历史数据、手动校准或设备设置。设备支持范围取决于原生驱动。此版未包含 Electron 仪表盘、历史曲线、问题上报或在线更新。

## 添加与管理设备

点击任务栏电量组件或托盘图标，选择「添加与管理设备」。也可运行 `battery-hub-Lite.exe --manage`，已运行时会打开同一实例的窗口。

- **自动发现**  支持的设备会自动保存。蓝牙直连可读取 Windows 电量属性。对已连接且没有系统电量的低功耗蓝牙设备，程序还会尝试读取标准 GATT 电池服务 180F 的 2A19 特征。
- **添加**  「立即扫描」会列出 Windows 枚举到的蓝牙设备、可用的 USB HID 设备和部分有名称的历史接收器。选中「可添加」行，确认名称后点击「添加」。未配对时点击「配对蓝牙设备」进入 Windows 设置，配对后再次扫描。
- **手动建档**  点「手动添加设备」，输入名称并添加。选中实际连接，在「关联到」中选择刚创建的名称，再点击「关联」。仅创建名称无法获取真实电量。
- **多种连接**  识别到相同的物理容器或蓝牙地址时自动去重。无法确认时，可将一个连接关联到另一个已保存的设备。目标设备保留别名、排序和颜色，程序优先使用有效读数。解除关联会拆开手动关联的连接，后续扫描重新发现。具有相同硬件身份的连接仍可能自动合并。
- **离线记录**  设备未连接时，可在菜单和管理窗口查看上次有效电量及读取时间。没有有效读数时不推算电量。单纯拔掉 2.4G 接收器不会产生蓝牙连接。只支持接收器的设备须重新插入接收器才能更新。
- **删除**  只删除本程序的记录，不解除系统配对。已删除的连接不会立即自动加回，可重新扫描并手动添加。

设备标识、名称、连接关系、最新电量及时间保存在当前用户的注册表 Devices 值中，不保存完整历史曲线。管理窗口关闭后停止额外的 USB 历史枚举，保留正常轮询。部分厂商协议只按 VID/PID 区分设备，同型号多个接收器的识别能力取决于具体驱动。

## 命令

在此目录打开 PowerShell。使用 --tray 可临时从纯托盘模式启动，菜单切换模式后程序会记住选择。

```powershell
.\battery-hub-Lite.exe --tray
.\battery-hub-Lite.exe --quit
.\battery-hub-Lite.exe --list | Out-String
.\battery-hub-Lite.exe --demo
```

--list 执行一次本机扫描并退出。--demo 仅显示模拟设备，测试结束后退出再正常启动。--dump 会生成包括设备标识的本地诊断文件，分享前请自行检查。

## 编译与测试

在仓库根目录使用 Python 3.10+ 和 LLVM-MinGW（本机验证 clang 20.1.3）。可通过 CXX 环境变量指定 clang++.exe 的完整路径。构建只用 Python 标准库。资源、翻译和程序图标嵌入 EXE，目标为 Windows x64。

```powershell
python build.py
python test.py
python build.py --test-ui
```

build.py 会并行编译并复用未改动的目标文件。test.py 编译运行 tests/sources.txt 中的测试，覆盖协议解析、模拟设备响应、品牌识别及标签等，不要求插入测试设备。

## 来源及许可

本目录是 [Wireless-Device-Battery-Monitor-CN](https://github.com/fuyue521/Wireless-Device-Battery-Monitor-CN) 1.0.9 Windows 源码的修改版本，原项目为 [Wireless-Device-Battery-Monitor](https://github.com/krisgfx9/Wireless-Device-Battery-Monitor)。保留 [GPLv3 许可](LICENSE) 和 [贡献者名单](CONTRIBUTORS.md)。程序图标来自 battery-hub-Lite 项目，见 [MIT 许可](res/LICENSE-icon.txt)。

2026-12-13 的修改包括独立程序标识和设置、逐设备配色、多设备默认布局、低优先级采集、按需启动重试、可调刷新周期、跳过重复绘制、减少任务栏查询、移除上游更新与反馈、Phone Link 和外部 HeadsetControl 调用，以及独立构建和测试脚本。

本版加入了双栏设备管理、环形电量显示、离线记录、蓝牙设备发现与 BLE 电量读取，并修复了 AULA F87ProV2D 的电量识别。
