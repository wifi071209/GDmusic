# GDmusic 项目开发指南

## 项目简介

GDmusic 仓库同时包含 Windows 原生 C++ 版和 macOS 原生 SwiftUI 版，二者均通过 GD音乐台 API（`music-api.gdstudio.xyz`）搜索并下载歌曲（默认音源为网易云音乐，API 参数 `source=netease`）。

### Windows 原生 C++ 版

Windows 版提供：

- **控制台版**：`获取歌曲.cpp`
- **原生 Win32 GUI 版**：`gui_main.cpp`
- **共享核心**：`music_core.h` / `music_core.cpp`（网络、JSON、搜索、取链接、下载、ID3 标签等）

Windows 版的两个入口均支持前 10 首搜索结果、4 档音质（128 / 192 / 320kbps / 无损 FLAC）。MP3 写入 ID3v2.3 标签（标题、艺术家、专辑），有专辑封面时写入 APIC 封面帧；FLAC 不写 ID3，改写 Vorbis Comment 标签，并在有专辑封面时写入 PICTURE 块。请求无损但实际拿到 MP3 链接时，按实际格式保存并写入 ID3。GUI 还支持切换音源、查看音源可用性、导入网易云歌单和批量下载；非 MP3/FLAC 音频会自动转换为标准 FLAC，确保可直接播放。

- **控制台入口**：`获取歌曲.cpp`（GBK/ANSI，代码页 936，不带 BOM）
- **GUI 入口**：`gui_main.cpp`（GBK/ANSI，代码页 936，不带 BOM）
- **核心文件**：`music_core.h` / `music_core.cpp`（GBK/ANSI，代码页 936，不带 BOM）
- **资源文件**：`app.rc`、`GDmusic.ico`、`GDmusic.manifest`
- **GUI 产物**：`dist\GDmusic.exe`（x64 Release、静态 CRT、无控制台窗口）

### macOS 原生 SwiftUI 版

- **SwiftPM 清单**：`Package.swift`（macOS 13.0+）
- **核心库**：`Sources/GDmusicCore/`（搜索、歌单、限流、下载、格式识别、转换、标签）
- **应用与界面**：`Sources/GDmusicMac/`（SwiftUI）
- **测试**：`Tests/GDmusicCoreTests/`
- **应用配置与打包**：`macOS/Info.plist`、`macOS/build_app.sh`、`macOS/AppIcon.png`
- **CI 与发布**：`.github/workflows/build-macos.yml`；Release 版本使用 `v1.1.0-macos` 标签，附件为 `GDmusic-macOS-v1.1.0.zip` 与 `.sha256`

macOS 版支持前 10 首搜索结果、10 个音源、4 档音质、网易云歌单导入、批量下载、失败重试、MP3 ID3v2.3 标签（封面可用时写 APIC）和 FLAC Vorbis Comment 标签（封面可用时写 PICTURE）。音频转换使用系统自带的 `/usr/bin/afconvert`，无法转换但可播放的原始格式会保留，无法识别且无法转换的数据会被拒绝。应用提供 Apple Silicon 与 Intel 通用构建。

## Windows 版构建与运行

### Windows 编译环境

- **编译器**：MSVC（Visual Studio 2026，工具集 v145）
- **标准**：C++20
- **依赖**：仅 Windows SDK（WinHTTP、Common Controls、Shell、Media Foundation），无第三方运行时
- **链接库**：`winhttp.lib`、`comctl32.lib`、`shell32.lib`、`mfplat.lib`、`mfreadwrite.lib`、`mfuuid.lib`、`ole32.lib`

### 编译命令

控制台版：

```cmd
msbuild GDmusic.vcxproj /p:Configuration=Release /p:Platform=x64
```

也可直接使用 `cl`（需同时编译核心）：

```cmd
cl 获取歌曲.cpp music_core.cpp /EHsc
```

GUI 版（推荐）：

```cmd
msbuild GDmusicGUI.vcxproj /p:Configuration=Release /p:Platform=x64
```

也可直接构建整个解决方案：

```cmd
msbuild GDmusic.slnx /p:Configuration=Release /p:Platform=x64
```

GUI 的 Release|x64 输出为 `dist\GDmusic.exe`，使用 `/MT` 静态运行库，并内嵌图标与清单，单个 exe 即可复制运行。

> **编码注意**：`.cpp` / `.h` / `.rc` 源文件必须是 GBK/ANSI（代码页 936）且不带 BOM。MSVC 按系统 ANSI 代码页（936）解析即可。**切勿添加 `/utf-8`**，否则中文注释与字符串会乱码。`GDmusic.manifest` 为 ASCII/UTF-8，不包含中文。

### 运行

- 控制台版：直接运行生成的 `获取歌曲.exe`，按提示输入关键词、歌曲序号（1-10）和音质序号。
- GUI 版：运行 `dist\GDmusic.exe`，在顶部输入关键词后按回车或点击「搜索」，在列表中选中歌曲、选择音质，然后点击「下载选中歌曲」。

## macOS 版构建与测试

- 环境：macOS 13.0+、Xcode 15+ 或 Command Line Tools（Swift 5.9+）。
- 开发调试：

  ```bash
  swift build
  swift test
  swift run GDmusic
  ```

- 生成 `.app`：

  ```bash
  bash macOS/build_app.sh
  GDMUSIC_UNIVERSAL=1 bash macOS/build_app.sh
  ```

- CI：`.github/workflows/build-macos.yml` 在 `macos-15` 上执行 `swift build`、`swift test`、通用 `.app` 打包并上传 `GDmusic-macOS` Artifact。
- 发布：Release 附件为 `GDmusic-macOS-v1.1.0.zip` 和对应 `.sha256`；更新版本时需同步 `macOS/Info.plist`、README 与 SHA-256。

## 功能流程

> 以下流程对 Windows 和 macOS 版基本一致；涉及 Win32、`WM_APP`、Windows Media Foundation、`音乐\` 目录的表述仅适用于 Windows 版。macOS 版使用 SwiftUI 异步任务、Core Audio `afconvert`，保存目录为 `~/Music/GDmusic/`。

1. 输入关键词后调用共享核心的 `search_songs(keyword, source)`，使用所选音源搜索并展示前 10 首歌曲（序号、歌曲名、歌手、专辑）。
2. 选择歌曲和 4 档音质之一：
   - 标准音质 (128kbps)
   - 高品音质 (192kbps)
   - 超高音质 (320kbps)
   - 无损音质 (FLAC)
3. `download_song` 统一完成：获取下载链接 → 下载到 `.part` 临时文件（支持失败重试、刷新链接、HTTP Range 断点续传和大小校验）→ 去除旧 ID3 → 按文件内容识别实际格式 → 非 MP3/FLAC 自动通过 Windows Media Foundation 转为标准 FLAC → 获取并嵌入专辑封面 → 写入标签（MP3 写 ID3v2.3/APIC，FLAC 写 Vorbis Comment/PICTURE）→ 写入最终 `.part` 后原子重命名。无法识别且无法转换的音频会拒绝保存。
4. GUI 版支持粘贴网易云歌单链接或数字 ID 导入歌单（读取 `music.163.com/api/v6/playlist/detail`，超过 1000 首时用批量歌曲详情接口补齐，单次最多导入 3000 首并提示截断）。
5. GUI 版支持列表多选和「下载全部」，批量下载在同一个后台线程中按顺序执行，显示当前歌曲与整体进度，并逐首写入日志。存在失败项时会保留失败歌曲并启用「重试失败歌曲」按钮，仅重试失败项。
6. GUI 版在后台线程执行搜索、歌单导入与下载，通过 `WM_APP` 消息回传结果/进度，界面保持响应；保存目录为 exe 所在目录下的 `音乐\`。
7. 无损请求实际回退为 MP3 时，GUI 日志与控制台输出都会提示，并按 MP3 写入 ID3 标签。

## Windows GUI 界面结构（v1.2.0）

- 左侧边栏：应用标题、10 个音源导航列表（带状态指示点与动态可用性摘要）、网易云歌单链接/ID 输入框与「导入歌单」按钮、底部「打开音乐文件夹」按钮
- 顶部统一工具栏：左侧搜索框（支持回车搜索与 `Ctrl+F` 聚焦）+「搜索」按钮；右侧音质下拉框 + 主按钮「下载选中」+「下载全部」+ 条件高亮「重试失败」按钮
- 中部主内容区：上下文标题条（含当前列表标题、数量/选中统计与「活动日志」展开开关）+ 边缘延伸的 ListView 报表（`#` / 歌曲名 / 歌手 / 专辑，整行选中、支持多选与空状态引导）
- 可折叠活动日志抽屉：默认收起，点击「活动日志」或按 `Ctrl+L` 展开，内置只读滚动日志与「清空」按钮
- 底部轻量状态条：左侧单行状态文本 + 右侧自绘抗锯齿圆角胶囊进度条
- 任务进行中禁用搜索、导入、音源、列表、音质与下载相关控件；关闭窗口时请求取消后台任务
- 支持窗口缩放（最小 `980×620` dp）、PerMonitorV2 DPI 感知、双缓冲绘制与 Windows 11 浅色标题栏融色

## 编码规范

- **源文件编码**：`获取歌曲.cpp`、`music_core.h`、`music_core.cpp`、`gui_main.cpp`、`app.rc` 必须保持 **GBK/ANSI（代码页 936）且不带 BOM**。
- **编辑方式**：编辑器或脚本若默认按 UTF-8 读写，直接保存会破坏中文字面量。改前先确认编码，改后做 CP936 往返校验（`decode(encode(text)) == text`）。
- **资源文件**：`app.rc` 使用 `#pragma code_page(936)`，并包含图标、版本信息与清单资源（ID 1、类型 24）。
- **控制台输出**：使用 `WriteConsoleW` / `ReadConsoleW` 操作宽字符，不依赖系统代码页，避免乱码。
- **字符串处理**：内部统一使用 `std::wstring`，与外部 API 通信时转换为 UTF-8。
- **文件名安全**：`safe_filename` 过滤非法字符，确保保存路径合法。
- **macOS 版编码**：`.swift`、`Package.swift`、`README-MACOS.md` 使用 UTF-8；上述 GBK/CP936 规则只适用于 Windows C++ 源文件与资源文件。
- **输入校验**：GUI 搜索空关键词、未选歌曲、无效路径、网络失败均通过日志与消息框提示。

## 调试与测试

- Windows C++ 版无单元测试；修改后需用 MSBuild 构建控制台版与 GUI 版 Release|x64，确认无编译/链接错误。
- macOS SwiftPM 版有 `Tests/GDmusicCoreTests`：修改后需执行 `swift build`、`swift test`，并在 macOS 或 GitHub Actions 上验证 `macOS/build_app.sh`（CI 使用 `GDMUSIC_UNIVERSAL=1`）。
- 编码校验：对所有修改/新增的 `.cpp` / `.h` / `.rc` 进行 CP936 往返校验，确认无 UTF-8 BOM。
- 单文件检查：使用 `dumpbin /dependents dist\GDmusic.exe` 确认仅依赖系统 DLL，无 `VCRUNTIME140.dll` / `MSVCP140.dll`；使用 `dumpbin /headers` 确认子系统为 Windows。
- 资源和清单检查：确认 exe 中存在图标与 RT_MANIFEST 资源，清单包含 Common Controls v6、PerMonitorV2 与 `asInvoker`。
- GUI 实测：输入「起风了」搜索，确认列表显示前 10 首；选择歌曲后下载，确认进度推进、日志显示保存路径、文件存在且大小正常；检查 MP3 的 ID3v2.3/APIC 或 FLAC 的 Vorbis Comment/PICTURE；测试无损回退 MP3、空关键词和网络失败提示。
- 歌单与批量下载：导入网易云歌单确认列表数量和歌单名；多选或「下载全部」确认整体进度、逐首日志和成功/失败汇总；模拟失败后确认「重试失败歌曲」只重试失败项并更新失败列表。
- 标签完整性：可用 `ffprobe` 检查 `title/artist/album` 与 `attached_pic`，并用 `ffmpeg` 解码验证文件未损坏（这些仅是开发测试工具，不是运行依赖）。
- 音源切换与格式转换：切换不同音源确认可用性文本更新；用 M4A/无扩展名音频测试自动转 FLAC、标签、封面和可解码性，确认不可识别数据不会保存。
- 控制台回归：运行控制台版完成同样的搜索、选择、下载流程，确认原有行为未受影响。

## 注意事项

- **音源列表**：Windows 版由 `kMusicSources`（`music_core.cpp`）定义，macOS 版由 `GDmusicCatalog.sources`（`Sources/GDmusicCore/Models.swift`）定义；`MUSIC_SOURCE` 仍作为 Windows 控制台版和未指定 source 时的默认音源。
- **音源可用性**：按 GD 音乐台 2026-12-12 文档，当前标为可用的是 `netease`、`joox`、`bilibili`，其余音源标为暂未开放。GUI 下拉框显示初始可用性，搜索后根据成功/429/503/4xx 等结果动态更新状态；暂未开放音源仍可尝试搜索。
- **歌曲源记录**：搜索结果的 `SongInfo.source` 保存实际音源，下载时使用该歌曲自己的 source，避免切换下拉框后影响已加载列表。网易云歌单固定使用 `netease`。
- **API 地址**：`https://music-api.gdstudio.xyz/api.php`。若搜索或下载失效，检查 `search_songs` 和 `get_song_url` 中的 URL 与参数格式。
- **网络超时与进度**：`http_get` 设置解析/连接/发送/接收超时，并在读循环中通过可选回调上报已接收字节与总大小；回调返回 `false` 可取消下载。
- **音质参数**：`get_song_url` 的 `br` 参数（128/192/320/999）由用户选择传入，999 表示请求无损；`detect_audio_ext` 根据实际链接修正扩展名。
- **ID3 / FLAC 标签**：MP3 写入 ID3v2.3（UTF-16 编码），兼容主流播放器；FLAC 不写 ID3，改写 `VORBIS_COMMENT`（TITLE/ARTIST/ALBUM/ALBUMARTIST/ENCODER）。有专辑和封面信息时，MP3 写入 APIC，FLAC 写入 PICTURE（封面类型 3）。
- **专辑封面**：GD 搜索结果通过 `types=pic&size=500`（失败回退 300）解析 `pic_id`；网易云歌单导入直接使用歌曲详情中的专辑 `picUrl`。封面下载失败不会阻断音频保存，会在日志中提示。
- **音频格式规范化**：下载后先按魔数识别实际格式，不盲信 URL 扩展名。MP3/FLAC 直接保存并写标签；M4A/AAC/WAV/OGG/WebM 等通过 Windows Media Foundation 内置解码器转为 FLAC，再写 Vorbis Comment/PICTURE。若转换失败但原始容器属于常见可播放格式，则保留原始格式并提示；不可识别内容拒绝保存。
- **网易云歌单**：GUI 调用 `https://music.163.com/api/v6/playlist/detail?id=[ID]&n=1000&s=8`；超过 1000 首时按 200 首一批调用 `/api/song/detail` 补齐。支持纯数字 ID、标准歌单链接、带 `#/playlist?id=` 的链接与 `/playlist/[ID]` 路径。
- **批量下载**：列表允许多选（单击单选，Ctrl+单击增减，Shift+单击连续选择）；「下载选中歌曲」下载所有选中项，「下载全部」下载当前列表全部歌曲。批量任务顺序执行并继续处理单曲失败，结束后汇总成功/失败数量，并启用「重试失败歌曲」按钮仅重试失败项。重试成功后移除成功项，仍失败项保留；重新搜索/导入或开始新下载会清空失败记录。
- **接口限流**：GD 音乐台文档当前限制为 10 秒内不超过 5 次、1 分钟内不超过 10 次；`gd_api_get` 内置滑动窗口限流，对 429/502/503/504/网络错误进行 4 次指数退避+随机抖动重试，并读取 `Retry-After`。网易云歌单接口不经过该限流器。
- **下载稳定性（v1.1.0）**：`get_song_url` 将成功链接缓存 5 分钟；403/404/416/网络中断时会失效缓存并重新取链。`http_download_to_file` 使用 `.part` 临时文件、`Range`/`Content-Range` 断点续传和 Content-Length 校验；最终文件通过 `.part` + `MoveFileExW` 原子替换。
- **版本号**：Windows 版在 `app.rc` 中为 `1.2.0.0`，Release 产物按版本分别保存；macOS 版在 `macOS/Info.plist` 中为 `1.1.0`，当前发布标签为 `v1.1.0-macos`。
- **编译产物**：Windows 控制台构建产物位于 `Debug/`、`Release/`、`x64/` 等目录，GUI Release|x64 产物位于 `dist\GDmusic.exe`；macOS 构建产物为 `dist/GDmusic.app`。均无需提交至版本控制。
- **macOS 发行与签名**：当前应用为 ad-hoc 签名、未经 Apple 公证；Release 需同时上传通用 `.app` zip 与 `.sha256`。正式面向普通用户分发需要 Apple Developer ID 签名与公证。

## 修改建议

- 切换音源：修改 `music_core.cpp` 中的 `MUSIC_SOURCE` 常量。
- 调整搜索重试：修改 `获取歌曲.cpp` 中 `main()` 的循环参数。
- 调整搜索结果数量：修改 `music_core.cpp` 中 `search_songs` 的 `count` 上限及 10 首截断逻辑。
- 调整网络超时：修改 `http_get_impl` 中的 `WinHttpSetTimeouts`。
- 调整 Windows 音源列表/可用性：修改 `music_core.cpp` 中的 `kMusicSources` 与 GUI 的初始状态显示；macOS 版修改 `Sources/GDmusicCore/Models.swift` 中的 `GDmusicCatalog.sources` 与 `Sources/GDmusicMac/AppModel.swift` 的初始状态。
- 调整歌单导入上限：修改 `music_core.cpp` 中的 `kMaxPlaylistTracks` 与 `kPlaylistBatchSize`。
- 调整音频转换：修改 `music_core.cpp` 中的 `detect_downloaded_audio_ext`、`transcode_to_flac` 与 `download_song`。
- 调整接口限流窗口：修改 `gd_wait_for_rate_slot` 中的 5 次/11 秒与 10 次/61 秒阈值。
- 扩展音频格式或标签：Windows 版修改 `music_core.cpp` 中的 `detect_audio_ext`、`build_id3v23`、`build_flac_with_tags` 与 `http_get`；macOS 版修改 `Sources/GDmusicCore/AudioFormats.swift`、`Tagging.swift` 与 `Transcoder.swift`。
- 调整 macOS UI：修改 `Sources/GDmusicMac/ContentView.swift` 与 `AppModel.swift`。
- 调整 macOS 下载/限流：修改 `Sources/GDmusicCore/GDClient.swift`、`GDClient+Download.swift` 与 `HTTPTransport.swift`。

---
