// main_win32.cpp - G Tool, Windows GUI
//
// G Tool is G Tool's twin for Gameloft's racing games: the same window,
// the same profile picker and loading screen, the same tree, search, viewer
// and exports - and nothing that writes into the game. It shows the game's
// models and textures and exports them; it never imports or edits.
//
//  * Choose a game, then point at its files; they are indexed where they are.
//  * Tree   -> assets under their real in-game paths.
//  * Select -> a texture is previewed, a model opens in the 3D viewer.
//  * Double-click an asset -> Save As; the file-type dropdown picks the
//             format (FBX / OBJ / GLB for models, PNG / JPG / BMP / TGA / DDS
//             for textures).
//  * Ctrl / Shift + click, or a folder -> export many at once.
//  * Options -> Dark / Light theme, remembered between runs.
//
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <mutex>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <objbase.h>
#include <uxtheme.h>
#include <GL/gl.h>
#include <string>
#include <sstream>
#include <vector>
#include <map>
#include <unordered_map>
#include <set>
#include <array>
#include <atomic>
#include <algorithm>
#include <functional>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <cstdarg>
#include <cstring>
#include <memory>

#include "gt.h"
#include "resource.h"

#ifdef _MSC_VER
#  pragma comment(lib, "comctl32.lib")
#  pragma comment(lib, "comdlg32.lib")
#  pragma comment(lib, "shell32.lib")
#  pragma comment(lib, "ole32.lib")
#  pragma comment(lib, "uxtheme.lib")
#  pragma comment(lib, "opengl32.lib")
#endif

using gt::Bytes;

// ----------------------------------------------------------------- state

// Height of the text block under the preview: the asset, its size, the file it
// comes from and what the reader had to say, without the last lines cut off.
static const int kInfoH = 135;

// A row in the tree. The bytes are not here: `lib` is the index into the
// library, which produces them on demand.
struct Entry {
    std::string path;      // in-game path
    size_t lib = 0;        // index into g_lib.entries
    size_t size = 0;
    std::string kind;
    std::string cat;       // the quick filters' group: car, track, music, sound ... ("" none)
    uint64_t time = 0;     // the file's date on disk (its archive's, inside one)
};

enum {
    IDC_TREE = 1001,
    IDC_STATUS,
    IDC_POSX,
    IDC_POSY,
    IDC_POSZ,
    IDC_POSLABEL,
    IDC_LODCOMBO,
    IDC_RESETVIEW,
    IDC_TEXTURED,
    IDC_VCOLORS,
    IDC_HELPERS,
    IDC_TEXTVIEW,
    IDC_MEDIA_PLAY,
    IDC_MEDIA_STOP,
    IDC_MEDIA_SEEK,
    IDC_MEDIA_TIME,
    IDC_MEDIA_LOOP,
    IDC_ANIM_PLAY,
    IDC_ANIM_PICK,
    IDC_ANIM_SEEK,
    IDC_ANIM_TIME,
    IDC_ANIM_LOOP,
    IDC_SORT_NAME,
    IDC_SORT_EXT,
    IDC_SORT_SIZE,
    IDC_SORT_DATE,
    IDC_SEARCH,
    IDC_SEARCHLABEL,
    IDC_PROGRESS,
    IDC_TB_OPEN,
    IDC_TB_EXPORT,
    IDC_TB_FILTER,
    IDC_TB_OPTIONS,
    ID_FILE_OPEN = 2001,
    ID_FILE_GAME,
    ID_TOOLS_SHOW_SOURCE,
    ID_FILE_CONVERT,
    ID_FILE_EXPORT_SELECTED,
    ID_FILE_EXIT,
    ID_VIEW_ALL,
    ID_VIEW_TEX,
    ID_VIEW_MODEL,
    ID_VIEW_DATA,
    ID_VIEW_MEDIA,
    ID_FIND_CARS,
    ID_FIND_TRACKS,
    ID_FIND_MUSIC,
    ID_FIND_SOUNDS,
    ID_FIND_MOVIES,
    ID_FIND_SHADERS,
    ID_THEME_DARK,
    ID_THEME_LIGHT,
    ID_HELP_ABOUT,
    ID_HELP_CHECK,
    ID_FILE_EXTRACT_SELECTED,
    ID_FILE_EXTRACT_ALL,
    WM_APP_DONE = WM_APP + 1,
    WM_APP_PROGRESS = WM_APP + 2,
    WM_APP_STARTUP = WM_APP + 3,
    WM_APP_EXPORTED = WM_APP + 4,
    ID_CTX_CONVERT = 2900,
    ID_CTX_SAVE,
    ID_CTX_SEL_CONVERT,
    ID_CTX_RAW,
    ID_CTX_RAW_DIR,
    ID_CTX_SEL_RAW,
};

// ----------------------------------------------------------------- theme

struct Palette {
    COLORREF windowBg;
    COLORREF controlBg;
    COLORREF text;
    COLORREF dimText;
    COLORREF line;
    COLORREF previewBg;
};

static const Palette kLight = {
    RGB(0xF5, 0xF5, 0xF7),   // windowBg
    RGB(0xFF, 0xFF, 0xFF),   // controlBg
    RGB(0x1A, 0x1A, 0x1A),   // text
    RGB(0x5A, 0x5A, 0x60),   // dimText
    RGB(0xD0, 0xD0, 0xD6),   // line
    RGB(0xEC, 0xEC, 0xF0),   // previewBg
};
static const Palette kDark = {
    RGB(0x1B, 0x1B, 0x1F),
    RGB(0x26, 0x26, 0x2C),
    RGB(0xEC, 0xEC, 0xF0),
    RGB(0xA0, 0xA0, 0xAA),
    RGB(0x3A, 0x3A, 0x42),
    RGB(0x18, 0x18, 0x1C),
};

static bool g_dark = false;
static HBRUSH g_bgBrush = nullptr;
static HBRUSH g_controlBrush = nullptr;

static const Palette& pal() { return g_dark ? kDark : kLight; }

static HINSTANCE g_inst;
static HWND g_main, g_tree, g_status, g_searchBox, g_searchLabel, g_progress;
static std::set<HTREEITEM> g_multi;      // the rows picked with Ctrl / Shift + click
static HTREEITEM g_anchor = nullptr;     // where a Shift + click range starts
// the column strip over the tree, Total Commander style: click to sort,
// click again to turn the order round
static HWND g_sortBtn[4];
static int g_sortKey = 0;          // 0 name, 1 extension, 2 size, 3 date
static bool g_sortDesc = false;
// the Frosty-style tool buttons beside it: open a game, export, the asset
// filter and the options
static HWND g_tbOpen, g_tbExport, g_tbFilter, g_tbOptions;
static HIMAGELIST g_treeImages;
static HFONT g_treeFont, g_headerFont;

// ---- the tool's own message box, in the theme the user picked (the system
// one is always light). Every MessageBoxW below goes through it. ----
static void ttDrawButton(const DRAWITEMSTRUCT* d, bool active);
static void toolTitleBar(HWND h, bool dark);
static void themeTitleBar(HWND h, bool dark) { toolTitleBar(h, dark); }
struct MsgBoxState {
    std::wstring text;
    HICON icon = nullptr;
    std::vector<std::pair<HWND, int>> buttons;     // button, result
    int result = 0, defaultResult = 0, cancelResult = 0;
    bool done = false;
    RECT textRect = {0, 0, 0, 0};
};
static LRESULT CALLBACK msgBoxProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MsgBoxState* st = (MsgBoxState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        break;
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH b = CreateSolidBrush(pal().windowBg);
        FillRect((HDC)wp, &rc, b);
        DeleteObject(b);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (st) {
            if (st->icon) DrawIconEx(dc, 20, 20, st->icon, 32, 32, 0, nullptr, DI_NORMAL);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, pal().text);
            HGDIOBJ of = SelectObject(dc, g_treeFont ? g_treeFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            RECT r = st->textRect;
            DrawTextW(dc, st->text.c_str(), -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, of);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)lp;
        bool isDefault = false;
        if (st) for (auto& b : st->buttons) if (b.first == d->hwndItem && b.second == st->defaultResult) isDefault = true;
        ttDrawButton(d, isDefault);
        return TRUE;
    }
    case WM_COMMAND:
        if (st) for (auto& b : st->buttons)
            if ((HWND)lp == b.first) { st->result = b.second; st->done = true; DestroyWindow(hwnd); return 0; }
        break;
    case WM_CLOSE:
        if (st) { st->result = st->cancelResult; st->done = true; }
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static int themedMessageBox(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = msgBoxProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = L"GToolMessage";
        RegisterClassW(&wc);
        registered = true;
    }
    MsgBoxState st;
    st.text = text ? text : L"";
    UINT kind = type & 0x0F, iconKind = type & 0xF0;
    std::vector<std::pair<const wchar_t*, int>> labels;
    switch (kind) {
    case MB_OKCANCEL:        labels = { {L"OK", IDOK}, {L"Cancel", IDCANCEL} }; st.cancelResult = IDCANCEL; break;
    case MB_YESNOCANCEL:     labels = { {L"Yes", IDYES}, {L"No", IDNO}, {L"Cancel", IDCANCEL} }; st.cancelResult = IDCANCEL; break;
    case MB_YESNO:           labels = { {L"Yes", IDYES}, {L"No", IDNO} }; st.cancelResult = IDNO; break;
    case MB_RETRYCANCEL:     labels = { {L"Retry", IDRETRY}, {L"Cancel", IDCANCEL} }; st.cancelResult = IDCANCEL; break;
    default:                 labels = { {L"OK", IDOK} }; st.cancelResult = IDOK; break;
    }
    size_t def = (type & MB_DEFBUTTON3) ? 2 : (type & MB_DEFBUTTON2) ? 1 : 0;
    if (def >= labels.size()) def = 0;
    st.defaultResult = labels[def].second;
    LPCWSTR iconId = iconKind == MB_ICONERROR ? IDI_ERROR : iconKind == MB_ICONWARNING ? IDI_WARNING :
                     iconKind == MB_ICONQUESTION ? IDI_QUESTION : iconKind == MB_ICONINFORMATION ? IDI_INFORMATION : nullptr;
    if (iconId) st.icon = LoadIcon(nullptr, iconId);
    if (iconKind == MB_ICONERROR) MessageBeep(MB_ICONERROR);
    else if (iconKind == MB_ICONWARNING) MessageBeep(MB_ICONWARNING);

    // measure the text: up to 520 px wide
    HDC sdc = GetDC(nullptr);
    HGDIOBJ of = SelectObject(sdc, g_treeFont ? g_treeFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
    RECT tr = { 0, 0, 520, 0 };
    DrawTextW(sdc, st.text.c_str(), -1, &tr, DT_CALCRECT | DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(sdc, of);
    ReleaseDC(nullptr, sdc);
    int textX = st.icon ? 68 : 24, btnW = 92, btnH = 30, gap = 8;
    int btnRow = (int)labels.size() * btnW + ((int)labels.size() - 1) * gap;
    int cw = std::max(textX + (int)(tr.right - tr.left) + 24, btnRow + 48);
    cw = std::max(cw, 300);
    int textH = std::max((int)(tr.bottom - tr.top), st.icon ? 32 : 0);
    int ch = 22 + textH + 22 + btnH + 18;
    st.textRect = { textX, 22, cw - 20, 22 + textH + 4 };
    RECT wr = { 0, 0, cw, ch };
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU, ex = WS_EX_DLGMODALFRAME;
    AdjustWindowRectEx(&wr, style, FALSE, ex);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    RECT pr;
    HWND parent = owner && IsWindow(owner) ? owner : nullptr;
    if (parent) GetWindowRect(parent, &pr);
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &pr, 0);
    int x = pr.left + ((pr.right - pr.left) - ww) / 2, y = pr.top + ((pr.bottom - pr.top) - wh) / 3;
    HWND hwnd = CreateWindowExW(ex, L"GToolMessage", caption ? caption : L"G Tool", style,
                                x, y, ww, wh, parent, nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd) return st.cancelResult;
    toolTitleBar(hwnd, g_dark);
    int bx = cw - 20 - btnRow, by = ch - 18 - btnH;
    for (size_t i = 0; i < labels.size(); ++i) {
        HWND b = CreateWindowExW(0, L"BUTTON", labels[i].first, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                 bx + (int)i * (btnW + gap), by, btnW, btnH, hwnd, (HMENU)(INT_PTR)(100 + i),
                                 GetModuleHandleW(nullptr), nullptr);
        SendMessageW(b, WM_SETFONT, (WPARAM)(g_headerFont ? g_headerFont : GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        st.buttons.push_back({ b, labels[i].second });
    }
    if (parent) EnableWindow(parent, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetFocus(st.buttons[def].first);
    MSG m;
    while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && (m.hwnd == hwnd || IsChild(hwnd, m.hwnd))) {
            if (m.wParam == VK_ESCAPE) { st.result = st.cancelResult; st.done = true; DestroyWindow(hwnd); break; }
            if (m.wParam == VK_RETURN) {
                int r = st.defaultResult;
                HWND f = GetFocus();
                for (auto& b : st.buttons) if (b.first == f) r = b.second;
                st.result = r; st.done = true; DestroyWindow(hwnd); break;
            }
        }
        if (IsDialogMessageW(hwnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (parent) { EnableWindow(parent, TRUE); SetActiveWindow(parent); }
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    return st.result ? st.result : st.cancelResult;
}
#define MessageBoxW themedMessageBox
static const gt::Image* resourceImage(int id);
static int treeIconFor(const std::string& path);
static void drawImageAlpha(HDC hdc, const gt::Image& img, int x, int y, int w, int h, COLORREF over);
static std::vector<Entry> g_all;
static unsigned g_allGen = 1;
static std::vector<std::pair<const gt::GameProfile*, std::string>> g_pendingOpen;   // GTOOL_OPEN          // bumped whenever g_all is refilled or swapped
static bool g_indexing = false;        // from startIndexThread until WM_APP_DONE
static gt::Library g_lib;
static const gt::GameProfile* g_profile = nullptr;
static std::string g_gameFolder;
static std::map<HTREEITEM, int> g_itemToEntry;
static std::map<HTREEITEM, std::string> g_itemToDir;   // folder rows -> their path
static std::string g_filter = "all";
// What is typed in the search box above the tree, lower-cased once so the
// filter does not lower-case every path on every keystroke.
static std::string g_search;
static const UINT_PTR IDT_SEARCH = 42;
static std::atomic<bool> g_busy{false};

// How far indexing has got, 0..1000, or -1 before anything is known. The
// worker writes it and the window reads it when the text arrives, so the bar
// and the words it sits next to always describe the same moment.
static std::atomic<int> g_progressPermille{-1};

static void postProgress(const std::string& text) {
    std::string* copy = new std::string(text);
    if (!PostMessageW(g_main, WM_APP_PROGRESS, 0, (LPARAM)copy)) delete copy;
}

static void postProgress(const std::string& text, size_t done, size_t total) {
    g_progressPermille.store(total ? (int)((done * 1000) / total) : -1);
    postProgress(text);
}

// preview
static gt::Image g_preview;
static std::string g_previewText;
static RECT g_previewRect{};

// 3D viewer - shares the preview pane; the model replaces the still image
static gt::Model g_viewModel;
static gt::RenderView g_view;
static int g_wireMode = 0;                             // the wireframe, kept model to model
// the texture view: 0 = fit the pane, else pixels per texel; its slide; and
// which channel it shows (0 colour, 1 red, 2 green, 3 blue, 4 alpha, 5 no alpha)
static float g_texZoom = 0;
static int g_texPanX = 0, g_texPanY = 0;
static int g_texChannel = 0;
static std::string g_viewPath;                         // the asset the viewer shows
static std::vector<gt::Image> g_viewTexStore;          // one per distinct texture
static std::vector<const gt::Image*> g_viewTextures;   // one per mesh, may be null
static std::map<std::string, int> g_texCache;          // texture ref -> g_viewTexStore
static gt::Image g_viewFrame;
static bool g_viewActive = false;
static bool g_viewDirty = true;
// the OpenGL view (see the GPU viewer section)
static HWND g_glWnd = nullptr;
static HDC g_glDC = nullptr;
static HGLRC g_glRC = nullptr;
static bool g_glOk = false;
static std::vector<GLuint> g_glTex;        // one per g_viewTexStore image
static std::vector<gt::AlphaStats> g_glTexAlpha;   // and how clear each one is
static GLuint g_glLists = 0;
static size_t g_glListCount = 0;
static bool g_glListsDirty = true;
static bool g_glListsWithColour = false;
static GLuint g_glFont = 0;
static void glFreeModel();
static void glUploadTextures();
static RECT g_viewRect{};        // where the model is drawn
static RECT g_viewBarRect{};     // the strip of controls under it
static HWND g_posLabel, g_posX, g_posY, g_posZ, g_lodCombo, g_resetBtn, g_texCheck, g_vcolCheck;
static HWND g_helperCheck;       // the collision hull and the ground shadow card, off by default

static int g_dragMode = 0;       // 0 none, 1 orbit, 2 pan, 3 move the model, 4 slide the texture
static POINT g_dragFrom{};
static const UINT_PTR IDT_FLY = 45;
static DWORD g_flyLast = 0;      // flying through a track: the last step's time
static int g_dragTravel = 0;     // how far the pointer went: a right click that stays put opens the parts menu
static bool g_suppressPosEdit = false;

// text view - a data asset (.tx and other text) is shown as text
static HWND g_textBox;
static bool g_textActive = false;

// ----------------------------------------------------------------- helpers

static std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
static std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// ---- log file -------------------------------------------------------------
//
// A tool that cannot be run on the machine it is written on needs to say
// where it got to. Every step of opening a game is logged next to the exe, and
// a crash logs the fault address, so one file turns "it crashed" into a line
// number.
static std::string logPath() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring w(buf, n);
    size_t slash = w.find_last_of(L"\\/");
    if (slash != std::wstring::npos) w.erase(slash);
    return narrow(w) + "\\GTool.log";
}

static void logLine(const char* fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);

    SYSTEMTIME st;
    GetLocalTime(&st);
    FILE* f = gt::openFile(logPath(), "a");
    if (!f) return;
    fprintf(f, "%02d:%02d:%02d.%03d  %s\n", st.wHour, st.wMinute, st.wSecond,
            st.wMilliseconds, text);
    fclose(f);
}

static LONG WINAPI crashHandler(EXCEPTION_POINTERS* ep) {
    if (ep && ep->ExceptionRecord) {
        logLine("CRASH code 0x%08lX at %p",
                (unsigned long)ep->ExceptionRecord->ExceptionCode,
                ep->ExceptionRecord->ExceptionAddress);
    } else {
        logLine("CRASH (no record)");
    }
    MessageBoxW(nullptr,
        L"G Tool hit a bug and has to close.\n\n"
        L"GTool.log, next to the program, says where it got to. "
        L"Sending that file makes the fault findable.",
        L"G Tool", MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void setStatus(const std::string& s) {
    SetWindowTextW(g_status, widen(s).c_str());
}

// ---- theme persistence (HKCU\Software\GTool\DarkTheme) ----

static void loadThemePref() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\GTool", 0, KEY_READ, &k)
        == ERROR_SUCCESS) {
        DWORD v = 0, sz = sizeof(v), type = 0;
        if (RegQueryValueExW(k, L"DarkTheme", nullptr, &type, (LPBYTE)&v, &sz)
            == ERROR_SUCCESS && type == REG_DWORD)
            g_dark = v != 0;
        RegCloseKey(k);
        return;
    }
    // no preference yet: follow the Windows app theme
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD v = 1, sz = sizeof(v), type = 0;
        if (RegQueryValueExW(k, L"AppsUseLightTheme", nullptr, &type, (LPBYTE)&v, &sz)
            == ERROR_SUCCESS && type == REG_DWORD)
            g_dark = (v == 0);
        RegCloseKey(k);
    }
}

static void saveThemePref() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\GTool", 0, nullptr, 0,
                        KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        DWORD v = g_dark ? 1 : 0;
        RegSetValueExW(k, L"DarkTheme", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}

// Windows paints the menu bar itself and ignores WM_CTLCOLOR, so the items
// are owner-drawn to get dark text/background. The label for each item is
// kept here and referenced by dwItemData.
static std::vector<std::wstring> g_menuLabels;

static UINT_PTR menuLabelId(const std::wstring& text) {
    g_menuLabels.push_back(text);
    return (UINT_PTR)g_menuLabels.size();   // 1-based; 0 means "no label"
}

// Undocumented, but this is the only way to paint the band the menu bar sits
// on; the struct is the shell's own layout.
#ifndef WM_UAHDRAWMENU
#define WM_UAHDRAWMENU 0x0091
#endif
struct UAHMENU { HMENU hmenu; HDC hdc; DWORD dwFlags; };

static void themeMenu(HMENU menu, bool top) {
    MENUINFO mi{};
    mi.cbSize = sizeof(mi);
    mi.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
    mi.hbrBack = g_controlBrush;
    SetMenuInfo(menu, &mi);

    int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; ++i) {
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_FTYPE | MIIM_SUBMENU | MIIM_DATA;
        if (!GetMenuItemInfoW(menu, i, TRUE, &mii)) continue;
        if (mii.fType & MFT_SEPARATOR) continue;

        if (!mii.dwItemData) {
            wchar_t buf[128] = {0};
            MENUITEMINFOW get{};
            get.cbSize = sizeof(get);
            get.fMask = MIIM_STRING;
            get.dwTypeData = buf;
            get.cch = 127;
            GetMenuItemInfoW(menu, i, TRUE, &get);
            mii.dwItemData = menuLabelId(buf);
        }
        mii.fMask = MIIM_FTYPE | MIIM_DATA;
        mii.fType = MFT_OWNERDRAW;
        SetMenuItemInfoW(menu, i, TRUE, &mii);

        if (mii.hSubMenu) themeMenu(mii.hSubMenu, false);
    }
    (void)top;
}

static void applyTheme() {
    if (g_bgBrush) DeleteObject(g_bgBrush);
    if (g_controlBrush) DeleteObject(g_controlBrush);
    g_bgBrush = CreateSolidBrush(pal().windowBg);
    g_controlBrush = CreateSolidBrush(pal().controlBg);
    themeTitleBar(g_main, g_dark);

    if (g_tree) {
        TreeView_SetBkColor(g_tree, pal().controlBg);
        TreeView_SetTextColor(g_tree, pal().text);
        TreeView_SetLineColor(g_tree, pal().line);
        // dark scrollbars / expanders where the OS supports it
        SetWindowTheme(g_tree, g_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        InvalidateRect(g_tree, nullptr, TRUE);
    }
    if (g_main) {
        // no menu bar: the toolbar's icons repaint on the new background
        for (HWND b : { g_tbOpen, g_tbExport, g_tbFilter, g_tbOptions })
            if (b) InvalidateRect(b, nullptr, TRUE);
        InvalidateRect(g_main, nullptr, TRUE);
    }
    if (g_status) InvalidateRect(g_status, nullptr, TRUE);

    // the viewer paints its own background, so it has to be told as well
    if (g_lodCombo) {
        const wchar_t* t = g_dark ? L"DarkMode_CFD" : L"Explorer";
        SetWindowTheme(g_lodCombo, t, nullptr);
        SetWindowTheme(g_resetBtn, g_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        // A themed check box draws its label in the theme's own (black)
        // colour whatever WM_CTLCOLORSTATIC says, which is why "Textures"
        // vanished on the dark pane; unthemed, it takes the colour given.
        for (HWND c : { g_texCheck, g_vcolCheck, g_helperCheck })
            if (c) { SetWindowTheme(c, L"", L""); InvalidateRect(c, nullptr, TRUE); }
    }
    g_view.background[0] = (float)GetRValue(pal().previewBg);
    g_view.background[1] = (float)GetGValue(pal().previewBg);
    g_view.background[2] = (float)GetBValue(pal().previewBg);
    g_viewDirty = true;
}


// Produce one asset's bytes. Nothing is unpacked ahead of time and nothing
// is written: the library reads the one file (or zip entry) the asset is.
static bool readAsset(const Entry& e, Bytes& out, std::string* error = nullptr) {
    // the index is being rebuilt on the worker thread; the entry it refers to
    // may no longer exist
    if (g_busy) {
        if (error) *error = "still reading the game's files";
        return false;
    }
    return g_lib.read(e.lib, out, error);
}

// Which file on disk an asset comes out of: the loose file itself, or the
// .obb / .zip it sits in. Shown under every preview.
static std::string sourceFileOf(const Entry& e) {
    if (g_busy || e.lib >= g_lib.entries.size()) return std::string();
    const gt::LibraryEntry& le = g_lib.entries[e.lib];
    if (le.archive < 0 || (size_t)le.archive >= g_lib.archives.size()) return std::string();
    return g_lib.archives[le.archive].path;
}

static std::string sourceLine(const Entry& e) {
    std::string file = sourceFileOf(e);
    if (file.empty()) return std::string();
    const gt::LibraryEntry& le = g_lib.entries[e.lib];
    std::string line = "\r\nIn " + gt::baseName(file);
    if (le.zipped || le.inBar) line += " (inside the archive)";
    line += "  -  right-click > Show the file this asset is in";
    return line;
}

static bool pickFolder(HWND owner, const wchar_t* title, std::string& out) {
    BROWSEINFOW bi{};
    wchar_t display[MAX_PATH] = {0};
    bi.hwndOwner = owner;
    bi.pszDisplayName = display;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t path[MAX_PATH] = {0};
    bool ok = SHGetPathFromIDListW(pidl, path) != FALSE;
    CoTaskMemFree(pidl);
    if (ok) out = narrow(path);
    return ok;
}

// Every file under the folder is an asset, so they are all taken and the
// tree is built from the paths they already have.
static void scanLooseFiles(const std::string& dir, const std::string& prefix,
                           std::vector<std::pair<std::string, std::string>>& out) {
    if (out.size() > 400000) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(widen(dir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        std::string leaf = narrow(name);
        std::string full = dir + "\\" + leaf;
        std::string rel = prefix.empty() ? leaf : prefix + "/" + leaf;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            scanLooseFiles(full, rel, out);
        } else {
            out.push_back({full, rel});
        }
    } while (FindNextFileW(h, &fd) && out.size() <= 400000);
    FindClose(h);
}
// ----------------------------------------------------------------- tree

static bool passesFilter(const Entry& e) {
    // "cat:car" ...: the quick filters (Find on the Home tab)
    if (g_filter.compare(0, 4, "cat:") == 0) {
        if (e.cat != g_filter.substr(4)) return false;
        // Cars and Tracks: the models themselves, not their textures, lower
        // levels, helpers and wheel parts
        if ((e.cat == "car" || e.cat == "track") && (e.kind != "model" || gt::isSubPartFile(e.path))) return false;
    }
    else if (g_filter != "all" && e.kind != g_filter) return false;
    if (g_search.empty()) return true;
    // The search matches the file's own name rather than the whole path, so
    // typing "bmw" finds the BMW assets instead of everything that happens to
    // sit under a folder with those letters in it. Several words all have to
    // match, in any order.
    std::string leaf = e.path;
    size_t slash = leaf.find_last_of('/');
    if (slash != std::string::npos) leaf.erase(0, slash + 1);
    for (char& c : leaf) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    size_t at = 0;
    while (at < g_search.size()) {
        size_t end = g_search.find(' ', at);
        if (end == std::string::npos) end = g_search.size();
        if (end > at && leaf.find(g_search.substr(at, end - at)) == std::string::npos)
            return false;
        at = end + 1;
    }
    return true;
}

static void updateSortLabels() {
    const wchar_t* labels[4] = { L"Name", L"Ext", L"Size", L"Date" };
    for (int k = 0; k < 4; ++k) {
        if (!g_sortBtn[k]) continue;
        std::wstring t = labels[k];
        if (k == g_sortKey) t += g_sortDesc ? L"  \u2193" : L"  \u2191";
        SetWindowTextW(g_sortBtn[k], t.c_str());
    }
}

static void rebuildTree() {
    SendMessageW(g_tree, WM_SETREDRAW, FALSE, 0);
    g_multi.clear();
    g_anchor = nullptr;
    TreeView_DeleteAllItems(g_tree);
    g_itemToEntry.clear();
    g_itemToDir.clear();

    std::map<std::string, HTREEITEM> dirs;
    std::function<HTREEITEM(const std::string&)> ensureDir =
        [&](const std::string& d) -> HTREEITEM {
            if (d.empty()) return TVI_ROOT;
            auto it = dirs.find(d);
            if (it != dirs.end()) return it->second;
            size_t slash = d.find_last_of('/');
            std::string parent = slash == std::string::npos ? "" : d.substr(0, slash);
            std::string leaf = slash == std::string::npos ? d : d.substr(slash + 1);
            HTREEITEM parentItem = ensureDir(parent);
            std::wstring wl = widen(leaf);
            TVINSERTSTRUCTW ins{};
            ins.hParent = parentItem;
            ins.hInsertAfter = TVI_LAST;
            ins.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
            ins.item.pszText = (LPWSTR)wl.c_str();
            ins.item.lParam = -1;
            ins.item.iImage = 0;
            ins.item.iSelectedImage = 1;
            HTREEITEM h = (HTREEITEM)SendMessageW(g_tree, TVM_INSERTITEMW, 0, (LPARAM)&ins);
            dirs[d] = h;
            g_itemToDir[h] = d;
            return h;
        };

    // what is shown, in the chosen order; folders first, by name, the way a
    // file manager lists them
    std::vector<int> order;
    order.reserve(g_all.size());
    std::vector<std::string> folders;
    // the quick filters (Find) list their assets flat, without the folders
    const bool flat = g_filter.compare(0, 4, "cat:") == 0;
    for (int i = 0; i < (int)g_all.size(); ++i) {
        if (!passesFilter(g_all[i])) continue;
        order.push_back(i);
        size_t slash = g_all[i].path.find_last_of('/');
        if (slash != std::string::npos && !flat) folders.push_back(g_all[i].path.substr(0, slash));
    }
    auto lowerLeaf = [](const std::string& p) {
        std::string l = p.substr(p.find_last_of('/') + 1);
        for (char& c : l) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return l;
    };
    std::vector<std::string> keyName(g_all.size());
    for (int i : order) keyName[i] = lowerLeaf(g_all[i].path);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const Entry& x = g_all[a];
        const Entry& y = g_all[b];
        int c = 0;
        if (g_sortKey == 1) {
            std::string ex = gt::extensionOf(keyName[a]), ey = gt::extensionOf(keyName[b]);
            c = ex < ey ? -1 : ex > ey ? 1 : 0;
        } else if (g_sortKey == 2) {
            c = x.size < y.size ? -1 : x.size > y.size ? 1 : 0;
        } else if (g_sortKey == 3) {
            c = x.time < y.time ? -1 : x.time > y.time ? 1 : 0;
        }
        if (c == 0) c = keyName[a] < keyName[b] ? -1 : keyName[a] > keyName[b] ? 1 : 0;
        return g_sortDesc ? c > 0 : c < 0;
    });
    std::sort(folders.begin(), folders.end(), [](const std::string& a, const std::string& b) {
        return _stricmp(a.c_str(), b.c_str()) < 0;
    });
    folders.erase(std::unique(folders.begin(), folders.end()), folders.end());
    for (const std::string& d : folders) ensureDir(d);

    int shown = 0;
    // Find lists a thing once (Asphalt 6 keeps a car in several data files:
    // "AstonMartin_One77_2010 (file000140)", "(file000190)" ...)
    std::set<std::string> seenThing;
    for (int i : order) {
        const Entry& e = g_all[i];
        if (flat) {
            std::string key = gt::lowerAscii(e.path.substr(e.path.find_last_of('/') + 1));
            size_t paren = key.find(" (file");
            if (paren != std::string::npos) key = key.substr(0, paren);
            if (!seenThing.insert(key).second) continue;
        }
        size_t slash = e.path.find_last_of('/');
        std::string dir = slash == std::string::npos ? "" : e.path.substr(0, slash);
        std::string leaf = slash == std::string::npos ? e.path : e.path.substr(slash + 1);
        HTREEITEM parent = flat ? TVI_ROOT : ensureDir(dir);
        std::wstring wl = widen(leaf);
        TVINSERTSTRUCTW ins{};
        ins.hParent = parent;
        ins.hInsertAfter = TVI_LAST;
        ins.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE;
        ins.item.pszText = (LPWSTR)wl.c_str();
        ins.item.lParam = i;
        ins.item.iImage = ins.item.iSelectedImage = treeIconFor(e.path);
        HTREEITEM h = (HTREEITEM)SendMessageW(g_tree, TVM_INSERTITEMW, 0, (LPARAM)&ins);
        g_itemToEntry[h] = i;
        shown++;
    }
    // A search that hides most of the tree is no use if the survivors are
    // still folded away inside folders, so the results are opened up - unless
    // there are so many that expanding them all would be the slow part.
    if (!g_search.empty() && shown > 0 && shown <= 800)
        for (auto& kv : dirs) TreeView_Expand(g_tree, kv.second, TVE_EXPAND);

    SendMessageW(g_tree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_tree, nullptr, TRUE);

    char buf[256];
    if (!g_search.empty())
        snprintf(buf, sizeof(buf), "%d asset(s) match \"%s\", of %d.",
                 shown, g_search.c_str(), (int)g_all.size());
    else
        snprintf(buf, sizeof(buf), "%d asset(s) shown of %d.", shown,
                 (int)g_all.size());
    setStatus(buf);
}
// ----------------------------------------------------------------- 3D viewer

static void showViewerControls(bool show) {
    int cmd = show ? SW_SHOW : SW_HIDE;
    ShowWindow(g_lodCombo, cmd);
    ShowWindow(g_posLabel, cmd);
    ShowWindow(g_posX, cmd);
    ShowWindow(g_posY, cmd);
    ShowWindow(g_posZ, cmd);
    ShowWindow(g_resetBtn, cmd);
    // Textures / Vertex colours / Helpers are on the ribbon's Display tab;
    // the check boxes stay hidden and only hold the state
}

static void setPosBoxes() {
    wchar_t b[32];
    g_suppressPosEdit = true;
    swprintf(b, 32, L"%.3f", g_view.modelPos[0]); SetWindowTextW(g_posX, b);
    swprintf(b, 32, L"%.3f", g_view.modelPos[1]); SetWindowTextW(g_posY, b);
    swprintf(b, 32, L"%.3f", g_view.modelPos[2]); SetWindowTextW(g_posZ, b);
    g_suppressPosEdit = false;
}

static float readPosBox(HWND h) {
    wchar_t b[64];
    GetWindowTextW(h, b, 64);
    return (float)wcstod(b, nullptr);
}

// A model names its textures by the game's own path, e.g.
// "3d/Cars/BMW_507/Textures/car_BMW_507_details_ala.tga", from a root the
// folder picked may or may not include. Resolve that against the library:
// the asset whose path ends the same way, then by file name alone.
static int findAssetOne(const std::string& ref);

static int findAsset(const std::string& ref) {
    return findAssetOne(gt::textureRefPath(ref));
}

// Every asset by its file name: a lookup that used to walk all 70 000
// assets per texture is now one map probe. Rebuilt when the list changes.
static const std::vector<int>* assetsNamed(const std::string& leaf) {
    static std::unordered_map<std::string, std::vector<int>> byLeaf;
    static unsigned builtFor = 0;
    static size_t builtSize = 0;
    if (builtFor != g_allGen || builtSize != g_all.size()) {
        byLeaf.clear();
        byLeaf.reserve(g_all.size());
        for (size_t i = 0; i < g_all.size(); ++i) {
            const std::string& a = g_all[i].path;
            byLeaf[a.substr(a.find_last_of('/') + 1)].push_back((int)i);
        }
        builtFor = g_allGen;
        builtSize = g_all.size();
    }
    auto it = byLeaf.find(leaf);
    return it == byLeaf.end() ? nullptr : &it->second;
}

static int findAssetExact(const std::string& ref);
static int findAssetOne(const std::string& ref) {
    int i = findAssetExact(ref);
    if (i >= 0) return i;
    // the name the model gives, in another of the game's spellings
    // (GT Racing 2: "x.tga" is "x.NOPVR.tga" or "x.PVRTC4.tga" in the packs)
    std::string dir = ref.substr(0, ref.find_last_of('/') == std::string::npos ? 0 : ref.find_last_of('/') + 1);
    for (const std::string& v : gt::textureLeafVariants(gt::baseName(ref))) {
        i = findAssetExact(dir + v);
        if (i >= 0) return i;
    }
    return -1;
}
static int findAssetExact(const std::string& ref) {
    std::string p = ref;
    while (p.compare(0, 3, "../") == 0) p.erase(0, 3);
    if (p.empty()) return -1;
    std::string leaf = p.substr(p.find_last_of('/') + 1);
    if (const std::vector<int>* same = assetsNamed(leaf)) {
        // the one whose path ends most like the reference ("3d/Cars/X/..."
        // against "Cars/X/..." when the folder picked was below "3d")
        int best = same->front();
        size_t bestLen = 0;
        for (int i : *same) {
            const std::string& a = g_all[i].path;
            size_t k = 0;
            while (k < a.size() && k < p.size() &&
                   tolower((unsigned char)a[a.size() - 1 - k]) == tolower((unsigned char)p[p.size() - 1 - k])) ++k;
            if (k > bestLen) { bestLen = k; best = i; }
        }
        return best;
    }
    // the game's paths are not case-sensitive: a reference may spell a
    // folder or file differently from the file on disk
    {
        static std::unordered_map<std::string, int> lowerLeaf;
        static unsigned lowFor = 0;
        static size_t lowSize = 0;
        if (lowFor != g_allGen || lowSize != g_all.size()) {
            lowerLeaf.clear();
            for (size_t i = 0; i < g_all.size(); ++i) {
                std::string l = g_all[i].path.substr(g_all[i].path.find_last_of('/') + 1);
                for (char& c : l) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
                lowerLeaf.emplace(l, (int)i);
            }
            lowFor = g_allGen;
            lowSize = g_all.size();
        }
        std::string l = leaf;
        for (char& c : l) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        auto it = lowerLeaf.find(l);
        if (it != lowerLeaf.end()) return it->second;
    }
    return -1;
}

// One texture to decode: the file's bytes read on the UI thread (the library
// is not thread-safe), decoded on a pool, then made into what the reference
// asks for (#glass: the glass mask as see-through glass).
struct TexJob {
    std::string ref;
    Bytes raw;
    gt::Image img;
    bool ok = false;
};
struct TexPool {
    std::vector<TexJob>* jobs;
    std::atomic<size_t> next{0};
    int maxSide;
};

static void shrinkForViewer(gt::Image& img, int maxSide) {
    if (img.width > maxSide || img.height > maxSide) {
        float k = (float)maxSide / (float)std::max(img.width, img.height);
        img = gt::resizeRgba(gt::toRgba(img), std::max(1, (int)(img.width * k)),
                             std::max(1, (int)(img.height * k)));
    }
}

static DWORD WINAPI texDecodeProc(LPVOID param) {
    TexPool* pool = static_cast<TexPool*>(param);
    for (;;) {
        size_t i = pool->next.fetch_add(1);
        if (i >= pool->jobs->size()) break;
        TexJob& job = (*pool->jobs)[i];
        if (!gt::decodeTextureRef(job.ref, job.raw.data(), job.raw.size(), job.img)) continue;
        shrinkForViewer(job.img, pool->maxSide);
        job.ok = true;
        Bytes().swap(job.raw);
    }
    return 0;
}

static void decodeTexJobs(std::vector<TexJob>& jobs, int maxSide) {
    if (jobs.empty()) return;
    TexPool pool;
    pool.jobs = &jobs;
    pool.maxSide = maxSide;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    size_t n = std::min<size_t>(std::max<DWORD>(1, si.dwNumberOfProcessors), 8);
    n = std::min(n, jobs.size());
    std::vector<HANDLE> threads;
    for (size_t t = 1; t < n; ++t) {
        HANDLE h = CreateThread(nullptr, 0, texDecodeProc, &pool, 0, nullptr);
        if (h) threads.push_back(h);
    }
    texDecodeProc(&pool);                 // the UI thread works too
    for (HANDLE h : threads) {
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
}

// the textures a model names that the library does not have
static std::vector<std::string> g_missingTextures;

static void loadViewerTextures() {
    g_viewTexStore.clear();
    g_texCache.clear();
    g_missingTextures.clear();
    g_viewTextures.assign(g_viewModel.meshes.size(), nullptr);
    std::set<std::string> distinct;
    for (const auto& mesh : g_viewModel.meshes)
        if (!mesh.texture.empty()) distinct.insert(mesh.texture);
    const size_t kMaxTextures = 4096;
    int maxSide = distinct.size() <= 64 ? 4096 : g_viewModel.scene ? 512 : 256;
    std::vector<TexJob> jobs;
    std::map<std::string, int> jobOf;
    for (const std::string& t : distinct) {
        if (jobs.size() >= kMaxTextures) break;
        int idx = findAsset(t);
        if (idx < 0 || (size_t)idx >= g_all.size()) {
            g_missingTextures.push_back(gt::textureRefPath(t));
            continue;
        }
        TexJob job;
        job.ref = t;
        if (!readAsset(g_all[idx], job.raw)) continue;
        jobOf[t] = (int)jobs.size();
        jobs.push_back(std::move(job));
    }
    if (jobs.size() > 8) {
        char b[96];
        snprintf(b, sizeof(b), "Decoding %u textures ...", (unsigned)jobs.size());
        setStatus(b);
    }
    decodeTexJobs(jobs, maxSide);
    if (jobs.size() > 8) setStatus("");
    // the store is filled once, so the pointers below never move
    g_viewTexStore.reserve(jobs.size());
    for (auto& kv : jobOf) {
        TexJob& j = jobs[kv.second];
        if (!j.ok) { g_texCache[kv.first] = -1; continue; }
        g_viewTexStore.push_back(std::move(j.img));
        g_texCache[kv.first] = (int)g_viewTexStore.size() - 1;
    }
    for (size_t i = 0; i < g_viewModel.meshes.size(); ++i) {
        auto it = g_texCache.find(g_viewModel.meshes[i].texture);
        if (it != g_texCache.end() && it->second >= 0)
            g_viewTextures[i] = &g_viewTexStore[it->second];
    }
}
static void fillLodCombo() {
    SendMessageW(g_lodCombo, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_lodCombo, CB_ADDSTRING, 0, (LPARAM)L"All LODs");
    std::vector<std::string> lods;
    bool helpers = false;
    for (const auto& m : g_viewModel.meshes) {
        if (m.lod.empty()) continue;
        if (m.lod == "HELPERS") { helpers = true; continue; }
        if (std::find(lods.begin(), lods.end(), m.lod) == lods.end()) lods.push_back(m.lod);
    }
    // the detail levels first, then the other states a file carries
    // (DAMAGE, BONNETCAM), then the helpers
    std::sort(lods.begin(), lods.end(), [](const std::string& a, const std::string& b) {
        bool la = a.compare(0, 3, "LOD") == 0, lb = b.compare(0, 3, "LOD") == 0;
        if (la != lb) return la;
        return a < b;
    });
    // the collision hulls and decal shell go last: they are never the view
    // anyone wants first, and sorted by name they came before LOD00
    if (helpers) lods.push_back("HELPERS");
    for (const auto& l : lods)
        SendMessageW(g_lodCombo, CB_ADDSTRING, 0, (LPARAM)widen(l).c_str());
    // Default to the highest LOD on its own: drawn together the LODs sit
    // inside each other and the view looks like a broken mesh.
    int sel = 0;
    if (!lods.empty() && lods[0] != "HELPERS") {
        g_view.lodFilter = lods[0];
        sel = 1;
    } else {
        g_view.lodFilter.clear();
    }
    SendMessageW(g_lodCombo, CB_SETCURSEL, sel, 0);
}

static void openViewer(gt::Model&& m) {
    g_viewModel = std::move(m);
    g_view = gt::RenderView();
    // the shading toggles stay as the user left them, model to model
    g_view.textured = SendMessageW(g_texCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_view.vertexColors = SendMessageW(g_vcolCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_view.wire = g_wireMode;
    const Palette& p = pal();
    g_view.background[0] = (float)GetRValue(p.previewBg);
    g_view.background[1] = (float)GetGValue(p.previewBg);
    g_view.background[2] = (float)GetBValue(p.previewBg);
    gt::frameModel(g_viewModel, g_view);
    fillLodCombo();
    loadViewerTextures();
    setPosBoxes();
    g_viewActive = true;
    g_viewDirty = true;
    showViewerControls(true);
    if (g_glOk && g_glWnd) {
        glFreeModel();
        glUploadTextures();
        g_glListsDirty = true;
        MoveWindow(g_glWnd, g_viewRect.left, g_viewRect.top, g_viewRect.right - g_viewRect.left,
                   g_viewRect.bottom - g_viewRect.top, TRUE);
        ShowWindow(g_glWnd, SW_SHOW);
        InvalidateRect(g_glWnd, nullptr, FALSE);
    }
}

// ---- inside a track ----
// Holding the right button looks around from where the camera is, and W A S D
// with E and Q (up, down) fly; Shift is faster. The camera is kept as the orbit
// centre a little way ahead of the eye, so turning with the left button and
// the wheel go on working from wherever one flew to.
static void flyEye(float eye[3]) {
    float R[3], U[3], F[3];
    gt::viewAxes(g_view, R, U, F);
    for (int k = 0; k < 3; ++k)
        eye[k] = g_view.centre[k] + R[k] * g_view.pan[0] + U[k] * g_view.pan[1] - F[k] * g_view.distance;
}

static void flySetEye(const float eye[3], float ahead) {
    float R[3], U[3], F[3];
    gt::viewAxes(g_view, R, U, F);
    g_view.distance = ahead;
    g_view.pan[0] = g_view.pan[1] = 0;
    for (int k = 0; k < 3; ++k) g_view.centre[k] = eye[k] + F[k] * ahead;
}

static void flyStep(HWND hwnd) {
    DWORD now = GetTickCount();
    float dt = std::min(0.1f, (now - g_flyLast) / 1000.0f);
    g_flyLast = now;
    if (GetForegroundWindow() != g_main) return;
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    float f = (float)down('W') - (float)down('S'), r = (float)down('D') - (float)down('A'),
          u = (float)down('E') - (float)down('Q');
    if (f == 0 && r == 0 && u == 0) return;
    float R[3], U[3], F[3], eye[3];
    gt::viewAxes(g_view, R, U, F);
    flyEye(eye);
    // from high above the whole track, as fast as the view is wide
    float speed = std::max(20.0f * g_view.unit, std::min(g_view.distance, g_view.radius) * 0.7f) * (down(VK_SHIFT) ? 4.0f : 1.0f) * dt;
    for (int k = 0; k < 3; ++k) eye[k] += (F[k] * f + R[k] * r + (k == 1 ? u : 0.0f)) * speed;
    // the point turned about comes closer on the way in, until it is a few metres ahead
    float ahead = g_view.distance;
    if (f > 0) ahead = std::max(std::min(ahead, 8.0f * g_view.unit), ahead - speed);
    flySetEye(eye, ahead);
    g_viewDirty = true;
    InvalidateRect(hwnd, &g_viewRect, FALSE);
}

static void animClose();
static void closeViewer() {
    animClose();
    if (!g_viewActive) return;
    g_viewActive = false;
    if (g_glWnd) ShowWindow(g_glWnd, SW_HIDE);
    glFreeModel();
    g_viewModel = gt::Model();
    g_viewTexStore.clear();
    g_viewTextures.clear();
    g_texCache.clear();
    g_viewFrame = gt::Image();
    showViewerControls(false);
}
// ----------------------------------------------------------------- GPU viewer
//
// The model view draws through OpenGL (1.1, which every Windows machine has)
// in a child window over the view area: display lists per part, textures on
// the card, so turning a car or a whole track keeps up with the mouse. The
// software renderer stays as the fallback when no GL context can be made
// (a remote desktop without a driver, say) and for the command line.

static void glFreeModel() {
    if (!g_glOk) return;
    wglMakeCurrent(g_glDC, g_glRC);
    if (!g_glTex.empty()) glDeleteTextures((GLsizei)g_glTex.size(), g_glTex.data());
    g_glTex.clear();
    if (g_glLists) glDeleteLists(g_glLists, (GLsizei)g_glListCount);
    g_glLists = 0;
    g_glListCount = 0;
    g_glListsDirty = true;
}

static void glUploadTextures() {
    if (!g_glOk) return;
    wglMakeCurrent(g_glDC, g_glRC);
    if (!g_glTex.empty()) glDeleteTextures((GLsizei)g_glTex.size(), g_glTex.data());
    g_glTex.assign(g_viewTexStore.size(), 0);
    g_glTexAlpha.assign(g_viewTexStore.size(), gt::AlphaStats());
    if (g_glTex.empty()) return;
    glGenTextures((GLsizei)g_glTex.size(), g_glTex.data());
    // smaller copies for what is far away (OpenGL 1.4): a track's roads and
    // fences shimmer without them
    const char* ver = (const char*)glGetString(GL_VERSION);
    bool mips = ver && (atoi(ver) > 1 || (atoi(ver) == 1 && strlen(ver) > 2 && atoi(ver + 2) >= 4));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (size_t i = 0; i < g_viewTexStore.size(); ++i) {
        gt::Image rgba = gt::toRgba(g_viewTexStore[i]);
        if (g_viewTexStore[i].channels == 4) g_glTexAlpha[i] = gt::alphaStats(rgba);
        glBindTexture(GL_TEXTURE_2D, g_glTex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        if (mips) glTexParameteri(GL_TEXTURE_2D, 0x8191 /* GL_GENERATE_MIPMAP */, GL_TRUE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (rgba.ok())
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba.width, rgba.height, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, rgba.pixels.data());
    }
}

static bool g_glListsTextured = true;       // the lists bake the cockpit light only when textured
static void glBuildLists() {
    if (g_glLists) glDeleteLists(g_glLists, (GLsizei)g_glListCount);
    g_glListCount = g_viewModel.meshes.size();
    g_glLists = g_glListCount ? glGenLists((GLsizei)g_glListCount) : 0;
    g_glListsWithColour = g_view.vertexColors;
    g_glListsTextured = g_view.textured;
    for (size_t i = 0; i < g_glListCount && g_glLists; ++i) {
        const gt::Mesh& m = g_viewModel.meshes[i];
        size_t nv = m.positions.size() / 3;
        glNewList(g_glLists + (GLuint)i, GL_COMPILE);
        if (nv && !m.indices.empty()) {
            glEnableClientState(GL_VERTEX_ARRAY);
            glVertexPointer(3, GL_FLOAT, 0, m.positions.data());
            bool n = m.normals.size() == m.positions.size();
            bool t = m.uvs.size() / 2 == nv;
            bool c = g_glListsWithColour && m.colors.size() == nv * 4;
            // a cockpit's baked light (and the vertex colours, when shown)
            // as one colour array; untextured parts carry their colour in it
            std::vector<float> lit;
            if (g_glListsTextured && m.light.size() == nv) {
                float base[3] = { 1, 1, 1 };
                if (m.texture.empty()) {
                    bool own = m.color[0] != 1 || m.color[1] != 1 || m.color[2] != 1;
                    for (int k = 0; k < 3; ++k) base[k] = own ? m.color[k] : 0.76f;
                }
                lit.resize(nv * 4);
                for (size_t v = 0; v < nv; ++v) {
                    float L = m.light[v];
                    for (int k = 0; k < 3; ++k) lit[v * 4 + k] = base[k] * L * (c ? m.colors[v * 4 + k] : 1.0f);
                    lit[v * 4 + 3] = c ? m.colors[v * 4 + 3] : 1.0f;
                }
                c = true;
            }
            // a decal that fades out at its edges
            if (!c && m.fade && m.colors.size() == nv * 4) {
                lit.assign(nv * 4, 1.0f);
                for (size_t v = 0; v < nv; ++v) lit[v * 4 + 3] = m.colors[v * 4 + 3];
                c = true;
            }
            if (n) { glEnableClientState(GL_NORMAL_ARRAY); glNormalPointer(GL_FLOAT, 0, m.normals.data()); }
            if (t) { glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(2, GL_FLOAT, 0, m.uvs.data()); }
            if (c) { glEnableClientState(GL_COLOR_ARRAY); glColorPointer(4, GL_FLOAT, 0, lit.empty() ? m.colors.data() : lit.data()); }
            glDrawElements(GL_TRIANGLES, (GLsizei)m.indices.size(), GL_UNSIGNED_INT, m.indices.data());
            glDisableClientState(GL_VERTEX_ARRAY);
            if (n) glDisableClientState(GL_NORMAL_ARRAY);
            if (t) glDisableClientState(GL_TEXTURE_COORD_ARRAY);
            if (c) glDisableClientState(GL_COLOR_ARRAY);
        }
        glEndList();
    }
    g_glListsDirty = false;
}

// parts, triangles and vertices of what is drawn
static void viewStats(size_t& parts, size_t& tris, size_t& verts) {
    parts = tris = verts = 0;
    std::vector<uint8_t> vis = gt::visibleMeshes(g_viewModel, g_view);
    for (size_t i = 0; i < g_viewModel.meshes.size(); ++i) {
        if (!vis[i]) continue;
        ++parts;
        tris += g_viewModel.meshes[i].indices.size() / 3;
        verts += g_viewModel.meshes[i].positions.size() / 3;
    }
}

static std::string viewStatsLine() {
    size_t parts, tris, verts;
    viewStats(parts, tris, verts);
    char b[160];
    snprintf(b, sizeof(b), "Polygons: %zu   Vertices: %zu   Parts: %zu", tris, verts, parts);
    return b;
}

static void glPaint() {
    if (!g_glOk || !g_glWnd) return;
    wglMakeCurrent(g_glDC, g_glRC);
    RECT rc;
    GetClientRect(g_glWnd, &rc);
    int w = rc.right, h = rc.bottom;
    if (w < 2 || h < 2) return;
    glViewport(0, 0, w, h);
    glClearColor(0.2f, 0.2f, 0.22f, 1);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (!g_viewActive) { SwapBuffers(g_glDC); return; }
    if (g_glListsDirty || g_glListsWithColour != g_view.vertexColors || g_glListsTextured != g_view.textured)
        glBuildLists();

    // ---- sky ----
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, 1, 0, 1, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    float top[3], low[3];
    gt::skyColours(top, low);
    glBegin(GL_QUADS);
    glColor3f(low[0] / 255, low[1] / 255, low[2] / 255);
    glVertex2f(0, 0); glVertex2f(1, 0); glVertex2f(1, 0.4f); glVertex2f(0, 0.4f);
    glVertex2f(0, 0.4f); glVertex2f(1, 0.4f);
    glColor3f(top[0] / 255, top[1] / 255, top[2] / 255);
    glVertex2f(1, 1); glVertex2f(0, 1);
    glEnd();

    // ---- camera: the same orbit the software renderer uses ----
    float R[3], U[3], F[3];
    gt::viewAxes(g_view, R, U, F);
    float aspect = (float)w / (float)h;
    float nearZ = std::max(g_view.distance * 0.01f, g_view.radius * 0.001f);
    float farZ = g_view.distance + g_view.radius * 40.0f;
    if (g_view.scene) {
        nearZ = std::max(0.25f * g_view.unit, g_view.distance * 0.01f);
        farZ = g_view.distance + g_view.radius * 6.0f;
    }
    float t = nearZ * std::tan(0.5f * g_view.fovY);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-t * aspect, t * aspect, -t, t, nearZ, farZ);
    glMatrixMode(GL_MODELVIEW);
    // headlight, fixed to the camera
    glLoadIdentity();
    GLfloat head[4] = { 0, 0.3f, 1, 0 };
    GLfloat headCol[4] = { 0.42f, 0.42f, 0.42f, 1 };
    glLightfv(GL_LIGHT1, GL_POSITION, head);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, headCol);
    float off[3] = { g_view.modelPos[0] - g_view.centre[0], g_view.modelPos[1] - g_view.centre[1],
                     g_view.modelPos[2] - g_view.centre[2] };
    GLfloat M[16] = {
        R[0], U[0], -F[0], 0,
        R[1], U[1], -F[1], 0,
        R[2], U[2], -F[2], 0,
        R[0] * off[0] + R[1] * off[1] + R[2] * off[2] - g_view.pan[0],
        U[0] * off[0] + U[1] * off[1] + U[2] * off[2] - g_view.pan[1],
        -(F[0] * off[0] + F[1] * off[1] + F[2] * off[2]) - g_view.distance,
        1 };
    glLoadMatrixf(M);
    GLfloat key[4] = { 0.4f, 0.8f, 0.45f, 0 };
    GLfloat keyCol[4] = { 0.62f, 0.62f, 0.6f, 1 };
    GLfloat amb[4] = { 0.3f, 0.31f, 0.33f, 1 };
    glLightfv(GL_LIGHT0, GL_POSITION, key);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, keyCol);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb);
    glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, 1);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glShadeModel(GL_SMOOTH);

    // ---- the model ----
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHT1);
    glEnable(GL_NORMALIZE);
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    // V as the software renderer samples it: t = 1 - v on a top-down image
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glTranslatef(0, 1, 0);
    glScalef(1, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    std::vector<uint8_t> vis = gt::visibleMeshes(g_viewModel, g_view);
    // Which texture each part draws with, and how see-through it is:
    // opaque and cut-out parts go first (cut-outs through the alpha test),
    // then the blended ones - glass - from far to near, without writing depth.
    size_t nMesh = std::min(g_viewModel.meshes.size(), g_glListCount);
    std::vector<int> texOf(nMesh, -1);
    std::vector<uint8_t> modeOf(nMesh, gt::ALPHA_OPAQUE);
    std::vector<float> alphaOf(nMesh, 1.0f);
    std::vector<size_t> order;
    std::vector<std::pair<float, size_t>> blended;
    for (size_t i = 0; i < nMesh; ++i) {
        if (!vis[i]) continue;
        const gt::Mesh& m = g_viewModel.meshes[i];
        if (g_view.textured && i < g_viewTextures.size() && g_viewTextures[i]) {
            const gt::Image* img = g_viewTextures[i];
            for (size_t k = 0; k < g_viewTexStore.size(); ++k)
                if (&g_viewTexStore[k] == img) { texOf[i] = (int)k; break; }
        }
        bool hasUv = m.uvs.size() / 2 == m.positions.size() / 3;
        if (texOf[i] >= 0 && ((size_t)texOf[i] >= g_glTex.size() || !hasUv)) texOf[i] = -1;
        const gt::AlphaStats* st =
            texOf[i] >= 0 && (size_t)texOf[i] < g_glTexAlpha.size() ? &g_glTexAlpha[texOf[i]] : nullptr;
        modeOf[i] = (uint8_t)gt::meshAlphaMode(m, st, &alphaOf[i]);
        if (!g_view.textured && modeOf[i] == gt::ALPHA_CUTOUT) modeOf[i] = gt::ALPHA_OPAQUE;
        if (modeOf[i] == gt::ALPHA_BLEND) {
            float c[3];
            for (int k = 0; k < 3; ++k) c[k] = (m.bboxMin[k] + m.bboxMax[k]) * 0.5f + off[k];
            // distance along the view direction (F points into the screen)
            float d = c[0] * F[0] + c[1] * F[1] + c[2] * F[2];
            blended.push_back({ m.blend == 3 ? -1e30f : -d, i });   // the ground's layers first, in their order
        } else {
            order.push_back(i);
        }
    }
    std::sort(blended.begin(), blended.end());
    size_t firstBlended = order.size();
    for (auto& b : blended) order.push_back(b.second);

    glAlphaFunc(GL_GREATER, 0.5f);
    for (size_t k = 0; k < order.size(); ++k) {
        size_t i = order[k];
        const gt::Mesh& m = g_viewModel.meshes[i];
        int mode = modeOf[i];
        if (k == firstBlended) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
        }
        if (mode == gt::ALPHA_CUTOUT) glEnable(GL_ALPHA_TEST); else glDisable(GL_ALPHA_TEST);
        float a = alphaOf[i];
        int ti = texOf[i];
        if (m.lod == "HELPERS") ti = -1;
        if (m.lod == "HELPERS") {
            glDisable(GL_TEXTURE_2D);
            glColor4f(gt::kHelperColour[0], gt::kHelperColour[1], gt::kHelperColour[2], a);
        } else if (ti >= 0) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, g_glTex[ti]);
            glColor4f(1, 1, 1, a);
        } else {
            glDisable(GL_TEXTURE_2D);
            if (g_view.textured && (m.color[0] != 1 || m.color[1] != 1 || m.color[2] != 1))
                glColor4f(m.color[0], m.color[1], m.color[2], a);
            else
                glColor4f(0.76f, 0.77f, 0.79f, a);
        }
        // a decal lies in the surface it is on: drawn a little in front of it
        if (m.blend > 0) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-1.5f, -4.0f); }
        if (g_view.wire != 2) glCallList(g_glLists + (GLuint)i);
        if (m.blend > 0) glDisable(GL_POLYGON_OFFSET_FILL);
    }
    // the wireframe: over the shaded model, or on its own
    if (g_view.wire) {
        GLboolean lit = glIsEnabled(GL_LIGHTING);
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_LIGHTING);
        glDisable(GL_ALPHA_TEST);
        if (g_view.wire == 1) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
        else glDisable(GL_BLEND);
        glDepthMask(g_view.wire == 2 ? GL_TRUE : GL_FALSE);
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        glEnable(GL_POLYGON_OFFSET_LINE);
        glPolygonOffset(-1.0f, -1.0f);
        if (g_view.wire == 2) glColor4f(0.92f, 0.62f, 0.18f, 1);
        else glColor4f(0.0f, 0.0f, 0.0f, 0.45f);
        glDisableClientState(GL_COLOR_ARRAY);
        for (size_t k = 0; k < order.size(); ++k) glCallList(g_glLists + (GLuint)order[k]);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        glDisable(GL_POLYGON_OFFSET_LINE);
        if (lit) glEnable(GL_LIGHTING);
    }
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glMatrixMode(GL_TEXTURE);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);

    float y0 = gt::floorHeight(g_viewModel, g_view) - g_view.modelPos[1];

    // ---- shadow: after the model, so the depth test hides what is behind
    // it; nothing on the floor writes depth ----
    if (gt::wantsShadow(g_view)) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        // contact shade: an ellipse round the footprint, dark in the middle
        float lo[3], hi[3];
        if (gt::modelFootprint(g_viewModel, g_view, lo, hi)) {
            float mx = (lo[0] + hi[0]) * 0.5f, mz = (lo[2] + hi[2]) * 0.5f;
            float rx = (hi[0] - lo[0]) * 0.62f, rz = (hi[2] - lo[2]) * 0.58f;
            glBegin(GL_TRIANGLE_FAN);
            glColor4f(0, 0, 0, 0.24f);
            glVertex3f(mx, y0, mz);
            glColor4f(0, 0, 0, 0);
            for (int k = 0; k <= 48; ++k) {
                float a = 6.2831853f * k / 48;
                glVertex3f(mx + rx * std::cos(a), y0, mz + rz * std::sin(a));
            }
            glEnd();
        }
        // the model flattened onto the floor along a light from overhead,
        // four times with the light tilted a little for a soft edge; the
        // stencil lets each pass darken a pixel once, however many parts
        // overlap there
        GLint stencilBits = 0;
        glGetIntegerv(GL_STENCIL_BITS, &stencilBits);
        if (stencilBits > 0) glEnable(GL_STENCIL_TEST);
        // lit black with the lights off: the colour comes out (0,0,0,a)
        // whatever colour arrays the parts carry
        glEnable(GL_LIGHTING);
        glDisable(GL_LIGHT0);
        glDisable(GL_LIGHT1);
        glDisable(GL_COLOR_MATERIAL);
        GLfloat zero[4] = { 0, 0, 0, 1 };
        glLightModelfv(GL_LIGHT_MODEL_AMBIENT, zero);
        int passes = stencilBits > 0 ? 4 : 1;
        GLfloat shade[4] = { 0, 0, 0, stencilBits > 0 ? 0.13f : 0.3f };
        glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, shade);
        glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, shade);
        glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, zero);
        glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, zero);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -1.0f);
        for (int pass = 0; pass < passes; ++pass) {
            if (stencilBits > 0) {
                glStencilFunc(GL_GREATER, pass + 1, 0xFF);   // stencil < pass + 1
                glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            }
            float L[3];
            gt::shadowLight(pass, L);
            float ax = L[0] / L[1], az = L[2] / L[1];
            GLfloat S[16] = { 1, 0, 0, 0,
                              -ax, 0, -az, 0,
                              0, 0, 1, 0,
                              ax * y0, y0, az * y0, 1 };
            glPushMatrix();
            glMultMatrixf(S);
            for (size_t i = 0; i < nMesh; ++i) {
                if (!vis[i] || modeOf[i] == gt::ALPHA_BLEND) continue;
                glCallList(g_glLists + (GLuint)i);
            }
            glPopMatrix();
        }
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_LIGHTING);
        glEnable(GL_COLOR_MATERIAL);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // ---- floor: see-through, a light tint and the grid, drawn last and
    // without writing depth, so the model shows through it from below ----
    if (g_view.floor) {
        float step = gt::gridStep(g_view.radius);
        int lines = 12;
        float cx = std::round(g_view.centre[0] / step) * step;
        float cz = std::round(g_view.centre[2] / step) * step;
        float ext = step * lines;
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glColor4f(0.86f, 0.89f, 0.93f, 0.18f);
        glBegin(GL_QUADS);
        glVertex3f(cx - ext, y0, cz - ext); glVertex3f(cx + ext, y0, cz - ext);
        glVertex3f(cx + ext, y0, cz + ext); glVertex3f(cx - ext, y0, cz + ext);
        glEnd();
        glBegin(GL_LINES);
        for (int i = -lines; i <= lines; ++i) {
            float o = i * step;
            if (i % 5 == 0) glColor4f(0.36f, 0.4f, 0.47f, 0.75f);
            else glColor4f(0.45f, 0.5f, 0.57f, 0.45f);
            glVertex3f(cx + o, y0, cz - ext); glVertex3f(cx + o, y0, cz + ext);
            glVertex3f(cx - ext, y0, cz + o); glVertex3f(cx + ext, y0, cz + o);
        }
        glEnd();
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // ---- the counts, top left ----
    if (g_glFont) {
        glDisable(GL_DEPTH_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, w, 0, h, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        std::string line = viewStatsLine();
        glColor3f(0.05f, 0.08f, 0.12f);
        glRasterPos2i(9, h - 17);
        glListBase(g_glFont - 32);
        glCallLists((GLsizei)line.size(), GL_UNSIGNED_BYTE, line.c_str());
        glColor3f(1, 1, 1);
        glRasterPos2i(8, h - 16);
        glCallLists((GLsizei)line.size(), GL_UNSIGNED_BYTE, line.c_str());
    }
    SwapBuffers(g_glDC);
}

static LRESULT CALLBACK glViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        glPaint();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    // the mouse drives the same camera code as before: hand it to the main
    // window in its own coordinates
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP:
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        MapWindowPoints(hwnd, g_main, &pt, 1);
        return SendMessageW(g_main, msg, wp, MAKELPARAM(pt.x, pt.y));
    }
    case WM_MOUSEWHEEL:
        return SendMessageW(g_main, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void createGlView(HWND parent) {
    // GTOOL_SOFTWARE=1: the software renderer only (screenshots, odd drivers)
    if (GetEnvironmentVariableW(L"GTOOL_SOFTWARE", nullptr, 0) > 0) {
        logLine("viewer: software rendering (GTOOL_SOFTWARE)");
        return;
    }
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = glViewProc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GToolGLView";
    RegisterClassExW(&wc);
    g_glWnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_CLIPSIBLINGS,
                              0, 0, 100, 100, parent, nullptr, g_inst, nullptr);
    if (!g_glWnd) return;
    g_glDC = GetDC(g_glWnd);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;       // the shadow is drawn once per pixel through it
    pfd.iLayerType = PFD_MAIN_PLANE;
    int pf = ChoosePixelFormat(g_glDC, &pfd);
    if (pf && SetPixelFormat(g_glDC, pf, &pfd)) g_glRC = wglCreateContext(g_glDC);
    if (g_glRC && wglMakeCurrent(g_glDC, g_glRC)) {
        g_glOk = true;
        // the counts' font: the interface font, as bitmaps for glCallLists
        SelectObject(g_glDC, GetStockObject(DEFAULT_GUI_FONT));
        g_glFont = glGenLists(96);
        if (!wglUseFontBitmapsW(g_glDC, 32, 96, g_glFont)) g_glFont = 0;
        logLine("viewer: OpenGL");
    } else {
        logLine("viewer: no OpenGL context - software rendering");
        DestroyWindow(g_glWnd);
        g_glWnd = nullptr;
    }
}

static void paintViewer(HDC hdc) {
    int w = g_viewRect.right - g_viewRect.left;
    int h = g_viewRect.bottom - g_viewRect.top;
    if (w < 8 || h < 8) return;
    if (g_glOk && g_glWnd) {
        InvalidateRect(g_glWnd, nullptr, FALSE);
        return;
    }
    if (g_viewDirty || g_viewFrame.width != w || g_viewFrame.height != h) {
        gt::renderModel(g_viewModel, g_view, &g_viewTextures, w, h, g_viewFrame);
        g_viewDirty = false;
    }
    if (!g_viewFrame.ok()) return;

    std::vector<uint8_t> bgra((size_t)w * h * 4);
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i) {
        const uint8_t* s = &g_viewFrame.pixels[i * 3];
        uint8_t* d = &bgra[i * 4];
        d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(hdc, g_viewRect.left, g_viewRect.top, w, h, 0, 0, 0, h,
                      bgra.data(), &bi, DIB_RGB_COLORS);
    std::wstring line = widen(viewStatsLine());
    HFONT old = (HFONT)SelectObject(hdc, GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(10, 20, 30));
    TextOutW(hdc, g_viewRect.left + 9, g_viewRect.top + 7, line.c_str(), (int)line.size());
    SetTextColor(hdc, RGB(255, 255, 255));
    TextOutW(hdc, g_viewRect.left + 8, g_viewRect.top + 6, line.c_str(), (int)line.size());
    SelectObject(hdc, old);
}
static void drawToolButton(const DRAWITEMSTRUCT* dis, int iconIndex) {
    HDC dc = dis->hDC;
    RECT r = dis->rcItem;
    bool down = (dis->itemState & ODS_SELECTED) != 0;
    bool off = (dis->itemState & ODS_DISABLED) != 0;
    bool hot = (dis->itemState & ODS_HOTLIGHT) != 0 || (dis->itemState & ODS_FOCUS) != 0;
    COLORREF bg = down ? (g_dark ? RGB(0x3A, 0x3A, 0x46) : RGB(0xCC, 0xE0, 0xFF))
                       : (hot ? (g_dark ? RGB(0x33, 0x33, 0x3D) : RGB(0xE5, 0xEF, 0xFF))
                              : pal().controlBg);
    HBRUSH b = CreateSolidBrush(bg);
    FillRect(dc, &r, b);
    DeleteObject(b);
    HPEN frame = CreatePen(PS_SOLID, 1, pal().dimText);
    HGDIOBJ op = SelectObject(dc, frame);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(frame);
    const gt::Image* strip = resourceImage(IDR_TOOLBARICONS);
    if (!strip || strip->height <= 0) return;
    int n = strip->height;
    gt::Image one;
    one.width = one.height = n;
    one.channels = 4;
    one.pixels.assign((size_t)n * n * 4, 0);
    gt::Image rgba = gt::toRgba(*strip);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            int sx = iconIndex * n + x;
            if (sx >= rgba.width) continue;
            uint8_t* d = &one.pixels[((size_t)y * n + x) * 4];
            memcpy(d, &rgba.pixels[((size_t)y * rgba.width + sx) * 4], 4);
            if (off) d[3] = (uint8_t)(d[3] / 3);
        }
    int w = r.right - r.left, h = r.bottom - r.top;
    int x0 = r.left + (w - n) / 2 + (down ? 1 : 0), y0 = r.top + (h - n) / 2 + (down ? 1 : 0);
    drawImageAlpha(dc, one, x0, y0, n, n, bg);
}

// The tree's icons (folders, textures, models, data, scripts, archives),
// from one strip in the exe - the same strip Monkey Tool uses
static int treeIconFor(const std::string& path) {
    std::string e = gt::extensionOf(path);
    std::string k = gt::classifyByName(path);
    if (k == "model") return 3;
    if (k == "texture") return 2;
    if (e == "tx" || e == "json" || e == "xml" || e == "lua" || e == "txt" || e == "ini" || e == "csv") return 6;
    if (e == "obb" || e == "zip" || e == "apk") return 7;
    if (e == "nfo" || e == "xtra" || e == "bin" || e == "dat") return 5;
    return 9;
}

static HIMAGELIST makeImageList(int resId) {
    const gt::Image* strip = resourceImage(resId);
    if (!strip || strip->height <= 0) return nullptr;
    gt::Image rgba = gt::toRgba(*strip);
    int n = rgba.height, count = rgba.width / n;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = rgba.width;
    bi.bmiHeader.biHeight = -rgba.height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hb = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hb || !bits) return nullptr;
    uint8_t* d = (uint8_t*)bits;
    for (size_t i = 0; i < (size_t)rgba.width * rgba.height; ++i) {
        const uint8_t* s = &rgba.pixels[i * 4];
        d[i * 4 + 0] = s[2]; d[i * 4 + 1] = s[1]; d[i * 4 + 2] = s[0]; d[i * 4 + 3] = s[3];
    }
    HIMAGELIST il = ImageList_Create(n, n, ILC_COLOR32, count, 4);
    if (il) ImageList_Add(il, hb, nullptr);
    DeleteObject(hb);
    return il;
}
// ----------------------------------------------------------------- preview

static void showTextView(bool show) {
    g_textActive = show;
    ShowWindow(g_textBox, show ? SW_SHOW : SW_HIDE);
}

static void setTextView(const std::string& text) {
    // a very long dump would make the control crawl; the file export has all
    // of it, so the view shows the first part and says so
    const size_t kMax = 400000;
    std::string t = text;
    if (t.size() > kMax) {
        t.resize(kMax);
        t += "\r\n...\r\n(shortened for display - save as .txt for the whole dump)";
    }
    SetWindowTextW(g_textBox, widen(t).c_str());
    showTextView(true);
}


// What a model's readers reach the rest of the game through: an asset by
// its path in the tree, a reference as the game writes it, and the assets of
// one folder (a car's other LOD files).
static int entryByPath(const std::string& path) {
    static std::unordered_map<std::string, int> byPath;
    static unsigned builtFor = 0;
    static size_t builtSize = 0;
    if (builtFor != g_allGen || builtSize != g_all.size()) {
        byPath.clear();
        for (size_t i = 0; i < g_all.size(); ++i) byPath.emplace(g_all[i].path, (int)i);
        builtFor = g_allGen;
        builtSize = g_all.size();
    }
    auto it = byPath.find(path);
    return it == byPath.end() ? -1 : it->second;
}

// `direct`: read straight from the library, for the export thread (which
// sets g_busy itself, so readAsset would refuse)
static gt::AssetSource librarySource(bool direct = false) {
    gt::AssetSource src;
    src.read = [direct](const std::string& path, Bytes& out) {
        int i = entryByPath(path);
        if (i < 0) return false;
        return direct ? g_lib.read(g_all[i].lib, out) : readAsset(g_all[i], out);
    };
    src.find = [](const std::string& ref) {
        int i = findAssetOne(ref);
        return i >= 0 ? g_all[i].path : std::string();
    };
    src.list = [](const std::string& folder) {
        std::vector<std::string> out;
        std::string pre = folder.empty() ? std::string() : folder + "/";
        for (const Entry& e : g_all)
            if (e.path.compare(0, pre.size(), pre) == 0 && e.path.find('/', pre.size()) == std::string::npos)
                out.push_back(e.path);
        return out;
    };
    src.listDeep = [](const std::string& folder) {
        std::vector<std::string> out;
        std::string pre = folder.empty() ? std::string() : folder + "/";
        for (const Entry& e : g_all)
            if (e.path.compare(0, pre.size(), pre) == 0) out.push_back(e.path);
        return out;
    };
    return src;
}

// A model the way the viewer shows it and the export writes it: a car file
// brings its .tx and, when asked, its other detail levels.
static gt::Model loadModelAsset(const Entry& e, const Bytes& data, bool allLods,
                                std::vector<std::string>* report = nullptr, gt::BdaeInfo* info = nullptr) {
    return gt::loadGameModel(e.path, data, librarySource(), allLods, report, info);
}

static void showAssetText(const Entry& e, const Bytes& data) {
    std::string t = gt::assetText(e.path, data.data(), data.size());
    if (t.empty()) {
        std::string ext = gt::extensionOf(e.path);
        char b[200];
        snprintf(b, sizeof(b), "G Tool does not read this format%s%s%s (%zu bytes).",
                 ext.empty() ? "" : " (.", ext.c_str(), ext.empty() ? "" : ")", data.size());
        if (ext == "mpc")
            snprintf(b, sizeof(b), "Musepack sound (%zu bytes): G Tool cannot play it. Export it (double-click) and play it in VLC or foobar2000.", data.size());
        showTextView(false);
        g_previewText += std::string("\r\n") + b;
        return;
    }
    setTextView(t);
}

#include "media_player.inc"
#include "anim_player.inc"

// what a .glb of this model takes along: the animation in the view, or the model's own
static const gt::Animation* glbAnimation(const std::string& path, const gt::Model& m) {
    static gt::Animation a;
    if (g_animActive && path == g_viewPath) return &g_anim;
    a = gt::Animation();
    return animLoadFile(path, a) && gt::animationFit(m, a) ? &a : nullptr;
}

static void updatePreview(const Entry& e) {
    mediaClose();
    g_preview = gt::Image();
    g_texPanX = g_texPanY = 0;
    g_previewText.clear();
    closeViewer();
    showTextView(false);
    ShowWindow(g_lodCombo, SW_HIDE);

    char head[MAX_PATH + 256];
    snprintf(head, sizeof(head), "%s\r\n%u bytes", e.path.c_str(), (unsigned)e.size);
    g_previewText = head;
    g_previewText += sourceLine(e);

    Bytes data;
    std::string readError;
    if (!readAsset(e, data, &readError)) {
        g_previewText += "\r\n";
        g_previewText += readError.empty() ? "(could not read asset)" : readError;
        InvalidateRect(g_main, &g_previewRect, TRUE);
        return;
    }
    if (gt::isJetAnimation(data.data(), data.size())) {
        animOpen(e, data);
        InvalidateRect(g_main, &g_previewRect, TRUE);
        return;
    }
    if (gt::isModelPath(e.path) || gt::isBdae(data.data(), data.size())) {
        // a car file brings its other detail levels along, so the LOD list
        // under the view has them all; a LOD file on its own shows itself
        bool allLods = gt::bdaeLodName(e.path) == "LOD0";
        std::vector<std::string> report;
        gt::BdaeInfo info;
        HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
        gt::Model m = loadModelAsset(e, data, allLods, &report, &info);
        SetCursor(old);
        if (m.valid) {
            char b2[320] = "";
            if (gt::isJetModelPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nAsphalt 9 model (.jmodel)");
            } else if (gt::isJetTrackPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nAsphalt Legends track");
            } else if (gt::isJetCollisionPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nAsphalt 9 collision (.jcol): the shapes the game collides with");
            } else if (gt::isUgtModelPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nAsphalt: Urban GT 2 graphic object (PSP, edit.mfd)");
            } else if (gt::isClaraLevelPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nGameloft level (Asphalt 8 / Overdrive / Xtreme)");
            } else if (gt::isAoModelPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nGameloft .pig model (Asphalt 8 / Overdrive / Xtreme)");
            } else if (gt::isGtrModelPath(e.path) && (e.path.find("objectslib.bar/") != std::string::npos ||
                                                      e.path.find("sceneslib.bar/") != std::string::npos)) {
                snprintf(b2, sizeof(b2), "\r\nFerrari GT: Evolution %s",
                         gt::extensionOf(e.path) == "model" ? "car"
                         : gt::extensionOf(e.path) == "track" ? "track, put together from its scene" : "mesh");
            } else if (gt::isGtrModelPath(e.path) && e.path.find(".bar/") != std::string::npos) {
                snprintf(b2, sizeof(b2), "\r\nAsphalt 5 %s (package_general.bar)",
                         gt::extensionOf(e.path) == "model" ? "model (named parts)"
                         : gt::extensionOf(e.path) == "track" ? "track" : "mesh");
            } else if (gt::isGtrModelPath(e.path)) {
                snprintf(b2, sizeof(b2), "\r\nGT Racing %s",
                         gt::extensionOf(e.path) == "model" ? "model (named parts)"
                         : gt::extensionOf(e.path) == "track" ? "track, put together from its layout" : "mesh");
            } else if (gt::isA4ModelPath(e.path)) {
                std::string ext = gt::extensionOf(e.path);
                snprintf(b2, sizeof(b2), "\r\nAsphalt 4 %s",
                         ext == "bg" ? "track scenery (.bg)" : ext == "vobj" ? "object (.vobj)" : "mesh (.obj)");
            } else if (gt::isCtrModelPath(e.path)) {
                // (the reader's own line says it)
            } else {
                snprintf(b2, sizeof(b2), "\r\nGlitch BDAE (%s): %d geometries, %d materials, %d textures, %d nodes",
                         info.compression.c_str(), info.geometries, info.materials, info.textures, info.nodes);
            }
            g_previewText += b2;
            for (const std::string& r : report) g_previewText += "\r\n" + r;
            for (const std::string& w : m.warnings) g_previewText += "\r\n" + w;
            size_t nv = 0, nt = 0, uv = 0;
            for (auto& mesh : m.meshes) {
                nv += mesh.positions.size() / 3;
                nt += mesh.indices.size() / 3;
                if (mesh.uvs.size() / 2 == mesh.positions.size() / 3) uv++;
            }
            snprintf(b2, sizeof(b2), "\r\n%u mesh part(s), %u vertices, %u triangles, %u with UVs, %u empties",
                     (unsigned)m.meshes.size(), (unsigned)nv, (unsigned)nt, (unsigned)uv, (unsigned)m.points.size());
            g_previewText += b2;
            g_viewPath = e.path;
            openViewer(std::move(m));
            if (!g_missingTextures.empty()) {
                g_previewText += "\r\nNot in the files opened: ";
                for (size_t k = 0; k < g_missingTextures.size() && k < 4; ++k)
                    g_previewText += (k ? ", " : "") + gt::baseName(g_missingTextures[k]);
                if (g_missingTextures.size() > 4)
                    g_previewText += " and " + std::to_string(g_missingTextures.size() - 4) + " more";
            }
            g_previewText += g_viewModel.scene
                ? "\r\nG stands you on the road (again: another spot), F shows it all. Hold the right button to look around, with W A S D to fly and E / Q for up / down (Shift: faster). "
                  "Drag turns the whole track, the wheel goes closer. The list under the view has its other parts. "
                  "Double-click the tree item to save as FBX, OBJ or GLB."
                : "\r\nDrag to turn, right-drag to slide, wheel to zoom, Ctrl+drag moves the model. "
                             "Double-click the tree item to save as FBX, OBJ or GLB.";
            animOffer(e.path, std::string());
        } else if (animOpen(e, data)) {
            // (an animation alone: shown on its model)
        } else {
            g_previewText += "\r\n";
            g_previewText += m.warnings.empty() ? "(model could not be read)" : m.warnings[0];
        }
        InvalidateRect(g_main, &g_previewRect, TRUE);
        return;
    }
    if (gt::isTexturePath(e.path)) {
        gt::Image img;
        std::string info;
        char b2[200] = "";
        if (gt::decodeTextureFile(data.data(), data.size(), img, &info)) {
            g_preview = img;
            g_previewText += "\r\n" + info;
            snprintf(b2, sizeof(b2), "\r\n%d x %d, %d channels - double-click to save as PNG, JPG, BMP, TGA or DDS",
                     img.width, img.height, img.channels);
            g_previewText += b2;
        } else {
            g_previewText += "\r\n(this picture did not decode" + (info.empty() ? std::string() : ": " + info) + ")";
        }
        InvalidateRect(g_main, &g_previewRect, TRUE);
        return;
    }
    if (isMediaPath(e.path)) {
        std::string ext = gt::lowerAscii(gt::extensionOf(e.path));
        const char* what = ext == "mov" ? "QuickTime movie (.mov)" : ext == "m4v" ? "MPEG-4 movie (.m4v)"
                         : ext == "mp4" ? "MPEG-4 movie (.mp4)" : ext == "wav" ? "WAVE sound (.wav)"
                         : isMovieExt(e.path) ? "movie" : "sound";
        g_previewText += std::string("\r\n") + what;
        mediaOpen(e, data);
        if (g_mp) {
            g_previewText += g_mediaHasVideo ? " - playing; click the picture to pause" : " - playing";
            g_previewText += "\r\n\"Original file\" saves it as it is in the game.";
        }
        InvalidateRect(g_main, &g_previewRect, TRUE);
        return;
    }
    // no picture, no model: show whatever the file says
    showAssetText(e, data);
    if (g_textActive && gt::extensionOf(e.path) == "tx")
        g_previewText += "\r\nA model's description: the textures and colours its materials take. "
                         "G Tool applies it when the model is shown and exported.";
    InvalidateRect(g_main, &g_previewRect, TRUE);
}
static void paintPreview(HDC hdc) {
    HBRUSH bg = CreateSolidBrush(pal().previewBg);
    FillRect(hdc, &g_previewRect, bg);
    DeleteObject(bg);

    RECT text = g_previewRect;
    text.top = text.bottom - (kInfoH - 5);
    text.left += 10;
    text.right -= 10;
    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT old = (HFONT)SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, pal().text);
    std::wstring wt = widen(g_previewText);
    DrawTextW(hdc, wt.c_str(), -1, &text, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(hdc, old);

    if (g_viewActive) { paintViewer(hdc); return; }
    if (g_textActive) return;   // the text control covers the pane
    if (!g_preview.ok()) return;

    RECT area = g_previewRect;
    area.bottom -= kInfoH;
    int aw = area.right - area.left - 20, ah = area.bottom - area.top - 20;
    if (aw <= 0 || ah <= 0) return;
    // Fit the picture to the pane (small textures are enlarged, up to 8x, the
    // way Frosty shows them) on a chequered board that shows through wherever
    // the texture is transparent.
    double scale = std::min((double)aw / g_preview.width, (double)ah / g_preview.height);
    scale = std::min(scale, 8.0);
    if (g_texZoom > 0) scale = g_texZoom;
    int dw = std::max(1, (int)(g_preview.width * scale));
    int dh = std::max(1, (int)(g_preview.height * scale));
    // the slide stays within the picture: some of it is always in the pane
    if (g_texZoom > 0) {
        int mx = std::max(0, (dw - aw) / 2 + 40), my = std::max(0, (dh - ah) / 2 + 40);
        g_texPanX = std::min(std::max(g_texPanX, -mx), mx);
        g_texPanY = std::min(std::max(g_texPanY, -my), my);
    } else {
        g_texPanX = g_texPanY = 0;
    }
    int ox = (aw - dw) / 2 + g_texPanX, oy = (ah - dh) / 2 + g_texPanY;
    std::vector<uint8_t> bgra((size_t)aw * ah * 4);
    int ch = g_preview.channels;
    const uint8_t light = g_dark ? 0x4A : 0xFF, darkC = g_dark ? 0x36 : 0xCC;
    std::vector<int> srcX(aw, -1);
    for (int x = 0; x < aw; ++x) {
        int ix = x - ox;
        if (ix >= 0 && ix < dw) srcX[x] = std::min(g_preview.width - 1, (int)(ix / scale));
    }
    for (int y = 0; y < ah; ++y) {
        int iy = y - oy;
        int sy = (iy >= 0 && iy < dh) ? std::min(g_preview.height - 1, (int)(iy / scale)) : -1;
        for (int x = 0; x < aw; ++x) {
            uint8_t bg = (((x >> 4) + (y >> 4)) & 1) ? darkC : light;
            uint8_t r = bg, g = bg, b = bg;
            if (sy >= 0 && srcX[x] >= 0) {
                const uint8_t* px = g_preview.pixels.data() +
                                    ((size_t)sy * g_preview.width + srcX[x]) * ch;
                uint8_t pr, pg, pb, pa = 255;
                if (ch == 1) { pr = pg = pb = px[0]; }
                else { pr = px[0]; pg = px[1]; pb = px[2]; if (ch == 4) pa = px[3]; }
                // one channel alone, as grey and solid
                switch (g_texChannel) {
                case 1: pg = pb = pr; pa = 255; break;
                case 2: pr = pb = pg; pa = 255; break;
                case 3: pr = pg = pb; pa = 255; break;
                case 4: pr = pg = pb = pa; pa = 255; break;
                case 5: pa = 255; break;
                }
                r = (uint8_t)((pr * pa + bg * (255 - pa)) / 255);
                g = (uint8_t)((pg * pa + bg * (255 - pa)) / 255);
                b = (uint8_t)((pb * pa + bg * (255 - pa)) / 255);
            }
            uint8_t* d = &bgra[((size_t)y * aw + x) * 4];
            d[0] = b; d[1] = g; d[2] = r; d[3] = 255;
        }
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = aw;
    bi.bmiHeader.biHeight = -ah;   // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(hdc, area.left + 10, area.top + 10, aw, ah, 0, 0, 0, ah,
                      bgra.data(), &bi, DIB_RGB_COLORS);
    // size and format, like Frosty's corner label
    wchar_t lbl[96];
    static const wchar_t* chName[] = { L"", L"  red", L"  green", L"  blue", L"  alpha", L"  no alpha" };
    swprintf(lbl, 96, L"%d x %d   %d%%%ls", g_preview.width, g_preview.height, (int)std::lround(scale * 100),
             chName[std::min(std::max(g_texChannel, 0), 5)]);
    HFONT oldF = (HFONT)SelectObject(hdc, GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, g_dark ? RGB(230, 230, 230) : RGB(20, 20, 20));
    TextOutW(hdc, area.left + 16, area.top + 14, lbl, (int)wcslen(lbl));
    SelectObject(hdc, oldF);
}

// A texture a model refers to, decoded and made into what the reference asks
// for (#glass:). What the PNG export and the .glb share. `direct`: see above.
static bool imageForTextureRef(const std::string& ref, gt::Image& img, bool direct = false) {
    int idx = findAsset(ref);
    if (idx < 0) return false;
    Bytes raw;
    bool ok = direct ? g_lib.read(g_all[idx].lib, raw) : readAsset(g_all[idx], raw);
    return ok && gt::decodeTextureRef(ref, raw.data(), raw.size(), img);
}

// The textures a model uses that the library has, and the PNG name each one
// is written under beside the model (file names alone, so any 3D program
// finds them there)
static std::map<std::string, std::string> modelTextureNames(const gt::Model& m) {
    std::map<std::string, std::string> leafFor;
    std::set<std::string> taken;
    std::vector<std::string> refs;
    for (const auto& mesh : m.meshes) refs.push_back(mesh.texture);
    for (const auto& mt : m.materials) refs.push_back(mt.normal);     // the normal maps go along too
    for (const std::string& t : refs) {
        if (t.empty() || leafFor.count(t) || findAsset(t) < 0) continue;
        std::string leaf = gt::textureRefName(t);
        std::string png = leaf + ".png";
        for (int k = 2; taken.count(png); ++k) png = leaf + "_" + std::to_string(k) + ".png";
        taken.insert(png);
        leafFor[t] = png;
    }
    return leafFor;
}

static void renameTextures(gt::Model& m, const std::map<std::string, std::string>& leafFor) {
    for (auto& mesh : m.meshes) {
        auto it = leafFor.find(mesh.texture);
        if (it != leafFor.end()) mesh.texture = it->second;
    }
    for (auto& mt : m.materials) {
        auto it = leafFor.find(mt.diffuse);
        if (it != leafFor.end()) mt.diffuse = it->second;
        it = leafFor.find(mt.normal);
        if (it != leafFor.end()) mt.normal = it->second;
    }
}

// Build the Save-As filter string for an asset; filterIndex maps to formats[].
static void buildFilter(const std::string& assetPath,
                        std::wstring& filter, std::vector<std::string>& formats) {
    formats = gt::formatsFor(assetPath);
    std::wstring f;
    auto add = [&](const wchar_t* label, const wchar_t* pattern) {
        f += label; f.push_back(0);
        f += pattern; f.push_back(0);
    };
    for (const std::string& fmt : formats) {
        if (fmt == "fbx")      add(L"Autodesk FBX (*.fbx)", L"*.fbx");
        else if (fmt == "obj") add(L"Wavefront OBJ (*.obj)", L"*.obj");
        else if (fmt == "glb") add(L"glTF 2.0 binary, textures inside (*.glb)", L"*.glb");
        else if (fmt == "png") add(L"PNG image (*.png)", L"*.png");
        else if (fmt == "jpg") add(L"JPEG image (*.jpg)", L"*.jpg");
        else if (fmt == "bmp") add(L"Windows bitmap (*.bmp)", L"*.bmp");
        else if (fmt == "tga") add(L"Targa image (*.tga)", L"*.tga");
        else if (fmt == "dds") add(L"DirectDraw surface, 32-bit (*.dds)", L"*.dds");
    }
    f.push_back(0);
    filter.swap(f);
}

static void saveAsset(HWND owner, const Entry& e) {
    std::wstring filter;
    std::vector<std::string> formats;
    buildFilter(e.path, filter, formats);
    if (formats.empty()) {
        MessageBoxW(owner, L"G Tool exports models and textures. This asset is neither - "
                           L"its contents are shown in the preview.",
                    L"Export", MB_ICONINFORMATION);
        return;
    }

    std::string stem = gt::baseName(gt::exportStem(e.path));
    std::wstring name = widen(stem);
    name.resize(MAX_PATH, 0);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter.c_str();
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = &name[0];
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Export asset as";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    std::wstring defExt = widen(formats[0]);
    ofn.lpstrDefExt = defExt.c_str();

    if (!GetSaveFileNameW(&ofn)) return;

    size_t idx = ofn.nFilterIndex >= 1 ? (size_t)(ofn.nFilterIndex - 1) : 0;
    if (idx >= formats.size()) idx = 0;
    std::string fmt = formats[idx];

    Bytes data;
    std::string readError;
    if (!readAsset(e, data, &readError)) {
        std::wstring msg = L"Could not read this asset from the game files.";
        if (!readError.empty()) msg += L"\n\n" + widen(readError);
        MessageBoxW(owner, msg.c_str(), L"Export failed", MB_ICONERROR);
        return;
    }
    std::string target = narrow(std::wstring(&name[0]));
    if (gt::extensionOf(target) != fmt) target = gt::stripExtension(target) + "." + fmt;

    if (gt::isTexturePath(e.path)) {
        gt::Image img;
        std::string info;
        Bytes out;
        if (!gt::decodeTextureFile(data.data(), data.size(), img, &info) || !gt::encodeImageAs(img, fmt, out)) {
            MessageBoxW(owner, widen("This picture did not decode" + (info.empty() ? std::string(".") : ": " + info)).c_str(),
                        L"Export failed", MB_ICONERROR);
            return;
        }
        if (!gt::writeFile(target, out)) {
            MessageBoxW(owner, L"Could not write the file.", L"Export failed", MB_ICONERROR);
            return;
        }
        char msg[MAX_PATH + 200];
        snprintf(msg, sizeof(msg), "Saved %s - %d x %d, %u bytes", target.c_str(), img.width, img.height,
                 (unsigned)out.size());
        setStatus(msg);
        logLine("export: %s -> %s", e.path.c_str(), target.c_str());
        return;
    }

    // ---- a model ----
    // A car's other detail levels live in files of their own; the export can
    // take them along, each under its own LOD group, as the viewer lists them
    bool allLods = false;
    std::vector<std::string> lods = gt::bdaeSiblingLods(e.path, librarySource());
    if (!lods.empty()) {
        std::wstring list;
        for (const std::string& l : lods) list += (list.empty() ? L"" : L", ") + widen(gt::bdaeLodName(l));
        std::wstring q = L"This car has " + std::to_wstring(lods.size()) + L" more detail level(s) in files of "
                         L"their own (" + list + L").\n\n"
                         L"Yes - export every LOD in one file, each under its own group\n"
                         L"No - this file only (LOD0)";
        int a = MessageBoxW(owner, q.c_str(), L"Export LODs", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (a == IDCANCEL) return;
        allLods = a == IDYES;
    }
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    gt::Model m = loadModelAsset(e, data, allLods);
    SetCursor(old);
    if (!m.valid) {
        MessageBoxW(owner, widen("This model could not be read: " +
                                 (m.warnings.empty() ? std::string("?") : m.warnings[0])).c_str(),
                    L"Export failed", MB_ICONERROR);
        return;
    }
    // The textures the model uses, found in the library: offered with the
    // model, as PNGs beside it, and then the model names them by file name
    // alone so any 3D program finds them.
    std::map<std::string, std::string> leafFor = modelTextureNames(m);
    std::vector<std::pair<std::string, std::string>> exportTextures;
    if (!leafFor.empty() && fmt != "glb") {     // a .glb takes them inside, unasked
        std::wstring q = L"Export the " + std::to_wstring(leafFor.size()) +
                         L" texture(s) this model uses as well?\n\n"
                         L"Yes - the model and its textures, as PNG files in the "
                         L"same folder, already linked to the model.\n"
                         L"No - the model only.";
        int a = MessageBoxW(owner, q.c_str(), L"Export textures", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (a == IDCANCEL) return;
        if (a == IDYES) {
            exportTextures.assign(leafFor.begin(), leafFor.end());
            renameTextures(m, leafFor);
        }
    }
    Bytes out;
    std::string glbNote;
    bool wrote = false;
    old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    if (fmt == "glb") {
        // one file: every texture decoded and put inside as PNG
        wrote = gt::writeGlb(m, out, [&](const std::string& ref) {
            gt::Image img;
            return imageForTextureRef(ref, img) ? gt::encodePng(img) : Bytes();
        }, &glbNote, stem, glbAnimation(e.path, m));
        wrote = wrote && gt::writeFile(target, out);
    } else {
        // an OBJ takes its .mtl along, so the textures are linked
        wrote = gt::saveModelFile(m, fmt, target);
    }
    SetCursor(old);
    if (!wrote) {
        MessageBoxW(owner, L"Could not write the file.", L"Export failed", MB_ICONERROR);
        return;
    }
    char msg[MAX_PATH + 320];
    snprintf(msg, sizeof(msg), "Saved %u bytes to %s%s%s", (unsigned)gt::fileSizeOf(target), target.c_str(),
             glbNote.empty() ? "" : " - ", glbNote.c_str());
    // the textures, beside the model
    if (!exportTextures.empty()) {
        std::string dir = target.substr(0, target.find_last_of("\\/") + 1);
        int ok = 0, bad = 0;
        old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
        for (const auto& t : exportTextures) {
            gt::Image img;
            Bytes png = imageForTextureRef(t.first, img) ? gt::encodePng(img) : Bytes();
            if (!png.empty() && gt::writeFile(dir + t.second, png)) ++ok; else ++bad;
        }
        SetCursor(old);
        snprintf(msg, sizeof(msg), "Saved %s and %d texture(s)%s", target.c_str(), ok,
                 bad ? " (some did not decode)" : "");
        logLine("export: %s with %d texture(s), %d failed", target.c_str(), ok, bad);
    }
    setStatus(msg);
}

// batch convert everything currently shown
// Writing many assets out runs on a worker thread, with the same progress
// bar as reading the game, so the window stays alive. "Extract" writes the
// files as the game has them; "convert" writes what they are for everyone
// else: PNG textures, FBX models, WAV sounds.
struct ExportJob {
    bool raw = false;        // the files as they are in the game, unconverted
    std::vector<int> entries;
    std::string outDir;
    std::string strip;       // folder prefix left out of the written paths
};

// the batch export's model format (Export tab): fbx, glb or obj
static std::string g_exportModelFmt = "fbx";
static std::atomic<bool> g_exportCancel{false};

struct ExportRun {
    ExportJob* job;
    gt::AssetSource src;
    std::atomic<size_t> next{0}, done{0};
    std::atomic<int> written{0}, failed{0}, skipped{0}, textures{0};
    std::atomic<DWORD> lastTick{0};
    CRITICAL_SECTION lock;     // the log and the progress line
};

static void exportOne(ExportRun& run, const Entry& e) {
    ExportJob* job = run.job;
    bool model = gt::isModelPath(e.path), texture = gt::isTexturePath(e.path);
    if (!job->raw && !model && !texture) { ++run.skipped; return; }
    Bytes data;
    // g_busy is set by this export itself, which readAsset() would take
    // for a library rebuild; the library is not being rebuilt, so read it
    // directly
    std::string readErr;
    if (!g_lib.read(e.lib, data, &readErr)) {
        int f = ++run.failed;
        EnterCriticalSection(&run.lock);
        if (f <= 20) logLine("export: could not read %s: %s", e.path.c_str(), readErr.c_str());
        LeaveCriticalSection(&run.lock);
        return;
    }
    std::string rel = e.path;
    if (!job->strip.empty() && rel.compare(0, job->strip.size(), job->strip) == 0)
        rel.erase(0, job->strip.size());
    while (!rel.empty() && rel[0] == '/') rel.erase(0, 1);
    const std::string& mfmt = g_exportModelFmt;
    if (!job->raw) rel = gt::exportStem(rel) + (model ? "." + mfmt : std::string(".png"));
    for (auto& c : rel) {
        if (c == '/') c = '\\';
        else if (c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
    }
    std::string target = job->outDir + "\\" + rel;
    Bytes out;
    bool ok = false;
    try {
        if (job->raw) {
            ok = gt::writeFile(target, data);
        } else if (texture) {
            gt::Image img;
            ok = gt::decodeTextureFile(data.data(), data.size(), img) && gt::encodeImageAs(img, "png", out) &&
                 gt::writeFile(target, out);
        } else {
            gt::Model m = gt::loadGameModel(e.path, data, run.src, false);
            if (m.valid && mfmt == "glb") {
                // one file, its textures inside
                std::string stem = gt::stripExtension(gt::baseName(target));
                gt::Animation own;            // the animations in the file itself go along
                ok = gt::writeGlb(m, out, [&](const std::string& ref) {
                    gt::Image img;
                    return imageForTextureRef(ref, img, true) ? gt::encodePng(img) : Bytes();
                }, nullptr, stem, gt::loadAnyAnimation(data.data(), data.size(), own, nullptr) && gt::animationFit(m, own) ? &own : nullptr) && gt::writeFile(target, out);
            } else if (m.valid) {
                // the model and its textures, as PNGs beside it and linked
                std::map<std::string, std::string> leafFor = modelTextureNames(m);
                renameTextures(m, leafFor);
                gt::makeDirsFor(target);
                ok = gt::saveModelFile(m, mfmt, target);
                std::string dir = target.substr(0, target.find_last_of('\\') + 1);
                for (const auto& t : leafFor) {
                    gt::Image img;
                    if (ok && imageForTextureRef(t.first, img, true) && gt::writeFile(dir + t.second, gt::encodePng(img)))
                        ++run.textures;
                }
            }
        }
    } catch (...) {
        ok = false;
    }
    if (ok) ++run.written;
    else {
        int f = ++run.failed;
        EnterCriticalSection(&run.lock);
        if (f <= 20) logLine("export: could not export %s", e.path.c_str());
        LeaveCriticalSection(&run.lock);
    }
}

static DWORD WINAPI exportWorker(LPVOID param) {
    ExportRun& run = *static_cast<ExportRun*>(param);
    size_t total = run.job->entries.size();
    for (;;) {
        if (g_exportCancel) return 0;
        size_t k = run.next++;
        if (k >= total) return 0;
        const Entry& e = g_all[run.job->entries[k]];
        exportOne(run, e);
        size_t d = ++run.done;
        DWORD now = GetTickCount(), last = run.lastTick;
        if ((now - last > 120 && run.lastTick.compare_exchange_strong(last, now)) || d == total) {
            char buf[512];
            snprintf(buf, sizeof(buf), "Exporting %u / %u: %s   (Esc: stop)", (unsigned)d, (unsigned)total,
                     gt::baseName(e.path).c_str());
            EnterCriticalSection(&run.lock);
            postProgress(buf, d, total);
            LeaveCriticalSection(&run.lock);
        }
    }
}

static DWORD WINAPI exportThreadProc(LPVOID param) {
    ExportJob* job = static_cast<ExportJob*>(param);
    ExportRun* run = new ExportRun;
    run->job = job;
    run->src = librarySource(true);
    InitializeCriticalSection(&run->lock);
    // as many workers as the machine has cores (the files are independent)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    int n = (int)std::min<size_t>(std::max<DWORD>(1, si.dwNumberOfProcessors), 16);
    n = (int)std::min<size_t>((size_t)n, std::max<size_t>(1, job->entries.size()));
    std::vector<HANDLE> th;
    for (int i = 1; i < n; ++i) {
        HANDLE h = CreateThread(nullptr, 0, exportWorker, run, 0, nullptr);
        if (h) th.push_back(h);
    }
    exportWorker(run);
    if (!th.empty()) WaitForMultipleObjects((DWORD)th.size(), th.data(), TRUE, INFINITE);
    for (HANDLE h : th) CloseHandle(h);
    bool cancelled = g_exportCancel.exchange(false);
    int written = run->written, failed = run->failed;
    logLine("export: %d written, %d failed, %d not models or textures, %d model textures, %d worker(s)%s", written,
            failed, (int)run->skipped, (int)run->textures, n, cancelled ? ", stopped" : "");
    DeleteCriticalSection(&run->lock);
    delete run;
    delete job;
    g_busy = false;
    PostMessageW(g_main, WM_APP_EXPORTED, (WPARAM)written, (LPARAM)(failed | (cancelled ? 0x40000000 : 0)));
    return 0;
}

static void startExport(HWND owner, std::vector<int> entries, const std::string& strip, bool raw = false) {
    if (g_busy) {
        MessageBoxW(owner, L"Still busy - one moment.", L"G Tool", MB_ICONINFORMATION);
        return;
    }
    if (!raw)
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](int i) {
                          return !gt::isModelPath(g_all[i].path) && !gt::isTexturePath(g_all[i].path);
                      }), entries.end());
    if (entries.empty()) {
        MessageBoxW(owner, raw ? L"There are no files here." : L"There are no models or textures to export here.",
                    L"G Tool", MB_ICONINFORMATION);
        return;
    }
    std::string outDir;
    if (!pickFolder(owner, raw ? L"Choose a folder for the original files (saved as they are in the game)"
                               : (L"Choose a folder for the exported models (" +
                                  widen(g_exportModelFmt == "glb" ? std::string("glTF") : g_exportModelFmt == "obj" ? std::string("OBJ") : std::string("FBX")) +
                                  L") and textures (PNG)").c_str(), outDir))
        return;
    closeViewer();
    // the lookups the export makes are built here, on the window's thread
    findAssetOne("\x01");      // a name no asset has: builds both name maps
    entryByPath("");
    ExportJob* job = new ExportJob;
    job->entries = std::move(entries);
    job->outDir = outDir;
    job->strip = strip;
    job->raw = raw;
    g_exportCancel = false;
    g_busy = true;
    logLine("export: %u asset(s) to %s", (unsigned)job->entries.size(), outDir.c_str());
    HANDLE th = CreateThread(nullptr, 0, exportThreadProc, job, 0, nullptr);
    if (!th) { g_busy = false; delete job; return; }
    CloseHandle(th);
}

// every asset under a folder of the tree (search and filter applied)
static std::vector<int> entriesUnder(const std::string& dir) {
    std::vector<int> out;
    std::string prefix = dir.empty() ? std::string() : dir + "/";
    for (int i = 0; i < (int)g_all.size(); ++i)
        if (passesFilter(g_all[i]) && g_all[i].path.compare(0, prefix.size(), prefix) == 0)
            out.push_back(i);
    return out;
}

static void convertAllShown(HWND owner) {
    if (g_all.empty()) {
        MessageBoxW(owner, L"Open a game folder first.", L"Nothing to convert", MB_ICONINFORMATION);
        return;
    }
    startExport(owner, entriesUnder(""), "");
}

// ---- several rows at once: Ctrl+click adds or removes a row, Shift+click
// takes every row from the last one clicked, as in Windows Explorer. The
// tree control itself selects one row only; the others are drawn
// highlighted (NM_CUSTOMDRAW) and kept here.
static std::vector<int> selectedEntries(std::string* strip) {
    std::set<int> pick;
    for (HTREEITEM it : g_multi) {
        auto d = g_itemToDir.find(it);
        if (d != g_itemToDir.end()) { for (int i : entriesUnder(d->second)) pick.insert(i); continue; }
        auto e = g_itemToEntry.find(it);
        if (e != g_itemToEntry.end() && e->second >= 0 && (size_t)e->second < g_all.size()) pick.insert(e->second);
    }
    std::vector<int> out(pick.begin(), pick.end());
    // the folders the files share stay out of the copies' paths
    if (strip) {
        strip->clear();
        bool first = true;
        for (int i : out) {
            std::string dir = g_all[i].path.substr(0, g_all[i].path.find_last_of('/') == std::string::npos
                                                         ? 0 : g_all[i].path.find_last_of('/'));
            if (first) { *strip = dir; first = false; continue; }
            // the longest run of whole folders both paths start with
            std::string a = *strip + "/", b = dir + "/";
            size_t k = 0, keep = 0;
            while (k < a.size() && k < b.size() && a[k] == b[k]) { if (a[k] == '/') keep = k; ++k; }
            k = keep;
            strip->resize(k);
        }
    }
    return out;
}

static void showMultiStatus() {
    if (g_multi.size() < 2) return;
    std::string strip;
    size_t n = selectedEntries(&strip).size();
    char b[200];
    snprintf(b, sizeof(b), "%u rows selected (%u asset(s)) - right-click, or the Export button, to export them all.",
             (unsigned)g_multi.size(), (unsigned)n);
    setStatus(b);
}

static void exportSelected(HWND owner, bool) {
    std::string strip;
    std::vector<int> e = selectedEntries(&strip);
    if (e.empty()) {
        HTREEITEM sel = TreeView_GetSelection(g_tree);
        auto d = g_itemToDir.find(sel);
        auto it = g_itemToEntry.find(sel);
        if (d != g_itemToDir.end()) e = entriesUnder(d->second);
        else if (it != g_itemToEntry.end() && it->second >= 0) e.push_back(it->second);
        if (!e.empty()) {
            std::string p = g_all[e[0]].path;
            strip = p.find('/') == std::string::npos ? std::string() : p.substr(0, p.find_last_of('/'));
            if (d != g_itemToDir.end()) {
                size_t slash = d->second.find_last_of('/');
                strip = slash == std::string::npos ? std::string() : d->second.substr(0, slash);
            }
        }
    }
    startExport(owner, e, strip);
}

// One asset's bytes exactly as the game has them, through a Save As box
static void saveOriginal(HWND owner, const Entry& e) {
    Bytes data;
    std::string err;
    if (!readAsset(e, data, &err)) {
        MessageBoxW(owner, (L"Could not read " + widen(e.path) + L":\n\n" + widen(err)).c_str(), L"G Tool",
                    MB_ICONERROR);
        return;
    }
    std::wstring leaf = widen(gt::baseName(e.path));
    wchar_t file[MAX_PATH] = L"";
    wcsncpy(file, leaf.c_str(), MAX_PATH - 1);
    std::wstring ext = widen(gt::extensionOf(e.path));
    std::wstring filter = (ext.empty() ? std::wstring(L"File") : L"." + ext + L" file") + L'\0' +
                          (ext.empty() ? std::wstring(L"*.*") : L"*." + ext) + L'\0' + L"All files" + L'\0' +
                          L"*.*" + L'\0' + L'\0';
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Save the original file (as it is in the game)";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;
    std::string target = narrow(file);
    if (gt::writeFile(target, data)) {
        logLine("original: %s -> %s (%u bytes)", e.path.c_str(), target.c_str(), (unsigned)data.size());
        char buf[512];
        snprintf(buf, sizeof(buf), "Saved the original file: %s (%u bytes).", target.c_str(), (unsigned)data.size());
        setStatus(buf);
    } else {
        MessageBoxW(owner, (L"Could not write " + widen(target)).c_str(), L"G Tool", MB_ICONERROR);
    }
}

// The original files of what is selected: one row through Save As, a
// folder or several rows into a folder, their paths kept
static void extractSelected(HWND owner) {
    if (g_all.empty()) {
        MessageBoxW(owner, L"Open a game first.", L"G Tool", MB_ICONINFORMATION);
        return;
    }
    std::string strip;
    std::vector<int> e = selectedEntries(&strip);
    if (e.empty()) {
        HTREEITEM sel = TreeView_GetSelection(g_tree);
        auto d = g_itemToDir.find(sel);
        auto it = g_itemToEntry.find(sel);
        if (it != g_itemToEntry.end() && it->second >= 0 && (size_t)it->second < g_all.size()) {
            saveOriginal(owner, g_all[it->second]);
            return;
        }
        if (d == g_itemToDir.end()) {
            MessageBoxW(owner, L"Select a file or a folder in the tree first.", L"G Tool", MB_ICONINFORMATION);
            return;
        }
        e = entriesUnder(d->second);
        size_t slash = d->second.find_last_of('/');
        strip = slash == std::string::npos ? std::string() : d->second.substr(0, slash);
    }
    startExport(owner, e, strip, true);
}

// right-click on the tree: export a whole folder, or the rows selected
static void treeContextMenu(HWND hwnd) {
    POINT screen;
    GetCursorPos(&screen);
    POINT pt = screen;
    ScreenToClient(g_tree, &pt);
    TVHITTESTINFO hit{};
    hit.pt = pt;
    HTREEITEM item = (HTREEITEM)SendMessageW(g_tree, TVM_HITTEST, 0, (LPARAM)&hit);
    if (!item) return;
    if (g_multi.size() >= 2 && g_multi.count(item)) {
        std::string strip;
        size_t n = selectedEntries(&strip).size();
        HMENU menu = CreatePopupMenu();
        std::wstring b = L"Export the selected assets - FBX models, PNG textures (" + std::to_wstring(n) + L")...";
        AppendMenuW(menu, MF_STRING, ID_CTX_SEL_CONVERT, b.c_str());
        std::wstring r = L"Save the original files, as they are in the game (" + std::to_wstring(n) + L")...";
        AppendMenuW(menu, MF_STRING, ID_CTX_SEL_RAW, r.c_str());
        int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
        if (cmd == ID_CTX_SEL_CONVERT) exportSelected(hwnd, true);
        else if (cmd == ID_CTX_SEL_RAW) extractSelected(hwnd);
        return;
    }
    TreeView_SelectItem(g_tree, item);
    auto dir = g_itemToDir.find(item);
    auto ent = g_itemToEntry.find(item);
    HMENU menu = CreatePopupMenu();
    if (dir != g_itemToDir.end()) {
        size_t n = entriesUnder(dir->second).size();
        std::wstring b = L"Export all models and textures in this folder - FBX, PNG (" +
                         std::to_wstring(n) + L" assets)...";
        AppendMenuW(menu, MF_STRING, ID_CTX_CONVERT, b.c_str());
        std::wstring r = L"Save the original files in this folder, as they are in the game (" +
                         std::to_wstring(entriesUnder(dir->second).size()) + L")...";
        AppendMenuW(menu, MF_STRING, ID_CTX_RAW_DIR, r.c_str());
    } else if (ent != g_itemToEntry.end()) {
        if (!gt::formatsFor(g_all[ent->second].path).empty())
            AppendMenuW(menu, MF_STRING, ID_CTX_SAVE, L"Export as...");
        AppendMenuW(menu, MF_STRING, ID_CTX_RAW, L"Save the original file...\tCtrl+Shift+E");
        AppendMenuW(menu, MF_STRING, ID_TOOLS_SHOW_SOURCE, L"Show the file this asset is in\tCtrl+L");
    } else {
        DestroyMenu(menu);
        return;
    }
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0,
                                  hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == ID_CTX_CONVERT) {
        // the folder's own name is kept: exporting "Cars/BMW_507" makes a
        // "BMW_507" folder in the chosen place
        std::string d = dir->second;
        size_t slash = d.find_last_of('/');
        std::string strip = slash == std::string::npos ? std::string() : d.substr(0, slash);
        startExport(hwnd, entriesUnder(d), strip);
    } else if (cmd == ID_CTX_RAW_DIR) {
        std::string d = dir->second;
        size_t slash = d.find_last_of('/');
        startExport(hwnd, entriesUnder(d), slash == std::string::npos ? std::string() : d.substr(0, slash), true);
    } else if (cmd == ID_CTX_RAW && ent->second >= 0 && (size_t)ent->second < g_all.size()) {
        saveOriginal(hwnd, g_all[ent->second]);
    } else if (cmd == ID_CTX_SAVE && ent->second >= 0 && (size_t)ent->second < g_all.size()) {
        saveAsset(hwnd, g_all[ent->second]);
    } else if (cmd == ID_TOOLS_SHOW_SOURCE) {
        PostMessageW(hwnd, WM_COMMAND, ID_TOOLS_SHOW_SOURCE, 0);
    }
}

// ----------------------------------------------------------------- reading a game

static void indexWorkerBody(std::string folder);

static void indexWorker(std::string folder) {
    g_busy = true;
    try {
        indexWorkerBody(folder);
    } catch (const std::exception& e) {
        logLine("indexing failed: %s", e.what());
        postProgress(std::string("Could not read the game files: ") + e.what());
    } catch (...) {
        logLine("indexing failed: unknown exception");
        postProgress("Could not read the game files.");
    }
    g_busy = false;
    PostMessageW(g_main, WM_APP_DONE, (WPARAM)(int)g_lib.warnings.size(),
                 (LPARAM)g_lib.archives.size());
}

// Each asset's date for sorting: the file's own for a loose file, its
// archive's for one inside an .obb.
static void fillEntryTimes() {
    std::map<int, uint64_t> byArchive;
    for (Entry& e : g_all) {
        if (e.lib >= g_lib.entries.size()) continue;
        int a = g_lib.entries[e.lib].archive;
        auto it = byArchive.find(a);
        if (it == byArchive.end()) {
            uint64_t t = 0;
            if (a >= 0 && (size_t)a < g_lib.archives.size()) {
                WIN32_FIND_DATAW fd;
                HANDLE h = FindFirstFileW(widen(g_lib.archives[a].path).c_str(), &fd);
                if (h != INVALID_HANDLE_VALUE) {
                    t = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) |
                        fd.ftLastWriteTime.dwLowDateTime;
                    FindClose(h);
                }
            }
            it = byArchive.emplace(a, t).first;
        }
        e.time = it->second;
    }
}

// Gameloft's Android games are folders of loose files once copied off the
// phone, or the .obb (a zip) itself; both are read where they are.
static void indexWorkerBody(std::string folder) {
    // a texture reference that needs a second picture (Asphalt 8's paint
    // mask) reads it from the library (one at a time: the lookup builds a map)
    {
        static std::mutex sideLock;
        gt::setTextureSideReader([](const std::string& p, Bytes& out) {
            std::lock_guard<std::mutex> g(sideLock);
            int i = findAssetOne(p);
            return i >= 0 && readAsset(g_all[i], out);
        });
    }
    // descend to where the game's files start if a folder above was chosen
    if (g_profile)
        for (const std::string& s : g_profile->folderSteps) {
            std::string cand = folder + s;
            DWORD attr = GetFileAttributesW(widen(cand).c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                folder = cand;
                break;
            }
        }
    std::vector<std::pair<std::string, std::string>> files;
    scanLooseFiles(folder, "", files);
    logLine("indexing: %u file(s) under %s", (unsigned)files.size(), folder.c_str());

    g_all.clear();
    g_lib.clear();
    ++g_allGen;
    DWORD lastTick = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        gt::indexLooseFile(files[i].first, files[i].second, g_lib);
        DWORD now = GetTickCount();
        if (now - lastTick > 120 || i + 1 == files.size()) {
            lastTick = now;
            char buf[256];
            snprintf(buf, sizeof(buf), "Reading %u / %u file(s) ... %u assets so far",
                     (unsigned)(i + 1), (unsigned)files.size(), (unsigned)g_lib.entries.size());
            postProgress(buf, i + 1, files.size());
        }
    }
    logLine("indexing: done, %u asset(s)", (unsigned)g_lib.entries.size());
    gt::noteEncrypted(g_lib);
    g_all.reserve(g_lib.entries.size());
    for (size_t i = 0; i < g_lib.entries.size(); ++i) {
        const gt::LibraryEntry& le = g_lib.entries[i];
        if (le.hidden) continue;           // an archive whose files are listed instead
        Entry e;
        e.path = le.path;
        e.lib = i;
        e.size = le.length;
        e.kind = le.kind;
        e.cat = gt::assetCategory(le.path, le.kind);
        g_all.push_back(std::move(e));
    }
    fillEntryTimes();
    // the caller clears g_busy and posts WM_APP_DONE, once, whatever happens
}

// Plain Win32 thread: std::thread is not available on every MinGW build.
struct IndexJob { std::string folder; };

static DWORD WINAPI indexThreadProc(LPVOID param) {
    IndexJob* job = static_cast<IndexJob*>(param);
    indexWorker(job->folder);
    delete job;
    return 0;
}

// ----------------------------------------------------------------- loading screen
//
// While a game is read, a Frosty-style card: the tool's icon and name on a
// dark gradient, the game's own art fading in on the right, and a strip
// along the bottom with what is being read and how far along it is.
static HWND g_splash = nullptr;
static std::string g_splashText = "Loading data";
static int g_splashPermille = -1, g_splashSpin = 0;
static const int kSplashW = 760, kSplashH = 300, kSplashStrip = 44;
static const UINT_PTR IDT_SPLASH = 46;

static void paintSplash(HWND hwnd, HDC target) {
    const int W = kSplashW, H = kSplashH;
    std::vector<uint8_t> px((size_t)W * H * 4);
    auto put = [&](int x, int y, int r, int g, int b) {
        uint8_t* d = &px[((size_t)y * W + x) * 4];
        d[0] = (uint8_t)b; d[1] = (uint8_t)g; d[2] = (uint8_t)r; d[3] = 255;
    };
    // the gradient
    for (int y = 0; y < H; ++y) {
        float t = (float)y / (H - kSplashStrip);
        int r = y < H - kSplashStrip ? (int)(0x46 + (0x2A - 0x46) * t) : 0x1C;
        int g = y < H - kSplashStrip ? (int)(0x46 + (0x2A - 0x46) * t) : 0x1C;
        int b = y < H - kSplashStrip ? (int)(0x4E + (0x31 - 0x4E) * t) : 0x21;
        for (int x = 0; x < W; ++x) put(x, y, r, g, b);
    }
    // the game's art on the right, fading in from the left over 160 px
    const gt::Image* art = g_profile ? resourceImage(g_profile->splashResource) : nullptr;
    if (art) {
        gt::Image a = gt::toRgba(*art);
        int artH = H - kSplashStrip, artW = std::min(W - 280, artH * a.width / std::max(1, a.height));
        int x0 = W - artW;
        for (int y = 0; y < artH; ++y)
            for (int x = 0; x < artW; ++x) {
                int sx = x * a.width / artW, sy = y * a.height / artH;
                const uint8_t* s = &a.pixels[((size_t)sy * a.width + sx) * 4];
                float k = std::min(1.0f, x / 160.0f);
                k = k * k * (3 - 2 * k);
                uint8_t* d = &px[((size_t)y * W + x0 + x) * 4];
                d[0] = (uint8_t)(d[0] * (1 - k) + s[2] * k);
                d[1] = (uint8_t)(d[1] * (1 - k) + s[1] * k);
                d[2] = (uint8_t)(d[2] * (1 - k) + s[0] * k);
            }
    }
    // the progress line along the top of the strip: blue into cyan
    if (g_splashPermille >= 0) {
        int len = W * std::min(1000, g_splashPermille) / 1000;
        for (int y = H - kSplashStrip; y < H - kSplashStrip + 3; ++y)
            for (int x = 0; x < len; ++x) {
                float t = (float)x / W;
                put(x, y, (int)(0x2F + 0x10 * t), (int)(0x6F + 0x80 * t), (int)(0xD0 + 0x20 * t));
            }
    }
    HDC dc = CreateCompatibleDC(target);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { DeleteDC(dc); return; }
    memcpy(bits, px.data(), px.size());
    HGDIOBJ old = SelectObject(dc, bmp);
    // the tool's own icon, big
    const gt::Image* icon = resourceImage(IDR_APPICON_BIG);
    if (icon) drawImageAlpha(dc, *icon, 34, 46, 112, 112, RGB(0x40, 0x40, 0x48));
    SetBkMode(dc, TRANSPARENT);
    HFONT big = CreateFontW(-38, 0, 0, 0, FW_LIGHT, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Light");
    HFONT mid = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ of = SelectObject(dc, big);
    SetTextColor(dc, RGB(0xF2, 0xF2, 0xF2));
    TextOutW(dc, 166, 70, L"G Tool", 6);
    SelectObject(dc, mid);
    SetTextColor(dc, RGB(0xB8, 0xB8, 0xC0));
    TextOutW(dc, 168, 120, L"by GM25", 7);
    TextOutW(dc, 36, 196, L"" GT_VERSION, (int)wcslen(L"" GT_VERSION));
    if (g_profile) {
        std::wstring gn = widen(g_profile->name);
        TextOutW(dc, 36, 218, gn.c_str(), (int)gn.size());
    }
    // the strip: a turning arc and the text
    int cx = 24, cy = H - kSplashStrip / 2 + 1;
    HPEN arc = CreatePen(PS_SOLID, 2, RGB(0xE8, 0xE8, 0xE8));
    HGDIOBJ op = SelectObject(dc, arc);
    for (int k = 0; k < 8; ++k) {
        double a0 = (g_splashSpin * 30 + k * 30) * 3.14159265 / 180.0;
        if (k > 5) break;
        MoveToEx(dc, cx + (int)(7 * cos(a0)), cy + (int)(7 * sin(a0)), nullptr);
        double a1 = a0 + 30 * 3.14159265 / 180.0;
        LineTo(dc, cx + (int)(7 * cos(a1)), cy + (int)(7 * sin(a1)));
    }
    SelectObject(dc, op);
    DeleteObject(arc);
    SetTextColor(dc, RGB(0xE8, 0xE8, 0xE8));
    RECT tr{ 44, H - kSplashStrip + 3, W - 16, H };
    std::wstring wt = widen(g_splashText);
    DrawTextW(dc, wt.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, of);
    DeleteObject(big);
    DeleteObject(mid);
    BitBlt(target, 0, 0, W, H, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK SplashProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paintSplash(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER:
        if (wp == IDT_SPLASH) {
            g_splashSpin = (g_splashSpin + 1) % 12;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void showSplash() {
    if (g_splash) return;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SplashProc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursor(nullptr, IDC_WAIT);
        wc.lpszClassName = L"GToolSplash";
        RegisterClassExW(&wc);
        registered = true;
    }
    RECT mr;
    GetWindowRect(g_main, &mr);
    int x = (mr.left + mr.right - kSplashW) / 2, y = (mr.top + mr.bottom - kSplashH) / 2;
    g_splashText = "Loading data";
    g_splashPermille = -1;
    g_splash = CreateWindowExW(WS_EX_TOOLWINDOW, L"GToolSplash", L"G Tool", WS_POPUP | WS_BORDER,
                               x, y, kSplashW, kSplashH, g_main, nullptr, g_inst, nullptr);
    if (!g_splash) return;
    ShowWindow(g_splash, SW_SHOWNOACTIVATE);
    UpdateWindow(g_splash);
    SetTimer(g_splash, IDT_SPLASH, 80, nullptr);
}

static void updateSplash(const std::string& text, int permille) {
    if (!g_splash) return;
    if (!text.empty()) g_splashText = text;
    g_splashPermille = permille;
    InvalidateRect(g_splash, nullptr, FALSE);
}

static void closeSplash() {
    if (!g_splash) return;
    KillTimer(g_splash, IDT_SPLASH);
    DestroyWindow(g_splash);
    g_splash = nullptr;
}

static void startIndexThread(const std::string& folder) {
    g_indexing = true;
    showSplash();
    // Empty the tree here, on the window's own thread, before the worker
    // clears the list it points into. A click on a stale row would otherwise
    // look up an index that no longer exists.
    g_itemToEntry.clear();
    // a search left over from the last game would hide the new one
    g_search.clear();
    SetWindowTextW(g_searchBox, L"");
    SendMessageW(g_tree, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    mediaClose();
    closeViewer();
    showTextView(false);
    g_preview = gt::Image();
    g_previewText.clear();
    InvalidateRect(g_main, nullptr, TRUE);

    IndexJob* job = new IndexJob{folder};
    HANDLE h = CreateThread(nullptr, 0, indexThreadProc, job, 0, nullptr);
    if (h) CloseHandle(h);
    else { delete job; g_indexing = false; closeSplash(); setStatus("Could not start the indexing thread."); }
}

// ----------------------------------------------------------------- window


// ================================================================ viewer tools
// the wireframe, the parts shown, the paint colour, and the texture view's
// zoom and channels: the Display tab and the viewer's right click

static void redrawViewer() {
    g_viewDirty = true;
    InvalidateRect(g_main, &g_viewRect, FALSE);
    if (g_glOk && g_glWnd) InvalidateRect(g_glWnd, nullptr, FALSE);
}

static std::string partKey(const gt::Mesh& m) { return m.part.empty() ? m.name : m.part; }

// the parts the view would draw with nothing hidden, in file order
static std::vector<std::string> viewerParts() {
    gt::RenderView v = g_view;
    v.hiddenParts.clear();
    std::vector<uint8_t> vis = gt::visibleMeshes(g_viewModel, v);
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (size_t i = 0; i < g_viewModel.meshes.size(); ++i) {
        if (i < vis.size() && !vis[i]) continue;
        std::string k = partKey(g_viewModel.meshes[i]);
        if (seen.insert(k).second) out.push_back(k);
    }
    return out;
}

static void setWire(int mode) {
    g_wireMode = ((mode % 3) + 3) % 3;
    g_view.wire = g_wireMode;
    static const char* names[] = { "Wireframe off", "Wireframe over the model", "Wireframe only" };
    setStatus(names[g_wireMode]);
    if (g_viewActive) redrawViewer();
}

// a checked list of the parts; it stays open while parts are switched, Ctrl
// + click shows that part alone
static void partsMenu(HWND hwnd, POINT screen) {
    if (!g_viewActive) return;
    std::vector<std::string> parts = viewerParts();
    enum { kShowAll = 1, kHideAll, kInvert, kWire, kFirst = 100 };
    for (;;) {
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, kShowAll, L"Show all parts");
        AppendMenuW(m, MF_STRING, kHideAll, L"Hide all parts");
        AppendMenuW(m, MF_STRING, kInvert, L"Swap shown and hidden");
        AppendMenuW(m, MF_STRING | (g_view.wire ? MF_CHECKED : 0), kWire, L"Wireframe (W)");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        size_t shown = std::min<size_t>(parts.size(), 400);
        for (size_t i = 0; i < shown; ++i) {
            UINT f = MF_STRING | (g_view.hiddenParts.count(parts[i]) ? 0 : MF_CHECKED);
            if (i && i % 40 == 0) f |= MF_MENUBARBREAK;     // long lists in columns
            AppendMenuW(m, f, kFirst + i, widen(parts[i]).c_str());
        }
        if (parts.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"(no parts in this view)");
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN,
                                      screen.x, screen.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd <= 0) return;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (cmd == kShowAll) g_view.hiddenParts.clear();
        else if (cmd == kHideAll) for (const auto& p : parts) g_view.hiddenParts.insert(p);
        else if (cmd == kInvert) {
            std::set<std::string> flip;
            for (const auto& p : parts) if (!g_view.hiddenParts.count(p)) flip.insert(p);
            g_view.hiddenParts = flip;
        } else if (cmd == kWire) { setWire(g_view.wire ? 0 : 1); return; }
        else if (cmd >= kFirst && (size_t)(cmd - kFirst) < parts.size()) {
            const std::string& p = parts[cmd - kFirst];
            if (ctrl) {
                g_view.hiddenParts.clear();
                for (const auto& q : parts) if (q != p) g_view.hiddenParts.insert(q);
            } else if (!g_view.hiddenParts.erase(p)) {
                g_view.hiddenParts.insert(p);
            }
        }
        char b[96];
        snprintf(b, sizeof(b), "%zu of %zu part(s) shown",
                 parts.size() - std::min(parts.size(), g_view.hiddenParts.size()), parts.size());
        setStatus(b);
        redrawViewer();
        UpdateWindow(g_glOk && g_glWnd ? g_glWnd : hwnd);
        if (cmd == kShowAll || cmd == kHideAll || cmd == kInvert || ctrl) continue;
    }
}

static void reloadViewedModel();

// Asphalt 9's tyres: a menu under the mouse, the car's own one first
static void chooseTyre(HWND hwnd) {
    auto list = gt::tyreChoices();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    uint64_t cur = gt::tyreOverride();
    AppendMenuW(menu, MF_STRING | (cur == 0 ? MF_CHECKED : 0), 1, L"The car's own tyre");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < list.size(); ++i)
        AppendMenuW(menu, MF_STRING | (cur == list[i].first ? MF_CHECKED : 0), 10 + i, widen(list[i].second).c_str());
    POINT at;
    GetCursorPos(&at);
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, at.x, at.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) {
        gt::setTyreOverride(0);
        setStatus("The cars' own tyres");
    } else if (cmd >= 10 && (size_t)(cmd - 10) < list.size()) {
        gt::setTyreOverride(list[cmd - 10].first);
        setStatus("Tyre: " + list[cmd - 10].second + " - Asphalt 9's cars are shown and exported with it");
    } else return;
    if (g_viewActive && gt::modelTakesTyres(g_viewPath)) reloadViewedModel();
}

// Asphalt 9's liveries: a menu of the ones the car in the view has
static void chooseLivery(HWND hwnd) {
    std::vector<std::string> list;
    if (g_viewActive) list = gt::liveryChoices(g_viewPath);
    if (list.empty()) {
        setStatus(g_viewActive ? "No livery is known for this model" : "Open a car of Asphalt 9 first");
        return;
    }
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    int cur = gt::liveryOf(g_viewPath);
    AppendMenuW(menu, MF_STRING | (cur == 0 ? MF_CHECKED : 0), 1, L"No livery (paint)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < list.size(); ++i)
        AppendMenuW(menu, MF_STRING | (cur == (int)i + 1 ? MF_CHECKED : 0), 10 + i, widen(list[i]).c_str());
    POINT at;
    GetCursorPos(&at);
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, at.x, at.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) {
        gt::setLivery(g_viewPath, 0);
        setStatus("No livery: the paint");
    } else if (cmd >= 10 && (size_t)(cmd - 10) < list.size()) {
        gt::setLivery(g_viewPath, cmd - 9);
        setStatus(list[cmd - 10] + ": this car is shown and exported in it");
    } else return;
    reloadViewedModel();
}

// which picture, and which of its UV maps, each material of the model wears:
// G Tool's guess can be put right by hand. Kept beside the .exe.
static std::string picturePicksFile() {
    wchar_t p[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::string s = narrow(p);
    return s.substr(0, s.find_last_of("\\/") + 1) + "GTool_pictures.txt";
}
static void choosePictures(HWND hwnd) {
    if (!g_viewActive) { setStatus("Open a model first"); return; }
    std::vector<std::string> mats, pics = gt::modelPictures(g_viewPath, g_viewModel, librarySource());
    std::map<std::string, std::string> now;
    std::map<std::string, int> sets;
    for (const gt::Mesh& m : g_viewModel.meshes) {
        if (m.material.empty()) continue;
        if (!now.count(m.material)) { mats.push_back(m.material); now[m.material] = gt::textureRefPath(m.texture); }
        sets[m.material] = std::max(sets[m.material], !m.uvs3.empty() ? 3 : !m.uvs2.empty() ? 2 : 1);
    }
    if (mats.empty()) { setStatus("This model's parts name no material"); return; }
    if (pics.size() > 60) pics.resize(60);
    if (mats.size() > 200) mats.resize(200);
    std::sort(mats.begin(), mats.end());
    const UINT per = (UINT)pics.size() + 4;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Material: its picture and UV map");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < mats.size(); ++i) {
        HMENU sub = CreatePopupMenu();
        const gt::PicturePick* cur = gt::picturePick(g_viewPath, mats[i]);
        const UINT base = 10 + (UINT)i * per;
        AppendMenuW(sub, MF_STRING | (cur ? 0 : MF_CHECKED), base, L"Automatic");
        for (int s = 0; s < 3; ++s)
            AppendMenuW(sub, MF_STRING | (s >= sets[mats[i]] ? MF_GRAYED : 0) | (cur && cur->uv == s ? MF_CHECKED : 0), base + 1 + s, (L"UV map " + std::to_wstring(s + 1)).c_str());
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        for (size_t k = 0; k < pics.size(); ++k)
            AppendMenuW(sub, MF_STRING | (k && k % 30 == 0 ? MF_MENUBARBREAK : 0) | (now[mats[i]] == pics[k] || (cur && cur->texture == pics[k]) ? MF_CHECKED : 0),
                        base + 4 + (UINT)k, widen(gt::baseName(pics[k])).c_str());
        AppendMenuW(menu, MF_POPUP | (cur ? MF_CHECKED : 0) | (i && i % 35 == 0 ? MF_MENUBARBREAK : 0), (UINT_PTR)sub,
                    widen(mats[i] + (now[mats[i]].empty() ? "  (no picture)" : "")).c_str());
    }
    POINT at;
    GetCursorPos(&at);
    const int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, at.x, at.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd < 10) return;
    const size_t i = (size_t)(cmd - 10) / per, k = (size_t)(cmd - 10) % per;
    if (i >= mats.size()) return;
    gt::PicturePick p;
    if (const gt::PicturePick* cur = gt::picturePick(g_viewPath, mats[i])) p = *cur;
    if (k == 0) gt::setPicturePick(g_viewPath, mats[i], nullptr);
    else {
        if (k < 4) p.uv = (int)k - 1;
        else p.texture = pics[k - 4];
        gt::setPicturePick(g_viewPath, mats[i], &p);
    }
    const std::string text = gt::picturePicksText();
    gt::writeFile(picturePicksFile(), Bytes(text.begin(), text.end()));
    setStatus(mats[i] + (k == 0 ? ": automatic again" : ": " + (p.texture.empty() ? std::string("its picture") : gt::baseName(p.texture)) + ", UV map " + std::to_string(p.uv + 1)) +
              " - in the view and in every export");
    reloadViewedModel();
}

// the body paint: a colour from the picker, or the game's own again
static void choosePaint(HWND hwnd, bool gamePaint) {
    if (gamePaint) {
        if (gt::paintOverride() < 0) return;
        gt::setPaintOverride(-1);
        setStatus("The cars' own paint");
    } else {
        static COLORREF custom[16] = {
            RGB(200, 16, 24), RGB(250, 190, 0), RGB(20, 70, 200), RGB(10, 10, 12),
            RGB(240, 240, 240), RGB(40, 140, 60), RGB(255, 110, 0), RGB(120, 40, 160) };
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof(cc);
        cc.hwndOwner = hwnd;
        cc.lpCustColors = custom;
        int64_t cur = gt::paintOverride();
        cc.rgbResult = cur >= 0 ? RGB((cur >> 16) & 255, (cur >> 8) & 255, cur & 255) : RGB(200, 16, 24);
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (!ChooseColorW(&cc)) return;
        uint32_t rgb = ((uint32_t)GetRValue(cc.rgbResult) << 16) | ((uint32_t)GetGValue(cc.rgbResult) << 8) |
                       GetBValue(cc.rgbResult);
        gt::setPaintOverride(rgb);
        char b[96];
        snprintf(b, sizeof(b), "Paint #%06X: the cars are shown and exported in it", (unsigned)rgb);
        setStatus(b);
    }
    reloadViewedModel();
}

// the model again, through the loader, so its paint or tyres are the new
// ones; the camera and the parts shown stay
static void reloadViewedModel() {
    if (!g_viewActive) return;
    int idx = findAssetExact(g_viewPath);
    if (idx < 0) return;
    gt::RenderView keep = g_view;
    updatePreview(g_all[idx]);
    if (!g_viewActive) return;
    keep.textured = g_view.textured;
    keep.vertexColors = g_view.vertexColors;
    keep.lodFilter = g_view.lodFilter;
    g_view = keep;
    redrawViewer();
}

static RECT texRect() {
    RECT area = g_previewRect;
    area.bottom -= kInfoH;
    InflateRect(&area, -10, -10);
    return area;
}
static bool texArea(POINT pt) { RECT r = texRect(); return PtInRect(&r, pt) != FALSE; }
static double texFitScale() {
    RECT r = texRect();
    if (!g_preview.ok()) return 1;
    double s = std::min((double)(r.right - r.left) / g_preview.width, (double)(r.bottom - r.top) / g_preview.height);
    return std::min(std::max(s, 1e-3), 8.0);
}
// zoom by `k` keeping the texel under the pointer where it is
static void texZoomAt(float k, POINT pt) {
    float old = g_texZoom > 0 ? g_texZoom : (float)texFitScale();
    float z = std::min(std::max(old * k, 1.0f / 32), 64.0f);
    RECT r = texRect();
    float cx = pt.x - (r.left + r.right) * 0.5f, cy = pt.y - (r.top + r.bottom) * 0.5f;
    g_texPanX = (int)std::lround((g_texPanX - cx) * (z / old) + cx);
    g_texPanY = (int)std::lround((g_texPanY - cy) * (z / old) + cy);
    g_texZoom = z;
    InvalidateRect(g_main, &g_previewRect, FALSE);
}
static void texSetZoom(float z) {
    g_texZoom = z;
    g_texPanX = g_texPanY = 0;
    InvalidateRect(g_main, &g_previewRect, FALSE);
}
static void texNextChannel() {
    g_texChannel = (g_texChannel + 1) % 6;
    static const char* names[] = { "Texture: colour and alpha", "Texture: red channel", "Texture: green channel",
                                   "Texture: blue channel", "Texture: alpha channel", "Texture: colour, no alpha" };
    setStatus(names[g_texChannel]);
    InvalidateRect(g_main, &g_previewRect, FALSE);
}

#include "ui_shell.inc"

static void layout(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int x0 = navWidth();
    int W = rc.right - x0;
    int top = kTabsH + kRibbonH, bottom = rc.bottom - kStatusH;
    int treeW = std::max(260, W * 40 / 100);
    // the search box and the Name | Ext | Size | Date header over the tree
    // the box sits inside a rounded frame the shell paints, a search icon first
    MoveWindow(g_searchBox, x0 + 42, top + 14, treeW - 62, 18, TRUE);
    g_searchFrame = RECT{x0 + 8, top + 8, x0 + treeW - 8, top + 38};
    int colH = 22, colY = top + 42;
    int wName = treeW - 3 * 70;
    int cx = x0;
    const int widths[4] = { std::max(80, wName), 70, 70, 70 };
    for (int k = 0; k < 4; ++k) {
        if (g_sortBtn[k]) MoveWindow(g_sortBtn[k], cx, colY, widths[k], colH, TRUE);
        cx += widths[k];
    }
    MoveWindow(g_tree, x0, colY + colH, treeW, std::max(10, bottom - colY - colH), TRUE);

    int barW = 220;
    MoveWindow(g_status, x0 + 12, rc.bottom - kStatusH + 6, std::max(60, W / 2 - 16), 18, TRUE);
    MoveWindow(g_progress, rc.right - barW - 12, rc.bottom - kStatusH + 8, barW, kStatusH - 14, TRUE);
    g_previewRect.left = x0 + treeW + 1;
    g_previewRect.top = top;
    g_previewRect.right = rc.right;
    g_previewRect.bottom = bottom;

    // the viewer fills the pane above the text block, with its own strip of
    // controls between the two
    int barH = 28;
    g_viewBarRect = g_previewRect;
    g_viewBarRect.bottom -= kInfoH;
    g_viewBarRect.top = g_viewBarRect.bottom - barH;
    g_viewRect = g_previewRect;
    g_viewRect.top += 6;
    g_viewRect.left += 6;
    g_viewRect.right -= 6;
    g_viewRect.bottom = g_viewBarRect.top - 4 - (g_animActive ? 28 : 0);

    int x = g_viewBarRect.left + 8, y = g_viewBarRect.top + 2, h = 22;
    MoveWindow(g_lodCombo, x, y, 140, 200, TRUE);      x += 146;
    MoveWindow(g_posLabel, x, y + 4, 56, 16, TRUE);    x += 58;
    MoveWindow(g_posX, x, y, 58, h, TRUE);             x += 62;
    MoveWindow(g_posY, x, y, 58, h, TRUE);             x += 62;
    MoveWindow(g_posZ, x, y, 58, h, TRUE);             x += 66;
    MoveWindow(g_resetBtn, x, y, 76, h, TRUE);

    MoveWindow(g_textBox, g_viewRect.left, g_viewRect.top,
               g_viewRect.right - g_viewRect.left,
               g_viewRect.bottom - g_viewRect.top, TRUE);
    if (g_glWnd)
        MoveWindow(g_glWnd, g_viewRect.left, g_viewRect.top, g_viewRect.right - g_viewRect.left,
                   g_viewRect.bottom - g_viewRect.top, TRUE);
    mediaLayout();
    animLayout();
    g_viewDirty = true;
}

static void openGame(HWND hwnd, bool askProfile);
static void openGame(HWND hwnd, bool askProfile, bool inNewTab, const gt::GameProfile* preset);
static void openNextPending(HWND hwnd);
static HICON loadAppIcon(HINSTANCE inst, int cx, int cy);
static void toolbarPopup(HWND hwnd, int which);

// Export: the selected asset through the Save As dialog (every format it
// can become), or a whole folder exported
static void exportSelected(HWND hwnd) {
    if (g_multi.size() >= 2) { exportSelected(hwnd, true); return; }
    HTREEITEM sel = TreeView_GetSelection(g_tree);
    auto ent = g_itemToEntry.find(sel);
    if (ent != g_itemToEntry.end() && ent->second >= 0 && (size_t)ent->second < g_all.size()) {
        saveAsset(hwnd, g_all[ent->second]);
        return;
    }
    auto dir = g_itemToDir.find(sel);
    if (dir != g_itemToDir.end()) {
        std::string d = dir->second;
        size_t slash = d.find_last_of('/');
        std::string strip = slash == std::string::npos ? std::string() : d.substr(0, slash);
        startExport(hwnd, entriesUnder(d), strip);
        return;
    }
    MessageBoxW(hwnd, L"Select an asset or a folder in the tree first.", L"Export", MB_ICONINFORMATION);
}
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_tree = CreateWindowExW(0, WC_TREEVIEWW, L"",
                                 WS_CHILD | WS_VISIBLE | TVS_HASBUTTONS | TVS_HASLINES |
                                 TVS_LINESATROOT | TVS_SHOWSELALWAYS,
                                 0, 0, 100, 100, hwnd, (HMENU)IDC_TREE, g_inst, nullptr);
        // kept for its id, but the box carries its own grey "Search" hint
        g_searchLabel = CreateWindowExW(0, L"STATIC", L"Search",
                                        WS_CHILD | SS_LEFTNOWORDWRAP,
                                        0, 0, 44, 16, hwnd, (HMENU)IDC_SEARCHLABEL,
                                        g_inst, nullptr);
        g_searchBox = CreateWindowExW(0, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                      0, 0, 100, 22, hwnd, (HMENU)IDC_SEARCH,
                                      g_inst, nullptr);
        SendMessageW(g_searchBox, 0x1501 /* EM_SETCUEBANNER */, TRUE,
                     (LPARAM)L"Search files (several words: all must match)");
        g_progress = CreateWindowExW(0, PROGRESS_CLASSW, L"",
                                     WS_CHILD, 0, 0, 100, 16, hwnd,
                                     (HMENU)IDC_PROGRESS, g_inst, nullptr);
        SendMessageW(g_progress, PBM_SETRANGE32, 0, 1000);
        g_status = CreateWindowExW(0, L"STATIC", L"G Tool " GT_VERSION " - choose a game to begin.",
                                   WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP,
                                   0, 0, 100, 20, hwnd, (HMENU)IDC_STATUS, g_inst, nullptr);
        // viewer controls; hidden until a model is selected
        g_lodCombo = CreateWindowExW(0, L"COMBOBOX", L"",
                                     WS_CHILD | WS_VSCROLL | CBS_DROPDOWNLIST,
                                     0, 0, 90, 200, hwnd, (HMENU)IDC_LODCOMBO, g_inst, nullptr);
        g_posLabel = CreateWindowExW(0, L"STATIC", L"Move X Y Z",
                                     WS_CHILD | SS_LEFTNOWORDWRAP,
                                     0, 0, 60, 16, hwnd, (HMENU)IDC_POSLABEL, g_inst, nullptr);
        g_posX = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"0.000",
                                 WS_CHILD | ES_AUTOHSCROLL,
                                 0, 0, 56, 22, hwnd, (HMENU)IDC_POSX, g_inst, nullptr);
        g_posY = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"0.000",
                                 WS_CHILD | ES_AUTOHSCROLL,
                                 0, 0, 56, 22, hwnd, (HMENU)IDC_POSY, g_inst, nullptr);
        g_posZ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"0.000",
                                 WS_CHILD | ES_AUTOHSCROLL,
                                 0, 0, 56, 22, hwnd, (HMENU)IDC_POSZ, g_inst, nullptr);
        g_resetBtn = CreateWindowExW(0, L"BUTTON", L"Reset view",
                                     WS_CHILD | BS_PUSHBUTTON,
                                     0, 0, 76, 22, hwnd, (HMENU)IDC_RESETVIEW, g_inst, nullptr);
        g_texCheck = CreateWindowExW(0, L"BUTTON", L"Textures",
                                     WS_CHILD | BS_AUTOCHECKBOX,
                                     0, 0, 80, 22, hwnd, (HMENU)IDC_TEXTURED, g_inst, nullptr);
        SendMessageW(g_texCheck, BM_SETCHECK, BST_CHECKED, 0);
        // the meshes' vertex colour - on the city's low-detail cars, their shading
        g_vcolCheck = CreateWindowExW(0, L"BUTTON", L"Vertex colours",
                                      WS_CHILD | BS_AUTOCHECKBOX,
                                      0, 0, 110, 22, hwnd, (HMENU)IDC_VCOLORS, g_inst, nullptr);
        // the collision hull and the ground shadow card, over the car
        g_helperCheck = CreateWindowExW(0, L"BUTTON", L"Helpers",
                                        WS_CHILD | BS_AUTOCHECKBOX,
                                        0, 0, 80, 22, hwnd, (HMENU)IDC_HELPERS, g_inst, nullptr);
        g_textBox = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                                    ES_READONLY | ES_AUTOVSCROLL,
                                    0, 0, 100, 100, hwnd, (HMENU)IDC_TEXTVIEW, g_inst, nullptr);
        mediaCreateWindows(hwnd);
        animCreateWindows(hwnd);
        {
            const wchar_t* labels[4] = { L"Name", L"Ext", L"Size", L"Date" };
            for (int k = 0; k < 4; ++k) {
                g_sortBtn[k] = CreateWindowExW(0, L"BUTTON", labels[k],
                                               WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                               0, 0, 80, 20, hwnd,
                                               (HMENU)(INT_PTR)(IDC_SORT_NAME + k), g_inst, nullptr);
                SendMessageW(g_sortBtn[k], WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
            }
            updateSortLabels();
        }

        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        // the asset tree reads at 13 pt, its header at 10
        g_treeFont = CreateFontW(-17, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                 CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_headerFont = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                   CLEARTYPE_QUALITY, 0, L"Segoe UI");
        SendMessageW(g_tree, WM_SETFONT, (WPARAM)(g_treeFont ? g_treeFont : f), TRUE);
        for (HWND hb : g_sortBtn) if (hb) SendMessageW(hb, WM_SETFONT, (WPARAM)(g_headerFont ? g_headerFont : f), TRUE);
        g_treeImages = makeImageList(IDR_TREEICONS);
        if (g_treeImages) TreeView_SetImageList(g_tree, g_treeImages, TVSIL_NORMAL);
        SendMessageW(g_status, WM_SETFONT, (WPARAM)f, TRUE);
        for (HWND c : {g_lodCombo, g_posLabel, g_posX, g_posY, g_posZ, g_resetBtn,
                       g_texCheck, g_vcolCheck, g_helperCheck, g_textBox, g_searchBox, g_searchLabel})
            SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
        makeUiFonts();
        SendMessageW(g_status, WM_SETFONT, (WPARAM)g_fSmall, TRUE);
        SendMessageW(g_searchBox, WM_SETFONT, (WPARAM)g_fUi, TRUE);
        createGlView(hwnd);
        g_tabs.push_back(std::make_unique<Workspace>());
        g_active = 0;
        setPage(hwnd, 0);
        return 0;
    }

    // ---- viewer input: turn, slide, zoom, and move the model itself ----
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (msg == WM_LBUTTONDOWN && uiClick(hwnd, pt)) return 0;
        if (msg == WM_MBUTTONDOWN && pt.y < kDocTabsH && uiClick(hwnd, pt, true)) return 0;
        if (g_page == 1 && !g_viewActive && !g_textActive && g_preview.ok() && texArea(pt) &&
            msg != WM_RBUTTONDOWN) {
            if (g_texZoom <= 0) g_texZoom = (float)texFitScale();
            g_dragMode = 4;
            g_dragFrom = pt;
            SetCapture(hwnd);
            return 0;
        }
        if (g_page != 1 || !g_viewActive || !PtInRect(&g_viewRect, pt)) break;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (msg == WM_LBUTTONDOWN) g_dragMode = ctrl ? 3 : 1;
        else g_dragMode = msg == WM_RBUTTONDOWN ? 5 : 2;
        g_dragTravel = 0;
        g_dragFrom = pt;
        SetCapture(hwnd);
        if (g_dragMode == 5 && g_view.scene) { g_flyLast = GetTickCount(); SetTimer(hwnd, IDT_FLY, 15, nullptr); }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_trackingLeave = false;
        if (g_hot) { g_hot = 0; invalidateChrome(hwnd); }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = 960;
        mm->ptMinTrackSize.y = 620;
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!g_dragMode) { uiMouseMove(hwnd, POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); break; }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        float dx = (float)(pt.x - g_dragFrom.x), dy = (float)(pt.y - g_dragFrom.y);
        g_dragFrom = pt;
        g_dragTravel += std::abs((int)dx) + std::abs((int)dy);
        if (g_dragMode == 4) {
            g_texPanX += (int)dx;
            g_texPanY += (int)dy;
            InvalidateRect(hwnd, &g_previewRect, FALSE);
            return 0;
        }
        if (g_dragMode == 5) {
            if (g_dragTravel < 4) return 0;    // not yet a drag: maybe the parts menu
            g_dragMode = g_view.scene ? 6 : 2;
        }
        if (g_dragMode == 6) {
            // look around: the eye stays, the view turns
            float eye[3];
            flyEye(eye);
            g_view.yaw -= dx * 0.005f;
            g_view.pitch = std::min(std::max(g_view.pitch + dy * 0.005f, -1.5533f), 1.5533f);
            flySetEye(eye, g_view.distance);
            g_viewDirty = true;
            InvalidateRect(hwnd, &g_viewRect, FALSE);
            return 0;
        }
        if (g_dragMode == 1) {
            g_view.yaw   -= dx * 0.01f;      // the model follows the pointer
            g_view.pitch += dy * 0.01f;
            const float lim = 1.5533f;      // just short of straight down
            g_view.pitch = std::min(std::max(g_view.pitch, -lim), lim);
        } else {
            // both slide and move scale with the distance, so the model keeps
            // up with the pointer at every zoom level
            float k = g_view.distance * 0.0016f;
            if (g_dragMode == 2) {
                g_view.pan[0] -= dx * k;
                g_view.pan[1] += dy * k;
            } else {
                // move along the two axes that face the camera
                float cy = std::cos(g_view.yaw), sy = std::sin(g_view.yaw);
                g_view.modelPos[0] -= dx * k * cy;
                g_view.modelPos[2] += dx * k * sy;
                g_view.modelPos[1] -= dy * k;
                setPosBoxes();
            }
        }
        g_viewDirty = true;
        InvalidateRect(hwnd, &g_viewRect, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if (g_dragMode) {
            bool menu = g_dragMode == 5 && msg == WM_RBUTTONUP;
            g_dragMode = 0;
            KillTimer(hwnd, IDT_FLY);
            ReleaseCapture();
            if (menu) {
                POINT sp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ClientToScreen(hwnd, &sp);
                partsMenu(hwnd, sp);
            }
            return 0;
        }
        break;

    case WM_MOUSEWHEEL: {
        if (!g_viewActive) {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            if (g_page == 1 && !g_textActive && g_preview.ok() && texArea(pt)) {
                texZoomAt(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.25f : 0.8f, pt);
                return 0;
            }
            break;
        }
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &pt);
        if (!PtInRect(&g_viewRect, pt)) break;
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        g_view.distance *= (delta > 0) ? 0.88f : 1.0f / 0.88f;
        float minD = g_view.radius * 0.15f + 0.001f;
        if (g_view.scene) {
            minD = 4.0f * g_view.unit;
            // close enough: the wheel goes on forward
            if (delta > 0 && g_view.distance < minD * 1.2f) {
                float eye[3], R[3], U[3], F[3];
                flyEye(eye);
                gt::viewAxes(g_view, R, U, F);
                for (int k = 0; k < 3; ++k) eye[k] += F[k] * 3.0f * g_view.unit;
                flySetEye(eye, minD);
            }
        }
        g_view.distance = std::min(std::max(g_view.distance, minD), g_view.radius * 60.0f);
        g_viewDirty = true;
        InvalidateRect(hwnd, &g_viewRect, FALSE);
        return 0;
    }
    case WM_SIZE:
        layout(hwnd);
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        uiPaint(hwnd, hdc, ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MEASUREITEM: {
        LPMEASUREITEMSTRUCT mis = (LPMEASUREITEMSTRUCT)lp;
        if (mis->CtlType != ODT_MENU) break;
        const wchar_t* text = (mis->itemData && mis->itemData <= g_menuLabels.size())
                              ? g_menuLabels[mis->itemData - 1].c_str() : L"";
        HDC dc = GetDC(hwnd);
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HFONT old = (HFONT)SelectObject(dc, f);
        // the label and its shortcut (after a tab) side by side, a gap between
        std::wstring all = text;
        size_t tab = all.find(L'\t');
        std::wstring label = all.substr(0, tab), keys = tab == std::wstring::npos ? L"" : all.substr(tab + 1);
        SIZE sz{}, kz{};
        GetTextExtentPoint32W(dc, label.c_str(), (int)label.size(), &sz);
        if (!keys.empty()) GetTextExtentPoint32W(dc, keys.c_str(), (int)keys.size(), &kz);
        SelectObject(dc, old);
        ReleaseDC(hwnd, dc);
        mis->itemWidth = sz.cx + 18 + (keys.empty() ? 0 : kz.cx + 32);
        mis->itemHeight = sz.cy + 8;
        return TRUE;
    }

    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT dis = (LPDRAWITEMSTRUCT)lp;
        if (dis->CtlType == ODT_BUTTON && dis->CtlID >= IDC_SORT_NAME && dis->CtlID <= IDC_SORT_DATE) {
            // the tree's column header, flat
            UiColours c = ui();
            bool down = (dis->itemState & ODS_SELECTED) != 0;
            canvasFill(dis->hDC, dis->rcItem, down ? c.navHover : c.content);
            RECT line{dis->rcItem.left, dis->rcItem.bottom - 1, dis->rcItem.right, dis->rcItem.bottom};
            canvasFill(dis->hDC, line, c.cardLine);
            if (dis->CtlID != IDC_SORT_NAME) {
                RECT sep{dis->rcItem.left, dis->rcItem.top + 4, dis->rcItem.left + 1, dis->rcItem.bottom - 5};
                canvasFill(dis->hDC, sep, c.cardLine);
            }
            wchar_t t[64];
            GetWindowTextW(dis->hwndItem, t, 64);
            RECT tr = dis->rcItem;
            tr.left += 10;
            bool active = (int)(dis->CtlID - IDC_SORT_NAME) == g_sortKey;
            drawText(dis->hDC, t, tr, active ? g_fUiSemi : g_fUi, active ? c.text : c.dim,
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            return TRUE;
        }
        if (dis->CtlType == ODT_BUTTON &&
            (dis->CtlID == IDC_TB_OPEN || dis->CtlID == IDC_TB_EXPORT || dis->CtlID == IDC_TB_FILTER ||
             dis->CtlID == IDC_TB_OPTIONS)) {
            // the slots of toolbar_icons.png
            int icon = dis->CtlID == IDC_TB_OPEN ? 0 : dis->CtlID == IDC_TB_EXPORT ? 1 :
                       dis->CtlID == IDC_TB_FILTER ? 11 : 12;
            drawToolButton(dis, icon);
            return TRUE;
        }
        if (dis->CtlType != ODT_MENU) break;
        const wchar_t* text = (dis->itemData && dis->itemData <= g_menuLabels.size())
                              ? g_menuLabels[dis->itemData - 1].c_str() : L"";
        bool selected = (dis->itemState & ODS_SELECTED) != 0;
        bool disabled = (dis->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
        bool checked  = (dis->itemState & ODS_CHECKED) != 0;

        COLORREF bg = selected
            ? (g_dark ? RGB(0x3A, 0x3A, 0x46) : RGB(0xCC, 0xE0, 0xFF))
            : pal().controlBg;
        HBRUSH b = CreateSolidBrush(bg);
        FillRect(dis->hDC, &dis->rcItem, b);
        DeleteObject(b);

        SetBkMode(dis->hDC, TRANSPARENT);
        SetTextColor(dis->hDC, disabled ? pal().dimText : pal().text);
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HFONT old = (HFONT)SelectObject(dis->hDC, f);

        RECT tr = dis->rcItem;
        tr.left += 9;
        tr.right -= 9;
        UINT prefix = (LOWORD(SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0)) & UISF_HIDEACCEL)
                      ? DT_HIDEPREFIX : 0;
        std::wstring all = text;
        size_t tab = all.find(L'\t');
        DrawTextW(dis->hDC, all.substr(0, tab).c_str(), -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | prefix);
        if (tab != std::wstring::npos) {
            // the shortcut, right-aligned, dimmer
            if (!disabled) SetTextColor(dis->hDC, pal().dimText);
            DrawTextW(dis->hDC, all.substr(tab + 1).c_str(), -1, &tr,
                      DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        if (checked) {
            RECT cr = dis->rcItem;
            cr.left += 2; cr.right = cr.left + 8;
            DrawTextW(dis->hDC, L"•", -1, &cr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(dis->hDC, old);
        return TRUE;
    }

    case WM_ERASEBKGND:
        return 1;          // WM_PAINT covers every pixel, from a back buffer

    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        if ((HWND)lp == g_status) {
            static HBRUSH stBrush = nullptr;
            static COLORREF stColour = 0;
            if (!stBrush || stColour != ui().status) {
                if (stBrush) DeleteObject(stBrush);
                stColour = ui().status;
                stBrush = CreateSolidBrush(stColour);
            }
            SetTextColor(dc, ui().statusText);
            SetBkColor(dc, stColour);
            return (LRESULT)stBrush;
        }
        SetTextColor(dc, pal().text);
        // the Move X Y Z label and the check boxes sit on the pane, not on
        // the window background
        bool onPane = (HWND)lp == g_posLabel || (HWND)lp == g_texCheck || (HWND)lp == g_vcolCheck ||
                      (HWND)lp == g_helperCheck;
        SetBkColor(dc, onPane ? pal().previewBg : pal().windowBg);
        if (onPane) {
            static HBRUSH paneBrush = nullptr;
            static COLORREF paneColour = 0;
            if (!paneBrush || paneColour != pal().previewBg) {
                if (paneBrush) DeleteObject(paneBrush);
                paneColour = pal().previewBg;
                paneBrush = CreateSolidBrush(paneColour);
            }
            return (LRESULT)paneBrush;
        }
        return (LRESULT)(g_bgBrush ? g_bgBrush : (HBRUSH)(COLOR_WINDOW + 1));
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, pal().text);
        SetBkColor(dc, pal().controlBg);
        return (LRESULT)(g_controlBrush ? g_controlBrush : (HBRUSH)(COLOR_WINDOW + 1));
    }

    case WM_NOTIFY: {
        LPNMHDR nm = (LPNMHDR)lp;
        if (nm->idFrom == IDC_TREE) {
            if (nm->code == NM_RCLICK) {
                treeContextMenu(hwnd);
                return 1;
            } else if (nm->code == TVN_SELCHANGINGW) {
                LPNMTREEVIEWW tv = (LPNMTREEVIEWW)lp;
                HTREEITEM to = tv->itemNew.hItem, from = tv->itemOld.hItem;
                bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
                if (tv->action == TVC_BYMOUSE && to && (ctrl || shift)) {
                    if (ctrl && !shift) {
                        if (g_multi.empty() && from) g_multi.insert(from);
                        if (g_multi.count(to)) g_multi.erase(to); else g_multi.insert(to);
                        g_anchor = to;
                    } else {
                        // every visible row between the anchor and this one
                        HTREEITEM a = g_anchor ? g_anchor : from;
                        if (!ctrl) g_multi.clear();
                        if (a) {
                            // the rows as shown, top to bottom (the anchor may be
                            // scrolled out of view, so from the root)
                            std::vector<HTREEITEM> rows;
                            for (HTREEITEM it = TreeView_GetRoot(g_tree); it; ) {
                                rows.push_back(it);
                                HTREEITEM child = (TreeView_GetItemState(g_tree, it, TVIS_EXPANDED) & TVIS_EXPANDED)
                                                      ? TreeView_GetChild(g_tree, it) : nullptr;
                                if (child) { it = child; continue; }
                                HTREEITEM next = TreeView_GetNextSibling(g_tree, it);
                                while (!next && it) { it = TreeView_GetParent(g_tree, it); if (it) next = TreeView_GetNextSibling(g_tree, it); }
                                it = next;
                            }
                            auto ia = std::find(rows.begin(), rows.end(), a), ib = std::find(rows.begin(), rows.end(), to);
                            if (ia != rows.end() && ib != rows.end()) {
                                if (ia > ib) std::swap(ia, ib);
                                for (auto it = ia; it <= ib; ++it) g_multi.insert(*it);
                            } else g_multi.insert(to);
                        } else g_multi.insert(to);
                    }
                    if (g_multi.size() == 1 && g_multi.count(from)) g_multi.clear();
                    InvalidateRect(g_tree, nullptr, TRUE);
                    showMultiStatus();
                    return TRUE;          // the tree's own selection stays where it was
                }
                if (!g_multi.empty()) { g_multi.clear(); InvalidateRect(g_tree, nullptr, TRUE); }
                g_anchor = to;
                return FALSE;
            } else if (nm->code == NM_CUSTOMDRAW) {
                LPNMTVCUSTOMDRAW cd = (LPNMTVCUSTOMDRAW)lp;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return g_multi.empty() ? CDRF_DODEFAULT : CDRF_NOTIFYITEMDRAW;
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && g_multi.count((HTREEITEM)cd->nmcd.dwItemSpec)) {
                    cd->clrText = GetSysColor(COLOR_HIGHLIGHTTEXT);
                    cd->clrTextBk = GetSysColor(COLOR_HIGHLIGHT);
                }
                return CDRF_DODEFAULT;
            } else if (nm->code == TVN_SELCHANGEDW) {
                LPNMTREEVIEWW tv = (LPNMTREEVIEWW)lp;
                if (g_busy) {
                    // the library is being read by the export - no preview now
                    setStatus("Busy writing files - the preview comes back when that is done.");
                    return 0;
                }
                auto it = g_itemToEntry.find(tv->itemNew.hItem);
                if (it != g_itemToEntry.end() && it->second >= 0 &&
                    (size_t)it->second < g_all.size())
                    updatePreview(g_all[it->second]);
                else {
                    mediaClose();
                    closeViewer();
                    showTextView(false);
                    g_preview = gt::Image();
                    g_previewText = "Folder - expand it to see the assets inside. Right-click exports "
                                    "every model and texture in it.";
                    InvalidateRect(hwnd, &g_previewRect, TRUE);
                }
            } else if (nm->code == NM_DBLCLK) {
                if (g_busy) return 1;
                HTREEITEM sel = TreeView_GetSelection(g_tree);
                auto it = g_itemToEntry.find(sel);
                if (it != g_itemToEntry.end() && it->second >= 0 &&
                    (size_t)it->second < g_all.size()) {
                    if (!gt::formatsFor(g_all[it->second].path).empty()) saveAsset(hwnd, g_all[it->second]);
                    return 1;   // don't also toggle expand
                }
            }
        }
        return 0;
    }

    // The search box rebuilds the tree, which on a full install means walking
    // every asset. Doing that on every keystroke makes typing feel like
    // wading, so a keystroke only restarts a short timer and the rebuild
    // happens once the typing stops.
    case WM_TIMER:
        if (wp == IDT_MEDIA) { mediaTick(); return 0; }
        if (wp == IDT_ANIM) { animTick(); return 0; }
        if (wp == IDT_FLY) {
            if (g_viewActive && g_view.scene && (g_dragMode == 5 || g_dragMode == 6)) flyStep(hwnd);
            else KillTimer(hwnd, IDT_FLY);
            return 0;
        }
        if (wp == IDT_SEARCH) {
            KillTimer(hwnd, IDT_SEARCH);
            wchar_t buf[256];
            GetWindowTextW(g_searchBox, buf, 256);
            std::string typed = narrow(buf);
            for (char& c : typed) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            // trim, so a stray space does not hide everything
            while (!typed.empty() && typed.back() == ' ') typed.pop_back();
            size_t first = typed.find_first_not_of(' ');
            typed = first == std::string::npos ? "" : typed.substr(first);
            if (typed != g_search) {
                g_search = typed;
                if (!g_all.empty()) rebuildTree();
            }
            return 0;
        }
        break;

    case WM_HSCROLL:
        if (mediaScroll((HWND)lp, LOWORD(wp))) return 0;
        if (animScroll((HWND)lp)) return 0;
        break;

    case WM_COMMAND:
        if (uiCommand(hwnd, LOWORD(wp))) return 0;
        if (mediaCommand(LOWORD(wp))) return 0;
        if (animCommand(wp)) return 0;
        switch (LOWORD(wp)) {
        case IDC_SEARCH:
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                RECT f = g_searchFrame;
                InflateRect(&f, 2, 2);
                InvalidateRect(hwnd, &f, FALSE);
                return 0;
            }
            if (HIWORD(wp) == EN_CHANGE) {
                SetTimer(hwnd, IDT_SEARCH, 220, nullptr);
                return 0;
            }
            break;
        case IDC_POSX: case IDC_POSY: case IDC_POSZ:
            if (HIWORD(wp) == EN_CHANGE && !g_suppressPosEdit && g_viewActive) {
                g_view.modelPos[0] = readPosBox(g_posX);
                g_view.modelPos[1] = readPosBox(g_posY);
                g_view.modelPos[2] = readPosBox(g_posZ);
                g_viewDirty = true;
                InvalidateRect(hwnd, &g_viewRect, FALSE);
            }
            return 0;
        case IDC_LODCOMBO:
            if (HIWORD(wp) == CBN_SELCHANGE && g_viewActive) {
                int sel = (int)SendMessageW(g_lodCombo, CB_GETCURSEL, 0, 0);
                wchar_t buf[64] = L"";
                if (sel > 0) SendMessageW(g_lodCombo, CB_GETLBTEXT, sel, (LPARAM)buf);
                g_view.lodFilter = narrow(buf);
                g_viewDirty = true;
                InvalidateRect(hwnd, &g_viewRect, FALSE);
            }
            return 0;
        case IDC_SORT_NAME:
        case IDC_SORT_EXT:
        case IDC_SORT_SIZE:
        case IDC_SORT_DATE: {
            int k = LOWORD(wp) - IDC_SORT_NAME;
            if (k == g_sortKey) g_sortDesc = !g_sortDesc;
            else { g_sortKey = k; g_sortDesc = false; }
            updateSortLabels();
            if (!g_all.empty()) rebuildTree();
            return 0;
        }
        case IDC_TEXTURED:
        case IDC_VCOLORS:
        case IDC_HELPERS:
            if (g_viewActive) {
                g_view.textured = SendMessageW(g_texCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                g_view.vertexColors = SendMessageW(g_vcolCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                g_view.showHelpers = SendMessageW(g_helperCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                g_viewDirty = true;
                InvalidateRect(hwnd, &g_viewRect, FALSE);
            }
            return 0;
        case IDC_RESETVIEW: {
            if (!g_viewActive) return 0;
            std::string keepLod = g_view.lodFilter;
            gt::RenderView fresh;
            fresh.lodFilter = keepLod;
            fresh.textured = SendMessageW(g_texCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
            fresh.vertexColors = SendMessageW(g_vcolCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
            fresh.showHelpers = SendMessageW(g_helperCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
            fresh.wire = g_view.wire;
            fresh.hiddenParts = g_view.hiddenParts;
            const Palette& p = pal();
            fresh.background[0] = (float)GetRValue(p.previewBg);
            fresh.background[1] = (float)GetGValue(p.previewBg);
            fresh.background[2] = (float)GetBValue(p.previewBg);
            g_view = fresh;
            gt::frameModel(g_viewModel, g_view);
            setPosBoxes();
            g_viewDirty = true;
            InvalidateRect(hwnd, &g_previewRect, TRUE);
            return 0;
        }
        case ID_FILE_OPEN:
            openGame(hwnd, false, false, nullptr);     // another folder, in this tab
            return 0;
        case ID_FILE_EXTRACT_SELECTED:
            extractSelected(hwnd);
            return 0;
        case ID_FILE_EXTRACT_ALL:
            if (g_all.empty()) {
                MessageBoxW(hwnd, L"Open a game first.", L"G Tool", MB_ICONINFORMATION);
                return 0;
            }
            startExport(hwnd, entriesUnder(""), "", true);
            return 0;
        case ID_FILE_GAME:
            openGame(hwnd, true);
            return 0;
        case ID_FILE_CONVERT:
            convertAllShown(hwnd);
            return 0;
        case ID_FILE_EXPORT_SELECTED:
            exportSelected(hwnd);
            return 0;
        case ID_TOOLS_SHOW_SOURCE: {
            // select the asset's file (or the .obb it is in) in Explorer
            HTREEITEM sel = TreeView_GetSelection(g_tree);
            auto it = g_itemToEntry.find(sel);
            if (it == g_itemToEntry.end() || it->second < 0 || (size_t)it->second >= g_all.size()) {
                MessageBoxW(hwnd, L"Select an asset in the list first.", L"Show file", MB_ICONINFORMATION);
                return 0;
            }
            const Entry& en = g_all[it->second];
            std::string file = sourceFileOf(en);
            if (file.empty()) return 0;
            std::wstring args = L"/select,\"" + widen(file) + L"\"";
            ShellExecuteW(hwnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            logLine("show source: %s -> %s", en.path.c_str(), file.c_str());
            return 0;
        }
        case IDC_TB_OPEN:
            PostMessageW(hwnd, WM_COMMAND, ID_FILE_GAME, 0);
            return 0;
        case IDC_TB_EXPORT:
            exportSelected(hwnd);
            return 0;
        case IDC_TB_FILTER:
        case IDC_TB_OPTIONS:
            toolbarPopup(hwnd, LOWORD(wp));
            return 0;
        case ID_FILE_EXIT:
            SendMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        case ID_VIEW_ALL:   setFilterAndShow(hwnd, "all");     return 0;
        case ID_VIEW_TEX:   setFilterAndShow(hwnd, "texture"); return 0;
        case ID_VIEW_MODEL: setFilterAndShow(hwnd, "model");   return 0;
        case ID_VIEW_DATA:  setFilterAndShow(hwnd, "data");    return 0;
        case ID_VIEW_MEDIA: setFilterAndShow(hwnd, "media");   return 0;
        // a Find button clicked again goes back to every asset
        case ID_FIND_CARS:    setFilterAndShow(hwnd, g_filter == "cat:car" ? "all" : "cat:car");       return 0;
        case ID_FIND_TRACKS:  setFilterAndShow(hwnd, g_filter == "cat:track" ? "all" : "cat:track");   return 0;
        case ID_FIND_MUSIC:   setFilterAndShow(hwnd, g_filter == "cat:music" ? "all" : "cat:music");   return 0;
        case ID_FIND_SOUNDS:  setFilterAndShow(hwnd, g_filter == "cat:sound" ? "all" : "cat:sound");   return 0;
        case ID_FIND_MOVIES:  setFilterAndShow(hwnd, g_filter == "cat:movie" ? "all" : "cat:movie");   return 0;
        case ID_FIND_SHADERS: setFilterAndShow(hwnd, g_filter == "cat:shader" ? "all" : "cat:shader"); return 0;
        case ID_THEME_DARK:
        case ID_THEME_LIGHT:
            g_dark = (LOWORD(wp) == ID_THEME_DARK);
            saveThemePref();
            applyTheme();
            return 0;
        case ID_HELP_CHECK: {
            // gtool_cli.exe beside the program does it, in a window of its own:
            // a damaged file cannot take G Tool down with it
            if (g_all.empty() || g_gameFolder.empty()) {
                MessageBoxW(hwnd, L"Open a game first.", L"Check this game", MB_ICONINFORMATION);
                return 0;
            }
            wchar_t exe[MAX_PATH * 4] = L"";
            GetModuleFileNameW(nullptr, exe, MAX_PATH * 4 - 1);
            std::wstring dir = exe;
            dir.erase(dir.find_last_of(L"\\/") + 1);
            std::wstring cli = dir + L"gtool_cli.exe", report = dir + L"GTool_check.txt";
            if (GetFileAttributesW(cli.c_str()) == INVALID_FILE_ATTRIBUTES) {
                MessageBoxW(hwnd, L"gtool_cli.exe is not beside GTool.exe. Keep both in one folder.", L"Check this game", MB_ICONWARNING);
                return 0;
            }
            std::wstring game = widen(g_gameFolder);
            while (game.size() > 3 && (game.back() == L'\\' || game.back() == L'/')) game.pop_back();
            if (!game.empty() && game.back() == L'\\') game += L".";     // (a drive: its last \ would escape the quote)
            std::wstring args = L"/c \"\"" + cli + L"\" audit \"" + game + L"\" \"" + report + L"\" && start \"\" notepad.exe \"" + report + L"\" || pause\"";
            ShellExecuteW(hwnd, L"open", L"cmd.exe", args.c_str(), dir.c_str(), SW_SHOWNORMAL);
            logLine("check: %s", g_gameFolder.c_str());
            return 0;
        }
        case ID_HELP_ABOUT: {
            std::wstring games;
            for (const gt::GameProfile& p : gt::gameProfiles())
                games += L"  " + widen(p.name) + (p.supported ? L"" : L" (not yet)") + L"\n";
            std::wstring text =
                L"G Tool " GT_VERSION L"\n"
                L"Models and textures of Gameloft's racing games.\n\n"
                L"Games:\n" + games +
                L"\nModels open in the 3D viewer with their textures and export as\n"
                L"FBX, OBJ or glTF (.glb) - textures beside them or inside:\n"
                L"  Overdrive City: .bdae (Glitch engine), paint colour, LOD levels\n"
                L"  Asphalt 4 HD: cars, bikes, traffic (.obj), objects (.vobj),\n"
                L"  track scenery (.bg), read inside the .ipa and its .bar archives\n"
                L"  GT Racing: the cars, steering wheel and track pieces, read\n"
                L"  inside the .obb and its packs\n"
                L"  GT Racing 2: the cars (.bdae) and their textures, read\n"
                L"  inside the .obb and its .gla packs\n"
                L"  Asphalt Overdrive: cars, traffic, track chunks, props (.pig),\n"
                L"  read inside the game's .dcmp archives\n"
                L"  Asphalt 5 HD: cars, traffic, scenery, track meshes, textures\n"
                L"  and sounds, read inside the .ipa and package_general.bar\n"
                L"  Asphalt 6 and 7: cars, tracks and props (32-bit BRES), read\n"
                L"  from the games' numbered files (file000004.dat ...)\n"
                L"  Asphalt Street Storm: the cars put together with their\n"
                L"  wheels, traffic, New York, read inside the game's .zip packs\n"
                L"  Asphalt 9: cars, track pieces and props (.jmodel), textures\n"
                L"  (.jtex), read inside the game's .pack files\n"
                L"Movies (.mov, .m4v, .mp4) and sounds (.wav ...) play in the\n"
                L"viewer pane through Windows' Media Foundation.\n"
                L"Textures (GCBF / KTX ETC1, ETC2, RGBA, SPLIT alpha, Targa;\n"
                L"Asphalt 4's .rle, GT Racing's .tex) export as PNG, JPG, BMP,\n"
                L"TGA or DDS.\n\n"
                L"Type in the Search box above the tree to narrow it.\n"
                L"Double-click any model or texture to export it; the file-type\n"
                L"dropdown in the dialog chooses the format. Ctrl / Shift + click\n"
                L"several rows, or right-click a folder, to export many at once.\n\n"
                L"G Tool reads the game's files and never changes them.\n\n"
                L"Interface icons: Fluent System Icons (MIT), Microsoft.\n"
                L"Tool by GM25, 2026 - 2027.";
            MessageBoxW(hwnd, text.c_str(), L"About G Tool", MB_ICONINFORMATION);
            return 0;
        }
        }
        return 0;

    // The picker runs modally, so it waits until the program is in its own
    // message loop rather than running it half-built from wWinMain.
    case WM_APP_STARTUP:
        openGame(hwnd, true);
        return 0;

    case WM_APP_PROGRESS: {
        std::string* text = (std::string*)lp;
        int pm = g_progressPermille.load();
        // while the loading window is up it alone shows the progress: no
        // status line and no second bar in the corner
        bool splash = g_splash != nullptr;
        if (text) {
            if (splash) updateSplash(*text, pm);
            else setStatus(*text);
            delete text;
        }
        if (pm >= 0 && !splash) {
            if (!IsWindowVisible(g_progress)) {
                ShowWindow(g_progress, SW_SHOW);
                layout(hwnd);
            }
            SendMessageW(g_progress, PBM_SETPOS, (WPARAM)pm, 0);
        }
        return 0;
    }

    case WM_APP_EXPORTED: {
        g_progressPermille.store(-1);
        if (IsWindowVisible(g_progress)) {
            ShowWindow(g_progress, SW_HIDE);
            layout(hwnd);
        }
        char buf[256];
        bool stopped = (lp & 0x40000000) != 0;
        snprintf(buf, sizeof(buf), "%s %d file(s), %d could not be exported.", stopped ? "Stopped: exported" : "Exported",
                 (int)wp, (int)(lp & 0x3FFFFFFF));
        setStatus(buf);
        logLine("export: %s", buf);
        MessageBoxW(hwnd, widen(buf).c_str(), L"Done", MB_ICONINFORMATION);
        return 0;
    }

    case WM_APP_DONE: {
        closeSplash();
        g_progressPermille.store(-1);
        if (IsWindowVisible(g_progress)) {
            ShowWindow(g_progress, SW_HIDE);
            layout(hwnd);
        }
        g_indexing = false;
        rebuildTree();
        // a game whose files are encrypted (a PS Vita .vpk straight from the console): said once
        for (const std::string& w : g_lib.warnings)
            if (w.find("encryption") != std::string::npos) {
                MessageBoxW(hwnd, widen(w).c_str(), L"G Tool", MB_OK | MB_ICONINFORMATION);
                break;
            }
        if (!g_all.empty()) {
            setPage(hwnd, 1);
            if (g_profile) addRecent(g_profile->id, g_gameFolder);
        } else {
            setPage(hwnd, 0);
        }
        updateTitle(hwnd);
        if (!g_pendingOpen.empty()) { openNextPending(hwnd); return 0; }
        if (GetEnvironmentVariableW(L"GTOOL_NEXTTAB", nullptr, 0) > 0)       // scripted runs
            PostMessageW(hwnd, WM_COMMAND, UI_NEXT_TAB, 0);
        {
            // GTOOL_SELECT=<part of a path>: select that asset (scripted runs)
            wchar_t buf[512];
            DWORD n = GetEnvironmentVariableW(L"GTOOL_SELECT", buf, 512);
            if (n > 0 && n < 512) {
                std::string want = narrow(buf);
                for (const auto& kv : g_itemToEntry)
                    if (kv.second >= 0 && (size_t)kv.second < g_all.size() &&
                        g_all[kv.second].path.find(want) != std::string::npos) {
                        TreeView_EnsureVisible(g_tree, kv.first);
                        TreeView_SelectItem(g_tree, kv.first);
                        break;
                    }
            }
        }
        {
            // GTOOL_DO=wire,wireonly,channel,zoom1,zoom:4,road:3,paint:RRGGBB,hide:Part,ribbon:3 (scripted runs)
            wchar_t buf[512];
            DWORD n = GetEnvironmentVariableW(L"GTOOL_DO", buf, 512);
            if (n > 0 && n < 512) {
                std::string all = narrow(buf), tok;
                std::stringstream ss(all);
                while (std::getline(ss, tok, ',')) {
                    std::string arg = tok.find(':') == std::string::npos ? "" : tok.substr(tok.find(':') + 1);
                    std::string verb = tok.substr(0, tok.find(':'));
                    if (verb == "wire") setWire(1);
                    else if (verb == "wireonly") setWire(2);
                    else if (verb == "channel") { int k = arg.empty() ? 1 : atoi(arg.c_str()); while (k--) texNextChannel(); }
                    else if (verb == "zoom1") texSetZoom(1);
                    else if (verb == "anim") { animSelect(atoi(arg.c_str())); animRun(true); }
                    else if (verb == "zoom") texSetZoom((float)atof(arg.c_str()));
                    else if (verb == "paint") {
                        gt::setPaintOverride((int64_t)strtoul(arg.c_str(), nullptr, 16));
                    } else if (verb == "hide") g_view.hiddenParts.insert(arg);
                    else if (verb == "road") gt::standOnRoad(g_viewModel, g_view, atoi(arg.c_str()));
                    else if (verb == "ribbon") { g_ribbonTab = atoi(arg.c_str()); invalidateChrome(hwnd); }
                }
                if (g_viewActive) {
                    // paint takes a reload, the rest a redraw
                    if (gt::paintOverride() >= 0) {
                        int idx = findAssetExact(g_viewPath);
                        std::set<std::string> hid = g_view.hiddenParts;
                        if (idx >= 0) updatePreview(g_all[idx]);
                        g_view.hiddenParts = hid;
                    }
                    redrawViewer();
                }
            }
        }
        size_t models = 0, textures = 0;
        for (const Entry& e : g_all) {
            if (e.kind == "model") ++models;
            else if (e.kind == "texture") ++textures;
        }
        char buf[320];
        snprintf(buf, sizeof(buf), "Ready. %d assets from %d file(s): %u model(s), %u texture(s).",
                 (int)g_all.size(), (int)lp, (unsigned)models, (unsigned)textures);
        setStatus(buf);
        // a game with no model to show: what is there instead, in words
        if (!models && !g_all.empty() && g_profile && g_profile->id != "asphalt_urban_gt" && !g_lib.entries.empty()) {
            bool said = false;
            for (const std::string& w : g_lib.warnings) said |= w.find("encryption") != std::string::npos;
            if (!said)
                MessageBoxW(hwnd, widen("G Tool found no 3D models here.\n\n" + gt::whatIsThere(g_lib) +
                                        "\n\nExpected: " + g_profile->folderHint + ".").c_str(), L"G Tool", MB_OK | MB_ICONINFORMATION);
        }
        if (g_all.empty())
            MessageBoxW(hwnd, (L"No files were found there.\n\nPoint G Tool at " +
                               widen(g_profile ? g_profile->folderHint : std::string("the game's files")) +
                               L".").c_str(),
                        L"G Tool", MB_ICONINFORMATION);
        return 0;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        mediaClose();
        if (g_bgBrush) { DeleteObject(g_bgBrush); g_bgBrush = nullptr; }
        if (g_controlBrush) { DeleteObject(g_controlBrush); g_controlBrush = nullptr; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ----------------------------------------------------------- profile picker
//
// The tool opens on a game, the way Frosty does: pick the profile first, then
// point it at that game's files. Each card is drawn by hand so the logo, the
// name and the state (supported or not) all sit on one surface that follows
// the theme.

static const gt::GameProfile* g_pickResult = nullptr;
static bool g_pickDone = false;
static int g_pickHover = -1;

static void drawImageAlpha(HDC hdc, const gt::Image& img, int x, int y, int w, int h,
                           COLORREF over) {
    if (!img.ok() || w <= 0 || h <= 0) return;
    std::vector<uint8_t> bgra((size_t)img.width * img.height * 4);
    uint8_t br = GetRValue(over), bg = GetGValue(over), bb = GetBValue(over);
    int ch = img.channels;
    for (int i = 0; i < img.width * img.height; ++i) {
        const uint8_t* s = &img.pixels[(size_t)i * ch];
        uint8_t r = s[0], g = ch >= 3 ? s[1] : s[0], b = ch >= 3 ? s[2] : s[0];
        uint8_t a = ch == 4 ? s[3] : 255;
        uint8_t* d = &bgra[(size_t)i * 4];
        d[0] = (uint8_t)((b * a + bb * (255 - a)) / 255);
        d[1] = (uint8_t)((g * a + bg * (255 - a)) / 255);
        d[2] = (uint8_t)((r * a + br * (255 - a)) / 255);
        d[3] = 255;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = img.width;
    bi.bmiHeader.biHeight = -img.height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(hdc, HALFTONE);
    StretchDIBits(hdc, x, y, w, h, 0, 0, img.width, img.height,
                  bgra.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
}

// Any PNG or JPEG the exe carries (icons, loading art), decoded once
static const gt::Image* resourceImage(int id) {
    static std::map<int, gt::Image> cache;
    if (!id) return nullptr;
    auto it = cache.find(id);
    if (it != cache.end()) return it->second.ok() ? &it->second : nullptr;
    gt::Image img;
    HRSRC res = FindResourceW(g_inst, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (res) {
        HGLOBAL h = LoadResource(g_inst, res);
        DWORD sz = SizeofResource(g_inst, res);
        const uint8_t* bytes = (const uint8_t*)LockResource(h);
        if (bytes && sz) gt::decodeImageFile(bytes, sz, img);
    }
    cache[id] = std::move(img);
    return cache[id].ok() ? &cache[id] : nullptr;
}

// ---- the picker's layout: a Frosty-style "Select Game" box of app icons,
// one row per series of games ----
static const int kTileW = 108, kTileH = 124, kIconSz = 72;
static const int kPickSide = 20, kPickHeader = 52, kRowLabel = 24, kPickFooter = 56;
static int g_pickSel = -1;            // the tile clicked once (Select opens it)

// a series with many games goes on in a second line: a small laptop's screen
// does not hold eleven tiles side by side
static const int kPickAcross = 6;
static int pickLinesAbove(int row) {
    int lines = 0;
    for (int r = 0; r < row; ++r) {
        int cols = 0;
        for (const gt::GameProfile& gp : gt::gameProfiles()) if (gp.pickerRow == r) cols = std::max(cols, gp.pickerColumn + 1);
        lines += (cols + kPickAcross - 1) / kPickAcross;
    }
    return lines;
}

static RECT tileRect(const gt::GameProfile& p) {
    RECT r;
    r.left = kPickSide + (p.pickerColumn % kPickAcross) * kTileW;
    r.top = kPickHeader + kRowLabel + (pickLinesAbove(p.pickerRow) + p.pickerColumn / kPickAcross) * (kTileH + kRowLabel);
    r.right = r.left + kTileW - 6;
    r.bottom = r.top + kTileH;
    return r;
}

static RECT pickButton(HWND hwnd, int which) {        // 0 Cancel, 1 Select
    RECT rc;
    GetClientRect(hwnd, &rc);
    RECT r;
    r.top = rc.bottom - kPickFooter + 12;
    r.bottom = r.top + 32;
    if (which == 0) { r.left = kPickSide; r.right = r.left + 96; }
    else { r.right = rc.right - kPickSide; r.left = r.right - 96; }
    return r;
}

static void paintPicker(HWND hwnd, HDC target) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    // drawn off screen, then copied: no flicker while the mouse moves
    HDC hdc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(hdc, bmp);

    COLORREF body = g_dark ? RGB(0x1B, 0x1B, 0x1F) : RGB(0xF4, 0xF4, 0xF6);
    COLORREF band = g_dark ? RGB(0x2A, 0x2A, 0x30) : RGB(0xE4, 0xE4, 0xEA);
    COLORREF text = g_dark ? RGB(0xEE, 0xEE, 0xEE) : RGB(0x20, 0x20, 0x24);
    COLORREF dim = g_dark ? RGB(0x9A, 0x9A, 0xA2) : RGB(0x60, 0x60, 0x68);
    HBRUSH b = CreateSolidBrush(body);
    FillRect(hdc, &rc, b);
    DeleteObject(b);
    RECT head{0, 0, rc.right, kPickHeader - 8};
    b = CreateSolidBrush(band);
    FillRect(hdc, &head, b);
    RECT foot{0, rc.bottom - kPickFooter, rc.right, rc.bottom};
    FillRect(hdc, &foot, b);
    DeleteObject(b);

    SetBkMode(hdc, TRANSPARENT);
    HFONT title = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT small = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT label = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                              CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(hdc, title);
    SetTextColor(hdc, text);
    DrawTextW(hdc, L"Select Game", -1, &head, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(hdc, label);
    SetTextColor(hdc, dim);
    // one labelled row per series, as the profiles name them
    std::map<int, std::string> rowLabels;
    for (const gt::GameProfile& gp : gt::gameProfiles())
        if (!rowLabels.count(gp.pickerRow)) rowLabels[gp.pickerRow] = gp.rowLabel;
    for (const auto& rl : rowLabels) {
        int row = rl.first;
        RECT lr{kPickSide, kPickHeader + pickLinesAbove(row) * (kTileH + kRowLabel), rc.right - kPickSide,
                kPickHeader + pickLinesAbove(row) * (kTileH + kRowLabel) + kRowLabel};
        DrawTextW(hdc, widen(rl.second).c_str(), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    const auto& profiles = gt::gameProfiles();
    for (size_t i = 0; i < profiles.size(); ++i) {
        const gt::GameProfile& p = profiles[i];
        RECT r = tileRect(p);
        bool sel = (int)i == g_pickSel, hot = (int)i == g_pickHover;
        if (sel || hot) {
            COLORREF face = sel ? (g_dark ? RGB(0x2E, 0x4A, 0x6E) : RGB(0xCC, 0xE0, 0xFA))
                                : (g_dark ? RGB(0x2C, 0x2C, 0x34) : RGB(0xE6, 0xEA, 0xF2));
            HBRUSH fb = CreateSolidBrush(face);
            HPEN pen = CreatePen(PS_SOLID, 1, sel ? RGB(0x4A, 0x8C, 0xE0) : face);
            HGDIOBJ ob = SelectObject(hdc, fb), op = SelectObject(hdc, pen);
            RoundRect(hdc, r.left, r.top, r.right, r.bottom, 8, 8);
            SelectObject(hdc, ob);
            SelectObject(hdc, op);
            DeleteObject(fb);
            DeleteObject(pen);
        }
        const gt::Image* icon = resourceImage(p.iconResource);
        COLORREF under = sel ? (g_dark ? RGB(0x2E, 0x4A, 0x6E) : RGB(0xCC, 0xE0, 0xFA))
                             : hot ? (g_dark ? RGB(0x2C, 0x2C, 0x34) : RGB(0xE6, 0xEA, 0xF2)) : body;
        int ix = r.left + (r.right - r.left - kIconSz) / 2, iy = r.top + 8;
        if (icon) drawImageAlpha(hdc, *icon, ix, iy, kIconSz, kIconSz, under);
        SelectObject(hdc, small);
        SetTextColor(hdc, p.supported ? text : dim);
        std::string shortName = p.name;
        RECT tr{r.left + 2, iy + kIconSz + 4, r.right - 2, r.bottom - 2};
        DrawTextW(hdc, widen(shortName).c_str(), -1, &tr,
                  DT_CENTER | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    // the two buttons
    for (int k = 0; k < 2; ++k) {
        RECT br = pickButton(hwnd, k);
        bool enabled = k == 0 || g_pickSel >= 0;
        COLORREF face = k == 1 && enabled ? RGB(0x2F, 0x6F, 0xD0)
                                          : (g_dark ? RGB(0x3A, 0x3A, 0x42) : RGB(0xFF, 0xFF, 0xFF));
        HBRUSH fb = CreateSolidBrush(face);
        HPEN pen = CreatePen(PS_SOLID, 1, g_dark ? RGB(0x50, 0x50, 0x5A) : RGB(0xB8, 0xB8, 0xC0));
        HGDIOBJ ob = SelectObject(hdc, fb), op = SelectObject(hdc, pen);
        RoundRect(hdc, br.left, br.top, br.right, br.bottom, 6, 6);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(fb);
        DeleteObject(pen);
        SelectObject(hdc, label);
        SetTextColor(hdc, k == 1 && enabled ? RGB(0xFF, 0xFF, 0xFF) : enabled ? text : dim);
        DrawTextW(hdc, k == 0 ? L"Cancel" : L"Select", -1, &br,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(hdc, small);
    SetTextColor(hdc, dim);
    RECT vr{kPickSide + 110, rc.bottom - kPickFooter, rc.right - kPickSide - 110, rc.bottom};
    DrawTextW(hdc, L"G Tool " GT_VERSION " by GM25", -1, &vr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(hdc, oldFont);
    DeleteObject(title);
    DeleteObject(small);
    DeleteObject(label);
    BitBlt(target, 0, 0, rc.right, rc.bottom, hdc, 0, 0, SRCCOPY);
    SelectObject(hdc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(hdc);
}

static int pickHit(HWND, POINT pt) {
    const auto& profiles = gt::gameProfiles();
    for (size_t i = 0; i < profiles.size(); ++i) {
        RECT r = tileRect(profiles[i]);
        if (PtInRect(&r, pt)) return (int)i;
    }
    return -1;
}

static void pickOpen(HWND hwnd, int i) {
    const auto& profiles = gt::gameProfiles();
    if (i < 0 || (size_t)i >= profiles.size()) return;
    if (!profiles[i].supported) {
        std::wstring msg = widen(profiles[i].name) + L" is not supported yet.\n\n" + widen(profiles[i].note);
        MessageBoxW(hwnd, msg.c_str(), L"Not yet", MB_ICONINFORMATION);
        return;
    }
    g_pickResult = &profiles[i];
    DestroyWindow(hwnd);
}

static LRESULT CALLBACK PickerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paintPicker(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int hover = pickHit(hwnd, pt);
        if (hover != g_pickHover) {
            g_pickHover = hover;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT c = pickButton(hwnd, 0), s2 = pickButton(hwnd, 1);
        if (PtInRect(&c, pt)) { g_pickResult = nullptr; DestroyWindow(hwnd); return 0; }
        if (PtInRect(&s2, pt)) { if (g_pickSel >= 0) pickOpen(hwnd, g_pickSel); return 0; }
        int hit = pickHit(hwnd, pt);
        if (hit != g_pickSel) { g_pickSel = hit; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int hit = pickHit(hwnd, pt);
        if (hit >= 0) pickOpen(hwnd, hit);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_RETURN && g_pickSel >= 0) pickOpen(hwnd, g_pickSel);
        else if (wp == VK_ESCAPE) { g_pickResult = nullptr; DestroyWindow(hwnd); }
        return 0;
    case WM_CLOSE:
        g_pickResult = nullptr;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        // deliberately no PostQuitMessage: this is a modal window inside the
        // program's own message loop, and quitting the loop here would take
        // the whole program with it
        g_pickDone = true;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Show the picker and wait for an answer. Returns null if the window was
// closed, which means the person does not want to open anything.
static const gt::GameProfile* chooseProfile(HWND owner) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = PickerProc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"GToolPicker";
        wc.hIcon = loadAppIcon(g_inst, 0, 0);
        wc.hIconSm = loadAppIcon(g_inst, GetSystemMetrics(SM_CXSMICON),
                                 GetSystemMetrics(SM_CYSMICON));
        RegisterClassExW(&wc);
        registered = true;
    }
    g_pickResult = nullptr;
    g_pickDone = false;
    g_pickHover = -1;
    g_pickSel = -1;
    if (g_profile) {
        const auto& profiles = gt::gameProfiles();
        for (size_t i = 0; i < profiles.size(); ++i) if (&profiles[i] == g_profile) g_pickSel = (int)i;
    }

    int columns = 1, rows = 1;
    for (const gt::GameProfile& gp : gt::gameProfiles()) {
        columns = std::max(columns, std::min(gp.pickerColumn + 1, kPickAcross));
        rows = std::max(rows, gp.pickerRow + 1);
    }
    rows = pickLinesAbove(rows);
    // wide enough for the title and the two buttons, however few games
    int width = std::max(kPickSide * 2 + columns * kTileW - 6, 420);
    int height = kPickHeader + rows * (kRowLabel + kTileH) + 8 + kPickFooter;
    RECT r{0, 0, width, height};
    AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    int w = r.right - r.left, h = r.bottom - r.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND dlg = CreateWindowExW(0, L"GToolPicker", L"Load Profile",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                               x, y, w, h, owner, nullptr, g_inst, nullptr);
    if (!dlg) return nullptr;
    themeTitleBar(dlg, g_dark);
    if (owner) EnableWindow(owner, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    SetFocus(dlg);

    MSG msg;
    while (!g_pickDone && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
    return g_pickResult;
}

static void openGameBody(HWND hwnd, bool askProfile);

// A quick look at what a folder holds: names two levels down, at most a few
// thousand, lower case - enough to tell the games apart.
static void sampleFolderNames(const std::string& dir, const std::string& prefix, int depth,
                              std::vector<std::string>& out) {
    if (depth > 3 || out.size() > 4000) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(widen(dir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        std::string leaf = narrow(name);
        for (char& c : leaf) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        out.push_back(leaf);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            sampleFolderNames(dir + "\\" + narrow(name), prefix + leaf + "/", depth + 1, out);
    } while (FindNextFileW(h, &fd) && out.size() <= 4000);
    FindClose(h);
}

// Pick a game, then its folder, then index it. Anything that throws
// on the way becomes a message and a line in the log, never a dead program.
static void openGame(HWND hwnd, bool askProfile) { openGame(hwnd, askProfile, true, nullptr); }

// Pick a game, then its folder, then index it - in a new tab when this one
// already holds a game. Anything that throws on the way becomes a message
// and a line in the log, never a dead program.
static void openGame(HWND hwnd, bool askProfile, bool inNewTab, const gt::GameProfile* preset) {
    if (refuseWhileBusy(hwnd)) return;
    int prev = g_active;
    bool fresh = false;
    if (inNewTab && tabHasGame()) { newTab(hwnd); fresh = true; }
    const gt::GameProfile* keep = g_profile;
    std::string keepFolder = g_gameFolder;
    if (preset) g_profile = preset;
    try {
        openGameBody(hwnd, askProfile && !preset);
    } catch (const std::exception& e) {
        logLine("openGame failed: %s", e.what());
        MessageBoxW(hwnd, (L"Could not open the game:\n\n" + widen(e.what())).c_str(),
                    L"G Tool", MB_ICONERROR);
    } catch (...) {
        logLine("openGame failed: unknown exception");
        MessageBoxW(hwnd, L"Could not open the game.", L"G Tool", MB_ICONERROR);
    }
    if (!g_indexing) {
        // nothing was opened (the picker or the folder box cancelled)
        if (fresh) {
            closeTab(hwnd, g_active);
            switchTab(hwnd, prev);
        } else {
            g_profile = keep;
            g_gameFolder = keepFolder;
        }
    }
    updateTitle(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void openGameProfile(HWND hwnd, const gt::GameProfile* p) {
    if (!p) return;
    if (!p->supported) {
        MessageBoxW(hwnd, (widen(p->name) + L" is not supported yet.\n\n" + widen(p->note)).c_str(),
                    L"G Tool", MB_ICONINFORMATION);
        return;
    }
    openGame(hwnd, false, true, p);
}

// the next game GTOOL_OPEN asked for, in a tab of its own
static void openNextPending(HWND hwnd) {
    if (g_pendingOpen.empty()) return;
    auto next = g_pendingOpen.front();
    g_pendingOpen.erase(g_pendingOpen.begin());
    if (tabHasGame()) newTab(hwnd);
    g_profile = next.first;
    g_gameFolder = next.second;
    updateTitle(hwnd);
    startIndexThread(g_gameFolder);
}

// a folder opened before, straight away (no picker, no folder box)
static void openRecent(HWND hwnd, size_t i) {
    auto list = loadRecent();
    if (i >= list.size()) return;
    const gt::GameProfile* p = gt::findProfile(list[i].first);
    const std::string& folder = list[i].second;
    if (!p) return;
    DWORD attr = GetFileAttributesW(widen(folder).c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(hwnd, (L"This folder is not there any more:\n\n" + widen(folder)).c_str(), L"G Tool",
                    MB_ICONINFORMATION);
        return;
    }
    if (refuseWhileBusy(hwnd)) return;
    if (tabHasGame()) newTab(hwnd);
    g_profile = p;
    g_gameFolder = folder;
    updateTitle(hwnd);
    setStatus("");
    logLine("recent: %s %s", p->id.c_str(), folder.c_str());
    startIndexThread(folder);
}

static void openGameBody(HWND hwnd, bool askProfile) {
    if (g_busy) {
        MessageBoxW(hwnd, L"Still reading the game's files - one moment.",
                    L"G Tool", MB_ICONINFORMATION);
        return;
    }
    if (askProfile || !g_profile) {
        logLine("picker: opening");
        const gt::GameProfile* p = chooseProfile(hwnd);
        if (!p) { logLine("picker: closed without a choice"); return; }
        g_profile = p;
        logLine("picker: chose %s", g_profile->id.c_str());
    }
    std::wstring title = L"Where is " + widen(g_profile->folderHint) + L"?";
    std::string folder;
    if (!pickFolder(hwnd, title.c_str(), folder)) {
        logLine("folder: cancelled");
        return;
    }
    logLine("folder: %s", folder.c_str());
    // A folder of another game than the one picked would load nothing, or
    // load wrongly. The folder usually says which game it is, so ask.
    {
        std::vector<std::string> names;
        sampleFolderNames(folder, "", 0, names);
        std::string id = gt::detectGameFolder(folder, names);
        const gt::GameProfile* seen = id.empty() ? nullptr : gt::findProfile(id);
        if (seen && seen != g_profile && seen->supported) {
            std::wstring q = L"This folder looks like " + widen(seen->name) + L", but " +
                             widen(g_profile->name) + L" is selected.\n\nSwitch to " +
                             widen(seen->name) + L"?";
            int a = MessageBoxW(hwnd, q.c_str(), L"G Tool", MB_YESNO | MB_ICONQUESTION);
            logLine("folder: looks like %s, user %s", id.c_str(), a == IDYES ? "switched" : "kept");
            if (a == IDYES) g_profile = seen;
        }
    }
    g_gameFolder = folder;
    updateTitle(hwnd);
    setStatus("");
    startIndexThread(folder);
    logLine("indexing thread started");
}

// The two icons that open a list: Show (which assets the tree lists) and
// Options (the look, about). Drawn the way the theme draws, under the icon
// that opened them.
static void toolbarPopup(HWND hwnd, int which) {
    HMENU menu = CreatePopupMenu();
    HMENU theme = nullptr;
    auto check = [](bool on) { return (UINT)(MF_STRING | (on ? MF_CHECKED : MF_UNCHECKED)); };
    if (which == IDC_TB_FILTER) {
        AppendMenuW(menu, check(g_filter == "all"), ID_VIEW_ALL, L"All assets");
        AppendMenuW(menu, check(g_filter == "texture"), ID_VIEW_TEX, L"Textures");
        AppendMenuW(menu, check(g_filter == "model"), ID_VIEW_MODEL, L"3D models");
        AppendMenuW(menu, check(g_filter == "data"), ID_VIEW_DATA, L"Data (.tx and other text)");
        AppendMenuW(menu, check(g_filter == "media"), ID_VIEW_MEDIA, L"Movies and sounds");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, check(g_filter == "cat:car"), ID_FIND_CARS, L"Cars (models and textures)");
        AppendMenuW(menu, check(g_filter == "cat:track"), ID_FIND_TRACKS, L"Tracks (pieces, props, their textures)");
        AppendMenuW(menu, check(g_filter == "cat:music"), ID_FIND_MUSIC, L"Music");
        AppendMenuW(menu, check(g_filter == "cat:sound"), ID_FIND_SOUNDS, L"Sounds");
        AppendMenuW(menu, check(g_filter == "cat:movie"), ID_FIND_MOVIES, L"Movies");
        AppendMenuW(menu, check(g_filter == "cat:shader"), ID_FIND_SHADERS, L"Shaders");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_FILE_CONVERT, L"Export every model and texture shown...");
    } else {
        theme = CreatePopupMenu();
        AppendMenuW(theme, check(!g_dark), ID_THEME_LIGHT, L"Light");
        AppendMenuW(theme, check(g_dark), ID_THEME_DARK, L"Dark");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)theme, L"Theme");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_FILE_GAME, L"Change game...\tCtrl+O");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_HELP_ABOUT, L"About G Tool");
    }
    // the labels of the last list are not needed once it is gone
    g_menuLabels.clear();
    themeMenu(menu, false);
    RECT r{};
    GetWindowRect(GetDlgItem(hwnd, which), &r);
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0,
                                  hwnd, nullptr);
    DestroyMenu(menu);              // takes the Theme list with it
    if (cmd) PostMessageW(hwnd, WM_COMMAND, (WPARAM)cmd, 0);
}

// The icon comes from the compiled-in resource. If it is not there - the
// build script carries on without it when windres is missing - monkeytool.ico
// sitting next to the exe is used instead, so the title bar is never blank.
static HICON loadAppIcon(HINSTANCE inst, int cx, int cy) {
    UINT flags = LR_SHARED | (cx == 0 ? LR_DEFAULTSIZE : 0u);
    HICON h = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                cx, cy, flags);
    if (h) return h;

    wchar_t path[MAX_PATH + 32];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return nullptr;
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return nullptr;
    wcscpy(slash + 1, L"gtool.ico");
    return (HICON)LoadImageW(nullptr, path, IMAGE_ICON, cx, cy,
                             LR_LOADFROMFILE | (cx == 0 ? LR_DEFAULTSIZE : 0u));
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show) {
    g_inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        Bytes picks;
        if (gt::readFile(picturePicksFile(), picks)) gt::readPicturePicks(std::string(picks.begin(), picks.end()));
    }
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES |
                                          ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    SetUnhandledExceptionFilter(crashHandler);
    std::set_terminate([] {
        logLine("terminate() called - an exception escaped");
        MessageBoxW(nullptr, L"G Tool hit an internal error and has to close.\n\n"
                             L"See GTool.log next to the program.",
                    L"G Tool", MB_ICONERROR);
        ExitProcess(3);
    });
    logLine("---- G Tool " GT_VERSION " starting ----");
    loadThemePref();
    {
        wchar_t t[16];
        DWORD n = GetEnvironmentVariableW(L"GTOOL_THEME", t, 16);
        if (n > 0 && n < 16) g_dark = (wcscmp(t, L"dark") == 0);
    }
    g_bgBrush = CreateSolidBrush(pal().windowBg);
    g_controlBrush = CreateSolidBrush(pal().controlBg);

    HICON appIcon = loadAppIcon(inst, 0, 0);
    HICON appIconSmall = loadAppIcon(inst, GetSystemMetrics(SM_CXSMICON),
                                     GetSystemMetrics(SM_CYSMICON));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;   // painted in WM_ERASEBKGND instead
    wc.hIcon = appIcon;
    wc.hIconSm = appIconSmall;
    wc.lpszClassName = L"GTool";
    RegisterClassExW(&wc);

    g_main = CreateWindowExW(0, wc.lpszClassName, L"G Tool " GT_VERSION,
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                             1100, 700, nullptr, nullptr, inst, nullptr);
    // also set them on the window itself - a class icon alone is not always
    // picked up for the title bar and the taskbar button
    if (appIcon) SendMessageW(g_main, WM_SETICON, ICON_BIG, (LPARAM)appIcon);
    if (appIconSmall) SendMessageW(g_main, WM_SETICON, ICON_SMALL, (LPARAM)appIconSmall);

    applyTheme();
    // full window on start, like Frosty; the restore button makes it smaller
    (void)show;
    ShowWindow(g_main, SW_SHOWMAXIMIZED);
    UpdateWindow(g_main);

    // Start the way Frosty does: choose the game, then its files. This is
    // posted rather than called, so the picker opens from inside the message
    // loop below.
    // (0.4: the tool opens on Home; a game opens from there)
    // GTOOL_OPEN=<profile id>|<folder>[;<profile id>|<folder>...] opens games
    // straight away, one tab each - for scripted runs and screenshots
    {
        wchar_t buf[2048];
        DWORD n = GetEnvironmentVariableW(L"GTOOL_OPEN", buf, 2048);
        if (n > 0 && n < 2048) {
            std::string all = narrow(buf);
            size_t p = 0;
            while (p <= all.size()) {
                size_t semi = all.find(';', p);
                std::string v = all.substr(p, semi == std::string::npos ? std::string::npos : semi - p);
                size_t bar = v.find('|');
                const gt::GameProfile* pr = bar == std::string::npos ? nullptr : gt::findProfile(v.substr(0, bar));
                if (pr) g_pendingOpen.push_back({ pr, v.substr(bar + 1) });
                if (semi == std::string::npos) break;
                p = semi + 1;
            }
            openNextPending(g_main);
        }
    }

    MSG msg;
    // the shortcuts, wherever the focus is
    ACCEL keys[] = {
        { FVIRTKEY | FCONTROL, 'O', ID_FILE_GAME },
        { FVIRTKEY | FCONTROL, 'E', ID_FILE_EXPORT_SELECTED },
        { FVIRTKEY | FCONTROL, 'L', ID_TOOLS_SHOW_SOURCE },
        { FVIRTKEY | FCONTROL | FSHIFT, 'E', ID_FILE_EXTRACT_SELECTED },
        { FVIRTKEY | FCONTROL, 'T', UI_NEW_TAB },
        { FVIRTKEY | FCONTROL, 'W', UI_CLOSE_TAB },
        { FVIRTKEY | FCONTROL, VK_TAB, UI_NEXT_TAB },
        { FVIRTKEY | FCONTROL | FSHIFT, VK_TAB, UI_PREV_TAB },
    };
    HACCEL accel = CreateAcceleratorTableW(keys, (int)(sizeof(keys) / sizeof(keys[0])));
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (accel && g_main && TranslateAcceleratorW(g_main, accel, &msg)) continue;
        // the viewer's letter keys, wherever the focus is but a text box
        // flying through a track: its keys are not for the tree or a text box
        if (g_view.scene && g_viewActive && (g_dragMode == 5 || g_dragMode == 6) &&
            (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP || msg.message == WM_CHAR) && msg.wParam != VK_ESCAPE)
            continue;
        if (msg.message == WM_KEYDOWN && g_main && GetForegroundWindow() == g_main &&
            !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
            wchar_t cls[32] = L"";
            GetClassNameW(GetFocus(), cls, 32);
            bool typing = !lstrcmpiW(cls, L"Edit") || !lstrcmpiW(cls, L"ComboBox");
            int cmd = 0;
            if (msg.wParam == VK_ESCAPE && g_busy && !g_indexing) cmd = UI_RB_STOP;
            else if (!typing) switch (msg.wParam) {
            case 'W': cmd = UI_RB_WIRE; break;
            case 'P': cmd = UI_RB_PARTS; break;
            case VK_SPACE: if (g_animActive) cmd = IDC_ANIM_PLAY; break;
            case 'C': cmd = UI_RB_CHANNEL; break;
            case 'F': cmd = UI_RB_ZOOM_FIT; break;
            case 'G':
                // a track: down onto its road, a different spot each time
                if (g_viewActive && g_view.scene) {
                    static int spot = 0;
                    if (gt::standOnRoad(g_viewModel, g_view, spot++)) {
                        g_viewDirty = true;
                        InvalidateRect(g_main, &g_viewRect, FALSE);
                    }
                    continue;
                }
                break;
            case '1': cmd = UI_RB_ZOOM_1; break;
            }
            if (cmd) { SendMessageW(g_main, WM_COMMAND, cmd, 0); continue; }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (accel) DestroyAcceleratorTable(accel);
    CoUninitialize();
    return 0;
}

// ---- the title bar follows the theme (Windows 10 1809 and later; ignored
// where the attribute is not known) ----
static void toolTitleBar(HWND h, bool dark) {
    static HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm || !h) return;
    typedef HRESULT (WINAPI *SetAttr)(HWND, DWORD, LPCVOID, DWORD);
    SetAttr set = (SetAttr)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (!set) return;
    BOOL on = dark ? TRUE : FALSE;
    if (set(h, 20, &on, sizeof(on)) != 0) set(h, 19, &on, sizeof(on));
}

static void ttDrawButton(const DRAWITEMSTRUCT* d, bool active) {
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    bool down = (d->itemState & ODS_SELECTED) != 0;
    bool off = (d->itemState & ODS_DISABLED) != 0;
    COLORREF accent = g_dark ? RGB(0x2F, 0x5F, 0xB0) : RGB(0x2A, 0x6C, 0xD8);
    COLORREF bg = active ? accent : down ? (g_dark ? RGB(0x3A, 0x3A, 0x46) : RGB(0xCC, 0xE0, 0xFF)) : pal().controlBg;
    HBRUSH b = CreateSolidBrush(pal().windowBg);
    FillRect(dc, &r, b);
    DeleteObject(b);
    b = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, active ? accent : pal().line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 6, 6);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(pen);
    wchar_t text[200] = L"";
    GetWindowTextW(d->hwndItem, text, 200);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, active ? RGB(0xFF, 0xFF, 0xFF) : off ? pal().dimText : pal().text);
    HGDIOBJ of = SelectObject(dc, g_headerFont);
    if (down) OffsetRect(&r, 1, 1);
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

