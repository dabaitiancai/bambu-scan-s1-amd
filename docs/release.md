# GitHub 发布前检查

本仓库公开源码，未授予开源许可证。发布前请核对代码来源、第三方接口及发布权限，保留首页的[禁止销售及版权说明](../README.md#版权说明)。

1. 只将包含本说明的独立源码仓库作为 Git 根目录。上一层本机工作目录包含原厂应用、SDK、模型、测试基准、扫描项目和诊断数据，应保持私有。
2. 保留本地构建在 `.local` 或仓库外。不要加入 DLL、EXE、设备指纹、日志、截图、模型、PTX、原始导出文件或含它们的压缩包。不要上传本机配置或校准凭据。
3. 在完成暂存后运行下方命令，检查每个文件及暂存差异。脚本按允许的路径、文件类型、内容特征和相对链接检查当前索引，不检查过去提交，也不能替代人工复核。
4. 核对[测试分析](testing.md)仍与代码版本一致。发布说明中保留显卡型号、驱动、已知缺陷和未覆盖项目。可选模型缓存没有包含在源码中。

```powershell
git status --short
git diff --cached --stat
git diff --cached --check
python -B tools/check_source.py
python -B -m unittest discover -s tests -p "test_*.py" -v
```

如使用无 Git 元数据的源码 ZIP，可先解压到空目录，在根目录运行 `python -B tools/check_source.py --archive`。此模式会检查所有文件，应在创建虚拟环境或私有构建目录之前执行。
