# 实况照片灯箱 · ShikuangViewer

**简体中文** · [English](README_en.md)

在 Windows 上打开华为、荣耀手机拍摄的实况 JPG，点击照片就能播放其中的画面和原声。打开一张照片后，还可以用方向键翻看同一文件夹里的照片、动图和视频。

**Windows 10 / 11 x64** · **单文件 EXE** · [GPL-3.0-only](LICENSE)

![烟花实况播放演示：左侧缩略图用 LIVE 和 MP4 区分实况照片与视频，底部显示播放时间和帧号](assets/功能播放展示_show.gif)

<details>
<summary>查看播放器启动界面</summary>

![播放器启动界面：将照片或视频拖入窗口，或点击左下角的「打开文件」](assets/界面展示.png)

</details>

## 快速开始

1. 从仓库主页的 **Releases** 下载 `ShikuangViewer.exe`，放到准备长期使用的文件夹。运行环境为 Windows 10 / 11 x64，需 .NET Framework 4.6 或更高的 4.x 版本。
2. 双击启动，把实况 JPG 拖进窗口，或按 `Ctrl+O` 打开。也可以直接把文件拖到 EXE 图标上。
3. 按**空格**播放。再次按空格会停在当前帧，再按一次从该处继续。按 `R` 从头重播。实况自然播完后，画面会回到原始照片。

要从资源管理器双击打开，可在「设置 → 设置为默认播放程序」登记播放器，再到 Windows「默认应用」中选择文件类型。实况 JPG 和普通 JPG 共用同一关联。移动 EXE 后，可在新位置重新登记。

## 支持的格式

| 类型 | 文件格式 | 播放与浏览 |
| --- | --- | --- |
| 实况照片 | 带华为或荣耀 `LIVE_` 尾标的 JPEG，以及封面后紧接完整 MP4 的 JPEG | 先显示原始照片，点击播放内嵌音视频。缩略图标记为 **LIVE** |
| 动图 | 多帧 GIF、动态 WebP、APNG（`.png` 或 `.apng`） | 按文件记录的帧时长和循环设置自动播放，支持暂停、拖动和逐帧查看 |
| 静态照片 | JPEG（含 JFIF）、PNG、BMP、单帧 GIF、TIFF、WebP、HEIC、HEIF、AVIF | 直接显示照片，多页 TIFF 显示首页 |
| 独立视频 | MP4、MOV、M4V、WMV、AVI、MKV、WebM | 选中即播放。视频缩略图统一标记为 **MP4**，列表保留原始文件名 |

WebP、HEIC、HEIF 和 AVIF 依赖 Windows 已安装的图像解码器。视频通过 Windows Media Foundation 播放，能否播放取决于系统对容器和编码的支持。例如，采用 HEVC 编码的素材需要系统具备 HEVC 解码能力。

## 浏览与播放

打开文件时，播放器会在后台索引同一文件夹，按文件名自然排序并选中当前项。按 `T` 展开左侧缩略图，可直接点击跳转；右下角显示当前位置和文件总数。新增、移走或重命名文件后，按 `F5` 刷新目录索引，当前播放进度会保留。

点击或拖动底部进度条即可定位。播放时拖动，松手后继续播放；暂停时拖动，松手后停在选中的画面。进度条显示当前时间和总时长，有可用帧信息时还会显示帧号。点击右侧倍速可在 **0.5×、0.75×、1×、1.25×、1.5× 和 2×** 之间选择，灰色档位表示当前媒体不支持该速度。

| 操作 | 默认快捷键 |
| --- | --- |
| 打开文件 | `Ctrl+O` |
| 上一项 / 下一项 | `↑` / `↓` 或 `A` / `D`。焦点在进度条外时也可用 `←` / `→` |
| 播放 / 暂停 / 继续 | `空格` 或 `P` |
| 从头重播 | `R` |
| 上一帧 / 下一帧 | 先点击进度条或用 `Tab` 聚焦，再按 `←` / `→` |
| 跳到开头 / 结尾 | 进度条获得焦点后按 `Home` / `End` |
| 展开 / 收起缩略图 | `T` |
| 刷新目录索引 | `F5` 或 `Ctrl+R` |
| 切换全屏 | `F11` |
| 退出全屏 / 关闭播放器 | `Esc`（窗口模式下关闭） |

「设置 → 自定义快捷键」可修改上一项、下一项、播放 / 暂停和缩略图的按键。若已将 `F5` 分配给其他操作，可用 `Ctrl+R` 刷新目录。

## 从源码构建

在 Windows 上安装 Visual Studio 的「使用 C++ 的桌面开发」工作负载、Windows SDK、.NET SDK 8 或更高版本，以及 .NET Framework 4.6 Targeting Pack。在 **x64 Native Tools Command Prompt for VS** 中进入项目根目录并运行：

```bat
viewer\build.cmd
```

构建脚本会编译仓库内的 AntdUI 和原生播放核心，将它们嵌入 EXE，并将同一份可执行文件写入项目根目录和 `dist/ShikuangViewer.exe`。首次启动时，播放器会将播放核心释放到 `%LOCALAPPDATA%\ShikuangViewer\bin` 供后续启动复用。

### 运行测试

在 Linux 或 WSL 中安装 Python 3 和 C 编译器，然后从项目根目录运行：

```sh
python3 -m unittest discover -s viewer/tests -v
```

测试覆盖实况视频边界、损坏输入、动图和帧时间表。构建后还会检查 EXE 的架构与内嵌组件。实拍样片测试从本地 `input_test/` 读取文件，缺少对应样片时会跳过。可通过环境变量 `FFMPEG` 和 `FFPROBE` 指定工具，验证音视频解码与帧时间。

Windows 桌面交互回归脚本需要脚本中指定的本地样片。准备好样片并构建 EXE 后，在项目根目录的 PowerShell 中运行：

```powershell
.\viewer\tests\windows-playback.ps1
```

## 作者与致谢

- **作者** · [@Kequans](https://github.com/Kequans)
- **live-photo-box** 提供了灯箱交互参考，以及本项目移植的华为、荣耀实况照片尾标解析实现。[上游项目](https://github.com/lengxiqwq/live-photo-box)
- **AntdUI** 提供播放器使用的 WinForms 界面控件，采用 Apache License 2.0。[AntdUI 许可证](AntdUI/LICENSE)
- 感谢 **Codex** 协助开发与测试。

## 许可证

ShikuangViewer 采用 **GNU General Public License v3.0**（`GPL-3.0-only`），其中的实况照片解析代码移植自同样采用 GPLv3 的 live-photo-box。你可以使用、修改和再分发播放器，包括商业分发。向他人分发修改版时，须按 GPLv3 授权整个衍生作品，并保留适用的版权与许可声明。分发 EXE 时，还须按第 6 条向接收者提供对应的完整源码；通过 GitHub Releases 分发时，可以在同一发布页提供与 EXE 匹配的源码及构建脚本。[项目许可证全文](LICENSE)
