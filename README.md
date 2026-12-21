# Bambu Scan S1 · AMD Radeon RX 9060 XT

Windows x64 上的非官方实验性适配，针对 **Bambu Scan 01.00.00.50、RX 9060 XT 16 GB（gfx1200）和拓竹 S1**。没有普通 RX 9060、8 GB 版或其他 Scan 版本的实测结论。

> **禁止销售。** 未经权利人许可，不得出售本项目的原创代码、修改版或编译成品，也不得将其打包收费分发。[版权说明](#版权说明)

**当前可以复现离线计算、显示和编码测试。兼容显示版还缺从 S1 采集到冷启动重开的完整实机验证。** 旧版曾出现驱动超时和跟踪丢失。全封闭网格和自动补洞有可重复的几何缺陷，使用前应独立检查导出文件。

[构建与依赖](docs/build.md) · [测试分析](docs/testing.md) · [64 项功能清单](docs/coverage.csv) · [411 个计算入口](docs/kernels.csv) · [实机复测步骤](docs/device-tests.md)

## 先选构建方式

| 组件 | 作用 | 默认构建 |
| --- | --- | --- |
| [启动器](src/launcher.cpp) 与 [互操作层](src/interop.cpp) | 为本地副本设置环境，经 ZLUDA 和 HIP 运行计算，处理纹理更新与流同步 | 启用 |
| [S1 编码](src/s1_encoder.cpp) 与 [预览](src/scan_rgb.cpp) | 通过 AMF 回传 H.264，叠加可见的相机预览。小窗只进入回传画面 | S1 入口启用 |
| [兼容显示](src/build-s1-safe.ps1) | 进程内使用 Mesa llvmpipe 在 CPU 绘图，保留 GPU 计算和编码 | 推荐入口 |
| [原生 HIP](src/scan-native.hip) | 对满足调度条件的 22 个入口提供原生实现 | 编译后用 `--native` 选择 |
| [MIGraphX](src/mgx/worker.cpp) | 独立进程实现 G1/G2 纹理增强实验 | 可选，需要本地私有缓存 |

默认保留原厂推理库，**没有验证它能在 AMD 上执行原厂 TensorRT 模型**。公开源码不含模型和编译缓存。兼容显示可能增加 CPU 占用，无法保证完全消除驱动超时。

## 快速开始

先按[构建说明](docs/build.md)准备原版应用、MSVC、Qt、HIP SDK、7-Zip、ZLUDA 和 Mesa。以下示例在源码根目录的 PowerShell 7 中运行，路径按本机替换。构建只写入新目录，默认是 `.local`。

```powershell
$inputs = @{
    Qt = 'D:\deps\Qt\6.8.3\msvc2022_64'
    ZludaArchive = 'D:\deps\zluda-windows-e9959ef.zip'
    MesaArchive = 'D:\deps\mesa3d-26.3.2-release-msvc.7z'
}
.\Build.ps1 @inputs -CheckOnly
.\Build.ps1 @inputs
```

准备好带 NumPy 的 Python 3.11、FFmpeg 和 ffprobe 后运行离线回归。无需扫描仪。测试包含预热和合成样本，运行日志保存在 `.local\tests\audit\tdr`。

```powershell
pwsh -NoProfile -File .\.local\tests\run-s1-safe.ps1 -Python python -IdleSeconds 30
```

保存工作，退出其他 Scan 实例后再打开 `.local\BambuScan-S1-Safe.exe`。使用新建测试工程或完整副本。各版本可能共享用户设置和项目记录。恢复原版时退出适配版，使用原来的厂商快捷方式。

## 无设备检查

请先用 `python --version` 确认当前环境为 Python 3.11。Python 3.7 缺少测试所需的 `math.prod`。

```powershell
python -m pip install -r requirements-test.txt
python -B -m unittest discover -s tests -p "test_*.py" -v
```

[GitHub Actions](.github/workflows/check.yml) 仅检查源码、记录一致性和合成 STL。需要原厂程序、显卡或扫描仪的测试单独执行。检查二进制 STL 时可用 `python tools/check_stl.py "模型.stl"`，退出码 0 表示通过边检查，1 表示有几何问题，2 表示输入不可读或格式异常。该检查不能排除自相交或验证尺寸精度。

## 发布范围

仓库只包含适配源码、构建及测试脚本、合成数据的校验摘要和脱敏结果。原厂应用、第三方运行库、SDK、权重、编译缓存、原始扫描、设备记录和日志均需留在本地。请勿直接发布构建目录。详见[发布前检查](docs/release.md)。

## 版权说明

本仓库公开源码，未授予开源许可证。你可以根据 GitHub 服务条款查看和 Fork 本仓库。除适用法律或平台条款另有规定外，复制、修改或再分发本项目原创内容需另获权利人许可。第三方软件、商标及其他材料的权利归各自权利人所有，适用各自的许可条款。
