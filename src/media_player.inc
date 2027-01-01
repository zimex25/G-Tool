// ---------------------------------------------------------------- media
//
// The built-in player for the games' movies (.mov / .m4v / .mp4: H.264 and
// AAC) and sounds (.wav, .mp3 ...). Windows' own Media Foundation does the
// decoding through MFPlay, loaded at run time so G Tool still starts on a
// Windows without it (an N edition without the Media Feature Pack): the
// pane then says so and "Original file" saves the movie for another player.
//
// Included from main_win32.cpp after the preview helpers.

#include <mfplay.h>

static const UINT_PTR IDT_MEDIA = 43;

static HWND g_mediaWnd = nullptr;            // the picture (or the sound's card)
static HWND g_mediaPlay = nullptr, g_mediaStop = nullptr, g_mediaSeek = nullptr,
            g_mediaTime = nullptr, g_mediaLoop = nullptr;
static IMFPMediaPlayer* g_mp = nullptr;
static bool g_mediaActive = false;
static bool g_mediaHasVideo = false;
static bool g_mediaSeeking = false;
static bool g_mediaWasPlaying = false;      // to tell the end of the movie from Stop
static std::wstring g_mediaFile;            // the temporary copy being played
static std::string g_mediaName;
static std::string g_mediaError;

typedef HRESULT(WINAPI* MFPCreateFn)(LPCWSTR, BOOL, MFP_CREATION_OPTIONS, IMFPMediaPlayerCallback*, HWND,
                                     IMFPMediaPlayer**);

static MFPCreateFn mfpCreate() {
    static MFPCreateFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE m = LoadLibraryW(L"mfplay.dll");
        if (m) fn = (MFPCreateFn)(void*)GetProcAddress(m, "MFPCreateMediaPlayer");
    }
    return fn;
}

bool isMediaPath(const std::string& path) {
    std::string e = gt::lowerAscii(gt::extensionOf(path));
    return e == "mov" || e == "m4v" || e == "mp4" || e == "3gp" || e == "wav" || e == "mp3" ||
           e == "m4a" || e == "aac" || e == "wma" || e == "wmv" || e == "avi";
}

static bool isMovieExt(const std::string& path) {
    std::string e = gt::lowerAscii(gt::extensionOf(path));
    return e == "mov" || e == "m4v" || e == "mp4" || e == "3gp" || e == "wmv" || e == "avi";
}

static LONGLONG mediaQuery(bool duration) {
    if (!g_mp) return 0;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    HRESULT hr = duration ? g_mp->GetDuration(MFP_POSITIONTYPE_100NS, &pv)
                          : g_mp->GetPosition(MFP_POSITIONTYPE_100NS, &pv);
    LONGLONG v = 0;
    if (SUCCEEDED(hr) && (pv.vt == VT_I8 || pv.vt == VT_UI8)) v = pv.hVal.QuadPart;
    PropVariantClear(&pv);
    return v;
}

static std::wstring mediaClock(LONGLONG t) {
    long s = (long)(t / 10000000);
    wchar_t b[32];
    if (s >= 3600) swprintf(b, 32, L"%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
    else swprintf(b, 32, L"%ld:%02ld", s / 60, s % 60);
    return b;
}

static MFP_MEDIAPLAYER_STATE mediaState() {
    MFP_MEDIAPLAYER_STATE st = MFP_MEDIAPLAYER_STATE_EMPTY;
    if (g_mp) g_mp->GetState(&st);
    return st;
}

static void mediaUpdateControls() {
    if (!g_mediaActive) return;
    MFP_MEDIAPLAYER_STATE st = mediaState();
    SetWindowTextW(g_mediaPlay, st == MFP_MEDIAPLAYER_STATE_PLAYING ? L"Pause" : L"Play");
    // (once a clip has ended Media Foundation may report no length: the last one known)
    static LONGLONG lastDur = 0;
    static std::string lastName;
    if (lastName != g_mediaName) { lastName = g_mediaName; lastDur = 0; }
    LONGLONG dur = mediaQuery(true), pos = mediaQuery(false);
    if (dur > 0) lastDur = dur; else dur = lastDur;
    if (dur > 0 && pos > dur) pos = dur;
    if (dur > 0 && pos >= dur - 2000000 && st == MFP_MEDIAPLAYER_STATE_STOPPED) pos = 0;
    static MFP_MEDIAPLAYER_STATE lastSt = MFP_MEDIAPLAYER_STATE_EMPTY;
    if (st != lastSt && !g_mediaHasVideo) InvalidateRect(g_mediaWnd, nullptr, FALSE);   // the badge
    lastSt = st;
    if (!g_mediaSeeking) SendMessageW(g_mediaSeek, TBM_SETPOS, TRUE, dur > 0 ? (LPARAM)(pos * 1000 / dur) : 0);
    std::wstring t = mediaClock(pos) + L" / " + mediaClock(dur);
    wchar_t old[64];
    GetWindowTextW(g_mediaTime, old, 64);
    if (t != old) SetWindowTextW(g_mediaTime, t.c_str());
}

static void mediaShowControls(bool show) {
    int cmd = show ? SW_SHOW : SW_HIDE;
    for (HWND h : { g_mediaWnd, g_mediaPlay, g_mediaStop, g_mediaSeek, g_mediaTime, g_mediaLoop })
        if (h) ShowWindow(h, cmd);
}

static void mediaClose() {
    if (!g_mediaActive && !g_mp) return;
    KillTimer(g_main, IDT_MEDIA);
    if (g_mp) {
        g_mp->Stop();
        g_mp->Shutdown();
        g_mp->Release();
        g_mp = nullptr;
    }
    mediaShowControls(false);
    g_mediaActive = false;
    g_mediaHasVideo = false;
    g_mediaError.clear();
    if (!g_mediaFile.empty()) {
        DeleteFileW(g_mediaFile.c_str());
        g_mediaFile.clear();
    }
}

static void mediaLayout() {
    if (!g_mediaWnd) return;
    RECT v = g_viewRect;
    MoveWindow(g_mediaWnd, v.left, v.top, v.right - v.left, v.bottom - v.top, TRUE);
    int x = g_viewBarRect.left + 8, y = g_viewBarRect.top + 2, h = 22;
    MoveWindow(g_mediaPlay, x, y, g_mediaError.empty() ? 64 : 110, h, TRUE);  x += 68;
    MoveWindow(g_mediaStop, x, y, 56, h, TRUE);  x += 62;
    int timeW = 96, loopW = 60;
    int seekW = std::max(60, (int)(g_viewBarRect.right - 12 - x - timeW - loopW - 12));
    MoveWindow(g_mediaSeek, x, y, seekW, h, TRUE); x += seekW + 6;
    MoveWindow(g_mediaTime, x, y + 4, timeW, 16, TRUE); x += timeW + 4;
    MoveWindow(g_mediaLoop, x, y, loopW, h, TRUE);
    if (g_mp && g_mediaHasVideo) g_mp->UpdateVideo();
}

static LRESULT CALLBACK mediaWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (g_mp && g_mediaHasVideo) {
            // the video renderer paints the picture; the bars round it are ours
            HBRUSH b = CreateSolidBrush(RGB(0, 0, 0));
            FillRect(dc, &rc, b);
            DeleteObject(b);
            g_mp->UpdateVideo();
        } else {
            const Palette& p = pal();
            HBRUSH b = CreateSolidBrush(g_dark ? RGB(24, 24, 26) : RGB(236, 236, 238));
            FillRect(dc, &rc, b);
            DeleteObject(b);
            SetBkMode(dc, TRANSPARENT);
            HFONT big = CreateFontW(-34, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                    CLEARTYPE_QUALITY, 0, L"Segoe UI");
            HFONT small = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                      CLEARTYPE_QUALITY, 0, L"Segoe UI");
            HFONT old = (HFONT)SelectObject(dc, big);
            RECT t = rc;
            t.bottom = (rc.top + rc.bottom) / 2;
            SetTextColor(dc, g_dark ? RGB(240, 176, 64) : RGB(190, 120, 20));
            std::wstring head = !g_mediaError.empty() ? L"Cannot play here"
                              : isMovieExt(g_mediaName) ? L"Movie" : L"Sound";
            // a round play badge above the word, drawn (no font has it everywhere)
            if (g_mediaError.empty()) {
                int cx = (rc.left + rc.right) / 2, cy = (rc.top + rc.bottom) / 2 - 92, R = 34;
                HBRUSH badge = CreateSolidBrush(g_dark ? RGB(240, 176, 64) : RGB(226, 120, 20));
                HPEN np = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
                HBRUSH ob = (HBRUSH)SelectObject(dc, badge);
                Ellipse(dc, cx - R, cy - R, cx + R, cy + R);
                HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
                SelectObject(dc, white);
                if (g_mp && mediaState() == MFP_MEDIAPLAYER_STATE_PLAYING) {
                    Rectangle(dc, cx - 12, cy - 14, cx - 3, cy + 14);
                    Rectangle(dc, cx + 3, cy - 14, cx + 12, cy + 14);
                } else {
                    POINT tri[3] = { { cx - 9, cy - 15 }, { cx - 9, cy + 15 }, { cx + 15, cy } };
                    Polygon(dc, tri, 3);
                }
                SelectObject(dc, ob);
                SelectObject(dc, np);
                DeleteObject(badge);
                DeleteObject(white);
            }
            DrawTextW(dc, head.c_str(), -1, &t, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
            SelectObject(dc, small);
            t = rc;
            t.top = (rc.top + rc.bottom) / 2 + 10;
            t.left += 20;
            t.right -= 20;
            SetTextColor(dc, p.text);
            std::string subText = g_mediaError.empty() ? gt::baseName(g_mediaName) : g_mediaError;
            if (g_mediaError.empty() && g_mp && isMovieExt(g_mediaName))
                subText += "\n\nThe picture cannot be shown: this Windows has no decoder for its video "
                           "(H.264). The sound plays; \"Original file\" saves the movie for another player.";
            std::wstring sub = widen(subText);
            DrawTextW(dc, sub.c_str(), -1, &t, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, old);
            DeleteObject(big);
            DeleteObject(small);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        // a click on the picture plays / pauses, like any player
        if (g_mp) {
            if (mediaState() == MFP_MEDIAPLAYER_STATE_PLAYING) { g_mediaWasPlaying = false; g_mp->Pause(); }
            else g_mp->Play();
            mediaUpdateControls();
        }
        return 0;
    case WM_SIZE:
        if (g_mp && g_mediaHasVideo) g_mp->UpdateVideo();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void mediaCreateWindows(HWND parent) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = mediaWndProc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursor(nullptr, IDC_HAND);
    wc.lpszClassName = L"GToolMedia";
    RegisterClassW(&wc);
    g_mediaWnd = CreateWindowExW(0, L"GToolMedia", L"", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                 0, 0, 10, 10, parent, nullptr, g_inst, nullptr);
    HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    g_mediaPlay = CreateWindowExW(0, L"BUTTON", L"Play", WS_CHILD | BS_PUSHBUTTON, 0, 0, 64, 22, parent,
                                  (HMENU)(INT_PTR)IDC_MEDIA_PLAY, g_inst, nullptr);
    g_mediaStop = CreateWindowExW(0, L"BUTTON", L"Stop", WS_CHILD | BS_PUSHBUTTON, 0, 0, 56, 22, parent,
                                  (HMENU)(INT_PTR)IDC_MEDIA_STOP, g_inst, nullptr);
    g_mediaSeek = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS | TBS_BOTH,
                                  0, 0, 200, 22, parent, (HMENU)(INT_PTR)IDC_MEDIA_SEEK, g_inst, nullptr);
    SendMessageW(g_mediaSeek, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    SendMessageW(g_mediaSeek, TBM_SETPAGESIZE, 0, 50);
    g_mediaTime = CreateWindowExW(0, L"STATIC", L"0:00 / 0:00", WS_CHILD | SS_LEFTNOWORDWRAP, 0, 0, 96, 16,
                                  parent, (HMENU)(INT_PTR)IDC_MEDIA_TIME, g_inst, nullptr);
    g_mediaLoop = CreateWindowExW(0, L"BUTTON", L"Loop", WS_CHILD | BS_AUTOCHECKBOX, 0, 0, 60, 22, parent,
                                  (HMENU)(INT_PTR)IDC_MEDIA_LOOP, g_inst, nullptr);
    for (HWND h : { g_mediaPlay, g_mediaStop, g_mediaTime, g_mediaLoop }) SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
}

// The built-in player cannot take this file: the Play button becomes "Open
// in player", which gives the temporary copy to the program Windows uses
static void mediaFallback() {
    SetWindowTextW(g_mediaPlay, L"Open in player");
    MoveWindow(g_mediaPlay, g_viewBarRect.left + 8, g_viewBarRect.top + 2, 110, 22, TRUE);
    for (HWND h : { g_mediaStop, g_mediaSeek, g_mediaTime, g_mediaLoop }) ShowWindow(h, SW_HIDE);
    InvalidateRect(g_mediaWnd, nullptr, FALSE);
}

// The asset's bytes go to a temporary file (Media Foundation reads files,
// not memory) which is removed when the player closes.
static void mediaOpen(const Entry& e, const Bytes& data) {
    mediaClose();
    if (!g_mediaWnd) return;
    g_mediaName = e.path;
    g_mediaActive = true;
    mediaLayout();
    mediaShowControls(true);
    SendMessageW(g_mediaSeek, TBM_SETPOS, TRUE, 0);
    SetWindowTextW(g_mediaTime, L"0:00 / 0:00");

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"GTool";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring file = dir + L"\\" + std::to_wstring(GetCurrentProcessId()) + L"_" + widen(gt::baseName(e.path));
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY, nullptr);
    bool written = false;
    if (h != INVALID_HANDLE_VALUE) {
        size_t off = 0;
        written = true;
        while (off < data.size()) {
            DWORD chunk = (DWORD)std::min<size_t>(data.size() - off, 16u << 20), done = 0;
            if (!WriteFile(h, data.data() + off, chunk, &done, nullptr) || !done) { written = false; break; }
            off += done;
        }
        CloseHandle(h);
    }
    if (!written) {
        DeleteFileW(file.c_str());
        g_mediaError = "The movie could not be written to the temporary folder.";
        InvalidateRect(g_mediaWnd, nullptr, FALSE);
        return;
    }
    g_mediaFile = file;
    MFPCreateFn create = mfpCreate();
    if (!create) {
        g_mediaError = "Windows' Media Foundation (mfplay.dll) is not installed - on an N edition of Windows, "
                       "add the Media Feature Pack. \"Open in player\" hands the file to the program Windows plays it with.";
        mediaFallback();
        return;
    }
    HRESULT hr = create(file.c_str(), FALSE, MFP_OPTION_NONE, nullptr, g_mediaWnd, &g_mp);
    if (FAILED(hr) || !g_mp) {
        if (g_mp) { g_mp->Shutdown(); g_mp->Release(); g_mp = nullptr; }
        char b[400];
        snprintf(b, sizeof(b),
                 "Media Foundation could not open this file (error 0x%08lX) - its codec may be missing. "
                 "\"Open in player\" hands it to the program Windows plays such files with.", (unsigned long)hr);
        g_mediaError = b;
        mediaFallback();
        return;
    }
    IMFPMediaItem* item = nullptr;
    if (SUCCEEDED(g_mp->GetMediaItem(&item)) && item) {
        BOOL has = FALSE, sel = FALSE;
        if (SUCCEEDED(item->HasVideo(&has, &sel))) g_mediaHasVideo = has && sel;
        item->Release();
    }
    g_mp->SetAspectRatioMode(MFVideoARMode_PreservePicture);
    InvalidateRect(g_mediaWnd, nullptr, TRUE);
    g_mp->Play();
    SetTimer(g_main, IDT_MEDIA, 200, nullptr);
    mediaUpdateControls();
}

static void mediaTick() {
    if (!g_mediaActive || !g_mp) return;
    MFP_MEDIAPLAYER_STATE st = mediaState();
    // MFPlay with no callback stops by itself at the end; Loop plays it again
    if (g_mediaWasPlaying && st == MFP_MEDIAPLAYER_STATE_STOPPED &&
        SendMessageW(g_mediaLoop, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        pv.vt = VT_I8;
        pv.hVal.QuadPart = 0;
        g_mp->SetPosition(MFP_POSITIONTYPE_100NS, &pv);
        g_mp->Play();
        st = MFP_MEDIAPLAYER_STATE_PLAYING;
    }
    g_mediaWasPlaying = st == MFP_MEDIAPLAYER_STATE_PLAYING;
    mediaUpdateControls();
}

static bool mediaCommand(int id) {
    if (!g_mediaActive) return false;
    switch (id) {
    case IDC_MEDIA_PLAY:
        if (!g_mp && !g_mediaFile.empty()) {
            ShellExecuteW(g_main, L"open", g_mediaFile.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return true;
        }
        if (g_mp) {
            if (mediaState() == MFP_MEDIAPLAYER_STATE_PLAYING) { g_mediaWasPlaying = false; g_mp->Pause(); }
            else g_mp->Play();
            mediaUpdateControls();
        }
        return true;
    case IDC_MEDIA_STOP:
        if (g_mp) {
            g_mediaWasPlaying = false;
            g_mp->Stop();
            PROPVARIANT pv;
            PropVariantInit(&pv);
            pv.vt = VT_I8;
            pv.hVal.QuadPart = 0;
            g_mp->SetPosition(MFP_POSITIONTYPE_100NS, &pv);
            mediaUpdateControls();
        }
        return true;
    case IDC_MEDIA_LOOP:
        return true;
    }
    return false;
}

static bool mediaScroll(HWND from, int code) {
    if (from != g_mediaSeek || !g_mp) return false;
    if (code == TB_THUMBTRACK) { g_mediaSeeking = true; return true; }
    g_mediaSeeking = false;
    LONGLONG dur = mediaQuery(true);
    if (dur <= 0) return true;
    LONGLONG at = dur * (LONGLONG)SendMessageW(g_mediaSeek, TBM_GETPOS, 0, 0) / 1000;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_I8;
    pv.hVal.QuadPart = at;
    g_mp->SetPosition(MFP_POSITIONTYPE_100NS, &pv);
    mediaUpdateControls();
    return true;
}
