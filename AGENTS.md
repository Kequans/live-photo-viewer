# 实况照片灯箱协作指南

本项目面向 Windows 10/11 x64，交付物是可独立分发的 `ShikuangViewer.exe`。用户界面、错误信息和使用说明使用简体中文。

## 代码入口

- `viewer/browser.c` 负责后台扫描、文件名自然排序、当前选择和缩略图。刷新时只更新索引。扫描完成后按当前显示文件的完整路径重新定位；过期结果不得覆盖较新的目录。
- `viewer/viewer.c` 管理 Win32 窗口、菜单、快捷键和 Media Foundation 播放状态。实况与独立视频共用暂停、续播、定位、倍速和重播逻辑。
- `viewer/motion.c` 与 `viewer/frames.c` 解析照片边界和帧时间。处理输入前检查长度、偏移和整数范围。
- `viewer/desktop/` 是 .NET Framework 4.6 WinForms 界面。修改 C 与 C# 之间的回调时，同步检查 `viewer/ui.h` 和 `viewer/desktop/Program.cs` 的字段顺序、签名和封送类型。修改控件或命令编号时核对 `PlaybackDock.cs`。
- `AntdUI/src/AntdUI/` 是随仓库提供的第三方库。播放器的界面定制放在 `viewer/desktop/`。项目和第三方许可证分别见 `LICENSE` 和 `AntdUI/LICENSE`。

## 修改与验证

先定位功能入口、已有实现和对应测试，参考至少三处相近的实现或调用。沿用项目的命名、导入和布局，保持函数职责单一，优先复用现有代码。将任务拆成可验证的小改动，每一步运行相关测试，恢复任务时接着已有结果验证集成。对公共行为、边界输入、错误恢复和异步返回顺序补充回归测试。使用替身隔离外部依赖，覆盖率目标为 80% 以上。错误信息应指出用户可采取的操作，避免暴露敏感数据。

代码检索优先使用可用的 ACE `search_context`，其次用 `smart_search`，批量读取用 `read_file`。环境没有这些工具时，用 `rg` 或 `rg --files`。执行命令时指定工作目录，直接调用目标程序。常规文本修改优先使用 `apply_patch`。在 Windows PowerShell 中运行含中文的命令前，将控制台输入、输出编码设为无 BOM 的 UTF-8，并运行 `chcp 65001`。

1. 在 Linux 或 WSL 项目根目录运行 `python3 -m unittest discover -s viewer/tests -v`。需要 Python 3 和 C 编译器。合成输入测试可在干净检出中运行。原始样片测试从本地 `input_test/` 读取数据，解码与帧时间交叉验证分别使用环境变量 `FFMPEG` 和 `FFPROBE` 指定的可执行文件。
2. 在 Visual Studio **x64 Native Tools** 命令提示符运行 `viewer\build.cmd`。需要 C++ 桌面工具、Windows SDK、.NET SDK 8 或更高版本，以及 .NET Framework 4.6 targeting pack。脚本生成根目录和 `dist/` 下的两份相同 EXE。构建后重新运行 Python 测试，以检查图标、架构、内嵌组件和许可证。
3. 涉及窗口、播放或浏览交互时，在 Windows 桌面准备本地样片后，用 PowerShell 运行 `viewer\tests\windows-playback.ps1`。脚本在临时目录操作媒体，检查目录刷新、暂停保帧、全屏和导航等交互。交付说明中注明实际运行的测试和受环境限制的项目。

## Git 与发布

按功能小步提交，暂存前检查 `git status --short`，按文件执行 `git add`，提交前核对 `git diff --cached`。保留其他任务的改动。源码、构建脚本、图标原件和许可证随仓库发布。使用 `dist/ShikuangViewer.exe` 作为 GitHub Release 附件。本地 SDK 压缩包、个人样片、参考源码树和构建输出按根目录 `.gitignore` 管理。
