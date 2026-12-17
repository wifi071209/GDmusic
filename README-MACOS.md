# GDmusic macOS 版

这是 GDmusic 的原生 macOS 移植版，使用 Swift 5.9+、SwiftUI 与 SwiftPM 实现。它复用原有的 GD 音乐台 API 协议和下载/标签规则，但不依赖 Windows 头文件或 Win32 API。

## 环境要求

- macOS 13.0 或更高版本
- Xcode 15+ 或 Command Line Tools（Swift 5.9+）
- 无第三方 Swift 包依赖
- 音频转换使用 macOS 自带的 `/usr/bin/afconvert`（Core Audio）

> 当前仓库已通过 GitHub Actions 的 macOS 15 环境（Xcode 16.4 / Swift 6.1.2）验证：`swift build`、`swift test`、`.app` 打包和 Artifact 上传均成功。CI 使用 `GDMUSIC_UNIVERSAL=1` 生成同时包含 `arm64` 与 `x86_64` 的通用应用。

## 包结构与产物

- `Package.swift`：SwiftPM 清单
- `Sources/GDmusicCore`：共享核心库 `GDmusicCore`
  - GD API 搜索、歌曲链接、封面解析、5 分钟链接缓存
  - 接口限流（5 次/11 秒、10 次/61 秒）与 4 次指数退避重试
  - 网易云歌单导入（支持 ID 和常见链接，最多 3000 首，缺失歌曲按 200 首批量补齐）
  - `.part` 临时文件下载、HTTP Range 断点续传、超时/403/404/416/429/5xx 重试与链接刷新
  - 文件魔数识别 MP3/FLAC/M4A/WAV/OGG/WebM 等格式
  - 非 MP3/FLAC 音频通过 Core Audio `afconvert` 转为标准 FLAC
  - MP3 写入 ID3v2.3 文本帧与 APIC 封面
  - FLAC 写入 Vorbis Comment 与 PICTURE 封面块
- `Sources/GDmusicMac`：SwiftUI 可执行程序，产品名为 `GDmusic`
- `Tests/GDmusicCoreTests`：核心解析、格式识别、标签写入测试
- `macOS/Info.plist`：应用包信息
- `macOS/build_app.sh`：生成 `dist/GDmusic.app` 并基于 `macOS/AppIcon.png` 生成应用图标
- `macOS/AppIcon.png`：从原 Windows `GDmusic.ico` 提取的 256px 应用图标

## 构建和运行

在仓库根目录执行：

```bash
swift build
swift test
swift run GDmusic
```

`swift run GDmusic` 会启动一个原生 SwiftUI 窗口（没有 `.app` 包时也能运行）。需要可拖入“应用程序”的 `.app` 时：

```bash
bash macOS/build_app.sh
open dist/GDmusic.app
```

脚本会构建 Release 可执行文件、组装 `dist/GDmusic.app`、复制许可证，并在可用时执行本机 ad-hoc 签名。

如需在本机生成同时支持 Apple Silicon 与 Intel 的通用应用：

```bash
GDMUSIC_UNIVERSAL=1 bash macOS/build_app.sh
```

GitHub Actions 配置文件位于 `.github/workflows/build-macos.yml`，每次相关源码推送会自动运行构建，并上传 `GDmusic-macOS` Artifact（其中的 `GDmusic-macOS.zip` 即通用 `.app` 压缩包）。

## 保存目录

macOS 版将歌曲保存到：

```text
~/Music/GDmusic/
```

点击界面的「打开音乐文件夹」会直接打开该目录。

## 功能说明

- 搜索前 10 首歌曲，支持 10 个音源切换和动态状态显示
- 4 档音质：128 / 192 / 320kbps / 无损 FLAC（`br=999`）
- 网易云歌单链接/ID 导入，支持多选、下载全部、批量顺序下载
- 失败项保留并可「重试失败歌曲」
- 无损请求回退为 MP3 时，按实际格式保存、写入 ID3 标签并在日志提示
- 下载完成报告大小、实际码率、实际格式、封面嵌入结果与转换警告
- 界面在后台异步执行网络任务，窗口保持响应；关闭窗口会取消当前任务

### 音频格式与转换

- MP3/FLAC 直接保存并写标签。
- M4A/AAC/ALAC/WAV 等 Core Audio 可解码格式会调用系统 `afconvert` 转为 FLAC，再写入 Vorbis Comment 和封面。
- 若系统无法转换但原始文件本身是可播放且安全的格式（非 APE），按原格式保存并给出警告；无法识别且无法转换的数据会被拒绝。
- 不依赖用户安装 `ffmpeg`。OGG/WebM/WMA 能否转换取决于 macOS 自带的 Core Audio 解码能力。

## 在 Mac 上的验证清单

1. `swift test`：应覆盖歌单 ID 解析、格式魔数识别、封面检测、MP3/FLAC 标签写入。
2. `swift build` 和 `bash macOS/build_app.sh`：确认无编译/链接错误。
3. `open dist/GDmusic.app`，搜索「起风了」，确认展示前 10 首。
4. 下载单曲，确认 `~/Music/GDmusic/` 文件可播放；用 `ffprobe` 检查 `title/artist/album` 与 `attached_pic`。
5. 测试无损回退 MP3、歌单导入、多选批量下载、失败重试，以及 M4A 转 FLAC。
6. 检查 `dist/GDmusic.app/Contents/Info.plist` 包含最低系统版本 13.0 和网络许可配置。

## 编码与许可证

- Swift/README 文件使用 UTF-8；原 Windows 项目的 `.cpp/.h/.rc` 仍保持 GBK/CP936，不受此移植影响。
- 许可证沿用根目录 `LICENSE` 中的 PolyForm Noncommercial License 1.0.0，禁止商业用途。
