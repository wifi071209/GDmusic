# GDmusic

这是一个音乐搜索与下载项目，通过 **GD音乐台 API**（`music-api.gdstudio.xyz`）搜索歌曲、解析下载链接并保存到本地。

项目包含两个原生实现：

- **Windows 版**：原生 C++，提供 Win32 GUI 版和控制台版，共用 `music_core.cpp` 核心代码。
- **macOS 版**：原生 SwiftUI + SwiftPM 版，支持 Apple Silicon / Intel，详见 [README-MACOS.md](README-MACOS.md)。

> **macOS 用户**：macOS 版已提供 macOS 13+ 的 Apple Silicon / Intel 通用安装包，请前往 [macOS Release](https://github.com/wifi071209/GDmusic/releases/tag/v1.1.0-macos) 下载。安装、首次打开和基本使用说明见 [README-MACOS.md](README-MACOS.md)。

- **Windows 平台**：Windows 10 / 11 x64
- **macOS 平台**：macOS 13.0+，Apple Silicon / Intel 通用（SwiftUI 原生版）
- **当前版本**：Windows v1.2.0 / macOS v1.1.0
- **语言**：Windows C++20；macOS Swift 5.9+
- **界面**：Windows Win32 + Common Controls v6；macOS SwiftUI
- **构建**：Windows MSVC / Visual Studio 2026（v145）；macOS SwiftPM / Xcode 15+
- **运行时**：Windows 静态链接 CRT；macOS 使用系统框架；两者均无需安装 ffmpeg

> Windows 版详细功能说明见 [功能说明.md](功能说明.md)；macOS 版见 [README-MACOS.md](README-MACOS.md)。

## Windows 版功能亮点

- **原生 Win32 GUI（v1.2.0 按 Apple HIG Layout 重构）**
  - 无 WebView、无 Electron、无 Qt 等第三方界面框架
  - 经典两栏布局：左侧边栏管理音源与网易云歌单导入，顶部统一工具栏承载搜索、音质与主次下载操作，中央歌曲表格边缘延伸
  - 活动日志支持渐进披露（默认折叠，点击「活动日志」或按 `Ctrl+L` 展开/收起，支持 `Ctrl+F` 聚焦搜索）
  - 支持 PerMonitorV2 DPI 感知、窗口缩放、双缓冲自绘、Windows 11 浅色标题栏融色
  - 搜索、歌单导入和下载均在后台线程执行，界面保持响应

- **歌曲搜索与音源切换**
  - 展示前 10 首歌曲：序号、歌曲名、歌手、专辑
  - 支持 10 个音源切换，并显示当前可用性
  - 搜索成功后自动更新音源状态；遇到 429/503/网络错误会提示暂时繁忙
  - 每首歌曲记录自己的实际 `source`，下载时不会混用音源

- **4 档音质**
  - 标准音质：128kbps
  - 高品音质：192kbps
  - 超高音质：320kbps
  - 无损音质：FLAC（`br=999`）
  - 请求无损但上游实际返回 MP3 时，按实际格式保存并提示回退

- **音频标签与专辑封面**
  - MP3：写入 ID3v2.3（标题、艺术家、专辑），支持 APIC 封面帧
  - FLAC：不写 ID3，写入标准 Vorbis Comment（TITLE、ARTIST、ALBUM、ALBUMARTIST、ENCODER）
  - FLAC 封面写入 PICTURE 块（Cover front）
  - GD 搜索通过 `types=pic` 解析 `pic_id`；网易云歌单直接使用专辑 `picUrl`

- **音频格式规范化**
  - 下载后按文件内容识别真实音频格式，不盲信 URL 扩展名
  - MP3 / FLAC 直接保存并写入标签
  - M4A、AAC、WAV、OGG、WebM 等格式通过 Windows 内置 Media Foundation 转换为标准 FLAC
  - 转换失败但原始格式属于常见可播放容器时，保留原格式并提示
  - 无法识别且无法转换的数据拒绝保存，避免产生损坏文件
  - **不需要用户安装 ffmpeg**

- **下载稳定性（v1.1.0）**
  - GD API 429/502/503/504 或网络错误自动指数退避 + 随机抖动重试
  - 支持读取并遵守服务器 `Retry-After` 响应头
  - 下载链接短时缓存；403/404/416 或链接过期时自动失效缓存并重新获取新链接
  - 音频先写入 `.part` 临时文件，支持 HTTP Range 断点续传
  - 校验 Content-Length/Content-Range 与实际文件大小
  - 最终文件先写 `.part` 再原子重命名，避免产生半成品

- **网易云歌单导入**
  - 支持纯数字歌单 ID
  - 支持标准歌单链接、`#/playlist?id=` 链接和 `/playlist/<ID>` 路径
  - 歌单超过 1000 首时自动分批补齐歌曲详情
  - 单次最多导入 3000 首，超出时提示截断

- **批量下载**
  - 列表支持 Ctrl / Shift 多选
  - 「下载选中歌曲」下载所有选中项
  - 「下载全部」下载当前列表全部歌曲
  - 批量下载顺序执行，显示整体进度和当前歌曲进度
  - 单首失败不会中断整个批次，结束后汇总成功/失败数量
  - 失败歌曲自动保留，可通过「重试失败歌曲」仅重试失败项

- **进度与日志**
  - 底部轻量状态条展示实时状态与抗锯齿圆角胶囊进度条（搜索/取链时平滑流动，下载时按字节推进）
  - 活动日志默认折叠收起，点击右上角「活动日志」或按 `Ctrl+L` 展开，记录搜索、歌单导入、保存路径、实际格式、标签、封面、转换结果和错误信息
  - 侧边栏底部支持一键打开 exe 所在目录下的 `音乐\` 文件夹

## 音源与可用性

当前按 GD 音乐台开发者文档（2026-12-12）标注：

| 音源 | API 参数 | 文档状态 |
| --- | --- | --- |
| 网易云音乐 | `netease` | 可用 |
| JOOX | `joox` | 可用 |
| 哔哩哔哩 | `bilibili` | 可用 |
| QQ音乐 | `tencent` | 暂未开放 |
| 酷我音乐 | `kuwo` | 暂未开放 |
| TIDAL | `tidal` | 暂未开放 |
| Qobuz | `qobuz` | 暂未开放 |
| Apple Music | `apple` | 暂未开放 |
| YouTube Music | `ytmusic` | 暂未开放 |
| Spotify | `spotify` | 暂未开放 |

说明：

- 可用性会随上游变化，GUI 中显示的是文档初始状态，并以实际搜索请求结果动态更新。
- 暂未开放的音源仍可尝试搜索，便于确认上游是否恢复。
- 网易云歌单导入固定使用 `netease`。

## Windows 版使用方式

### GUI 版

1. 运行 `dist\GDmusic.exe`
2. 输入歌曲关键词，选择音源，点击「搜索」或按回车
3. 在列表中选择歌曲（支持多选）
4. 选择音质
5. 点击「下载选中歌曲」或「下载全部」
6. 在底部日志查看保存路径、音频格式、标签、封面和转换结果
7. 点击「打开音乐文件夹」查看下载文件

### 列表多选操作

- **单击**：只选中当前歌曲
- **Ctrl + 单击**：逐首添加或取消选择歌曲
- **Shift + 单击**：选择从上一首到当前歌曲的连续区间
- 选中多首后点击「下载选中歌曲」，程序会按列表顺序批量下载选中项
- 不选择歌曲直接点击「下载全部」，程序会下载当前列表中的全部歌曲
- 批量下载有失败时，点击「重试失败歌曲」只会重试失败项；重试使用当前选择的音质
- 重试成功后，该歌曲会从失败列表移除；仍失败的歌曲会继续保留
- 重新搜索、重新导入歌单或开始新的下载任务时，旧失败记录会自动清空

### 导入网易云歌单

1. 将网易云公开歌单链接或数字 ID 粘贴到「歌单」输入框
2. 点击「导入歌单」或按回车
3. 列表加载完成后选择音质
4. 使用「下载全部」或「下载选中歌曲」

### 控制台版

```text
1. 输入歌曲关键词
2. 查看前 10 首搜索结果
3. 输入歌曲序号 (1-10)
4. 输入音质序号 (1-4)
5. 下载完成后按任意键退出
```

控制台版默认使用 `netease` 音源，并与 GUI 版共享下载、格式转换、标签和封面逻辑。

## 下载

### Windows 版

发布后可在 GitHub **Releases** 页面下载单文件版本：

- `GDmusic.exe`：Windows 10/11 x64，单文件便携版

> 仓库源码不提交编译产物；`dist/` 目录已加入 `.gitignore`。

### macOS 版

macOS 13.0+（Apple Silicon / Intel 通用）请从 [macOS Release](https://github.com/wifi071209/GDmusic/releases/tag/v1.1.0-macos) 下载，安装与使用说明见 [README-MACOS.md](README-MACOS.md)。

## Windows 版从源码构建

### 环境要求

- Windows 10 / 11 x64
- Visual Studio 2026（工具集 v145）或兼容的 MSVC 工具集
- Windows 10 SDK
- 无需第三方包管理器或外部运行库

### 构建 GUI 版

在 Visual Studio Developer Command Prompt 中执行：

```cmd
msbuild GDmusicGUI.vcxproj /p:Configuration=Release /p:Platform=x64
```

输出：

```text
dist\GDmusic.exe
```

### 构建控制台版

```cmd
msbuild GDmusic.vcxproj /p:Configuration=Release /p:Platform=x64
```

输出：

```text
x64\Release\GDmusic.exe
```

也可直接编译控制台版：

```cmd
cl 获取歌曲.cpp music_core.cpp /EHsc
```

### 构建整个解决方案

```cmd
msbuild GDmusic.slnx /p:Configuration=Release /p:Platform=x64
```

### 编码注意事项

参与开发时请注意：

- `获取歌曲.cpp`、`music_core.h`、`music_core.cpp`、`gui_main.cpp`、`app.rc` 必须保持 **GBK / ANSI（代码页 936）且不带 BOM**
- MSVC 按系统 ANSI 代码页（936）解析，**不要添加 `/utf-8`**
- 修改后需做 CP936 往返校验：`decode(encode(text)) == text`
- `GDmusic.manifest` 为 ASCII/UTF-8，不包含中文
- `app.rc` 使用 `#pragma code_page(936)`，嵌入图标、版本信息和清单资源

## Windows 版项目结构

```text
GDmusic/
├─ 获取歌曲.cpp              控制台版入口
├─ gui_main.cpp              原生 Win32 GUI 入口
├─ music_core.h              共享核心接口
├─ music_core.cpp            网络、JSON、搜索、下载、歌单、标签、封面、转换
├─ app.rc                    图标、版本信息、清单资源
├─ GDmusic.ico               多尺寸应用图标
├─ GDmusic.manifest          Common Controls v6 / PerMonitorV2 / asInvoker
├─ GDmusic.slnx              Visual Studio 解决方案
├─ GDmusic.vcxproj           控制台版项目
├─ GDmusicGUI.vcxproj        GUI 版项目
├─ GDmusic.vcxproj.filters   控制台版项目筛选器
├─ 功能说明.md               Windows 版功能说明文档
├─ AGENTS.md                 项目开发指南
└─ README.md                 项目首页
```

macOS 版结构（`Package.swift`、`Sources/GDmusicCore/`、`Sources/GDmusicMac/`、`Tests/GDmusicCoreTests/`、`macOS/`、`.github/workflows/`）见 [README-MACOS.md](README-MACOS.md)。

## Windows 版技术实现

- **网络**：WinHTTP；支持解析/连接/发送/接收超时和读取进度回调
- **JSON**：内置轻量解析器，无第三方依赖
- **音频转换**：Windows Media Foundation（`MFPlat.DLL`、`MFReadWrite.dll`）
- **MP3 标签**：ID3v2.3，文本使用 UTF-16 编码，封面使用 APIC
- **FLAC 标签**：Vorbis Comment + PICTURE 元数据块
- **并发模型**：后台工作线程 + `WM_APP` 消息回传 UI
- **接口限流**：GD API 请求按 5 次/11 秒、10 次/61 秒滑动窗口节流，并对 429/502/503/504 与网络错误做有限重试
- **GUI 资源**：内嵌多尺寸图标、版本信息和自定义清单；Release 使用 `/MT` 静态 CRT

## 接口与网络说明

- API 地址：`https://music-api.gdstudio.xyz/api.php`
- 官方文档当前限制约为：
  - 10 秒内不超过 5 次请求
  - 1 分钟内不超过 10 次请求
- 程序内置限流器，批量下载时可能需要自动等待
- 网易云歌单导入使用 `https://music.163.com/api/v6/playlist/detail` 与批量歌曲详情接口，不经过 GD API 限流器
- 上游接口、音源开放状态和返回格式可能变化，实际结果以请求时为准

## 已知限制

- Windows 版仅支持 Windows 10/11 x64；未提供 Linux 版本
- macOS 版需要 macOS 13.0+，支持 Apple Silicon 与 Intel；当前为 ad-hoc 签名、未经 Apple 公证，首次打开需按 [README-MACOS.md](README-MACOS.md) 放行
- 不支持网易云账号登录，只能导入公开可访问的歌单
- 单次歌单导入上限为 3000 首
- 上游音源不可用、接口限流或歌曲无版权时，搜索/下载可能失败
- Windows 版部分特殊音频格式可能无法被 Media Foundation 解码转换；macOS 版转换能力取决于 Core Audio `afconvert`
- 批量下载受 API 限流影响，歌曲较多时等待时间会相应增加
- 本项目不包含音乐内容，不提供绕过付费或版权限制的功能

## 参与开发

欢迎提交 Issue 或 Pull Request。

### Windows 版

提交前建议：

1. 保持 `获取歌曲.cpp`、`music_core.h`、`music_core.cpp`、`gui_main.cpp`、`app.rc` 为 GBK/CP936 无 BOM 编码
2. 使用 MSBuild 构建控制台版与 GUI 版 `Release|x64`
3. 确认 `dumpbin /dependents dist\GDmusic.exe` 仅依赖系统 DLL
4. 检查 MP3 / FLAC 标签、封面；`ffmpeg` 仅作为开发验证工具，不是运行时依赖
5. 不提交 `.exe`、`.obj`、`.pdb`、`.tlog` 等构建产物

### macOS 版

1. Swift、`Package.swift`、测试与 README 使用 UTF-8 编码
2. 执行 `swift build` 和 `swift test`
3. 执行 `GDMUSIC_UNIVERSAL=1 bash macOS/build_app.sh` 验证通用 `.app`
4. 推送后确认 GitHub Actions 的 `Build macOS` 工作流通过

## 使用声明

- 本项目仅供学习、研究及非商业用途，**禁止商业使用**。
- 本项目通过 GD音乐台 API 获取公开音乐信息，音频及封面等内容版权归原平台及权利人所有。
- 使用本项目时应遵守 GD音乐台 API 的使用条款及所在地区法律法规。
- 请勿将本项目用于大规模抓取、传播盗版或任何侵权用途。
- API 来源：GD音乐台（`music.gdstudio.xyz`）。

## 许可证

本项目采用 **[PolyForm Noncommercial License 1.0.0](https://polyformproject.org/licenses/noncommercial/1.0.0/)** 非商用许可（禁止商业使用）。

完整条款见仓库根目录的 [LICENSE](LICENSE) 文件。

---

更多细节请查看 [功能说明.md](功能说明.md)。
