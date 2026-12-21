# 从原版生成独立副本

[返回首页](../README.md) · [测试说明](testing.md)

## 对应本机验证环境

| 输入 | 版本与位置 |
| --- | --- |
| 操作系统和显卡 | Windows 11 x64，Radeon RX 9060 XT 16 GB，Windows 驱动 32.0.33002.161 |
| Bambu Scan | 01.00.00.50。默认从 `%ProgramFiles%\Bambu Scan\Bambu Scan` 读取，也可用 `-Scan` 指向包含主程序的原版目录 |
| 编译工具 | x64 PowerShell 7、Visual Studio 2022 MSVC x64 和 Windows SDK、vswhere、命令行 7z.exe |
| Qt | 6.8.3 MSVC 2022 x64 开发目录，包含 `bin\moc.exe`、`include`、`lib`。运行时沿用 Scan 自带 Qt |
| [HIP SDK](https://www.amd.com/en/developer/resources/rocm-hub/hip-sdk.html) | 7.2。默认取 `HIP_PATH`，也可传 `-Sdk`。需要 hipcc、rocBLAS 及当前驱动随附的 `amdhip64_7.dll`、`amd_comgr_3.dll` |
| [ZLUDA](https://github.com/vosen/ZLUDA/releases/tag/v7-preview.25) | v7-preview.25 Windows 压缩包，传给 `-ZludaArchive` |
| [Mesa](https://github.com/pal1000/mesa-dist-win/releases/tag/26.3.2) | 26.3.2 MSVC 发行压缩包，传给 `-MesaArchive` |
| 测试依赖 | x64 Python 3.11、NumPy 1.26.4、PATH 中可用的 ffmpeg 和 ffprobe，需支持 H.264 解码 |

链接沿用适配时的依赖记录。构建不下载文件。压缩包和多个原版程序的 SHA-256 固定在 [Build.ps1](../Build.ps1)，Mesa 解包后还检查两份 DLL。输入不匹配时应核对版本。未验证新版接口前请保留检查。

### 准备与构建

1. 确保所需文件可在本机使用，关闭正在使用的测试副本。为原程序的三份独立副本、工具和测试输出预留空间，建议至少 10 GB。若启用可选模型，再预留几 GB。
2. 按[快速开始](../README.md)设置三个输入。先运行 `-CheckOnly` 检查路径、关键文件和工具，再运行完整构建。初次构建输出目录必须尚不存在。重新构建可加 `-OutputDirectory .\.local-v2`。使用短路径，避免分号、百分号和感叹号。
3. 启动器从 `HIP_PATH`、用户目录或 Program Files 下的 ROCm 7.2 查找 SDK。若传入自定义 `-Sdk`，在启动前把当前进程的 `$env:HIP_PATH` 设为同一路径。构建会复制系统驱动的两个 HIP 组件到副本内部，未修改系统驱动或超时设置。
4. 在新的 PowerShell 进程中运行输出目录内的回归脚本。只做预热时可执行下面的命令。预热成功不代表采集通过。

```powershell
$p = Start-Process .\.local\BambuScan-S1-Safe.exe -ArgumentList '--check' -PassThru -Wait
$p.ExitCode
```

构建脚本先从原版生成 `app`，保存原版 CUDA 运行库，生成转发导出表，编译桥接库、面板和 HIP 内核。再生成 `app-s1`，增加编码与预览。最后生成 `app-s1-safe` 并放入私有 Mesa。测试桥接库仅位于 `build\blue-test`，不会替换正式桥接库。

| 输出入口 | 用途 |
| --- | --- |
| `BambuScan-S1-Safe.exe` | 首选。S1 回传和软件 OpenGL 绘图 |
| `BambuScan-S1.exe` | 旧显示路径对照，有驱动超时历史 |
| `BambuScan-9060XT.exe` | 基础适配，无 S1 预览小窗 |

保留启动器和子目录相对位置。直接打开子目录中的 Scan 会跳过启动设置。`--native` 开启有限的混合调度。设置进程环境变量 `BAMBU_S1_NO_RGB=1` 可禁用预览插件。性能面板依赖本机实拍记录，仓库中没有可移用的绿色通过标记。

## 可选的 MIGraphX 纹理增强

该实验需要已在本机准备好的六个专用 MXR 缓存，**只有公开仓库无法生成这些缓存**。缓存与显卡、算子和运行库版本有关。脚本按[六份摘要](../src/mgx/cache.json)逐一核对。没有对应文件时使用默认构建。

复测使用 Windows ML AMD 扩展包 2.2611.67.0、CUDA 12.4 开发头文件、TensorRT 10.8 头文件和 Python 的 pefile 2024.8.26。`-Provider` 指向包含 `migraphx_c.dll`、配套 HIP 和 MIGraphX 库的目录。`-MgxCache` 下需要 `G1-32.mxr`、`G1-128.mxr`、`G1-512.mxr` 及对应的 G2 文件。沿用首页的 `$inputs`，在另一个新目录构建。

```powershell
$extra = @{
    MgxCache = 'D:\private\mgx'
    Provider = 'D:\private\amd-provider'
    TensorRTInclude = 'D:\deps\TensorRT-10.8\include'
    Python = 'python'
    OutputDirectory = '.\.local-mgx'
}
.\Build.ps1 @inputs @extra -CheckOnly
.\Build.ps1 @inputs @extra
pwsh -NoProfile -File .\.local-mgx\tests\run-s1-safe.ps1 -Python python -IdleSeconds 30
```

构建在复制到 S1 目录前启用推理代理。`Set-ScanInference.ps1` 只操作输出树中的基础 `app`。如需切换 S1 版本的推理后端，另建默认输出目录，直接使用对应启动器。不要在厂商安装目录运行子构建脚本。
