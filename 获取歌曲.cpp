// 该程序基于 GD音乐台 (music.gdstudio.xyz) API 编写，音源使用网易云 (netease)
// 说明：本版本使用 Windows 自带的 WinHTTP 发送请求，并自带轻量 JSON 解析器与 ID3v2.3 标签写入，无需第三方库。
// 编译（MSVC）：cl 获取歌曲.cpp music_core.cpp /EHsc
// 注意：本文件为 GBK/ANSI（代码页 936）编码且不带 BOM，MSVC 按系统 ANSI 代码页识别，请勿加 /utf-8 编译。

#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#include "music_core.h"

using namespace gdmusic;

// ---------------------------------------------------------------------------
// 控制台输出/输入（WriteConsoleW / ReadConsoleW，不依赖代码页与 locale）
// ---------------------------------------------------------------------------
static void console_print(const std::wstring& s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD n = 0;
    WriteConsoleW(h, s.c_str(), (DWORD)s.size(), &n, nullptr);
}

static void console_println(const std::wstring& s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    std::wstring full = s + L"\r\n";
    DWORD n = 0;
    WriteConsoleW(h, full.c_str(), (DWORD)full.size(), &n, nullptr);
}

static void console_errln(const std::wstring& s)
{
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    std::wstring full = s + L"\r\n";
    DWORD n = 0;
    WriteConsoleW(h, full.c_str(), (DWORD)full.size(), &n, nullptr);
}

static std::wstring console_readline()
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    std::wstring line;
    wchar_t buf[256];
    DWORD n = 0;
    while (ReadConsoleW(h, buf, 256, &n, nullptr) && n > 0)
    {
        for (DWORD i = 0; i < n; ++i)
        {
            wchar_t c = buf[i];
            if (c == L'\r' || c == L'\n')
                return line;
            line += c;
        }
    }
    return line;
}

static std::wstring format_size_mb(const std::string& size_text)
{
    if (size_text.empty()) return std::wstring();
    double mb = atof(size_text.c_str()) / 1024.0 / 1024.0;
    wchar_t buf[64];
    swprintf(buf, 64, L"%.2f MB", mb);
    return std::wstring(buf);
}

int main()
{
    // 使用 WriteConsoleW/ReadConsoleW 直接读写，无需设置代码页
    std::wstring keyword;

    console_print(L"请输入歌曲：");
    keyword = console_readline();

    // 搜索歌曲，最多尝试 10 次，每次间隔 0.5 秒
    std::vector<SongInfo> songs;
    bool found = false;
    for (int attempt = 1; attempt <= 10; ++attempt)
    {
        SearchResult search = search_songs(utf8_from_wide(keyword));
        if (search.ok)
        {
            songs = std::move(search.songs);
            found = true;
            break;
        }
        if (!search.error.empty())
            console_errln(search.error);
        if (attempt < 10)
            Sleep(500);
    }

    if (!found)
    {
        console_println(L"未找到该歌曲");
        return 1;
    }

    // 展示前 10 首歌曲供用户选择
    console_println(L"");
    console_println(L"找到 " + std::to_wstring(songs.size()) + L" 首歌曲：");
    for (size_t i = 0; i < songs.size(); ++i)
    {
        wchar_t num[16];
        swprintf(num, 16, L"%d.", (int)(i + 1));
        std::wstring album_txt = songs[i].album.empty()
            ? L""
            : L" [专辑: " + songs[i].album + L"]";
        console_println(std::wstring(num) + L" " + songs[i].name + L" - "
                        + songs[i].artist + album_txt);
    }

    // 用户选择歌曲序号
    int song_index = -1;
    while (true)
    {
        console_print(L"请输入要下载的歌曲序号 (1-"
                      + std::to_wstring(songs.size()) + L")：");
        std::wstring input = console_readline();
        int val = _wtoi(input.c_str());
        if (val >= 1 && val <= (int)songs.size())
        {
            song_index = val - 1;
            break;
        }
        console_println(L"序号无效，请重新输入。");
    }

    const SongInfo& chosen = songs[song_index];
    console_println(L"已选择: " + chosen.name + L" - " + chosen.artist);

    // 用户选择音质
    console_println(L"");
    console_println(L"请选择下载音质：");
    for (int i = 0; i < kQualityCount; ++i)
    {
        wchar_t num[16];
        swprintf(num, 16, L"%d.", i + 1);
        console_println(std::wstring(num) + L" " + kQualities[i].label);
    }

    int q_index = -1;
    while (true)
    {
        console_print(L"请输入音质序号 (1-" + std::to_wstring(kQualityCount) + L")：");
        std::wstring input = console_readline();
        int val = _wtoi(input.c_str());
        if (val >= 1 && val <= kQualityCount)
        {
            q_index = val - 1;
            break;
        }
        console_println(L"序号无效，请重新输入。");
    }

    int br = kQualities[q_index].br;
    console_println(L"正在获取下载链接 (" + std::wstring(kQualities[q_index].label) + L")...");

    DownloadCallbacks callbacks;

    callbacks.on_link_ready = [](const DownloadResult& result)
    {
        console_println(L"获取到下载链接: " + result.url);
        std::wstring size_mb = format_size_mb(result.file_size);
        if (!size_mb.empty())
            console_println(L"文件大小: " + size_mb);
        console_println(L"实际音质: " + utf8_to_wide(result.actual_br) + L" kbps");
    };

    callbacks.on_format_ready = [](const DownloadResult& result)
    {
        console_println(L"开始下载: " + result.url);
        console_println(L"正在下载歌曲...");
        if (result.ext != L".mp3" && result.ext != L".flac")
            console_println(L"检测到非 MP3/FLAC 格式，下载后将转换为可直接播放的格式。");
    };

    DownloadResult result;
    if (!download_song(chosen, br, L"音乐", callbacks, &result))
    {
        console_errln(result.error.empty() ? L"下载失败" : result.error);
        return 1;
    }

    console_println(L"歌曲已保存到: " + result.file_path);

    if (result.lossless_fallback)
    {
        std::wstring fallback = L"提示: 请求无损音质，但上游未提供无损资源";
        if (result.ext == L".mp3")
            fallback += L"，已回退为 MP3 保存。";
        else if (result.transcoded && result.ext == L".flac")
            fallback += L"，已将原始音频转换为 FLAC 保存。";
        else
            fallback += L"，已按实际格式保存。";
        console_println(fallback);
    }

    if (result.ext == L".flac")
    {
        if (result.transcoded)
        {
            std::wstring format_message = L"实际格式: FLAC（由 ";
            format_message += result.source_ext.empty() ? L"原始音频" : result.source_ext;
            format_message += L" 转换，可直接播放），已写入 Vorbis Comment 标签。";
            console_println(format_message);
        }
        else
        {
            console_println(L"已写入 FLAC Vorbis Comment 标签。");
        }
    }
    else if (result.ext == L".mp3")
    {
        console_println(L"实际格式: MP3，已写入 ID3v2.3 标签。");
    }
    else
    {
        std::wstring format_message = L"实际格式: ";
        format_message += result.ext.empty() ? L"未知" : result.ext;
        format_message += L"（原始可播放格式，未写入标签）。";
        console_println(format_message);
    }

    if (!result.format_warning.empty())
        console_println(L"提示: " + result.format_warning);

    if (result.cover_embedded)
        console_println(L"已嵌入专辑封面。");
    else if (result.cover_attempted)
    {
        std::wstring cover_message = L"未能嵌入专辑封面";
        if (!result.cover_error.empty())
            cover_message += L"：" + result.cover_error;
        console_println(cover_message);
    }
    console_println(L"下载完成！");
    system("pause");
    return 0;
}
