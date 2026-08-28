// 该程序基于 GD音乐台 (music.gdstudio.xyz) API 编写
// original author: Yifan Wang
// github: wifi071209
// 说明：本版本使用 Windows 自带的 WinHTTP 发送请求，并自带轻量 JSON 解析器与 ID3v2.3 标签写入，无需第三方库。
// 编译（MSVC）：cl 获取歌曲.cpp /EHsc
// 注意：文件已带 UTF-8 BOM，MSVC 会自动识别；若另存为无 BOM 的 UTF-8，请加 /utf-8 编译。

#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>
#include <winhttp.h>

#include <iostream>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

// ---------------------------------------------------------------------------
// UTF-8 与宽字符串互转
// ---------------------------------------------------------------------------
static std::string utf8_from_wide(const std::wstring& w)
{
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], n, NULL, NULL);
    return out;
}

static std::wstring utf8_to_wide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

// ---------------------------------------------------------------------------
// 控制台输出/输入（WriteConsoleW / ReadConsoleW，不依赖代码页与 locale）
// ---------------------------------------------------------------------------
void console_print(const std::wstring& s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD n = 0;
    WriteConsoleW(h, s.c_str(), (DWORD)s.size(), &n, NULL);
}

void console_println(const std::wstring& s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    std::wstring full = s + L"\r\n";
    DWORD n = 0;
    WriteConsoleW(h, full.c_str(), (DWORD)full.size(), &n, NULL);
}

void console_errln(const std::wstring& s)
{
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    std::wstring full = s + L"\r\n";
    DWORD n = 0;
    WriteConsoleW(h, full.c_str(), (DWORD)full.size(), &n, NULL);
}

std::wstring console_readline()
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    std::wstring line;
    wchar_t buf[256];
    DWORD n = 0;
    while (ReadConsoleW(h, buf, 256, &n, NULL) && n > 0)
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

// ---------------------------------------------------------------------------
// URL 编码（UTF-8 字节）
// ---------------------------------------------------------------------------
static std::string url_encode(const std::string& s)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s)
    {
        if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// 轻量 JSON 解析器（仅需支持对象/数组/字符串/数字/布尔/null）
// ---------------------------------------------------------------------------
// 歌曲信息结构体
// ---------------------------------------------------------------------------
struct SongInfo
{
    std::string id;            // 歌曲 ID
    std::wstring name;         // 歌曲名
    std::wstring artist;       // 艺术家
    std::wstring album;        // 专辑
};

class Json
{
public:
    enum Type { NUL, BOOL, NUM, STR, ARR, OBJ };

    Type type = NUL;
    bool b = false;
    double num = 0.0;
    std::string raw;               // 数字保留原始文本
    std::string str;               // 字符串值
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json> > obj;

    const Json* get(const std::string& key) const
    {
        if (type != OBJ) return nullptr;
        for (const auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }

    const Json* at(size_t idx) const
    {
        if (type != ARR || idx >= arr.size()) return nullptr;
        return &arr[idx];
    }

    std::string as_string() const
    {
        if (type == STR) return str;
        if (type == NUM) return raw;
        if (type == BOOL) return b ? "true" : "false";
        return std::string();
    }
};

namespace
{
    void j_skip(const std::string& s, size_t& i)
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
            ++i;
    }

    std::string j_parse_string(const std::string& s, size_t& i)
    {
        ++i; // 跳过开头的 '"'
        std::string out;
        while (i < s.size())
        {
            char c = s[i++];
            if (c == '"') break;
            if (c == '\\' && i < s.size())
            {
                char e = s[i++];
                switch (e)
                {
                case '"':  out += '"';  break;
                case '\\': out += '\\'; break;
                case '/':  out += '/';  break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'u':
                {
                    unsigned v = 0;
                    for (int k = 0; k < 4 && i < s.size(); ++k)
                    {
                        char h = s[i++];
                        v <<= 4;
                        if (h >= '0' && h <= '9')       v |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f')  v |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F')  v |= (unsigned)(h - 'A' + 10);
                        else { v >>= 4; --i; break; }
                    }
                    out += utf8_from_wide(std::wstring(1, (wchar_t)v));
                    break;
                }
                default: out += e; break;
                }
            }
            else
            {
                out += c;
            }
        }
        return out;
    }

    Json j_parse_value(const std::string& s, size_t& i);

    Json j_parse_array(const std::string& s, size_t& i)
    {
        Json j;
        j.type = Json::ARR;
        ++i; // '['
        j_skip(s, i);
        if (i < s.size() && s[i] == ']') { ++i; return j; }
        while (i < s.size())
        {
            j_skip(s, i);
            j.arr.push_back(j_parse_value(s, i));
            j_skip(s, i);
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == ']') { ++i; break; }
            break;
        }
        return j;
    }

    Json j_parse_object(const std::string& s, size_t& i)
    {
        Json j;
        j.type = Json::OBJ;
        ++i; // '{'
        j_skip(s, i);
        if (i < s.size() && s[i] == '}') { ++i; return j; }
        while (i < s.size())
        {
            j_skip(s, i);
            std::string key = j_parse_string(s, i);
            j_skip(s, i);
            if (i < s.size() && s[i] == ':') ++i;
            j_skip(s, i);
            j.obj.emplace_back(key, j_parse_value(s, i));
            j_skip(s, i);
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == '}') { ++i; break; }
            break;
        }
        return j;
    }

    Json j_parse_value(const std::string& s, size_t& i)
    {
        j_skip(s, i);
        Json j;
        if (i >= s.size()) return j;
        char c = s[i];
        if (c == '{') return j_parse_object(s, i);
        if (c == '[') return j_parse_array(s, i);
        if (c == '"')
        {
            j.type = Json::STR;
            j.str = j_parse_string(s, i);
            return j;
        }
        if (c == 't') { i += 4; j.type = Json::BOOL; j.b = true;  return j; }
        if (c == 'f') { i += 5; j.type = Json::BOOL; j.b = false; return j; }
        if (c == 'n') { i += 4; return j; }
        // 数字
        size_t start = i;
        while (i < s.size() && (isdigit((unsigned char)s[i]) || s[i] == '-' || s[i] == '+'
               || s[i] == '.' || s[i] == 'e' || s[i] == 'E'))
            ++i;
        j.type = Json::NUM;
        j.raw = s.substr(start, i - start);
        j.num = atof(j.raw.c_str());
        return j;
    }
}

static Json j_parse(const std::string& s)
{
    size_t i = 0;
    return j_parse_value(s, i);
}

// ---------------------------------------------------------------------------
// HTTP GET（WinHTTP）
// ---------------------------------------------------------------------------
static bool http_get(const std::string& url, std::string& out)
{
    // 拆分 URL
    std::string scheme = "http", host, path = "/";
    size_t p = url.find("://");
    if (p != std::string::npos)
    {
        scheme = url.substr(0, p);
        p += 3;
    }
    else
    {
        p = 0;
    }
    size_t q = url.find('/', p);
    if (q == std::string::npos)
        host = url.substr(p);
    else
    {
        host = url.substr(p, q - p);
        path = url.substr(q);
    }
    bool secure = (scheme == "https" || scheme == "HTTPS");

    std::wstring whost = utf8_to_wide(host);
    std::wstring wpath = utf8_to_wide(path);

    HINTERNET hSession = WinHttpOpen(L"GDmusic-CPP/1.0",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;

    HINTERNET hConnect = WinHttpConnect(hSession, whost.c_str(),
                                        secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT, 0);
    if (!hConnect)
    {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", wpath.c_str(), NULL,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            secure ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    // 自动跟随重定向
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy));

    bool ok = false;
    out.clear();

    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, NULL))
    {
        DWORD status = 0, slen = sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
        if (status == 200)
        {
            ok = true;
            DWORD avail = 0;
            do
            {
                avail = 0;
                if (!WinHttpQueryDataAvailable(hRequest, &avail)) break;
                if (avail == 0) break;
                std::vector<char> buf(avail);
                DWORD read = 0;
                if (!WinHttpReadData(hRequest, buf.data(), avail, &read)) break;
                out.append(buf.data(), read);
            } while (avail > 0);
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

// ---------------------------------------------------------------------------
// 搜索歌曲
// ---------------------------------------------------------------------------
static std::wstring format_artist(const Json* art)
{
    std::wstring out;
    if (art && art->type == Json::ARR)
    {
        for (size_t k = 0; k < art->arr.size(); ++k)
        {
            if (k) out += L" & ";
            out += utf8_to_wide(art->arr[k].as_string());
        }
    }
    else if (art)
    {
        out = utf8_to_wide(art->as_string());
    }
    return out;
}

// ---------------------------------------------------------------------------
// 搜索歌曲，返回前 10 首结果列表
// ---------------------------------------------------------------------------
static bool search_songs(const std::string& song_name, std::vector<SongInfo>& out_list)
{
    std::string url = "https://music-api.gdstudio.xyz/api.php?types=search&source=netease&name="
                    + url_encode(song_name) + "&count=15&pages=1";

    std::string body;
    if (!http_get(url, body))
    {
        console_errln(L"搜索请求出错");
        return false;
    }

    Json root = j_parse(body);
    out_list.clear();
    if (root.type != Json::ARR)
    {
        console_println(L"未找到相关歌曲。");
        return false;
    }

    // 只取前 10 首
    size_t count = root.arr.size() < 10 ? root.arr.size() : 10;
    for (size_t i = 0; i < count; ++i)
    {
        const Json* id   = root.arr[i].get("id");
        const Json* name = root.arr[i].get("name");
        const Json* art  = root.arr[i].get("artist");
        const Json* alb  = root.arr[i].get("album");
        SongInfo si;
        si.id     = id   ? id->as_string() : std::string();
        si.name   = name ? utf8_to_wide(name->as_string()) : std::wstring();
        si.artist = format_artist(art);
        si.album  = alb  ? utf8_to_wide(alb->as_string()) : std::wstring();
        if (!si.id.empty() && !si.name.empty())
            out_list.push_back(si);
    }

    if (out_list.empty())
    {
        console_println(L"未找到相关歌曲。");
        return false;
    }
    return true;
}

// 获取歌曲下载链接（按用户选择音质 br 参数）
// ---------------------------------------------------------------------------
static bool get_song_url(const std::string& song_id, int br, std::string& out_url,
                         std::string& out_size, std::string& out_br)
{
    std::string url = "https://music-api.gdstudio.xyz/api.php?types=url&source=netease&id="
                    + url_encode(song_id) + "&br=" + std::to_string(br);

    std::string body;
    if (!http_get(url, body))
    {
        console_errln(L"获取链接请求出错");
        return false;
    }

    Json root = j_parse(body);
    const Json* u = root.get("url");
    const Json* s = root.get("size");
    const Json* b = root.get("br");

    out_url = u ? u->as_string() : std::string();
    out_size = s ? s->as_string() : std::string();
    out_br = b ? b->as_string() : std::string();

    console_println(L"获取到下载链接: " + utf8_to_wide(out_url));
    if (!out_size.empty())
    {
        double mb = atof(out_size.c_str()) / 1024.0 / 1024.0;
        wchar_t mb_buf[64];
        swprintf(mb_buf, 64, L"%.2f MB", mb);
        console_println(L"文件大小: " + std::wstring(mb_buf));
    }
    console_println(L"实际音质: " + utf8_to_wide(out_br) + L" kbps");
    return !out_url.empty();
}

static std::wstring safe_filename(const std::wstring& name)
{
    std::wstring out;
    for (wchar_t c : name)
    {
        if (c >= 0x80 || iswalnum(c) || c == L' ' || c == L'.' || c == L'-'
            || c == L'_' || c == L'&' || c == L'(' || c == L')')
            out += c;
    }
    return out.empty() ? L"song" : out;
}

// ---------------------------------------------------------------------------
// ID3v2.3 标签写入（TIT2/TPE1/TPE2/TALB，UTF-16 带 BOM 编码）
// 说明：v2.3 + UTF-16(0x01) 是所有播放器兼容性最好的组合，中文不会乱码；
//       文本取自 std::wstring，与源码文件编码无关
// ---------------------------------------------------------------------------
static void put_syncsafe(std::string& out, unsigned v)
{
    out += (char)((v >> 21) & 0x7F);
    out += (char)((v >> 14) & 0x7F);
    out += (char)((v >> 7)  & 0x7F);
    out += (char)(v & 0x7F);
}

static void put_be32(std::string& out, unsigned v)
{
    out += (char)((v >> 24) & 0xFF);
    out += (char)((v >> 16) & 0xFF);
    out += (char)((v >> 8)  & 0xFF);
    out += (char)(v & 0xFF);
}

static void add_text_frame(std::string& out, const char* id, const std::wstring& text)
{
    std::string data;
    data += (char)0x01;                     // encoding: UTF-16 with BOM
    {
        unsigned char bom_hi = 0xFF, bom_lo = 0xFE; // UTF-16LE BOM（避免 0xFF 截断警告）
        data += (char)bom_hi;
        data += (char)bom_lo;
    }
    for (wchar_t c : text)
    {
        data += (char)(c & 0xFF);
        data += (char)((c >> 8) & 0xFF);
    }
    data += (char)0; data += (char)0;       // 字符串终止符

    out += id;
    put_be32(out, (unsigned)data.size());   // v2.3 帧大小为普通 32 位大端
    out += (char)0; out += (char)0;         // flags
    out += data;
}

static void build_id3v23(const std::wstring& title, const std::wstring& artist,
                         const std::wstring& album, std::string& tag)
{
    std::string frames;
    add_text_frame(frames, "TIT2", title);
    add_text_frame(frames, "TPE1", artist);
    add_text_frame(frames, "TPE2", artist);
    add_text_frame(frames, "TALB", album);

    tag.clear();
    tag += "ID3";
    tag += (char)3; tag += (char)0; // version 2.3.0
    tag += (char)0;                 // flags
    put_syncsafe(tag, (unsigned)frames.size());
    tag += frames;
}

// ---------------------------------------------------------------------------
// 写文件（宽字符路径）
// ---------------------------------------------------------------------------
static bool write_file(const std::wstring& path, const std::string& data)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

// ---------------------------------------------------------------------------
// 主流程
// ---------------------------------------------------------------------------
// 主流程
// ---------------------------------------------------------------------------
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
        if (search_songs(utf8_from_wide(keyword), songs))
        {
            found = true;
            break;
        }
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
        std::wstring album_txt = songs[i].album.empty() ? L"" : L" [专辑: " + songs[i].album + L"]";
        console_println(std::wstring(num) + L" " + songs[i].name + L" - " + songs[i].artist + album_txt);
    }

    // 用户选择歌曲序号
    int song_index = -1;
    while (true)
    {
        console_print(L"请输入要下载的歌曲序号 (1-" + std::to_wstring(songs.size()) + L")：");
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
    struct QualityOption
    {
        int br;
        const wchar_t* label;
    };
    static const QualityOption qualities[] =
    {
        { 128,  L"标准音质 (128kbps)"  },
        { 192,  L"高品音质 (192kbps)"  },
        { 320,  L"超高音质 (320kbps)" },
        { 999,  L"无损音质 (FLAC)"     },
    };
    const int qcount = (int)(sizeof(qualities) / sizeof(qualities[0]));

    console_println(L"");
    console_println(L"请选择下载音质：");
    for (int i = 0; i < qcount; ++i)
    {
        wchar_t num[16];
        swprintf(num, 16, L"%d.", i + 1);
        console_println(std::wstring(num) + L" " + qualities[i].label);
    }

    int q_index = -1;
    while (true)
    {
        console_print(L"请输入音质序号 (1-" + std::to_wstring(qcount) + L")：");
        std::wstring input = console_readline();
        int val = _wtoi(input.c_str());
        if (val >= 1 && val <= qcount)
        {
            q_index = val - 1;
            break;
        }
        console_println(L"序号无效，请重新输入。");
    }

    int br = qualities[q_index].br;
    bool is_flac = (br == 999);
    console_println(L"正在获取下载链接 (" + std::wstring(qualities[q_index].label) + L")...");

    std::string dl_url, fsize, actual_br;
    if (!get_song_url(chosen.id, br, dl_url, fsize, actual_br))
    {
        console_errln(L"获取下载链接失败");
        return 1;
    }

    console_println(L"开始下载: " + utf8_to_wide(dl_url));

    // 创建"音乐"目录（若已存在则忽略）
    CreateDirectoryW(L"音乐", NULL);

    // 构造安全文件名
    std::wstring safe_name = safe_filename(chosen.artist + L" - " + chosen.name);
    std::wstring ext = is_flac ? L".flac" : L".mp3";
    std::wstring file_path = L"音乐\\" + safe_name + ext;

    console_println(L"正在下载歌曲...");

    std::string music_data;
    if (!http_get(dl_url, music_data))
    {
        console_errln(L"下载失败");
        return 1;
    }

    // 若原有 ID3 标签则移除，避免重复标签
    if (music_data.size() >= 10 && music_data.compare(0, 3, "ID3") == 0)
    {
        unsigned sz = ((unsigned char)music_data[6] << 21)
                    | ((unsigned char)music_data[7] << 14)
                    | ((unsigned char)music_data[8] << 7)
                    | ((unsigned char)music_data[9]);
        size_t total = 10 + sz;
        if (music_data.size() >= total)
            music_data.erase(0, total);
    }

    // 写入歌曲属性（标题、艺术家、参与创作的艺术家、专辑）
    std::string final_data = music_data;
    if (is_flac)
    {
        // FLAC 文件不写入 ID3 标签（FLAC 使用 Vorbis Comment，ID3 会破坏文件）
        console_println(L"无损格式不写入 ID3 标签。");
    }
    else
    {
        std::string tag;
        std::wstring album = chosen.album.empty() ? L"\u4e0b\u8f7d\u7684\u6b4c\u66f2" : chosen.album;
        build_id3v23(chosen.name, chosen.artist, album, tag);
        final_data = tag + music_data;
    }
    if (!write_file(file_path, final_data))
    {
        console_errln(L"保存文件失败");
        return 1;
    }

    console_println(L"歌曲已保存到: " + file_path);
    console_println(L"下载完成！");
    system("pause");
    return 0;

}
