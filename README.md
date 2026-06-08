# TemperatureMonitor

Windows 原生 C++ 性能与温度悬浮监视器。程序使用本机 Windows API、WMI、NVMe IOCTL 和 NVIDIA NVML 动态加载接口采集数据，不联网，不调用 `nvidia-smi`。

## 功能

- 黑色风格 Win32 设置窗口，用于选择显示器、窗口尺寸、边距和鼠标穿透。
- 透明 TopMost 悬浮窗，显示在指定显示器右上角。
- 使用 `WS_EX_LAYERED` + `UpdateLayeredWindow` 输出透明背景。
- 使用 Direct2D / DirectWrite 绘制悬浮内容。
- 后台线程每 1 秒刷新一次数据，不阻塞 UI 线程。
- DPI 自适应。

## 监控项

- CPU 负载：`GetSystemTimes` 差分计算。
- CPU 温度：`ROOT\WMI` 下的 `MSAcpi_ThermalZoneTemperature`。
- NVMe SSD 温度：`IOCTL_STORAGE_QUERY_PROPERTY` 查询 NVMe SMART / Health log。
- NVIDIA GPU 温度与利用率：动态加载 `nvml.dll`，通过 NVML C API 查询。

## 限制

- Windows 的 `MSAcpi_ThermalZoneTemperature` 通常是 ACPI 热区温度，不一定等于 CPU Package 或 Core 温度。
- NVMe 温度读取依赖磁盘驱动是否支持对应的 protocol-specific storage query。
- NVIDIA GPU 数据依赖本机 NVIDIA 驱动提供的 `nvml.dll`。没有 NVIDIA 驱动或 NVML 不可用时，GPU 项会显示 `N/A`。
- 程序清单当前为 `asInvoker`，部分硬件/驱动查询可能受权限或驱动实现影响。

## 项目结构

```text
TemperatureMonitor/
  TemperatureMonitor.sln
  TemperatureMonitor.vcxproj
  main.cpp
  SystemMonitor.h / SystemMonitor.cpp
  DrawUI.h / DrawUI.cpp
  Win32Helpers.h / Win32Helpers.cpp
  NVMLWrapper.h / NVMLWrapper.cpp
  StorageTemp.h / StorageTemp.cpp
  WMIHelpers.h / WMIHelpers.cpp
  PerformanceUtils.h / PerformanceUtils.cpp
```

## 构建

要求：

- Windows 10/11 SDK
- Visual Studio 2022
- MSVC v143 toolset

在 Visual Studio 中打开：

```text
TemperatureMonitor\TemperatureMonitor.sln
```

或使用 MSBuild：

```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\amd64\MSBuild.exe" `
  "TemperatureMonitor\TemperatureMonitor.sln" `
  /t:Build /p:Configuration=Release /p:Platform=x64 /m
```

## 运行

Debug x64：

```powershell
.\TemperatureMonitor\x64\Debug\TemperatureMonitor.exe
```

Release x64：

```powershell
.\TemperatureMonitor\x64\Release\TemperatureMonitor.exe
```

启动后会出现 `Temperature Monitor Settings` 设置窗口。点击 `Apply` 会显示或更新右上角悬浮窗；点击 `Stop` 停止悬浮窗；点击 `Exit` 退出程序。

## 命令行参数

```powershell
TemperatureMonitor.exe --monitor=0 --width=340 --height=180 --margin=16 --click-through
```

参数：

- `--monitor=N`：指定显示器索引，从 0 开始。
- `--width=N`：悬浮窗逻辑宽度。
- `--height=N`：悬浮窗逻辑高度。
- `--margin=N`：距离显示器工作区右上角的逻辑边距。
- `--click-through`：启用鼠标穿透。
- `--no-click-through`：禁用鼠标穿透。

如果启用鼠标穿透，悬浮窗不能被鼠标直接点击；需要通过设置窗口停止或退出。

## 链接库

工程已在 `.vcxproj` 中配置以下本机库：

- `d2d1.lib`
- `dwrite.lib`
- `wbemuuid.lib`
- `ole32.lib`
- `oleaut32.lib`
- `shcore.lib`
- `shell32.lib`

NVML 采用运行时动态加载 `nvml.dll`，不需要 NVIDIA SDK 头文件或导入库。
