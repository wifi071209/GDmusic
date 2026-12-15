#define _CRT_SECURE_NO_WARNINGS
#define _WIN32_WINNT 0x0A00
#define NOMINMAX

#include "music_core.h"

#include <winhttp.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace gdmusic
{
    const QualityOption kQualities[kQualityCount] =
    {
        { 128, L"标准音质 (128kbps)"  },
        { 192, L"高品音质 (192kbps)"  },
        { 320, L"超高音质 (320kbps)" },
        { 999, L"无损音质 (FLAC)"     },
    };

    const MusicSourceOption kMusicSources[kMusicSourceCount] =
    {
        { "netease",  L"网易云音乐",  true,  L"可用" },
        { "joox",     L"JOOX",        true,  L"可用" },
        { "bilibili", L"哔哩哔哩",    true,  L"可用" },
        { "tencent",  L"QQ音乐",      false, L"暂未开放" },
        { "kuwo",     L"酷我音乐",    false, L"暂未开放" },
        { "tidal",    L"TIDAL",       false, L"暂未开放" },
        { "qobuz",    L"Qobuz",       false, L"暂未开放" },
        { "apple",    L"Apple Music", false, L"暂未开放" },
        { "ytmusic",  L"YouTube Music", false, L"暂未开放" },
        { "spotify",  L"Spotify",     false, L"暂未开放" },
    };

    // 音源：GD音乐台 API 的 source 参数（netease = 网易云音乐，可换 kuwo 等）
    const char* const MUSIC_SOURCE = "netease";

    static const wchar_t* const kNeteaseUserAgent =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        L"(KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
    static const wchar_t* const kNeteaseHeaders =
        L"Accept: application/json\r\nReferer: https://music.163.com/\r\n";
    static const size_t kMaxPlaylistTracks = 3000;
    static const size_t kPlaylistBatchSize = 200;
    static const uint64_t kMaxCoverBytes = 8ULL * 1024ULL * 1024ULL;

    std::string utf8_from_wide(const std::wstring& w)
    {
        if (w.empty()) return std::string();
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                                    nullptr, 0, nullptr, nullptr);
        if (n <= 0) return std::string();
        std::string out((size_t)n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                            out.data(), n, nullptr, nullptr);
        return out;
    }

    std::wstring utf8_to_wide(const std::string& s)
    {
        if (s.empty()) return std::wstring();
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
        if (n <= 0) return std::wstring();
        std::wstring out((size_t)n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
        return out;
    }

    static std::string url_encode(const std::string& s)
    {
        static const char* hex = "0123456789ABCDEF";
        std::string out;
        out.reserve(s.size() * 3);
        for (unsigned char c : s)
        {
            if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~')
            {
                out += (char)c;
            }
            else
            {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 15];
            }
        }
        return out;
    }

    class Json
    {
    public:
        enum Type { NUL, BOOL, NUM, STR, ARR, OBJ };

        Type type = NUL;
        bool b = false;
        double num = 0.0;
        std::string raw;
        std::string str;
        std::vector<Json> arr;
        std::vector<std::pair<std::string, Json>> obj;

        const Json* get(const std::string& key) const
        {
            if (type != OBJ) return nullptr;
            for (const auto& kv : obj)
                if (kv.first == key) return &kv.second;
            return nullptr;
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
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' ||
                                    s[i] == '\n' || s[i] == '\r'))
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
            ++i;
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
            ++i;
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

            size_t start = i;
            while (i < s.size() && (std::isdigit((unsigned char)s[i]) ||
                                    s[i] == '-' || s[i] == '+' || s[i] == '.' ||
                                    s[i] == 'e' || s[i] == 'E'))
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
    static std::wstring describe_winhttp_error(DWORD code)
    {
        switch (code)
        {
        case ERROR_WINHTTP_TIMEOUT:               return L"请求超时";
        case ERROR_WINHTTP_CANNOT_CONNECT:        return L"无法连接服务器";
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:     return L"无法解析服务器地址";
        case ERROR_WINHTTP_SECURE_FAILURE:        return L"HTTPS 安全连接失败";
        case ERROR_WINHTTP_OPERATION_CANCELLED:   return L"操作已取消";
        case ERROR_WINHTTP_CONNECTION_ERROR:      return L"网络连接中断";
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return L"服务器响应无效";
        default:
        {
            wchar_t buf[64];
            swprintf(buf, 64, L"网络错误 (代码 %lu)", (unsigned long)code);
            return std::wstring(buf);
        }
        }
    }

    static bool is_all_digits(const std::string& s)
    {
        if (s.empty()) return false;
        for (unsigned char c : s)
            if (!std::isdigit(c)) return false;
        return true;
    }

    static bool http_get_impl(const std::string& url,
                              std::string& out,
                              const HttpProgressCallback& on_progress,
                              std::wstring* error,
                              const std::wstring& user_agent,
                              const std::wstring& headers,
                              DWORD* out_status = nullptr,
                              DWORD* out_retry_after = nullptr)
    {
        out.clear();
        if (error) error->clear();
        if (out_status) *out_status = 0;
        if (out_retry_after) *out_retry_after = 0;

        // 拆分 URL
        std::string scheme = "http";
        std::string authority;
        std::string path = "/";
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

        size_t authority_end = url.find_first_of("/?#", p);
        if (authority_end == std::string::npos)
        {
            authority = url.substr(p);
        }
        else
        {
            authority = url.substr(p, authority_end - p);
            if (url[authority_end] == '/')
                path = url.substr(authority_end);
            else
                path = "/" + url.substr(authority_end);
        }

        size_t at = authority.rfind('@');
        if (at != std::string::npos)
            authority.erase(0, at + 1);

        bool secure = (scheme == "https" || scheme == "HTTPS");
        INTERNET_PORT port = secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
        std::string host = authority;
        if (!host.empty() && host.front() != '[')
        {
            size_t colon = host.rfind(':');
            if (colon != std::string::npos)
            {
                std::string port_text = host.substr(colon + 1);
                if (is_all_digits(port_text))
                {
                    int parsed = atoi(port_text.c_str());
                    if (parsed > 0 && parsed <= 65535)
                    {
                        port = (INTERNET_PORT)parsed;
                        host.resize(colon);
                    }
                }
            }
        }

        size_t hash = path.find('#');
        if (hash != std::string::npos)
            path.erase(hash);

        if (host.empty())
        {
            if (error) *error = L"下载地址无效";
            return false;
        }

        std::wstring whost = utf8_to_wide(host);
        std::wstring wpath = utf8_to_wide(path);
        std::wstring local_error;

        const wchar_t* agent = user_agent.empty() ? L"GDmusic-CPP/1.0" : user_agent.c_str();
        HINTERNET hSession = WinHttpOpen(agent,
                                         WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME,
                                         WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession)
        {
            local_error = describe_winhttp_error(GetLastError());
            if (error) *error = local_error;
            return false;
        }

        // 设置解析、连接、发送、接收超时，避免网络异常时无限等待
        WinHttpSetTimeouts(hSession, 15000, 15000, 30000, 30000);

        HINTERNET hConnect = WinHttpConnect(hSession, whost.c_str(), port, 0);
        if (!hConnect)
        {
            local_error = describe_winhttp_error(GetLastError());
            WinHttpCloseHandle(hSession);
            if (error) *error = local_error;
            return false;
        }

        HINTERNET hRequest = WinHttpOpenRequest(
            hConnect, L"GET", wpath.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            secure ? WINHTTP_FLAG_SECURE : 0);
        if (!hRequest)
        {
            local_error = describe_winhttp_error(GetLastError());
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            if (error) *error = local_error;
            return false;
        }

        DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY,
                         &redirect_policy, sizeof(redirect_policy));

        bool ok = false;
        DWORD step_error = 0;
        const wchar_t* header_ptr = headers.empty()
            ? WINHTTP_NO_ADDITIONAL_HEADERS
            : headers.c_str();
        DWORD header_len = headers.empty() ? 0 : (DWORD)headers.size();
        if (!WinHttpSendRequest(hRequest, header_ptr, header_len,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
        {
            step_error = GetLastError();
        }
        else if (!WinHttpReceiveResponse(hRequest, nullptr))
        {
            step_error = GetLastError();
        }
        else
        {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(hRequest,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status,
                                     &status_size, WINHTTP_NO_HEADER_INDEX))
            {
                step_error = GetLastError();
            }
            else if (status != 200)
            {
                if (out_status) *out_status = status;
                wchar_t retry_after_text[64] = {};
                DWORD retry_after_bytes = sizeof(retry_after_text);
                if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RETRY_AFTER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, retry_after_text,
                                        &retry_after_bytes, WINHTTP_NO_HEADER_INDEX))
                {
                    long seconds = std::wcstol(retry_after_text, nullptr, 10);
                    if (seconds > 0 && out_retry_after)
                        *out_retry_after = (DWORD)seconds;
                }
                local_error = L"服务器返回 HTTP " + std::to_wstring((unsigned long)status);
            }
            else
            {
                if (out_status) *out_status = status;
                uint64_t total = 0;
                bool total_known = false;
                wchar_t length_text[64] = {};
                DWORD length_bytes = sizeof(length_text);
                if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH,
                                        WINHTTP_HEADER_NAME_BY_INDEX, length_text,
                                        &length_bytes, WINHTTP_NO_HEADER_INDEX))
                {
                    wchar_t* end = nullptr;
                    unsigned long long value = std::wcstoull(length_text, &end, 10);
                    if (end != length_text && value > 0)
                    {
                        total = (uint64_t)value;
                        total_known = true;
                        if (total <= (uint64_t)((size_t)-1))
                            out.reserve((size_t)total);
                    }
                }

                ok = true;
                uint64_t received = 0;
                if (on_progress && !on_progress(0, total, total_known))
                {
                    local_error = L"操作已取消";
                    ok = false;
                }

                while (ok)
                {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(hRequest, &avail))
                    {
                        step_error = GetLastError();
                        ok = false;
                        break;
                    }
                    if (avail == 0)
                        break;

                    DWORD chunk = avail > 64 * 1024 ? 64 * 1024 : avail;
                    std::vector<char> buf((size_t)chunk);
                    DWORD read = 0;
                    if (!WinHttpReadData(hRequest, buf.data(), chunk, &read))
                    {
                        step_error = GetLastError();
                        ok = false;
                        break;
                    }
                    if (read == 0)
                        break;

                    out.append(buf.data(), (size_t)read);
                    received += (uint64_t)read;
                    if (on_progress && !on_progress(received, total, total_known))
                    {
                        local_error = L"操作已取消";
                        ok = false;
                        break;
                    }
                }

                if (ok && total_known && received != total)
                {
                    local_error = L"下载不完整，请检查网络连接";
                    ok = false;
                }
            }
        }

        if (!ok)
        {
            if (local_error.empty() && step_error != 0)
                local_error = describe_winhttp_error(step_error);
            if (local_error.empty())
                local_error = L"网络请求失败";
        }

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        if (!ok)
        {
            out.clear();
            if (error) *error = local_error;
            return false;
        }
        return true;
    }

    bool http_get(const std::string& url,
                  std::string& out,
                  const HttpProgressCallback& on_progress,
                  std::wstring* error)
    {
        return http_get_impl(url, out, on_progress, error,
                             L"GDmusic-CPP/1.0", std::wstring());
    }

    static std::mutex g_gd_rate_mutex;
    static std::deque<ULONGLONG> g_gd_request_times;

    static bool is_gd_api_url(const std::string& url)
    {
        return url.find("://music-api.gdstudio.xyz/") != std::string::npos;
    }

    static void gd_wait_for_rate_slot(const std::string& url)
    {
        if (!is_gd_api_url(url)) return;

        const ULONGLONG short_window = 11000;
        const ULONGLONG long_window = 61000;
        const size_t short_limit = 5;
        const size_t long_limit = 10;

        for (;;)
        {
            ULONGLONG sleep_ms = 0;
            {
                std::lock_guard<std::mutex> lock(g_gd_rate_mutex);
                ULONGLONG now = GetTickCount64();
                while (!g_gd_request_times.empty() &&
                       now - g_gd_request_times.front() >= long_window)
                {
                    g_gd_request_times.pop_front();
                }

                if (g_gd_request_times.size() >= long_limit)
                {
                    sleep_ms = long_window -
                               (now - g_gd_request_times.front()) + 250;
                }

                size_t short_count = 0;
                ULONGLONG oldest_short = 0;
                for (ULONGLONG stamp : g_gd_request_times)
                {
                    if (now - stamp < short_window)
                    {
                        if (short_count == 0) oldest_short = stamp;
                        ++short_count;
                    }
                }

                if (short_count >= short_limit)
                {
                    ULONGLONG wait_short = short_window - (now - oldest_short) + 250;
                    if (wait_short > sleep_ms) sleep_ms = wait_short;
                }

                if (sleep_ms == 0)
                {
                    g_gd_request_times.push_back(now);
                    return;
                }
            }

            Sleep((DWORD)std::min<ULONGLONG>(sleep_ms, 1000));
        }
    }

    static DWORD compute_backoff_ms(int attempt, DWORD retry_after_seconds)
    {
        DWORD base = 1000;
        int shift = attempt > 5 ? 5 : attempt;
        base = base << shift;

        DWORD jitter = (DWORD)(GetTickCount64() % 1000);
        DWORD delay = base + jitter;

        if (retry_after_seconds > 0)
        {
            uint64_t requested = (uint64_t)retry_after_seconds * 1000ULL;
            if (requested > delay)
                delay = (DWORD)std::min<uint64_t>(requested, 120000ULL);
        }
        if (delay > 120000) delay = 120000;
        return delay;
    }

    static bool gd_api_get(const std::string& url,
                           std::string& out,
                           std::wstring* error)
    {
        const int max_attempts = 4;
        for (int attempt = 0; attempt < max_attempts; ++attempt)
        {
            gd_wait_for_rate_slot(url);

            DWORD status = 0;
            DWORD retry_after = 0;
            if (http_get_impl(url, out, HttpProgressCallback(), error,
                              L"GDmusic-CPP/1.0", std::wstring(),
                              &status, &retry_after))
            {
                return true;
            }

            bool retryable =
                status == 429 || status == 502 || status == 503 || status == 504;
            if (!retryable && error)
            {
                retryable =
                    error->find(L"请求超时") != std::wstring::npos ||
                    error->find(L"无法连接服务器") != std::wstring::npos ||
                    error->find(L"无法解析服务器地址") != std::wstring::npos ||
                    error->find(L"网络连接中断") != std::wstring::npos ||
                    error->find(L"服务器响应无效") != std::wstring::npos ||
                    error->find(L"网络错误") != std::wstring::npos;
            }

            if (!retryable || attempt == max_attempts - 1)
                return false;

            Sleep(compute_backoff_ms(attempt, retry_after));
        }
        return false;
    }

    static std::wstring json_string_value(const Json* value)
    {
        if (!value) return std::wstring();
        if (value->type == Json::OBJ)
        {
            const Json* name = value->get("name");
            return name ? utf8_to_wide(name->as_string()) : std::wstring();
        }
        return utf8_to_wide(value->as_string());
    }

    static std::wstring format_artist(const Json* art)
    {
        if (!art) return std::wstring();
        if (art->type == Json::ARR)
        {
            std::wstring out;
            for (size_t k = 0; k < art->arr.size(); ++k)
            {
                std::wstring name = json_string_value(&art->arr[k]);
                if (name.empty()) continue;
                if (!out.empty()) out += L" & ";
                out += name;
            }
            return out;
        }
        return json_string_value(art);
    }

    static bool is_http_url(const std::string& value)
    {
        return value.compare(0, 7, "http://") == 0 ||
               value.compare(0, 8, "https://") == 0;
    }

    static std::string normalize_cover_url(std::string url)
    {
        if (url.compare(0, 7, "http://") == 0 &&
            url.find("music.126.net") != std::string::npos)
        {
            url.replace(0, 7, "https://");
        }
        return url;
    }

    static std::wstring extract_album_name(const Json* album)
    {
        if (!album) return std::wstring();
        if (album->type == Json::OBJ)
        {
            const Json* name = album->get("name");
            return name ? utf8_to_wide(name->as_string()) : std::wstring();
        }
        return utf8_to_wide(album->as_string());
    }

    static std::string extract_cover_url(const Json* object)
    {
        if (!object || object->type != Json::OBJ) return std::string();
        static const char* keys[] =
        {
            "picUrl", "pic_url", "coverUrl", "cover_url", "pic", "cover"
        };
        for (const char* key : keys)
        {
            const Json* value = object->get(key);
            if (!value) continue;
            std::string url = value->as_string();
            if (is_http_url(url))
                return normalize_cover_url(url);
        }
        return std::string();
    }

    static std::string extract_cover_id(const Json* object)
    {
        if (!object) return std::string();
        if (object->type != Json::OBJ)
        {
            std::string value = object->as_string();
            return is_http_url(value) ? std::string() : value;
        }
        static const char* keys[] =
        {
            "pic_id", "cover_id", "picId", "pic_str", "pic", "cover"
        };
        for (const char* key : keys)
        {
            const Json* value = object->get(key);
            if (!value) continue;
            std::string text = value->as_string();
            if (!text.empty() && !is_http_url(text))
                return text;
        }
        return std::string();
    }

    static SongInfo parse_song_json(const Json& track, const std::string& default_source)
    {
        SongInfo song;
        song.source = default_source;

        const Json* source_value = track.get("source");
        if (source_value && !source_value->as_string().empty())
            song.source = source_value->as_string();

        const Json* id = track.get("id");
        if (!id) id = track.get("url_id");
        song.id = id ? id->as_string() : std::string();

        const Json* name = track.get("name");
        song.name = name ? utf8_to_wide(name->as_string()) : std::wstring();

        const Json* artists = track.get("artist");
        if (!artists) artists = track.get("ar");
        if (!artists) artists = track.get("artists");
        song.artist = format_artist(artists);

        const Json* album = track.get("al");
        if (!album) album = track.get("album");
        song.album = extract_album_name(album);

        song.cover_url = extract_cover_url(album);
        if (song.cover_url.empty())
            song.cover_url = extract_cover_url(&track);

        song.cover_id = extract_cover_id(&track);
        if (song.cover_id.empty())
            song.cover_id = extract_cover_id(album);
        return song;
    }

    static std::wstring extract_api_error(const Json& root)
    {
        if (root.type != Json::OBJ) return std::wstring();
        static const char* keys[] = { "error", "msg", "message" };
        for (const char* key : keys)
        {
            const Json* value = root.get(key);
            if (value && !value->as_string().empty())
                return utf8_to_wide(value->as_string());
        }
        return std::wstring();
    }

    SearchResult search_songs(const std::string& keyword, const std::string& source)
    {
        SearchResult result;
        std::string actual_source = source.empty() ? std::string(MUSIC_SOURCE) : source;
        std::string url = std::string("https://music-api.gdstudio.xyz/api.php?types=search&source=")
                        + actual_source + "&name=" + url_encode(keyword)
                        + "&count=15&pages=1";

        std::string body;
        std::wstring net_error;
        if (!gd_api_get(url, body, &net_error))
        {
            result.error = L"搜索请求出错";
            if (!net_error.empty()) result.error += L"：" + net_error;
            return result;
        }

        Json root = j_parse(body);
        if (root.type != Json::ARR)
        {
            std::wstring api_error = extract_api_error(root);
            result.error = api_error.empty() ? L"未找到相关歌曲。" : L"接口返回错误：" + api_error;
            return result;
        }

        // 只取前 10 首
        size_t count = root.arr.size() < 10 ? root.arr.size() : 10;
        result.songs.reserve(count);
        for (size_t i = 0; i < count; ++i)
        {
            SongInfo song = parse_song_json(root.arr[i], actual_source);
            if (!song.id.empty() && !song.name.empty())
                result.songs.push_back(std::move(song));
        }

        if (result.songs.empty())
        {
            result.error = L"未找到相关歌曲。";
            return result;
        }

        result.ok = true;
        return result;
    }

    struct CachedSongUrl
    {
        std::string url;
        std::string size;
        std::string br;
        ULONGLONG expires_at = 0;
    };

    static std::mutex g_song_url_cache_mutex;
    static std::unordered_map<std::string, CachedSongUrl> g_song_url_cache;

    static std::string song_url_cache_key(const std::string& source,
                                          const std::string& song_id,
                                          int br)
    {
        return source + "|" + song_id + "|" + std::to_string(br);
    }

    static void invalidate_song_url_cache(const std::string& source,
                                          const std::string& song_id,
                                          int br)
    {
        std::string actual_source = source.empty() ? std::string(MUSIC_SOURCE) : source;
        std::lock_guard<std::mutex> lock(g_song_url_cache_mutex);
        g_song_url_cache.erase(song_url_cache_key(actual_source, song_id, br));
    }

    SongUrlResult get_song_url(const std::string& song_id, int br, const std::string& source)
    {
        SongUrlResult result;
        std::string actual_source = source.empty() ? std::string(MUSIC_SOURCE) : source;
        std::string cache_key = song_url_cache_key(actual_source, song_id, br);

        {
            std::lock_guard<std::mutex> lock(g_song_url_cache_mutex);
            auto it = g_song_url_cache.find(cache_key);
            if (it != g_song_url_cache.end())
            {
                if (GetTickCount64() < it->second.expires_at)
                {
                    result.url = it->second.url;
                    result.size = it->second.size;
                    result.br = it->second.br;
                    result.ok = true;
                    return result;
                }
                g_song_url_cache.erase(it);
            }
        }

        std::string url = std::string("https://music-api.gdstudio.xyz/api.php?types=url&source=")
                        + actual_source + "&id=" + url_encode(song_id)
                        + "&br=" + std::to_string(br);

        std::string body;
        std::wstring net_error;
        if (!gd_api_get(url, body, &net_error))
        {
            result.error = L"获取下载链接失败";
            if (!net_error.empty()) result.error += L"：" + net_error;
            return result;
        }

        Json root = j_parse(body);
        const Json* u = root.get("url");
        const Json* s = root.get("size");
        const Json* b = root.get("br");

        result.url  = u ? u->as_string() : std::string();
        result.size = s ? s->as_string() : std::string();
        result.br   = b ? b->as_string() : std::string();

        if (result.url.empty())
        {
            std::wstring api_error = extract_api_error(root);
            result.error = api_error.empty()
                ? L"获取下载链接失败：接口未返回可用链接"
                : L"获取下载链接失败：" + api_error;
            return result;
        }

        {
            const ULONGLONG cache_ttl = 5ULL * 60ULL * 1000ULL;
            std::lock_guard<std::mutex> lock(g_song_url_cache_mutex);
            if (g_song_url_cache.size() > 512)
                g_song_url_cache.clear();
            CachedSongUrl cached;
            cached.url = result.url;
            cached.size = result.size;
            cached.br = result.br;
            cached.expires_at = GetTickCount64() + cache_ttl;
            g_song_url_cache[cache_key] = std::move(cached);
        }

        result.ok = true;
        return result;
    }

    static std::string get_cover_url(const std::string& cover_id,
                                     const std::string& source,
                                     std::wstring* error)
    {
        if (error) error->clear();
        if (cover_id.empty())
        {
            if (error) *error = L"缺少专辑封面 ID";
            return std::string();
        }

        std::string actual_source = source.empty() ? std::string(MUSIC_SOURCE) : source;
        std::wstring last_error;
        const int sizes[] = { 500, 300 };
        for (int size : sizes)
        {
            std::string url = std::string("https://music-api.gdstudio.xyz/api.php?types=pic&source=")
                            + actual_source + "&id=" + url_encode(cover_id)
                            + "&size=" + std::to_string(size);
            std::string body;
            std::wstring net_error;
            if (!gd_api_get(url, body, &net_error))
            {
                last_error = net_error;
                continue;
            }

            Json root = j_parse(body);
            std::string cover_url;
            if (root.type == Json::STR)
            {
                cover_url = root.as_string();
            }
            else
            {
                const Json* value = root.get("url");
                if (value) cover_url = value->as_string();
                if (cover_url.empty())
                {
                    const Json* data = root.get("data");
                    if (data && data->type == Json::OBJ)
                    {
                        const Json* nested = data->get("url");
                        if (nested) cover_url = nested->as_string();
                    }
                }
            }

            if (is_http_url(cover_url))
                return normalize_cover_url(cover_url);

            std::wstring api_error = extract_api_error(root);
            if (!api_error.empty()) last_error = api_error;
        }

        if (error)
            *error = last_error.empty() ? L"封面接口未返回可用地址" : last_error;
        return std::string();
    }

    std::string parse_netease_playlist_id(const std::wstring& input)
    {
        std::wstring trimmed = input;
        size_t begin = 0;
        size_t end = trimmed.size();
        while (begin < end && iswspace(trimmed[begin])) ++begin;
        while (end > begin && iswspace(trimmed[end - 1])) --end;
        if (begin >= end) return std::string();

        std::string text = utf8_from_wide(trimmed.substr(begin, end - begin));
        if (is_all_digits(text)) return text;

        size_t pos = 0;
        while ((pos = text.find("id=", pos)) != std::string::npos)
        {
            bool boundary = (pos == 0) ||
                            text[pos - 1] == '?' || text[pos - 1] == '&' ||
                            text[pos - 1] == '#' || text[pos - 1] == '/';
            if (boundary)
            {
                size_t start = pos + 3;
                size_t finish = start;
                while (finish < text.size() &&
                       std::isdigit((unsigned char)text[finish]))
                    ++finish;
                if (finish > start)
                    return text.substr(start, finish - start);
            }
            pos += 3;
        }

        size_t path_pos = text.find("/playlist/");
        if (path_pos != std::string::npos)
        {
            size_t start = path_pos + 10;
            size_t finish = start;
            while (finish < text.size() &&
                   std::isdigit((unsigned char)text[finish]))
                ++finish;
            if (finish > start)
                return text.substr(start, finish - start);
        }

        return std::string();
    }

    PlaylistResult import_netease_playlist(const std::string& playlist_id)
    {
        PlaylistResult result;
        if (playlist_id.empty() || !is_all_digits(playlist_id))
        {
            result.error = L"歌单 ID 无效。";
            return result;
        }

        std::string url = "https://music.163.com/api/v6/playlist/detail?id="
                        + url_encode(playlist_id) + "&n=1000&s=8";
        std::string body;
        std::wstring net_error;
        if (!http_get_impl(url, body, HttpProgressCallback(), &net_error,
                           kNeteaseUserAgent, kNeteaseHeaders))
        {
            result.error = L"导入歌单失败";
            if (!net_error.empty()) result.error += L"：" + net_error;
            return result;
        }

        Json root = j_parse(body);
        const Json* playlist = root.get("playlist");
        if (!playlist || playlist->type != Json::OBJ)
        {
            std::wstring api_error = extract_api_error(root);
            result.error = api_error.empty()
                ? L"歌单不存在或无法访问。"
                : L"导入歌单失败：" + api_error;
            return result;
        }

        const Json* playlist_name = playlist->get("name");
        result.name = playlist_name
            ? utf8_to_wide(playlist_name->as_string())
            : L"网易云歌单";

        std::vector<SongInfo> initial_songs;
        std::unordered_map<std::string, SongInfo> by_id;

        const Json* tracks = playlist->get("tracks");
        if (tracks && tracks->type == Json::ARR)
        {
            for (const Json& track : tracks->arr)
            {
                SongInfo song = parse_song_json(track, "netease");
                if (song.id.empty() || song.name.empty()) continue;
                if (by_id.find(song.id) == by_id.end())
                {
                    by_id[song.id] = song;
                    initial_songs.push_back(std::move(song));
                }
            }
        }

        std::vector<std::string> order;
        const Json* track_ids = playlist->get("trackIds");
        if (track_ids && track_ids->type == Json::ARR)
        {
            order.reserve(std::min(track_ids->arr.size(), kMaxPlaylistTracks));
            for (const Json& item : track_ids->arr)
            {
                if (order.size() >= kMaxPlaylistTracks) break;
                std::string id;
                if (item.type == Json::OBJ)
                {
                    const Json* id_value = item.get("id");
                    if (id_value) id = id_value->as_string();
                }
                else
                {
                    id = item.as_string();
                }
                if (!id.empty())
                    order.push_back(std::move(id));
            }
        }

        if (order.empty())
        {
            for (const SongInfo& song : initial_songs)
            {
                if (order.size() >= kMaxPlaylistTracks) break;
                order.push_back(song.id);
            }
        }

        // v6 接口可能只返回前 1000 首，其余曲目通过批量详情接口补齐
        std::vector<std::string> missing;
        for (const std::string& id : order)
        {
            if (by_id.find(id) == by_id.end())
                missing.push_back(id);
        }

        for (size_t start = 0; start < missing.size(); start += kPlaylistBatchSize)
        {
            size_t count = std::min(kPlaylistBatchSize, missing.size() - start);
            std::string id_list = "[";
            for (size_t i = 0; i < count; ++i)
            {
                if (i) id_list += ",";
                id_list += missing[start + i];
            }
            id_list += "]";

            std::string detail_url = "https://music.163.com/api/song/detail?ids="
                                   + url_encode(id_list);
            std::string detail_body;
            std::wstring detail_error;
            if (!http_get_impl(detail_url, detail_body, HttpProgressCallback(),
                               &detail_error, kNeteaseUserAgent, kNeteaseHeaders))
            {
                continue;
            }

            Json detail = j_parse(detail_body);
            const Json* songs = detail.get("songs");
            if (songs && songs->type == Json::ARR)
            {
                for (const Json& track : songs->arr)
                {
                    SongInfo song = parse_song_json(track, "netease");
                    if (!song.id.empty() && !song.name.empty())
                        by_id[song.id] = std::move(song);
                }
            }
        }

        result.songs.reserve(order.size());
        for (const std::string& id : order)
        {
            auto it = by_id.find(id);
            if (it != by_id.end())
                result.songs.push_back(it->second);
        }

        const Json* track_count = playlist->get("trackCount");
        if (track_count)
        {
            result.total_count = (size_t)std::strtoull(
                track_count->as_string().c_str(), nullptr, 10);
        }
        if (result.total_count == 0)
            result.total_count = result.songs.size();
        result.truncated = result.songs.size() < result.total_count;

        if (result.songs.empty())
        {
            result.error = L"歌单为空或无法获取歌曲信息。";
            return result;
        }

        result.ok = true;
        return result;
    }

    // 根据实际链接判断音频格式：上游音源在无损资源不可用时会退回普通 mp3 链接，
    // 因此以链接路径的扩展名为准，无法判断时才按请求音质 br 回退预判。
    std::wstring detect_audio_ext(const std::string& url, int br, bool& out_lossless)
    {
        std::string path = url;
        size_t q = path.find('?');
        if (q != std::string::npos) path.erase(q);
        size_t hash = path.find('#');
        if (hash != std::string::npos) path.erase(hash);

        size_t dot = path.find_last_of('.');
        if (dot != std::string::npos && path.size() - dot <= 6)
        {
            std::string ext = path.substr(dot + 1);
            for (char& c : ext)
            {
                if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
            }
            if (ext == "mp3")
            {
                out_lossless = false;
                return L".mp3";
            }
            if (ext == "flac")
            {
                out_lossless = true;
                return L".flac";
            }
            if (ext == "ape" || ext == "wav")
            {
                out_lossless = true;
                return L"." + utf8_to_wide(ext);
            }
            if (ext == "m4a" || ext == "mp4" || ext == "aac" || ext == "ogg" ||
                ext == "opus" || ext == "webm" || ext == "wma")
            {
                out_lossless = false;
                if (ext == "mp4") return L".m4a";
                return L"." + utf8_to_wide(ext);
            }
        }

        out_lossless = (br >= 740);
        return out_lossless ? L".flac" : L".mp3";
    }

    std::wstring safe_filename(const std::wstring& name)
    {
        std::wstring out;
        for (wchar_t c : name)
        {
            if (c >= 0x80 || iswalnum(c) || c == L' ' || c == L'.' || c == L'-'
                || c == L'_' || c == L'&' || c == L'(' || c == L')')
                out += c;
        }
        while (!out.empty() && (out.back() == L' ' || out.back() == L'.'))
            out.pop_back();
        return out.empty() ? L"song" : out;
    }

    static std::wstring detect_downloaded_audio_ext(const std::string& data,
                                                    bool& out_lossless,
                                                    bool& out_playable)
    {
        out_lossless = false;
        out_playable = false;
        if (data.size() < 2) return std::wstring();

        if (data.size() >= 4 && data.compare(0, 4, "fLaC") == 0)
        {
            out_lossless = true;
            out_playable = true;
            return L".flac";
        }

        if (data.size() >= 12 && data.compare(4, 4, "ftyp") == 0)
        {
            out_playable = true;
            return L".m4a";
        }

        if (data.size() >= 12 && data.compare(0, 4, "RIFF") == 0 &&
            data.compare(8, 4, "WAVE") == 0)
        {
            out_lossless = true;
            out_playable = true;
            return L".wav";
        }

        if (data.size() >= 4 && data.compare(0, 4, "OggS") == 0)
        {
            out_playable = true;
            return L".ogg";
        }

        if (data.size() >= 4 &&
            (unsigned char)data[0] == 0x1A &&
            (unsigned char)data[1] == 0x45 &&
            (unsigned char)data[2] == 0xDF &&
            (unsigned char)data[3] == 0xA3)
        {
            out_playable = true;
            return L".webm";
        }

        if (data.size() >= 16 &&
            (unsigned char)data[0] == 0x30 && (unsigned char)data[1] == 0x26 &&
            (unsigned char)data[2] == 0xB2 && (unsigned char)data[3] == 0x75)
        {
            out_playable = true;
            return L".wma";
        }

        if (data.size() >= 4 && data.compare(0, 4, "MAC ") == 0)
        {
            out_lossless = true;
            out_playable = true;
            return L".ape";
        }

        if ((unsigned char)data[0] == 0xFF &&
            ((unsigned char)data[1] & 0xF6) == 0xF0)
        {
            out_playable = true;
            return L".aac";
        }

        if ((unsigned char)data[0] == 0xFF &&
            ((unsigned char)data[1] & 0xE0) == 0xE0 &&
            (((unsigned char)data[1] >> 1) & 0x03) != 0)
        {
            out_playable = true;
            return L".mp3";
        }

        return std::wstring();
    }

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

    static void put_le32(std::string& out, uint32_t v)
    {
        out += (char)(v & 0xFF);
        out += (char)((v >> 8) & 0xFF);
        out += (char)((v >> 16) & 0xFF);
        out += (char)((v >> 24) & 0xFF);
    }

    static uint32_t read_be32(const std::string& data, size_t offset)
    {
        return ((uint32_t)(unsigned char)data[offset] << 24)
             | ((uint32_t)(unsigned char)data[offset + 1] << 16)
             | ((uint32_t)(unsigned char)data[offset + 2] << 8)
             | (uint32_t)(unsigned char)data[offset + 3];
    }

    static std::wstring sanitize_tag_text(const std::wstring& text)
    {
        std::wstring out;
        out.reserve(text.size());
        for (wchar_t c : text)
        {
            if (c != 0 && c != L'\r' && c != L'\n')
                out += c;
        }
        return out;
    }

    static bool detect_cover_image(const std::string& data,
                                   std::string& mime,
                                   uint32_t& width,
                                   uint32_t& height,
                                   uint32_t& depth)
    {
        mime.clear();
        width = 0;
        height = 0;
        depth = 0;
        if (data.size() < 4) return false;

        if (data.size() >= 26 &&
            (unsigned char)data[0] == 0x89 &&
            data[1] == 'P' && data[2] == 'N' && data[3] == 'G' &&
            (unsigned char)data[4] == 0x0D && (unsigned char)data[5] == 0x0A &&
            (unsigned char)data[6] == 0x1A && (unsigned char)data[7] == 0x0A)
        {
            mime = "image/png";
            width = read_be32(data, 16);
            height = read_be32(data, 20);
            unsigned bit_depth = (unsigned char)data[24];
            unsigned color_type = (unsigned char)data[25];
            unsigned channels = 1;
            if (color_type == 2) channels = 3;
            else if (color_type == 4) channels = 2;
            else if (color_type == 6) channels = 4;
            depth = bit_depth * channels;
            if (depth == 0) depth = 24;
            return true;
        }

        if ((unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8)
        {
            mime = "image/jpeg";
            size_t pos = 2;
            while (pos + 3 < data.size())
            {
                while (pos < data.size() && (unsigned char)data[pos] != 0xFF)
                    ++pos;
                while (pos < data.size() && (unsigned char)data[pos] == 0xFF)
                    ++pos;
                if (pos >= data.size()) break;

                unsigned char marker = (unsigned char)data[pos++];
                if (marker == 0xD8 || marker == 0xD9 || marker == 0x01 ||
                    (marker >= 0xD0 && marker <= 0xD7))
                    continue;
                if (marker == 0xDA) break;
                if (pos + 2 > data.size()) break;

                uint32_t seg_len = ((uint32_t)(unsigned char)data[pos] << 8)
                                 | (uint32_t)(unsigned char)data[pos + 1];
                if (seg_len < 2 || pos + seg_len > data.size()) break;

                bool is_sof = (marker >= 0xC0 && marker <= 0xC3) ||
                              (marker >= 0xC5 && marker <= 0xC7) ||
                              (marker >= 0xC9 && marker <= 0xCB) ||
                              (marker >= 0xCD && marker <= 0xCF);
                if (is_sof && seg_len >= 8)
                {
                    height = ((uint32_t)(unsigned char)data[pos + 3] << 8)
                           | (uint32_t)(unsigned char)data[pos + 4];
                    width = ((uint32_t)(unsigned char)data[pos + 5] << 8)
                          | (uint32_t)(unsigned char)data[pos + 6];
                    uint32_t components = (uint32_t)(unsigned char)data[pos + 7];
                    depth = components * 8;
                    break;
                }
                pos += seg_len;
            }
            return true;
        }

        if (data.size() >= 10 &&
            (data.compare(0, 6, "GIF87a") == 0 ||
             data.compare(0, 6, "GIF89a") == 0))
        {
            mime = "image/gif";
            width = (uint32_t)(unsigned char)data[6]
                  | ((uint32_t)(unsigned char)data[7] << 8);
            height = (uint32_t)(unsigned char)data[8]
                   | ((uint32_t)(unsigned char)data[9] << 8);
            depth = 24;
            return true;
        }

        if (data.size() >= 12 && data.compare(0, 4, "RIFF") == 0 &&
            data.compare(8, 4, "WEBP") == 0)
        {
            mime = "image/webp";
            if (data.size() >= 30 && data.compare(12, 4, "VP8X") == 0)
            {
                width = 1 + ((uint32_t)(unsigned char)data[24]
                           | ((uint32_t)(unsigned char)data[25] << 8)
                           | ((uint32_t)(unsigned char)data[26] << 16));
                height = 1 + ((uint32_t)(unsigned char)data[27]
                            | ((uint32_t)(unsigned char)data[28] << 8)
                            | ((uint32_t)(unsigned char)data[29] << 16));
                depth = 32;
            }
            return true;
        }

        return false;
    }

    static std::string build_vorbis_comment(const std::wstring& title,
                                            const std::wstring& artist,
                                            const std::wstring& album)
    {
        static const char* vendor = "GDmusic 1.0";
        std::vector<std::pair<std::string, std::string>> comments;

        auto add = [&](const char* key, const std::wstring& value)
        {
            std::wstring clean = sanitize_tag_text(value);
            if (!clean.empty())
                comments.emplace_back(key, utf8_from_wide(clean));
        };

        add("TITLE", title);
        add("ARTIST", artist);
        add("ALBUMARTIST", artist);
        add("ALBUM", album);
        comments.emplace_back("ENCODER", "GDmusic");

        std::string out;
        put_le32(out, (uint32_t)strlen(vendor));
        out += vendor;
        put_le32(out, (uint32_t)comments.size());
        for (const auto& item : comments)
        {
            std::string line = item.first + "=" + item.second;
            put_le32(out, (uint32_t)line.size());
            out += line;
        }
        return out;
    }

    static bool build_flac_picture(const std::string& image, std::string& picture)
    {
        picture.clear();
        if (image.empty() || image.size() > (size_t)kMaxCoverBytes)
            return false;

        std::string mime;
        uint32_t width = 0, height = 0, depth = 0;
        if (!detect_cover_image(image, mime, width, height, depth))
            return false;

        std::string block;
        put_be32(block, 3); // Cover (front)
        put_be32(block, (unsigned)mime.size());
        block += mime;
        put_be32(block, 0); // empty description
        put_be32(block, width);
        put_be32(block, height);
        put_be32(block, depth);
        put_be32(block, 0); // number of colors used
        put_be32(block, (unsigned)image.size());
        if (block.size() + image.size() > 0xFFFFFFu)
            return false;
        block += image;
        picture.swap(block);
        return true;
    }

    static bool append_flac_block(std::string& out, uint8_t type, bool is_last,
                                  const std::string& data)
    {
        if (data.size() > 0xFFFFFFu) return false;
        out += (char)((is_last ? 0x80 : 0x00) | (type & 0x7F));
        out += (char)((data.size() >> 16) & 0xFF);
        out += (char)((data.size() >> 8) & 0xFF);
        out += (char)(data.size() & 0xFF);
        out += data;
        return true;
    }

    static bool build_flac_with_tags(const std::string& flac,
                                     const std::wstring& title,
                                     const std::wstring& artist,
                                     const std::wstring& album,
                                     const std::string& cover_data,
                                     std::string& out,
                                     bool& cover_embedded)
    {
        cover_embedded = false;
        if (flac.size() < 8 || flac.compare(0, 4, "fLaC") != 0)
            return false;

        std::vector<std::string> kept_blocks;
        size_t pos = 4;
        bool last = false;
        bool seen_streaminfo = false;

        while (!last)
        {
            if (pos + 4 > flac.size()) return false;
            unsigned char header = (unsigned char)flac[pos];
            last = (header & 0x80) != 0;
            unsigned type = header & 0x7F;
            size_t len = ((size_t)(unsigned char)flac[pos + 1] << 16)
                       | ((size_t)(unsigned char)flac[pos + 2] << 8)
                       | (size_t)(unsigned char)flac[pos + 3];
            size_t block_start = pos;
            pos += 4;
            if (pos + len > flac.size()) return false;

            if (!seen_streaminfo)
            {
                if (type != 0 || len != 34) return false;
                seen_streaminfo = true;
            }

            if (type != 4 && type != 6)
            {
                std::string raw(flac.data() + block_start, 4 + len);
                raw[0] = (char)((unsigned char)raw[0] & 0x7F);
                kept_blocks.push_back(std::move(raw));
            }
            pos += len;
        }

        if (!seen_streaminfo) return false;
        size_t audio_offset = pos;

        std::string vorbis = build_vorbis_comment(title, artist, album);
        if (vorbis.size() > 0xFFFFFFu) return false;

        std::string picture;
        if (!cover_data.empty() && build_flac_picture(cover_data, picture))
            cover_embedded = true;
        else
            picture.clear();

        std::string result;
        result.reserve(flac.size() + vorbis.size() + picture.size() + 128);
        result += "fLaC";
        for (const std::string& block : kept_blocks)
            result.append(block);

        if (!append_flac_block(result, 4, picture.empty(), vorbis))
            return false;
        if (!picture.empty())
        {
            if (!append_flac_block(result, 6, true, picture))
                return false;
        }

        result.append(flac.data() + audio_offset, flac.size() - audio_offset);
        out.swap(result);
        return true;
    }

    static void add_picture_frame(std::string& out,
                                  const std::string& image,
                                  const std::string& mime)
    {
        if (image.empty() || mime.empty()) return;
        std::string data;
        data += (char)0x00; // ISO-8859-1
        data += mime;
        data += (char)0x00;
        data += (char)0x03; // Cover (front)
        data += (char)0x00; // empty description
        data += image;

        out += "APIC";
        put_be32(out, (unsigned)data.size());
        out += (char)0x00;
        out += (char)0x00;
        out += data;
    }

    static void add_text_frame(std::string& out, const char* id, const std::wstring& text)
    {
        std::string data;
        data += (char)0x01; // UTF-16 with BOM
        data += (char)0xFF;
        data += (char)0xFE;
        for (wchar_t c : text)
        {
            data += (char)(c & 0xFF);
            data += (char)((c >> 8) & 0xFF);
        }
        data += (char)0;
        data += (char)0;

        out += id;
        put_be32(out, (unsigned)data.size());
        out += (char)0;
        out += (char)0;
        out += data;
    }

    static void build_id3v23(const std::wstring& title,
                             const std::wstring& artist,
                             const std::wstring& album,
                             const std::string& cover_data,
                             const std::string& cover_mime,
                             std::string& tag)
    {
        std::string frames;
        add_text_frame(frames, "TIT2", title);
        add_text_frame(frames, "TPE1", artist);
        add_text_frame(frames, "TPE2", artist);
        add_text_frame(frames, "TALB", album);
        if (!cover_data.empty())
            add_picture_frame(frames, cover_data, cover_mime);

        tag.clear();
        tag += "ID3";
        tag += (char)3;
        tag += (char)0;
        tag += (char)0;
        put_syncsafe(tag, (unsigned)frames.size());
        tag += frames;
    }

    static std::string strip_existing_id3(const std::string& data)
    {
        if (data.size() >= 10 && data.compare(0, 3, "ID3") == 0)
        {
            unsigned sz = ((unsigned char)data[6] << 21)
                        | ((unsigned char)data[7] << 14)
                        | ((unsigned char)data[8] << 7)
                        | ((unsigned char)data[9]);
            size_t total = 10 + (size_t)sz;
            if (data.size() >= total)
                return data.substr(total);
        }
        return data;
    }

    static bool write_file(const std::wstring& path, const std::string& data)
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f)
            return false;
        bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
        fclose(f);
        return ok;
    }

    static bool read_file(const std::wstring& path, std::string& data)
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f)
            return false;
        fseek(f, 0, SEEK_END);
        long length = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (length < 0)
        {
            fclose(f);
            return false;
        }
        data.resize((size_t)length);
        size_t got = fread(data.data(), 1, data.size(), f);
        fclose(f);
        return got == data.size();
    }

    static std::wstring make_temp_path(const wchar_t* suffix)
    {
        wchar_t temp_dir[MAX_PATH + 1] = {};
        DWORD length = GetTempPathW(MAX_PATH, temp_dir);
        if (length == 0 || length > MAX_PATH)
            return std::wstring();

        static std::atomic<unsigned> counter(0);
        wchar_t name[128] = {};
        swprintf(name, 128, L"gdmusic_%lu_%llu_%u%ls",
                 (unsigned long)GetCurrentProcessId(),
                 (unsigned long long)GetTickCount64(),
                 (unsigned)++counter,
                 suffix);
        return std::wstring(temp_dir) + name;
    }

    struct HttpFileDownloadResult
    {
        bool ok = false;
        DWORD status = 0;
        DWORD retry_after_seconds = 0;
        uint64_t total_bytes = 0;
        bool total_known = false;
        uint64_t file_size = 0;
        std::wstring error;
    };

    static bool parse_content_range(const std::wstring& text,
                                    uint64_t& start,
                                    uint64_t& end,
                                    uint64_t& total,
                                    bool& total_known)
    {
        start = 0;
        end = 0;
        total = 0;
        total_known = false;

        size_t pos = text.find(L"bytes ");
        if (pos == std::wstring::npos) return false;
        const wchar_t* p = text.c_str() + pos + 6;
        wchar_t* next = nullptr;

        unsigned long long parsed_start = std::wcstoull(p, &next, 10);
        if (next == p || *next != L'-') return false;
        p = next + 1;

        unsigned long long parsed_end = std::wcstoull(p, &next, 10);
        if (next == p) return false;
        start = (uint64_t)parsed_start;
        end = (uint64_t)parsed_end;

        if (*next == L'/')
        {
            p = next + 1;
            if (*p == L'*') return true;
            unsigned long long parsed_total = std::wcstoull(p, &next, 10);
            if (next != p)
            {
                total = (uint64_t)parsed_total;
                total_known = true;
            }
        }
        return true;
    }

    static HttpFileDownloadResult http_download_to_file(
        const std::string& url,
        const std::wstring& file_path,
        uint64_t existing_size,
        const HttpProgressCallback& on_progress)
    {
        HttpFileDownloadResult result;

        // 拆分 URL
        std::string scheme = "http";
        std::string authority;
        std::string path = "/";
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

        size_t authority_end = url.find_first_of("/?#", p);
        if (authority_end == std::string::npos)
        {
            authority = url.substr(p);
        }
        else
        {
            authority = url.substr(p, authority_end - p);
            if (url[authority_end] == '/')
                path = url.substr(authority_end);
            else
                path = "/" + url.substr(authority_end);
        }

        size_t at = authority.rfind('@');
        if (at != std::string::npos)
            authority.erase(0, at + 1);

        bool secure = (scheme == "https" || scheme == "HTTPS");
        INTERNET_PORT port = secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
        std::string host = authority;
        if (!host.empty() && host.front() != '[')
        {
            size_t colon = host.rfind(':');
            if (colon != std::string::npos)
            {
                std::string port_text = host.substr(colon + 1);
                if (is_all_digits(port_text))
                {
                    int parsed = atoi(port_text.c_str());
                    if (parsed > 0 && parsed <= 65535)
                    {
                        port = (INTERNET_PORT)parsed;
                        host.resize(colon);
                    }
                }
            }
        }

        size_t hash = path.find('#');
        if (hash != std::string::npos)
            path.erase(hash);

        if (host.empty())
        {
            result.error = L"下载地址无效";
            return result;
        }

        std::wstring whost = utf8_to_wide(host);
        std::wstring wpath = utf8_to_wide(path);

        HINTERNET hSession = nullptr;
        HINTERNET hConnect = nullptr;
        HINTERNET hRequest = nullptr;
        auto close_handles = [&]()
        {
            if (hRequest) { WinHttpCloseHandle(hRequest); hRequest = nullptr; }
            if (hConnect) { WinHttpCloseHandle(hConnect); hConnect = nullptr; }
            if (hSession) { WinHttpCloseHandle(hSession); hSession = nullptr; }
        };

        hSession = WinHttpOpen(L"GDmusic-CPP/1.0",
                               WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession)
        {
            result.error = describe_winhttp_error(GetLastError());
            return result;
        }

        WinHttpSetTimeouts(hSession, 15000, 15000, 30000, 30000);

        hConnect = WinHttpConnect(hSession, whost.c_str(), port, 0);
        if (!hConnect)
        {
            result.error = describe_winhttp_error(GetLastError());
            close_handles();
            return result;
        }

        hRequest = WinHttpOpenRequest(hConnect, L"GET", wpath.c_str(), nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      secure ? WINHTTP_FLAG_SECURE : 0);
        if (!hRequest)
        {
            result.error = describe_winhttp_error(GetLastError());
            close_handles();
            return result;
        }

        DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY,
                         &redirect_policy, sizeof(redirect_policy));

        std::wstring headers;
        if (existing_size > 0)
        {
            headers = L"Range: bytes="
                    + std::to_wstring((unsigned long long)existing_size)
                    + L"-\r\n";
        }

        const wchar_t* header_ptr = headers.empty()
            ? WINHTTP_NO_ADDITIONAL_HEADERS
            : headers.c_str();
        DWORD header_len = headers.empty() ? 0 : (DWORD)headers.size();

        if (!WinHttpSendRequest(hRequest, header_ptr, header_len,
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
        {
            result.error = describe_winhttp_error(GetLastError());
            close_handles();
            return result;
        }
        if (!WinHttpReceiveResponse(hRequest, nullptr))
        {
            result.error = describe_winhttp_error(GetLastError());
            close_handles();
            return result;
        }

        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (!WinHttpQueryHeaders(hRequest,
                                 WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status,
                                 &status_size, WINHTTP_NO_HEADER_INDEX))
        {
            result.error = describe_winhttp_error(GetLastError());
            close_handles();
            return result;
        }
        result.status = status;

        wchar_t retry_after_text[64] = {};
        DWORD retry_after_bytes = sizeof(retry_after_text);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RETRY_AFTER,
                                WINHTTP_HEADER_NAME_BY_INDEX, retry_after_text,
                                &retry_after_bytes, WINHTTP_NO_HEADER_INDEX))
        {
            long seconds = std::wcstol(retry_after_text, nullptr, 10);
            if (seconds > 0)
                result.retry_after_seconds = (DWORD)seconds;
        }

        if (status != 200 && status != 206)
        {
            result.error = L"服务器返回 HTTP " + std::to_wstring((unsigned long)status);
            close_handles();
            return result;
        }

        uint64_t content_length = 0;
        bool content_length_known = false;
        wchar_t length_text[64] = {};
        DWORD length_bytes = sizeof(length_text);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH,
                                WINHTTP_HEADER_NAME_BY_INDEX, length_text,
                                &length_bytes, WINHTTP_NO_HEADER_INDEX))
        {
            wchar_t* end = nullptr;
            unsigned long long value = std::wcstoull(length_text, &end, 10);
            if (end != length_text && value > 0)
            {
                content_length = (uint64_t)value;
                content_length_known = true;
            }
        }

        bool append = false;
        uint64_t write_offset = 0;

        if (status == 206)
        {
            wchar_t range_text[128] = {};
            DWORD range_bytes = sizeof(range_text);
            if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_RANGE,
                                     WINHTTP_HEADER_NAME_BY_INDEX, range_text,
                                     &range_bytes, WINHTTP_NO_HEADER_INDEX))
            {
                result.error = L"服务器未返回有效的断点范围";
                close_handles();
                return result;
            }

            uint64_t range_start = 0, range_end = 0, range_total = 0;
            bool range_total_known = false;
            if (!parse_content_range(range_text, range_start, range_end,
                                     range_total, range_total_known))
            {
                result.error = L"服务器返回的断点范围无法解析";
                close_handles();
                return result;
            }

            if (existing_size > 0)
            {
                if (range_start != existing_size)
                {
                    if (range_start == 0)
                    {
                        append = false;
                        write_offset = 0;
                    }
                    else
                    {
                        result.error = L"服务器返回的断点范围不匹配";
                        close_handles();
                        return result;
                    }
                }
                else
                {
                    append = true;
                    write_offset = existing_size;
                }
            }
            else
            {
                if (range_start != 0)
                {
                    result.error = L"服务器返回的断点范围无效";
                    close_handles();
                    return result;
                }
                append = false;
                write_offset = 0;
            }

            if (range_total_known)
            {
                result.total_bytes = range_total;
                result.total_known = true;
            }
            else if (content_length_known)
            {
                result.total_bytes = write_offset + content_length;
                result.total_known = true;
            }
        }
        else
        {
            append = false;
            write_offset = 0;
            if (content_length_known)
            {
                result.total_bytes = content_length;
                result.total_known = true;
            }
        }

        FILE* f = nullptr;
        if (_wfopen_s(&f, file_path.c_str(), append ? L"ab" : L"wb") != 0 || !f)
        {
            result.error = L"无法创建下载临时文件";
            close_handles();
            return result;
        }

        uint64_t received_total = write_offset;
        if (on_progress &&
            !on_progress(received_total, result.total_bytes, result.total_known))
        {
            fclose(f);
            result.error = L"操作已取消";
            close_handles();
            return result;
        }

        bool ok = true;
        while (ok)
        {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail))
            {
                result.error = describe_winhttp_error(GetLastError());
                ok = false;
                break;
            }
            if (avail == 0)
                break;

            DWORD chunk = avail > 64 * 1024 ? 64 * 1024 : avail;
            std::vector<char> buf((size_t)chunk);
            DWORD read = 0;
            if (!WinHttpReadData(hRequest, buf.data(), chunk, &read))
            {
                result.error = describe_winhttp_error(GetLastError());
                ok = false;
                break;
            }
            if (read == 0)
                break;

            if (fwrite(buf.data(), 1, (size_t)read, f) != (size_t)read)
            {
                result.error = L"写入下载临时文件失败";
                ok = false;
                break;
            }

            received_total += (uint64_t)read;
            if (on_progress &&
                !on_progress(received_total, result.total_bytes, result.total_known))
            {
                result.error = L"操作已取消";
                ok = false;
                break;
            }
        }

        fclose(f);
        result.file_size = received_total;

        if (ok && result.total_known && received_total != result.total_bytes)
        {
            result.error = L"下载不完整，请检查网络连接";
            ok = false;
        }
        if (!ok && result.error.empty())
            result.error = L"下载失败";

        close_handles();
        result.ok = ok;
        return result;
    }

    static bool download_audio_to_part_file(const SongInfo& song,
                                            int br,
                                            SongUrlResult& link,
                                            const std::wstring& part_path,
                                            const HttpProgressCallback& on_progress,
                                            std::wstring* error)
    {
        if (error) error->clear();
        const int max_attempts = 4;
        std::wstring last_error;

        for (int attempt = 0; attempt < max_attempts; ++attempt)
        {
            if (link.url.empty())
            {
                last_error = L"下载链接为空";
                break;
            }

            uint64_t existing_size = 0;
            WIN32_FILE_ATTRIBUTE_DATA attr = {};
            if (GetFileAttributesExW(part_path.c_str(), GetFileExInfoStandard, &attr))
            {
                existing_size = ((uint64_t)attr.nFileSizeHigh << 32)
                              | (uint64_t)attr.nFileSizeLow;
            }

            HttpFileDownloadResult download = http_download_to_file(
                link.url, part_path, existing_size, on_progress);

            if (download.ok)
                return true;

            if (download.error == L"操作已取消")
            {
                if (error) *error = download.error;
                return false;
            }

            last_error = download.error.empty() ? L"下载失败" : download.error;

            if (download.status == 416)
                DeleteFileW(part_path.c_str());

            bool retryable =
                download.error.find(L"超时") != std::wstring::npos ||
                download.error.find(L"连接") != std::wstring::npos ||
                download.error.find(L"响应") != std::wstring::npos ||
                download.error.find(L"不完整") != std::wstring::npos ||
                download.error.find(L"网络错误") != std::wstring::npos;

            if (!retryable && download.status != 0)
            {
                retryable =
                    download.status == 403 || download.status == 404 ||
                    download.status == 408 || download.status == 416 ||
                    download.status == 429 || download.status >= 500;
            }

            if (!retryable || attempt == max_attempts - 1)
                break;

            invalidate_song_url_cache(song.source, song.id, br);
            SongUrlResult fresh = get_song_url(song.id, br, song.source);
            if (fresh.ok)
                link = std::move(fresh);
            else if (!fresh.error.empty())
                last_error = L"重新获取下载链接失败：" + fresh.error;

            Sleep(compute_backoff_ms(attempt, download.retry_after_seconds));
        }

        if (error)
            *error = last_error.empty() ? L"下载失败" : last_error;
        return false;
    }

    static bool transcode_to_flac(const std::string& input_data,
                                  std::string& output_data,
                                  std::wstring* error)
    {
        output_data.clear();
        if (error) error->clear();
        if (input_data.empty())
        {
            if (error) *error = L"音频数据为空";
            return false;
        }

        std::wstring input_path = make_temp_path(L"_in.bin");
        std::wstring output_path = make_temp_path(L"_out.flac");
        if (input_path.empty() || output_path.empty() ||
            !write_file(input_path, input_data))
        {
            if (error) *error = L"无法创建临时音频文件";
            if (!input_path.empty()) DeleteFileW(input_path.c_str());
            if (!output_path.empty()) DeleteFileW(output_path.c_str());
            return false;
        }

        HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool co_initialized = SUCCEEDED(co_hr);
        HRESULT mf_hr = MFStartup(MF_VERSION);
        bool mf_started = SUCCEEDED(mf_hr);

        IMFSourceReader* reader = nullptr;
        IMFSinkWriter* writer = nullptr;
        IMFMediaType* pcm_type = nullptr;
        IMFMediaType* actual_type = nullptr;
        IMFMediaType* output_type = nullptr;
        IMFAttributes* attributes = nullptr;
        std::wstring local_error;

        auto fail = [&](const wchar_t* message)
        {
            if (local_error.empty())
                local_error = message;
        };

        if (!mf_started)
        {
            fail(L"无法启动 Windows 媒体转换组件");
        }
        else if (FAILED(MFCreateSourceReaderFromURL(input_path.c_str(), nullptr, &reader)))
        {
            fail(L"无法读取原始音频格式");
        }
        else if (FAILED(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE)) ||
                 FAILED(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
        {
            fail(L"无法选择音频流");
        }

        if (local_error.empty())
        {
            if (FAILED(MFCreateMediaType(&pcm_type)) ||
                FAILED(pcm_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
                FAILED(pcm_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)) ||
                FAILED(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                                   nullptr, pcm_type)))
            {
                fail(L"当前音频格式无法解码");
            }
        }

        UINT32 channels = 0;
        UINT32 sample_rate = 0;
        UINT32 bits_per_sample = 0;
        if (local_error.empty())
        {
            if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                                   &actual_type)))
            {
                fail(L"无法读取解码后的音频参数");
            }
            else
            {
                actual_type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
                actual_type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sample_rate);
                actual_type->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits_per_sample);
                if (channels == 0 || sample_rate == 0)
                    fail(L"音频参数无效");
                if (bits_per_sample == 0) bits_per_sample = 16;
            }
        }

        if (local_error.empty())
        {
            if (FAILED(MFCreateAttributes(&attributes, 1)) ||
                FAILED(attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE,
                                           MFTranscodeContainerType_FLAC)) ||
                FAILED(MFCreateSinkWriterFromURL(output_path.c_str(), nullptr,
                                                 attributes, &writer)) ||
                FAILED(MFCreateMediaType(&output_type)) ||
                FAILED(output_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
                FAILED(output_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_FLAC)) ||
                FAILED(output_type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, channels)) ||
                FAILED(output_type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sample_rate)) ||
                FAILED(output_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bits_per_sample)))
            {
                fail(L"无法创建 FLAC 编码器");
            }
        }

        DWORD stream_index = 0;
        if (local_error.empty())
        {
            if (FAILED(writer->AddStream(output_type, &stream_index)) ||
                FAILED(writer->SetInputMediaType(stream_index, actual_type, nullptr)) ||
                FAILED(writer->BeginWriting()))
            {
                fail(L"无法初始化 FLAC 转换");
            }
        }

        if (local_error.empty())
        {
            for (;;)
            {
                DWORD flags = 0;
                IMFSample* sample = nullptr;
                HRESULT hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                                0, nullptr, &flags, nullptr, &sample);
                if (FAILED(hr))
                {
                    fail(L"音频解码失败");
                    break;
                }
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                    break;
                if (sample)
                {
                    hr = writer->WriteSample(stream_index, sample);
                    sample->Release();
                    if (FAILED(hr))
                    {
                        fail(L"FLAC 编码失败");
                        break;
                    }
                }
            }
        }

        if (local_error.empty() && FAILED(writer->Finalize()))
            fail(L"FLAC 文件写入失败");

        if (actual_type) actual_type->Release();
        if (output_type) output_type->Release();
        if (pcm_type) pcm_type->Release();
        if (attributes) attributes->Release();
        if (writer) writer->Release();
        if (reader) reader->Release();

        bool ok = false;
        if (local_error.empty())
        {
            if (read_file(output_path, output_data) &&
                output_data.size() >= 4 &&
                output_data.compare(0, 4, "fLaC") == 0)
            {
                ok = true;
            }
            else
            {
                fail(L"转换后的 FLAC 文件无效");
            }
        }

        DeleteFileW(input_path.c_str());
        DeleteFileW(output_path.c_str());
        if (mf_started) MFShutdown();
        if (co_initialized) CoUninitialize();

        if (!ok)
        {
            output_data.clear();
            if (error)
                *error = local_error.empty() ? L"音频转换失败" : local_error;
        }
        return ok;
    }
    static bool try_download_cover(const std::string& url,
                                   std::string& data,
                                   std::string& mime,
                                   std::wstring* error)
    {
        data.clear();
        mime.clear();
        if (error) error->clear();
        if (!is_http_url(url))
        {
            if (error) *error = L"封面地址无效";
            return false;
        }

        HttpProgressCallback limit_progress =
            [](uint64_t received, uint64_t total, bool total_known) -> bool
        {
            if (total_known && total > kMaxCoverBytes)
                return false;
            return received <= kMaxCoverBytes;
        };

        std::string body;
        std::wstring net_error;
        if (!http_get(url, body, limit_progress, &net_error) || body.empty())
        {
            if (error)
            {
                if (net_error == L"操作已取消")
                {
                    *error = L"封面文件过大";
                }
                else
                {
                    *error = L"封面下载失败";
                    if (!net_error.empty()) *error += L"：" + net_error;
                }
            }
            return false;
        }

        uint32_t width = 0, height = 0, depth = 0;
        if (!detect_cover_image(body, mime, width, height, depth))
        {
            if (error) *error = L"封面格式不支持";
            return false;
        }

        data.swap(body);
        return true;
    }

    static bool fetch_cover_for_song(const SongInfo& song,
                                     std::string& data,
                                     std::string& mime,
                                     std::wstring& error)
    {
        data.clear();
        mime.clear();
        error.clear();
        if (song.album.empty()) return false;

        if (!song.cover_url.empty() &&
            try_download_cover(song.cover_url, data, mime, &error))
        {
            return true;
        }

        if (!song.cover_id.empty())
        {
            std::wstring resolve_error;
            std::string resolved_url = get_cover_url(song.cover_id, song.source,
                                                     &resolve_error);
            if (!resolved_url.empty() && resolved_url != song.cover_url)
            {
                if (try_download_cover(resolved_url, data, mime, &error))
                    return true;
            }
            else if (error.empty())
            {
                error = resolve_error.empty()
                    ? L"未能解析封面地址"
                    : resolve_error;
            }
        }

        if (error.empty()) error = L"未找到专辑封面";
        return false;
    }

    bool download_song(const SongInfo& song,
                       int br,
                       const std::wstring& save_dir,
                       const DownloadCallbacks& callbacks,
                       DownloadResult* out_result)
    {
        DownloadResult result;
        auto finish = [&]() -> bool
        {
            if (out_result) *out_result = result;
            return result.ok;
        };

        // 1. 获取下载链接
        SongUrlResult link = get_song_url(song.id, br, song.source);
        if (!link.ok)
        {
            result.error = link.error.empty() ? L"获取下载链接失败" : link.error;
            return finish();
        }

        result.url = utf8_to_wide(link.url);
        result.file_size = link.size;
        result.actual_br = link.br;
        if (callbacks.on_link_ready)
            callbacks.on_link_ready(result);

        // 2. 先按链接预判格式，供进度/格式回调使用
        bool url_lossless = false;
        result.ext = detect_audio_ext(link.url, br, url_lossless);
        result.source_ext = result.ext;
        result.is_lossless = url_lossless;
        result.lossless_fallback = (br >= 740 && !url_lossless);
        if (callbacks.on_format_ready)
            callbacks.on_format_ready(result);

        // 3. 创建保存目录；最终文件名在确定输出格式后生成
        std::wstring clean_dir = save_dir;
        while (clean_dir.size() > 1 &&
               (clean_dir.back() == L'\\' || clean_dir.back() == L'/'))
        {
            if (clean_dir.size() == 3 && clean_dir[1] == L':')
                break;
            clean_dir.pop_back();
        }

        if (!clean_dir.empty())
        {
            if (!CreateDirectoryW(clean_dir.c_str(), nullptr))
            {
                DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS)
                {
                    result.error = L"无法创建保存目录：" + clean_dir;
                    return finish();
                }
            }
        }

        // 4. 下载到 .part 临时文件；失败时支持续传、刷新链接和指数退避重试
        std::wstring download_part = make_temp_path(L"_download.part");
        if (download_part.empty())
        {
            result.error = L"无法创建下载临时文件路径";
            return finish();
        }

        std::wstring net_error;
        if (!download_audio_to_part_file(song, br, link, download_part,
                                         callbacks.on_progress, &net_error))
        {
            DeleteFileW(download_part.c_str());
            if (net_error == L"操作已取消")
                result.error = L"下载已取消。";
            else
            {
                result.error = L"下载失败";
                if (!net_error.empty()) result.error += L"：" + net_error;
            }
            return finish();
        }

        result.url = utf8_to_wide(link.url);
        result.file_size = link.size;
        result.actual_br = link.br;

        std::string music_data;
        if (!read_file(download_part, music_data))
        {
            DeleteFileW(download_part.c_str());
            result.error = L"读取下载临时文件失败";
            return finish();
        }
        DeleteFileW(download_part.c_str());

        // 5. 去掉可能存在的旧 ID3，再按文件内容识别实际格式
        std::string body = strip_existing_id3(music_data);

        bool source_lossless = false;
        bool source_playable = false;
        std::wstring source_ext = detect_downloaded_audio_ext(
            body, source_lossless, source_playable);
        bool recognized_by_data = !source_ext.empty();
        if (!recognized_by_data)
        {
            bool fallback_lossless = false;
            source_ext = detect_audio_ext(link.url, br, fallback_lossless);
            source_lossless = fallback_lossless;
        }

        result.source_ext = source_ext;
        result.ext = source_ext;
        result.is_lossless = source_lossless;
        result.lossless_fallback = (br >= 740 && !source_lossless);
        result.transcoded = false;

        // 6. 非 MP3/FLAC 或无法按内容识别的格式转换为标准 FLAC，确保可直接播放
        if (!recognized_by_data ||
            (result.ext != L".mp3" && result.ext != L".flac"))
        {
            std::string converted;
            std::wstring transcode_error;
            if (transcode_to_flac(body, converted, &transcode_error))
            {
                body.swap(converted);
                result.ext = L".flac";
                result.transcoded = true;
            }
            else
            {
                bool directly_playable = recognized_by_data && source_playable &&
                                        source_ext != L".ape";
                if (!directly_playable)
                {
                    result.error = L"音频格式无法转换为可直接播放的格式";
                    if (!transcode_error.empty())
                        result.error += L"：" + transcode_error;
                    return finish();
                }
                result.format_warning = L"音频转换失败，已保留原始可播放格式";
                if (!transcode_error.empty())
                    result.format_warning += L"：" + transcode_error;
                result.ext = source_ext;
            }
        }

        // 7. 仅对 MP3/FLAC 获取并嵌入专辑封面
        std::wstring album = song.album.empty() ? L"下载的歌曲" : song.album;
        std::string cover_data;
        std::string cover_mime;
        bool can_tag = (result.ext == L".flac" || result.ext == L".mp3");
        result.cover_attempted = can_tag && !song.album.empty() &&
                                 (!song.cover_url.empty() || !song.cover_id.empty());
        if (result.cover_attempted)
        {
            if (!fetch_cover_for_song(song, cover_data, cover_mime, result.cover_error))
            {
                cover_data.clear();
                cover_mime.clear();
            }
        }

        // 8. 按最终输出容器写入标签
        std::string final_data;
        if (result.ext == L".flac")
        {
            bool embedded = false;
            std::string flac_out;
            if (build_flac_with_tags(body, song.name, song.artist, album,
                                     cover_data, flac_out, embedded))
            {
                final_data.swap(flac_out);
                result.cover_embedded = embedded;
                if (!cover_data.empty() && !embedded && result.cover_error.empty())
                    result.cover_error = L"封面格式不支持";
            }
            else
            {
                final_data.swap(body);
                result.cover_embedded = false;
                result.cover_error = L"FLAC 标签写入失败";
            }
        }
        else if (result.ext == L".mp3")
        {
            std::string tag;
            build_id3v23(song.name, song.artist, album,
                         cover_data, cover_mime, tag);
            final_data.reserve(tag.size() + body.size());
            final_data = tag;
            final_data += body;
            result.cover_embedded = !cover_data.empty() && !cover_mime.empty();
        }
        else
        {
            final_data.swap(body);
            result.cover_embedded = false;
        }

        // 9. 使用最终扩展名保存文件（先写 .part，再原子重命名）
        std::wstring safe_name = safe_filename(song.artist + L" - " + song.name);
        std::wstring file_path = clean_dir;
        if (!file_path.empty() && file_path.back() != L'\\' && file_path.back() != L'/')
            file_path += L'\\';
        file_path += safe_name + result.ext;

        std::wstring final_part = file_path + L".part";
        if (!write_file(final_part, final_data))
        {
            DeleteFileW(final_part.c_str());
            result.error = L"保存文件失败：" + file_path;
            return finish();
        }
        if (!MoveFileExW(final_part.c_str(), file_path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            DeleteFileW(final_part.c_str());
            result.error = L"保存文件失败：" + file_path;
            return finish();
        }

        result.file_path = file_path;
        result.bytes_written = (uint64_t)final_data.size();
        result.ok = true;
        return finish();
    }
}
