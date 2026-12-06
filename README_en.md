# ShikuangViewer

[简体中文](README.md) · **English**

Open a motion photo taken on a Huawei or Honor phone and click the image to play the video and sound embedded in the JPEG. Use the arrow keys to browse other photos, animations, and videos in the same folder.

**Windows 10 / 11 x64** · **Single-file EXE** · [GPL-3.0-only](LICENSE)

![A fireworks motion photo in ShikuangViewer. The sidebar marks motion photos as LIVE and videos as MP4. The timeline shows the playback time and frame number.](assets/功能播放展示_show.gif)

<details>
<summary>View the startup screen</summary>

![The empty player window. Drop a photo or video into the window, or use the Open File button at the lower left.](assets/界面展示.png)

</details>

## Quick start

1. Download `ShikuangViewer.exe` from **Releases** on the repository home page. Save it where you plan to keep it. The player requires 64-bit Windows 10 or 11 and .NET Framework 4.6 or a later 4.x release.
2. Launch the player and drop your motion photo (`.jpg`) into the window, or press `Ctrl+O` to open it. You can also drop a file directly onto the EXE.
3. Press `Space` to play. Press it again to pause on the current frame, then once more to resume. Press `R` to replay from the beginning. When a motion photo finishes playing, the player returns to the original still image.

The player interface is in Simplified Chinese. To open files from Explorer by double-clicking, select **设置 → 设置为默认播放程序** (Settings → Set as default player), then choose the file types in Windows **Default apps**. Motion photos and ordinary photos with the `.jpg` extension share the same association. If you move the EXE, register it again from its new location.

## Supported formats

| Media | Formats | Behavior |
| --- | --- | --- |
| Motion photos | JPEGs with the Huawei or Honor `LIVE_` footer, or JPEGs with a complete MP4 immediately after the still image | The original photo appears first. Click it to play the embedded video with sound. Thumbnails carry a **LIVE** badge. |
| Animated images | Multi-frame GIF, animated WebP, APNG (`.png` or `.apng`) | Animations play automatically with the file’s frame timing and loop settings. You can pause, seek, or step through frames. |
| Still images | JPEG (including JFIF), PNG, BMP, single-frame GIF, TIFF, WebP, HEIC, HEIF, AVIF | Multi-page TIFF files open on their first page. |
| Videos | MP4, MOV, M4V, WMV, AVI, MKV, WebM | Videos play when selected. All video thumbnails carry an **MP4** badge, and the list shows the original filename and extension. |

WebP, HEIC, HEIF, and AVIF use the image decoders installed on Windows. Video playback uses Windows Media Foundation and depends on system support for the file’s container and codec. HEVC footage, for example, requires an HEVC decoder.

## Browsing and playback

Opening a file indexes its folder in the background. The player sorts filenames in natural order and selects the file you opened. Press `T` to show the thumbnail sidebar and click a thumbnail to jump to it. The lower-right corner shows your position and the total number of files. After adding, moving, or renaming files, press `F5` to refresh the index while keeping your playback position.

Click or drag the timeline to seek. If playback was running, it resumes when you release the slider. If it was paused, the selected frame stays on screen. The timeline shows elapsed time, total duration, and frame numbers when available. Click the speed control next to it to choose **0.5×, 0.75×, 1×, 1.25×, 1.5×, or 2×**. Speeds unavailable for the current file appear dimmed.

| Action | Default shortcut |
| --- | --- |
| Open a file | `Ctrl+O` |
| Previous / next file | `↑` / `↓` or `A` / `D`. You can also use `←` / `→` when the timeline is unfocused. |
| Play / pause / resume | `Space` or `P` |
| Replay from the beginning | `R` |
| Previous / next frame | Click the timeline or focus it with `Tab`, then press `←` / `→`. |
| Jump to the beginning / end | `Home` / `End` with the timeline focused |
| Show / hide thumbnails | `T` |
| Refresh the folder index | `F5` or `Ctrl+R` |
| Toggle full screen | `F11` |
| Leave full screen or close the player | `Esc` leaves full screen. In windowed mode it closes the player. |

Under **设置 → 自定义快捷键** (Settings → Customize shortcuts), you can reassign the keys for previous file, next file, play/pause, and thumbnails. If you assign `F5` to another action, `Ctrl+R` still refreshes the folder.

## Build from source

On Windows, install the Visual Studio **Desktop development with C++** workload, the Windows SDK, .NET SDK 8 or later, and the .NET Framework 4.6 Targeting Pack. Open the **x64 Native Tools Command Prompt for VS** at the repository root and run

```bat
viewer\build.cmd
```

The build script compiles the bundled AntdUI library and the native playback core, then embeds both in the EXE. It writes identical copies to the repository root and `dist/ShikuangViewer.exe`. On first launch, the player extracts the native core to `%LOCALAPPDATA%\ShikuangViewer\bin` and reuses it on later launches.

### Run the tests

On Linux or WSL, install Python 3 and a C compiler. Run the test suite from the repository root.

```sh
python3 -m unittest discover -s viewer/tests -v
```

The tests cover embedded video boundaries, damaged files, animated images, and frame timing. After a build, they also check the EXE’s architecture and embedded components. Tests that use camera samples look in `input_test/` and skip missing samples. Set the `FFMPEG` and `FFPROBE` environment variables to the paths of those tools to verify audio and video decoding and frame timestamps.

To run the Windows desktop interaction tests, build the EXE and supply the local media samples named in the script. From PowerShell at the repository root, run

```powershell
.\viewer\tests\windows-playback.ps1
```

## Author and acknowledgments

- **Author** · [@Kequans](https://github.com/Kequans)
- **live-photo-box** inspired the lightbox controls and provided the Huawei and Honor motion photo footer parser adapted for this player. [Upstream project](https://github.com/lengxiqwq/live-photo-box)
- **AntdUI** provides the WinForms controls and is distributed under the Apache License 2.0. [AntdUI license](AntdUI/LICENSE)
- Thanks to **Codex** for help with development and testing.

## License

ShikuangViewer is licensed under the **GNU General Public License v3.0** (`GPL-3.0-only`). Its motion photo parser includes code adapted from the GPLv3-licensed live-photo-box project. You may use, modify, and redistribute the player, including commercially. If you distribute a modified version, license the entire derivative work under GPLv3 and keep the applicable copyright and license notices. When distributing an EXE, provide recipients with the complete corresponding source as required by section 6. For GitHub Releases, you can provide the matching source and build scripts on the same release page. [Full license text](LICENSE)
