# GDmusic macOS 版

GDmusic macOS 版是原生 SwiftUI 音乐搜索与下载应用，通过 **GD 音乐台 API**（`music-api.gdstudio.xyz`）搜索歌曲、解析下载链接并保存到本地。支持 Apple Silicon 与 Intel，最低要求 macOS 13.0。直接使用安装包不需要安装 ffmpeg、Homebrew 或 Xcode。

## 普通用户：下载与安装

### 系统要求

- macOS 13.0 或更高版本
- Apple Silicon 或 Intel Mac（通用二进制）
- 可访问互联网（GD 音乐台 API、网易云歌单 API）

### 下载

- **应用安装包**：[GDmusic-macOS-v1.1.0.zip](https://github.com/wifi071209/GDmusic/releases/download/v1.1.0-macos/GDmusic-macOS-v1.1.0.zip)
- **SHA-256 校验文件**：[GDmusic-macOS-v1.1.0.zip.sha256](https://github.com/wifi071209/GDmusic/releases/download/v1.1.0-macos/GDmusic-macOS-v1.1.0.zip.sha256)
- **Release 页面**：[v1.1.0-macos](https://github.com/wifi071209/GDmusic/releases/tag/v1.1.0-macos)

> 请从 GitHub Releases 下载正式版本。GitHub Actions 的 Artifact 适合开发测试，可能会过期，不建议作为长期下载地址。

### 校验（可选但推荐）

把 zip 和 `.sha256` 下载到同一个目录（例如“下载”），然后在终端执行：

```bash
cd ~/Downloads
shasum -a 256 -c GDmusic-macOS-v1.1.0.zip.sha256
```

看到 `GDmusic-macOS-v1.1.0.zip: OK` 即表示文件完整。当前版本 SHA-256：

```text
a44a3ca0b310cd4b10f75b7969ad869cc8a7f31d8e61ba7d8a86c29f33f25a28
```

### 安装

1. 双击 `GDmusic-macOS-v1.1.0.zip` 解压，得到 `GDmusic.app`。
2. 将 `GDmusic.app` 拖入“应用程序”文件夹。
3. 在“应用程序”中双击运行。

### 首次打开被系统拦截怎么办

本版本使用 ad-hoc 签名，**未经 Apple 公证（Notarization）**，因此从网络下载后首次打开可能触发 Gatekeeper 提示。按下面任一种方式放行：

- **macOS 13 / 14**：在 Finder 中右键 `GDmusic.app` → 选择“打开” → 在弹窗中再次点击“打开”。
- **macOS 15 及以上**：先尝试打开一次，然后进入“系统设置 → 隐私与安全性”，在页面底部点击“仍要打开”，输入登录密码确认。
- **通用终端方式**：先确认已通过上面的校验，再移除隔离标记：

  ```bash
  sudo xattr -dr com.apple.quarantine /Applications/GDmusic.app
  open /Applications/GDmusic.app
  ```

> `xattr` 命令只是去掉 macOS 给网络下载文件添加的隔离标记，不会修改应用内容。如果不放心，可以跳过 Release 包，按下方“从源码构建”自行编译。

## 基本使用

1. 在“关键词”输入框输入歌曲名或歌手名，按回车或点击“搜索”。
2. 在结果列表中选择歌曲：单击选择一首，`Cmd + 单击` 多选，`Shift + 单击` 连续选择。
3. 选择音源（默认网易云音乐）和音质：128 / 192 / 320kbps / 无损 FLAC。
4. 点击“下载选中歌曲”下载选中项，点击“下载全部”下载当前列表全部歌曲。
5. 下载失败的项目会保留，点击“重试失败歌曲”只重试失败项。
6. 导入网易云歌单：在“歌单”输入框粘贴歌单链接或数字 ID，点击“导入歌单”。
7. 下载完成后的文件保存在 `~/Music/GDmusic/`，可点击“打开音乐文件夹”直接打开。

界面底部会显示当前状态、整体进度和日志。搜索、歌单导入和下载均在后台执行；关闭窗口会取消正在进行的任务。

## 常见问题

### 提示“无法验证开发者”或“已损坏，无法打开”

这是未公证应用在 macOS 上的 Gatekeeper 提示，不代表文件损坏。先按上面的“首次打开被系统拦截怎么办”处理；也可以核对 SHA-256 是否与 Release 中公布的一致。

### 为什么不需要安装 ffmpeg？

macOS 版使用系统自带的 Core Audio 工具 `/usr/bin/afconvert` 转换音频，不依赖 ffmpeg、Homebrew 或其他第三方运行时。OGG/WebM/WMA 等格式能否转换取决于 macOS 自带的 Core Audio 解码能力；无法转换但本身可播放的格式会保留原格式，无法识别且无法转换的数据会被拒绝。

### 搜索结果/下载失败

接口有频率限制，遇到 429/502/503/504 或网络波动时会自动退避重试；如果仍失败，界面会显示状态并保留失败歌曲，等待片刻后点击“重试失败歌曲”即可。

### 下载的音乐保存在哪里？

默认保存在 `~/Music/GDmusic/`。MP3 写入 ID3v2.3 标签，并在有封面数据时写入 APIC；FLAC 写入 Vorbis Comment，并在有封面数据时写入 PICTURE 块。

## 功能概览

- 搜索前 10 首歌曲，支持 10 个音源切换与动态状态显示
- 4 档音质：128 / 192 / 320kbps / 无损 FLAC（`br=999`）
- 无损请求实际回退 MP3 时按实际格式保存并在日志提示
- 网易云歌单链接/ID 导入，最多 3000 首
- 多选、下载全部、顺序批量下载、失败项重试
- GD API 滑动窗口限流（5 次/11 秒、10 次/61 秒）
- 429/502/503/504 与网络错误指数退避重试，读取 `Retry-After`
- 下载链接 5 分钟缓存，失效后自动刷新
- `.part` 临时文件、HTTP Range 断点续传、大小校验与原子替换
- 文件魔数识别音频格式，MP3/FLAC 直接写标签，其他格式尝试转 FLAC

## 从源码构建（开发者）

环境要求：macOS 13.0+、Xcode 15+ 或 Command Line Tools（Swift 5.9+）。当前 GitHub Actions 已在 macOS 15、Xcode 16.4、Swift 6.1.2 上验证通过。

```bash
swift build
swift test
swift run GDmusic
```

生成 `.app` 包：

```bash
bash macOS/build_app.sh
open dist/GDmusic.app
```

生成同时支持 Apple Silicon 和 Intel 的通用包：

```bash
GDMUSIC_UNIVERSAL=1 bash macOS/build_app.sh
```

GitHub Actions 工作流位于 [`.github/workflows/build-macos.yml`](.github/workflows/build-macos.yml)，相关源码推送会自动运行 `swift build`、`swift test`、`.app` 打包并上传 `GDmusic-macOS` Artifact。Release 附件 `GDmusic-macOS-v1.1.0.zip` 即来自通过验证的通用构建产物。

## 目录结构

- `Package.swift`：SwiftPM 清单
- `Sources/GDmusicCore/`：网络、限流、歌单、格式识别、标签、下载与转换核心
- `Sources/GDmusicMac/`：SwiftUI 应用与打包入口
- `Tests/GDmusicCoreTests/`：核心单元测试
- `macOS/Info.plist`：应用包信息
- `macOS/build_app.sh`：组装 `dist/GDmusic.app`、生成 `.icns` 图标并 ad-hoc 签名
- `macOS/AppIcon.png`：应用图标源文件

## 编码与许可证

- Swift 与 Markdown 文件使用 UTF-8；Windows C++ 源文件继续使用 GBK/CP936，不受 macOS 版影响。
- 许可证沿用根目录 `LICENSE` 中的 PolyForm Noncommercial License 1.0.0，禁止商业用途。
