#include "app.h"
#include "update.h"
#include <commdlg.h>
#include <shellapi.h>
#include <cmath>

bool g_settings;
static int g_page; static float g_scroll, g_to, g_max;
static std::function<void()> g_pending;
void Later(std::function<void()> f) { g_pending = std::move(f); PostMessageW(g_wnd, M_PENDING, 0, 0); }
void RunPending() { if (g_pending) { auto f = std::move(g_pending); g_pending = {}; f(); } }
void SettingsWheel(float d) { g_to = std::clamp(g_to - d, 0.f, g_max); Redraw(); }

// ---------- building blocks ----------
static bool dry = false;                    // first pass only measures, so a card can be drawn before what is on it
static float X, Y, WD, top_, bot_;  // content column and the visible strip
static int g_id;
static void Zone_(D2D1_RECT_F r, std::function<void()> f) {
    if (dry) return;
    r.top = std::max(r.top, top_); r.bottom = std::min(r.bottom, bot_);
    if (r.bottom > r.top) Add(r, H_ACT, g_id++, std::move(f));
}
// Switches and buttons outside Settings: clickable anywhere in the window. Ids 20-39 keep the search box open (see Down).
void OpenStrip(float h) { g_id = 20; dry = false; top_ = 0; bot_ = h; }
static void Changed() { SavePrefs(); ApplyTheme(); }
static void CardOf(const std::function<void()>& body) {
    float y = Y; dry = true; body(); float h = Y - y; dry = false; Y = y;
    Card(R(X, Y, WD, h)); body(); Y += 12;
}
static void Divider() { if (!dry) Fill(R(X + 16, Y - .5f, WD - 16, 1), T.line); }
static void Head(const wchar_t* t) { Text(t, R(X, Y, WD, 32), f20, T.text); Y += 44; }
float Seg(float right, float cy, std::vector<const wchar_t*> l, int sel, const wchar_t* key, std::function<void(int)> pick) {
    std::vector<float> ws; float w = 4; for (auto* s : l) { ws.push_back(TextW(s, f12) + 24); w += ws.back(); }
    float x = right - w; if (dry) return w;
    auto r = R(x, cy - 15, w, 30); Fill(r, T.hi, 8); x += 2;
    float sx = x, sw = ws[0]; for (int i = 0; i < sel && i < (int)ws.size(); i++) sx += ws[i];
    if (sel >= 0) sw = ws[sel];
    if (sel >= 0) { float ax = Ease(wstring(key) + L"x", sx - x) + x, aw = Ease(wstring(key) + L"w", sw); Fill(R(ax, cy - 13, aw, 26), Mix(T.panel, T.text, T.light ? .24f : .34f), 7); }
    for (size_t i = 0; i < l.size(); i++) { auto b = R(x, cy - 13, ws[i], 26); Text(l[i], b, f12, (int)i == sel || In(b) ? T.text : T.muted, 1); Zone_(b, [=] { pick((int)i); }); x += ws[i]; }
    return w;
}
float Switch(float right, float cy, bool on, const wchar_t* key, std::function<void()> flip) {
    if (dry) return 42;
    float t = Ease(key, on ? 1.f : 0.f); auto r = R(right - 42, cy - 12.5f, 42, 25);
    Fill(r, Mix(Mix(T.panel, T.text, .2f), T.green, t), 12.5f);
    rt->FillEllipse({{r.left + 12.5f + 17 * t, cy}, 10.5f, 10.5f}, B(0xFFFFFF)); Zone_(r, flip);
    return 42;
}
float Btn(float x, float cy, const wstring& s, std::function<void()> f, bool sel, int dot, int dotBg) {
    float w = TextW(s, f12) + 24 + (dot >= 0 ? 22 : 0); auto r = R(x, cy - 14, w, 28);
    if (!dry) {
        Fill(r, In(r) ? Mix(T.hi, T.text, .1f) : T.hi, 8); if (sel) Edge(r, T.acc, 8, 1, 1.5f);
        if (dot >= 0) { rt->FillEllipse({{x + 17, cy}, 7.5f, 7.5f}, B(dotBg)); rt->FillEllipse({{x + 17, cy}, 4.5f, 4.5f}, B(dot)); rt->DrawEllipse({{x + 17, cy}, 7.5f, 7.5f}, B(T.faint), .75f); }
        Text(s, {x + 12 + (dot >= 0 ? 20 : 0), r.top, r.right - 8, r.bottom}, f12, T.text); Zone_(r, f);
    }
    return w;
}
// Title and description on the left, a control on the right.
static void Row(const wchar_t* title, const wstring& desc, const std::function<float(float, float)>& control, bool first = false) {
    if (!first) Divider();
    bool d = dry; dry = true; float cw = control ? control(0, 0) : 0; dry = d;
    float tw = WD - 32 - (cw ? cw + 20 : 0), dh = WrapH(desc, tw), h = 14 + 18 + (dh ? dh + 3 : 0) + 13;
    if (!dry) {
        Text(title, R(X + 16, Y + 13, tw, 19), f13b, T.text);
        if (dh) Text(desc, R(X + 16, Y + 34, tw, 1000), fWrap, T.muted);
        if (control) control(X + WD - 16, Y + h / 2);
    }
    Y += h;
}
static void Toggle(const wchar_t* title, const wstring& desc, DWORD& v, bool first = false, std::function<void()> after = {}) {
    DWORD* p = &v;
    Row(title, desc, [=](float r, float cy) { return Switch(r, cy, *p, title, [=] { *p = !*p; SavePrefs(); if (after) after(); Redraw(); }); }, first);
}
static wstring Hex(UINT32 c) { wchar_t b[8]; swprintf(b, 8, L"#%06X", c); return b; }
static void PickColor(DWORD start, std::function<void(DWORD)> set) {
    Later([=] {
        static COLORREF custom[16]; auto sw = [](DWORD c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); };
        CHOOSECOLORW cc{sizeof cc}; cc.hwndOwner = g_wnd; cc.lpCustColors = custom; cc.rgbResult = sw(start); cc.Flags = CC_FULLOPEN | CC_RGBINIT | CC_ANYCOLOR;
        if (ChooseColorW(&cc)) set(GetRValue(cc.rgbResult) << 16 | GetGValue(cc.rgbResult) << 8 | GetBValue(cc.rgbResult));
    });
}
static void Swatches(const std::vector<DWORD>& l, DWORD cur, std::function<void(DWORD)> set) {
    float x = X + 16, cy = Y + 13; bool found = false;
    for (DWORD c : l) {
        if (x + 26 > X + WD - 16) { x = X + 16; cy += 34; }
        if (!dry) {
            D2D1_POINT_2F o{x + 13, cy}; rt->FillEllipse({o, 12, 12}, B(c)); rt->DrawEllipse({o, 12, 12}, B(T.faint), .75f);
            if (c == cur) { rt->DrawEllipse({o, 14.5f, 14.5f}, B(T.text), 1.75f); found = true; }
            Zone_(R(x, cy - 13, 26, 26), [=] { set(c); });
        }
        x += 36;
    }
    cy += 38; x = X + 16;
    x += Btn(x, cy, L"Choose color\x2026", [=] { PickColor(cur, set); }, !dry && !found) + 10;
    if (!dry) Text(Hex(cur), R(x, cy - 14, 80, 28), f12, T.muted);
    Y = cy + 30;
}

// ---------- changes ----------
static void SetColors(DWORD bg, DWORD text, DWORD acc) {
    P.bg = bg; P.text = text; P.accent = acc;
    if (Contrast(P.bg, P.text) < 4.5f) {        // never leave text that can't be read
        P.text = Contrast(P.bg, 0xFFFFFF) > Contrast(P.bg, 0x000000) ? 0xFFFFFF : 0x000000;
        Toast(L"Text color changed so it stays readable on that background.");
    }
    Changed();
}
const std::vector<Theme>& Themes() {
    static const std::vector<Theme> th{{L"Blue", 0, 0xFFFFFF, 0x0A84FF}, {L"Graphite", 0, 0xFFFFFF, 0x98989D}, {L"Purple", 0, 0xFFFFFF, 0xBF5AF2}, {L"Pink", 0, 0xFFFFFF, 0xFF375F}, {L"Orange", 0, 0xFFFFFF, 0xFF9F0A}, {L"Green", 0, 0xFFFFFF, 0x30D158}, {L"Gold", 0x0E0E10, 0xE4E4E7, 0xD4B470}, {L"Midnight", 0x0A1020, 0xE8EEFA, 0x5B8CFF}, {L"Forest", 0x0B1410, 0xE6F0EA, 0x3DDC84}, {L"Wine", 0x170B12, 0xF6E9EF, 0xFF5C93}, {L"Ocean", 0x08151A, 0xE4F3F6, 0x2CC8DE},
        {L"Violet night", 0x0F0B1E, 0xEDE9FB, 0x8B6CFF}, {L"Ember", 0x160D09, 0xF8ECE4, 0xFF7A3D}, {L"Mint", 0x0A1514, 0xE5F5F2, 0x4FE0C0}, {L"Slate", 0x12161C, 0xE3E8EF, 0x7AA2D6}, {L"Light", 0xF2F2F7, 0, 0x007AFF}, {L"Paper", 0xF6F1E7, 0x2B2620, 0xC2682B}, {L"Sky", 0xE9F1FB, 0x0E1B2C, 0x2F6FED}, {L"Blossom", 0xFBEEF3, 0x2E1620, 0xD6336C}, {L"Sage", 0xEDF3EC, 0x182418, 0x2E7D4F}};
    return th;
}
void UseTheme(const Theme& t) { SetColors(t.bg, t.text, t.accent); }
static void ResetLook() {
    Prefs d; P.bg = d.bg; P.text = d.text; P.accent = d.accent; 
    P.panels = d.panels; P.glow = 3; P.dim = d.dim; P.font = d.font; P.folderStyle = d.folderStyle; P.corners = d.corners; P.icons = d.icons; P.density = d.density; ViewChanged(); P.image.clear(); LoadBackdropImage(L"");
    if (P.size != d.size) { P.size = d.size; ResizeForScale(); }
    Changed();
}
static void ChoosePicture() {
    Later([] {
        wchar_t f[1024] = L""; OPENFILENAMEW o{sizeof o}; o.hwndOwner = g_wnd; o.lpstrFile = f; o.nMaxFile = 1024;
        o.lpstrFilter = L"Pictures\0*.jpg;*.jpeg;*.png;*.bmp;*.webp\0"; o.lpstrTitle = L"Choose a background picture"; o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&o)) return;
        if (LoadBackdropImage(f)) P.image = f; else { LoadBackdropImage(P.image); Toast(L"Windows couldn't open that picture. Try a JPG or PNG.", true); }
        Changed();
    });
}
static void ChooseOtherFont() {
    Later([] {
        LOGFONTW lf{}; wcsncpy(lf.lfFaceName, P.font.c_str(), LF_FACESIZE - 1); lf.lfHeight = -13;
        CHOOSEFONTW cf{sizeof cf}; cf.hwndOwner = g_wnd; cf.lpLogFont = &lf; cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_NOVERTFONTS | CF_NOSIZESEL | CF_NOSTYLESEL | CF_NOSCRIPTSEL | CF_TTONLY;
        if (ChooseFontW(&cf) && lf.lfFaceName[0]) { P.font = lf.lfFaceName; Changed(); }
    });
}

// ---------- pages ----------
static void Look(const wchar_t* title, const wstring& desc, DWORD& v, bool first = false) { Toggle(title, desc, v, first, ViewChanged); }
static void Opt(const wchar_t* title, const wstring& desc, DWORD& v, bool first = false) { Toggle(title, desc, v, first, FilesChanged); }
// Windows' own list of what opens folders. Everything is under HKEY_CURRENT_USER, so it's per account and needs no administrator rights.
static const wchar_t *FOLDERS[] = {L"\\Directory\\shell", L"\\Drive\\shell"}, *WINE = L"\\CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}", *BEFORE = L"BeforeShelf";
static bool ReadS(const wstring& k, const wchar_t* n, wstring& v) { wchar_t b[1100]; DWORD s = sizeof b; if (RegGetValueW(HKEY_CURRENT_USER, k.c_str(), n, RRF_RT_REG_SZ, nullptr, b, &s)) return false; v = b; return true; }
static bool WriteS(const wstring& k, const wchar_t* n, const wstring& v) { return !RegSetKeyValueW(HKEY_CURRENT_USER, k.c_str(), n, REG_SZ, v.c_str(), DWORD((v.size() + 1) * 2)); }
static wstring Me() { wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); return me; }
// Puts our value in, and remembers what was there so it can be put back.
static bool TakeOver(const wstring& k, const wstring& ours) { wstring old; if (ReadS(k, nullptr, old) && old != ours && !old.empty() && !ReadS(k, BEFORE, old)) { ReadS(k, nullptr, old); WriteS(k, BEFORE, old); } return WriteS(k, nullptr, ours); }
static void GiveBack(const wstring& k) { wstring old; if (ReadS(k, BEFORE, old)) { WriteS(k, nullptr, old); RegDeleteKeyValueW(HKEY_CURRENT_USER, k.c_str(), BEFORE); } else RegDeleteKeyValueW(HKEY_CURRENT_USER, k.c_str(), nullptr); }
// Commands we own carry a "Shelf" mark, so turning the switch off never removes another program's.
static void TakeCommand(const wstring& k, const wstring& cmd) { wstring v; if (ReadS(k, L"Shelf", v) || (ReadS(k, nullptr, v) && v.find(L"Shelf.exe") != v.npos)) WriteS(k, nullptr, cmd); else TakeOver(k, cmd); WriteS(k, L"Shelf", L"1"); }
static void GiveCommand(const wstring& k) {
    wstring v; if (!ReadS(k, L"Shelf", v) && !(ReadS(k, nullptr, v) && v.find(L"Shelf") != v.npos)) return;
    GiveBack(k); RegDeleteKeyValueW(HKEY_CURRENT_USER, k.c_str(), L"Shelf"); if (!ReadS(k, nullptr, v)) RegDeleteTreeW(HKEY_CURRENT_USER, k.c_str());
}
// Programs such as Steam ask for "open" or "explore" by name instead of using the default.
static const wchar_t* ASKED[] = {L"\\open", L"\\explore"};
bool InExplorer(const wstring& base) { wstring v; return ReadS(base + FOLDERS[0] + L"\\Shelf\\command", nullptr, v); }
bool IsDefault(const wstring& base) { wstring v; return ReadS(base + FOLDERS[0], nullptr, v) && v == L"Shelf" && InExplorer(base); }
void SetDefault(bool on, const wstring& base) {
    wstring e = base + WINE + L"\\shell\\opennewwindow\\command", v;
    if (on) {
        SetInExplorer(true, base); for (auto f : FOLDERS) TakeOver(base + f, L"Shelf");
        for (auto f : FOLDERS) for (auto q : ASKED) { TakeCommand(base + f + q + L"\\command", L"\"" + Me() + L"\" \"%1\""); if (q == ASKED[1]) WriteS(base + f + q, L"ProgrammaticAccessOnly", L""); }      // no extra line in the right-click menu
        TakeCommand(e, L"\"" + Me() + L"\""); if (!ReadS(e, L"DelegateExecute", v)) WriteS(e, L"DelegateExecute", L"");
    } else {
        for (auto f : FOLDERS) { if (ReadS(base + f, nullptr, v) && v == L"Shelf") GiveBack(base + f); for (auto q : ASKED) { wstring k = base + f + q; GiveCommand(k + L"\\command"); if (!ReadS(k + L"\\command", nullptr, v)) RegDeleteKeyW(HKEY_CURRENT_USER, k.c_str()); } }
        GiveCommand(e); if (!ReadS(e, nullptr, v)) for (auto k : {L"\\shell\\opennewwindow", L"\\shell", L""}) RegDeleteKeyW(HKEY_CURRENT_USER, (base + WINE + k).c_str());      // only removes empty ones
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
void SetInExplorer(bool on, const wstring& base) {
    if (!on && IsDefault(base)) SetDefault(false, base);
    for (auto f : FOLDERS) {
        wstring k = base + f + L"\\Shelf"; if (!on) { RegDeleteTreeW(HKEY_CURRENT_USER, k.c_str()); continue; }
        WriteS(k, nullptr, L"Open in Shelf"); WriteS(k, L"Icon", Me()); WriteS(k + L"\\command", nullptr, L"\"" + Me() + L"\" \"%1\"");
    }
}
// If Shelf.exe was moved, folders would stop opening. Opening it once from its new place puts that right.
void MendExplorer(const wstring& base) {
    wstring v; if (IsDefault(base) && !ReadS(base + FOLDERS[0] + L"\\open\\command", L"Shelf", v)) { SetDefault(true, base); return; }      // switched on by an older Shelf
    if (!ReadS(base + FOLDERS[0] + L"\\Shelf\\command", nullptr, v) || v.size() < 3 || v[0] != L'"') return; auto q = v.find(L'"', 1); if (q == v.npos || Exists(v.substr(1, q - 1))) return;
    if (IsDefault(base)) SetDefault(true, base); else SetInExplorer(true, base);
}
static void Updates() {
    CardOf([] {
        Row(APP L" " VERSION, UpdateLine(), [](float r, float cy) { float bw = TextW(UpdateButton(), f12) + 24; Btn(r - bw, cy, UpdateButton(), [] { Later(UpdatePress); }); return bw; }, true);
        Row(L"New versions", L"\x201C" L"By itself\x201D looks on GitHub once a day and installs what is new. Only versions signed by the maker of " APP L" are accepted.", [](float r, float cy) { return Seg(r, cy, {L"Off", L"Tell me", L"By itself"}, P.update > 2 ? 0 : (int)P.update, L"update", [](int i) { P.update = i; SavePrefs(); if (i && !UpdateWaits()) CheckForUpdate(i == 2, true); Redraw(); }); });
    });
}
static void General() {
    Head(L"General"); static bool news; static ULONGLONG seen; if (GetTickCount64() - seen > 700) news = UpdateWaits(); seen = GetTickCount64(); if (news) Updates();       // on top when there is something new, but it never jumps while you look
    CardOf([] {
        Row(L"When Shelf opens", L"", [](float r, float cy) { return Seg(r, cy, {L"Home", L"My last tabs"}, P.start, L"start", [](int i) { P.start = i; SavePrefs(); Redraw(); }); }, true);
        static int menu, def; menu = InExplorer(); def = IsDefault();
        Row(L"Open folders with Shelf", L"Folders, drives and Win+E open Shelf instead of Windows Explorer. Only for your Windows account. Turn it off before you delete Shelf.", [](float r, float cy) { return Switch(r, cy, def, L"default", [] { SetDefault(!IsDefault()); Toast(IsDefault() ? L"Folders now open in Shelf." : L"Folders open in Windows Explorer again."); Redraw(); }); });
        Row(L"Show Shelf in Windows Explorer's right-click menu", L"Adds \x201COpen in Shelf\x201D to folders and drives. Turning it off removes it again.", [](float r, float cy) { return Switch(r, cy, menu, L"verb", [] { SetInExplorer(!InExplorer()); Redraw(); }); });
        Row(L"Catch File Explorer windows too", L"Some programs start File Explorer themselves. Shelf then opens the folder instead. It starts with Windows, waits quietly and uses about 3 MB.", [](float r, float cy) { static int on = -1; static ULONGLONG at; if (GetTickCount64() - at > 1500) on = Catching(), at = GetTickCount64(); return Switch(r, cy, on, L"catch", [] { SetCatching(!Catching()); at = 0; Toast(Catching() ? L"File Explorer windows now open in Shelf." : L"File Explorer windows stay as they are."); Redraw(); }); });
        Row(L"Folders opened by other programs", L"", [](float r, float cy) { return Seg(r, cy, {L"New window", L"New tab"}, P.reuse, L"reuse", [](int i) { P.reuse = i; SavePrefs(); Redraw(); }); });
        Row(L"New tabs start at", L"", [](float r, float cy) { return Seg(r, cy, {L"Home", L"The same folder"}, P.newTab, L"newt", [](int i) { P.newTab = i; SavePrefs(); Redraw(); }); });
        Row(L"Open things with", L"One click selects and opens. Hold Ctrl or Shift to only select.", [](float r, float cy) { return Seg(r, cy, {L"Two clicks", L"One click"}, P.oneClick, L"onec", [](int i) { P.oneClick = i; SavePrefs(); Redraw(); }); });
        Toggle(L"Double-click an empty spot to go up", L"", P.blankUp); Toggle(L"Suggest folders in the path bar", L"", P.sugg);
        Toggle(L"Ask before moving things to the Recycle Bin", L"Deleting for good (Shift+Delete) always asks.", P.askDelete);
    });
    CardOf([] {
        Row(L"Animations", L"Smooth movement for scrolling, hovering and panels.", [](float r, float cy) { return Switch(r, cy, P.anim, L"anim", [] { P.anim = !P.anim; SavePrefs(); Redraw(); }); }, true);
        Row(L"Draw with the graphics card", L"Smoothest, and what most apps do. Off draws with the processor instead and uses less memory.", [](float r, float cy) { return Switch(r, cy, P.gpuDraw, L"gpudraw", [] { P.gpuDraw = !P.gpuDraw; SavePrefs(); Later([] { DropTarget(); Redraw(); }); }); });
    });
    if (!news) Updates();
}
static void FilesPage() {
    Head(L"Files");
    CardOf([] {
        Opt(L"Hidden files", L"Shows files and folders marked as hidden, slightly faded. Ctrl+H does the same.", P.hidden, true);
        Opt(L"File name endings", L"Shows .jpg, .exe and so on. Safer to leave on: \x201Cphoto.jpg.exe\x201D is not a photo.", P.ext);
        Opt(L"Pick the view for me", L"Folders that are mostly pictures or videos open as large tiles. Your own choice for a folder is kept while Shelf is open.", P.autoView);
    });
    CardOf([] {
        Row(L"Row height", L"", [](float r, float cy) { return Seg(r, cy, {L"Compact", L"Normal", L"Roomy"}, P.density, L"dens", [](int i) { P.density = i; SavePrefs(); ViewChanged(); }); }, true);
        Look(L"Show in groups", L"Today, Yesterday, Last week\x2026 They follow whatever you sort by. Ctrl+G does the same.", P.group);
        Look(L"Toolbar", L"Cut, copy, paste, rename, share and more above the list.", P.tools); Look(L"Checkboxes", L"Select several things without holding Ctrl.", P.checks);
        Look(L"Changed column", L"Drag the lines between columns to make them wider.", P.colDate); Look(L"Created column", L"", P.colMade); Look(L"Type column", L"", P.colType);
        Look(L"Size bars", L"A small bar under each size, so the big things stand out.", P.bars);
        Row(L"Dates", L"", [](float r, float cy) { return Seg(r, cy, {L"Today, 14:05", L"19 Dec 2026, 14:05"}, P.exactDates, L"dates", [](int i) { P.exactDates = i; SavePrefs(); ViewChanged(); }); });
    });
    CardOf([] {
        Row(L"File icons", L"Shelf's own match the rest of the app. Programs always keep theirs.", [](float r, float cy) { return Seg(r, cy, {L"Shelf", L"Windows"}, P.icons, L"icons", [](int i) { P.icons = i; SavePrefs(); Redraw(); }); }, true);
        Row(L"Folder color", L"Right-click any folder to give it a color of its own.", [](float r, float cy) { return Seg(r, cy, {L"Accent", L"Classic yellow"}, P.folderStyle, L"fstyle", [](int i) { P.folderStyle = i; SavePrefs(); Redraw(); }); });
        Toggle(L"Play music and videos in quick look", L"Press Space on a song or a video. Off shows only a picture of it.", P.play);
        Look(L"Pictures peek out of folders", L"Large folders show the first photo or video inside them.", P.peek);
    });
}
static void HomePage() {
    Head(L"Home and sidebar");
    CardOf([] { Look(L"Greeting and big search box", L"", P.homeHello, true); Look(L"Drives", L"", P.homeDrives); Look(L"Pinned folders", L"", P.homePins); Look(L"Folders you use most", L"Shelf keeps count on this PC only.", P.homeOften); Look(L"Changed recently", L"Your newest files, with previews. Needs Everything.", P.homeRecent); });
    CardOf([] { Look(L"Wide sidebar", L"Off shows icons only. Ctrl+B does the same.", P.side, true); Look(L"Gallery in the sidebar", L"Every photo and video in your folders, newest first.", P.sideGallery); Look(L"Drives in the sidebar", L"", P.sideDrives); Look(L"Network in the sidebar", L"", P.sideNet); Look(L"Recycle Bin in the sidebar", L"", P.sideBin); });
    Text(L"Pin a folder by right-clicking it.", R(X + 4, Y, WD, 20), f11, T.muted); Y += 24;
}
static void SearchPage() {
    Head(L"Search");
    static EvState st; static bool sizes; static ULONGLONG at; if (GetTickCount64() - at > 1000) { at = GetTickCount64(); st = EvCheck(); sizes = st == EV_READY && EvHasFolderSizes(); }
    CardOf([] {
        static const wchar_t* s[] = {L"Not found on this PC. Shelf can still search by itself, but it has to look through every folder, which is slower. Everything is free from voidtools.com.", L"Installed, but not running.", L"Running, and still reading your drives.", L"Connected. Searching your whole PC is instant."};
        Row(L"Everything", s[st], [](float r, float cy) {
            if (st > EV_STOPPED) { if (!dry) { rt->FillEllipse({{r - 6, cy}, 5, 5}, B(st == EV_READY ? T.green : 0xFF9F0A)); } return 12.f; }
            const wchar_t* l = st == EV_STOPPED ? L"Start it" : L"Get Everything"; float w = TextW(l, f12) + 24;
            Btn(r - w, cy, l, [] { if (st == EV_STOPPED) EvStart(); else OpenPath(L"https://www.voidtools.com/downloads/", L"C:\\"); at = 0; Redraw(); }); return w;
        }, true);
        Toggle(L"Start Everything when Shelf opens", L"It runs quietly in the tray.", P.startEv);
        Row(L"Search looks in", L"You can switch any time next to the search box.", [](float r, float cy) { return Seg(r, cy, {L"This folder", L"Whole PC"}, P.scope, L"scope0", [](int i) { P.scope = i; SavePrefs(); Redraw(); }); });
        Opt(L"Folder sizes", st != EV_READY ? L"Shows how big each folder is. Needs Everything to be running." : sizes ? L"Shows how big each folder is, straight from Everything." :
            L"Everything isn't keeping folder sizes yet. In Everything, open Tools > Options > Indexes and turn on Index folder size.", P.folderSizes);
    });
    CardOf([] {
        Row(L"Search tricks", L"Everything's own search language works in Shelf's search box:", {}, true);
        struct { const wchar_t *a, *b; } const tips[] = {{L"holiday .jpg", L"names with both words"}, {L"ext:mp4;mkv", L"only these kinds of file"}, {L"size:>1gb", L"bigger than 1 GB"}, {L"dm:today", L"changed today"}, {L"report !old", L"with report, without old"}, {L"*.psd | *.ai", L"one or the other"}};
        for (auto& t : tips) { if (!dry) { Text(t.a, R(X + 16, Y, 150, 24), f12, T.text); Text(t.b, R(X + 170, Y, WD - 190, 24), f12, T.muted); } Y += 26; }
        Y += 8;
    });
}
static void KeysPage() {
    Head(L"Shortcuts");
    CardOf([] {
        struct { const wchar_t *a, *b; } const k[] = {{L"Ctrl+K", L"Go to any folder, or run a command"}, {L"Ctrl+F", L"Search"}, {L"Ctrl+\\", L"Split view: two folders side by side"}, {L"F6", L"Switch to the other side"}, {L"F7 / F8", L"Copy / move to the other side"}, {L"Ctrl+L", L"Type a path"}, {L"Ctrl+T / Ctrl+W", L"New tab / close tab"}, {L"Ctrl+Shift+T", L"Reopen a closed tab"}, {L"Ctrl+Tab", L"Next tab"}, {L"Ctrl+N", L"New window"}, {L"Alt+Left / Right / Up", L"Back / forward / parent folder"}, {L"Space", L"Quick look at the selected file"}, {L"Page Up / Down", L"Turn pages in quick look"}, {L"F2", L"Rename, also many at once"}, {L"Delete / Shift+Delete", L"Recycle Bin / delete for good"},
            {L"Ctrl+C, X, V", L"Copy, cut, paste (also to and from Windows Explorer)"}, {L"Ctrl+Z / Ctrl+Y", L"Undo / redo: rename, move, copy, delete, new folder"}, {L"Ctrl+A / Ctrl+I", L"Select everything / swap the selection"}, {L"Ctrl+Shift+N", L"New folder"}, {L"Ctrl+Shift+C", L"Copy the path"}, {L"Ctrl+H", L"Show or hide hidden files"}, {L"Ctrl+1 / 2 / 3 / 4", L"List / tiles / size map / columns"}, {L"Ctrl+G", L"Groups"}, {L"Ctrl+B", L"Wide or narrow sidebar"}, {L"Ctrl+P", L"Show or hide the preview"}, {L"Ctrl+mouse wheel", L"Tile size"}, {L"Middle click", L"Open a folder in a new tab"}, {L"Shift+right-click", L"The right-click menu of Windows itself"}, {L"F5", L"Reload"}};
        Y += 10; for (auto& t : k) { if (!dry) { Text(t.a, R(X + 16, Y, 190, 24), f12, T.text); Text(t.b, R(X + 210, Y, WD - 226, 24), f12, T.muted); } Y += 28; } Y += 6;
    });
}
static void Appearance() {
    Head(L"Appearance");
    CardOf([] {
        Row(L"Theme", L"The ones from EarShape EQ and Pulse, plus a few new ones. Fine-tune each color below.", {}, true);
        float x = X + 16, cy = Y + 12;
        for (auto& t : Themes()) {
            float w = TextW(t.name, f12) + 46; if (x + w > X + WD - 16) { x = X + 16; cy += 36; }
            Btn(x, cy, t.name, [&t] { UseTheme(t); }, P.bg == t.bg && P.text == t.text && P.accent == t.accent, t.accent, t.bg); x += w + 8;
        }
        Y = cy + 30;
        Row(L"Accent color", L"Used for folders, the selected files, focus and buttons.", {});
        Swatches({0x0A84FF, 0x5E5CE6, 0xBF5AF2, 0xFF375F, 0xFF453A, 0xFF9F0A, 0xFFD60A, 0x30D158, 0x63E6E2, 0x64D2FF, 0x98989D, 0xD4B470}, P.accent, [](DWORD c) { SetColors(P.bg, P.text, c); });
        Row(L"Background color", L"Panels, lines and grey text follow from this. A light background switches Shelf to light mode.", {});
        Swatches({0x000000, 0x1C1C1E, 0x0E0E10, 0x101317, 0x0C100F, 0x15130F, 0xF2F2F7, 0xFFFFFF}, P.bg, [](DWORD c) { SetColors(c, P.text, P.accent); });
        Row(L"Text color", L"", {});
        Swatches({0xFFFFFF, 0xF2F2F7, 0xE4E4E7, 0xEDE6DA, 0x000000}, P.text, [](DWORD c) { SetColors(P.bg, c, P.accent); });
    });
    CardOf([] {
        Row(L"Background glow", L"A soft light behind everything, in your accent color. Aurora blends in the colors next to it.", [](float r, float cy) { return Seg(r, cy, {L"Off", L"Soft", L"Strong", L"Aurora"}, P.glow, L"glow", [](int i) { P.glow = i; Changed(); }); }, true);
        Row(L"Background picture", P.image.empty() ? L"Any JPG, PNG or BMP. It fills the window behind the panels." : L"Using " + P.image.substr(P.image.rfind(L'\\') + 1) + L".", {});
        float x = X + 16, cy = Y + 12; x += Btn(x, cy, L"Choose picture\x2026", ChoosePicture) + 8;
        if (!P.image.empty()) Btn(x, cy, L"Remove picture", [] { P.image.clear(); LoadBackdropImage(L""); Changed(); });
        Y = cy + 30;
        if (!P.image.empty()) Row(L"Darken picture", L"", [](float r, float cy) { return Seg(r, cy, {L"Light", L"Medium", L"Strong"}, P.dim, L"dim", [](int i) { P.dim = i; Changed(); }); });
        Row(L"Panels", L"How see-through the cards are when there's a picture or glow behind them.", [](float r, float cy) { return Seg(r, cy, {L"Solid", L"Glass", L"Clear"}, P.panels, L"panels", [](int i) { P.panels = i; Changed(); }); });
    });
    CardOf([] {
        Row(L"Font", L"Inter is the font EarShape EQ and Pulse use. Now: " + P.font + L".", {}, true);
        float x = X + 16, cy = Y + 12;
        for (const wchar_t* f : {L"Inter", L"Segoe UI", L"Bahnschrift"}) x += Btn(x, cy, f, [f] { P.font = f; Changed(); }, P.font == f) + 8;
        Btn(x, cy, L"Other font\x2026", ChooseOtherFont); Y = cy + 30;
        Row(L"Corners", L"", [](float r, float cy) { return Seg(r, cy, {L"Round", L"Soft", L"Square"}, P.corners, L"corners", [](int i) { P.corners = i; SavePrefs(); Redraw(); }); });
        Row(L"Interface size", L"Scales everything in the window.", [](float r, float cy) { return Seg(r, cy, {L"90%", L"100%", L"110%", L"125%"}, P.size, L"size", [](int i) { P.size = i; SavePrefs(); ResizeForScale(); }); });
    });
    Btn(X, Y + 14, L"Reset appearance", ResetLook); Y += 44;
}

void DrawSettings(float w, float h, float top) {
    struct Pg { const wchar_t *n, *g; UINT32 c; void (*draw)(); };
    static const Pg pages[] = {{L"General", L"\xE713", 0x8E8E93, General}, {L"Files", L"\xE8B7", 0x0A84FF, FilesPage}, {L"Home and sidebar", L"\xE80F", 0x30D158, HomePage}, {L"Search", L"\xE721", 0xFF9F0A, SearchPage}, {L"Shortcuts", L"\xE765", 0x30B0C7, KeysPage}, {L"Appearance", L"\xE790", 0xFF375F, Appearance}};
    g_id = 0; dry = false; top_ = 0; bot_ = h;
    auto back = R(16, top + 6, 196, 34); float by = top + 23; Fill(back, In(back) ? T.hi : T.panel, 8, T.panelAlpha);
    Line({31, by}, {36, by - 5}, T.text, 1.6f); Line({31, by}, {36, by + 5}, T.text, 1.6f);
    Text(L"Back to files", R(46, top + 6, 160, 34), f13b, T.text); Zone_(back, [] { g_settings = false; Redraw(); });
    for (int i = 0; i < 6; i++) {
        auto r = R(16, top + 54 + i * 40.f, 196, 36); bool on = i == g_page;
        float lit = Ease(L"side" + std::to_wstring(i), on ? 1.f : In(r) ? .5f : 0.f); if (lit > 0) Fill(r, T.hi, 8, lit);
        Fill(R(24, r.top + 7, 22, 22), pages[i].c, 6); Text(pages[i].g, R(24, r.top + 7, 22, 22), fIcon, 0xFFFFFF, 1);
        Text(pages[i].n, R(56, r.top, 150, 36), f13b, T.text); Zone_(r, [i] { if (g_page != i) Restart(L"page", 0); g_page = i; g_scroll = g_to = 0; Redraw(); });
    }
    if (g_scroll != g_to) { g_scroll += (g_to - g_scroll) * (1 - std::exp(-22 * g_dt)); if (std::abs(g_scroll - g_to) < .4f) g_scroll = g_to; else g_anim = true; }
    X = 244; WD = std::min(w - X - 24, 720.f); Y = top + 10 - g_scroll + (1 - Ease(L"page", 1, 12)) * 18; top_ = top; bot_ = h;
    rt->PushAxisAlignedClip({X - 4, top, w, h}, D2D1_ANTIALIAS_MODE_ALIASED);
    pages[g_page].draw();
    rt->PopAxisAlignedClip();
    float view = h - top, all = Y - top + g_scroll + 12 - (1 - Ease(L"page", 1, 0)) * 18; g_max = std::max(0.f, all - view); g_to = std::min(g_to, g_max); if (g_scroll > g_max + 1) g_anim = true;
    if (g_max > 0) { float t = std::max(30.f, view * view / all); Fill(R(w - 9, top + g_scroll / g_max * (view - t - 8) + 4, 4, t), T.faint, 2, .7f); }
}
