// ----------------------------------------------------------------- the shell
//
// G Tool's own look (0.4.1): a workbench, not a settings app.
//
//   +-[icon]-[Asphalt 4 HD  x]-[GT Racing 2  x]-[+]------------[moon][i]-+  game tabs
//   | File | Home  Export  View  Display  Help        game . its folder   |  ribbon
//   | [big buttons, grouped, a caption under each group]                  |
//   +---------------------------+-----------------------------------------+
//   | search / Name Ext Size    |  viewer / picture                       |
//   | tree                      |                                         |
//   +---------------------------+-----------------------------------------+
//   | status                                   the mouse hints            |
//
// Every game opens in a tab of its own, as documents do in an editor: one
// tab can hold Asphalt 4 and the next GT Racing 2, each with its own tree,
// search, filter and selection. A new tab starts on the Start page: the
// games, and the folders opened before.
//
// Everything outside the child windows is painted by hand into one back
// buffer, so it follows the theme and never flickers.
//
// Included from main_win32.cpp; it uses that file's state.

enum {
    UI_NEW_TAB = 3100,
    UI_CLOSE_TAB,
    UI_NEXT_TAB,
    UI_PREV_TAB,
    UI_THEME_TOGGLE,
    UI_TAB_FILE,
    UI_START,                       // the Start page in this tab (keeps the game)
    UI_DOC_0 = 3120,                // the game tabs, UI_DOC_0 + i
    UI_DOC_CLOSE_0 = 3170,          // their close buttons
    UI_TAB_0 = 3230,                // ribbon tabs, UI_TAB_0 + i
    UI_RB_TEX = 3240,
    UI_RB_VCOL,
    UI_RB_HELPERS,
    UI_RB_DARK,
    UI_RB_LIGHT,
    UI_RB_ALL_TEXTURES,
    UI_RB_ALL_MODELS,
    UI_RB_CONTROLS,
    UI_RB_WIRE,
    UI_RB_PARTS,
    UI_RB_PAINT,
    UI_RB_PAINT_GAME,
    UI_RB_TYRE,
    UI_RB_LIVERY,
    UI_RB_PICTURES,
    UI_RB_CHANNEL,
    UI_RB_ZOOM_FIT,
    UI_RB_ZOOM_1,
    UI_RB_FMT_FBX,
    UI_RB_FMT_GLB,
    UI_RB_FMT_OBJ,
    UI_RB_BEST_LOD,
    UI_RB_STOP,
    UI_GAME_0 = 3300,               // Start: open a game, UI_GAME_0 + profile index
    UI_RECENT_0 = 3360,             // Start: a folder opened before
};

// the icon strips' slots (tools/make_ui_icons.py)
enum {
    IC_HOME, IC_FOLDER_OPEN, IC_GAMES, IC_CUBE, IC_IMAGE, IC_EXPORT, IC_SETTINGS, IC_INFO,
    IC_SEARCH, IC_FILTER, IC_RESET, IC_BRUSH, IC_COLOR, IC_CUBE_TREE, IC_FOLDER,
    IC_DOCUMENT, IC_LAYER, IC_MOON, IC_HISTORY, IC_NAVIGATION, IC_BOX_MULTIPLE,
    IC_EYE, IC_SAVE, IC_QUESTION, IC_OPEN, IC_ZOOM_FIT, IC_CAR, IC_IMAGE_MULTIPLE,
    IC_CUBE_MULTIPLE, IC_SYNC, IC_APPS, IC_CHECK, IC_VIDEO, IC_GRID, IC_LIST, IC_PAINT, IC_ZOOM_IN, IC_CHANNELS, IC_STOP, IC_TYRE,
    IC_ROAD, IC_MUSIC, IC_SOUND, IC_SHADER,      // (drawn by hand: see tools/make_ui_icons.py)
};

static const int kDocTabsH = 38, kRibTabsH = 28, kRibbonBodyH = 100, kStatusH = 26;
static const int kTabsH = kDocTabsH + kRibTabsH, kRibbonH = kRibbonBodyH;
static int navWidth() { return 0; }    // (0.4.0's side pane is gone)

static RECT g_searchFrame{};          // set by layout()
static int g_page = 0;                 // 0 the Start page, 1 the asset browser
static int g_ribbonTab = 0;
static int g_hot = 0;                  // the command under the mouse
static bool g_trackingLeave = false;

struct UiHit { RECT r; int cmd; };
static std::vector<UiHit> g_hits;      // rebuilt by every paint

// ---- colours: graphite and amber ----
struct UiColours {
    COLORREF bar, tabHover, tabs, ribbon, ribbonHover, ribbonDown, ribbonLine;
    COLORREF content, card, cardHover, cardLine, navHover, status, statusText;
    COLORREF accent, onAccent, text, dim;
};
static UiColours ui() {
    if (g_dark) return {
        RGB(0x12, 0x12, 0x15), RGB(0x1E, 0x1E, 0x23), RGB(0x24, 0x24, 0x2A), RGB(0x2C, 0x2C, 0x33),
        RGB(0x3A, 0x3A, 0x44), RGB(0x4A, 0x35, 0x22), RGB(0x3E, 0x3E, 0x48),
        RGB(0x1B, 0x1B, 0x1F), RGB(0x26, 0x26, 0x2C), RGB(0x30, 0x30, 0x38), RGB(0x3A, 0x3A, 0x44),
        RGB(0x33, 0x33, 0x3B), RGB(0x12, 0x12, 0x15), RGB(0xC0, 0xC0, 0xC8),
        RGB(0xFF, 0x8A, 0x1F), RGB(0x20, 0x14, 0x0A), RGB(0xF2, 0xF2, 0xF4), RGB(0xA0, 0xA0, 0xAA) };
    return {
        RGB(0xD9, 0xDC, 0xE1), RGB(0xE6, 0xE8, 0xEC), RGB(0xF4, 0xF5, 0xF7), RGB(0xFF, 0xFF, 0xFF),
        RGB(0xFF, 0xF1, 0xE3), RGB(0xFF, 0xDE, 0xBE), RGB(0xDA, 0xDD, 0xE2),
        RGB(0xF4, 0xF5, 0xF7), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xF6, 0xEC), RGB(0xDA, 0xDD, 0xE2),
        RGB(0xE6, 0xE8, 0xEC), RGB(0xE6, 0xE8, 0xEC), RGB(0x40, 0x40, 0x48),
        RGB(0xE8, 0x70, 0x0C), RGB(0xFF, 0xFF, 0xFF), RGB(0x1A, 0x1A, 0x1E), RGB(0x5C, 0x5C, 0x66) };
}

// ---- fonts ----
static HFONT g_fUi, g_fUiSemi, g_fSmall, g_fTitle, g_fSection, g_fCardTitle;
static void makeUiFonts() {
    auto mk = [](int px, int weight, const wchar_t* face) {
        return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                           CLEARTYPE_QUALITY, 0, face);
    };
    g_fUi = mk(14, FW_NORMAL, L"Segoe UI");
    g_fUiSemi = mk(14, FW_SEMIBOLD, L"Segoe UI");
    g_fSmall = mk(12, FW_NORMAL, L"Segoe UI");
    g_fTitle = mk(28, FW_SEMIBOLD, L"Segoe UI");
    g_fSection = mk(17, FW_SEMIBOLD, L"Segoe UI");
    g_fCardTitle = mk(15, FW_SEMIBOLD, L"Segoe UI");
}

// ---- the back buffer: a DIB section, so pictures blend straight into it ----
struct Canvas {
    HDC dc = nullptr;
    uint32_t* px = nullptr;      // 0x00RRGGBB, top-down
    int w = 0, h = 0;
};

static void canvasFill(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void canvasRound(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF line) {
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, line);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
}

static void canvasLine(HDC dc, int x0, int y0, int x1, int y1, COLORREF c, int width = 1) {
    HPEN pen = CreatePen(PS_SOLID, width, c);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x0, y0, nullptr);
    LineTo(dc, x1, y1);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static inline uint32_t mixPx(uint32_t d, int r, int g, int b, int a) {
    int dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
    dr += ((r - dr) * a) / 255;
    dg += ((g - dg) * a) / 255;
    db += ((b - db) * a) / 255;
    return (uint32_t)((dr << 16) | (dg << 8) | db);
}

// A picture into the canvas, scaled (bilinear), its alpha honoured. `tint`
// replaces the colour and keeps the alpha (the icon strips are white).
static void canvasImage(Canvas& cv, const gt::Image& img, int sx, int sy, int sw, int sh,
                        int dx, int dy, int dw, int dh, const COLORREF* tint = nullptr, int opacity = 255) {
    if (!cv.px || !img.ok() || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    GdiFlush();
    int ch = img.channels;
    auto at = [&](int x, int y, int k) -> int {
        x = std::min(std::max(x, 0), img.width - 1);
        y = std::min(std::max(y, 0), img.height - 1);
        const uint8_t* p = &img.pixels[((size_t)y * img.width + x) * ch];
        if (k == 3) return ch == 4 ? p[3] : 255;
        return ch >= 3 ? p[k] : p[0];
    };
    bool same = sw == dw && sh == dh;
    for (int y = 0; y < dh; ++y) {
        int ty = dy + y;
        if (ty < 0 || ty >= cv.h) continue;
        float fy = same ? (float)y : ((y + 0.5f) * sh / dh - 0.5f);
        int y0 = (int)std::floor(fy);
        float wy = fy - y0;
        for (int x = 0; x < dw; ++x) {
            int tx = dx + x;
            if (tx < 0 || tx >= cv.w) continue;
            float fx = same ? (float)x : ((x + 0.5f) * sw / dw - 0.5f);
            int x0 = (int)std::floor(fx);
            float wx = fx - x0;
            float c[4];
            for (int k = 0; k < 4; ++k) {
                if (same) { c[k] = (float)at(sx + x0, sy + y0, k); continue; }
                float a = at(sx + x0, sy + y0, k) * (1 - wx) + at(sx + x0 + 1, sy + y0, k) * wx;
                float b = at(sx + x0, sy + y0 + 1, k) * (1 - wx) + at(sx + x0 + 1, sy + y0 + 1, k) * wx;
                c[k] = a * (1 - wy) + b * wy;
            }
            int a = (int)c[3] * opacity / 255;
            if (a <= 0) continue;
            int r = (int)c[0], g = (int)c[1], b = (int)c[2];
            if (tint) { r = GetRValue(*tint); g = GetGValue(*tint); b = GetBValue(*tint); }
            uint32_t& d = cv.px[(size_t)ty * cv.w + tx];
            d = mixPx(d, r, g, b, std::min(a, 255));
        }
    }
}

static void drawIcon(Canvas& cv, int idx, int cell, int x, int y, COLORREF colour) {
    const gt::Image* strip = resourceImage(cell >= 32 ? IDR_UIICONS32 : IDR_UIICONS20);
    if (!strip) return;
    int n = strip->height;
    canvasImage(cv, *strip, idx * n, 0, n, n, x, y, n, n, &colour);
}

static void drawPicture(Canvas& cv, int resId, int x, int y, int size, int opacity = 255) {
    const gt::Image* img = resId ? resourceImage(resId) : nullptr;
    if (img) canvasImage(cv, *img, 0, 0, img->width, img->height, x, y, size, size, nullptr, opacity);
}

static void drawText(HDC dc, const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT flags) {
    HGDIOBJ of = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s.c_str(), -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, of);
}

static int textWidth(HDC dc, const std::wstring& s, HFONT f) {
    HGDIOBJ of = SelectObject(dc, f);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(dc, of);
    return sz.cx;
}

static void addHit(const RECT& r, int cmd) { g_hits.push_back({r, cmd}); }

// ================================================================ workspaces
//
// One per game tab. The tab in front keeps its state in the globals the
// rest of the program uses (g_lib, g_all, g_profile ...); the others keep
// theirs here, moved in and out on a switch (moves, not copies).

struct Workspace {
    const gt::GameProfile* profile = nullptr;
    std::string folder;
    gt::Library lib;
    std::vector<Entry> all;
    std::string filter = "all", search;
    int sortKey = 0;
    bool sortDesc = false;
    std::string selPath;
    bool showStart = false;     // this tab shows Start although a game is open
};
static std::vector<std::unique_ptr<Workspace>> g_tabs;
static int g_active = 0;

static bool tabHasGame() { return g_profile != nullptr && !g_all.empty(); }

static std::wstring tabLabel(int i) {
    const gt::GameProfile* p = i == g_active ? g_profile : g_tabs[i]->profile;
    bool loading = i == g_active && g_indexing;
    if (loading && p) return L"Loading " + widen(p->name) + L"...";
    if (!p) return L"Start";
    bool empty = i == g_active ? g_all.empty() : g_tabs[i]->all.empty();
    return widen(p->name) + (empty ? L" (empty)" : L"");
}

static void updateTitle(HWND hwnd) {
    std::wstring t = L"G Tool " GT_VERSION;
    if (g_profile) t += L" - " + widen(g_profile->name);
    if (!g_gameFolder.empty()) t += L" - " + widen(g_gameFolder);
    SetWindowTextW(hwnd, t.c_str());
}

static std::string selectedPath() {
    HTREEITEM sel = TreeView_GetSelection(g_tree);
    auto it = g_itemToEntry.find(sel);
    if (it != g_itemToEntry.end() && it->second >= 0 && (size_t)it->second < g_all.size())
        return g_all[it->second].path;
    return std::string();
}

static void selectPath(const std::string& path) {
    if (path.empty()) return;
    for (const auto& kv : g_itemToEntry)
        if (kv.second >= 0 && (size_t)kv.second < g_all.size() && g_all[kv.second].path == path) {
            TreeView_EnsureVisible(g_tree, kv.first);
            TreeView_SelectItem(g_tree, kv.first);
            return;
        }
}

static void layout(HWND hwnd);
static void setPage(HWND hwnd, int page);

static void stashActive() {
    Workspace& w = *g_tabs[g_active];
    w.profile = g_profile;
    w.folder = g_gameFolder;
    std::swap(w.lib, g_lib);
    std::swap(w.all, g_all);
    w.filter = g_filter;
    w.search = g_search;
    w.sortKey = g_sortKey;
    w.sortDesc = g_sortDesc;
    w.selPath = w.all.empty() ? std::string() : selectedPath();
    w.showStart = g_page == 0 && w.profile && !w.all.empty();
}

// the tab's state into the globals, and the window made to show it
static void showActive(HWND hwnd) {
    Workspace& w = *g_tabs[g_active];
    g_profile = w.profile;
    g_gameFolder = w.folder;
    std::swap(w.lib, g_lib);
    std::swap(w.all, g_all);
    w.lib.clear();
    w.all.clear();
    w.all.shrink_to_fit();
    g_filter = w.filter;
    g_search = w.search;
    g_sortKey = w.sortKey;
    g_sortDesc = w.sortDesc;
    ++g_allGen;
    g_multi.clear();
    g_anchor = nullptr;
    closeViewer();
    showTextView(false);
    g_preview = gt::Image();
    g_previewText = g_all.empty() ? std::string()
                                  : "Select a model, a texture or a data file in the tree.";
    SetWindowTextW(g_searchBox, widen(g_search).c_str());
    KillTimer(hwnd, IDT_SEARCH);
    updateSortLabels();
    if (g_all.empty()) {
        g_itemToEntry.clear();
        g_itemToDir.clear();
        SendMessageW(g_tree, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    } else {
        rebuildTree();
        selectPath(w.selPath);
    }
    setPage(hwnd, tabHasGame() && !w.showStart ? 1 : 0);
    updateTitle(hwnd);
    if (g_profile) {
        char buf[200];
        snprintf(buf, sizeof(buf), "%s: %u assets.", g_profile->name.c_str(), (unsigned)g_all.size());
        setStatus(g_all.empty() ? std::string() : buf);
    } else {
        setStatus("G Tool " GT_VERSION " - choose a game for this tab.");
    }
}

static bool refuseWhileBusy(HWND hwnd) {
    if (!g_busy && !g_indexing) return false;
    MessageBoxW(hwnd, L"Still busy reading or writing files - one moment.", L"G Tool", MB_ICONINFORMATION);
    return true;
}

static void switchTab(HWND hwnd, int i) {
    if (i < 0 || i >= (int)g_tabs.size() || i == g_active) return;
    if (refuseWhileBusy(hwnd)) return;
    stashActive();
    g_active = i;
    showActive(hwnd);
}

static void newTab(HWND hwnd) {
    if (refuseWhileBusy(hwnd)) return;
    if (!g_tabs.empty()) stashActive();
    g_tabs.push_back(std::make_unique<Workspace>());
    g_active = (int)g_tabs.size() - 1;
    showActive(hwnd);
}

static void closeTab(HWND hwnd, int i) {
    if (i < 0 || i >= (int)g_tabs.size()) return;
    if (refuseWhileBusy(hwnd)) return;
    if (g_tabs.size() == 1) {
        // the last tab: back to an empty Start tab
        g_tabs[0] = std::make_unique<Workspace>();
        g_lib.clear();
        g_all.clear();
        g_profile = nullptr;
        g_gameFolder.clear();
        g_active = 0;
        showActive(hwnd);
        return;
    }
    if (i == g_active) {
        // the front tab's data is in the globals: let it go
        g_lib.clear();
        g_all.clear();
        g_profile = nullptr;
        g_gameFolder.clear();
        g_tabs.erase(g_tabs.begin() + i);
        g_active = std::min(i, (int)g_tabs.size() - 1);
        showActive(hwnd);
    } else {
        g_tabs.erase(g_tabs.begin() + i);
        if (i < g_active) --g_active;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

// ---- folders opened before (HKCU\Software\GTool\Recent0..7: "id|folder") ----
static std::vector<std::pair<std::string, std::string>> loadRecent() {
    std::vector<std::pair<std::string, std::string>> out;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\GTool", 0, KEY_READ, &k) != ERROR_SUCCESS) return out;
    for (int i = 0; i < 8; ++i) {
        wchar_t name[16], buf[1024];
        swprintf(name, 16, L"Recent%d", i);
        DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, (LPBYTE)buf, &sz) != ERROR_SUCCESS || type != REG_SZ) continue;
        buf[1023] = 0;
        std::string v = narrow(buf);
        size_t bar = v.find('|');
        if (bar == std::string::npos || !gt::findProfile(v.substr(0, bar))) continue;
        out.push_back({ v.substr(0, bar), v.substr(bar + 1) });
    }
    RegCloseKey(k);
    return out;
}

static void addRecent(const std::string& id, const std::string& folder) {
    auto list = loadRecent();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const std::pair<std::string, std::string>& r) {
                   return r.first == id && _stricmp(r.second.c_str(), folder.c_str()) == 0;
               }), list.end());
    list.insert(list.begin(), { id, folder });
    if (list.size() > 8) list.resize(8);
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\GTool", 0, nullptr, 0, KEY_WRITE, nullptr, &k,
                        nullptr) != ERROR_SUCCESS) return;
    for (int i = 0; i < 8; ++i) {
        wchar_t name[16];
        swprintf(name, 16, L"Recent%d", i);
        if (i < (int)list.size()) {
            std::wstring v = widen(list[i].first + "|" + list[i].second);
            RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
        } else {
            RegDeleteValueW(k, name);
        }
    }
    RegCloseKey(k);
}

// ================================================================ painting

// the game tabs along the top
static void paintDocTabs(Canvas& cv) {
    UiColours c = ui();
    RECT bar{0, 0, cv.w, kDocTabsH};
    canvasFill(cv.dc, bar, c.bar);
    drawPicture(cv, IDR_APPICON_BIG, 10, 8, 22);

    int x = 42;
    int right = cv.w - 84 - 40;
    int n = (int)g_tabs.size();
    int tw = n ? std::min(230, std::max(110, (right - x) / n)) : 230;
    for (int i = 0; i < n; ++i) {
        RECT r{x, 6, x + tw, kDocTabsH};
        bool act = i == g_active;
        bool hot = g_hot == UI_DOC_0 + i || g_hot == UI_DOC_CLOSE_0 + i;
        if (act || hot) {
            RECT rr{r.left, r.top, r.right, r.bottom + 10};
            canvasRound(cv.dc, rr, 10, act ? c.tabs : c.tabHover, act ? c.tabs : c.tabHover);
        }
        if (act) {
            RECT stripe{r.left + 10, r.top, r.right - 10, r.top + 2};
            canvasFill(cv.dc, stripe, c.accent);
        }
        const gt::GameProfile* p = act ? g_profile : g_tabs[i]->profile;
        if (p) drawPicture(cv, p->iconResource, r.left + 10, r.top + 7, 18);
        else drawIcon(cv, IC_HOME, 20, r.left + 9, r.top + 6, c.dim);
        RECT tr{r.left + 36, r.top, r.right - 30, r.bottom};
        drawText(cv.dc, tabLabel(i), tr, act ? g_fUiSemi : g_fUi, act ? c.text : c.dim,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        addHit(r, UI_DOC_0 + i);
        // the close cross
        RECT cr{r.right - 26, r.top + 7, r.right - 8, r.top + 25};
        if (g_hot == UI_DOC_CLOSE_0 + i) canvasRound(cv.dc, cr, 6, c.ribbonHover, c.ribbonHover);
        if (act || hot) {
            int cx = (cr.left + cr.right) / 2, cy = (cr.top + cr.bottom) / 2;
            canvasLine(cv.dc, cx - 4, cy - 4, cx + 5, cy + 5, c.dim);
            canvasLine(cv.dc, cx + 4, cy - 4, cx - 5, cy + 5, c.dim);
        }
        addHit(cr, UI_DOC_CLOSE_0 + i);
        if (!act && i + 1 != g_active && i + 1 < n) {
            RECT sep{r.right, r.top + 9, r.right + 1, r.bottom - 7};
            canvasFill(cv.dc, sep, c.ribbonLine);
        }
        x += tw + 1;
    }
    // new tab
    RECT plus{x + 4, 9, x + 32, 35};
    if (g_hot == UI_NEW_TAB) canvasRound(cv.dc, plus, 8, c.tabHover, c.tabHover);
    {
        int cx = (plus.left + plus.right) / 2, cy = (plus.top + plus.bottom) / 2;
        canvasLine(cv.dc, cx - 6, cy, cx + 7, cy, c.text);
        canvasLine(cv.dc, cx, cy - 6, cx, cy + 7, c.text);
    }
    addHit(plus, UI_NEW_TAB);

    // theme and about on the right
    RECT th{cv.w - 80, 5, cv.w - 46, 33}, ab{cv.w - 42, 5, cv.w - 8, 33};
    if (g_hot == UI_THEME_TOGGLE) canvasRound(cv.dc, th, 8, c.tabHover, c.tabHover);
    if (g_hot == ID_HELP_ABOUT) canvasRound(cv.dc, ab, 8, c.tabHover, c.tabHover);
    drawIcon(cv, g_dark ? IC_EYE : IC_MOON, 20, th.left + 7, th.top + 4, c.dim);
    drawIcon(cv, IC_INFO, 20, ab.left + 7, ab.top + 4, c.dim);
    addHit(th, UI_THEME_TOGGLE);
    addHit(ab, ID_HELP_ABOUT);
}

// ---- the ribbon ----
struct RibbonButton { int icon; const wchar_t* label; int cmd; };
struct RibbonGroup { const wchar_t* caption; std::vector<RibbonButton> buttons; };

static const wchar_t* kTabNames[] = { L"Home", L"Export", L"View", L"Display", L"Help" };

static std::vector<RibbonGroup> ribbonGroups(int tab) {
    switch (tab) {
    case 0: return {
        { L"Game", { { IC_GAMES, L"Open\ngame", ID_FILE_GAME }, { IC_FOLDER_OPEN, L"Open\nfolder", ID_FILE_OPEN },
                     { IC_APPS, L"New\ntab", UI_NEW_TAB } } },
        { L"Show", { { IC_FILTER, L"All\nassets", ID_VIEW_ALL }, { IC_IMAGE, L"Textures", ID_VIEW_TEX },
                     { IC_CUBE, L"3D\nmodels", ID_VIEW_MODEL }, { IC_VIDEO, L"Movies\n& sounds", ID_VIEW_MEDIA },
                     { IC_DOCUMENT, L"Data", ID_VIEW_DATA } } },
        { L"Find", { { IC_CAR, L"Cars", ID_FIND_CARS }, { IC_ROAD, L"Tracks", ID_FIND_TRACKS },
                     { IC_MUSIC, L"Music", ID_FIND_MUSIC }, { IC_SOUND, L"Sounds", ID_FIND_SOUNDS },
                     { IC_VIDEO, L"Movies", ID_FIND_MOVIES }, { IC_SHADER, L"Shaders", ID_FIND_SHADERS } } },
        { L"Asset", { { IC_EXPORT, L"Export", ID_FILE_EXPORT_SELECTED },
                      { IC_SAVE, L"Original\nfile", ID_FILE_EXTRACT_SELECTED },
                      { IC_OPEN, L"Show in\nExplorer", ID_TOOLS_SHOW_SOURCE } } },
    };
    case 1: return {
        { L"Converted", { { IC_EXPORT, L"Selected", ID_FILE_EXPORT_SELECTED },
                          { IC_BOX_MULTIPLE, L"Everything\nshown", ID_FILE_CONVERT },
                          { IC_IMAGE_MULTIPLE, L"All\ntextures", UI_RB_ALL_TEXTURES },
                          { IC_CUBE_MULTIPLE, L"All\nmodels", UI_RB_ALL_MODELS } } },
        { L"Original files (as in the game)", { { IC_SAVE, L"Selected", ID_FILE_EXTRACT_SELECTED },
                                                 { IC_FOLDER, L"Everything\nshown", ID_FILE_EXTRACT_ALL } } },
        { L"Models as", { { IC_CUBE, L"FBX", UI_RB_FMT_FBX }, { IC_BOX_MULTIPLE, L"glTF\n(.glb)", UI_RB_FMT_GLB },
                          { IC_DOCUMENT, L"OBJ", UI_RB_FMT_OBJ } } },
        { L"Detail", { { IC_LAYER, L"Highest\nLOD only", UI_RB_BEST_LOD } } },
        { L"Paint", { { IC_PAINT, L"Paint\ncolour", UI_RB_PAINT }, { IC_IMAGE_MULTIPLE, L"Livery", UI_RB_LIVERY },
                        { IC_TYRE, L"Tyre\ntexture", UI_RB_TYRE } } },
        { L"Running", { { IC_STOP, L"Stop", UI_RB_STOP } } },
    };
    case 2: return {
        { L"Camera", { { IC_RESET, L"Reset\nview", IDC_RESETVIEW } } },
        { L"Theme", { { IC_MOON, L"Dark", UI_RB_DARK }, { IC_EYE, L"Light", UI_RB_LIGHT } } },
        { L"Tabs", { { IC_HOME, L"Start\npage", UI_START }, { IC_APPS, L"New\ntab", UI_NEW_TAB } } },
    };
    case 3: return {
        { L"Display", { { IC_BRUSH, L"Textures", UI_RB_TEX }, { IC_COLOR, L"Vertex\ncolours", UI_RB_VCOL },
                        { IC_CUBE_TREE, L"Helpers", UI_RB_HELPERS } } },
        { L"Model", { { IC_GRID, L"Wire-\nframe", UI_RB_WIRE }, { IC_LIST, L"Parts", UI_RB_PARTS },
                      { IC_IMAGE, L"Pictures", UI_RB_PICTURES } } },
        { L"Paint", { { IC_PAINT, L"Paint\ncolour", UI_RB_PAINT }, { IC_RESET, L"Game\npaint", UI_RB_PAINT_GAME },
                      { IC_IMAGE_MULTIPLE, L"Livery", UI_RB_LIVERY }, { IC_TYRE, L"Tyre\ntexture", UI_RB_TYRE } } },
        { L"Texture", { { IC_CHANNELS, L"Channel", UI_RB_CHANNEL }, { IC_IMAGE, L"Fit", UI_RB_ZOOM_FIT },
                        { IC_ZOOM_IN, L"Actual\nsize", UI_RB_ZOOM_1 } } },
    };
    default: return {
        { L"Help", { { IC_QUESTION, L"Controls\n& keys", UI_RB_CONTROLS }, { IC_INFO, L"About", ID_HELP_ABOUT } } },
        { L"Quality", { { IC_CHECK, L"Check\nthis game", ID_HELP_CHECK } } },
    };
    }
}

static bool ribbonChecked(int cmd) {
    bool game = tabHasGame() && g_page == 1;
    switch (cmd) {
    case ID_VIEW_ALL: return game && g_filter == "all";
    case ID_VIEW_TEX: return game && g_filter == "texture";
    case ID_VIEW_MODEL: return game && g_filter == "model";
    case ID_VIEW_DATA: return game && g_filter == "data";
    case ID_VIEW_MEDIA: return game && g_filter == "media";
    case ID_FIND_CARS: return game && g_filter == "cat:car";
    case ID_FIND_TRACKS: return game && g_filter == "cat:track";
    case ID_FIND_MUSIC: return game && g_filter == "cat:music";
    case ID_FIND_SOUNDS: return game && g_filter == "cat:sound";
    case ID_FIND_MOVIES: return game && g_filter == "cat:movie";
    case ID_FIND_SHADERS: return game && g_filter == "cat:shader";
    case UI_RB_DARK: return g_dark;
    case UI_RB_LIGHT: return !g_dark;
    case UI_START: return g_page == 0;
    case UI_RB_TEX: return SendMessageW(g_texCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    case UI_RB_VCOL: return SendMessageW(g_vcolCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    case UI_RB_HELPERS: return SendMessageW(g_helperCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    case UI_RB_FMT_FBX: return g_exportModelFmt == "fbx";
    case UI_RB_FMT_GLB: return g_exportModelFmt == "glb";
    case UI_RB_FMT_OBJ: return g_exportModelFmt == "obj";
    case UI_RB_BEST_LOD: return gt::exportBestLodOnly();
    case UI_RB_WIRE: return g_wireMode != 0;
    case UI_RB_PARTS: return g_viewActive && !g_view.hiddenParts.empty();
    case UI_RB_PAINT: return gt::paintOverride() >= 0;
    case UI_RB_TYRE: return gt::tyreOverride() != 0;
    case UI_RB_LIVERY: return g_viewActive && gt::liveryOf(g_viewPath) > 0 && !gt::liveryChoices(g_viewPath).empty();
    case UI_RB_CHANNEL: return g_texChannel != 0;
    case UI_RB_ZOOM_FIT: return g_texZoom <= 0;
    case UI_RB_ZOOM_1: return g_texZoom == 1.0f;
    }
    return false;
}

static void paintRibbon(Canvas& cv) {
    UiColours c = ui();
    int y0 = kDocTabsH;
    RECT tabs{0, y0, cv.w, y0 + kRibTabsH};
    canvasFill(cv.dc, tabs, c.tabs);
    RECT body{0, y0 + kRibTabsH, cv.w, kTabsH + kRibbonH};
    canvasFill(cv.dc, body, c.ribbon);
    RECT line{0, kTabsH + kRibbonH - 1, cv.w, kTabsH + kRibbonH};
    canvasFill(cv.dc, line, c.ribbonLine);
    RECT line2{0, kTabsH, cv.w, kTabsH + 1};
    canvasFill(cv.dc, line2, c.ribbonLine);

    // "File": the coloured first tab, as in Office 2007 ribbons
    int x = 8;
    {
        RECT r{x, y0 + 3, x + 56, y0 + kRibTabsH - 2};
        COLORREF f = c.accent;
        if (g_hot == UI_TAB_FILE) f = RGB(GetRValue(f) * 9 / 10, GetGValue(f) * 9 / 10, GetBValue(f) * 9 / 10);
        canvasRound(cv.dc, r, 6, f, f);
        drawText(cv.dc, L"File", r, g_fUiSemi, c.onAccent, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        addHit(r, UI_TAB_FILE);
        x = r.right + 6;
    }
    for (int i = 0; i < 5; ++i) {
        int tw = textWidth(cv.dc, kTabNames[i], g_fUi) + 26;
        RECT r{x, y0 + 2, x + tw, y0 + kRibTabsH + 1};
        bool sel = i == g_ribbonTab;
        if (sel) {
            RECT rr{r.left, r.top, r.right, r.bottom + 8};
            canvasRound(cv.dc, rr, 8, c.ribbon, c.ribbonLine);
            canvasFill(cv.dc, RECT{r.left + 1, kTabsH - 1, r.right - 1, kTabsH + 3}, c.ribbon);
        } else if (g_hot == UI_TAB_0 + i) {
            RECT rr{r.left, r.top + 1, r.right, r.bottom - 3};
            canvasRound(cv.dc, rr, 6, c.tabHover, c.tabHover);
        }
        drawText(cv.dc, kTabNames[i], r, sel ? g_fUiSemi : g_fUi, sel ? c.accent : c.text,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        addHit(r, UI_TAB_0 + i);
        x = r.right + 2;
    }
    if (g_profile) {
        RECT r{x + 10, y0, cv.w - 12, y0 + kRibTabsH};
        std::wstring s = widen(g_profile->name) + (g_gameFolder.empty() ? L"" : L"  \x2022  " + widen(g_gameFolder));
        drawText(cv.dc, s, r, g_fSmall, c.dim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    }

    // the groups: large buttons, a caption under each group, a rule between
    x = 6;
    int top = kTabsH + 4, capH = 20, bh = kRibbonH - 8 - capH;
    for (const RibbonGroup& g : ribbonGroups(g_ribbonTab)) {
        int gx = x;
        for (const RibbonButton& b : g.buttons) {
            std::wstring lab = b.label;
            int lw = 0;
            size_t p = 0;
            while (p <= lab.size()) {
                size_t nl = lab.find(L'\n', p);
                std::wstring part = lab.substr(p, nl == std::wstring::npos ? std::wstring::npos : nl - p);
                lw = std::max(lw, textWidth(cv.dc, part, g_fSmall));
                if (nl == std::wstring::npos) break;
                p = nl + 1;
            }
            int bw = std::max(54, lw + 16);
            RECT r{x, top, x + bw, top + bh};
            bool on = ribbonChecked(b.cmd);
            if (on || g_hot == b.cmd)
                canvasRound(cv.dc, r, 6, on ? c.ribbonDown : c.ribbonHover, on ? c.accent : c.ribbonHover);
            drawIcon(cv, b.icon, 32, x + (bw - 32) / 2, top + 5, on ? c.accent : c.text);
            RECT lr{x + 2, top + 40, x + bw - 2, top + bh};
            drawText(cv.dc, lab, lr, g_fSmall, c.text, DT_CENTER | DT_WORDBREAK);
            addHit(r, b.cmd);
            x += bw + 2;
        }
        x += 6;
        int capW = textWidth(cv.dc, g.caption, g_fSmall) + 12;
        if (x - gx < capW) x = gx + capW;
        RECT cap{gx, kTabsH + kRibbonH - capH - 2, x, kTabsH + kRibbonH - 3};
        drawText(cv.dc, g.caption, cap, g_fSmall, c.dim, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT rule{x, top + 4, x + 1, kTabsH + kRibbonH - 8};
        canvasFill(cv.dc, rule, c.ribbonLine);
        x += 7;
    }
}

// how tall a text is when it wraps to the box's width
static void DrawTextMeasure(HDC dc, const std::wstring& s, RECT& r, HFONT f) {
    HGDIOBJ old = SelectObject(dc, f);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, DT_LEFT | DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
    SelectObject(dc, old);
}

// ---- the Start page: the games, and the folders opened before ----
static void paintStart(Canvas& cv) {
    UiColours c = ui();
    int top = kTabsH + kRibbonH, h = cv.h - kStatusH;
    RECT page{0, top, cv.w, h};
    canvasFill(cv.dc, page, c.content);

    int pad = 32;
    int total = std::min(cv.w - 2 * pad, 1240);
    int left = (cv.w - total) / 2;
    int colGap = 28;
    int leftW = total * 58 / 100, rightW = total - leftW - colGap;
    int y = top + 26;

    RECT t1{left, y, left + leftW, y + 36};
    drawText(cv.dc, g_profile ? L"Start - " + widen(g_profile->name) + L" stays open in this tab" : L"Start",
             t1, g_fTitle, c.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT t2{left, y + 38, left + total, y + 60};
    drawText(cv.dc, L"Open a game in this tab. Each tab holds one game: open Asphalt in one, GT Racing in the next, "
                    L"and switch with a click or Ctrl+Tab. Nothing on disk is ever changed.",
             t2, g_fUi, c.dim, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += 78;
    RECT accentLine{left, y, left + 48, y + 3};
    canvasFill(cv.dc, accentLine, c.accent);
    y += 18;

    // left: the games, as tiles in their rows (the picker's order), two or
    // three across; the tiles shrink to fit the window, every game shown
    RECT gh{left, y, left + leftW, y + 24};
    drawText(cv.dc, L"GAMES", gh, g_fUiSemi, c.dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const auto& profiles = gt::gameProfiles();
    std::vector<size_t> order(profiles.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a2, size_t b2) {
        const gt::GameProfile &pa = profiles[a2], &pb = profiles[b2];
        return pa.pickerRow != pb.pickerRow ? pa.pickerRow < pb.pickerRow : pa.pickerColumn < pb.pickerColumn;
    });
    std::vector<std::vector<size_t>> groups;
    for (size_t k = 0; k < order.size(); ++k) {
        if (k == 0 || profiles[order[k]].pickerRow != profiles[order[k - 1]].pickerRow) groups.emplace_back();
        groups.back().push_back(order[k]);
    }
    const int headH = 26, gap = 8, avail = h - 10 - (y + 30);
    // the largest tiles that fit, down to five small ones across: every game
    // is on the page, however small the window
    int cols = 2, th = 96;
    auto need = [&](int cs, int tileH) {
        int hh = 0;
        for (const auto& g : groups) hh += headH + (int)((g.size() + cs - 1) / cs) * (tileH + gap);
        return hh;
    };
    static const int kSizes[][2] = { { 2, 96 }, { 2, 64 }, { 3, 64 }, { 3, 52 }, { 4, 56 }, { 4, 46 }, { 5, 46 }, { 5, 38 }, { 6, 34 } };
    for (const auto& s : kSizes) { cols = s[0]; th = s[1]; if (need(cols, th) + 4 * (int)groups.size() <= avail) break; }
    int tw = (leftW - (cols - 1) * gap) / cols;
    int gy = y + 30;
    for (const auto& g : groups) {
        if (gy + headH > h - 6) break;
        RECT lh{left, gy, left + leftW, gy + headH - 4};
        const std::string& label = profiles[g[0]].rowLabel;
        drawText(cv.dc, widen(label.empty() ? std::string("OTHER") : label), lh, g_fSmall, c.accent,
                 DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
        gy += headH;
        for (size_t k = 0; k < g.size(); ++k) {
            size_t i = g[k];
            const gt::GameProfile& p = profiles[i];
            int col = (int)(k % cols);
            if (col == 0 && k) gy += th + gap;
            if (gy + th > h - 4) break;
            RECT r{left + col * (tw + gap), gy, left + col * (tw + gap) + tw, gy + th};
            int cmd = UI_GAME_0 + (int)i;
            bool hot = g_hot == cmd;
            canvasRound(cv.dc, r, 10, hot ? c.cardHover : c.card, hot ? c.accent : c.cardLine);
            const bool small = cols >= 4;       // the name alone, on two lines
            int icon = th >= 90 ? 52 : small ? std::min(th - 12, 36) : th - 20, ix = small ? 6 : 10;
            drawPicture(cv, p.iconResource, r.left + ix, r.top + (th - icon) / 2, icon, p.supported ? 255 : 110);
            int tx = r.left + 2 * ix + icon;
            if (small) {
                std::wstring nm = widen(p.name);
                RECT box{tx, r.top, r.right - 4, r.bottom}, m = box;
                DrawTextMeasure(cv.dc, nm, m, g_fSmall);
                int lines = std::min<int>(m.bottom - m.top, th - 6);
                box.top += (th - lines) / 2;
                box.bottom = box.top + lines;
                drawText(cv.dc, nm, box, g_fSmall, hot ? c.accent : c.text, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
                addHit(r, cmd);
                continue;
            }
            RECT n{tx, r.top + 8, r.right - 10, r.top + 30};
            drawText(cv.dc, widen(p.name), n, g_fCardTitle, hot ? c.accent : c.text,
                     DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT e{tx, r.top + 31, r.right - 10, r.bottom - 6};
            std::wstring desc = th >= 90 ? widen(p.engine) + L" \x2022 " + widen(p.note) : widen(p.engine);
            drawText(cv.dc, desc, e, g_fSmall, c.dim,
                     (th >= 90 ? DT_WORDBREAK | DT_EDITCONTROL : DT_SINGLELINE) | DT_LEFT | DT_END_ELLIPSIS);
            addHit(r, cmd);
        }
        gy += th + gap + 4;
    }

    // right: recent folders, then the keys
    int rx = left + leftW + colGap;
    RECT rh{rx, y, rx + rightW, y + 24};
    drawText(cv.dc, L"OPENED BEFORE", rh, g_fUiSemi, c.dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    int ry = y + 30;
    auto recent = loadRecent();
    if (recent.empty()) {
        RECT t{rx, ry, rx + rightW, ry + 40};
        drawText(cv.dc, L"The game folders you open are listed here, to open again with one click.", t, g_fUi,
                 c.dim, DT_LEFT | DT_WORDBREAK);
        ry += 48;
    }
    for (size_t i = 0; i < recent.size(); ++i) {
        const gt::GameProfile* p = gt::findProfile(recent[i].first);
        RECT r{rx, ry, rx + rightW, ry + 46};
        int cmd = UI_RECENT_0 + (int)i;
        if (g_hot == cmd) canvasRound(cv.dc, r, 8, c.cardHover, c.cardHover);
        if (p) drawPicture(cv, p->iconResource, r.left + 8, r.top + 8, 30);
        RECT a{r.left + 48, r.top + 4, r.right - 8, r.top + 24};
        RECT b{r.left + 48, r.top + 23, r.right - 8, r.bottom - 3};
        drawText(cv.dc, p ? widen(p->name) : L"", a, g_fUiSemi, c.text, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        drawText(cv.dc, widen(recent[i].second), b, g_fSmall, c.dim, DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        addHit(r, cmd);
        ry += 48;
    }
    ry += 14;
    if (ry + 170 < h) {
        RECT kh{rx, ry, rx + rightW, ry + 24};
        drawText(cv.dc, L"KEYS", kh, g_fUiSemi, c.dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ry += 30;
        static const wchar_t* keys[][2] = {
            { L"Ctrl+T", L"new tab" }, { L"Ctrl+W", L"close the tab" }, { L"Ctrl+Tab", L"next tab" },
            { L"Ctrl+O", L"open a game" }, { L"Ctrl+E", L"export, converted" },
            { L"Ctrl+Shift+E", L"save the original file" }, { L"Ctrl+L", L"show the file in Explorer" },
        };
        for (auto& k : keys) {
            if (ry + 22 > h - 6) break;
            RECT a{rx, ry, rx + 110, ry + 22}, b{rx + 116, ry, rx + rightW, ry + 22};
            drawText(cv.dc, k[0], a, g_fUiSemi, c.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            drawText(cv.dc, k[1], b, g_fUi, c.dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            ry += 24;
        }
    }
}

static void paintStatusStrip(Canvas& cv) {
    UiColours c = ui();
    RECT r{0, cv.h - kStatusH, cv.w, cv.h};
    canvasFill(cv.dc, r, c.status);
    RECT line{0, cv.h - kStatusH, cv.w, cv.h - kStatusH + 1};
    canvasFill(cv.dc, line, c.ribbonLine);
    if (g_page == 1 && !IsWindowVisible(g_progress)) {
        RECT h{cv.w / 2, r.top, cv.w - 12, r.bottom};
        drawText(cv.dc, g_viewActive && g_view.scene
                 ? L"G: stand on the road  \x00B7  Right button + W A S D: fly  \x00B7  Left drag: turn  \x00B7  Wheel: closer  \x00B7  F: all of it"
                 : g_viewActive
                 ? L"Left drag: turn  \x00B7  Right / middle drag: slide  \x00B7  Ctrl + left drag: move the model  \x00B7  Wheel: zoom"
                 : L"Double-click: export  \x00B7  Ctrl / Shift + click: pick several  \x00B7  Right-click: more",
                 h, g_fSmall, c.statusText, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

// the browser's background, the search box's frame, the split
static void paintBrowserFrame(Canvas& cv) {
    UiColours c = ui();
    RECT r{0, kTabsH + kRibbonH, cv.w, cv.h - kStatusH};
    canvasFill(cv.dc, r, c.content);
    RECT f = g_searchFrame;
    bool focus = GetFocus() == g_searchBox;
    canvasRound(cv.dc, f, 8, pal().controlBg, focus ? c.accent : c.cardLine);
    drawIcon(cv, IC_SEARCH, 20, f.left + 9, f.top + 5, focus ? c.accent : c.dim);
    RECT split{g_previewRect.left - 1, r.top, g_previewRect.left, r.bottom};
    canvasFill(cv.dc, split, c.cardLine);
}

static void uiPaint(HWND hwnd, HDC target, const RECT& clip) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    Canvas cv;
    cv.w = std::max(1L, rc.right);
    cv.h = std::max(1L, rc.bottom);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = cv.w;
    bi.bmiHeader.biHeight = -cv.h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) return;
    cv.dc = CreateCompatibleDC(target);
    cv.px = (uint32_t*)bits;
    HGDIOBJ old = SelectObject(cv.dc, bmp);
    g_hits.clear();

    paintDocTabs(cv);
    paintRibbon(cv);
    if (g_page == 0) {
        paintStart(cv);
    } else {
        paintBrowserFrame(cv);
        paintPreview(cv.dc);
    }
    paintStatusStrip(cv);

    GdiFlush();
    BitBlt(target, clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top,
           cv.dc, clip.left, clip.top, SRCCOPY);
    SelectObject(cv.dc, old);
    DeleteDC(cv.dc);
    DeleteObject(bmp);
}

static int uiHitTest(POINT pt) {
    for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it)
        if (PtInRect(&it->r, pt)) return it->cmd;
    return 0;
}

// the chrome only - the viewer and its picture are left alone
static void invalidateChrome(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    if (g_page == 0) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    RECT rib{0, 0, rc.right, kTabsH + kRibbonH};
    InvalidateRect(hwnd, &rib, FALSE);
    RECT st{0, rc.bottom - kStatusH, rc.right, rc.bottom};
    InvalidateRect(hwnd, &st, FALSE);
}

static void setPage(HWND hwnd, int page) {
    g_page = page;
    bool browser = page == 1;
    int cmd = browser ? SW_SHOW : SW_HIDE;
    ShowWindow(g_tree, cmd);
    ShowWindow(g_searchBox, cmd);
    for (HWND b : g_sortBtn) if (b) ShowWindow(b, cmd);
    if (!browser) {
        if (g_glWnd) ShowWindow(g_glWnd, SW_HIDE);
        ShowWindow(g_textBox, SW_HIDE);
        showViewerControls(false);
    } else {
        if (g_viewActive) {
            showViewerControls(true);
            if (g_glOk && g_glWnd) ShowWindow(g_glWnd, SW_SHOW);
        }
        if (g_textActive) ShowWindow(g_textBox, SW_SHOW);
    }
    layout(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void setFilterAndShow(HWND hwnd, const char* filter) {
    g_filter = filter;
    if (!g_all.empty()) rebuildTree();
    if (tabHasGame()) setPage(hwnd, 1);
    else invalidateChrome(hwnd);
}

static void openGameProfile(HWND hwnd, const gt::GameProfile* p);
static void openRecent(HWND hwnd, size_t i);

static void showFileMenu(HWND hwnd, POINT at) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, UI_NEW_TAB, L"New tab\tCtrl+T");
    AppendMenuW(menu, MF_STRING, ID_FILE_GAME, L"Open game...\tCtrl+O");
    AppendMenuW(menu, MF_STRING, ID_FILE_OPEN, L"Open another folder of this game in this tab...");
    AppendMenuW(menu, MF_STRING, UI_CLOSE_TAB, L"Close tab\tCtrl+W");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_FILE_EXPORT_SELECTED, L"Export selected (converted)...\tCtrl+E");
    AppendMenuW(menu, MF_STRING, ID_FILE_CONVERT, L"Export everything shown (converted)...");
    AppendMenuW(menu, MF_STRING, ID_FILE_EXTRACT_SELECTED, L"Save selected original file(s)...\tCtrl+Shift+E");
    AppendMenuW(menu, MF_STRING, ID_FILE_EXTRACT_ALL, L"Save every original file shown...");
    AppendMenuW(menu, MF_STRING, ID_TOOLS_SHOW_SOURCE, L"Show file in Explorer\tCtrl+L");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, UI_START, L"Start page");
    AppendMenuW(menu, MF_STRING, ID_FILE_EXIT, L"Exit");
    g_menuLabels.clear();
    themeMenu(menu, false);
    ClientToScreen(hwnd, &at);
    int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, at.x, at.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    if (cmd) PostMessageW(hwnd, WM_COMMAND, (WPARAM)cmd, 0);
}

static void toggleCheck(HWND hwnd, HWND box, int id) {
    bool on = SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED;
    SendMessageW(box, BM_SETCHECK, on ? BST_UNCHECKED : BST_CHECKED, 0);
    SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)box);
}

// A click on the painted chrome. True when it was one.
static bool uiClick(HWND hwnd, POINT pt, bool middle = false) {
    int cmd = uiHitTest(pt);
    if (!cmd) return false;
    if (cmd >= UI_DOC_CLOSE_0 && cmd < UI_DOC_CLOSE_0 + 50) { closeTab(hwnd, cmd - UI_DOC_CLOSE_0); return true; }
    if (cmd >= UI_DOC_0 && cmd < UI_DOC_0 + 50) {
        if (middle) closeTab(hwnd, cmd - UI_DOC_0);
        else switchTab(hwnd, cmd - UI_DOC_0);
        return true;
    }
    if (middle) return false;
    if (cmd >= UI_GAME_0 && cmd < UI_GAME_0 + 50) {
        const auto& profiles = gt::gameProfiles();
        size_t i = (size_t)(cmd - UI_GAME_0);
        if (i < profiles.size()) openGameProfile(hwnd, &profiles[i]);
        return true;
    }
    if (cmd >= UI_RECENT_0 && cmd < UI_RECENT_0 + 8) { openRecent(hwnd, (size_t)(cmd - UI_RECENT_0)); return true; }
    if (cmd >= UI_TAB_0 && cmd < UI_TAB_0 + 5) {
        g_ribbonTab = cmd - UI_TAB_0;
        invalidateChrome(hwnd);
        return true;
    }
    if (cmd == UI_TAB_FILE) {
        RECT r{};
        for (const UiHit& h : g_hits) if (h.cmd == UI_TAB_FILE) r = h.r;
        showFileMenu(hwnd, POINT{r.left, r.bottom});
        return true;
    }
    PostMessageW(hwnd, WM_COMMAND, cmd, 0);
    return true;
}

// the shell's own commands, from the chrome, the menus or a key
static void chooseTyre(HWND hwnd);
static void chooseLivery(HWND hwnd);
static void choosePictures(HWND hwnd);
static bool uiCommand(HWND hwnd, int cmd) {
    switch (cmd) {
    case UI_NEW_TAB: newTab(hwnd); return true;
    case UI_CLOSE_TAB: closeTab(hwnd, g_active); return true;
    case UI_NEXT_TAB: switchTab(hwnd, (g_active + 1) % (int)g_tabs.size()); return true;
    case UI_PREV_TAB: switchTab(hwnd, (g_active + (int)g_tabs.size() - 1) % (int)g_tabs.size()); return true;
    case UI_START:
        setPage(hwnd, g_page == 0 && tabHasGame() ? 1 : 0);
        return true;
    case UI_THEME_TOGGLE: PostMessageW(hwnd, WM_COMMAND, g_dark ? ID_THEME_LIGHT : ID_THEME_DARK, 0); return true;
    case UI_RB_TEX: toggleCheck(hwnd, g_texCheck, IDC_TEXTURED); invalidateChrome(hwnd); return true;
    case UI_RB_VCOL: toggleCheck(hwnd, g_vcolCheck, IDC_VCOLORS); invalidateChrome(hwnd); return true;
    case UI_RB_HELPERS: toggleCheck(hwnd, g_helperCheck, IDC_HELPERS); invalidateChrome(hwnd); return true;
    case UI_RB_FMT_FBX: case UI_RB_FMT_GLB: case UI_RB_FMT_OBJ:
        if (g_busy) { setStatus("The model format changes when this export is done"); return true; }
        g_exportModelFmt = cmd == UI_RB_FMT_FBX ? "fbx" : cmd == UI_RB_FMT_GLB ? "glb" : "obj";
        setStatus(cmd == UI_RB_FMT_GLB ? "Batch export writes models as glTF (.glb), their textures inside"
                  : cmd == UI_RB_FMT_OBJ ? "Batch export writes models as OBJ + MTL, textures as PNG beside them"
                                         : "Batch export writes models as FBX, textures as PNG beside them");
        invalidateChrome(hwnd);
        return true;
    case UI_RB_BEST_LOD:
        gt::setExportBestLodOnly(!gt::exportBestLodOnly());
        setStatus(gt::exportBestLodOnly() ? "Exports write the highest detail level only (no lower LODs, helpers, damage)"
                                          : "Exports write every detail level");
        invalidateChrome(hwnd);
        return true;
    case UI_RB_STOP:
        if (g_busy && !g_indexing) { g_exportCancel = true; setStatus("Stopping the export ..."); }
        else setStatus("Nothing to stop");
        return true;
    case UI_RB_WIRE: setWire(g_wireMode + 1); invalidateChrome(hwnd); return true;
    case UI_RB_PARTS: {
        if (!g_viewActive) { setStatus("Parts: open a model first"); return true; }
        POINT sp{ (g_viewRect.left + g_viewRect.right) / 2 - 120, g_viewRect.top + 12 };
        ClientToScreen(hwnd, &sp);
        partsMenu(hwnd, sp);
        invalidateChrome(hwnd);
        return true;
    }
    case UI_RB_PAINT: choosePaint(hwnd, false); invalidateChrome(hwnd); return true;
    case UI_RB_PAINT_GAME: choosePaint(hwnd, true); invalidateChrome(hwnd); return true;
    case UI_RB_TYRE: chooseTyre(hwnd); invalidateChrome(hwnd); return true;
    case UI_RB_LIVERY: chooseLivery(hwnd); invalidateChrome(hwnd); return true;
    case UI_RB_PICTURES: choosePictures(hwnd); invalidateChrome(hwnd); return true;
    case UI_RB_CHANNEL: texNextChannel(); invalidateChrome(hwnd); return true;
    case UI_RB_ZOOM_FIT: texSetZoom(0); invalidateChrome(hwnd); return true;
    case UI_RB_ZOOM_1: texSetZoom(1); invalidateChrome(hwnd); return true;
    case UI_RB_DARK: PostMessageW(hwnd, WM_COMMAND, ID_THEME_DARK, 0); return true;
    case UI_RB_LIGHT: PostMessageW(hwnd, WM_COMMAND, ID_THEME_LIGHT, 0); return true;
    case UI_RB_ALL_TEXTURES:
        g_filter = "texture";
        if (!g_all.empty()) rebuildTree();
        PostMessageW(hwnd, WM_COMMAND, ID_FILE_CONVERT, 0);
        return true;
    case UI_RB_ALL_MODELS:
        g_filter = "model";
        if (!g_all.empty()) rebuildTree();
        PostMessageW(hwnd, WM_COMMAND, ID_FILE_CONVERT, 0);
        return true;
    case UI_RB_CONTROLS:
        MessageBoxW(hwnd,
                    L"Tabs\n\n"
                    L"  Ctrl+T\t\tnew tab (Start page)\n"
                    L"  Ctrl+W\t\tclose the tab\n"
                    L"  Ctrl+Tab\tnext tab (Ctrl+Shift+Tab: back)\n"
                    L"  middle click\tclose a tab\n\n"
                    L"3D viewer\n\n"
                    L"  Left drag\tturn the model\n"
                    L"  Right / middle drag\tslide the view\n"
                    L"  Ctrl + left drag\tmove the model itself\n"
                    L"  Wheel\t\tzoom\n"
                    L"  Right click\tthe parts: show, hide (Ctrl: that part alone)\n"
                    L"  W\t\twireframe: over the model, alone, off\n"
                    L"  P\t\tthe parts list\n\n"
                    L"Whole tracks\n\n"
                    L"  G\t\tstand on the road (again: another spot)\n"
                    L"  Right drag\tlook around; with W A S D fly,\n"
                    L"\t\tE / Q up and down, Shift faster\n"
                    L"  F\t\tthe whole track again\n\n"
                    L"Texture view\n\n"
                    L"  Wheel / drag\tzoom at the pointer / slide\n"
                    L"  C\t\tchannel: red, green, blue, alpha, no alpha\n"
                    L"  F / 1\t\tfit the pane / actual size\n\n"
                    L"Asset tree\n\n"
                    L"  Double-click\texport the asset (converted)\n"
                    L"  Ctrl / Shift + click\tpick several\n"
                    L"  Right-click\texport a folder, save original files\n\n"
                    L"Ctrl+O open game, Ctrl+E export, Ctrl+Shift+E original file,\n"
                    L"Ctrl+L show the file in Explorer.",
                    L"Controls and keys", MB_ICONINFORMATION);
        return true;
    }
    return false;
}

static void uiMouseMove(HWND hwnd, POINT pt) {
    if (!g_trackingLeave) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd, 0};
        g_trackingLeave = TrackMouseEvent(&t) != 0;
    }
    int hot = uiHitTest(pt);
    if (hot != g_hot) {
        g_hot = hot;
        invalidateChrome(hwnd);
    }
}
