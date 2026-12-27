// GDmusic 原生 Win32 GUI 版（按 Apple Human Interface Guidelines Layout 重构）
// 注意：本文件为 GBK/ANSI（代码页 936）编码且不带 BOM，请勿添加 /utf-8 编译。

#define _CRT_SECURE_NO_WARNINGS
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <objidl.h>
#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace Gdiplus
{
    using std::min;
    using std::max;
}
#include <gdiplus.h>

#include "music_core.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "gdiplus.lib")

namespace
{
    // ===========================
    // 常量与控件 ID
    // ===========================
    const int IDI_APP_ICON = 101;

    const int IDC_EDIT_KEYWORD     = 1001;
    const int IDC_BTN_SEARCH       = 1002;
    const int IDC_LIST_SONGS       = 1003;
    const int IDC_COMBO_QUALITY    = 1005;
    const int IDC_BTN_DOWNLOAD     = 1006;
    const int IDC_BTN_OPEN         = 1007;
    const int IDC_PROGRESS         = 1008;
    const int IDC_LOG              = 1010;
    const int IDC_EDIT_PLAYLIST    = 1011;
    const int IDC_BTN_IMPORT       = 1012;
    const int IDC_BTN_DOWNLOAD_ALL = 1013;
    const int IDC_SOURCE_LIST      = 1015;
    const int IDC_BTN_RETRY        = 1017;
    const int IDC_BTN_TOGGLE_LOG   = 1018;
    const int IDC_BTN_CLEAR_LOG    = 1019;

    const UINT WM_APP_SEARCH_DONE       = WM_APP + 1;
    const UINT WM_APP_DOWNLOAD_PROGRESS = WM_APP + 2;
    const UINT WM_APP_DOWNLOAD_DONE     = WM_APP + 3;
    const UINT WM_APP_PLAYLIST_DONE     = WM_APP + 4;
    const UINT WM_APP_SOURCE_SELECTED   = WM_APP + 5;

    const UINT_PTR TIMER_PROGRESS_MARQUEE = 1;
    const UINT_PTR SUBCLASS_BUTTON_HOVER  = 101;

    // ===========================
    // Apple HIG 浅色视觉色板
    // ===========================
    namespace Palette
    {
        constexpr COLORREF kWindowBg       = RGB(255, 255, 255);
        constexpr COLORREF kSidebarBg      = RGB(245, 245, 247);
        constexpr COLORREF kToolbarBg      = RGB(251, 251, 253);
        constexpr COLORREF kFooterBg       = RGB(249, 249, 251);
        constexpr COLORREF kDrawerHeaderBg = RGB(248, 248, 250);
        constexpr COLORREF kLogBg          = RGB(252, 252, 254);

        constexpr COLORREF kDivider        = RGB(229, 229, 234);
        constexpr COLORREF kInputBg        = RGB(255, 255, 255);
        constexpr COLORREF kInputBgDisabled = RGB(244, 244, 246);
        constexpr COLORREF kInputBorder    = RGB(210, 210, 215);

        constexpr COLORREF kAccent         = RGB(0, 122, 255);
        constexpr COLORREF kAccentHover    = RGB(0, 104, 224);
        constexpr COLORREF kAccentPressed  = RGB(0, 88, 196);
        constexpr COLORREF kAccentSoftBg   = RGB(227, 239, 254);

        constexpr COLORREF kSidebarHover   = RGB(234, 234, 239);
        constexpr COLORREF kTableStripe    = RGB(250, 250, 252);

        constexpr COLORREF kTextPrimary    = RGB(29, 29, 31);
        constexpr COLORREF kTextSecondary  = RGB(110, 110, 115);
        constexpr COLORREF kTextTertiary   = RGB(142, 142, 147);
        constexpr COLORREF kTextDisabled   = RGB(174, 174, 178);

        constexpr COLORREF kBtnSecBg       = RGB(255, 255, 255);
        constexpr COLORREF kBtnSecHover    = RGB(244, 244, 248);
        constexpr COLORREF kBtnSecPressed  = RGB(232, 232, 238);
        constexpr COLORREF kBtnSecBorder   = RGB(209, 209, 214);
        constexpr COLORREF kBtnDisabledBg  = RGB(242, 242, 245);

        constexpr COLORREF kWarnBg         = RGB(255, 243, 226);
        constexpr COLORREF kWarnHover      = RGB(255, 234, 204);
        constexpr COLORREF kWarnPressed    = RGB(252, 222, 180);
        constexpr COLORREF kWarnBorder     = RGB(255, 198, 122);
        constexpr COLORREF kWarnText       = RGB(196, 98, 0);

        constexpr COLORREF kDotAvailable   = RGB(52, 199, 89);
        constexpr COLORREF kDotBusy        = RGB(255, 149, 0);
        constexpr COLORREF kDotUnavailable = RGB(199, 199, 204);
        constexpr COLORREF kDotUnknown     = RGB(142, 142, 147);
        constexpr COLORREF kDotAlert       = RGB(255, 59, 48);
    }

    enum class ButtonVariant
    {
        Primary,
        Secondary,
        Warning,
        Ghost
    };

    enum class ButtonGlyph
    {
        None,
        Folder,
        ChevronDown,
        ChevronUp
    };

    struct ButtonMeta
    {
        ButtonVariant variant = ButtonVariant::Secondary;
        ButtonGlyph glyph = ButtonGlyph::None;
        bool hovered = false;
        bool alertDot = false;
    };

    enum class SourceAvailabilityState
    {
        Available,
        Unavailable,
        Busy,
        Unknown
    };

    enum class ProgressMode
    {
        Idle,
        Marquee,
        Determinate
    };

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
        bool retry_mode = false;
    };

    // ===========================
    // 全局窗口句柄与状态
    // ===========================
    HWND g_hwnd           = nullptr;
    HWND g_hEdit          = nullptr;
    HWND g_hBtnSearch     = nullptr;
    HWND g_hPlaylistEdit  = nullptr;
    HWND g_hBtnImport     = nullptr;
    HWND g_hSourceList    = nullptr;
    HWND g_hList          = nullptr;
    HWND g_hQuality       = nullptr;
    HWND g_hBtnDownload   = nullptr;
    HWND g_hBtnDownloadAll = nullptr;
    HWND g_hBtnRetry      = nullptr;
    HWND g_hBtnOpen       = nullptr;
    HWND g_hBtnToggleLog  = nullptr;
    HWND g_hBtnClearLog   = nullptr;
    HWND g_hProgress      = nullptr;
    HWND g_hLog           = nullptr;

    // GDI / GDI+ 资源
    ULONG_PTR  g_gdiplusToken      = 0;
    HFONT      g_fontTitle         = nullptr;
    HFONT      g_fontHeader        = nullptr;
    HFONT      g_fontSection       = nullptr;
    HFONT      g_fontBody          = nullptr;
    HFONT      g_fontBodyBold      = nullptr;
    HFONT      g_fontCaption       = nullptr;
    HFONT      g_fontMono          = nullptr;
    HBRUSH     g_brInputBg         = nullptr;
    HBRUSH     g_brInputDisabledBg = nullptr;
    HBRUSH     g_brLogBg           = nullptr;
    HIMAGELIST g_hRowHeightImgList = nullptr;
    UINT       g_dpi               = 96;

    // 布局几何（供主窗口自绘与命中测试）
    int  g_sidebarWidth     = 0;
    int  g_toolbarHeight    = 0;
    int  g_headerHeight     = 0;
    int  g_footerHeight     = 0;
    int  g_logDrawerTop     = 0;
    int  g_logDrawerHeaderH = 0;
    RECT g_rcSearchBox      = {};
    RECT g_rcPlaylistBox    = {};
    RECT g_rcSourceStatus   = {};
    RECT g_rcContentHeader  = {};
    RECT g_rcContentArea    = {};
    RECT g_rcFooter         = {};
    RECT g_rcFooterStatus   = {};
    RECT g_rcSidebarBrand   = {};
    RECT g_rcSidebarSrcTitle = {};
    RECT g_rcSidebarPlTitle  = {};
    RECT g_rcSidebarPlDivider = {};
    RECT g_rcSidebarFooterDiv = {};

    // 应用数据与 UI 状态
    std::vector<gdmusic::SongInfo>       g_songs;
    std::vector<gdmusic::SongInfo>       g_failedSongs;
    std::vector<SourceAvailabilityState> g_sourceStates;
    std::vector<std::wstring>            g_sourceNotes;
    std::wstring g_logText;
    std::wstring g_statusText       = L"就绪";
    std::wstring g_contentTitle     = L"歌曲列表";
    std::wstring g_contentContext;
    bool         g_busy             = false;
    bool         g_logExpanded      = false;
    bool         g_logHasUnreadErr  = false;
    int          g_selectedSource   = 0;
    int          g_hoverSource      = -1;
    int          g_activeSearchSourceIndex = 0;
    int          g_selectedSongCount = 0;

    ProgressMode g_progressMode     = ProgressMode::Idle;
    int          g_progressPermille = 0;
    double       g_marqueePhase     = 0.0;

    std::thread g_worker;
    std::shared_ptr<std::atomic<bool>> g_currentCancel;

    ButtonMeta g_metaSearch     = { ButtonVariant::Secondary, ButtonGlyph::None, false, false };
    ButtonMeta g_metaImport     = { ButtonVariant::Secondary, ButtonGlyph::None, false, false };
    ButtonMeta g_metaDownload   = { ButtonVariant::Primary,   ButtonGlyph::None, false, false };
    ButtonMeta g_metaDownloadAll = { ButtonVariant::Secondary, ButtonGlyph::None, false, false };
    ButtonMeta g_metaRetry      = { ButtonVariant::Warning,   ButtonGlyph::None, false, false };
    ButtonMeta g_metaOpen       = { ButtonVariant::Secondary, ButtonGlyph::Folder, false, false };
    ButtonMeta g_metaToggleLog  = { ButtonVariant::Ghost,     ButtonGlyph::ChevronDown, false, false };
    ButtonMeta g_metaClearLog   = { ButtonVariant::Ghost,     ButtonGlyph::None, false, false };

    // 前置声明
    void LayoutControls(int width, int height);
    void UpdateDownloadActionState();
    void UpdateSourceStatusDisplay();
    void UpdateLogToggleAppearance();
    void SetStatus(const std::wstring& text);
    void AppendLog(const std::wstring& text, bool is_error = false);

    // ===========================
    // DPI 与字体辅助
    // ===========================
    int Scale(int value)
    {
        return MulDiv(value, (int)g_dpi, 96);
    }

    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    using GetDpiForSystemFn = UINT(WINAPI*)();
    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);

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

    void ApplyModernWindowChrome(HWND hwnd)
    {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (!dwm) return;

        auto fn = reinterpret_cast<DwmSetWindowAttributeFn>(
            GetProcAddress(dwm, "DwmSetWindowAttribute"));
        if (fn)
        {
            // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (浅色标题栏)
            BOOL dark = FALSE;
            fn(hwnd, 20, &dark, sizeof(dark));

            // DWMWA_BORDER_COLOR = 34, DWMWA_CAPTION_COLOR = 35, DWMWA_TEXT_COLOR = 36 (Windows 11)
            COLORREF border = Palette::kDivider;
            COLORREF caption = Palette::kToolbarBg;
            COLORREF text = Palette::kTextPrimary;
            fn(hwnd, 34, &border, sizeof(border));
            fn(hwnd, 35, &caption, sizeof(caption));
            fn(hwnd, 36, &text, sizeof(text));
        }
        FreeLibrary(dwm);
    }

    HFONT CreateFontWithSpec(const wchar_t* face, double pt, int weight)
    {
        LOGFONTW lf = {};
        lf.lfHeight = -(LONG)std::lround(pt * (double)g_dpi / 72.0);
        lf.lfWeight = weight;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
        lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
        lf.lfQuality = CLEARTYPE_QUALITY;
        lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
        wcsncpy_s(lf.lfFaceName, face, _TRUNCATE);
        return CreateFontIndirectW(&lf);
    }

    void DestroyUiResources()
    {
        HFONT* fonts[] = {
            &g_fontTitle, &g_fontHeader, &g_fontSection,
            &g_fontBody, &g_fontBodyBold, &g_fontCaption, &g_fontMono
        };
        for (HFONT* f : fonts)
        {
            if (*f)
            {
                DeleteObject(*f);
                *f = nullptr;
            }
        }
        if (g_brInputBg)         { DeleteObject(g_brInputBg); g_brInputBg = nullptr; }
        if (g_brInputDisabledBg) { DeleteObject(g_brInputDisabledBg); g_brInputDisabledBg = nullptr; }
        if (g_brLogBg)           { DeleteObject(g_brLogBg); g_brLogBg = nullptr; }
        if (g_hRowHeightImgList) { ImageList_Destroy(g_hRowHeightImgList); g_hRowHeightImgList = nullptr; }
    }

    void ApplyListRowHeight()
    {
        if (!g_hList) return;
        HIMAGELIST old_list = g_hRowHeightImgList;
        g_hRowHeightImgList = ImageList_Create(1, Scale(34), ILC_COLOR32, 1, 1);
        if (g_hRowHeightImgList)
            ListView_SetImageList(g_hList, g_hRowHeightImgList, LVSIL_SMALL);
        if (old_list)
            ImageList_Destroy(old_list);
    }

    void ApplyUiFonts()
    {
        HFONT old_title   = g_fontTitle;
        HFONT old_header  = g_fontHeader;
        HFONT old_section = g_fontSection;
        HFONT old_body    = g_fontBody;
        HFONT old_bold    = g_fontBodyBold;
        HFONT old_caption = g_fontCaption;
        HFONT old_mono    = g_fontMono;

        const wchar_t* ui_face = L"Microsoft YaHei UI";
        g_fontTitle    = CreateFontWithSpec(ui_face, 14.5, FW_SEMIBOLD);
        g_fontHeader   = CreateFontWithSpec(ui_face, 12.0, FW_SEMIBOLD);
        g_fontSection  = CreateFontWithSpec(ui_face, 8.5,  FW_SEMIBOLD);
        g_fontBody     = CreateFontWithSpec(ui_face, 9.5,  FW_NORMAL);
        g_fontBodyBold = CreateFontWithSpec(ui_face, 9.5,  FW_SEMIBOLD);
        g_fontCaption  = CreateFontWithSpec(ui_face, 8.5,  FW_NORMAL);
        g_fontMono     = CreateFontWithSpec(L"Consolas", 9.0, FW_NORMAL);

        if (!g_brInputBg)         g_brInputBg         = CreateSolidBrush(Palette::kInputBg);
        if (!g_brInputDisabledBg) g_brInputDisabledBg = CreateSolidBrush(Palette::kInputBgDisabled);
        if (!g_brLogBg)           g_brLogBg           = CreateSolidBrush(Palette::kLogBg);

        HWND body_controls[] = {
            g_hEdit, g_hBtnSearch, g_hPlaylistEdit, g_hBtnImport,
            g_hList, g_hQuality, g_hBtnDownloadAll, g_hBtnRetry,
            g_hBtnOpen, g_hBtnToggleLog, g_hBtnClearLog
        };
        for (HWND ctrl : body_controls)
        {
            if (ctrl && g_fontBody)
                SendMessageW(ctrl, WM_SETFONT, (WPARAM)g_fontBody, TRUE);
        }
        if (g_hBtnDownload && g_fontBodyBold)
            SendMessageW(g_hBtnDownload, WM_SETFONT, (WPARAM)g_fontBodyBold, TRUE);
        if (g_hLog && g_fontMono)
            SendMessageW(g_hLog, WM_SETFONT, (WPARAM)g_fontMono, TRUE);

        if (g_hQuality)
            SendMessageW(g_hQuality, CB_SETITEMHEIGHT, (WPARAM)-1, (LPARAM)Scale(24));

        ApplyListRowHeight();

        if (old_title)   DeleteObject(old_title);
        if (old_header)  DeleteObject(old_header);
        if (old_section) DeleteObject(old_section);
        if (old_body)    DeleteObject(old_body);
        if (old_bold)    DeleteObject(old_bold);
        if (old_caption) DeleteObject(old_caption);
        if (old_mono)    DeleteObject(old_mono);
    }

    // ===========================
    // GDI+ 矢量绘图辅助
    // ===========================
    Gdiplus::Color MakeGdipColor(COLORREF c, BYTE alpha = 255)
    {
        return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
    }

    void AddRoundedRectPath(Gdiplus::GraphicsPath& path,
                            float x, float y, float w, float h, float r)
    {
        if (w <= 0.0f || h <= 0.0f) return;
        float radius = std::min(r, std::min(w, h) * 0.5f);
        float d = radius * 2.0f;
        if (d <= 0.5f)
        {
            path.AddRectangle(Gdiplus::RectF(x, y, w, h));
            return;
        }
        path.AddArc(x, y, d, d, 180.0f, 90.0f);
        path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
        path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
        path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
        path.CloseFigure();
    }

    void FillRoundedRect(Gdiplus::Graphics& g, const RECT& rc, float radius, COLORREF fill)
    {
        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path, (float)rc.left, (float)rc.top,
                           (float)(rc.right - rc.left), (float)(rc.bottom - rc.top), radius);
        Gdiplus::SolidBrush brush(MakeGdipColor(fill));
        g.FillPath(&brush, &path);
    }

    void StrokeRoundedRect(Gdiplus::Graphics& g, const RECT& rc, float radius,
                           COLORREF stroke, float stroke_width = 1.0f)
    {
        float half = stroke_width * 0.5f;
        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path,
                           (float)rc.left + half,
                           (float)rc.top + half,
                           (float)(rc.right - rc.left) - stroke_width,
                           (float)(rc.bottom - rc.top) - stroke_width,
                           radius);
        Gdiplus::Pen pen(MakeGdipColor(stroke), stroke_width);
        g.DrawPath(&pen, &path);
    }

    void DrawSearchIcon(Gdiplus::Graphics& g, float cx, float cy, float size, COLORREF color)
    {
        Gdiplus::Pen pen(MakeGdipColor(color), std::max(1.25f, size * 0.13f));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        float r = size * 0.34f;
        float ox = cx - size * 0.10f;
        float oy = cy - size * 0.10f;
        g.DrawEllipse(&pen, ox - r, oy - r, r * 2.0f, r * 2.0f);
        float start = r * 0.72f;
        float end = size * 0.44f;
        g.DrawLine(&pen, ox + start, oy + start, ox + end, oy + end);
    }

    void DrawFolderIcon(Gdiplus::Graphics& g, float x, float y, float size, COLORREF color)
    {
        Gdiplus::Pen pen(MakeGdipColor(color), std::max(1.2f, size * 0.10f));
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::PointF pts[6] = {
            { x, y + size * 0.22f },
            { x, y + size * 0.85f },
            { x + size, y + size * 0.85f },
            { x + size, y + size * 0.32f },
            { x + size * 0.46f, y + size * 0.32f },
            { x + size * 0.36f, y + size * 0.18f }
        };
        Gdiplus::GraphicsPath path;
        path.AddLines(pts, 6);
        path.AddLine(pts[5], Gdiplus::PointF(x, y + size * 0.18f));
        path.CloseFigure();
        g.DrawPath(&pen, &path);
    }

    void DrawChevronIcon(Gdiplus::Graphics& g, float cx, float cy, float size,
                         bool up, COLORREF color)
    {
        Gdiplus::Pen pen(MakeGdipColor(color), std::max(1.3f, size * 0.16f));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        float hw = size * 0.42f;
        float hh = size * 0.24f;
        if (up)
        {
            Gdiplus::PointF pts[3] = {
                { cx - hw, cy + hh },
                { cx,      cy - hh },
                { cx + hw, cy + hh }
            };
            g.DrawLines(&pen, pts, 3);
        }
        else
        {
            Gdiplus::PointF pts[3] = {
                { cx - hw, cy - hh },
                { cx,      cy + hh },
                { cx + hw, cy - hh }
            };
            g.DrawLines(&pen, pts, 3);
        }
    }

    void DrawEmptyStateNoteIcon(Gdiplus::Graphics& g, float cx, float cy, float radius)
    {
        // 柔和圆形徽章
        Gdiplus::SolidBrush badge(MakeGdipColor(RGB(242, 244, 248)));
        g.FillEllipse(&badge, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);

        Gdiplus::Pen ring(MakeGdipColor(Palette::kDivider), 1.0f);
        g.DrawEllipse(&ring, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);

        // 极简双音符线条
        float s = radius * 0.55f;
        Gdiplus::Pen pen(MakeGdipColor(Palette::kAccent), std::max(1.8f, radius * 0.08f));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);

        float x1 = cx - s * 0.35f;
        float x2 = cx + s * 0.45f;
        float top1 = cy - s * 0.55f;
        float top2 = cy - s * 0.72f;
        float bot1 = cy + s * 0.45f;
        float bot2 = cy + s * 0.28f;

        g.DrawLine(&pen, x1, bot1, x1, top1);
        g.DrawLine(&pen, x2, bot2, x2, top2);
        g.DrawLine(&pen, x1, top1, x2, top2);

        Gdiplus::SolidBrush noteBrush(MakeGdipColor(Palette::kAccent));
        float nw = s * 0.42f;
        float nh = s * 0.30f;
        g.FillEllipse(&noteBrush, x1 - nw * 0.85f, bot1 - nh * 0.5f, nw, nh);
        g.FillEllipse(&noteBrush, x2 - nw * 0.85f, bot2 - nh * 0.5f, nw, nh);
    }

    // ===========================
    // 按钮悬停跟踪与自绘
    // ===========================
    ButtonMeta* GetButtonMetaById(int id)
    {
        switch (id)
        {
        case IDC_BTN_SEARCH:       return &g_metaSearch;
        case IDC_BTN_IMPORT:       return &g_metaImport;
        case IDC_BTN_DOWNLOAD:     return &g_metaDownload;
        case IDC_BTN_DOWNLOAD_ALL: return &g_metaDownloadAll;
        case IDC_BTN_RETRY:        return &g_metaRetry;
        case IDC_BTN_OPEN:         return &g_metaOpen;
        case IDC_BTN_TOGGLE_LOG:   return &g_metaToggleLog;
        case IDC_BTN_CLEAR_LOG:    return &g_metaClearLog;
        default:                   return nullptr;
        }
    }

    LRESULT CALLBACK ButtonHoverSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                             UINT_PTR, DWORD_PTR ref_data)
    {
        auto* meta = reinterpret_cast<ButtonMeta*>(ref_data);
        if (meta)
        {
            if (msg == WM_MOUSEMOVE)
            {
                if (!meta->hovered)
                {
                    meta->hovered = true;
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                    TrackMouseEvent(&tme);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            else if (msg == WM_MOUSELEAVE)
            {
                if (meta->hovered)
                {
                    meta->hovered = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            else if (msg == WM_ERASEBKGND)
            {
                return 1;
            }
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    void AttachModernButton(HWND hwnd, ButtonMeta* meta)
    {
        if (!hwnd || !meta) return;
        SetWindowSubclass(hwnd, ButtonHoverSubclassProc, SUBCLASS_BUTTON_HOVER,
                          reinterpret_cast<DWORD_PTR>(meta));
    }

    COLORREF ButtonParentBgForId(int id)
    {
        switch (id)
        {
        case IDC_BTN_IMPORT:
        case IDC_BTN_OPEN:
            return Palette::kSidebarBg;
        case IDC_BTN_SEARCH:
        case IDC_BTN_DOWNLOAD:
        case IDC_BTN_DOWNLOAD_ALL:
        case IDC_BTN_RETRY:
            return Palette::kToolbarBg;
        case IDC_BTN_CLEAR_LOG:
            return Palette::kDrawerHeaderBg;
        case IDC_BTN_TOGGLE_LOG:
        default:
            return Palette::kWindowBg;
        }
    }

    void DrawModernButton(const DRAWITEMSTRUCT* dis)
    {
        if (!dis || dis->CtlType != ODT_BUTTON) return;

        int id = (int)dis->CtlID;
        ButtonMeta* meta = GetButtonMetaById(id);
        ButtonVariant variant = meta ? meta->variant : ButtonVariant::Secondary;
        ButtonGlyph glyph = meta ? meta->glyph : ButtonGlyph::None;
        bool hovered = meta ? meta->hovered : false;
        bool alert_dot = meta ? meta->alertDot : false;

        bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        bool pressed  = (dis->itemState & ODS_SELECTED) != 0;
        bool focused  = (dis->itemState & ODS_FOCUS) != 0;

        RECT rc = dis->rcItem;
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) return;

        // 双缓冲绘制，避免任何闪烁
        HDC mem_dc = CreateCompatibleDC(dis->hDC);
        HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
        HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

        RECT local_rc = { 0, 0, w, h };
        COLORREF parent_bg = ButtonParentBgForId(id);
        HBRUSH bg_brush = CreateSolidBrush(parent_bg);
        FillRect(mem_dc, &local_rc, bg_brush);
        DeleteObject(bg_brush);

        COLORREF fill = parent_bg;
        COLORREF border = parent_bg;
        COLORREF text_color = Palette::kTextPrimary;
        bool draw_fill = true;
        bool draw_border = false;

        switch (variant)
        {
        case ButtonVariant::Primary:
            if (disabled)
            {
                fill = Palette::kBtnDisabledBg;
                text_color = Palette::kTextDisabled;
            }
            else if (pressed)
            {
                fill = Palette::kAccentPressed;
                text_color = RGB(255, 255, 255);
            }
            else if (hovered)
            {
                fill = Palette::kAccentHover;
                text_color = RGB(255, 255, 255);
            }
            else
            {
                fill = Palette::kAccent;
                text_color = RGB(255, 255, 255);
            }
            break;

        case ButtonVariant::Warning:
            if (disabled)
            {
                fill = Palette::kBtnDisabledBg;
                border = Palette::kDivider;
                text_color = Palette::kTextDisabled;
                draw_border = true;
            }
            else if (pressed)
            {
                fill = Palette::kWarnPressed;
                border = Palette::kWarnBorder;
                text_color = Palette::kWarnText;
                draw_border = true;
            }
            else if (hovered)
            {
                fill = Palette::kWarnHover;
                border = Palette::kWarnBorder;
                text_color = Palette::kWarnText;
                draw_border = true;
            }
            else
            {
                fill = Palette::kWarnBg;
                border = Palette::kWarnBorder;
                text_color = Palette::kWarnText;
                draw_border = true;
            }
            break;

        case ButtonVariant::Ghost:
            draw_fill = (hovered || pressed) && !disabled;
            fill = pressed ? Palette::kBtnSecPressed : Palette::kBtnSecHover;
            text_color = disabled ? Palette::kTextDisabled : Palette::kTextSecondary;
            if ((hovered || pressed) && !disabled)
                text_color = Palette::kTextPrimary;
            break;

        case ButtonVariant::Secondary:
        default:
            draw_border = true;
            if (disabled)
            {
                fill = Palette::kBtnDisabledBg;
                border = Palette::kDivider;
                text_color = Palette::kTextDisabled;
            }
            else if (pressed)
            {
                fill = Palette::kBtnSecPressed;
                border = Palette::kBtnSecBorder;
                text_color = Palette::kTextPrimary;
            }
            else if (hovered)
            {
                fill = Palette::kBtnSecHover;
                border = Palette::kBtnSecBorder;
                text_color = Palette::kTextPrimary;
            }
            else
            {
                fill = Palette::kBtnSecBg;
                border = Palette::kBtnSecBorder;
                text_color = Palette::kTextPrimary;
            }
            break;
        }

        Gdiplus::Graphics g(mem_dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float radius = (float)Scale(7);
        RECT box_rc = { 0, 0, w, h };
        if (draw_fill)
            FillRoundedRect(g, box_rc, radius, fill);
        if (draw_border)
            StrokeRoundedRect(g, box_rc, radius, border, 1.0f);
        if (focused && !disabled)
            StrokeRoundedRect(g, box_rc, radius, Palette::kAccent, 1.5f);

        wchar_t caption[128] = {};
        GetWindowTextW(dis->hwndItem, caption, 128);

        HFONT font = (variant == ButtonVariant::Primary) ? g_fontBodyBold : g_fontBody;
        if (variant == ButtonVariant::Ghost) font = g_fontCaption;
        HGDIOBJ old_font = SelectObject(mem_dc, font);
        SetBkMode(mem_dc, TRANSPARENT);
        SetTextColor(mem_dc, text_color);

        SIZE text_sz = {};
        GetTextExtentPoint32W(mem_dc, caption, (int)wcslen(caption), &text_sz);

        int icon_sz = Scale(13);
        int icon_gap = Scale(6);
        int dot_sz = alert_dot ? Scale(6) : 0;
        int dot_gap = alert_dot ? Scale(5) : 0;

        int total_w = text_sz.cx;
        if (glyph != ButtonGlyph::None) total_w += icon_sz + icon_gap;
        if (alert_dot) total_w += dot_sz + dot_gap;

        int start_x = std::max(Scale(6), (w - total_w) / 2);
        int cur_x = start_x;

        if (glyph == ButtonGlyph::Folder)
        {
            DrawFolderIcon(g, (float)cur_x, (float)(h - icon_sz) * 0.5f,
                           (float)icon_sz, text_color);
            cur_x += icon_sz + icon_gap;
        }

        if (alert_dot)
        {
            Gdiplus::SolidBrush dot_brush(MakeGdipColor(Palette::kDotAlert));
            g.FillEllipse(&dot_brush, (float)cur_x, (float)(h - dot_sz) * 0.5f,
                          (float)dot_sz, (float)dot_sz);
            cur_x += dot_sz + dot_gap;
        }

        RECT text_rc = { cur_x, 0, cur_x + text_sz.cx + Scale(2), h };
        DrawTextW(mem_dc, caption, -1, &text_rc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        cur_x += text_sz.cx + icon_gap;

        if (glyph == ButtonGlyph::ChevronDown || glyph == ButtonGlyph::ChevronUp)
        {
            DrawChevronIcon(g, (float)cur_x + icon_sz * 0.4f, (float)h * 0.5f,
                            (float)Scale(10), glyph == ButtonGlyph::ChevronUp, text_color);
        }

        SelectObject(mem_dc, old_font);
        BitBlt(dis->hDC, rc.left, rc.top, w, h, mem_dc, 0, 0, SRCCOPY);
        SelectObject(mem_dc, old_bmp);
        DeleteObject(bmp);
        DeleteDC(mem_dc);
    }

    // ===========================
    // 侧边栏音源列表自定义控件
    // ===========================
    const wchar_t* kSourceListClass = L"GDmusicSourceListClass";

    int SourceItemHeight()
    {
        RECT rc = {};
        if (g_hSourceList)
            GetClientRect(g_hSourceList, &rc);
        int h = rc.bottom - rc.top;
        if (h > 0 && gdmusic::kMusicSourceCount > 0)
            return std::max(Scale(24), h / gdmusic::kMusicSourceCount);
        return Scale(28);
    }

    int HitTestSourceIndex(int y)
    {
        int item_h = SourceItemHeight();
        if (item_h <= 0 || y < 0) return -1;
        int idx = y / item_h;
        if (idx >= 0 && idx < gdmusic::kMusicSourceCount)
            return idx;
        return -1;
    }

    COLORREF ColorForSourceState(SourceAvailabilityState state)
    {
        switch (state)
        {
        case SourceAvailabilityState::Available:   return Palette::kDotAvailable;
        case SourceAvailabilityState::Busy:        return Palette::kDotBusy;
        case SourceAvailabilityState::Unavailable: return Palette::kDotUnavailable;
        default:                                   return Palette::kDotUnknown;
        }
    }

    LRESULT CALLBACK SourceListProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE:
        {
            if (g_busy) return 0;
            int y = (short)HIWORD(lp);
            int idx = HitTestSourceIndex(y);
            if (idx != g_hoverSource)
            {
                g_hoverSource = idx;
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (g_hoverSource != -1)
            {
                g_hoverSource = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
        {
            if (g_busy) return 0;
            SetFocus(hwnd);
            int y = (short)HIWORD(lp);
            int idx = HitTestSourceIndex(y);
            if (idx >= 0 && idx != g_selectedSource)
            {
                g_selectedSource = idx;
                InvalidateRect(hwnd, nullptr, FALSE);
                SendMessageW(GetParent(hwnd), WM_APP_SOURCE_SELECTED, (WPARAM)idx, 0);
            }
            return 0;
        }

        case WM_KEYDOWN:
        {
            if (g_busy) return 0;
            int next = g_selectedSource;
            if (wp == VK_UP)        next = std::max(0, g_selectedSource - 1);
            else if (wp == VK_DOWN) next = std::min(gdmusic::kMusicSourceCount - 1, g_selectedSource + 1);
            else if (wp == VK_HOME) next = 0;
            else if (wp == VK_END)  next = gdmusic::kMusicSourceCount - 1;
            else break;

            if (next != g_selectedSource)
            {
                g_selectedSource = next;
                InvalidateRect(hwnd, nullptr, FALSE);
                SendMessageW(GetParent(hwnd), WM_APP_SOURCE_SELECTED, (WPARAM)next, 0);
            }
            return 0;
        }

        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_PAINT:
        {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            if (w > 0 && h > 0)
            {
                HDC mem_dc = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

                HBRUSH bg = CreateSolidBrush(Palette::kSidebarBg);
                FillRect(mem_dc, &rc, bg);
                DeleteObject(bg);

                Gdiplus::Graphics g(mem_dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

                int item_h = SourceItemHeight();
                bool focused = (GetFocus() == hwnd);
                bool disabled = !IsWindowEnabled(hwnd) || g_busy;

                SetBkMode(mem_dc, TRANSPARENT);

                for (int i = 0; i < gdmusic::kMusicSourceCount; ++i)
                {
                    int top = i * item_h;
                    RECT row_rc = { 0, top + Scale(1), w, top + item_h - Scale(1) };
                    bool selected = (i == g_selectedSource);
                    bool hovered = (!disabled && i == g_hoverSource);

                    if (selected)
                    {
                        COLORREF pill = disabled ? Palette::kBtnDisabledBg : Palette::kAccentSoftBg;
                        FillRoundedRect(g, row_rc, (float)Scale(7), pill);
                        if (focused && !disabled)
                            StrokeRoundedRect(g, row_rc, (float)Scale(7), Palette::kAccent, 1.2f);
                    }
                    else if (hovered)
                    {
                        FillRoundedRect(g, row_rc, (float)Scale(7), Palette::kSidebarHover);
                    }

                    SourceAvailabilityState state =
                        i < (int)g_sourceStates.size()
                            ? g_sourceStates[(size_t)i]
                            : SourceAvailabilityState::Unknown;

                    // 状态圆点
                    float dot_d = (float)Scale(7);
                    float dot_x = (float)Scale(10);
                    float dot_y = (float)(row_rc.top + row_rc.bottom) * 0.5f - dot_d * 0.5f;
                    COLORREF dot_c = disabled ? Palette::kDotUnavailable : ColorForSourceState(state);
                    Gdiplus::SolidBrush dot_br(MakeGdipColor(dot_c));
                    g.FillEllipse(&dot_br, dot_x, dot_y, dot_d, dot_d);

                    // 右侧简要状态标签（仅非可用或繁忙时展示，保持克制简洁）
                    const wchar_t* tag = nullptr;
                    COLORREF tag_color = Palette::kTextTertiary;
                    if (state == SourceAvailabilityState::Busy)
                    {
                        tag = L"繁忙";
                        tag_color = Palette::kWarnText;
                    }
                    else if (state == SourceAvailabilityState::Unavailable)
                    {
                        tag = L"未开放";
                        tag_color = Palette::kTextTertiary;
                    }

                    int right_limit = w - Scale(10);
                    if (tag)
                    {
                        HGDIOBJ old_f = SelectObject(mem_dc, g_fontCaption);
                        SetTextColor(mem_dc, disabled ? Palette::kTextDisabled : tag_color);
                        SIZE tsz = {};
                        GetTextExtentPoint32W(mem_dc, tag, (int)wcslen(tag), &tsz);
                        RECT tag_rc = { right_limit - tsz.cx, row_rc.top, right_limit, row_rc.bottom };
                        DrawTextW(mem_dc, tag, -1, &tag_rc,
                                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                        SelectObject(mem_dc, old_f);
                        right_limit -= (tsz.cx + Scale(6));
                    }

                    // 音源名称
                    HGDIOBJ old_f = SelectObject(mem_dc, selected ? g_fontBodyBold : g_fontBody);
                    COLORREF label_color = Palette::kTextPrimary;
                    if (disabled)
                        label_color = Palette::kTextDisabled;
                    else if (selected)
                        label_color = Palette::kAccent;
                    else if (state == SourceAvailabilityState::Unavailable)
                        label_color = Palette::kTextSecondary;
                    SetTextColor(mem_dc, label_color);

                    RECT label_rc = { Scale(24), row_rc.top, right_limit, row_rc.bottom };
                    DrawTextW(mem_dc, gdmusic::kMusicSources[i].label, -1, &label_rc,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                    SelectObject(mem_dc, old_f);
                }

                BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
                SelectObject(mem_dc, old_bmp);
                DeleteObject(bmp);
                DeleteDC(mem_dc);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // ===========================
    // 现代圆角胶囊进度条自定义控件
    // ===========================
    const wchar_t* kProgressClass = L"GDmusicProgressBarClass";

    void SetProgressState(ProgressMode mode, int permille = 0)
    {
        g_progressMode = mode;
        g_progressPermille = std::clamp(permille, 0, 1000);

        if (g_hProgress)
        {
            if (mode == ProgressMode::Marquee)
            {
                SetTimer(g_hProgress, TIMER_PROGRESS_MARQUEE, 30, nullptr);
            }
            else
            {
                KillTimer(g_hProgress, TIMER_PROGRESS_MARQUEE);
                g_marqueePhase = 0.0;
            }
            InvalidateRect(g_hProgress, nullptr, FALSE);
        }
    }

    LRESULT CALLBACK ProgressBarProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER:
            if (wp == TIMER_PROGRESS_MARQUEE)
            {
                g_marqueePhase += 0.028;
                if (g_marqueePhase > 1.0) g_marqueePhase -= 1.0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_PROGRESS_MARQUEE);
            return 0;

        case WM_PAINT:
        {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            if (w > 0 && h > 0)
            {
                HDC mem_dc = CreateCompatibleDC(hdc);
                HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

                HBRUSH bg = CreateSolidBrush(Palette::kFooterBg);
                FillRect(mem_dc, &rc, bg);
                DeleteObject(bg);

                if (g_progressMode != ProgressMode::Idle || g_progressPermille > 0)
                {
                    Gdiplus::Graphics g(mem_dc);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

                    int bar_h = std::max(4, Scale(5));
                    int bar_y = (h - bar_h) / 2;
                    RECT track_rc = { 0, bar_y, w, bar_y + bar_h };
                    float radius = (float)bar_h * 0.5f;

                    FillRoundedRect(g, track_rc, radius, RGB(224, 224, 230));

                    if (g_progressMode == ProgressMode::Marquee)
                    {
                        float seg_w = std::max((float)Scale(36), (float)w * 0.28f);
                        float travel = (float)w + seg_w;
                        float x = (float)(g_marqueePhase * travel) - seg_w;
                        int left = std::max(0, (int)std::lround(x));
                        int right = std::min(w, (int)std::lround(x + seg_w));
                        if (right > left + 2)
                        {
                            RECT fill_rc = { left, bar_y, right, bar_y + bar_h };
                            FillRoundedRect(g, fill_rc, radius, Palette::kAccent);
                        }
                    }
                    else if (g_progressPermille > 0)
                    {
                        int fill_w = (int)((int64_t)w * g_progressPermille / 1000);
                        if (fill_w > 0)
                        {
                            fill_w = std::max(bar_h, std::min(w, fill_w));
                            RECT fill_rc = { 0, bar_y, fill_w, bar_y + bar_h };
                            FillRoundedRect(g, fill_rc, radius, Palette::kAccent);
                        }
                    }
                }

                BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
                SelectObject(mem_dc, old_bmp);
                DeleteObject(bmp);
                DeleteDC(mem_dc);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // ===========================
    // 业务与状态辅助函数
    // ===========================
    void InvalidateMainRect(const RECT& rc)
    {
        if (g_hwnd && rc.right > rc.left && rc.bottom > rc.top)
            InvalidateRect(g_hwnd, &rc, FALSE);
    }

    void SetStatus(const std::wstring& text)
    {
        g_statusText = text;
        InvalidateMainRect(g_rcFooter);
        if (g_songs.empty())
            InvalidateMainRect(g_rcContentArea);
    }

    void AppendLog(const std::wstring& text, bool is_error)
    {
        SYSTEMTIME st = {};
        GetLocalTime(&st);
        wchar_t prefix[32];
        swprintf(prefix, 32, L"[%02u:%02u:%02u] ",
                 (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);

        g_logText += prefix;
        g_logText += text;
        g_logText += L"\r\n";

        if (g_hLog)
        {
            SetWindowTextW(g_hLog, g_logText.c_str());
            int len = GetWindowTextLengthW(g_hLog);
            SendMessageW(g_hLog, EM_SETSEL, (WPARAM)len, (LPARAM)len);
            SendMessageW(g_hLog, EM_SCROLLCARET, 0, 0);
        }

        if (is_error && !g_logExpanded)
        {
            g_logHasUnreadErr = true;
            UpdateLogToggleAppearance();
        }
    }

    void ClearLog()
    {
        g_logText.clear();
        g_logHasUnreadErr = false;
        if (g_hLog)
            SetWindowTextW(g_hLog, L"");
        UpdateLogToggleAppearance();
    }

    void UpdateLogToggleAppearance()
    {
        g_metaToggleLog.glyph = g_logExpanded ? ButtonGlyph::ChevronUp : ButtonGlyph::ChevronDown;
        g_metaToggleLog.alertDot = (!g_logExpanded && g_logHasUnreadErr);
        if (g_hBtnToggleLog)
        {
            SetWindowTextW(g_hBtnToggleLog, g_logExpanded ? L"收起日志" : L"活动日志");
            InvalidateRect(g_hBtnToggleLog, nullptr, FALSE);
        }
    }

    void ToggleLogDrawer()
    {
        g_logExpanded = !g_logExpanded;
        if (g_logExpanded)
            g_logHasUnreadErr = false;
        UpdateLogToggleAppearance();

        if (g_hwnd)
        {
            RECT rc = {};
            GetClientRect(g_hwnd, &rc);
            LayoutControls(rc.right, rc.bottom);
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
    }

    int CountSelectedSongs()
    {
        if (!g_hList || g_songs.empty()) return 0;
        return (int)ListView_GetSelectedCount(g_hList);
    }

    void UpdateDownloadActionState()
    {
        g_selectedSongCount = CountSelectedSongs();

        if (g_hBtnDownload)
        {
            if (g_selectedSongCount > 1)
            {
                std::wstring label = L"下载选中 (" + std::to_wstring(g_selectedSongCount) + L")";
                SetWindowTextW(g_hBtnDownload, label.c_str());
            }
            else
            {
                SetWindowTextW(g_hBtnDownload, L"下载选中");
            }
            EnableWindow(g_hBtnDownload, (!g_busy && g_selectedSongCount > 0) ? TRUE : FALSE);
            InvalidateRect(g_hBtnDownload, nullptr, FALSE);
        }

        if (g_hBtnDownloadAll)
        {
            EnableWindow(g_hBtnDownloadAll, (!g_busy && !g_songs.empty()) ? TRUE : FALSE);
            InvalidateRect(g_hBtnDownloadAll, nullptr, FALSE);
        }

        if (g_hBtnRetry)
        {
            if (!g_failedSongs.empty())
            {
                std::wstring label = L"重试 (" + std::to_wstring(g_failedSongs.size()) + L")";
                SetWindowTextW(g_hBtnRetry, label.c_str());
            }
            else
            {
                SetWindowTextW(g_hBtnRetry, L"重试失败");
            }
            EnableWindow(g_hBtnRetry, (!g_busy && !g_failedSongs.empty()) ? TRUE : FALSE);
            InvalidateRect(g_hBtnRetry, nullptr, FALSE);
        }

        InvalidateMainRect(g_rcContentHeader);
    }

    void SetBusy(bool busy)
    {
        g_busy = busy;
        BOOL enabled = busy ? FALSE : TRUE;
        if (g_hEdit)         EnableWindow(g_hEdit, enabled);
        if (g_hBtnSearch)    EnableWindow(g_hBtnSearch, enabled);
        if (g_hPlaylistEdit) EnableWindow(g_hPlaylistEdit, enabled);
        if (g_hBtnImport)    EnableWindow(g_hBtnImport, enabled);
        if (g_hSourceList)   EnableWindow(g_hSourceList, enabled);
        if (g_hList)         EnableWindow(g_hList, enabled);
        if (g_hQuality)      EnableWindow(g_hQuality, enabled);

        UpdateDownloadActionState();
        InvalidateMainRect(g_rcSearchBox);
        InvalidateMainRect(g_rcPlaylistBox);
        InvalidateMainRect(g_rcFooter);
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

    int FindSourceIndexById(const std::string& id)
    {
        for (int i = 0; i < gdmusic::kMusicSourceCount; ++i)
        {
            if (id == gdmusic::kMusicSources[i].id)
                return i;
        }
        return -1;
    }

    int SelectedSourceIndex()
    {
        if (g_selectedSource < 0 || g_selectedSource >= gdmusic::kMusicSourceCount)
            return 0;
        return g_selectedSource;
    }

    void SelectSource(int index, bool update_status)
    {
        if (index < 0 || index >= gdmusic::kMusicSourceCount) return;
        g_selectedSource = index;
        if (g_hSourceList)
            InvalidateRect(g_hSourceList, nullptr, FALSE);
        UpdateSourceStatusDisplay();
        InvalidateMainRect(g_rcContentHeader);
        if (update_status)
            SetStatus(L"当前音源: " + std::wstring(gdmusic::kMusicSources[index].label));
    }

    const wchar_t* SourceStateBaseText(SourceAvailabilityState state)
    {
        switch (state)
        {
        case SourceAvailabilityState::Available:
            return L"可用（以实际搜索为准）";
        case SourceAvailabilityState::Unavailable:
            return L"暂未开放（仍可尝试搜索）";
        case SourceAvailabilityState::Busy:
            return L"暂时繁忙（请稍后重试）";
        default:
            return L"未验证";
        }
    }

    std::wstring BuildSourceStatusText()
    {
        int index = SelectedSourceIndex();
        if (index < 0 || index >= gdmusic::kMusicSourceCount)
            return L"状态：未验证";

        SourceAvailabilityState state =
            index < (int)g_sourceStates.size()
                ? g_sourceStates[(size_t)index]
                : SourceAvailabilityState::Unknown;
        std::wstring text = SourceStateBaseText(state);
        if (index < (int)g_sourceNotes.size() && !g_sourceNotes[(size_t)index].empty())
        {
            text += L" · " + g_sourceNotes[(size_t)index];
        }
        return text;
    }

    void UpdateSourceStatusDisplay()
    {
        InvalidateMainRect(g_rcSourceStatus);
        if (g_hSourceList)
            InvalidateRect(g_hSourceList, nullptr, FALSE);
    }

    void SetSourceState(int index, SourceAvailabilityState state, const std::wstring& note)
    {
        if (index < 0 || index >= gdmusic::kMusicSourceCount) return;
        if (g_sourceStates.size() < (size_t)gdmusic::kMusicSourceCount)
            g_sourceStates.resize((size_t)gdmusic::kMusicSourceCount, SourceAvailabilityState::Unknown);
        if (g_sourceNotes.size() < (size_t)gdmusic::kMusicSourceCount)
            g_sourceNotes.resize((size_t)gdmusic::kMusicSourceCount);
        g_sourceStates[(size_t)index] = state;
        g_sourceNotes[(size_t)index] = note;
        UpdateSourceStatusDisplay();
    }

    std::wstring SourceLabelForId(const std::string& id)
    {
        int index = FindSourceIndexById(id);
        if (index >= 0) return gdmusic::kMusicSources[index].label;
        return gdmusic::utf8_to_wide(id);
    }

    std::wstring BuildContentSubtitle()
    {
        std::wstring sub;
        if (!g_contentContext.empty())
            sub = g_contentContext;
        else
            sub = gdmusic::kMusicSources[SelectedSourceIndex()].label;

        if (!g_songs.empty())
        {
            sub += L" · 共 " + std::to_wstring(g_songs.size()) + L" 首";
            if (g_selectedSongCount > 0)
                sub += L" · 已选 " + std::to_wstring(g_selectedSongCount) + L" 首";
        }
        return sub;
    }

    void SyncSongsViewVisibility()
    {
        if (!g_hList) return;
        bool has_songs = !g_songs.empty();
        ShowWindow(g_hList, has_songs ? SW_SHOW : SW_HIDE);
        InvalidateMainRect(g_rcContentArea);
        InvalidateMainRect(g_rcContentHeader);
    }

    // ===========================
    // 控件创建与布局（Apple HIG 两栏）
    // ===========================
    bool CreateControls(HWND hwnd)
    {
        HINSTANCE instance = GetModuleHandleW(nullptr);

        // 初始化音源可用性状态
        g_sourceStates.assign((size_t)gdmusic::kMusicSourceCount,
                              SourceAvailabilityState::Unavailable);
        g_sourceNotes.assign((size_t)gdmusic::kMusicSourceCount, L"");
        for (int i = 0; i < gdmusic::kMusicSourceCount; ++i)
        {
            g_sourceStates[(size_t)i] = gdmusic::kMusicSources[i].available
                ? SourceAvailabilityState::Available
                : SourceAvailabilityState::Unavailable;
        }
        int default_index = FindSourceIndexById(gdmusic::MUSIC_SOURCE);
        g_selectedSource = default_index >= 0 ? default_index : 0;

        // 侧边栏：音源列表
        g_hSourceList = CreateWindowExW(
            0, kSourceListClass, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_SOURCE_LIST, instance, nullptr);

        // 侧边栏：网易云歌单输入与导入按钮
        g_hPlaylistEdit = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_EDIT_PLAYLIST, instance, nullptr);
        if (g_hPlaylistEdit)
            SendMessageW(g_hPlaylistEdit, EM_SETCUEBANNER, TRUE,
                         (LPARAM)L"粘贴网易云歌单链接或 ID");

        g_hBtnImport = CreateWindowExW(
            0, L"BUTTON", L"导入歌单",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_IMPORT, instance, nullptr);
        AttachModernButton(g_hBtnImport, &g_metaImport);

        // 侧边栏底部：打开音乐文件夹
        g_hBtnOpen = CreateWindowExW(
            0, L"BUTTON", L"打开音乐文件夹",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_OPEN, instance, nullptr);
        AttachModernButton(g_hBtnOpen, &g_metaOpen);

        // 顶部工具栏：搜索输入框 + 搜索按钮
        g_hEdit = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_EDIT_KEYWORD, instance, nullptr);
        if (g_hEdit)
            SendMessageW(g_hEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"搜索歌曲名或歌手...");

        g_hBtnSearch = CreateWindowExW(
            0, L"BUTTON", L"搜索",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_SEARCH, instance, nullptr);
        AttachModernButton(g_hBtnSearch, &g_metaSearch);

        // 顶部工具栏右侧：音质选择 + 主下载按钮 + 下载全部 + 重试失败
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
            0, L"BUTTON", L"下载选中",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_DOWNLOAD, instance, nullptr);
        AttachModernButton(g_hBtnDownload, &g_metaDownload);

        g_hBtnDownloadAll = CreateWindowExW(
            0, L"BUTTON", L"下载全部",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_DOWNLOAD_ALL, instance, nullptr);
        AttachModernButton(g_hBtnDownloadAll, &g_metaDownloadAll);

        g_hBtnRetry = CreateWindowExW(
            0, L"BUTTON", L"重试失败",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_RETRY, instance, nullptr);
        AttachModernButton(g_hBtnRetry, &g_metaRetry);

        // 内容区标题条右侧：活动日志切换按钮（渐进披露）
        g_hBtnToggleLog = CreateWindowExW(
            0, L"BUTTON", L"活动日志",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_TOGGLE_LOG, instance, nullptr);
        AttachModernButton(g_hBtnToggleLog, &g_metaToggleLog);

        // 主内容区：歌曲列表（去传统凹框与网格线，边缘延伸）
        g_hList = CreateWindowExW(
            0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_LIST_SONGS, instance, nullptr);
        if (g_hList)
        {
            ListView_SetExtendedListViewStyle(
                g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(g_hList, Palette::kWindowBg);
            ListView_SetTextBkColor(g_hList, Palette::kWindowBg);

            const wchar_t* titles[] = { L"#", L"歌曲名", L"歌手", L"专辑" };
            int fmts[]   = { LVCFMT_RIGHT, LVCFMT_LEFT, LVCFMT_LEFT, LVCFMT_LEFT };
            int widths[] = { 54, 340, 200, 300 };
            for (int i = 0; i < 4; ++i)
            {
                LVCOLUMNW col = {};
                col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;
                col.fmt = fmts[i];
                col.cx = Scale(widths[i]);
                col.iSubItem = i;
                col.pszText = const_cast<LPWSTR>(titles[i]);
                ListView_InsertColumn(g_hList, i, &col);
            }
        }

        // 活动日志抽屉（默认隐藏，点击「活动日志」或 Ctrl+L 展开）
        g_hBtnClearLog = CreateWindowExW(
            0, L"BUTTON", L"清空",
            WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_BTN_CLEAR_LOG, instance, nullptr);
        AttachModernButton(g_hBtnClearLog, &g_metaClearLog);

        g_hLog = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
            ES_AUTOVSCROLL | ES_READONLY,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_LOG, instance, nullptr);

        // 底部状态条右侧：纤细现代进度条
        g_hProgress = CreateWindowExW(
            0, kProgressClass, L"",
            WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)IDC_PROGRESS, instance, nullptr);

        UpdateDownloadActionState();
        UpdateLogToggleAppearance();

        return g_hSourceList && g_hPlaylistEdit && g_hBtnImport && g_hBtnOpen &&
               g_hEdit && g_hBtnSearch && g_hQuality &&
               g_hBtnDownload && g_hBtnDownloadAll && g_hBtnRetry &&
               g_hBtnToggleLog && g_hList && g_hBtnClearLog && g_hLog && g_hProgress;
    }

    void UpdateListColumns(int list_width)
    {
        if (!g_hList) return;

        int index_width = Scale(54);
        int scrollbar_reserve = GetSystemMetrics(SM_CXVSCROLL) + Scale(4);
        int usable = std::max(Scale(240), list_width - index_width - scrollbar_reserve);
        int name_width = usable * 43 / 100;
        int artist_width = usable * 24 / 100;
        int album_width = usable - name_width - artist_width;

        ListView_SetColumnWidth(g_hList, 0, index_width);
        ListView_SetColumnWidth(g_hList, 1, name_width);
        ListView_SetColumnWidth(g_hList, 2, artist_width);
        ListView_SetColumnWidth(g_hList, 3, album_width);
    }

    int MeasureFontHeight(HFONT font)
    {
        if (!g_hwnd || !font) return Scale(16);
        HDC hdc = GetDC(g_hwnd);
        HGDIOBJ old = SelectObject(hdc, font);
        TEXTMETRICW tm = {};
        GetTextMetricsW(hdc, &tm);
        SelectObject(hdc, old);
        ReleaseDC(g_hwnd, hdc);
        return std::max(Scale(14), (int)tm.tmHeight);
    }

    void LayoutControls(int width, int height)
    {
        if (!g_hwnd || !g_hList) return;
        if (width <= 0 || height <= 0) return;

        // 统一 8pt 网格尺度
        g_sidebarWidth     = Scale(248);
        g_toolbarHeight    = Scale(56);
        g_headerHeight     = Scale(44);
        g_footerHeight     = Scale(32);
        g_logDrawerHeaderH = Scale(30);

        int sb_pad = Scale(16);
        int sb_content_w = g_sidebarWidth - sb_pad * 2;
        int edit_text_h = MeasureFontHeight(g_fontBody);

        // ===========================
        // 左栏：侧边栏（Sidebar）
        // ===========================
        int y = Scale(16);

        // 1. 品牌页眉
        g_rcSidebarBrand = { sb_pad, y, g_sidebarWidth - sb_pad, y + Scale(44) };
        y = g_rcSidebarBrand.bottom + Scale(14);

        // 底部锚定区先算高度，确保任何窗口高度下不重叠
        int open_btn_h = Scale(32);
        int open_btn_y = height - Scale(14) - open_btn_h;
        g_rcSidebarFooterDiv = { sb_pad, open_btn_y - Scale(11),
                                 g_sidebarWidth - sb_pad, open_btn_y - Scale(10) };
        MoveWindow(g_hBtnOpen, sb_pad, open_btn_y, sb_content_w, open_btn_h, TRUE);

        // 2. 歌单导入区放在音源区下方，先预留其高度以弹性分配音源列表行高
        int pl_title_h = Scale(18);
        int pl_box_h = Scale(32);
        int pl_btn_h = Scale(30);
        int pl_section_total = Scale(14) + pl_title_h + Scale(6) + pl_box_h + Scale(8) + pl_btn_h + Scale(12);
        int status_box_h = Scale(34);

        // 3. 音源分组标题 + 音源列表
        g_rcSidebarSrcTitle = { sb_pad + Scale(4), y, g_sidebarWidth - sb_pad, y + Scale(18) };
        y = g_rcSidebarSrcTitle.bottom + Scale(6);

        int max_src_list_h = (g_rcSidebarFooterDiv.top - Scale(6)) - y - status_box_h - Scale(8) - pl_section_total;
        int ideal_src_list_h = gdmusic::kMusicSourceCount * Scale(28);
        int src_list_h = std::max(gdmusic::kMusicSourceCount * Scale(24),
                                  std::min(ideal_src_list_h, max_src_list_h));
        MoveWindow(g_hSourceList, sb_pad - Scale(4), y, sb_content_w + Scale(8), src_list_h, TRUE);
        y += src_list_h + Scale(6);

        // 音源动态状态说明
        g_rcSourceStatus = { sb_pad + Scale(4), y, g_sidebarWidth - sb_pad, y + status_box_h };
        y = g_rcSourceStatus.bottom + Scale(10);

        // 4. 网易云歌单导入分组
        g_rcSidebarPlDivider = { sb_pad, y, g_sidebarWidth - sb_pad, y + 1 };
        y += Scale(12);

        g_rcSidebarPlTitle = { sb_pad + Scale(4), y, g_sidebarWidth - sb_pad, y + pl_title_h };
        y = g_rcSidebarPlTitle.bottom + Scale(6);

        g_rcPlaylistBox = { sb_pad, y, sb_pad + sb_content_w, y + pl_box_h };
        int pl_edit_y = g_rcPlaylistBox.top + (pl_box_h - edit_text_h) / 2;
        MoveWindow(g_hPlaylistEdit,
                   g_rcPlaylistBox.left + Scale(10), pl_edit_y,
                   sb_content_w - Scale(20), edit_text_h + Scale(2), TRUE);
        y = g_rcPlaylistBox.bottom + Scale(8);

        MoveWindow(g_hBtnImport, sb_pad, y, sb_content_w, pl_btn_h, TRUE);

        // ===========================
        // 右栏：主工作区（Main Workspace）
        // ===========================
        int main_x = g_sidebarWidth + 1;
        int main_w = std::max(Scale(320), width - main_x);
        int main_pad = Scale(18);
        int ctrl_h = Scale(32);

        // 1. 顶部统一工具栏（搜索组 Leading + 音质与下载操作组 Trailing）
        int tb_y = (g_toolbarHeight - ctrl_h) / 2;
        int btn_gap = Scale(6);

        int retry_w       = Scale(82);
        int download_all_w = Scale(74);
        int download_w    = Scale(94);
        int quality_w     = Scale(154);

        int rx = width - main_pad;
        rx -= retry_w;
        MoveWindow(g_hBtnRetry, rx, tb_y, retry_w, ctrl_h, TRUE);

        rx -= (btn_gap + download_all_w);
        MoveWindow(g_hBtnDownloadAll, rx, tb_y, download_all_w, ctrl_h, TRUE);

        rx -= (btn_gap + download_w);
        MoveWindow(g_hBtnDownload, rx, tb_y, download_w, ctrl_h, TRUE);

        rx -= (Scale(10) + quality_w);
        MoveWindow(g_hQuality, rx, tb_y, quality_w, Scale(220), TRUE);
        {
            RECT q_rc = {};
            GetWindowRect(g_hQuality, &q_rc);
            int q_h = q_rc.bottom - q_rc.top;
            if (q_h > 0 && q_h != ctrl_h)
            {
                int aligned_y = (g_toolbarHeight - q_h) / 2;
                MoveWindow(g_hQuality, rx, aligned_y, quality_w, Scale(220), TRUE);
            }
        }

        int search_btn_w = Scale(60);
        int search_left = main_x + main_pad;
        int max_search_area = rx - Scale(16) - search_left;
        int avail_search_w = std::max(Scale(100), max_search_area - search_btn_w - btn_gap);
        int search_box_w = std::min(avail_search_w, Scale(340));

        g_rcSearchBox = { search_left, tb_y, search_left + search_box_w, tb_y + ctrl_h };
        int search_icon_pad = Scale(30);
        int search_edit_y = g_rcSearchBox.top + (ctrl_h - edit_text_h) / 2;
        MoveWindow(g_hEdit,
                   g_rcSearchBox.left + search_icon_pad, search_edit_y,
                   std::max(Scale(80), search_box_w - search_icon_pad - Scale(10)),
                   edit_text_h + Scale(2), TRUE);
        MoveWindow(g_hBtnSearch,
                   g_rcSearchBox.right + btn_gap, tb_y, search_btn_w, ctrl_h, TRUE);

        // 2. 内容区上下文标题条
        int header_top = g_toolbarHeight + 1;
        g_rcContentHeader = { main_x, header_top, width, header_top + g_headerHeight };

        int log_btn_w = Scale(88);
        int log_btn_h = Scale(26);
        MoveWindow(g_hBtnToggleLog,
                   width - main_pad - log_btn_w,
                   header_top + (g_headerHeight - log_btn_h) / 2,
                   log_btn_w, log_btn_h, TRUE);

        // 3. 底部轻量状态条
        int footer_top = height - g_footerHeight;
        g_rcFooter = { main_x, footer_top, width, height };

        int prog_w = std::min(Scale(190), std::max(Scale(100), main_w / 4));
        int prog_h = Scale(16);
        int prog_x = width - main_pad - prog_w;
        MoveWindow(g_hProgress, prog_x, footer_top + (g_footerHeight - prog_h) / 2,
                   prog_w, prog_h, TRUE);
        g_rcFooterStatus = { main_x + main_pad, footer_top,
                             prog_x - Scale(16), height };

        // 4. 渐进披露活动日志抽屉（仅展开时占用底部空间）
        int content_bottom = footer_top;
        if (g_logExpanded)
        {
            int drawer_h = std::clamp(height / 4, Scale(128), Scale(186));
            g_logDrawerTop = std::max((int)g_rcContentHeader.bottom + Scale(120),
                                      footer_top - drawer_h);
            content_bottom = g_logDrawerTop;

            int clear_w = Scale(48);
            int clear_h = Scale(22);
            MoveWindow(g_hBtnClearLog,
                       width - main_pad - clear_w,
                       g_logDrawerTop + (g_logDrawerHeaderH - clear_h) / 2,
                       clear_w, clear_h, TRUE);
            ShowWindow(g_hBtnClearLog, SW_SHOW);

            int log_top = g_logDrawerTop + g_logDrawerHeaderH + Scale(6);
            int log_h = std::max(Scale(34), footer_top - log_top - Scale(4));
            MoveWindow(g_hLog, main_x, log_top, main_w, log_h, TRUE);
            SendMessageW(g_hLog, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                         MAKELPARAM(Scale(16), Scale(16)));
            ShowWindow(g_hLog, SW_SHOW);
        }
        else
        {
            g_logDrawerTop = footer_top;
            ShowWindow(g_hBtnClearLog, SW_HIDE);
            ShowWindow(g_hLog, SW_HIDE);
        }

        // 5. 核心歌曲列表（边缘延伸至整个主内容画布）
        int list_top = g_rcContentHeader.bottom + 1;
        int list_h = std::max(Scale(80), content_bottom - list_top);
        g_rcContentArea = { main_x, list_top, width, list_top + list_h };
        MoveWindow(g_hList, main_x, list_top, main_w, list_h, TRUE);
        UpdateListColumns(main_w);
    }

    // ===========================
    // 主窗口双缓冲绘制（背景、分组、分隔线、圆角输入框、空状态）
    // ===========================
    void PaintMainWindow(HWND hwnd)
    {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0)
        {
            EndPaint(hwnd, &ps);
            return;
        }

        HDC mem_dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

        auto fill_solid = [&](const RECT& r, COLORREF c)
        {
            if (r.right <= r.left || r.bottom <= r.top) return;
            HBRUSH br = CreateSolidBrush(c);
            FillRect(mem_dc, &r, br);
            DeleteObject(br);
        };

        // 1. 表面层次分区
        RECT rc_sidebar = { 0, 0, g_sidebarWidth, h };
        RECT rc_main    = { g_sidebarWidth, 0, w, h };
        RECT rc_toolbar = { g_sidebarWidth, 0, w, g_toolbarHeight };

        fill_solid(rc_sidebar, Palette::kSidebarBg);
        fill_solid(rc_main, Palette::kWindowBg);
        fill_solid(rc_toolbar, Palette::kToolbarBg);
        fill_solid(g_rcFooter, Palette::kFooterBg);

        if (g_logExpanded)
        {
            RECT rc_drawer_hdr = { g_sidebarWidth + 1, g_logDrawerTop,
                                   w, g_logDrawerTop + g_logDrawerHeaderH };
            RECT rc_drawer_body = { g_sidebarWidth + 1, g_logDrawerTop + g_logDrawerHeaderH,
                                    w, g_rcFooter.top };
            fill_solid(rc_drawer_hdr, Palette::kDrawerHeaderBg);
            fill_solid(rc_drawer_body, Palette::kLogBg);
        }

        // 2. 1px 发丝分隔线
        RECT div_sidebar = { g_sidebarWidth, 0, g_sidebarWidth + 1, h };
        RECT div_toolbar = { g_sidebarWidth, g_toolbarHeight, w, g_toolbarHeight + 1 };
        RECT div_header  = { g_sidebarWidth + 1, g_rcContentHeader.bottom,
                             w, g_rcContentHeader.bottom + 1 };
        RECT div_footer  = { g_sidebarWidth + 1, g_rcFooter.top, w, g_rcFooter.top + 1 };

        fill_solid(div_sidebar, Palette::kDivider);
        fill_solid(div_toolbar, Palette::kDivider);
        fill_solid(div_header, Palette::kDivider);
        fill_solid(div_footer, Palette::kDivider);
        fill_solid(g_rcSidebarPlDivider, Palette::kDivider);
        fill_solid(g_rcSidebarFooterDiv, Palette::kDivider);

        if (g_logExpanded)
        {
            RECT div_drawer_top = { g_sidebarWidth + 1, g_logDrawerTop, w, g_logDrawerTop + 1 };
            RECT div_drawer_bot = { g_sidebarWidth + 1, g_logDrawerTop + g_logDrawerHeaderH - 1,
                                    w, g_logDrawerTop + g_logDrawerHeaderH };
            fill_solid(div_drawer_top, Palette::kDivider);
            fill_solid(div_drawer_bot, Palette::kDivider);
        }

        Gdiplus::Graphics g(mem_dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        // 3. 圆角输入框容器（搜索框 + 歌单框）
        auto draw_input_shell = [&](const RECT& box, HWND edit_hwnd, bool with_search_icon)
        {
            bool focused = (!g_busy && GetFocus() == edit_hwnd);
            COLORREF bg = g_busy ? Palette::kInputBgDisabled : Palette::kInputBg;
            COLORREF border = focused ? Palette::kAccent : Palette::kInputBorder;
            float stroke_w = focused ? 1.8f : 1.0f;
            float radius = (float)Scale(7);

            FillRoundedRect(g, box, radius, bg);
            StrokeRoundedRect(g, box, radius, border, stroke_w);

            if (with_search_icon)
            {
                float icon_cx = (float)box.left + (float)Scale(16);
                float icon_cy = (float)(box.top + box.bottom) * 0.5f;
                COLORREF ic = focused ? Palette::kAccent : Palette::kTextTertiary;
                DrawSearchIcon(g, icon_cx, icon_cy, (float)Scale(13), ic);
            }
        };

        draw_input_shell(g_rcSearchBox, g_hEdit, true);
        draw_input_shell(g_rcPlaylistBox, g_hPlaylistEdit, false);

        // 4. 文本层级绘制
        SetBkMode(mem_dc, TRANSPARENT);

        // 侧边栏品牌页眉
        {
            RECT t_rc = g_rcSidebarBrand;
            t_rc.bottom = t_rc.top + Scale(24);
            HGDIOBJ old_f = SelectObject(mem_dc, g_fontTitle);
            SetTextColor(mem_dc, Palette::kTextPrimary);
            DrawTextW(mem_dc, L"GDmusic", -1, &t_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            RECT sub_rc = g_rcSidebarBrand;
            sub_rc.top = t_rc.bottom + Scale(4);
            SelectObject(mem_dc, g_fontCaption);
            SetTextColor(mem_dc, Palette::kTextSecondary);
            DrawTextW(mem_dc, L"音乐搜索与无损下载", -1, &sub_rc,
                      DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(mem_dc, old_f);
        }

        // 侧边栏分组小标题
        {
            HGDIOBJ old_f = SelectObject(mem_dc, g_fontSection);
            SetTextColor(mem_dc, Palette::kTextSecondary);
            DrawTextW(mem_dc, L"音源", -1, &g_rcSidebarSrcTitle,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            DrawTextW(mem_dc, L"网易云歌单", -1, &g_rcSidebarPlTitle,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(mem_dc, old_f);
        }

        // 音源动态状态摘要（支持两行自动换行）
        {
            HGDIOBJ old_f = SelectObject(mem_dc, g_fontCaption);
            SetTextColor(mem_dc, Palette::kTextSecondary);
            std::wstring status = BuildSourceStatusText();
            RECT st_rc = g_rcSourceStatus;
            DrawTextW(mem_dc, status.c_str(), -1, &st_rc,
                      DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(mem_dc, old_f);
        }

        // 主内容区上下文标题条
        {
            int pad = Scale(18);
            int right_limit = g_rcContentHeader.right - pad - Scale(96);

            HGDIOBJ old_f = SelectObject(mem_dc, g_fontHeader);
            SetTextColor(mem_dc, Palette::kTextPrimary);
            SIZE title_sz = {};
            GetTextExtentPoint32W(mem_dc, g_contentTitle.c_str(),
                                  (int)g_contentTitle.size(), &title_sz);
            int avail_title_w = right_limit - ((int)g_rcContentHeader.left + pad);
            int title_max_w = std::min((int)title_sz.cx + Scale(2),
                                       std::max(Scale(100), avail_title_w * 60 / 100));
            RECT title_rc = { g_rcContentHeader.left + pad, g_rcContentHeader.top,
                              g_rcContentHeader.left + pad + title_max_w, g_rcContentHeader.bottom };
            DrawTextW(mem_dc, g_contentTitle.c_str(), -1, &title_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            std::wstring sub = BuildContentSubtitle();
            SelectObject(mem_dc, g_fontCaption);
            SetTextColor(mem_dc, Palette::kTextSecondary);
            RECT sub_rc = { title_rc.right + Scale(12), g_rcContentHeader.top + Scale(1),
                            right_limit, g_rcContentHeader.bottom };
            if (sub_rc.right > sub_rc.left + Scale(20))
            {
                DrawTextW(mem_dc, sub.c_str(), -1, &sub_rc,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            SelectObject(mem_dc, old_f);
        }

        // 空状态视图（歌曲列表为空时居中呈现优雅指引或加载反馈）
        if (g_songs.empty())
        {
            int cx = (g_rcContentArea.left + g_rcContentArea.right) / 2;
            int cy = (g_rcContentArea.top + g_rcContentArea.bottom) / 2 - Scale(12);
            float badge_r = (float)Scale(28);
            DrawEmptyStateNoteIcon(g, (float)cx, (float)(cy - Scale(30)), badge_r);

            const wchar_t* empty_title = g_busy ? g_statusText.c_str() : L"搜索歌曲或导入歌单";
            const wchar_t* empty_hint = g_busy
                ? L"正在向音乐接口请求数据，请稍候...\n如需查看详细请求日志，可点击右上角「活动日志」或按 Ctrl+L。"
                : L"在顶部输入歌曲名或歌手按回车搜索，或在左侧边栏粘贴网易云歌单链接导入。\n"
                  L"双击歌曲可快速下载，按 Ctrl+L 可随时展开或收起活动日志。";

            HGDIOBJ old_f = SelectObject(mem_dc, g_fontHeader);
            SetTextColor(mem_dc, Palette::kTextPrimary);
            RECT t_rc = { g_rcContentArea.left + Scale(32), cy + Scale(10),
                          g_rcContentArea.right - Scale(32), cy + Scale(36) };
            DrawTextW(mem_dc, empty_title, -1, &t_rc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            SelectObject(mem_dc, g_fontCaption);
            SetTextColor(mem_dc, Palette::kTextSecondary);
            RECT hint_rc = { g_rcContentArea.left + Scale(40), cy + Scale(40),
                             g_rcContentArea.right - Scale(40), cy + Scale(84) };
            DrawTextW(mem_dc, empty_hint, -1, &hint_rc,
                      DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(mem_dc, old_f);
        }

        // 展开的活动日志抽屉标题栏
        if (g_logExpanded)
        {
            HGDIOBJ old_f = SelectObject(mem_dc, g_fontSection);
            SetTextColor(mem_dc, Palette::kTextSecondary);
            RECT hdr_rc = { g_sidebarWidth + 1 + Scale(18), g_logDrawerTop,
                            w - Scale(80), g_logDrawerTop + g_logDrawerHeaderH };
            DrawTextW(mem_dc, L"活动日志", -1, &hdr_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(mem_dc, old_f);
        }

        // 底部轻量状态条文本
        {
            HGDIOBJ old_f = SelectObject(mem_dc, g_fontCaption);
            SetTextColor(mem_dc, g_busy ? Palette::kTextPrimary : Palette::kTextSecondary);
            RECT st_rc = g_rcFooterStatus;
            DrawTextW(mem_dc, g_statusText.c_str(), -1, &st_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(mem_dc, old_f);
        }

        BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
        SelectObject(mem_dc, old_bmp);
        DeleteObject(bmp);
        DeleteDC(mem_dc);
        EndPaint(hwnd, &ps);
    }

    // ===========================
    // 列表填充与 CustomDraw
    // ===========================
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

        SyncSongsViewVisibility();
        UpdateDownloadActionState();
    }

    LRESULT HandleListCustomDraw(NMLVCUSTOMDRAW* cd)
    {
        switch (cd->nmcd.dwDrawStage)
        {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;

        case CDDS_ITEMPREPAINT:
            return CDRF_NOTIFYSUBITEMDRAW;

        case CDDS_SUBITEM | CDDS_ITEMPREPAINT:
        {
            bool odd = (cd->nmcd.dwItemSpec % 2) == 1;
            cd->clrTextBk = odd ? Palette::kTableStripe : Palette::kWindowBg;

            if (cd->iSubItem == 0)
            {
                cd->clrText = Palette::kTextTertiary;
                SelectObject(cd->nmcd.hdc, g_fontCaption);
                return CDRF_NEWFONT;
            }
            if (cd->iSubItem == 1)
            {
                cd->clrText = Palette::kTextPrimary;
                SelectObject(cd->nmcd.hdc, g_fontBodyBold);
                return CDRF_NEWFONT;
            }

            cd->clrText = Palette::kTextSecondary;
            SelectObject(cd->nmcd.hdc, g_fontBody);
            return CDRF_NEWFONT;
        }

        default:
            return CDRF_DODEFAULT;
        }
    }

    // ===========================
    // 核心业务逻辑（搜索、歌单导入、批量下载与重试）
    // ===========================
    void StartSearch()
    {
        if (g_busy) return;

        wchar_t buffer[1024] = {};
        GetWindowTextW(g_hEdit, buffer, 1024);
        std::wstring keyword = TrimWhitespace(buffer);

        if (keyword.empty())
        {
            AppendLog(L"错误: 请输入歌曲关键词。", true);
            ShowError(L"请输入歌曲关键词。");
            SetFocus(g_hEdit);
            return;
        }

        if (g_worker.joinable())
            g_worker.join();

        int source_index = SelectedSourceIndex();
        g_activeSearchSourceIndex = source_index;
        std::string source_id = gdmusic::kMusicSources[source_index].id;
        std::wstring source_label = gdmusic::kMusicSources[source_index].label;

        g_songs.clear();
        g_failedSongs.clear();
        ListView_DeleteAllItems(g_hList);
        g_contentTitle = L"搜索结果 · " + keyword;
        g_contentContext = source_label;
        SyncSongsViewVisibility();

        SetBusy(true);
        SetProgressState(ProgressMode::Marquee);
        SetStatus(L"正在搜索（" + source_label + L"）...");
        AppendLog(L"正在搜索 [" + source_label + L"]: " + keyword);
        if (!gdmusic::kMusicSources[source_index].available)
            AppendLog(L"提示: 该音源在官方文档中标记为暂未开放，仍将尝试搜索。");

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        g_currentCancel = cancel;
        HWND hwnd = g_hwnd;

        try
        {
            g_worker = std::thread([hwnd, keyword, source_id, cancel]()
            {
                gdmusic::SearchResult result;
                if (!cancel->load())
                {
                    result = gdmusic::search_songs(
                        gdmusic::utf8_from_wide(keyword), source_id);
                }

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
            SetProgressState(ProgressMode::Idle, 0);
            SetBusy(false);
            SetStatus(L"搜索失败");
            AppendLog(L"错误: 无法启动搜索线程。", true);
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
            AppendLog(L"错误: 请输入网易云歌单链接或歌单 ID。", true);
            ShowError(L"请输入网易云歌单链接或歌单 ID。");
            SetFocus(g_hPlaylistEdit);
            return;
        }

        std::string playlist_id = gdmusic::parse_netease_playlist_id(input);
        if (playlist_id.empty())
        {
            AppendLog(L"错误: 无法识别歌单 ID。", true);
            ShowError(L"无法识别歌单 ID，请粘贴网易云歌单链接或数字 ID。");
            SetFocus(g_hPlaylistEdit);
            return;
        }

        if (g_worker.joinable())
            g_worker.join();

        int netease_index = FindSourceIndexById("netease");
        if (netease_index >= 0)
        {
            g_activeSearchSourceIndex = netease_index;
            SelectSource(netease_index, false);
        }

        g_songs.clear();
        g_failedSongs.clear();
        ListView_DeleteAllItems(g_hList);
        g_contentTitle = L"网易云歌单";
        g_contentContext = L"网易云音乐";
        SyncSongsViewVisibility();

        SetBusy(true);
        SetProgressState(ProgressMode::Marquee);
        SetStatus(L"正在导入网易云歌单...");
        AppendLog(L"正在导入网易云歌单（固定使用网易云音乐源）: " + input);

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
            SetProgressState(ProgressMode::Idle, 0);
            SetBusy(false);
            SetStatus(L"导入歌单失败");
            AppendLog(L"错误: 无法启动歌单导入线程。", true);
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

    void StartDownload(bool download_all, bool retry_failed = false)
    {
        if (g_busy) return;

        std::vector<gdmusic::SongInfo> jobs;
        if (retry_failed)
        {
            if (g_failedSongs.empty())
            {
                AppendLog(L"没有需要重试的失败歌曲。");
                return;
            }
            jobs = g_failedSongs;
        }
        else if (download_all)
        {
            if (g_songs.empty())
            {
                AppendLog(L"错误: 当前列表为空，无法批量下载。", true);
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
                AppendLog(L"错误: 请先在列表中选择一首或多首歌曲。", true);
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

        g_failedSongs.clear();
        SetBusy(true);
        SetProgressState(ProgressMode::Marquee);

        std::wstring download_source = SourceLabelForId(jobs[0].source);
        if (retry_failed)
        {
            SetStatus(L"正在重试失败歌曲 (" + std::to_wstring(jobs.size()) + L" 首)...");
            AppendLog(L"开始重试失败歌曲: 共 " + std::to_wstring(jobs.size())
                      + L" 首 (" + quality_label + L")");
        }
        else if (jobs.size() == 1)
        {
            SetStatus(L"正在获取下载链接...");
            AppendLog(L"开始下载 [" + download_source + L"]: "
                      + jobs[0].name + L" - " + jobs[0].artist
                      + L" (" + quality_label + L")");
        }
        else
        {
            SetStatus(L"正在准备批量下载 (" + std::to_wstring(jobs.size()) + L" 首)...");
            AppendLog(L"开始批量下载 [" + download_source + L"]: 共 "
                      + std::to_wstring(jobs.size()) + L" 首 ("
                      + quality_label + L")");
        }

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        g_currentCancel = cancel;
        HWND hwnd = g_hwnd;

        try
        {
            g_worker = std::thread([hwnd, jobs = std::move(jobs), br, music_dir,
                                    cancel, retry_failed]() mutable
            {
                BatchDownloadResult batch;
                batch.songs = std::move(jobs);
                batch.retry_mode = retry_failed;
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
            SetProgressState(ProgressMode::Idle, 0);
            SetBusy(false);
            SetStatus(L"下载失败");
            AppendLog(L"错误: 无法启动下载线程。", true);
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
                AppendLog(L"错误: " + message, true);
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
            AppendLog(L"错误: " + message, true);
            ShowError(message);
        }
    }

    // ===========================
    // 异步完成回调
    // ===========================
    void HandleSearchDone(gdmusic::SearchResult* result)
    {
        if (g_worker.joinable())
            g_worker.join();
        g_currentCancel.reset();

        SetProgressState(ProgressMode::Idle, 0);
        SetBusy(false);

        int source_index = g_activeSearchSourceIndex;
        if (result->ok)
        {
            g_songs = std::move(result->songs);
            PopulateList();
            SetSourceState(source_index, SourceAvailabilityState::Available,
                           L"上次搜索成功");

            std::wstring message = L"搜索完成，共找到 "
                                 + std::to_wstring(g_songs.size()) + L" 首歌曲。";
            SetStatus(message);
            AppendLog(message);
        }
        else
        {
            g_songs.clear();
            ListView_DeleteAllItems(g_hList);
            SyncSongsViewVisibility();
            UpdateDownloadActionState();

            std::wstring error = result->error.empty() ? L"搜索失败" : result->error;
            SourceAvailabilityState state = SourceAvailabilityState::Unknown;
            if (source_index >= 0 && source_index < (int)g_sourceStates.size())
                state = g_sourceStates[(size_t)source_index];

            bool busy_error =
                error.find(L"429") != std::wstring::npos ||
                error.find(L"503") != std::wstring::npos ||
                error.find(L"超时") != std::wstring::npos ||
                error.find(L"无法连接") != std::wstring::npos ||
                error.find(L"无法解析") != std::wstring::npos ||
                error.find(L"网络错误") != std::wstring::npos ||
                error.find(L"服务器繁忙") != std::wstring::npos;
            bool rejected = error.find(L"HTTP 4") != std::wstring::npos;
            bool not_found = error.find(L"未找到") != std::wstring::npos;

            if (busy_error)
            {
                state = SourceAvailabilityState::Busy;
                SetSourceState(source_index, state, L"上次请求失败，请稍后重试");
            }
            else if (rejected)
            {
                state = SourceAvailabilityState::Unavailable;
                SetSourceState(source_index, state, L"上次请求被拒绝");
            }
            else if (not_found)
            {
                SetSourceState(source_index, state, L"上次搜索未找到歌曲");
            }
            else
            {
                SetSourceState(source_index, state, L"上次搜索失败");
            }

            SetStatus(L"搜索失败");
            AppendLog(L"搜索失败: " + error, true);
            ShowError(error);
        }

        delete result;
    }

    void HandlePlaylistDone(gdmusic::PlaylistResult* result)
    {
        if (g_worker.joinable())
            g_worker.join();
        g_currentCancel.reset();

        SetProgressState(ProgressMode::Idle, 0);
        SetBusy(false);

        if (result->ok)
        {
            g_songs = std::move(result->songs);
            std::wstring playlist_name = result->name.empty()
                ? L"网易云歌单"
                : result->name;
            g_contentTitle = L"歌单 · " + playlist_name;
            g_contentContext = L"网易云音乐";
            PopulateList();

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
            SyncSongsViewVisibility();
            UpdateDownloadActionState();

            std::wstring error = result->error.empty() ? L"导入歌单失败" : result->error;
            SetStatus(L"导入歌单失败");
            AppendLog(L"导入歌单失败: " + error, true);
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
            std::wstring fallback = L"提示: 请求无损音质，但上游未提供无损资源";
            if (result.ext == L".mp3")
                fallback += L"，已回退为 MP3 保存。";
            else if (result.transcoded && result.ext == L".flac")
                fallback += L"，已将原始音频转换为 FLAC 保存。";
            else
                fallback += L"，已按实际格式保存。";
            AppendLog(fallback);
        }

        if (result.ext == L".flac")
        {
            if (result.transcoded)
            {
                std::wstring message = L"实际格式: FLAC（由 ";
                message += result.source_ext.empty() ? L"原始音频" : result.source_ext;
                message += L" 转换，可直接播放），已写入 Vorbis Comment 标签。";
                AppendLog(message);
            }
            else
            {
                AppendLog(L"实际格式: FLAC，已写入 Vorbis Comment 标签。");
            }
        }
        else if (result.ext == L".mp3")
        {
            AppendLog(L"实际格式: MP3，已写入 ID3v2.3 标签。");
        }
        else
        {
            std::wstring message = L"实际格式: ";
            message += result.ext.empty() ? L"未知" : result.ext;
            message += L"（原始可播放格式，未写入标签）。";
            AppendLog(message);
        }

        if (!result.format_warning.empty())
            AppendLog(L"提示: " + result.format_warning);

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
                SetProgressState(ProgressMode::Marquee);
                SetStatus(L"正在获取下载链接...");
            }
            else
            {
                int base_pos = (int)(((uint64_t)(info->current_index - 1) * 1000)
                                     / (uint64_t)info->total_count);
                SetProgressState(ProgressMode::Determinate, base_pos);
                SetStatus(L"正在获取第 " + std::to_wstring(info->current_index)
                          + L"/" + std::to_wstring(info->total_count)
                          + L" 首下载链接: " + info->song_name);
            }
        }
        else if (info->overall_permille < 0)
        {
            SetProgressState(ProgressMode::Marquee);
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
            int position = std::clamp(info->overall_permille, 0, 1000);
            SetProgressState(ProgressMode::Determinate, position);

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

        int success = 0;
        int failed = 0;
        const bool single = batch->songs.size() == 1;
        const size_t count = std::min(batch->songs.size(), batch->results.size());
        std::vector<gdmusic::SongInfo> failed_songs;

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
                failed_songs.push_back(song);
                std::wstring error = result.error.empty() ? L"下载失败" : result.error;
                if (single)
                    AppendLog(L"下载失败: " + error, true);
                else
                    AppendLog(L"下载失败 (" + song.name + L"): " + error, true);
            }
        }

        g_failedSongs = std::move(failed_songs);
        SetBusy(false);

        if (batch->retry_mode)
        {
            if (failed == 0)
            {
                SetProgressState(ProgressMode::Determinate, 1000);
                std::wstring summary = L"重试完成: 成功 "
                                     + std::to_wstring(success) + L" 首。";
                SetStatus(success == 1 ? L"重试完成" : summary);
                AppendLog(summary);
            }
            else
            {
                SetProgressState(ProgressMode::Determinate, success > 0 ? 1000 : 0);
                std::wstring summary = L"重试完成: 成功 "
                                     + std::to_wstring(success) + L" 首，仍有 "
                                     + std::to_wstring(failed) + L" 首失败。";
                SetStatus(summary);
                AppendLog(summary, true);
                AppendLog(L"失败歌曲已保留，可再次点击「重试」。");
                ShowError(summary);
            }
        }
        else if (!single)
        {
            if (failed == 0)
            {
                SetProgressState(ProgressMode::Determinate, 1000);
                std::wstring summary = L"批量下载完成: 成功 "
                                     + std::to_wstring(success) + L" 首。";
                SetStatus(summary);
                AppendLog(summary);
            }
            else
            {
                SetProgressState(ProgressMode::Determinate, success > 0 ? 1000 : 0);
                std::wstring summary = L"批量下载完成: 成功 "
                                     + std::to_wstring(success) + L" 首，失败 "
                                     + std::to_wstring(failed) + L" 首。";
                SetStatus(summary);
                AppendLog(summary, true);
                AppendLog(L"失败歌曲已保留，可点击「重试」再次尝试。");
                ShowError(summary);
            }
        }
        else
        {
            if (success > 0)
            {
                SetProgressState(ProgressMode::Determinate, 1000);
                SetStatus(L"下载完成");
            }
            else
            {
                SetProgressState(ProgressMode::Idle, 0);
                SetStatus(L"下载失败");
                AppendLog(L"失败歌曲已保留，可点击「重试」再次尝试。", true);
                std::wstring error = batch->results.empty() ||
                                     batch->results[0].error.empty()
                    ? L"下载失败"
                    : batch->results[0].error;
                ShowError(error);
            }
        }

        delete batch;
    }

    // ===========================
    // 主窗口过程
    // ===========================
    LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        switch (message)
        {
        case WM_CREATE:
        {
            g_hwnd = hwnd;
            g_dpi = QueryDpiForWindow(hwnd);
            ApplyModernWindowChrome(hwnd);
            if (!CreateControls(hwnd))
                return -1;

            ApplyUiFonts();
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            LayoutControls(rc.right, rc.bottom);

            AppendLog(L"GDmusic 已就绪。可搜索歌曲、导入网易云歌单，或批量下载。");
            std::wstring available_sources;
            for (int i = 0; i < gdmusic::kMusicSourceCount; ++i)
            {
                if (!gdmusic::kMusicSources[i].available) continue;
                if (!available_sources.empty()) available_sources += L"、";
                available_sources += gdmusic::kMusicSources[i].label;
            }
            AppendLog(L"当前标为可用音源: " + available_sources
                      + L"；其余暂未开放，实际以搜索为准。");
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            PaintMainWindow(hwnd);
            return 0;

        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED)
            {
                LayoutControls(LOWORD(lparam), HIWORD(lparam));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_GETMINMAXINFO:
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize.x = Scale(980);
            info->ptMinTrackSize.y = Scale(620);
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
            ApplyUiFonts();
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            LayoutControls(rc.right, rc.bottom);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN:
        {
            POINT pt = { (short)LOWORD(lparam), (short)HIWORD(lparam) };
            if (!g_busy && PtInRect(&g_rcSearchBox, pt) && g_hEdit)
            {
                SetFocus(g_hEdit);
                return 0;
            }
            if (!g_busy && PtInRect(&g_rcPlaylistBox, pt) && g_hPlaylistEdit)
            {
                SetFocus(g_hPlaylistEdit);
                return 0;
            }
            break;
        }

        case WM_DRAWITEM:
            DrawModernButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;

        case WM_CTLCOLOREDIT:
        {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            HWND ctrl = reinterpret_cast<HWND>(lparam);
            if (ctrl == g_hEdit || ctrl == g_hPlaylistEdit)
            {
                SetTextColor(hdc, g_busy ? Palette::kTextDisabled : Palette::kTextPrimary);
                SetBkColor(hdc, g_busy ? Palette::kInputBgDisabled : Palette::kInputBg);
                return (LRESULT)(g_busy ? g_brInputDisabledBg : g_brInputBg);
            }
            break;
        }

        case WM_CTLCOLORSTATIC:
        {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            HWND ctrl = reinterpret_cast<HWND>(lparam);
            if (ctrl == g_hLog)
            {
                SetTextColor(hdc, Palette::kTextSecondary);
                SetBkColor(hdc, Palette::kLogBg);
                return (LRESULT)g_brLogBg;
            }
            if (ctrl == g_hEdit || ctrl == g_hPlaylistEdit)
            {
                SetTextColor(hdc, Palette::kTextDisabled);
                SetBkColor(hdc, Palette::kInputBgDisabled);
                return (LRESULT)g_brInputDisabledBg;
            }
            break;
        }

        case WM_COMMAND:
        {
            int id = LOWORD(wparam);
            int code = HIWORD(wparam);
            if ((id == IDC_EDIT_KEYWORD || id == IDC_EDIT_PLAYLIST) &&
                (code == EN_SETFOCUS || code == EN_KILLFOCUS))
            {
                InvalidateMainRect(id == IDC_EDIT_KEYWORD ? g_rcSearchBox : g_rcPlaylistBox);
                return 0;
            }

            switch (id)
            {
            case IDC_BTN_SEARCH:
                if (code == BN_CLICKED) StartSearch();
                return 0;
            case IDC_BTN_IMPORT:
                if (code == BN_CLICKED) StartPlaylistImport();
                return 0;
            case IDC_BTN_DOWNLOAD:
                if (code == BN_CLICKED) StartDownload(false);
                return 0;
            case IDC_BTN_DOWNLOAD_ALL:
                if (code == BN_CLICKED) StartDownload(true);
                return 0;
            case IDC_BTN_RETRY:
                if (code == BN_CLICKED) StartDownload(false, true);
                return 0;
            case IDC_BTN_OPEN:
                if (code == BN_CLICKED) OpenMusicFolder();
                return 0;
            case IDC_BTN_TOGGLE_LOG:
                if (code == BN_CLICKED) ToggleLogDrawer();
                return 0;
            case IDC_BTN_CLEAR_LOG:
                if (code == BN_CLICKED) ClearLog();
                return 0;
            default:
                break;
            }
            break;
        }

        case WM_APP_SOURCE_SELECTED:
            if (!g_busy)
                SelectSource((int)wparam, true);
            return 0;

        case WM_NOTIFY:
        {
            auto* header = reinterpret_cast<NMHDR*>(lparam);
            if (header->hwndFrom == g_hList)
            {
                if (header->code == NM_DBLCLK)
                {
                    StartDownload(false);
                    return 0;
                }
                if (header->code == LVN_ITEMCHANGED)
                {
                    auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lparam);
                    if ((nmlv->uChanged & LVIF_STATE) &&
                        ((nmlv->uNewState ^ nmlv->uOldState) & LVIS_SELECTED))
                    {
                        UpdateDownloadActionState();
                    }
                    return 0;
                }
                if (header->code == NM_CUSTOMDRAW)
                {
                    return HandleListCustomDraw(reinterpret_cast<NMLVCUSTOMDRAW*>(lparam));
                }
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
            DestroyUiResources();
            break;

        default:
            break;
        }

        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

    bool RegisterCustomClasses(HINSTANCE instance)
    {
        WNDCLASSEXW src_wc = {};
        src_wc.cbSize = sizeof(src_wc);
        src_wc.style = CS_HREDRAW | CS_VREDRAW;
        src_wc.lpfnWndProc = SourceListProc;
        src_wc.hInstance = instance;
        src_wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        src_wc.lpszClassName = kSourceListClass;
        if (!RegisterClassExW(&src_wc))
            return false;

        WNDCLASSEXW prog_wc = {};
        prog_wc.cbSize = sizeof(prog_wc);
        prog_wc.style = CS_HREDRAW | CS_VREDRAW;
        prog_wc.lpfnWndProc = ProgressBarProc;
        prog_wc.hInstance = instance;
        prog_wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        prog_wc.lpszClassName = kProgressClass;
        if (!RegisterClassExW(&prog_wc))
            return false;

        return true;
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command)
{
    Gdiplus::GdiplusStartupInput gdip_input;
    if (Gdiplus::GdiplusStartup(&g_gdiplusToken, &gdip_input, nullptr) != Gdiplus::Ok)
        return 1;

    INITCOMMONCONTROLSEX controls = {};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&controls);

    if (!RegisterCustomClasses(instance))
    {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        return 1;
    }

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
    wc.hbrBackground = nullptr;
    wc.lpszClassName = class_name;

    if (!RegisterClassExW(&wc))
    {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        return 1;
    }

    UINT system_dpi = QuerySystemDpi();
    RECT window_rect = { 0, 0, MulDiv(1140, (int)system_dpi, 96),
                         MulDiv(760, (int)system_dpi, 96) };
    AdjustWindowRectEx(&window_rect, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_CONTROLPARENT);

    HWND hwnd = CreateWindowExW(
        WS_EX_CONTROLPARENT,
        class_name,
        L"GDmusic",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        window_rect.right - window_rect.left,
        window_rect.bottom - window_rect.top,
        nullptr, nullptr, instance, nullptr);

    if (!hwnd)
    {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        return 1;
    }

    ShowWindow(hwnd, show_command);
    UpdateWindow(hwnd);
    SetFocus(g_hEdit);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (msg.message == WM_KEYDOWN)
        {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl && (msg.wParam == 'F' || msg.wParam == 'f'))
            {
                if (!g_busy && g_hEdit)
                {
                    SetFocus(g_hEdit);
                    SendMessageW(g_hEdit, EM_SETSEL, 0, -1);
                }
                continue;
            }
            if (ctrl && (msg.wParam == 'L' || msg.wParam == 'l'))
            {
                ToggleLogDrawer();
                continue;
            }

            // 关键词框回车触发搜索，歌单框回车触发导入
            if (msg.wParam == VK_RETURN)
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
        }

        if (!IsDialogMessageW(hwnd, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    Gdiplus::GdiplusShutdown(g_gdiplusToken);
    return (int)msg.wParam;
}
