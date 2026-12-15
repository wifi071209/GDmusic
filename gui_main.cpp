// GDmusic 原生 Win32 GUI 版
// 注意：本文件为 GBK/ANSI（代码页 936）编码且不带 BOM，请勿添加 /utf-8 编译。

#define _CRT_SECURE_NO_WARNINGS
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "music_core.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winhttp.lib")

namespace
{
    const int IDI_APP_ICON = 101;

    const int IDC_EDIT_KEYWORD  = 1001;
    const int IDC_BTN_SEARCH    = 1002;
    const int IDC_LIST_SONGS    = 1003;
    const int IDC_LABEL_QUALITY = 1004;
    const int IDC_COMBO_QUALITY = 1005;
    const int IDC_BTN_DOWNLOAD  = 1006;
    const int IDC_BTN_OPEN      = 1007;
    const int IDC_PROGRESS      = 1008;
    const int IDC_STATUS        = 1009;
    const int IDC_LOG           = 1010;
    const int IDC_EDIT_PLAYLIST = 1011;
    const int IDC_BTN_IMPORT    = 1012;
    const int IDC_BTN_DOWNLOAD_ALL = 1013;

    const UINT WM_APP_SEARCH_DONE = WM_APP + 1;
    const UINT WM_APP_DOWNLOAD_PROGRESS = WM_APP + 2;
    const UINT WM_APP_DOWNLOAD_DONE = WM_APP + 3;
    const UINT WM_APP_PLAYLIST_DONE = WM_APP + 4;

    struct DownloadProgressInfo
    {
        int current_index = 0;
        int total_count = 0;
        int file_permille = -1;
        int overall_permille = -1;
        bool linking = false;
        std::wstring song_name;
    };

    struct BatchDownloadResult
    {
        std::vector<gdmusic::SongInfo> songs;
        std::vector<gdmusic::DownloadResult> results;
    };

    HWND g_hwnd = nullptr;
    HWND g_hLabelKeyword = nullptr;
    HWND g_hEdit = nullptr;
    HWND g_hBtnSearch = nullptr;
    HWND g_hLabelPlaylist = nullptr;
    HWND g_hPlaylistEdit = nullptr;
    HWND g_hBtnImport = nullptr;
    HWND g_hList = nullptr;
    HWND g_hLabelQuality = nullptr;
    HWND g_hQuality = nullptr;
    HWND g_hBtnDownload = nullptr;
    HWND g_hBtnDownloadAll = nullptr;
    HWND g_hBtnOpen = nullptr;
    HWND g_hProgress = nullptr;
    HWND g_hStatus = nullptr;
    HWND g_hLog = nullptr;

    HFONT g_uiFont = nullptr;
    UINT g_dpi = 96;

    std::vector<gdmusic::SongInfo> g_songs;
    std::wstring g_logText;
    bool g_busy = false;

    std::thread g_worker;
    std::shared_ptr<std::atomic<bool>> g_currentCancel;

    int Scale(int value)
    {
        return MulDiv(value, (int)g_dpi, 96);
    }

    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    using GetDpiForSystemFn = UINT(WINAPI*)();
    using SystemParametersInfoForDpiFn = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT);

    UINT QueryDpiForWindow(HWND hwnd)
    {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            user32 ? GetProcAddress(user32, "GetDpiForWindow") : nullptr);
        if (fn)
        {
            UINT dpi = fn(hwnd);
            if (dpi != 0) return dpi;
        }
        return 96;
    }

    UINT QuerySystemDpi()
    {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto fn = reinterpret_cast<GetDpiForSystemFn>(
            user32 ? GetProcAddress(user32, "GetDpiForSystem") : nullptr);
        if (fn)
        {
            UINT dpi = fn();
            if (dpi != 0) return dpi;
        }
        return 96;
    }

    HFONT CreateUiFont(UINT dpi)
    {
        NONCLIENTMETRICSW ncm = {};
        ncm.cbSize = sizeof(ncm);

        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        auto for_dpi = reinterpret_cast<SystemParametersInfoForDpiFn>(
            user32 ? GetProcAddress(user32, "SystemParametersInfoForDpi") : nullptr);

        BOOL ok = FALSE;
        if (for_dpi)
            ok = for_dpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi);

        if (!ok)
        {
            ok = SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
            if (ok)
            {
                UINT system_dpi = QuerySystemDpi();
                if (system_dpi != dpi)
                    ncm.lfMessageFont.lfHeight = MulDiv(ncm.lfMessageFont.lfHeight,
                                                        (int)dpi, (int)system_dpi);
            }
        }

        if (!ok)
        {
            ncm.lfMessageFont.lfHeight = -MulDiv(9, (int)dpi, 72);
            wcscpy_s(ncm.lfMessageFont.lfFaceName, L"Segoe UI");
        }
        return CreateFontIndirectW(&ncm.lfMessageFont);
    }

    void ApplyUiFont()
    {
        HFONT new_font = CreateUiFont(g_dpi);
        if (!new_font) return;

        HWND controls[] =
        {
            g_hLabelKeyword, g_hEdit, g_hBtnSearch,
            g_hLabelPlaylist, g_hPlaylistEdit, g_hBtnImport,
            g_hList, g_hLabelQuality, g_hQuality,
            g_hBtnDownload, g_hBtnDownloadAll, g_hBtnOpen,
            g_hStatus, g_hLog
        };
        for (HWND control : controls)
        {
            if (control)
                SendMessageW(control, WM_SETFONT, (WPARAM)new_font, TRUE);
        }

        HFONT old_font = g_uiFont;
        g_uiFont = new_font;
        if (old_font) DeleteObject(old_font);
    }

    void SetStatus(const std::wstring& text)
    {
        if (g_hStatus)
            SetWindowTextW(g_hStatus, text.c_str());
    }

    void AppendLog(const std::wstring& text)
    {
        if (!g_hLog) return;

        SYSTEMTIME st = {};
        GetLocalTime(&st);
        wchar_t prefix[32];
        swprintf(prefix, 32, L"[%02u:%02u:%02u] ",
                 (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);

        g_logText += prefix;
        g_logText += text;
        g_logText += L"\r\n";
        SetWindowTextW(g_hLog, g_logText.c_str());

        int len = GetWindowTextLengthW(g_hLog);
        SendMessageW(g_hLog, EM_SETSEL, (WPARAM)len, (LPARAM)len);
        SendMessageW(g_hLog, EM_SCROLLCARET, 0, 0);
    }

    void ApplyProgressMarquee(bool enabled)
    {
        if (!g_hProgress) return;

        LONG_PTR style = GetWindowLongPtrW(g_hProgress, GWL_STYLE);
        bool has_marquee = (style & PBS_MARQUEE) != 0;

        if (enabled)
        {
            if (!has_marquee)
            {
                SetWindowLongPtrW(g_hProgress, GWL_STYLE, style | PBS_MARQUEE);
                SetWindowPos(g_hProgress, nullptr, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                             SWP_NOACTIVATE | SWP_FRAMECHANGED);
                InvalidateRect(g_hProgress, nullptr, TRUE);
                SendMessageW(g_hProgress, PBM_SETMARQUEE, TRUE, 30);
            }
        }
        else if (has_marquee)
        {
            SendMessageW(g_hProgress, PBM_SETMARQUEE, FALSE, 0);
            SetWindowLongPtrW(g_hProgress, GWL_STYLE, style & ~(LONG_PTR)PBS_MARQUEE);
            SetWindowPos(g_hProgress, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                         SWP_NOACTIVATE | SWP_FRAMECHANGED);
            InvalidateRect(g_hProgress, nullptr, TRUE);
        }
    }

    void SetMarquee(bool enabled, bool reset_position = true)
    {
        ApplyProgressMarquee(enabled);
        if (!enabled && reset_position && g_hProgress)
            SendMessageW(g_hProgress, PBM_SETPOS, 0, 0);
    }

    void SetBusy(bool busy)
    {
        g_busy = busy;
        BOOL enabled = busy ? FALSE : TRUE;
        EnableWindow(g_hEdit, enabled);
        EnableWindow(g_hBtnSearch, enabled);
        EnableWindow(g_hPlaylistEdit, enabled);
        EnableWindow(g_hBtnImport, enabled);
        EnableWindow(g_hList, enabled);
        EnableWindow(g_hQuality, enabled);
        EnableWindow(g_hBtnDownload, enabled);
        EnableWindow(g_hBtnDownloadAll, enabled);
    }

    void ShowError(const std::wstring& message)
    {
        MessageBoxW(g_hwnd, message.c_str(), L"GDmusic", MB_OK | MB_ICONERROR);
    }

    std::wstring TrimWhitespace(const std::wstring& text)
    {
        size_t start = 0;
        size_t end = text.size();
        while (start < end && iswspace(text[start])) ++start;
        while (end > start && iswspace(text[end - 1])) --end;
        return text.substr(start, end - start);
    }

    std::wstring GetExecutableDir()
    {
        std::wstring path(MAX_PATH, L'\0');
        DWORD length = GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size());
        while (length == path.size())
        {
            path.resize(path.size() * 2);
            length = GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size());
        }
        if (length == 0) return L".";

        path.resize(length);
        size_t slash = path.find_last_of(L"\\/");
        if (slash == std::wstring::npos) return L".";
        return path.substr(0, slash);
    }

    std::wstring GetMusicDir()
    {
        std::wstring dir = GetExecutableDir();
        if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/')
            dir += L'\\';
        dir += L"音乐";
        return dir;
    }

    void StopWorkerForClose()
    {
        if (g_currentCancel)
            g_currentCancel->store(true);

        if (!g_worker.joinable()) return;
        if (WaitForSingleObject(g_worker.native_handle(), 1500) == WAIT_OBJECT_0)
            g_worker.join();
        else
            g_worker.detach();
    }
}
namespace
{
    bool CreateControls(HWND hwnd)
    {
        HINSTANCE instance = GetModuleHandleW(nullptr);

        g_hLabelKeyword = CreateWindowExW(
            0, L"STATIC", L"关键词：",
            WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
            0, 0, 0, 0, hwnd, nullptr, instance, nullptr);

        g_hEdit = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_EDIT_KEYWORD, instance, nullptr);
        if (g_hEdit)
            SendMessageW(g_hEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"输入歌曲名或歌手");

        g_hBtnSearch = CreateWindowExW(
            0, L"BUTTON", L"搜索",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_SEARCH, instance, nullptr);

        g_hLabelPlaylist = CreateWindowExW(
            0, L"STATIC", L"歌单：",
            WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
            0, 0, 0, 0, hwnd, nullptr, instance, nullptr);

        g_hPlaylistEdit = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_EDIT_PLAYLIST, instance, nullptr);
        if (g_hPlaylistEdit)
            SendMessageW(g_hPlaylistEdit, EM_SETCUEBANNER, TRUE,
                         (LPARAM)L"粘贴网易云歌单链接或歌单 ID");

        g_hBtnImport = CreateWindowExW(
            0, L"BUTTON", L"导入歌单",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_IMPORT, instance, nullptr);

        g_hList = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT |
            LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_LIST_SONGS, instance, nullptr);

        if (g_hList)
        {
            ListView_SetExtendedListViewStyle(
                g_hList,
                LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

            const wchar_t* titles[] = { L"序号", L"歌曲名", L"歌手", L"专辑" };
            int widths[] = { 58, 320, 190, 320 };
            for (int i = 0; i < 4; ++i)
            {
                LVCOLUMNW col = {};
                col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
                col.fmt = LVCFMT_LEFT;
                col.cx = Scale(widths[i]);
                col.iSubItem = i;
                col.pszText = const_cast<LPWSTR>(titles[i]);
                ListView_InsertColumn(g_hList, i, &col);
            }
        }

        g_hLabelQuality = CreateWindowExW(
            0, L"STATIC", L"音质：",
            WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_LABEL_QUALITY, instance, nullptr);

        g_hQuality = CreateWindowExW(
            0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_COMBO_QUALITY, instance, nullptr);
        if (g_hQuality)
        {
            for (int i = 0; i < gdmusic::kQualityCount; ++i)
                SendMessageW(g_hQuality, CB_ADDSTRING, 0, (LPARAM)gdmusic::kQualities[i].label);
            SendMessageW(g_hQuality, CB_SETCURSEL, 2, 0);
        }

        g_hBtnDownload = CreateWindowExW(
            0, L"BUTTON", L"下载选中歌曲",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_DOWNLOAD, instance, nullptr);

        g_hBtnDownloadAll = CreateWindowExW(
            0, L"BUTTON", L"下载全部",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_DOWNLOAD_ALL, instance, nullptr);

        g_hBtnOpen = CreateWindowExW(
            0, L"BUTTON", L"打开音乐文件夹",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_OPEN, instance, nullptr);

        g_hProgress = CreateWindowExW(
            0, PROGRESS_CLASSW, nullptr,
            WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_PROGRESS, instance, nullptr);
        if (g_hProgress)
            SendMessageW(g_hProgress, PBM_SETRANGE32, 0, 1000);

        g_hStatus = CreateWindowExW(
            0, L"STATIC", L"就绪",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_STATUS, instance, nullptr);

        g_hLog = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_READONLY,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_LOG, instance, nullptr);

        return g_hLabelKeyword && g_hEdit && g_hBtnSearch &&
               g_hLabelPlaylist && g_hPlaylistEdit && g_hBtnImport &&
               g_hList && g_hLabelQuality && g_hQuality &&
               g_hBtnDownload && g_hBtnDownloadAll && g_hBtnOpen &&
               g_hProgress && g_hStatus && g_hLog;
    }

    void UpdateListColumns(int list_width)
    {
        if (!g_hList) return;

        int index_width = Scale(58);
        int usable = std::max(Scale(180), list_width - index_width - Scale(20));
        int name_width = usable * 42 / 100;
        int artist_width = usable * 25 / 100;
        int album_width = usable - name_width - artist_width;

        ListView_SetColumnWidth(g_hList, 0, index_width);
        ListView_SetColumnWidth(g_hList, 1, name_width);
        ListView_SetColumnWidth(g_hList, 2, artist_width);
        ListView_SetColumnWidth(g_hList, 3, album_width);
    }

    void LayoutControls(int width, int height)
    {
        if (!g_hwnd || !g_hList) return;
        if (width <= 0 || height <= 0) return;

        int margin = Scale(12);
        int gap = Scale(8);
        int row_height = Scale(28);
        int top_y = margin;

        // 顶部第一行：关键词 + 搜索
        int keyword_label_width = Scale(58);
        int search_button_width = Scale(84);
        MoveWindow(g_hLabelKeyword, margin, top_y, keyword_label_width, row_height, TRUE);

        int edit_x = margin + keyword_label_width + gap;
        int edit_width = std::max(Scale(120),
                                  width - edit_x - search_button_width - gap - margin);
        MoveWindow(g_hEdit, edit_x, top_y, edit_width, row_height, TRUE);
        MoveWindow(g_hBtnSearch, width - margin - search_button_width, top_y,
                   search_button_width, row_height, TRUE);

        // 顶部第二行：网易云歌单链接/ID + 导入
        int playlist_y = top_y + row_height + gap;
        int playlist_label_width = Scale(58);
        int import_button_width = Scale(100);
        MoveWindow(g_hLabelPlaylist, margin, playlist_y,
                   playlist_label_width, row_height, TRUE);

        int playlist_edit_x = margin + playlist_label_width + gap;
        int playlist_edit_width = std::max(
            Scale(120),
            width - playlist_edit_x - import_button_width - gap - margin);
        MoveWindow(g_hPlaylistEdit, playlist_edit_x, playlist_y,
                   playlist_edit_width, row_height, TRUE);
        MoveWindow(g_hBtnImport, width - margin - import_button_width, playlist_y,
                   import_button_width, row_height, TRUE);

        // 底部区域从下往上排：日志 -> 状态 -> 进度 -> 音质/按钮
        int log_height = std::max(Scale(90), std::min(Scale(170), height / 4));
        int log_y = height - margin - log_height;
        int status_height = Scale(22);
        int status_y = log_y - Scale(4) - status_height;
        int progress_height = Scale(18);
        int progress_y = status_y - Scale(4) - progress_height;
        int control_height = Scale(30);
        int control_y = progress_y - gap - control_height;

        int list_y = playlist_y + row_height + gap;
        int list_height = std::max(Scale(80), control_y - gap - list_y);
        int content_width = width - 2 * margin;
        MoveWindow(g_hList, margin, list_y, content_width, list_height, TRUE);
        UpdateListColumns(content_width);

        // 音质选择与操作按钮
        int quality_label_width = Scale(50);
        int combo_width = Scale(190);
        int download_width = Scale(140);
        int download_all_width = Scale(96);
        int open_width = Scale(136);
        int x = margin;

        MoveWindow(g_hLabelQuality, x, control_y,
                   quality_label_width, control_height, TRUE);
        x += quality_label_width + gap;

        // 下拉框高度包含下拉列表高度，不能只设置成按钮高度
        MoveWindow(g_hQuality, x, control_y, combo_width, Scale(200), TRUE);
        x += combo_width + gap;

        MoveWindow(g_hBtnDownload, x, control_y,
                   download_width, control_height, TRUE);
        x += download_width + gap;

        MoveWindow(g_hBtnDownloadAll, x, control_y,
                   download_all_width, control_height, TRUE);
        x += download_all_width + gap;

        int remaining = std::max(Scale(96), width - margin - x);
        MoveWindow(g_hBtnOpen, x, control_y,
                   std::min(open_width, remaining), control_height, TRUE);

        MoveWindow(g_hProgress, margin, progress_y, content_width, progress_height, TRUE);
        MoveWindow(g_hStatus, margin, status_y, content_width, status_height, TRUE);
        MoveWindow(g_hLog, margin, log_y, content_width, log_height, TRUE);
    }

    void PopulateList()
    {
        ListView_DeleteAllItems(g_hList);
        for (size_t i = 0; i < g_songs.size(); ++i)
        {
            wchar_t number[16];
            swprintf(number, 16, L"%d", (int)(i + 1));

            LVITEMW item = {};
            item.mask = LVIF_TEXT;
            item.iItem = (int)i;
            item.pszText = number;
            int row = ListView_InsertItem(g_hList, &item);
            if (row < 0) continue;

            ListView_SetItemText(g_hList, row, 1,
                                 const_cast<LPWSTR>(g_songs[i].name.c_str()));
            ListView_SetItemText(g_hList, row, 2,
                                 const_cast<LPWSTR>(g_songs[i].artist.c_str()));
            ListView_SetItemText(g_hList, row, 3,
                                 const_cast<LPWSTR>(g_songs[i].album.c_str()));
        }

        if (!g_songs.empty())
        {
            ListView_SetItemState(g_hList, 0,
                                  LVIS_SELECTED | LVIS_FOCUSED,
                                  LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(g_hList, 0, FALSE);
        }
    }
}
namespace
{
    void StartSearch()
    {
        if (g_busy) return;

        wchar_t buffer[1024] = {};
        GetWindowTextW(g_hEdit, buffer, 1024);
        std::wstring keyword = TrimWhitespace(buffer);

        if (keyword.empty())
        {
            AppendLog(L"错误: 请输入歌曲关键词。");
            ShowError(L"请输入歌曲关键词。");
            SetFocus(g_hEdit);
            return;
        }

        if (g_worker.joinable())
            g_worker.join();

        g_songs.clear();
        ListView_DeleteAllItems(g_hList);

        SetBusy(true);
        SetMarquee(true);
        SetStatus(L"正在搜索...");
        AppendLog(L"正在搜索: " + keyword);

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        g_currentCancel = cancel;
        HWND hwnd = g_hwnd;

        try
        {
            g_worker = std::thread([hwnd, keyword, cancel]()
            {
                gdmusic::SearchResult result;
                if (!cancel->load())
                    result = gdmusic::search_songs(gdmusic::utf8_from_wide(keyword));

                if (cancel->load()) return;

                auto* payload = new gdmusic::SearchResult(std::move(result));
                if (!PostMessageW(hwnd, WM_APP_SEARCH_DONE, 0,
                                  reinterpret_cast<LPARAM>(payload)))
                    delete payload;
            });
        }
        catch (...)
        {
            g_currentCancel.reset();
            SetMarquee(false);
            SetBusy(false);
            SetStatus(L"搜索失败");
            AppendLog(L"错误: 无法启动搜索线程。");
            ShowError(L"无法启动搜索线程。");
        }
    }

    void StartPlaylistImport()
    {
        if (g_busy) return;

        wchar_t buffer[1024] = {};
        GetWindowTextW(g_hPlaylistEdit, buffer, 1024);
        std::wstring input = TrimWhitespace(buffer);
        if (input.empty())
        {
            AppendLog(L"错误: 请输入网易云歌单链接或歌单 ID。");
            ShowError(L"请输入网易云歌单链接或歌单 ID。");
            SetFocus(g_hPlaylistEdit);
            return;
        }

        std::string playlist_id = gdmusic::parse_netease_playlist_id(input);
        if (playlist_id.empty())
        {
            AppendLog(L"错误: 无法识别歌单 ID。");
            ShowError(L"无法识别歌单 ID，请粘贴网易云歌单链接或数字 ID。");
            SetFocus(g_hPlaylistEdit);
            return;
        }

        if (g_worker.joinable())
            g_worker.join();

        g_songs.clear();
        ListView_DeleteAllItems(g_hList);

        SetBusy(true);
        SetMarquee(true);
        SetStatus(L"正在导入网易云歌单...");
        AppendLog(L"正在导入网易云歌单: " + input);

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        g_currentCancel = cancel;
        HWND hwnd = g_hwnd;

        try
        {
            g_worker = std::thread([hwnd, playlist_id, cancel]()
            {
                gdmusic::PlaylistResult result;
                if (!cancel->load())
                    result = gdmusic::import_netease_playlist(playlist_id);

                if (cancel->load()) return;

                auto* payload = new gdmusic::PlaylistResult(std::move(result));
                if (!PostMessageW(hwnd, WM_APP_PLAYLIST_DONE, 0,
                                  reinterpret_cast<LPARAM>(payload)))
                    delete payload;
            });
        }
        catch (...)
        {
            g_currentCancel.reset();
            SetMarquee(false);
            SetBusy(false);
            SetStatus(L"导入歌单失败");
            AppendLog(L"错误: 无法启动歌单导入线程。");
            ShowError(L"无法启动歌单导入线程。");
        }
    }

    static void PostDownloadProgress(HWND hwnd,
                                     int current_index,
                                     int total_count,
                                     const std::wstring& song_name,
                                     bool linking,
                                     int file_permille,
                                     int overall_permille)
    {
        auto* info = new DownloadProgressInfo();
        info->current_index = current_index;
        info->total_count = total_count;
        info->song_name = song_name;
        info->linking = linking;
        info->file_permille = file_permille;
        info->overall_permille = overall_permille;
        if (!PostMessageW(hwnd, WM_APP_DOWNLOAD_PROGRESS, 0,
                          reinterpret_cast<LPARAM>(info)))
        {
            delete info;
        }
    }

    void StartDownload(bool download_all)
    {
        if (g_busy) return;

        std::vector<gdmusic::SongInfo> jobs;
        if (download_all)
        {
            if (g_songs.empty())
            {
                AppendLog(L"错误: 当前列表为空，无法批量下载。");
                ShowError(L"当前列表为空，请先搜索或导入歌单。");
                return;
            }
            jobs = g_songs;
        }
        else
        {
            int selected = -1;
            while ((selected = ListView_GetNextItem(g_hList, selected, LVNI_SELECTED)) >= 0)
            {
                if (selected < (int)g_songs.size())
                    jobs.push_back(g_songs[(size_t)selected]);
            }
            if (jobs.empty())
            {
                AppendLog(L"错误: 请先在列表中选择一首或多首歌曲。");
                ShowError(L"请先选择要下载的歌曲。");
                return;
            }
        }

        int quality_index = (int)SendMessageW(g_hQuality, CB_GETCURSEL, 0, 0);
        if (quality_index < 0 || quality_index >= gdmusic::kQualityCount)
            quality_index = 0;

        int br = gdmusic::kQualities[quality_index].br;
        std::wstring quality_label = gdmusic::kQualities[quality_index].label;
        std::wstring music_dir = GetMusicDir();

        if (g_worker.joinable())
            g_worker.join();

        SetBusy(true);
        SetMarquee(true);
        if (jobs.size() == 1)
        {
            SetStatus(L"正在获取下载链接...");
            AppendLog(L"开始下载: " + jobs[0].name + L" - " + jobs[0].artist
                      + L" (" + quality_label + L")");
        }
        else
        {
            SetStatus(L"正在准备批量下载 (" + std::to_wstring(jobs.size()) + L" 首)...");
            AppendLog(L"开始批量下载: 共 " + std::to_wstring(jobs.size())
                      + L" 首 (" + quality_label + L")");
        }

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        g_currentCancel = cancel;
        HWND hwnd = g_hwnd;

        try
        {
            g_worker = std::thread([hwnd, jobs = std::move(jobs), br, music_dir, cancel]() mutable
            {
                BatchDownloadResult batch;
                batch.songs = std::move(jobs);
                int total = (int)batch.songs.size();

                for (int i = 0; i < total; ++i)
                {
                    if (cancel->load()) break;

                    const gdmusic::SongInfo& song = batch.songs[(size_t)i];
                    PostDownloadProgress(hwnd, i + 1, total, song.name, true, -1, -1);

                    uint64_t last_bucket = (uint64_t)-1;
                    ULONGLONG last_post = 0;
                    gdmusic::DownloadCallbacks callbacks;

                    callbacks.on_progress =
                        [hwnd, cancel, i, total, song_name = song.name,
                         last_bucket, last_post](
                            uint64_t received, uint64_t total_bytes,
                            bool total_known) mutable -> bool
                    {
                        if (cancel->load()) return false;
                        ULONGLONG now = GetTickCount64();

                        int file_permille = -1;
                        int overall_permille = -1;
                        bool should_post = false;

                        if (!total_known || total_bytes == 0)
                        {
                            should_post = (last_post == 0 || now - last_post >= 120);
                        }
                        else
                        {
                            uint64_t bucket64 = received >= total_bytes
                                ? 1000
                                : (received * 1000 / total_bytes);
                            uint64_t file_bucket = bucket64 > 1000 ? 1000 : bucket64;
                            file_permille = (int)file_bucket;
                            overall_permille = (int)(((uint64_t)i * 1000 + file_bucket)
                                                     / (uint64_t)total);
                            should_post = last_bucket == (uint64_t)-1 ||
                                          file_bucket >= last_bucket + 4 ||
                                          file_bucket == 1000 ||
                                          now - last_post >= 150;
                            if (should_post) last_bucket = file_bucket;
                        }

                        if (should_post)
                        {
                            PostDownloadProgress(hwnd, i + 1, total, song_name, false,
                                                 file_permille, overall_permille);
                            last_post = now;
                        }
                        return !cancel->load();
                    };

                    gdmusic::DownloadResult result;
                    gdmusic::download_song(song, br, music_dir, callbacks, &result);
                    batch.results.push_back(std::move(result));
                    if (cancel->load()) break;
                }

                if (cancel->load()) return;

                auto* payload = new BatchDownloadResult(std::move(batch));
                if (!PostMessageW(hwnd, WM_APP_DOWNLOAD_DONE, 0,
                                  reinterpret_cast<LPARAM>(payload)))
                    delete payload;
            });
        }
        catch (...)
        {
            g_currentCancel.reset();
            SetMarquee(false);
            SetBusy(false);
            SetStatus(L"下载失败");
            AppendLog(L"错误: 无法启动下载线程。");
            ShowError(L"无法启动下载线程。");
        }
    }

    void OpenMusicFolder()
    {
        std::wstring dir = GetMusicDir();
        if (!CreateDirectoryW(dir.c_str(), nullptr))
        {
            DWORD err = GetLastError();
            if (err != ERROR_ALREADY_EXISTS)
            {
                std::wstring message = L"无法创建音乐文件夹: " + dir;
                AppendLog(L"错误: " + message);
                ShowError(message);
                return;
            }
        }

        HINSTANCE result = ShellExecuteW(g_hwnd, L"open", dir.c_str(),
                                         nullptr, nullptr, SW_SHOWNORMAL);
        if ((INT_PTR)result <= 32)
        {
            wchar_t buf[64];
            swprintf(buf, 64, L"%lld", (long long)(INT_PTR)result);
            std::wstring message = L"无法打开音乐文件夹 (代码 ";
            message += buf;
            message += L")";
            AppendLog(L"错误: " + message);
            ShowError(message);
        }
    }
}
namespace
{
    void HandleSearchDone(gdmusic::SearchResult* result)
    {
        if (g_worker.joinable())
            g_worker.join();
        g_currentCancel.reset();

        SetMarquee(false);
        SetBusy(false);
        SendMessageW(g_hProgress, PBM_SETPOS, 0, 0);

        if (result->ok)
        {
            g_songs = std::move(result->songs);
            PopulateList();

            std::wstring message = L"搜索完成，共找到 "
                                 + std::to_wstring(g_songs.size()) + L" 首歌曲。";
            SetStatus(message);
            AppendLog(message);
        }
        else
        {
            g_songs.clear();
            ListView_DeleteAllItems(g_hList);

            std::wstring error = result->error.empty() ? L"搜索失败" : result->error;
            SetStatus(L"搜索失败");
            AppendLog(L"搜索失败: " + error);
            ShowError(error);
        }

        delete result;
    }

    void HandlePlaylistDone(gdmusic::PlaylistResult* result)
    {
        if (g_worker.joinable())
            g_worker.join();
        g_currentCancel.reset();

        SetMarquee(false);
        SetBusy(false);
        SendMessageW(g_hProgress, PBM_SETPOS, 0, 0);

        if (result->ok)
        {
            g_songs = std::move(result->songs);
            PopulateList();

            std::wstring playlist_name = result->name.empty()
                ? L"网易云歌单"
                : result->name;
            std::wstring message = L"已导入歌单: " + playlist_name + L"，共 "
                                 + std::to_wstring(g_songs.size()) + L" 首歌曲。";
            SetStatus(message);
            AppendLog(message);

            if (result->truncated && result->total_count > g_songs.size())
            {
                std::wstring warning = L"提示: 歌单共 "
                                     + std::to_wstring(result->total_count)
                                     + L" 首，当前仅导入前 "
                                     + std::to_wstring(g_songs.size()) + L" 首。";
                AppendLog(warning);
            }
        }
        else
        {
            g_songs.clear();
            ListView_DeleteAllItems(g_hList);

            std::wstring error = result->error.empty() ? L"导入歌单失败" : result->error;
            SetStatus(L"导入歌单失败");
            AppendLog(L"导入歌单失败: " + error);
            ShowError(error);
        }

        delete result;
    }

    static void AppendDownloadResultLog(const gdmusic::SongInfo& song,
                                        const gdmusic::DownloadResult& result,
                                        bool single)
    {
        if (!result.ok) return;

        if (single)
        {
            AppendLog(L"下载完成，已保存到: " + result.file_path);
        }
        else
        {
            AppendLog(L"下载完成: " + song.name + L" - " + song.artist);
            AppendLog(L"已保存到: " + result.file_path);
        }

        if (result.bytes_written > 0)
        {
            double mb = (double)result.bytes_written / 1024.0 / 1024.0;
            wchar_t size_buf[64];
            swprintf(size_buf, 64, L"%.2f MB", mb);
            AppendLog(L"文件大小: " + std::wstring(size_buf));
        }

        if (!result.actual_br.empty())
        {
            AppendLog(L"实际音质: " + gdmusic::utf8_to_wide(result.actual_br)
                      + L" kbps");
        }

        if (result.lossless_fallback)
        {
            AppendLog(L"提示: 请求无损音质，但上游未提供无损资源，已回退为 MP3 保存。");
        }

        if (result.is_lossless)
        {
            if (result.ext == L".flac")
                AppendLog(L"实际格式: FLAC，已写入 Vorbis Comment 标签。");
            else
                AppendLog(L"实际格式: 无损音频，未写入 ID3 标签。");
        }
        else
        {
            AppendLog(L"实际格式: MP3，已写入 ID3v2.3 标签。");
        }

        if (result.cover_embedded)
        {
            AppendLog(L"已嵌入专辑封面。");
        }
        else if (result.cover_attempted)
        {
            std::wstring cover_message = L"未能嵌入专辑封面";
            if (!result.cover_error.empty())
                cover_message += L"：" + result.cover_error;
            AppendLog(cover_message);
        }
    }

    void HandleDownloadProgress(DownloadProgressInfo* info)
    {
        if (!info) return;
        bool single = info->total_count <= 1;

        if (info->linking)
        {
            if (single)
            {
                ApplyProgressMarquee(true);
                SetStatus(L"正在获取下载链接...");
            }
            else
            {
                ApplyProgressMarquee(false);
                int base_pos = (int)(((uint64_t)(info->current_index - 1) * 1000)
                                     / (uint64_t)info->total_count);
                SendMessageW(g_hProgress, PBM_SETPOS, (WPARAM)base_pos, 0);
                SetStatus(L"正在获取第 " + std::to_wstring(info->current_index)
                          + L"/" + std::to_wstring(info->total_count)
                          + L" 首下载链接: " + info->song_name);
            }
        }
        else if (info->overall_permille < 0)
        {
            ApplyProgressMarquee(true);
            if (single)
            {
                SetStatus(L"正在下载歌曲: " + info->song_name);
            }
            else
            {
                SetStatus(L"正在下载第 " + std::to_wstring(info->current_index)
                          + L"/" + std::to_wstring(info->total_count)
                          + L" 首: " + info->song_name);
            }
        }
        else
        {
            ApplyProgressMarquee(false);
            int position = info->overall_permille;
            if (position < 0) position = 0;
            if (position > 1000) position = 1000;
            SendMessageW(g_hProgress, PBM_SETPOS, (WPARAM)position, 0);

            int percent = info->file_permille < 0 ? 0 : info->file_permille / 10;
            if (single)
            {
                SetStatus(L"正在下载歌曲: " + info->song_name + L" ("
                          + std::to_wstring(percent) + L"%)");
            }
            else
            {
                SetStatus(L"正在下载 " + std::to_wstring(info->current_index)
                          + L"/" + std::to_wstring(info->total_count)
                          + L": " + info->song_name + L" ("
                          + std::to_wstring(percent) + L"%)");
            }
        }

        delete info;
    }

    void HandleDownloadDone(BatchDownloadResult* batch)
    {
        if (g_worker.joinable())
            g_worker.join();
        g_currentCancel.reset();

        SetMarquee(false);
        SetBusy(false);

        int success = 0;
        int failed = 0;
        const bool single = batch->songs.size() == 1;
        const size_t count = std::min(batch->songs.size(), batch->results.size());

        for (size_t i = 0; i < count; ++i)
        {
            const gdmusic::SongInfo& song = batch->songs[i];
            const gdmusic::DownloadResult& result = batch->results[i];
            if (result.ok)
            {
                ++success;
                AppendDownloadResultLog(song, result, single);
            }
            else
            {
                ++failed;
                std::wstring error = result.error.empty() ? L"下载失败" : result.error;
                if (single)
                    AppendLog(L"下载失败: " + error);
                else
                    AppendLog(L"下载失败 (" + song.name + L"): " + error);
            }
        }

        if (!single)
        {
            if (failed == 0)
            {
                SendMessageW(g_hProgress, PBM_SETPOS, 1000, 0);
                std::wstring summary = L"批量下载完成: 成功 "
                                     + std::to_wstring(success) + L" 首。";
                SetStatus(summary);
                AppendLog(summary);
            }
            else
            {
                SendMessageW(g_hProgress, PBM_SETPOS,
                             success > 0 ? 1000 : 0, 0);
                std::wstring summary = L"批量下载完成: 成功 "
                                     + std::to_wstring(success) + L" 首，失败 "
                                     + std::to_wstring(failed) + L" 首。";
                SetStatus(summary);
                AppendLog(summary);
                ShowError(summary);
            }
        }
        else
        {
            if (success > 0)
            {
                SendMessageW(g_hProgress, PBM_SETPOS, 1000, 0);
                SetStatus(L"下载完成");
            }
            else
            {
                SendMessageW(g_hProgress, PBM_SETPOS, 0, 0);
                SetStatus(L"下载失败");
                std::wstring error = batch->results.empty() ||
                                     batch->results[0].error.empty()
                    ? L"下载失败"
                    : batch->results[0].error;
                ShowError(error);
            }
        }

        delete batch;
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        switch (message)
        {
        case WM_CREATE:
        {
            g_hwnd = hwnd;
            g_dpi = QueryDpiForWindow(hwnd);
            if (!CreateControls(hwnd))
                return -1;

            ApplyUiFont();
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            LayoutControls(rc.right, rc.bottom);
            AppendLog(L"GDmusic 已就绪。可搜索歌曲、导入网易云歌单，或批量下载。");
            return 0;
        }

        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED)
                LayoutControls(LOWORD(lparam), HIWORD(lparam));
            return 0;

        case WM_GETMINMAXINFO:
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize.x = Scale(800);
            info->ptMinTrackSize.y = Scale(580);
            return 0;
        }

        case WM_DPICHANGED:
        {
            g_dpi = HIWORD(wparam);
            const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(hwnd, nullptr,
                         suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            ApplyUiFont();
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            LayoutControls(rc.right, rc.bottom);
            return 0;
        }

        case WM_COMMAND:
            switch (LOWORD(wparam))
            {
            case IDC_BTN_SEARCH:
                if (HIWORD(wparam) == BN_CLICKED)
                    StartSearch();
                return 0;
            case IDC_BTN_IMPORT:
                if (HIWORD(wparam) == BN_CLICKED)
                    StartPlaylistImport();
                return 0;
            case IDC_BTN_DOWNLOAD:
                if (HIWORD(wparam) == BN_CLICKED)
                    StartDownload(false);
                return 0;
            case IDC_BTN_DOWNLOAD_ALL:
                if (HIWORD(wparam) == BN_CLICKED)
                    StartDownload(true);
                return 0;
            case IDC_BTN_OPEN:
                if (HIWORD(wparam) == BN_CLICKED)
                    OpenMusicFolder();
                return 0;
            default:
                break;
            }
            break;

        case WM_NOTIFY:
        {
            auto* header = reinterpret_cast<NMHDR*>(lparam);
            if (header->hwndFrom == g_hList && header->code == NM_DBLCLK)
            {
                StartDownload(false);
                return 0;
            }
            break;
        }

        case WM_APP_SEARCH_DONE:
            HandleSearchDone(reinterpret_cast<gdmusic::SearchResult*>(lparam));
            return 0;

        case WM_APP_PLAYLIST_DONE:
            HandlePlaylistDone(reinterpret_cast<gdmusic::PlaylistResult*>(lparam));
            return 0;

        case WM_APP_DOWNLOAD_PROGRESS:
            HandleDownloadProgress(reinterpret_cast<DownloadProgressInfo*>(lparam));
            return 0;

        case WM_APP_DOWNLOAD_DONE:
            HandleDownloadDone(reinterpret_cast<BatchDownloadResult*>(lparam));
            return 0;

        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lparam) == g_hStatus)
            {
                HDC hdc = reinterpret_cast<HDC>(wparam);
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
                return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
            }
            break;

        case WM_CLOSE:
            if (g_busy)
                SetStatus(L"正在取消操作并退出...");
            StopWorkerForClose();
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (g_worker.joinable())
                g_worker.detach();
            PostQuitMessage(0);
            return 0;

        case WM_NCDESTROY:
            if (g_uiFont)
            {
                DeleteObject(g_uiFont);
                g_uiFont = nullptr;
            }
            break;

        default:
            break;
        }

        return DefWindowProcW(hwnd, message, wparam, lparam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command)
{
    INITCOMMONCONTROLSEX controls = {};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&controls);

    const wchar_t* class_name = L"GDmusicMainWindowClass";
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hIcon = (HICON)LoadImageW(
        instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    if (!wc.hIcon)
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = (HICON)LoadImageW(
        instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!wc.hIconSm)
        wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = class_name;

    if (!RegisterClassExW(&wc))
        return 1;

    UINT system_dpi = QuerySystemDpi();
    RECT window_rect = { 0, 0, MulDiv(1000, (int)system_dpi, 96),
                         MulDiv(740, (int)system_dpi, 96) };
    AdjustWindowRectEx(&window_rect, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT);

    HWND hwnd = CreateWindowExW(
        WS_EX_CONTROLPARENT,
        class_name,
        L"GDmusic 音乐下载器",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        window_rect.right - window_rect.left,
        window_rect.bottom - window_rect.top,
        nullptr, nullptr, instance, nullptr);

    if (!hwnd)
        return 1;

    ShowWindow(hwnd, show_command);
    UpdateWindow(hwnd);
    SetFocus(g_hEdit);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        // 关键词框回车触发搜索，歌单框回车触发导入
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN)
        {
            HWND focus = GetFocus();
            if (focus == g_hEdit)
            {
                SendMessageW(g_hwnd, WM_COMMAND,
                             MAKEWPARAM(IDC_BTN_SEARCH, BN_CLICKED),
                             (LPARAM)g_hBtnSearch);
                continue;
            }
            if (focus == g_hPlaylistEdit)
            {
                SendMessageW(g_hwnd, WM_COMMAND,
                             MAKEWPARAM(IDC_BTN_IMPORT, BN_CLICKED),
                             (LPARAM)g_hBtnImport);
                continue;
            }
        }

        if (!IsDialogMessageW(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    return (int)msg.wParam;
}
