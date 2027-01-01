// ---------------------------------------------------------------- animations
//
// A model's animations, its own or those of the files beside it, played in
// the viewer: Play / Pause, which one, where in it, Loop. A file that holds
// only an animation opens with the model it moves. Included from
// main_win32.cpp after the media player.

static const UINT_PTR IDT_ANIM = 47;
static HWND g_animPlay = nullptr, g_animPick = nullptr, g_animSeek = nullptr, g_animTime = nullptr, g_animLoop = nullptr;
static bool g_animActive = false, g_animPlaying = false;
static gt::Model g_animBind;                 // the model at rest
static gt::Animation g_anim;                 // the one playing
struct AnimChoice { std::string path; gt::AnimClip clip; };
static std::vector<AnimChoice> g_animList;
static std::string g_animFile;               // the file g_anim came from
static int g_animSel = 0;
static float g_animAt = 0;
static DWORD g_animLast = 0;
static std::string g_lastModel;              // the last model looked at: an animation opened next is tried on it

static void redrawViewer();
static void layout(HWND hwnd);

static void animClose() {
    KillTimer(g_main, IDT_ANIM);
    const bool was = g_animActive;
    g_animActive = g_animPlaying = false;
    g_animBind = gt::Model();
    g_anim = gt::Animation();
    g_animList.clear();
    g_animFile.clear();
    for (HWND h : { g_animPlay, g_animPick, g_animSeek, g_animTime, g_animLoop }) if (h) ShowWindow(h, SW_HIDE);
    if (was && g_main) layout(g_main);
}

static void animLayout() {
    if (!g_animPlay) return;
    int x = g_viewRect.left, y = g_viewRect.bottom + 4, h = 22, w = g_viewRect.right - g_viewRect.left;
    int pick = std::min(260, std::max(110, w / 3));
    MoveWindow(g_animPlay, x, y, 60, h, TRUE); x += 64;
    MoveWindow(g_animPick, x, y, pick, 400, TRUE); x += pick + 6;
    int seek = std::max(40, (int)g_viewRect.right - x - 104 - 58);
    MoveWindow(g_animSeek, x, y, seek, h, TRUE); x += seek + 6;
    MoveWindow(g_animTime, x, y + 4, 96, 16, TRUE); x += 100;
    MoveWindow(g_animLoop, x, y, 56, h, TRUE);
}

static void animShowTime() {
    if (g_animSel >= (int)g_animList.size()) return;
    const gt::AnimClip& c = g_animList[g_animSel].clip;
    const float len = std::max(c.end - c.start, 1e-4f);
    wchar_t t[48], old[48];
    swprintf(t, 48, L"%.1f / %.1f s", g_animAt, len);
    GetWindowTextW(g_animTime, old, 48);
    if (wcscmp(t, old)) SetWindowTextW(g_animTime, t);
    SendMessageW(g_animSeek, TBM_SETPOS, TRUE, (LPARAM)(g_animAt / len * 1000));
    SetWindowTextW(g_animPlay, g_animPlaying ? L"Pause" : L"Play");
}

static void animPose() {
    if (!g_animActive || !g_viewActive || g_animSel >= (int)g_animList.size()) return;
    gt::poseModel(g_animBind, g_anim, g_animList[g_animSel].clip.start + g_animAt, g_viewModel);
    g_glListsDirty = true;
    // what runs or flies away is followed
    double mid[3] = { 0, 0, 0 };
    size_t n = 0;
    for (const gt::Mesh& m : g_viewModel.meshes)
        for (size_t i = 0; i + 2 < m.positions.size(); i += 3 * (1 + m.positions.size() / 6000), ++n)
            for (int k = 0; k < 3; ++k) mid[k] += m.positions[i + k];
    if (n && !g_viewModel.scene) {
        double d = 0;
        for (int k = 0; k < 3; ++k) { mid[k] = mid[k] / n - g_view.centre[k]; d += mid[k] * mid[k]; }
        d = std::sqrt(d);
        const double loose = g_view.radius * 0.35;
        if (d > loose && std::isfinite(d)) for (int k = 0; k < 3; ++k) g_view.centre[k] += (float)(mid[k] * (d - loose) / d);
    }
    redrawViewer();
    animShowTime();
}

static void animRun(bool on) {
    g_animPlaying = on;
    g_animLast = GetTickCount();
    if (on) SetTimer(g_main, IDT_ANIM, 30, nullptr);
    else KillTimer(g_main, IDT_ANIM);
    animShowTime();
}

static void animTick() {
    if (!g_animActive || !g_animPlaying) { KillTimer(g_main, IDT_ANIM); return; }
    const DWORD now = GetTickCount();
    g_animAt += std::min(0.25f, (now - g_animLast) / 1000.0f);
    g_animLast = now;
    const gt::AnimClip& c = g_animList[g_animSel].clip;
    const float len = std::max(c.end - c.start, 1e-4f);
    if (g_animAt >= len) {
        if (SendMessageW(g_animLoop, BM_GETCHECK, 0, 0) == BST_CHECKED) g_animAt = std::fmod(g_animAt, len);
        else { g_animAt = len; animRun(false); }
    }
    animPose();
}

static bool animLoadFile(const std::string& path, gt::Animation& a) {
    const int i = findAssetExact(path);
    Bytes b;
    return i >= 0 && readAsset(g_all[i], b) && gt::loadAnyAnimation(b.data(), b.size(), a, nullptr);
}

static void animSelect(int k) {
    if (k < 0 || k >= (int)g_animList.size()) return;
    if (g_animList[k].path != g_animFile) {
        gt::Animation a;
        if (!animLoadFile(g_animList[k].path, a)) { setStatus("That animation could not be read"); return; }
        g_anim = std::move(a);
        g_animFile = g_animList[k].path;
    }
    g_animSel = k;
    g_animAt = 0;
    SendMessageW(g_animPick, CB_SETCURSEL, k, 0);
    animPose();
}

static std::vector<std::string> allPaths() {
    std::vector<std::string> p;
    p.reserve(g_all.size());
    for (const Entry& e : g_all) p.push_back(e.path);
    return p;
}

// The model in the view has just been opened: what can be played on it.
// `first`: an animation file to start with (opened from the tree)
static void animOffer(const std::string& model, const std::string& first) {
    if (!g_viewActive || g_viewModel.nodes.empty()) return;
    g_lastModel = model;
    std::vector<std::string> files;
    if (!first.empty()) files.push_back(first);
    if (first != model) files.push_back(model);
    if (gt::lowerAscii(gt::extensionOf(model)) == "bdae")
        for (const std::string& p : gt::animationPartners(model, allPaths())) if (p != first) files.push_back(p);
    const DWORD from = GetTickCount();
    std::vector<AnimChoice> list;
    gt::Animation start;
    for (const std::string& f : files) {
        if (GetTickCount() - from > 2500 && !list.empty()) break;
        gt::Animation a;
        if (!animLoadFile(f, a) || !gt::animationMoves(a) || !gt::animationFit(g_viewModel, a)) continue;
        for (const gt::AnimClip& c : a.clips) if (c.end > c.start) list.push_back({ f, c });
        if (list.empty()) continue;
        if (g_animFile.empty()) { g_animFile = f; start = std::move(a); }
    }
    if (list.empty()) { g_animFile.clear(); return; }
    g_animList = std::move(list);
    g_anim = std::move(start);
    g_animBind = g_viewModel;
    g_animActive = true;
    SendMessageW(g_animPick, CB_RESETCONTENT, 0, 0);
    bool many = false;
    for (const AnimChoice& c : g_animList) many |= c.path != g_animList[0].path;
    for (const AnimChoice& c : g_animList)
        SendMessageW(g_animPick, CB_ADDSTRING, 0, (LPARAM)widen((many ? gt::stripExtension(gt::baseName(c.path)) + ": " : std::string()) + c.clip.name).c_str());
    SendMessageW(g_animPick, CB_SETDROPPEDWIDTH, 420, 0);
    for (HWND h : { g_animPlay, g_animPick, g_animSeek, g_animTime, g_animLoop }) ShowWindow(h, SW_SHOW);
    layout(g_main);
    animSelect(0);
    // opened as an animation: it plays at once; a model waits for Play (or the space bar)
    animRun(!first.empty());
    g_previewText += "\r\n" + std::to_string(g_animList.size()) + " animation(s): Play (or the space bar) under the view. A .glb takes the chosen file's animations along.";
}

// a file with an animation and no model: the model it moves
static std::string animFindModel(const Entry& e, const gt::Animation& a) {
    std::vector<std::string> tries;
    std::set<std::string> in = { e.path };
    auto add = [&](const std::string& p) { if (!p.empty() && in.insert(p).second) tries.push_back(p); };
    add(g_lastModel);
    const std::string ext = gt::lowerAscii(gt::extensionOf(e.path));
    if (ext == "bdae") {
        const std::vector<std::string> all = allPaths();
        for (const std::string& p : gt::animationPartners(e.path, all)) add(p);
        const std::string dir = e.path.substr(0, e.path.size() - gt::baseName(e.path).size());
        for (const std::string& p : all)
            if (tries.size() < 80 && p.compare(0, dir.size(), dir) == 0 && p.find('/', dir.size()) == std::string::npos && gt::lowerAscii(gt::extensionOf(p)) == "bdae") add(p);
    }
    const DWORD from = GetTickCount();
    std::string best;
    size_t fit = 0;
    for (const std::string& p : tries) {
        if (GetTickCount() - from > 4000) break;
        const int i = findAssetExact(p);
        Bytes b;
        if (i < 0 || !readAsset(g_all[i], b)) continue;
        gt::Model m = loadModelAsset(g_all[i], b, false);
        if (!m.valid) continue;
        const size_t f = gt::animationFit(m, a);
        if (f > fit) { fit = f; best = p; }
    }
    return best;
}

// true when `e` was an animation and is shown (with a model, or as a list)
static bool animOpen(const Entry& e, const Bytes& data) {
    gt::Animation a;
    std::vector<std::string> report;
    const bool jet = gt::isJetAnimation(data.data(), data.size());
    if (!gt::loadAnyAnimation(data.data(), data.size(), a, &report)) {
        if (!jet) return false;
        std::string t;
        for (const std::string& r : report) t += r + "\r\n";
        setTextView(t);
        return true;
    }
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    const std::string model = animFindModel(e, a);
    const int i = model.empty() ? -1 : findAssetExact(model);
    Bytes b;
    gt::Model m;
    if (i >= 0 && readAsset(g_all[i], b)) m = loadModelAsset(g_all[i], b, false);
    SetCursor(old);
    char s[200];
    snprintf(s, sizeof(s), "\r\nAnimation: %zu track(s), %zu clip(s), %.1f seconds", a.tracks.size(), a.clips.size(), a.length);
    g_previewText += s;
    for (const std::string& r : report) g_previewText += "\r\n" + r;
    if (m.valid) {
        g_previewText += "\r\nShown on " + model;
        g_viewPath = model;
        openViewer(std::move(m));
        animOffer(model, e.path);
        if (g_animActive) return true;
        g_previewText += "\r\nIt holds one pose: nothing moves in it";
        return true;
    }
    std::string t = "The model this animation moves was not found near it. Open the model first and then this file: it plays on the last model looked at.\r\n\r\nClips:\r\n";
    for (const gt::AnimClip& c : a.clips) { snprintf(s, sizeof(s), "  %8.2f - %.2f s  ", c.start, c.end); t += s + c.name + "\r\n"; }
    t += "\r\nMoves:\r\n";
    std::set<std::string> seen;
    for (const gt::AnimTrack& k : a.tracks) if (seen.insert(k.node).second) t += "  " + k.node + "\r\n";
    setTextView(t);
    return true;
}

static void animCreateWindows(HWND parent) {
    g_animPlay = CreateWindowExW(0, L"BUTTON", L"Play", WS_CHILD | BS_PUSHBUTTON, 0, 0, 60, 22, parent, (HMENU)(INT_PTR)IDC_ANIM_PLAY, g_inst, nullptr);
    g_animPick = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VSCROLL | CBS_DROPDOWNLIST, 0, 0, 200, 400, parent, (HMENU)(INT_PTR)IDC_ANIM_PICK, g_inst, nullptr);
    g_animSeek = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | TBS_HORZ | TBS_NOTICKS | TBS_BOTH, 0, 0, 200, 22, parent, (HMENU)(INT_PTR)IDC_ANIM_SEEK, g_inst, nullptr);
    SendMessageW(g_animSeek, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    g_animTime = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_LEFTNOWORDWRAP, 0, 0, 96, 16, parent, (HMENU)(INT_PTR)IDC_ANIM_TIME, g_inst, nullptr);
    g_animLoop = CreateWindowExW(0, L"BUTTON", L"Loop", WS_CHILD | BS_AUTOCHECKBOX, 0, 0, 56, 22, parent, (HMENU)(INT_PTR)IDC_ANIM_LOOP, g_inst, nullptr);
    SendMessageW(g_animLoop, BM_SETCHECK, BST_CHECKED, 0);
    for (HWND h : { g_animPlay, g_animPick, g_animTime, g_animLoop }) SendMessageW(h, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
}

static bool animCommand(WPARAM wp) {
    if (LOWORD(wp) == IDC_ANIM_PLAY) {
        if (!g_animActive) return true;
        const gt::AnimClip& c = g_animList[g_animSel].clip;
        if (!g_animPlaying && g_animAt >= c.end - c.start) g_animAt = 0;
        animRun(!g_animPlaying);
        SetFocus(g_main);
        return true;
    }
    if (LOWORD(wp) == IDC_ANIM_PICK) {
        if (HIWORD(wp) == CBN_SELCHANGE && g_animActive) { animSelect((int)SendMessageW(g_animPick, CB_GETCURSEL, 0, 0)); animRun(true); }
        return true;
    }
    return LOWORD(wp) == IDC_ANIM_LOOP;
}

static bool animScroll(HWND bar) {
    if (!bar || bar != g_animSeek || !g_animActive) return bar && bar == g_animSeek;
    const gt::AnimClip& c = g_animList[g_animSel].clip;
    g_animAt = (c.end - c.start) * SendMessageW(g_animSeek, TBM_GETPOS, 0, 0) / 1000.0f;
    animRun(false);
    animPose();
    return true;
}
