#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gdmusic
{
    struct SongInfo
    {
        std::string id;
        std::string source;
        std::string cover_id;
        std::string cover_url;
        std::wstring name;
        std::wstring artist;
        std::wstring album;
    };

    struct QualityOption
    {
        int br;
        const wchar_t* label;
    };

    struct MusicSourceOption
    {
        const char* id;
        const wchar_t* label;
        bool available;
        const wchar_t* availability_text;
    };

    extern const QualityOption kQualities[4];
    constexpr int kQualityCount = 4;
    extern const MusicSourceOption kMusicSources[10];
    constexpr int kMusicSourceCount = 10;
    extern const char* const MUSIC_SOURCE;

    std::string utf8_from_wide(const std::wstring& w);
    std::wstring utf8_to_wide(const std::string& s);

    struct SearchResult
    {
        bool ok = false;
        std::wstring error;
        std::vector<SongInfo> songs;
    };

    SearchResult search_songs(const std::string& keyword,
                              const std::string& source = std::string());

    struct SongUrlResult
    {
        bool ok = false;
        std::wstring error;
        std::string url;
        std::string size;
        std::string br;
    };

    SongUrlResult get_song_url(const std::string& song_id, int br,
                               const std::string& source = std::string());

    struct DownloadResult
    {
        bool ok = false;
        std::wstring error;
        std::wstring file_path;
        std::wstring url;
        std::string file_size;
        std::string actual_br;
        std::wstring ext;
        bool is_lossless = false;
        bool lossless_fallback = false;
        bool cover_attempted = false;
        bool cover_embedded = false;
        bool transcoded = false;
        std::wstring cover_error;
        std::wstring source_ext;
        std::wstring format_warning;
        uint64_t bytes_written = 0;
    };

    using HttpProgressCallback =
        std::function<bool(uint64_t received, uint64_t total, bool total_known)>;

    struct DownloadCallbacks
    {
        std::function<void(const DownloadResult&)> on_link_ready;
        std::function<void(const DownloadResult&)> on_format_ready;
        HttpProgressCallback on_progress;
    };

    bool http_get(const std::string& url,
                  std::string& out,
                  const HttpProgressCallback& on_progress = HttpProgressCallback(),
                  std::wstring* error = nullptr);

    std::wstring detect_audio_ext(const std::string& url, int br, bool& out_lossless);
    std::wstring safe_filename(const std::wstring& name);

    struct PlaylistResult
    {
        bool ok = false;
        std::wstring error;
        std::wstring name;
        std::vector<SongInfo> songs;
        size_t total_count = 0;
        bool truncated = false;
    };

    std::string parse_netease_playlist_id(const std::wstring& input);
    PlaylistResult import_netease_playlist(const std::string& playlist_id);

    bool download_song(const SongInfo& song,
                       int br,
                       const std::wstring& save_dir,
                       const DownloadCallbacks& callbacks = DownloadCallbacks(),
                       DownloadResult* out_result = nullptr);
}
