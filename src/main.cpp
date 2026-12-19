#include "app.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <dbt.h>
#include <shellapi.h>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

constexpr float PAD = 12, TOP = 92, FOOT = 34, HEAD = 38, CAP = 44, PREVIEW = 296, GROUP = 38;
static float SIDE = 204, ROW = 34;       // follow the sidebar and density settings
enum { SORT_NAME, SORT_DATE, SORT_TYPE, SORT_SIZE };

// ---------- tabs ----------
struct Tab {
    wstring path, query, error; std::vector<wstring> back, fwd;
    std::vector<Ent> items; std::vector<char> sel; int focus = -1, anchor = -1;
    int scope = 0, kind = 0, view = -1;         // view: -1 worked out from the folder
    float scroll = 0, to = 0; bool loaded = false, loading = false, more = false, autoTiles = false; unsigned gen = 0; uint64_t total = 0, largest = 0;
    ULONGLONG asked = 0; wstring want;          // want: select this one once the folder is read
    std::set<wstring> wantMany; bool renameWanted = false, stay = false, busy = false, again = false;
    unsigned stamp = 0, placed = ~0u, mapped = ~0u; float rowWas = 0, mapW = 0, mapH = 0;       // stamp grows when the items change, so positions are only worked out again when needed
    std::vector<float> tops; std::vector<std::pair<float, wstring>> heads; std::vector<D2D1_RECT_F> map;
    bool dups = false; int dupStep = 0; uint64_t dupN = 0;      // the duplicate finder is a kind of search
    struct { unsigned stamp = ~0u; int dirs = 0, files = 0; uint64_t bytes = 0, inFiles = 0; bool all = true; std::vector<std::pair<uint64_t, std::pair<const wchar_t*, UINT32>>> kinds; } sum;       // what's inside, for the preview
    bool searching() const { return !query.empty() || kind || dups; }
    int count() const { int n = 0; for (char c : sel) n += c; return n; }
};
static std::vector<std::unique_ptr<Tab>> g_tabs; static int g_at = 0; static unsigned g_gen = 1;
static Tab& C() { return *g_tabs[g_at]; }
static Tab* g_other; static bool g_otherRight = true, g_mainPane = true, g_splitDrag; static D2D1_RECT_F g_panes{};       // split view: the tab in the other half, and which half that is
static int IndexOf(const Tab* p) { for (size_t i = 0; i < g_tabs.size(); i++) if (g_tabs[i].get() == p) return (int)i; return -1; }
static void WatchAll() { Watch(C().path, g_other ? g_other->path : L""); }
struct Visit { wstring path; int count; long long day; }; static std::vector<Visit> g_visits;      // folders you go to, for Home and the command box
static long long Today() { FILETIME f; GetSystemTimeAsFileTime(&f); return (long long)((uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 864000000000ull); }
static double Worth(const Visit& v) { return v.count / (1 + .15 * double(std::max(0ll, Today() - v.day))); }
static bool Same(const wstring& a, const wstring& b) { return !lstrcmpiW(a.c_str(), b.c_str()); }
static void Visited(const wstring& p) {
    if (p.empty()) return; bool hit = false; for (auto& v : g_visits) if (Same(v.path, p)) { if (v.count < 999) v.count++; v.day = Today(); hit = true; } if (!hit) g_visits.push_back({p, 1, Today()});
    std::stable_sort(g_visits.begin(), g_visits.end(), [](auto& a, auto& b) { return Worth(a) > Worth(b); }); if (g_visits.size() > 60) { auto keep = std::find_if(g_visits.begin(), g_visits.end(), [&](auto& v) { return Same(v.path, p); }); if (keep - g_visits.begin() >= 60) g_visits[59] = *keep; g_visits.resize(60); }
    P.visits.clear(); for (auto& v : g_visits) P.visits += v.path + L"|" + std::to_wstring(v.count) + L"|" + std::to_wstring(v.day) + L"|";
}
static std::map<wstring, int> g_views;                      // the view you picked for a folder
static std::map<wstring, std::pair<float, wstring>> g_spots; // where you were in a folder
static std::vector<Drive> g_drives; static std::vector<wstring> g_pins, g_closed; static std::map<wstring, DWORD> g_colours; static int g_tabDrag = -1; static bool g_zipping;
static std::vector<Ent> g_recent; static EvState g_ev = EV_MISSING; static bool g_evSizes;
static ULONGLONG g_evPoll;
static std::vector<Op> g_undo; static std::vector<std::vector<std::pair<wstring, wstring>>> g_undoMade;
static std::set<wstring> g_cut; static DWORD g_cutSeq;
static std::unique_ptr<Detail> g_detail; static wstring g_detailFor;
static std::vector<std::pair<D2D1_RECT_F, wstring>> g_dropAt; static bool g_dropping;
static bool g_quick, g_hover_max, g_down_max, g_active = true;
static D2D1_RECT_F g_list{};                                // where items are drawn
static float g_sideScroll, g_sideTo, g_sideMax;

static wstring Low(wstring p) { CharLowerBuffW(p.data(), (DWORD)p.size()); return p; }
static const struct { const KNOWNFOLDERID* id; const wchar_t* glyph; UINT32 c; } KNOWN[] = {{&FOLDERID_Desktop, L"\xE7F4", 0x0A84FF}, {&FOLDERID_Downloads, L"\xE896", 0x30D158}, {&FOLDERID_Documents, L"\xE8A5", 0xFF9F0A}, {&FOLDERID_Pictures, L"\xE8B9", 0xBF5AF2}, {&FOLDERID_Videos, L"\xE8B2", 0xFF375F}, {&FOLDERID_Music, L"\xE8D6", 0xFF453A}};
static std::vector<wstring> g_knownPaths;
static int KnownAt(const wstring& p) { for (size_t i = 0; i < g_knownPaths.size(); i++) if (!g_knownPaths[i].empty() && !lstrcmpiW(g_knownPaths[i].c_str(), p.c_str())) return (int)i; return -1; }
static UINT32 FolderColour(const wstring& p) { if (!g_colours.empty()) if (auto i = g_colours.find(Low(p)); i != g_colours.end()) return i->second; if (int k = KnownAt(p); k >= 0) return KNOWN[k].c; return P.folderStyle == 1 ? 0xF5B93C : T.acc; }
static const wchar_t* COLOURS = L"Software\\Shelf\\Folder colors";
static void LoadColours() { HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, COLOURS, 0, KEY_READ, &k)) return; std::vector<wchar_t> n(16400); for (DWORD i = 0;; i++) { DWORD c = (DWORD)n.size(), v = 0, t = 0, z = 4; if (RegEnumValueW(k, i, n.data(), &c, nullptr, &t, (BYTE*)&v, &z)) break; if (t == REG_DWORD) g_colours[n.data()] = v & 0xFFFFFF; } RegCloseKey(k); }
static void ColourFolder(const wstring& p, int c) { wstring k = Low(p); if (c < 0) { g_colours.erase(k); RegDeleteKeyValueW(HKEY_CURRENT_USER, COLOURS, k.c_str()); } else { DWORD v = c; g_colours[k] = v; RegSetKeyValueW(HKEY_CURRENT_USER, COLOURS, k.c_str(), REG_DWORD, &v, 4); } Redraw(); }
struct Kind { const wchar_t *name, *exts; };
static const Kind KINDS[] = {{L"All", L""}, {L"Folders", L"\\"}, {L"Pictures", L"jpg;jpeg;png;gif;webp;bmp;heic;avif;tif;tiff;svg;psd;cr2;cr3;nef;arw;dng;raw"}, {L"Videos", L"mp4;mkv;mov;avi;webm;wmv;m4v;mpg;mpeg;flv"},
    {L"Music", L"mp3;flac;wav;m4a;ogg;opus;aac;wma"}, {L"Documents", L"pdf;docx;doc;xlsx;xls;pptx;ppt;txt;md;rtf;csv;odt;epub"}, {L"Archives", L"zip;rar;7z;tar;gz;iso;cab"}, {L"Programs", L"exe;msi;bat;cmd;ps1"}};

static void Load(Tab& t, bool keep = false); static void Navigate(const wstring& p, bool push = true); static void RunSearch(Tab& t, bool more = false); static void StartRename(int i);

// ---------- toast, dialog, menu ----------
static wstring g_toast; static bool g_toastBad; static ULONGLONG g_toastUntil; static const wchar_t* g_toastAct; static std::function<void()> g_toastDo;
void Toast(wstring t, bool bad, const wchar_t* a, std::function<void()> f) { g_toast = std::move(t); g_toastBad = bad; g_toastAct = a; g_toastDo = std::move(f); g_toastUntil = GetTickCount64() + 6000; SetTimer(g_wnd, 2, 6050, nullptr); Redraw(); }
struct Ask { wstring title, text; const wchar_t* yes; bool danger; std::function<void()> act; };
static std::unique_ptr<Ask> g_ask;
static void Question(wstring title, wstring text, const wchar_t* yes, bool danger, std::function<void()> f) { g_ask.reset(new Ask{std::move(title), std::move(text), yes, danger, std::move(f)}); Restart(L"ask", 0); Redraw(); }
struct Entry { const wchar_t* glyph; wstring label; const wchar_t* keys; std::function<void()> act; bool on = true; std::function<void(int)> colour = {}; int now = -1; };      // an empty label is a line
static std::vector<Entry> g_menu; static D2D1_POINT_2F g_menuAt; static int g_menuPick = -1;
static void ShowMenu(std::vector<Entry> v, D2D1_POINT_2F at) { g_menu = std::move(v); g_menuAt = at; g_menuPick = -1; Restart(L"menu", 0); Redraw(); }

// ---------- the one real text box: search, path and rename use it in turn ----------
enum Field { F_NONE, F_SEARCH, F_PATH, F_RENAME, F_BATCH, F_JUMP };
struct Jump { const wchar_t* glyph; UINT32 colour; wstring name, hint; std::function<void()> act; wstring folder; int bonus = 0; };
struct Jumper { std::vector<Jump> all, shown; std::vector<Ent> found; int pick = 0; unsigned gen = 0; }; static std::unique_ptr<Jumper> g_jump; static void JumpFilter(); static void JumpGo(int i);
struct Batch { std::vector<wstring> paths; wstring pattern; };
static std::unique_ptr<Batch> g_batch;
static HWND g_edit; static Field g_field = F_NONE; static int g_renaming = -1; static wstring g_renamePath; static bool g_filling; static HBRUSH g_editBrush; static UINT32 g_editBg;
static wstring EditText() { wstring s(GetWindowTextLengthW(g_edit) + 1, 0); GetWindowTextW(g_edit, s.data(), (int)s.size()); s.pop_back(); return s; }
static void CloseField(bool commit);
static void OpenField(Field f, const wstring& text, int from, int to) {
    if (g_field != F_NONE && g_field != f) CloseField(g_field == F_RENAME);
    g_field = f; g_filling = true; SendMessageW(g_edit, WM_SETFONT, (WPARAM)EditFont(), FALSE); SetWindowTextW(g_edit, text.c_str()); SendMessageW(g_edit, EM_SETSEL, from, to); SendMessageW(g_edit, EM_EMPTYUNDOBUFFER, 0, 0); g_filling = false;
    Redraw(); UpdateWindow(g_wnd); SetFocus(g_edit);
}
static void PlaceEdit(D2D1_RECT_F r, UINT32 bg) {
    float k = g_ui / 96; TEXTMETRICW tm; HDC dc = GetDC(g_edit); auto o = SelectObject(dc, EditFont()); GetTextMetricsW(dc, &tm); SelectObject(dc, o); ReleaseDC(g_edit, dc);
    int x = (int)std::lround(r.left * k), w = (int)std::lround((r.right - r.left) * k), h = tm.tmHeight, y = (int)std::lround((r.top + r.bottom) / 2 * k - h / 2.f);
    if (bg != g_editBg || !g_editBrush) { if (g_editBrush) DeleteObject(g_editBrush); g_editBg = bg; g_editBrush = CreateSolidBrush(RGB(bg >> 16 & 255, bg >> 8 & 255, bg & 255)); InvalidateRect(g_edit, nullptr, TRUE); }
    RECT q; GetWindowRect(g_edit, &q); MapWindowPoints(nullptr, g_wnd, (POINT*)&q, 2);
    if (w < 8) w = 8;
    if (q.left != x || q.top != y || q.right - q.left != w || q.bottom - q.top != h || !IsWindowVisible(g_edit)) SetWindowPos(g_edit, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// ---------- selection ----------
static std::vector<wstring> Picked() { std::vector<wstring> v; Tab& t = C(); for (size_t i = 0; i < t.items.size() && i < t.sel.size(); i++) if (t.sel[i]) v.push_back(t.items[i].path()); return v; }
static int OnlyOne() { Tab& t = C(); return t.count() == 1 && t.focus >= 0 && t.focus < (int)t.items.size() && t.sel[t.focus] ? t.focus : -1; }
static void SelNone() { std::fill(C().sel.begin(), C().sel.end(), 0); }
static void SelOne(int i) { Tab& t = C(); SelNone(); if (i >= 0 && i < (int)t.sel.size()) { t.sel[i] = 1; t.focus = t.anchor = i; } }
static void SelRange(int a, int b) { Tab& t = C(); SelNone(); if (a < 0) a = b; for (int i = std::min(a, b); i <= std::max(a, b); i++) if (i >= 0 && i < (int)t.sel.size()) t.sel[i] = 1; t.focus = b; }

// ---------- where items sit ----------
static const float CELL[] = {112, 148, 208};
static int View(const Tab& t) { return t.searching() || t.path.empty() ? 0 : t.view >= 0 ? t.view : t.autoTiles ? 1 : (int)P.view; }
static bool Tiles(const Tab& t) { return View(t) == 1; }
static bool Map(const Tab& t) { return View(t) == 2; }
static bool Home(const Tab& t) { return t.path.empty() && !t.searching(); }
static float HomeHead(float w);
static float ListW() { return g_list.right - g_list.left; }
static int Cols() { float w = ListW() - 16; return Home(C()) ? std::max(1, int((w - 8) / 176)) : std::max(1, int(w / CELL[P.tile])); }
static float CellH() { return Home(C()) ? 168 : CELL[P.tile] * .78f + 46; }
static float ContentTop() { return Home(C()) ? HomeHead(ListW()) : 0; }
// ---------- groups: they follow whatever the list is sorted by ----------
static wstring GroupOf(const Ent& e) {
    if (P.sort == SORT_DATE) {
        if (!e.time) return L"Unknown"; FILETIME f{DWORD(e.time), DWORD(e.time >> 32)}; SYSTEMTIME u, s, n; FileTimeToSystemTime(&f, &u); SystemTimeToTzSpecificLocalTime(nullptr, &u, &s); GetLocalTime(&n);
        auto day = [](SYSTEMTIME x) { x.wHour = x.wMinute = x.wSecond = x.wMilliseconds = 0; FILETIME q; SystemTimeToFileTime(&x, &q); return (long long)((uint64_t(q.dwHighDateTime) << 32 | q.dwLowDateTime) / 864000000000ull); }; long long d = day(n) - day(s);
        return d < 0 ? L"In the future" : d == 0 ? L"Today" : d == 1 ? L"Yesterday" : d < 7 ? L"Last 7 days" : d < 31 ? L"Last month" : s.wYear == n.wYear ? L"Earlier this year" : std::to_wstring(s.wYear);
    }
    if (e.folder() && P.sort != SORT_SIZE) return L"Folders";
    if (P.sort == SORT_TYPE) return TypeName(e);
    if (P.sort == SORT_SIZE) return e.size == UNKNOWN ? L"Size not known" : e.size >= 1ull << 30 ? L"Over 1 GB" : e.size >= 100u << 20 ? L"100 MB to 1 GB" : e.size >= 10u << 20 ? L"10 to 100 MB" : e.size >= 1u << 20 ? L"1 to 10 MB" : e.size ? L"Under 1 MB" : L"Empty";
    wchar_t c = e.name.empty() ? L'#' : e.name[0]; CharUpperBuffW(&c, 1); return IsCharAlphaW(c) ? wstring(1, c) : L"0\x2013" L"9 and signs";
}
static void Place(Tab& t) {
    if (t.placed == t.stamp && t.rowWas == ROW && t.tops.size() == t.items.size() + 1) return;
    t.placed = t.stamp; t.rowWas = ROW; t.tops.clear(); t.heads.clear(); float y = 0; wstring last; bool g = P.group && !t.searching() && !t.path.empty() && View(t) == 0;
    if (t.dups) {
        for (size_t i = 0; i < t.items.size(); i++) { auto& e = t.items[i]; if (!i || t.items[i - 1].group != e.group) { size_t n = i; while (n < t.items.size() && t.items[n].group == e.group) n++; t.heads.push_back({y, F(L"%d copies  \x00B7  %s each", int(n - i), Bytes((double)e.size).c_str())}); y += GROUP; } t.tops.push_back(y); y += ROW; }
        t.tops.push_back(y); return;
    }
    for (auto& e : t.items) { if (g) { wstring k = GroupOf(e); if (k != last || t.heads.empty()) { t.heads.push_back({y, k}); y += GROUP; last = k; } } t.tops.push_back(y); y += ROW; }
    t.tops.push_back(y);
}
// ---------- size map: every item gets an area as big as its size (squarified, so the boxes stay easy to read) ----------
static void MapOut(Tab& t, float w, float h) {
    if (t.mapped == t.stamp && t.mapW == w && t.mapH == h && t.map.size() == t.items.size()) return;
    t.mapped = t.stamp; t.mapW = w; t.mapH = h; t.map.assign(t.items.size(), {}); std::vector<int> o; double sum = 0;
    for (int i = 0; i < (int)t.items.size(); i++) if (auto s = t.items[i].size; s != UNKNOWN && s) { o.push_back(i); sum += double(s); }
    if (o.empty() || w < 20 || h < 20) return;
    std::sort(o.begin(), o.end(), [&](int a, int b) { return t.items[a].size > t.items[b].size; }); D2D1_RECT_F r{8, 8, w - 8, h - 8}; double k = double(r.right - r.left) * (r.bottom - r.top) / sum;
    for (size_t i = 0; i < o.size() && i < 1500;) {
        float W = r.right - r.left, H = r.bottom - r.top, side = std::min(W, H); if (side < 1) break; double row = 0, worst = 1e30; size_t j = i;
        for (; j < o.size(); j++) { double a = t.items[o[j]].size * k, s = row + a, big = t.items[o[i]].size * k, q = std::max(side * side * big / (s * s), s * s / (side * side * a)); if (q > worst) break; worst = q; row = s; }
        float d = float(row / side), at = W < H ? r.left : r.top;
        for (size_t x = i; x < j; x++) { float l = float(t.items[o[x]].size * k / d); t.map[o[x]] = W < H ? D2D1_RECT_F{at, r.top, at + l, r.top + d} : D2D1_RECT_F{r.left, at, r.left + d, at + l}; at += l; }
        (W < H ? r.top : r.left) += d; i = j;
    }
}
static D2D1_RECT_F Spot(int i) {        // inside the list, before scrolling
    Tab& t = C(); if (Map(t)) { MapOut(t, ListW(), g_list.bottom - g_list.top); return t.map[i]; }
    if (Home(t)) { int c = Cols(); float w = (ListW() - 24) / c; return R(12 + i % c * w, ContentTop() + i / c * CellH(), w, CellH()); }
    if (!Tiles(t)) { Place(t); return R(0, t.tops[i], ListW(), ROW); }
    int c = Cols(); float w = (ListW() - 16) / c; return R(8 + i % c * w, 6 + i / c * CellH(), w, CellH());
}
static float ContentH() {
    Tab& t = C(); int n = (int)t.items.size(), c = Cols(); if (Map(t)) return 0; if (Home(t)) return ContentTop() + (P.homeRecent ? (n + c - 1) / c * CellH() : 0) + 16;
    if (!Tiles(t)) { Place(t); return t.tops[n] + 8; } return (n + c - 1) / c * CellH() + 14;
}
static float MaxScroll() { return std::max(0.f, ContentH() - (g_list.bottom - g_list.top)); }
static void Reveal(int i) {
    if (i < 0) return; Tab& t = C(); auto r = Spot(i); float h = g_list.bottom - g_list.top; if (h <= 0) return;
    if (r.top < t.to) t.to = std::max(0.f, r.top - 4); else if (r.bottom > t.to + h) t.to = std::min(MaxScroll(), r.bottom - h + 4);
}

// ---------- Everything ----------
static void AskRecent() {
    if (g_ev != EV_READY) return;
    wstring q = L"file: <"; bool first = true;
    for (auto id : {FOLDERID_Desktop, FOLDERID_Downloads, FOLDERID_Documents, FOLDERID_Pictures, FOLDERID_Videos}) { wstring k = Known(id); if (k.empty()) continue; q += (first ? L"" : L"|") + EvInside(k); first = false; }
    EvQuery(Q_RECENT, 1, q + L"> !ext:lnk;ini;tmp;log;crdownload;part;pdb;obj !attrib:H !\\node_modules\\ !\\.git\\", SORT_DATE, true, 30);
}
static void AskSizes(Tab& t) { if (P.folderSizes && g_evSizes && !t.path.empty() && !t.searching()) EvQuery(Q_SIZES, t.gen, L"folder: parent:\"" + t.path + L"\"", SORT_SIZE, true, 20000); }
static void PollEv() {
    auto was = g_ev; bool had = g_evSizes; g_ev = EvCheck(); g_evSizes = g_ev == EV_READY && EvHasFolderSizes(); g_evPoll = GetTickCount64();
    if (g_ev == EV_READY && (was != EV_READY || had != g_evSizes)) { AskRecent(); if (!g_tabs.empty()) { Tab& t = C(); if (t.searching()) RunSearch(t); else AskSizes(t); } }
    if (g_ev != was) Redraw();
}
static void Largest(Tab& t) { t.stamp++; t.largest = 0; for (auto& e : t.items) if (e.size != UNKNOWN) t.largest = std::max(t.largest, e.size); }

// ---------- loading ----------
static void Cancel(Tab& t) { t.gen = ++g_gen & 0xFFF; if (!t.gen) t.gen = ++g_gen & 0xFFF; StopScan(); }
static void PruneDups(Tab& t) {        // after something was deleted: drop what's gone, and files that have no copy left
    std::map<unsigned, int> n; std::vector<char> here(t.items.size()); for (size_t i = 0; i < t.items.size(); i++) { here[i] = Exists(t.items[i].path()); n[t.items[i].group] += here[i]; }
    std::vector<Ent> v; std::vector<char> sel; for (size_t i = 0; i < t.items.size(); i++) if (here[i] && n[t.items[i].group] > 1) { v.push_back(std::move(t.items[i])); sel.push_back(0); }
    t.items = std::move(v); t.sel = std::move(sel); t.focus = t.anchor = -1; t.total = t.items.size(); Largest(t); Redraw();
}
static void Load(Tab& t, bool keep) {
    if (t.dups && keep) { if (!t.loading) PruneDups(t); return; }
    if (t.searching()) { t.stay = keep; RunSearch(t); return; }
    Cancel(t); t.busy = t.again = false; t.asked = GetTickCount64(); t.loading = true;
    if (!keep) { t.items.clear(); t.sel.clear(); t.focus = t.anchor = -1; t.scroll = t.to = 0; t.error.clear(); auto v = g_views.find(t.path); t.view = v == g_views.end() ? -1 : v->second; t.autoTiles = false; t.loaded = false; t.stamp++; }
    if (t.path.empty()) { t.stamp++; t.items = g_recent; t.sel.assign(t.items.size(), 0); t.total = t.items.size(); t.loading = false; t.loaded = true; t.error.clear(); DrivesAsync(); AskRecent(); }
    else ListAsync(t.path, t.gen, P.hidden, P.sort, P.desc);
    if (&t == &C()) SetWindowTextW(g_wnd, (Nice(t.path) + L" - " APP).c_str()); WatchAll();
    SetTimer(g_wnd, 7, 160, nullptr); Redraw();       // "Reading..." only shows when it takes a moment
}
static void RunSearch(Tab& t, bool more) {
    if (!t.searching()) { Load(t); return; }
    if (t.dups) { if (more) return; Cancel(t); t.items.clear(); t.sel.clear(); t.stamp++; t.focus = t.anchor = -1; t.scroll = t.to = 0; t.total = 0; t.more = t.busy = t.again = false; t.error.clear(); t.loading = true; t.loaded = true; t.dupStep = 0; t.dupN = 0; t.asked = GetTickCount64(); DupsAsync(t.path, t.gen); SetTimer(g_wnd, 7, 160, nullptr); Redraw(); return; }
    if (!more) { if (t.busy && g_ev == EV_READY && GetTickCount64() - t.asked < 2000) { t.again = true; return; } Cancel(t); t.error.clear(); }       // ask again once the running question is answered
    t.loading = true; t.asked = GetTickCount64(); const Kind& k = KINDS[t.kind]; bool here = !t.scope && !t.path.empty();
    if (g_ev != EV_READY && GetTickCount64() - g_evPoll > 1500) PollEv();
    if (g_ev == EV_READY) {
        wstring q = (here ? EvInside(t.path) : L"") + (t.kind == 1 ? L"folder: " : *k.exts ? wstring(L"ext:") + k.exts + L" " : L"") + (t.query.find_first_of(L"|<>") != wstring::npos ? L"<" + t.query + L">" : t.query);
        if (EvQuery(Q_SEARCH, t.gen, q, P.sort, P.desc, t.stay ? std::max<DWORD>(1000, (DWORD)t.items.size()) : 1000, more ? (DWORD)t.items.size() : 0)) { t.busy = true; SetTimer(g_wnd, 7, 160, nullptr); return; }
        g_ev = EvCheck();
    }
    if (more) { t.loading = false; return; }
    t.items.clear(); t.sel.clear(); t.focus = t.anchor = -1; t.total = 0; t.scroll = t.to = 0; t.more = false; t.stamp++;
    std::vector<wstring> roots; if (here) roots = {t.path}; else for (auto& d : g_drives) if (d.type == DRIVE_FIXED) roots.push_back(d.root);
    ScanAsync(roots, t.query, k.exts, t.gen); Redraw();
}
static void SetQuery(const wstring& q) {
    Tab& t = C(); if (t.query == q) return;
    if (t.dups) { StopDups(); t.dups = false; } bool was = t.searching(); t.query = q; if (!was) t.scope = t.path.empty() ? 1 : (int)P.scope;
    if (!t.searching()) { Load(t); return; }
    if (g_ev == EV_READY) RunSearch(t); else SetTimer(g_wnd, 5, 260, nullptr);
}
static void Remember(Tab& t) { if (!t.searching()) g_spots[t.path] = {t.to, t.focus >= 0 && t.focus < (int)t.items.size() ? t.items[t.focus].name : L""}; }
static void Navigate(const wstring& p0, bool push) {
    CloseField(false); g_quick = false; Tab& t = C(); wstring p = p0; if (p.size() == 2 && p[1] == L':') p += L'\\'; while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    Remember(t); wstring from = t.path; if (push && (p != t.path || t.searching())) { t.back.push_back(t.path); t.fwd.clear(); if (t.back.size() > 100) t.back.erase(t.back.begin()); }
    if (t.dups) StopDups(), t.dups = false; t.query.clear(); t.kind = 0; t.path = p; if (push) Visited(p); if (Parent(from) == p && !from.empty()) t.want = from.size() <= 3 ? from : Leaf(from);      // going up: stay on the folder we came out of
    Load(t); Restart(L"page", 0);
}
static void GoBack() { Tab& t = C(); if (t.searching()) { Navigate(t.path, false); return; } if (t.back.empty()) return; t.fwd.push_back(t.path); wstring p = t.back.back(); t.back.pop_back(); Navigate(p, false); }
static void GoForward() { Tab& t = C(); if (t.fwd.empty()) return; t.back.push_back(t.path); wstring p = t.fwd.back(); t.fwd.pop_back(); Navigate(p, false); }
static void GoUp() { Tab& t = C(); if (t.searching() || !t.path.empty()) Navigate(t.searching() ? t.path : Parent(t.path)); }
static void FocusOther() {      // the other half becomes the one in use; nothing moves on screen
    if (!g_other) return; CloseField(g_field == F_RENAME); Tab* me = &C(); int i = IndexOf(g_other); if (i < 0) { g_other = nullptr; return; }
    g_at = i; g_other = me; g_otherRight = !g_otherRight; SetWindowTextW(g_wnd, (Nice(C().path) + L" - " APP).c_str()); Redraw(); UpdateWindow(g_wnd);
}
static void Activate(int i) { i = std::clamp(i, 0, (int)g_tabs.size() - 1); if (g_other && g_tabs[i].get() == g_other) { FocusOther(); return; } CloseField(g_field == F_RENAME); g_quick = false; g_at = i; Tab& t = C(); if (!t.loaded && !t.loading) Load(t); else { WatchAll(); Load(t, true); } SetWindowTextW(g_wnd, (Nice(t.path) + L" - " APP).c_str()); Restart(L"page", 0); Redraw(); }
static void NewTab(const wstring& p, bool show = true) { auto t = std::make_unique<Tab>(); t->path = p; g_tabs.insert(g_tabs.begin() + std::min<size_t>(g_at + 1, g_tabs.size()), std::move(t)); if (show) Activate(g_at + 1); else Redraw(); }
static void CloseTab(int i) {
    if (g_tabs.size() == 1) { PostMessageW(g_wnd, WM_CLOSE, 0, 0); return; }
    g_closed.push_back(g_tabs[i]->path); if (g_closed.size() > 20) g_closed.erase(g_closed.begin());
    if (g_tabs[i]->dups) StopDups();
    CloseField(false); if (g_other) { bool active = i == g_at; Tab* keep = active ? g_other : &C(); g_other = nullptr; g_tabs.erase(g_tabs.begin() + i); if (active) { g_at = IndexOf(keep); Activate(g_at); } else { int was = IndexOf(keep); g_at = was; WatchAll(); Redraw(); } return; }
    g_tabs.erase(g_tabs.begin() + i); Activate(g_at > i || g_at == (int)g_tabs.size() ? g_at - 1 : g_at);
}
static void Split() {
    CloseField(g_field == F_RENAME); if (g_other) { g_other = nullptr; WatchAll(); Redraw(); return; }
    Tab* o = nullptr; if (g_tabs.size() > 1) o = g_tabs[(g_at + 1) % g_tabs.size()].get(); else { auto t = std::make_unique<Tab>(); t->path = C().path; o = t.get(); g_tabs.push_back(std::move(t)); }
    g_other = o; g_otherRight = true; if (!o->loaded && !o->loading) Load(*o); else Load(*o, true); WatchAll(); Redraw();
}
static void FindDups(const wstring& p) { if (p.empty()) { Toast(L"Open a folder or a drive first."); return; } auto t = std::make_unique<Tab>(); t->path = p; t->dups = true; g_tabs.insert(g_tabs.begin() + g_at + 1, std::move(t)); Activate(g_at + 1); }
void ViewChanged() { for (auto& t : g_tabs) t->stamp++; Redraw(); }
void FilesChanged() { for (auto& t : g_tabs) t->loaded = false; Load(C(), true); }

// ---------- doing things with files ----------
static void Open(int i, bool tab = false) {
    Tab& t = C(); if (i < 0 || i >= (int)t.items.size()) return; Ent e = t.items[i]; wstring p = e.path();
    if (e.folder()) { if (tab) NewTab(p, false); else Navigate(p); return; }
    if (wstring l = LinkTarget(p); !l.empty() && IsDir(l)) { if (tab) NewTab(l, false); else Navigate(l); return; }
    Later([p] { if (!OpenPath(p)) { if (GetLastError() == ERROR_NO_ASSOCIATION) OpenWith(p); else Toast(L"Windows couldn't open " + Leaf(p) + L".", true); } });
}
static void OpenPicked(bool tab = false) {
    Tab& t = C(); std::vector<int> v; for (int i = 0; i < (int)t.sel.size(); i++) if (t.sel[i]) v.push_back(i);
    if (v.size() == 1) { Open(v[0], tab); return; }
    if (v.size() > 15) { Toast(L"That's a lot at once. Pick 15 or fewer to open together.", true); return; }
    std::vector<wstring> dirs, files; for (int i : v) (t.items[i].folder() ? dirs : files).push_back(t.items[i].path());
    for (auto& d : dirs) NewTab(d, false);
    if (!files.empty()) Later([files] { for (auto& f : files) OpenPath(f); });
}
static wstring Count(size_t n) { return n == 1 ? L"1 item" : F(L"%d items", (int)n); }
static void DeletePicked(bool forever) {
    auto p = Picked(); if (p.empty()) return;
    wstring what = p.size() == 1 ? L"\x201C" + Leaf(p[0]) + L"\x201D" : Count(p.size());
    auto go = [p, forever] { Op o{Op::Delete, p}; o.forever = forever; RunOp(o); };
    if (forever) Question(L"Delete " + what + L" for good?", L"This skips the Recycle Bin. You can't get it back.", L"Delete for good", true, go);
    else if (P.askDelete) Question(L"Move " + what + L" to the Recycle Bin?", L"You can bring it back with Ctrl+Z.", L"Move to Recycle Bin", false, go);
    else go();
}
static void Copy(bool cut) { auto p = Picked(); if (p.empty()) return; ToClipboard(p, cut); g_cut.clear(); if (cut) g_cut.insert(p.begin(), p.end()); g_cutSeq = GetClipboardSequenceNumber(); Toast((cut ? L"Cut " : L"Copied ") + Count(p.size()) + L"."); }
static bool CanWriteHere() { Tab& t = C(); return !t.path.empty() && !t.searching(); }
static void Undo();
static void Paste() {
    std::vector<wstring> p; bool cut; if (!CanWriteHere()) { Toast(L"Open a folder first, then paste.", true); return; }
    if (!FromClipboard(p, cut)) { wstring made = SaveClipboard(C().path); if (made.empty()) { Toast(L"There's nothing to paste."); return; } g_undo.push_back({Op::Copy}); g_undoMade.push_back({{L"", made}}); C().wantMany.insert(made); Load(C(), true); Toast(Ext(made) == L".png" ? L"The picture you copied is now a file." : L"The text you copied is now a file.", false, L"Undo", Undo); return; }
    if (cut && !lstrcmpiW(Parent(p[0]).c_str(), C().path.c_str())) return;
    RunOp({cut ? Op::Move : Op::Copy, p, C().path}); if (cut && OpenClipboard(g_wnd)) { EmptyClipboard(); CloseClipboard(); g_cut.clear(); }
}
static void NewItem(bool folder) { if (CanWriteHere()) RunOp({folder ? Op::NewFolder : Op::NewFile, {}, C().path, folder ? L"New folder" : L"New text file.txt"}); }
static void Undo() {
    if (g_undo.empty()) { Toast(L"Nothing to undo."); return; }
    Op o = g_undo.back(); auto made = g_undoMade.back(); g_undo.pop_back(); g_undoMade.pop_back();
    if (o.kind == Op::Rename) { Op r{Op::Rename}; for (auto& [a, b] : made) { r.src.push_back(b); r.names.push_back(Leaf(a)); } r.undo = true; RunOp(r); }
    else if (o.kind == Op::Move) { std::map<wstring, std::vector<wstring>> by; for (auto& [a, b] : made) by[Parent(a)].push_back(b); for (auto& [d, l] : by) { Op r{Op::Move, l, d}; r.undo = true; RunOp(r); } }
    else if (o.kind == Op::Delete) { int n = RestoreDeleted(o.src); Toast(n ? L"Brought back " + Count(n) + L" from the Recycle Bin." : L"It isn't in the Recycle Bin anymore.", !n); Load(C(), true); }
    else { Op r{Op::Delete}; for (auto& m : made) r.src.push_back(m.second); r.undo = true; RunOp(r); }
}
static void Explorer(const wstring& d) { ShellExecuteW(g_wnd, nullptr, L"explorer.exe", d.empty() ? L"shell:MyComputerFolder" : d.back() == L'\\' ? d.c_str() : (L"\"" + d + L"\"").c_str(), nullptr, SW_SHOWNORMAL); }
static void Terminal(const wstring& d) { if ((INT_PTR)ShellExecuteW(g_wnd, nullptr, L"wt.exe", (L"-d \"" + d + (d.back() == L'\\' ? L"\\" : L"") + L"\"").c_str(), nullptr, SW_SHOWNORMAL) <= 32) ShellExecuteW(g_wnd, nullptr, L"powershell.exe", nullptr, d.c_str(), SW_SHOWNORMAL); }
static bool Pinned(const wstring& p) { for (auto& x : g_pins) if (!lstrcmpiW(x.c_str(), p.c_str())) return true; return false; }
static void SavePins() { P.pins.clear(); for (auto& x : g_pins) P.pins += x + L"|"; if (P.pins.empty()) P.pins = L"|"; SavePrefs(); }
static void Pin(const wstring& p) { if (Pinned(p)) std::erase_if(g_pins, [&](auto& x) { return !lstrcmpiW(x.c_str(), p.c_str()); }); else g_pins.push_back(p); SavePins(); Redraw(); }
static void SetView(int v) { Tab& t = C(); if (t.searching() || t.path.empty()) return; t.stamp++; g_views[t.path] = t.view = v; t.scroll = t.to = 0; Restart(L"page", 0); Reveal(t.focus); Redraw(); }
static void SetSort(int s) {
    if ((int)P.sort == s) P.desc = !P.desc; else { P.sort = s; P.desc = s == SORT_DATE || s == SORT_SIZE; }
    SavePrefs(); Tab& t = C(); if (t.path.empty() && !t.searching()) { SortEnts(t.items, P.sort, P.desc); SelNone(); t.stamp++; } else Load(t, true); for (auto& x : g_tabs) if (x.get() != &t) x->loaded = false; Redraw();
}
static POINT Screen(D2D1_POINT_2F p) { POINT q{LONG(p.x * g_ui / 96), LONG(p.y * g_ui / 96)}; ClientToScreen(g_wnd, &q); return q; }
static Entry Colours(const wstring& p) { Entry e{L"", L"Color", L"", [] {}, false}; e.colour = [p](int c) { ColourFolder(p, c); }; auto i = g_colours.find(Low(p)); e.now = i == g_colours.end() ? -1 : (int)i->second; return e; }
static void Zip() { auto p = Picked(); if (p.empty()) return; if (g_zipping) { Toast(L"One archive at a time, please. The last one is still being made."); return; } g_zipping = true; ZipAsync(p); Toast(L"Making a ZIP file\x2026"); }
static void FolderMenu(const wstring& p, D2D1_POINT_2F at) {      // for the sidebar and Home
    std::vector<Entry> m{{L"\xE8E5", L"Open", L"", [p] { Navigate(p); }}, {L"\xE8A7", L"Open in new tab", L"", [p] { NewTab(p); }}, {L"", L"", L"", {}}, {L"\xE8C8", L"Copy path", L"", [p] { CopyText(p); Toast(L"Path copied."); }}, {L"\xE756", L"Open terminal here", L"", [p] { Terminal(p); }}, {L"\xE8DA", L"Open in Windows Explorer", L"", [p] { Explorer(p); }}};
    if (p.size() > 3) m.push_back({Pinned(p) ? L"\xE77A" : L"\xE718", Pinned(p) ? L"Unpin from sidebar" : L"Pin to sidebar", L"", [p] { Pin(p); }}), m.push_back(Colours(p));
    m.push_back({L"", L"", L"", {}}); m.push_back({L"\xE946", L"Properties", L"", [p] { Later([p] { Properties({p}); }); }}); m.push_back({L"\xE712", L"More from Windows\x2026", L"", [p, at] { Later([p, at] { NativeMenu({p}, Parent(p), Screen(at), false); }); }});
    ShowMenu(m, at);
}
static void StartBatch();
static void Across(bool move) {     // from this half to the other
    auto p = Picked(); if (!g_other) { Toast(L"Turn on split view first (Ctrl+\\).", true); return; } if (p.empty()) { Toast(L"Select something first."); return; } if (g_other->path.empty() || g_other->searching()) { Toast(L"Open a folder on the other side first.", true); return; }
    if (Same(Parent(p[0]), g_other->path)) { Toast(L"Both sides show the same folder."); return; } RunOp({move ? Op::Move : Op::Copy, p, g_other->path});
}
static void SubMenu(const wstring& p, D2D1_POINT_2F at) {       // the folders inside p, from an arrow in the path bar
    std::vector<wstring> v; if (p.empty()) for (auto& d : g_drives) v.push_back(d.root);
    else { WIN32_FIND_DATAW d; int seen = 0; HANDLE h = FindFirstFileExW(Join(p, L"*").c_str(), FindExInfoBasic, &d, FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH); if (h != INVALID_HANDLE_VALUE) { do { wstring n = d.cFileName; DWORD a = d.dwFileAttributes; if (a & FILE_ATTRIBUTE_DIRECTORY && n != L"." && n != L".." && (P.hidden || !(a & FILE_ATTRIBUTE_HIDDEN))) v.push_back(Join(p, n)); } while (FindNextFileW(h, &d) && ++seen < 5000); FindClose(h); } }
    if (v.empty()) { Toast(L"No folders in there."); return; }
    if (!p.empty()) { std::vector<Ent> e; for (auto& x : v) { Ent q; q.name = Leaf(x); q.dir = p; e.push_back(q); } SortEnts(e, 0, false); for (size_t i = 0; i < e.size(); i++) v[i] = e[i].path(); }
    RECT c; GetClientRect(g_wnd, &c); size_t most = (size_t)std::max(4.f, (c.bottom * 96 / g_ui - at.y - 60) / 32), n = v.size(); std::vector<Entry> m; for (size_t i = 0; i < n && i < most; i++) { wstring x = v[i]; m.push_back({L"\xE8B7", Nice(x), L"", [x] { Navigate(x); }}); }
    if (n > most) m.push_back({L"", F(L"and %d more", int(n - most)), L"", {}, false}); ShowMenu(m, at);
}
static void ItemMenu(D2D1_POINT_2F at) {
    Tab& t = C(); auto p = Picked(); int one = OnlyOne(); std::vector<Entry> m;
    if (p.empty()) {
        if (t.path.empty() || t.searching()) return;
        wstring d = t.path;
        m = {{L"\xE8F4", L"New folder", L"Ctrl+Shift+N", [] { NewItem(true); }}, {L"\xE8A5", L"New text file", L"", [] { NewItem(false); }}, {L"", L"", L"", {}}, {L"\xE77F", L"Paste", L"Ctrl+V", Paste, ClipboardHasFiles() || IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(CF_UNICODETEXT)}, {L"\xE7A7", L"Undo", L"Ctrl+Z", Undo, !g_undo.empty()}, {L"", L"", L"", {}},
             {L"\xF168", P.group ? L"Stop grouping" : L"Show in groups", L"Ctrl+G", [] { P.group = !P.group; SavePrefs(); C().stamp++; Redraw(); }}, {L"\xE890", P.hidden ? L"Hide hidden files" : L"Show hidden files", L"Ctrl+H", [] { P.hidden = !P.hidden; SavePrefs(); FilesChanged(); }}, {L"\xE72C", L"Reload", L"F5", [] { Load(C(), true); }}, {L"\xE8C8", L"Find duplicates in here", L"", [d] { FindDups(d); }}, {L"", L"", L"", {}},
             {L"\xE756", L"Open terminal here", L"", [d] { Terminal(d); }}, {L"\xE8DA", L"Open in Windows Explorer", L"", [d] { Explorer(d); }}, {L"\xE8C8", L"Copy path", L"", [d] { CopyText(d); Toast(L"Path copied."); }}, {L"\xE946", L"Properties", L"", [d] { Later([d] { Properties({d}); }); }}, {L"\xE712", L"More from Windows\x2026", L"", [d, at] { Later([d, at] { NativeMenu({}, d, Screen(at), true); }); }}};
        ShowMenu(m, at); return;
    }
    bool dir = one >= 0 && t.items[one].folder(); wstring first = p[0], here = t.searching() || t.path.empty() ? L"" : t.path;
    m.push_back({dir ? L"\xE8B7" : L"\xE8E5", L"Open", L"Enter", [] { OpenPicked(); }});
    if (dir) m.push_back({L"\xE8A7", L"Open in new tab", L"", [first] { NewTab(first); }});
    if (one >= 0 && !dir) m.push_back({L"\xE7AC", L"Open with\x2026", L"", [first] { Later([first] { OpenWith(first); }); }});
    if (t.searching() || t.path.empty()) m.push_back({L"\xE838", L"Go to its folder", L"", [first] { Navigate(Parent(first)); C().want = Leaf(first); }, one >= 0});
    m.push_back({L"", L"", L"", {}}); m.push_back({L"\xE8C6", L"Cut", L"Ctrl+X", [] { Copy(true); }}); m.push_back({L"\xE8C8", L"Copy", L"Ctrl+C", [] { Copy(false); }});
    m.push_back({L"\xE71B", p.size() > 1 ? L"Copy paths" : L"Copy path", L"Ctrl+Shift+C", [p] { wstring s; for (auto& x : p) s += (s.empty() ? L"" : L"\r\n") + x; CopyText(s); Toast(L"Path copied."); }});
    if (g_other) { m.push_back({L"\xE8AB", L"Copy to the other side", L"F7", [] { Across(false); }}); m.push_back({L"\xE8DE", L"Move to the other side", L"F8", [] { Across(true); }}); }
    m.push_back({L"", L"", L"", {}}); m.push_back({L"\xE8AC", L"Rename", L"F2", [one] { if (one >= 0) StartRename(one); else StartBatch(); }}); m.push_back({L"\xE74D", L"Delete", L"Del", [] { DeletePicked(false); }});
    if (one >= 0 && !dir && Archive(first)) m.push_back({L"\xE7B8", L"Unpack here", L"", [first] { UnzipAsync(first); Toast(L"Unpacking\x2026"); }}); else m.push_back({L"\xE7B8", L"Make a ZIP file", L"", Zip});
    if (one >= 0 && !dir) m.push_back({L"\xE8D7", L"Copy SHA-256 checksum", L"", [first] { HashAsync(first); Toast(L"Reading the file\x2026"); }}); if (dir) m.push_back({L"\xE8C8", L"Find duplicates in here", L"", [first] { FindDups(first); }});
    m.push_back({L"", L"", L"", {}}); if (dir) { m.push_back(Colours(first)); m.push_back({L"\xE718", Pinned(first) ? L"Unpin from sidebar" : L"Pin to sidebar", L"", [first] { Pin(first); }}); m.push_back({L"\xE756", L"Open terminal here", L"", [first] { Terminal(first); }}); m.push_back({L"\xE8DA", L"Open in Windows Explorer", L"", [first] { Explorer(first); }}); }
    m.push_back({L"\xE946", L"Properties", L"Alt+Enter", [p] { Later([p] { Properties(p); }); }}); m.push_back({L"\xE712", L"More from Windows\x2026", L"", [p, here, at] { Later([p, here, at] { NativeMenu(p, here, Screen(at), false); }); }});
    ShowMenu(m, at);
}

// ---------- rename ----------
static wstring Shown(const Ent& e) { if (P.ext || e.folder()) return e.name; wstring x = Ext(e.name); return x.empty() ? e.name : e.name.substr(0, e.name.size() - x.size()); }
static void StartRename(int i) {
    Tab& t = C(); if (i < 0 || i >= (int)t.items.size()) return; Reveal(i); t.scroll = t.to; const Ent& e = t.items[i];
    g_renaming = i; g_renamePath = e.path(); wstring x = e.folder() ? L"" : Ext(e.name); OpenField(F_RENAME, e.name, 0, int(e.name.size() - x.size()));
}
static void CloseField(bool commit) {
    if (g_field == F_NONE) return;
    Field f = g_field; wstring s = EditText(); if (f == F_BATCH) { g_batch.reset(); } if (f == F_JUMP) g_jump.reset(); g_field = F_NONE; bool had = GetFocus() == g_edit; ShowWindow(g_edit, SW_HIDE); if (had) SetFocus(g_wnd);
    if (f == F_RENAME) {
        wstring p = g_renamePath; g_renaming = -1; while (!s.empty() && (s.back() == L' ' || s.back() == L'.')) s.pop_back(); while (!s.empty() && s[0] == L' ') s.erase(0, 1);
        if (commit && !s.empty() && s != Leaf(p)) { if (s.find_first_of(L"\\/:*?\"<>|") != wstring::npos) Toast(L"A name can't contain  \\ / : * ? \" < > |", true); else { RunOp({Op::Rename, {p}, L"", s}); } }
    } else if (f == F_PATH && commit) {
        s.erase(std::remove(s.begin(), s.end(), L'"'), s.end()); wchar_t b[4096]; if (DWORD n = ExpandEnvironmentStringsW(s.c_str(), b, 4096); n && n <= 4096) s = b;
        while (!s.empty() && s[0] == L' ') s.erase(0, 1);
        while (!s.empty() && s.back() == L' ') s.pop_back();
        std::replace(s.begin(), s.end(), L'/', L'\\'); if (s.size() == 2 && s[1] == L':') s += L'\\';
        if (s.empty()) Navigate(L""); else if (IsDir(s)) Navigate(s); else if (Exists(s)) { Navigate(Parent(s)); C().want = Leaf(s); }
        else if (EditText().find(L":") > 1 && EditText().find(L":") != wstring::npos) { wstring u = EditText(); Later([u] { if (!OpenPath(u, L"C:\\")) Toast(L"Windows couldn't open that.", true); }); }
        else Toast(L"There's nothing at " + s, true);
    }
    Redraw();
}
static std::vector<wstring> BatchNames(const std::vector<wstring>& p, const wstring& pat) {
    std::vector<wstring> o; int n = 1; wstring w = pat.find(L'#') == wstring::npos && p.size() > 1 ? pat + L" #" : pat; size_t digits = std::count(w.begin(), w.end(), L'#'); (void)digits;
    for (auto& x : p) {
        wstring base = Leaf(x), e = IsDir(x) ? L"" : base.substr(base.size() - Ext(base).size()), s; base.resize(base.size() - e.size());
        for (size_t i = 0; i < w.size(); i++) if (w[i] == L'#') { size_t c = 0; while (i < w.size() && w[i] == L'#') c++, i++; i--; wstring d = std::to_wstring(n); while (d.size() < c) d = L"0" + d; s += d; } else if (w[i] == L'*') s += base; else s += w[i];
        o.push_back(s + e); n++;
    }
    return o;
}
static void StartBatch() { auto p = Picked(); if (p.size() < 2) return; wstring b = Leaf(p[0]); b = b.substr(0, b.size() - Ext(b).size()); g_batch.reset(new Batch{p, b + L" #"}); Restart(L"ask", 0); OpenField(F_BATCH, g_batch->pattern, 0, -1); }
static void RunBatch() {
    auto b = std::move(g_batch); if (g_field == F_BATCH) { g_field = F_NONE; ShowWindow(g_edit, SW_HIDE); SetFocus(g_wnd); } if (!b) return; auto n = BatchNames(b->paths, b->pattern);
    for (auto& x : n) if (x.find_first_of(L"\\/:*?\"<>|") != wstring::npos || x.empty()) { Toast(L"A name can't contain  \\ / : ? \" < > |", true); return; }
    Op o{Op::Rename, b->paths}; o.names = n; RunOp(o);
}
static void FocusSearch() { if (g_settings) g_settings = false; OpenField(F_SEARCH, C().query, 0, -1); }
static void EmptyBin() { Question(L"Empty the Recycle Bin?", L"Everything in it is deleted for good, on every drive.", L"Empty it", true, [] { Later([] { SHQUERYRBINFO q{sizeof q}; if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &q)) && !q.i64NumItems) { Toast(L"The Recycle Bin is already empty."); return; } if (SUCCEEDED(SHEmptyRecycleBinW(g_wnd, nullptr, SHERB_NOCONFIRMATION))) Toast(L"The Recycle Bin is empty. " + Bytes((double)q.i64Size) + L" freed."); else Toast(L"Windows couldn't empty the Recycle Bin.", true); DrivesAsync(); }); }); }
// ---------- the command box: folders, commands and, with Everything, any file ----------
static int Match(const wstring& name, const wstring& q) {       // 0 no, higher is better
    if (q.empty()) return 1; wstring n = Low(name); auto at = n.find(q); if (at == 0) return 1000 - (int)std::min<size_t>(n.size(), 200); if (at != n.npos) return (at && !iswalnum(n[at - 1]) ? 800 : 600) - (int)std::min<size_t>(n.size(), 200);
    size_t i = 0; int parts = 0; bool run = false; for (size_t k = 0; k < n.size() && i < q.size(); k++) { bool start = !k || !iswalnum(n[k - 1]); if (n[k] == q[i] && (run || start)) { if (!run) parts++; run = true; i++; } else run = false; } return i == q.size() ? 300 - parts * 20 : 0;       // "nf" finds New folder
}
static void OpenJump() {
    if (g_settings) g_settings = false; g_quick = false; g_menu.clear(); auto j = std::make_unique<Jumper>(); auto& v = j->all; std::set<wstring> had;
    auto folder = [&](const wstring& p, int bonus) { if (had.insert(Low(p)).second) v.push_back({nullptr, 0, Nice(p), p.size() <= 3 ? L"" : Parent(p), [p] { Navigate(p); }, p, bonus}); };
    for (size_t i = 0; i < g_visits.size(); i++) folder(g_visits[i].path, 90 - (int)std::min<size_t>(i, 60)); for (auto& p : g_pins) folder(p, 40); for (auto& d : g_drives) folder(d.root, 30); for (auto& p : g_knownPaths) if (!p.empty()) folder(p, 20);
    auto cmd = [&](const wchar_t* g, const wchar_t* n, const wchar_t* k, std::function<void()> f) { v.push_back({g, T.acc, n, k, std::move(f), L"", 10}); }; wstring here = C().path;
    cmd(L"\xE80F", L"Home", L"", [] { Navigate(L""); }); cmd(L"\xE89F", g_other ? L"Close split view" : L"Split view", L"Ctrl+\\", Split); cmd(L"\xE8C8", L"Find duplicates in this folder", L"", [here] { FindDups(here); }); cmd(L"\xE710", L"New tab", L"Ctrl+T", [] { NewTab(L""); }); cmd(L"\xE8F4", L"New folder", L"Ctrl+Shift+N", [] { NewItem(true); }); cmd(L"\xE8A5", L"New text file", L"", [] { NewItem(false); });
    cmd(L"\xE8FD", L"View as a list", L"Ctrl+1", [] { SetView(0); }); cmd(L"\xECA5", L"View as tiles", L"Ctrl+2", [] { SetView(1); }); cmd(L"\xF158", L"View as a size map", L"Ctrl+3", [] { SetView(2); }); cmd(L"\xF168", P.group ? L"Stop grouping" : L"Show in groups", L"Ctrl+G", [] { P.group = !P.group; SavePrefs(); ViewChanged(); }); cmd(L"\xE890", P.hidden ? L"Hide hidden files" : L"Show hidden files", L"Ctrl+H", [] { P.hidden = !P.hidden; SavePrefs(); FilesChanged(); });
    cmd(L"\xE90D", P.preview ? L"Hide the preview" : L"Show the preview", L"Ctrl+P", [] { P.preview = !P.preview; SavePrefs(); Redraw(); }); cmd(L"\xE756", L"Open terminal here", L"", [here] { if (!here.empty()) Terminal(here); }); cmd(L"\xE8DA", L"Open in Windows Explorer", L"", [here] { Explorer(here); }); cmd(L"\xE7A7", L"Undo", L"Ctrl+Z", Undo); cmd(L"\xE74D", L"Empty the Recycle Bin", L"", EmptyBin); cmd(L"\xE713", L"Settings", L"", [] { g_settings = true; Restart(L"page", 0); Redraw(); });
    for (auto& t : Themes()) v.push_back({L"\xE790", t.accent, wstring(L"Theme: ") + t.name, L"", [&t] { UseTheme(t); }, L"", 0});
    g_jump = std::move(j); Restart(L"ask", 0); JumpFilter(); OpenField(F_JUMP, L"", 0, 0);
}
static void JumpFilter() {
    if (!g_jump) return; auto& j = *g_jump; wstring q = Low(g_field == F_JUMP ? EditText() : L""); while (!q.empty() && q.back() == L' ') q.pop_back(); std::vector<std::pair<int, const Jump*>> hit; std::set<wstring> had;
    for (auto& x : j.all) { if (q.empty() && x.bonus < 10) continue; int m = Match(x.name, q); if (m) hit.push_back({m + x.bonus, &x}); }
    std::stable_sort(hit.begin(), hit.end(), [](auto& a, auto& b) { return a.first > b.first; }); j.shown.clear(); size_t folders = 0; for (auto& [m, x] : hit) { if (j.shown.size() >= (q.empty() ? 9u : j.found.empty() ? 9u : 5u)) break; if (q.empty() && !x->folder.empty() && ++folders > 5) continue; j.shown.push_back(*x); if (!x->folder.empty()) had.insert(Low(x->folder)); }
    if (!q.empty()) for (auto& e : j.found) { if (j.shown.size() >= 9) break; wstring p = e.path(); if (!had.insert(Low(p)).second) continue; bool dir = e.folder(); Jump x{dir ? nullptr : L"\xE8A5", KindColour(Ext(e.name)), e.name, e.dir, {}, dir ? p : L"", 0}; if (dir) x.act = [p] { Navigate(p); }; else x.act = [p] { Navigate(Parent(p)); C().want = Leaf(p); }; j.shown.push_back(std::move(x)); }
    j.pick = std::clamp(j.pick, 0, std::max(0, (int)j.shown.size() - 1)); Redraw();
}
static void JumpTyped() { if (!g_jump) return; g_jump->pick = 0; wstring q = EditText(); if (q.size() < 2) g_jump->found.clear(); else if (g_ev == EV_READY) EvQuery(Q_JUMP, g_jump->gen = (g_jump->gen + 1) & 0xFFF, q + L" !\\$Recycle.Bin\\ !\\Windows\\ !\\AppData\\ !\\ProgramData\\ !\\node_modules\\ !\\.git\\ !ext:tmp;log", SORT_DATE, true, 300); JumpFilter(); }
static void JumpGo(int i) { if (!g_jump || i < 0 || i >= (int)g_jump->shown.size()) return; auto f = g_jump->shown[i].act; CloseField(false); g_jump.reset(); if (f) f(); Redraw(); }
static void EditPath() { if (g_settings) g_settings = false; OpenField(F_PATH, C().path, 0, -1); }

// ---------- drawing: small pieces ----------
static void Tool(const wchar_t* glyph, D2D1_RECT_F r, const wchar_t* key, std::function<void()> act, bool on = true, bool lit = false) {
    float h = Ease(wstring(L"tool") + key, on && In(r) ? 1.f : 0.f); if (lit) Fill(r, T.panel, 8, T.panelAlpha); if (h > 0) Fill(r, T.hi, 8, h);
    Text(glyph, r, fIcon, !on ? Mix(T.bg, T.text, .28f) : lit ? T.acc : T.text, 1); if (on) Add(r, H_ACT, 0, std::move(act));
}
static void Chevron(float x, float y, UINT32 c) { Line({x - 2, y - 4}, {x + 2, y}, c, 1.4f); Line({x + 2, y}, {x - 2, y + 4}, c, 1.4f); }
static void Cross(float x, float y, UINT32 c, float s = 4) { Line({x - s, y - s}, {x + s, y + s}, c, 1.4f); Line({x + s, y - s}, {x - s, y + s}, c, 1.4f); }
static void FolderArt(const wstring& p, D2D1_RECT_F r, float a = 1, bool paper = true, const std::shared_ptr<const Pixels>& peek = nullptr) { int k = r.right - r.left > 60 ? KnownAt(p) : -1; FolderPic(r, FolderColour(p), a, paper, k >= 0 ? KNOWN[k].glyph : nullptr, peek); }
static bool OwnPicture(const wstring& x) { return x == L".exe" || x == L".lnk" || x == L".url" || x == L".appref-ms" || x == L".ico"; }       // programs keep their own icon
static void ItemIcon(const Ent& e, D2D1_RECT_F r, bool big, float alpha) {
    if (e.folder()) { float in = (r.right - r.left) * (big ? .1f : .02f); FolderArt(e.path(), {r.left + in, r.top, r.right - in, r.bottom}, alpha, true, big ? Peek(e) : nullptr); return; }
    if (HasThumb(e)) if (auto p = Thumb(e, big ? int(CELL[P.tile] * g_ui / 96) : 96)) { if (big) DrawPicture(p, r, alpha, 7); else DrawCover(p, r, alpha, 5); return; }
    wstring x = Ext(e.name); float w = r.right - r.left, h = r.bottom - r.top, s = std::min(w, h);
    if (P.icons == 1 || OwnPicture(x)) if (auto p = FileIcon(e, big)) { float k = big ? s * .74f : s; DrawPicture(p, R((r.left + r.right - k) / 2, (r.top + r.bottom - k) / 2, k, k), alpha, 0, true); return; }
    float k = big ? s * .86f : s; FilePic(R((r.left + r.right) / 2 - k * .4f, (r.top + r.bottom - k) / 2, k * .8f, k), x, alpha);
}

static std::pair<wstring, D2D1_POINT_2F> g_tip;
static void SplitGlyph(D2D1_RECT_F r, UINT32 c) { float x = std::round((r.left + r.right) / 2), y = std::round((r.top + r.bottom) / 2); Edge(R(x - 7, y - 6, 14, 12), c, 2.5f, 1, 1.2f); Line({x, y - 5}, {x, y + 5}, c, 1.2f); }
// ---------- drawing: title bar with tabs ----------
static void DrawTitle(float w) {
    float bx = w - 138; struct { const wchar_t* k; float x; } b[] = {{L"min", bx}, {L"max", bx + 46}, {L"close", bx + 92}};
    for (int i = 0; i < 3; i++) {
        auto r = R(b[i].x, 0, 46, 34); bool hot = i == 1 ? g_hover_max : In(r); float h = Ease(wstring(L"cap") + b[i].k, hot ? 1.f : 0.f); if (h > 0) Fill(r, i == 2 ? 0xC42B1C : T.hi, 0, h);
        UINT32 c = i == 2 && hot ? 0xFFFFFF : g_active ? T.text : T.muted; float cx = std::round(b[i].x + 23), cy = 17; bool z = IsZoomed(g_wnd);
        if (i == 0) Fill(R(cx - 5, cy, 10, 1), c); else if (i == 1) { if (z) { Edge(R(cx - 5, cy - 3, 8, 8), c, 1.5f); Line({cx - 2.5f, cy - 5}, {cx + 4.5f, cy - 5}, c, 1); Line({cx + 4.5f, cy - 5}, {cx + 4.5f, cy + 2}, c, 1); } else Edge(R(cx - 5, cy - 5, 10, 10), c, 1.5f); } else { Line({cx - 4.5f, cy - 4.5f}, {cx + 4.5f, cy + 4.5f}, c, 1); Line({cx + 4.5f, cy - 4.5f}, {cx - 4.5f, cy + 4.5f}, c, 1); }
        if (i == 1) Add(r, H_MAX); else Add(r, H_ACT, 0, i ? [] { PostMessageW(g_wnd, WM_CLOSE, 0, 0); } : [] { ShowWindow(g_wnd, SW_MINIMIZE); });
    }
    int n = (int)g_tabs.size(); float room = bx - PAD - 44 - 24, tw = std::clamp(room / n, 48.f, 210.f), x = PAD;
    for (int i = 0; i < n; i++) {
        Tab& t = *g_tabs[i]; auto r = R(x, 7, tw - 6, 32); if (r.right > bx - 40) break; bool on = i == g_at && !g_settings, hot = In(r); wstring key = L"tab" + std::to_wstring((UINT_PTR)&t);
        float a = Ease(key, on ? 1.f : hot ? .5f : 0.f); if (a > 0) Fill(r, T.panel, 9, a * T.panelAlpha);
        float tx = r.left + 12; if (tw > 80) { if (t.dups) { Text(L"\xE8C8", R(tx, r.top, 18, 32), fIcon, T.acc); } else if (t.searching()) { Text(L"\xE721", R(tx, r.top, 18, 32), fIcon, T.muted); } else if (t.path.empty()) Text(L"\xE80F", R(tx, r.top, 18, 32), fIcon, T.muted); else FolderArt(t.path, R(tx, r.top + 8, 17, 16), 1, false); tx += 25; }
        Text(t.dups ? L"Duplicates in " + Nice(t.path) : t.searching() ? (t.query.empty() ? wstring(KINDS[t.kind].name) : L"\x201C" + t.query + L"\x201D") : Nice(t.path), {tx, r.top, r.right - (on || hot ? 28 : 8), r.bottom}, f12, on || &t == g_other ? T.text : T.muted); if (&t == g_other && !g_settings) Fill(R(r.left + 12, r.bottom - 3, r.right - r.left - 24, 2), T.acc, 1, .55f);
        Add(r, H_TAB, i, [i] { if (g_settings) { g_settings = false; } if (i != g_at) Activate(i); g_tabDrag = i; SetCapture(g_wnd); Redraw(); }, [i] { CloseTab(i); });
        if (!t.path.empty()) g_dropAt.push_back({r, t.path});
        if ((on || hot) && tw > 70) { auto c = R(r.right - 26, r.top + 6, 20, 20); if (In(c)) Fill(c, T.hi, 6); Cross(c.left + 10, c.top + 10, In(c) ? T.text : T.muted, 3.5f); Add(c, H_ACT, i, [i] { CloseTab(i); }); }
        x += tw;
    }
    auto p = R(x, 7, 32, 32); float h = Ease(L"newtab", In(p) ? 1.f : 0.f); if (h > 0) Fill(p, T.hi, 8, h); Line({p.left + 11, 23}, {p.left + 21, 23}, T.muted, 1.5f); Line({p.left + 16, 18}, {p.left + 16, 28}, T.muted, 1.5f); Add(p, H_ACT, 0, [] { g_settings = false; NewTab(P.newTab ? C().path : L""); });
}
static void DrawTools(float w) {
    Tab& t = C(); float y = 50, x = PAD; Tool(L"\xE700", R(x, y, 32, 32), L"side", [] { P.side = !P.side; SavePrefs(); Redraw(); }); x += 34;
    Tool(L"\xE72B", R(x, y, 32, 32), L"back", GoBack, !t.back.empty() || t.searching()); Tool(L"\xE72A", R(x + 34, y, 32, 32), L"fwd", GoForward, !t.fwd.empty()); Tool(L"\xE74A", R(x + 68, y, 32, 32), L"up", GoUp, !t.path.empty() || t.searching()); Tool(L"\xE72C", R(x + 102, y, 32, 32), L"reload", [] { Load(C(), true); });
    Tool(L"\xE713", R(w - PAD - 32, y, 32, 32), L"gear", [] { CloseField(false); g_settings = true; Restart(L"page", 0); Redraw(); });
    Tool(L"\xE90D", R(w - PAD - 66, y, 32, 32), L"prev", [] { P.preview = !P.preview; SavePrefs(); Redraw(); }, true, P.preview);
    { auto q = R(w - PAD - 100, y, 32, 32); Tool(L"", q, L"split", Split, true, g_other != nullptr); SplitGlyph(q, g_other ? T.acc : T.text); if (In(q)) g_tip = {g_other ? L"Close split view  (Ctrl+\\)" : L"Split view  (Ctrl+\\)", {q.left - 40, q.bottom + 18}}; }
    bool can = !t.searching() && !t.path.empty(); { int v = View(t); static const wchar_t* gl[] = {L"\xE8FD", L"\xECA5", L"\xF158"}; auto g = R(w - PAD - 100 - 8 - 98, y, 98, 32); Fill(g, T.panel, 9, T.panelAlpha * (can ? 1 : .5f));
        if (can) { float at = Ease(L"viewat", float(v), 18); Fill(R(g.left + 2 + at * 32, y + 2, 30, 28), Mix(T.panel, T.text, T.light ? .16f : .24f), 8); }
        for (int i = 0; i < 3; i++) { auto b = R(g.left + 1 + i * 32, y, 32, 32); Text(gl[i], b, fIcon, !can ? T.faint : i == v ? T.text : In(b) ? T.text : T.muted, 1); if (can) Add(b, H_ACT, 4 + i, [i] { SetView(i); }); } }
    float sw = std::clamp(w * .27f, 200.f, 340.f), sx = w - PAD - 100 - 8 - 98 - 8 - sw; auto s = R(sx, y, sw, 32);
    float left = SIDE + PAD * 2 - 8 < x + 142 ? x + 142 : SIDE + PAD + 8; auto c = R(left, y, sx - 8 - left, 32);

    // path
    Fill(c, T.panel, 9, T.panelAlpha); if (float f = Ease(L"fpath", g_field == F_PATH ? 1.f : 0.f); f > 0) Edge(c, T.acc, 9, f, 1.5f);
    Add(c, H_ACT, 0, EditPath);
    if (g_field == F_PATH) PlaceEdit({c.left + 12, c.top, c.right - 12, c.bottom}, T.panel);
    else {
        std::vector<std::pair<wstring, wstring>> seg; for (wstring p = t.path; !p.empty(); p = Parent(p)) seg.insert(seg.begin(), {Nice(p), p});
        float room = c.right - c.left - 48, all = 0; size_t from = 0; std::vector<float> ws; for (auto& g : seg) { ws.push_back(std::min(TextW(g.first, f13), 220.f) + 12); all += ws.back() + 14; }
        while (from + 1 < seg.size() && all > room) all -= ws[from++] + 14;
        float cx = c.left + 4; auto home = R(cx, y + 2, 32, 28); if (In(home)) Fill(home, T.hi, 7); Text(from ? L"\xE712" : L"\xE80F", home, fIcon, T.muted, 1); wstring hp = from ? seg[from - 1].second : L""; Add(home, H_CRUMB, 1000, [hp] { Navigate(hp); }, [hp] { NewTab(hp, false); }); cx += 34;
        if (seg.empty()) Text(L"Home", R(cx + 4, y, 200, 32), f13, T.text);
        for (size_t i = from; i < seg.size(); i++) {
            { wstring up = i ? seg[i - 1].second : L""; auto q = R(cx - 2, y + 3, 13, 26); if (In(q)) Fill(q, T.hi, 5); Chevron(cx + 4, y + 16, In(q) ? T.text : T.faint); Add(q, H_ACT, 2000 + (int)i, [up, q] { SubMenu(up, {q.left, q.bottom + 6}); }); } cx += 12; float ww = std::min(ws[i], c.right - cx - 6); if (ww < 12) break; auto r = R(cx, y + 2, ww, 28); bool last = i + 1 == seg.size(); if (In(r)) Fill(r, T.hi, 7);
            Text(seg[i].first, {r.left + 6, r.top, r.right - 2, r.bottom}, f13, last ? T.text : T.muted); wstring p = seg[i].second; Add(r, H_CRUMB, (int)i, [p] { if (p != C().path || C().searching()) Navigate(p); else EditPath(); }, [p] { NewTab(p, false); }); g_dropAt.push_back({r, p}); cx += ww + 2;
        }
        if (!seg.empty() && cx + 16 < c.right) { wstring in = t.path; auto q = R(cx - 2, y + 3, 13, 26); if (In(q)) Fill(q, T.hi, 5); Chevron(cx + 4, y + 16, In(q) ? T.text : T.faint); Add(q, H_ACT, 1999, [in, q] { SubMenu(in, {q.left, q.bottom + 6}); }); }
    }
    // search
    Fill(s, T.panel, 9, T.panelAlpha); if (float f = Ease(L"fsearch", g_field == F_SEARCH ? 1.f : 0.f); f > 0) Edge(s, T.acc, 9, f, 1.5f);
    Text(L"\xE721", R(s.left + 11, y, 18, 32), fIcon, g_ev == EV_READY ? T.acc : T.muted); Add(s, H_ACT, 1, FocusSearch);
    bool any = t.searching(); auto tr = D2D1_RECT_F{s.left + 36, y, s.right - (any ? 32 : 10), y + 32};
    if (g_field == F_SEARCH) PlaceEdit(tr, T.panel);
    else if (t.query.empty()) Text(g_ev == EV_READY ? L"Search with Everything" : L"Search", tr, f13, T.faint); else Text(t.query, tr, f13, T.text);
    if (any) { auto q = R(s.right - 30, y + 4, 24, 24); if (In(q)) Fill(q, T.hi, 7); Cross(q.left + 12, q.top + 12, In(q) ? T.text : T.muted); Add(q, H_ACT, 2, [] { bool f = g_field == F_SEARCH; if (f) { g_filling = true; SetWindowTextW(g_edit, L""); g_filling = false; } if (C().dups) StopDups(); C().dups = false; C().kind = 0; C().query.clear(); Load(C()); if (!f) CloseField(false); }); }
}

// ---------- drawing: sidebar ----------
static const wchar_t* DriveGlyph(const Drive& d) { return d.type == DRIVE_REMOVABLE ? L"\xE88E" : d.type == DRIVE_REMOTE ? L"\xE968" : d.type == DRIVE_CDROM ? L"\xE958" : L"\xEDA2"; }
static void Badge(D2D1_RECT_F r, const wchar_t* g, UINT32 c) { Fill(r, c, (r.right - r.left) * .27f); Text(g, r, fIcon, 0xFFFFFF, 1); }
static void Usage(D2D1_RECT_F r, const Drive& d) { Fill(r, T.line, 2); if (!d.total) return; float f = 1 - float(double(d.free) / d.total); f = Ease(L"use" + d.root, f, 8); auto u = r; u.right = u.left + std::max(4.f, (r.right - r.left) * f); Fill(u, f > .92f ? T.hot : T.acc, 2); }
static void DrawSide(float h) {
    auto c = R(PAD, TOP, SIDE - 4, h - TOP - PAD); Card(c); Tab& t = C(); if (g_sideScroll != g_sideTo) { g_sideScroll += (g_sideTo - g_sideScroll) * (1 - std::exp(-22 * g_dt)); if (std::abs(g_sideScroll - g_sideTo) < .4f) g_sideScroll = g_sideTo; else g_anim = true; }
    rt->PushAxisAlignedClip({c.left, c.top + 2, c.right, c.bottom - 2}, D2D1_ANTIALIAS_MODE_ALIASED); float x = c.left + 8, w = c.right - c.left - 16, y = c.top + 8 - g_sideScroll; Add(c, H_SIDE);
    auto row = [&](const wstring& name, const wstring& path, const wchar_t* glyph, UINT32 col, const Drive* d, std::function<void()> act = {}) {
        bool slim = SIDE < 120; float rh = d && !slim ? 44.f : 34.f; auto r = R(x, y, w, rh - 2); y += rh; if (r.bottom < c.top || r.top > c.bottom) return; bool on = !act && !lstrcmpiW(t.path.c_str(), path.c_str()) && !t.searching();
        float a = Ease(L"side" + path + name, on ? 1.f : In(r) ? .5f : 0.f); if (a > 0) Fill(r, T.hi, 8, a); if (g_dropping && In(r) && !path.empty()) Edge(r, T.acc, 8, 1, 1.5f);
        auto ib = R(r.left + 8, r.top + (d && !slim ? 10.f : 5.f), 22, 22); if (glyph) Badge(ib, glyph, col); else FolderArt(path, {ib.left, ib.top + 2, ib.right, ib.bottom - 1}, 1, false); if (slim && d && d->total) Ring({(ib.left + ib.right) / 2, (ib.top + ib.bottom) / 2}, 14.5f, 2, 1 - float(double(d->free) / d->total), T.acc, T.line);
        if (slim) { if (In(r)) g_tip = {name, {r.right + 14, (r.top + r.bottom) / 2}}; } else Text(name, {r.left + 40, r.top + (d ? 3 : 0), r.right - 8, d ? r.top + 23 : r.bottom}, f13, T.text);
        if (d && !slim) { if (d->total) { Usage(R(r.left + 40, r.top + 27, w - 52, 4), *d); } else Text(L"Empty", R(r.left + 40, r.top + 20, 100, 18), f11, T.faint); }
        wstring p = path; if (act) Add({r.left, std::max(r.top, c.top), r.right, std::min(r.bottom, c.bottom)}, H_ACT, 0, act); else { Add({r.left, std::max(r.top, c.top), r.right, std::min(r.bottom, c.bottom)}, H_CRUMB, 2000 + int(y), [p] { Navigate(p); }, [p] { NewTab(p, false); }); if (!p.empty()) g_dropAt.push_back({r, p}); }
    };
    auto title = [&](const wchar_t* s) { y += 8; if (SIDE < 120) { Fill(R(x + 6, y, w - 12, 1), T.line); y += 8; return; } Text(s, R(x + 8, y, w, 20), f11, T.faint); y += 24; };
    row(L"Home", L"", L"\xE80F", 0x8E8E93, nullptr);
    if (!g_pins.empty()) title(L"Pinned");
    for (auto& p : g_pins) { int k = KnownAt(p); row(Nice(p), p, k >= 0 ? KNOWN[k].glyph : nullptr, k >= 0 ? KNOWN[k].c : 0, nullptr); }
    if (P.sideDrives) { title(L"Drives"); } if (P.sideDrives) for (auto& d : g_drives) row(d.name, d.root, DriveGlyph(d), d.type == DRIVE_FIXED ? 0x636366 : 0x30B0C7, &d);
    y += 8; if (P.sideBin) row(L"Recycle Bin", L"", L"\xE74D", 0x8E8E93, nullptr, [] { Later([] { OpenPath(L"shell:RecycleBinFolder", L"C:\\"); }); });
    rt->PopAxisAlignedClip(); g_sideMax = std::max(0.f, y + g_sideScroll - c.top + 8 - (c.bottom - c.top)); g_sideTo = std::min(g_sideTo, g_sideMax);
}

// ---------- drawing: home ----------
static int HomeCols(float w) { return std::max(1, int((w - 24) / 232)); }
static int PinCols(float w) { return std::max(1, int((w - 24) / 128)); }
static std::vector<wstring> Often() { std::vector<wstring> v; for (auto& x : g_visits) { if (v.size() >= 8) break; if (x.count < 2 || x.path.size() <= 3) continue; bool pin = false; for (auto& p : g_pins) pin |= Same(p, x.path); if (!pin) v.push_back(x.path); } return v; }
static float HomeHead(float w) {
    int c = HomeCols(w), n = (int)g_drives.size(), k = (int)g_pins.size(), pc = PinCols(w);
    return 14 + (P.homeHello ? 126 : 0) + (P.homeDrives && n ? 44 + (n + c - 1) / c * 92.f : 0) + (P.homePins && k ? 44 + (k + pc - 1) / pc * 118.f : 0) + (P.homeOften && !Often().empty() ? 106 : 0) + (P.homeRecent ? 44 + (g_recent.empty() ? 70 : 0) : 0);
}
static void Hover(D2D1_RECT_F r, const wstring& key, float rad) { float a = Ease(key, In(r) ? 1.f : 0.f); Fill(r, T.hi, rad, .42f + .58f * a); if (a > 0) Edge(r, Mix(T.hi, T.text, .14f), rad, a); if (g_dropping && In(r)) Edge(r, T.acc, rad, 1, 1.5f); }
static void DrawHome(D2D1_RECT_F v, float scroll) {
    float w = v.right - v.left, y = v.top - scroll + 14; int c = HomeCols(w), i = 0; float cw = (w - 24 - (c - 1) * 10) / c;
    auto clip = [&](D2D1_RECT_F r) { r.top = std::max(r.top, v.top); r.bottom = std::min(r.bottom, v.bottom); return r; }; auto zone = [&](D2D1_RECT_F r, int id, const wstring& p) { r = clip(r); if (r.bottom <= r.top) return; Add(r, H_CRUMB, id, [p] { Navigate(p); }, [p] { NewTab(p, false); }); g_dropAt.push_back({r, p}); };
    if (P.homeHello) {
        SYSTEMTIME n; GetLocalTime(&n); static const wchar_t *days[] = {L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"}, *mo[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"};
        Text(n.wHour < 5 ? L"Good night" : n.wHour < 12 ? L"Good morning" : n.wHour < 18 ? L"Good afternoon" : L"Good evening", R(v.left + 18, y + 6, w - 36, 40), fBig, T.text); Text(F(L"%s, %d %s", days[n.wDayOfWeek % 7], n.wDay, mo[(n.wMonth - 1) % 12]), R(v.left + 18, y + 8, w - 36, 38), f13, T.muted, 2); 
        auto s = R(v.left + 14, y + 58, w - 28, 50); float a = Ease(L"hero", In(s) ? 1.f : 0.f); Fill(s, T.hi, 15, .75f + .25f * a); Edge(s, Mix(T.line, T.acc, .35f + .65f * a), 15, 1, 1.2f); Text(L"\xE721", R(s.left + 18, s.top, 20, 50), fIcon, T.acc);
        Text(g_ev == EV_READY ? L"Find anything on this PC" : L"Search your files", R(s.left + 50, s.top, w - 240, 50), f15, T.muted); if (g_ev == EV_READY) { float tw = TextW(L"Everything", f11) + 30; auto b = R(s.right - tw - 12, s.top + 13, tw, 24); Fill(b, T.acc, 12, .18f); rt->FillEllipse({{b.left + 13, b.top + 12}, 3, 3}, B(T.green)); Text(L"Everything", {b.left + 21, b.top, b.right, b.bottom}, f11, T.light ? T.acc : Mix(T.acc, 0xFFFFFF, .45f)); }
        if (auto z = clip(s); z.bottom > z.top) Add(z, H_ACT, 3, [] { FocusSearch(); }); y += 126;
    }
    if (P.homeDrives && !g_drives.empty()) {
        Text(L"Drives", R(v.left + 18, y + 8, w, 26), f15, T.text); y += 44; i = 0;
        for (auto& d : g_drives) {
            auto r = R(v.left + 12 + i % c * (cw + 10), y + i / c * 92, cw, 82); Hover(r, L"hd" + d.root, 14); float part = d.total ? 1 - float(double(d.free) / d.total) : 0, e = Ease(L"ring" + d.root, part, 5); D2D1_POINT_2F o{r.left + 42, r.top + 41};
            if (d.total) { Ring(o, 25, 6, e, part > .92f ? T.hot : part > .8f ? 0xFF9F0A : T.acc, T.line); Text(F(L"%.0f%%", part * 100), R(o.x - 25, o.y - 12, 50, 24), f11, T.text, 1); } else Badge(R(o.x - 14, o.y - 14, 28, 28), DriveGlyph(d), 0x30B0C7);
            Text(d.name, {r.left + 82, r.top + 18, r.right - 10, r.top + 40}, f13b, T.text); Text(d.total ? Bytes((double)d.free) + L" free of " + Bytes((double)d.total) : L"Nothing in it", {r.left + 82, r.top + 40, r.right - 10, r.top + 60}, f11, T.muted); zone(r, 3000 + i, d.root); i++;
        }
        y += (i + c - 1) / c * 92;
    }
    if (P.homePins && !g_pins.empty()) {
        Text(L"Pinned", R(v.left + 18, y + 8, w, 26), f15, T.text); y += 44; i = 0; int pc = PinCols(w); float pw = (w - 24) / pc;
        for (auto& p : g_pins) {
            auto r = R(v.left + 12 + i % pc * pw, y + i / pc * 118, pw - 8, 110); float a = Ease(L"hp" + p, In(r) ? 1.f : 0.f); if (a > 0) Fill(r, T.hi, 14, a); if (g_dropping && In(r)) Edge(r, T.acc, 14, 1, 1.5f);
            float up = a * 3; FolderArt(p, R((r.left + r.right) / 2 - 38, r.top + 12 - up, 76, 64)); Text(Nice(p), {r.left + 6, r.top + 82, r.right - 6, r.bottom - 6}, f12, T.text, 1); zone(r, 4000 + i, p); i++;
        }
        y += (i + pc - 1) / pc * 118;
    }
    if (auto of = Often(); P.homeOften && !of.empty()) {
        Text(L"Folders you use most", R(v.left + 18, y + 8, w, 26), f15, T.text); y += 44; int n = std::min((int)of.size(), std::max(1, int((w - 24) / 190))); float ow = (w - 24 - (n - 1) * 10) / n; i = 0;
        for (auto& p : of) { if (i >= n) break; auto r = R(v.left + 12 + i * (ow + 10), y, std::min(ow, 280.f), 52); if (ow > 280) r = R(v.left + 12 + i * 290, y, 280, 52); Hover(r, L"of" + p, 13); FolderArt(p, R(r.left + 12, r.top + 11, 34, 30)); Text(Nice(p), {r.left + 56, r.top + 7, r.right - 8, r.top + 27}, f13b, T.text); Text(Parent(p), {r.left + 56, r.top + 26, r.right - 8, r.top + 44}, f11, T.muted); zone(r, 5000 + i, p); i++; }
        y += 62;
    }
    if (!P.homeRecent) return;
    Text(L"Changed recently", R(v.left + 18, y + 8, w, 26), f15, T.text); y += 44;
    if (g_recent.empty()) {
        if (g_ev == EV_READY) Text(L"Nothing yet.", R(v.left + 18, y, w, 24), f12, T.muted);
        else {
            const wchar_t* s = g_ev == EV_LOADING ? L"Everything is still reading your drives. This fills in by itself." : g_ev == EV_STOPPED ? L"Start Everything to see your newest files here and to search your whole PC instantly." : L"With Everything (free, voidtools.com) your newest files show up here and search becomes instant.";
            Text(s, R(v.left + 18, y, w - 36, 24), f12, T.muted);
            if (g_ev != EV_LOADING && y + 28 > v.top && y + 58 < v.bottom) { const wchar_t* l = g_ev == EV_STOPPED ? L"Start Everything" : L"Get Everything"; float bw = TextW(l, f12) + 28; auto r = R(v.left + 18, y + 30, bw, 30); Shine(r, Mix(T.acc, 0xFFFFFF, In(r) ? .28f : .16f), T.acc, 9); Text(l, r, f12, T.onAcc, 1);
                Add(r, H_ACT, 0, [] { if (g_ev == EV_STOPPED) { if (EvStart()) { P.startEv = 1; SavePrefs(); SetTimer(g_wnd, 6, 700, nullptr); Toast(L"Starting Everything. It will start together with Shelf from now on."); } else Toast(L"Windows couldn't start Everything.", true); } else Later([] { OpenPath(L"https://www.voidtools.com/downloads/", L"C:\\"); }); }); }
        }
    }
}
static void DrawRecent(int i, D2D1_RECT_F r) {
    Tab& t = C(); const Ent& e = t.items[i]; bool sel = t.sel[i]; auto b = D2D1_RECT_F{r.left, r.top, r.right - 10, r.bottom - 10}; if (sel) { Fill(b, T.sel, 14); Edge(b, T.acc, 14, .7f); } else Hover(b, L"rc" + e.path(), 14);
    auto pic = D2D1_RECT_F{b.left + 6, b.top + 6, b.right - 6, b.bottom - 50}; auto th = HasThumb(e) ? Thumb(e, 320) : nullptr; if (th) DrawCover(th, pic, 1, 10); else { Fill(pic, KindColour(Ext(e.name)), 10, T.light ? .10f : .13f); ItemIcon(e, {pic.left, pic.top + 12, pic.right, pic.bottom - 12}, true, 1); }
    Text(Shown(e), {b.left + 10, b.bottom - 45, b.right - 8, b.bottom - 25}, f12, T.text); Text(When(e.time, P.exactDates), {b.left + 10, b.bottom - 26, b.right - 8, b.bottom - 8}, f11, T.muted);
}

// ---------- drawing: the files ----------
struct Columns { float where, date, type, size; };     // left edges, 0 when there is no room
static Columns Cut(float w, bool where) {
    Columns c{}; float r = w - 12; r -= 108; c.size = r; if (P.colType && w > (where ? 900 : 560)) c.type = r -= 130; if (P.colDate && w > 420) c.date = r -= 128; if (where && w > 700) c.where = r -= (r - 60) * .45f; return c;
}
static float IconX() { return 18; }
static float NameX() { return ROW > 38 ? 60 : ROW < 32 ? 46 : 52; }
static float NameEnd(const Columns& c) { return (c.where ? c.where : c.date ? c.date : c.type ? c.type : c.size) - 12; }
static void DrawRow(int i, D2D1_RECT_F r, const Columns& c, bool where) {
    Tab& t = C(); const Ent& e = t.items[i]; bool sel = t.sel[i], hot = In(r) && In(g_list); auto b = D2D1_RECT_F{r.left + 8, r.top + 1, r.right - 8, r.bottom - 1};
    if (sel) { Fill(b, T.sel, 9); Fill(R(b.left + 4, b.top + 8, 3, b.bottom - b.top - 16), T.acc, 1.5f); } else if (hot) Fill(b, T.hi, 9, .75f); if (i == t.focus && !sel && GetFocus() == g_wnd) Edge(b, T.faint, 9, .7f);
    if (g_dropping && hot && e.folder()) Edge(b, T.acc, 9, 1, 1.5f);
    float a = (e.attr & FILE_ATTRIBUTE_HIDDEN) || (!g_cut.empty() && g_cut.count(e.path())) ? .5f : 1.f; float is = ROW > 38 ? 30.f : ROW < 32 ? 18.f : 23.f; ItemIcon(e, R(r.left + IconX(), r.top + (ROW - is) / 2, is, is), false, a); UINT32 nc = a < 1 ? T.muted : T.text;
    auto n = D2D1_RECT_F{r.left + NameX(), r.top, r.left + NameEnd(c), r.bottom};
    if (g_mainPane && g_field == F_RENAME && i == g_renaming) { auto q = D2D1_RECT_F{n.left - 6, r.top + 3, std::min(n.right, n.left + 420), r.bottom - 3}; Fill(q, T.panel, 6); Edge(q, T.acc, 6, 1, 1.5f); bool vis = q.top >= g_list.top - 4 && q.bottom <= g_list.bottom + 4; if (vis) PlaceEdit({q.left + 6, q.top, q.right - 6, q.bottom}, T.panel); else ShowWindow(g_edit, SW_HIDE); }
    else Text(Shown(e), n, f13, nc);
    auto col = [&](float x, float ww, const wstring& s, UINT32 k) { Text(s, R(r.left + x, r.top, ww, ROW), f12, k); };
    UINT32 m = sel ? Mix(T.sel, T.text, .72f) : T.muted;
    if (where && c.where) col(c.where, (c.date ? c.date : c.type ? c.type : c.size) - c.where - 14, e.dir, m);
    if (c.date) col(c.date, 122, When(e.time, P.exactDates), m);
    if (c.type) col(c.type, 122, TypeName(e), m);
    if (c.size && e.size != UNKNOWN) {
        if (P.bars && ROW > 30 && t.largest && !t.searching() && !t.path.empty() && e.size) { float f = (float)std::sqrt(double(e.size) / t.largest); float by = (r.top + r.bottom) / 2; Fill(R(r.left + c.size, by + 8, 90, 3), T.line, 1.5f, .55f); Fill(R(r.left + c.size, by + 8, std::max(3.f, 90 * f), 3), e.folder() ? FolderColour(e.path()) : KindColour(Ext(e.name)), 1.5f); Text(Bytes((double)e.size), R(r.left + c.size, by - 14, 90, 20), f12, m); }
        else Text(Bytes((double)e.size), R(r.left + c.size, r.top, 90, ROW), f12, m);
    }
}
static void DrawTile(int i, D2D1_RECT_F r) {
    Tab& t = C(); const Ent& e = t.items[i]; bool sel = t.sel[i], hot = In(r) && In(g_list); auto b = D2D1_RECT_F{r.left + 4, r.top + 3, r.right - 4, r.bottom - 3};
    float lift = Ease(L"tl" + e.name, hot ? 1.f : 0.f); if (sel) { Fill(b, T.sel, 12); Edge(b, T.acc, 12, .7f); } else if (lift > 0) Fill(b, T.hi, 12, .75f * lift); if (i == t.focus && !sel && GetFocus() == g_wnd) Edge(b, T.faint, 11, .7f); if (g_dropping && hot && e.folder()) Edge(b, T.acc, 11, 1, 1.5f);
    float a = (e.attr & FILE_ATTRIBUTE_HIDDEN) || (!g_cut.empty() && g_cut.count(e.path())) ? .5f : 1.f; { float up = 2.5f * lift; ItemIcon(e, {b.left + 8 - up, b.top + 8 - up * 1.4f, b.right - 8 + up, b.bottom - 42 + up * .4f}, true, a); }
    if (g_mainPane && g_field == F_RENAME && i == g_renaming) { auto q = D2D1_RECT_F{b.left + 4, b.bottom - 36, b.right - 4, b.bottom - 10}; Fill(q, T.panel, 6); Edge(q, T.acc, 6, 1, 1.5f); PlaceEdit({q.left + 5, q.top, q.right - 5, q.bottom}, T.panel); }
    else Text(Shown(e), {b.left + 6, b.bottom - 38, b.right - 6, b.bottom - 5}, fTile, a < 1 ? T.muted : T.text, 1);
}
static void DrawBox(int i, D2D1_RECT_F r) {     // one item of the size map
    Tab& t = C(); const Ent& e = t.items[i]; float w = r.right - r.left, h = r.bottom - r.top; if (w < 3 || h < 3) return; auto b = D2D1_RECT_F{r.left + 1.5f, r.top + 1.5f, r.right - 1.5f, r.bottom - 1.5f}; w -= 3; h -= 3; if (w < 1 || h < 1) return;
    UINT32 c = e.folder() ? FolderColour(e.path()) : KindColour(Ext(e.name)); bool sel = t.sel[i], hot = In(b); float rad = std::min({10.f, w / 4, h / 4}); Shine(b, Mix(T.panel, c, hot ? .82f : .66f), Mix(T.panel, c, hot ? .62f : .46f), rad); if (sel) Edge(b, T.text, rad, 1, 2); if (hot) g_tip = {e.name + L"   " + Bytes((double)e.size), {g_mouse.x + 16, g_mouse.y + 18}};
    UINT32 tc = T.light ? 0x1C1C1E : 0xFFFFFF; if (w > 54 && h > 24) { bool ic = w > 110 && h > 60; if (ic) ItemIcon(e, R(b.left + 10, b.top + 10, 26, 26), false, 1); Text(Shown(e), R(b.left + (ic ? 43 : 8), b.top + (ic ? 8 : 3), w - (ic ? 50 : 12), 18), f12, tc); if (h > 44) Text(Bytes((double)e.size), R(b.left + (ic ? 43 : 8), b.top + (ic ? 24 : 19), w - 16, 16), f11, Mix(Mix(T.panel, c, .6f), tc, .78f)); }
}
static bool ShowPreview(float w) { Tab& t = C(); return P.preview && w > (g_other ? 1240 : 820) && !(Home(t) && !t.count()); }
static bool g_band; static D2D1_POINT_2F g_from;     // rubber band, its start in list coordinates
static void DrawFiles(D2D1_RECT_F c, float h) {
    OpenStrip(h); Tab& t = C(); Card(c); bool home = t.path.empty() && !t.searching(), tiles = Tiles(t), map = Map(t), narrow = c.right - c.left < 440; float y = c.top;
    if (g_other) {      // each half says which folder it is
        FolderArt(t.path, R(c.left + 16, y + 11, 20, 18), 1, false); wstring n = t.dups ? L"Duplicates in " + Nice(t.path) : t.searching() ? L"Search" : Nice(t.path); float nw = std::min(TextW(n, f13b), (c.right - c.left) * .6f); Text(n, R(c.left + 44, y + 5, nw + 2, 30), f13b, g_mainPane ? T.text : T.muted);
        if (t.path.size() > 3) Text(Parent(t.path), {c.left + 56 + nw, y + 5, c.right - 14, y + 35}, f11, T.faint); y += 34;
    }
    if (t.dups) {
        uint64_t win = 0; int sets = 0; for (size_t i = 0; i < t.items.size(); i++) { if (i && t.items[i].group == t.items[i - 1].group) win += t.items[i].size; else sets++; }
        wstring s = t.loading ? (t.dupStep ? F(L"Comparing files\x2026 %d%%", (int)t.dupN) : F(L"Looking through the folder\x2026 %d files so far", (int)t.dupN)) : sets ? Bytes((double)win) + F(L" to free up, in %d %s of copies", sets, sets == 1 ? L"set" : L"sets") : L"";
        const wchar_t* l = L"Select the extra copies"; float bw = TextW(l, f12) + 24; bool can = !t.loading && sets; Text(s, {c.left + 20, y + 10, c.right - (can ? bw + 30 : 16), y + 40}, f13, T.text);
        if (t.loading && t.dupStep) { Fill(R(c.left + 20, y + 42, c.right - c.left - 40, 3), T.line, 1.5f); Fill(R(c.left + 20, y + 42, std::max(3.f, (c.right - c.left - 40) * t.dupN / 100), 3), T.acc, 1.5f); }
        if (can) Btn(c.right - bw - 12, y + 25, l, [] { Tab& t = C(); SelNone(); for (size_t i = 1; i < t.items.size(); i++) t.sel[i] = t.items[i].group == t.items[i - 1].group; Toast(L"The oldest of each is left out. Delete moves the rest to the Recycle Bin."); Redraw(); });
        y += 48;
    } else
    if (t.searching()) {       // what kind, and where
        float x = c.left + 12; const wchar_t* here = t.path.empty() ? nullptr : L"This folder"; float sw = 0;
        if (here) sw = Seg(c.right - 12, y + 26, {here, L"Whole PC"}, t.scope, L"scope", [](int i) { C().scope = i; P.scope = i; SavePrefs(); RunSearch(C()); });
        for (int i = 0; i < 8; i++) { float bw = TextW(KINDS[i].name, f12) + 22; if (x + bw > c.right - sw - 24) break; auto r = R(x, y + 12, bw, 28); bool on = i == t.kind; float a = Ease(F(L"kind%d", i), on ? 1.f : 0.f); Fill(r, T.hi, 14, In(r) ? 1.f : .6f); if (a > 0) Fill(r, T.acc, 14, a); Text(KINDS[i].name, r, f12, on ? T.onAcc : T.text, 1); Add(r, H_ACT, 10 + i, [i] { Tab& t = C(); t.kind = i; RunSearch(t); }); x += bw + 6; }
        y += 48;
    }
    Columns cols = Cut(c.right - c.left, t.searching() || home);
    if (!home) {
        struct { const wchar_t* n; float x, w; int s; } hs[] = {{L"Name", NameX(), 0, SORT_NAME}, {t.searching() ? L"Folder" : L"", cols.where, 0, -1}, {L"Changed", cols.date, 120, SORT_DATE}, {L"Type", cols.type, 120, SORT_TYPE}, {L"Size", cols.size, 90, SORT_SIZE}};
        if (tiles) { hs[2].x = 130; hs[3].x = 230; hs[4].x = 310; hs[0].x = 20; }
        if (map) { hs[0].x = hs[1].x = hs[2].x = hs[3].x = hs[4].x = 0; Text(L"Bigger box, bigger file. Open a folder to look inside.", R(c.left + 18, y + 8, c.right - c.left - 36, 24), f11, T.muted); }
        for (auto& k : hs) { if (!k.x || !*k.n) continue; float tw = TextW(k.n, f11); if (k.x + tw + 24 > c.right - c.left - (tiles && !narrow ? 120 : 0)) continue; bool on = k.s == (int)P.sort; auto r = R(c.left + k.x - 8, y + 8, tw + 30, 24); if (k.s >= 0 && In(r)) Fill(r, T.hi, 7); Text(k.n, R(c.left + k.x, y + 8, tw + 4, 24), f11, on ? T.text : T.muted); if (on) { float ax = c.left + k.x + tw + 10, ay = y + 20, d = P.desc ? 1.5f : -1.5f; Line({ax - 3, ay - d}, {ax, ay + d}, T.text, 1.3f); Line({ax, ay + d}, {ax + 3, ay - d}, T.text, 1.3f); } int s = k.s; if (s >= 0) Add(r, H_ACT, 30 + s, [s] { SetSort(s); }); }
        if (tiles && !narrow) { float sr = c.right - 12; Seg(sr, y + 20, {L"S", L"M", L"L"}, P.tile, L"tile", [](int i) { P.tile = i; SavePrefs(); Reveal(C().focus); Redraw(); }); }
        y += HEAD; Fill(R(c.left + 12, y, c.right - c.left - 24, 1), T.line);
    }
    g_list = {c.left, y + 1, c.right, c.bottom - 4}; t.to = std::clamp(t.to, 0.f, MaxScroll());
    if (t.scroll != t.to) { t.scroll = P.anim ? t.scroll + (t.to - t.scroll) * (1 - std::exp(-24 * g_dt)) : t.to; if (std::abs(t.scroll - t.to) < .5f) t.scroll = t.to; else g_anim = true; }
    Add(g_list, H_LIST); if (CanWriteHere()) g_dropAt.insert(g_dropAt.begin(), {g_list, t.path});
    float in = (1 - Ease(L"page", 1, 13)) * 14; rt->PushAxisAlignedClip(g_list, D2D1_ANTIALIAS_MODE_ALIASED);
    if (home) DrawHome(g_list, t.scroll - in);
    int n = (int)t.items.size(), first = 0, last = n; float lh = g_list.bottom - g_list.top;
    float top = ContentTop();
    if (map) MapOut(t, ListW(), lh); else if (home) { int k = Cols(); first = std::max(0, int((t.scroll - top) / CellH())) * k; last = P.homeRecent ? std::min(n, std::max(0, int((t.scroll + lh - top) / CellH() + 1)) * k) : 0; if (t.scroll + lh < top) last = 0; }
    else if (tiles) { int k = Cols(); first = std::max(0, int((t.scroll - 6) / CellH()) * k); last = std::min(n, int((t.scroll + lh) / CellH() + 1) * k); }
    else { Place(t); first = int(std::upper_bound(t.tops.begin(), t.tops.begin() + n, t.scroll - ROW) - t.tops.begin()); last = int(std::lower_bound(t.tops.begin(), t.tops.begin() + n, t.scroll + lh) - t.tops.begin());
        for (auto& [gy, name] : t.heads) { float ay = g_list.top + gy - t.scroll + in; if (ay < g_list.top - GROUP || ay > g_list.bottom) continue; float tw = TextW(name, f13b); Text(name, R(g_list.left + 20, ay + 8, tw + 4, GROUP - 10), f13b, T.acc); Fill(R(g_list.left + 34 + tw, ay + GROUP / 2 + 3, std::max(0.f, ListW() - tw - 56), 1), T.line); } }
    bool placed = g_field != F_RENAME || !g_mainPane;
    for (int i = first; i < last; i++) {
        auto r = Spot(i); if (map && r.right - r.left < 3) continue; r.left += g_list.left; r.right += g_list.left; r.top += g_list.top - t.scroll + (map ? 0 : in); r.bottom += g_list.top - t.scroll + (map ? 0 : in); if (g_mainPane && i == g_renaming) placed = true;
        if (map) DrawBox(i, r); else if (home) DrawRecent(i, r); else if (tiles) DrawTile(i, r); else DrawRow(i, r, cols, t.searching());
        auto z = r; if (!tiles && !map && !home) z.left += 8, z.right -= 8; if (home) z.right -= 10, z.bottom -= 10; z.top = std::max(z.top, g_list.top); z.bottom = std::min(z.bottom, g_list.bottom); if (z.bottom > z.top) { Add(z, H_ROW, i, {}, [i] { Open(i, true); }); if (t.items[i].folder()) g_dropAt.push_back({z, t.items[i].path()}); }
    }
    if (map && n && !t.largest) Text(g_evSizes ? L"Nothing here takes up any space." : L"The size map needs Everything running, with folder sizes on (see Settings > Search).", R(g_list.left + 20, g_list.top + lh * .4f, ListW() - 40, 26), f13, T.muted, 1);
    if (!placed && g_mainPane) ShowWindow(g_edit, SW_HIDE);
    if (t.searching() && t.more && !t.loading && t.scroll + lh * 2 > ContentH()) RunSearch(t, true);
    if (!n && !home) {
        bool wait = t.loading && GetTickCount64() - t.asked > 140; wstring s = !t.error.empty() ? t.error : t.dups ? (t.loading ? L"" : L"No duplicates in here. Every file is one of a kind.") : wait ? (t.searching() ? L"Searching\x2026" : L"Reading\x2026") : t.loading ? L"" : t.searching() ? L"Nothing found." : L"This folder is empty.";
        float my = g_list.top + lh * .36f; if (!s.empty()) { if (t.error.empty() && !wait && !t.searching()) FolderPic(R((g_list.left + g_list.right) / 2 - 44, my - 92, 88, 76), FolderColour(t.path), .55f, false); Text(s, R(g_list.left + 20, my, g_list.right - g_list.left - 40, 26), f13, T.muted, 1); }
        if (t.searching() && !t.dups && !t.loading && !t.scope && !t.path.empty()) { const wchar_t* l = L"Search the whole PC"; float bw = TextW(l, f12) + 24; Btn((g_list.left + g_list.right - bw) / 2, my + 48, l, [] { C().scope = 1; RunSearch(C()); }); }
    }
    if (g_band && g_mainPane) { float ox = g_list.left, oy = g_list.top - t.scroll; D2D1_RECT_F b{std::min(g_from.x + ox, g_mouse.x), std::min(g_from.y + oy, g_mouse.y), std::max(g_from.x + ox, g_mouse.x), std::max(g_from.y + oy, g_mouse.y)}; Fill(b, T.acc, 4, .16f); Edge(b, T.acc, 4, .8f); }
    rt->PopAxisAlignedClip();
    if (float mx = MaxScroll(); mx > 0) { float th = std::max(36.f, lh * lh / ContentH()), ty = g_list.top + t.scroll / mx * (lh - th - 6) + 3; auto r = R(g_list.right - 7, ty, 4, th), z = R(g_list.right - 12, ty, 12, th); bool hot = In(z) || g_mouse.x == -7; Fill(r, hot ? T.muted : T.faint, 2, .75f); Add(z, H_BLOCK, 1); }
}
static void DrawPanes(float w, float h) {
    g_panes = {PAD + SIDE + 4, TOP, w - PAD - (PREVIEW + 8) * Ease(L"prevw", ShowPreview(w) ? 1.f : 0.f, 18), h - PAD - FOOT + 4}; auto a = g_panes; float all = a.right - a.left;
    if (!g_other || all < 520 || IndexOf(g_other) < 0) { Tab* o = g_other; g_other = nullptr; DrawFiles(a, h); g_other = o; return; }
    float mid = std::round(a.left + (all - 8) * std::clamp(P.share / 100.f, 240 / all, 1 - 240 / all)); D2D1_RECT_F l{a.left, a.top, mid, a.bottom}, r{mid + 8, a.top, a.right, a.bottom}, mine = g_otherRight ? l : r, his = g_otherRight ? r : l;
    int at = g_at; size_t zones = g_zones.size(); g_at = IndexOf(g_other); g_mainPane = false; g_tag = L"2"; DrawFiles(his, h); g_tag.clear(); g_mainPane = true; g_at = at; g_zones.resize(zones); Add(his, H_PANE);
    DrawFiles(mine, h); Edge(mine, T.acc, 14, .55f, 1.3f);
    auto bar = R(mid, a.top, 8, a.bottom - a.top); Add(bar, H_SPLIT); if (In(bar) || g_splitDrag) Fill(R(mid + 2.5f, (a.top + a.bottom) / 2 - 24, 3, 48), T.acc, 1.5f);
}
static void DrawStatus(float w, float h) {
    Tab& t = C(); float y = h - FOOT - 4; wstring s; int k = t.count();
    if (k) { uint64_t b = 0; bool all = true; for (size_t i = 0; i < t.items.size(); i++) if (t.sel[i]) { if (t.items[i].size == UNKNOWN) all = false; else b += t.items[i].size; } s = (k == 1 ? L"1 selected" : F(L"%d selected", k)) + (b || all ? L"  \x00B7  " + Bytes((double)b) + (all ? L"" : L" without the folders") : L""); }
    else if (t.dups) s = t.loading ? L"" : Count(t.items.size());
    else if (t.searching()) { s = t.loading && t.items.empty() ? L"Searching\x2026" : F(L"%llu found", t.total) + (t.loading && g_ev != EV_READY ? L" so far\x2026" : L""); s += g_ev == EV_READY ? L"  \x00B7  Everything" : L"  \x00B7  looking through folders one by one"; }
    else if (!t.path.empty()) { s = Count(t.items.size()); for (auto& d : g_drives) if (!_wcsnicmp(d.root.c_str(), t.path.c_str(), 2) && d.total) s += L"  \x00B7  " + Bytes((double)d.free) + L" free"; }
    Text(s, R(PAD + SIDE + 16, y, w - SIDE - 40, 30), f12, T.faint);
}

// ---------- drawing: preview ----------
static const Ent* Looked() { Tab& t = C(); if (int i = OnlyOne(); i >= 0) return &t.items[i]; return nullptr; }
static void NeedDetail(const Ent& e) { wstring p = e.path() + std::to_wstring(e.time); if (g_detailFor != p) { g_detailFor = p; g_detail.reset(); DetailAsync(e); } }
static Detail* DetailOf(const Ent& e) { return g_detail && g_detail->path == e.path() ? g_detail.get() : nullptr; }
static void DrawPreview(float w, float h) {
    auto c = R(w - PAD - PREVIEW, TOP, PREVIEW, h - TOP - PAD); Card(c); const Ent* e = Looked(); float x = c.left + 16, iw = PREVIEW - 32, y = c.top + 16; Add(c, H_SIDE, 1);
    if (!e) {
        Tab& t = C(); int k = t.count(); if (k > 1) {
            int s = 0; for (size_t i = 0; i < t.items.size() && s < 3; i++) if (t.sel[i]) { D2D1_MATRIX_3X2_F o; rt->GetTransform(&o); D2D1_POINT_2F m{c.left + PREVIEW / 2, y + 90}; rt->SetTransform(D2D1::Matrix3x2F::Rotation((s - 1) * 9.f, m) * D2D1::Matrix3x2F::Translation((s - 1) * 26.f, std::abs(s - 1) * 5.f)); ItemIcon(t.items[i], R(m.x - 52, m.y - 62, 104, 124), true, 1); rt->SetTransform(o); s++; }
            Text(F(L"%d selected", k), R(x, y + 196, iw, 24), f15, T.text, 1); return;
        }
        auto& m = t.sum; if (m.stamp != t.stamp) {
            m.stamp = t.stamp; m.dirs = m.files = 0; m.bytes = 0; m.all = true; std::map<wstring, std::pair<uint64_t, UINT32>> k; for (auto& i : t.items) { (i.folder() ? m.dirs : m.files)++; if (i.size == UNKNOWN) { m.all = false; continue; } m.bytes += i.size; wstring x = Ext(i.name); auto& q = k[i.folder() ? L"Folders" : x == L".exe" || x == L".lnk" ? L"Programs" : KindName(x)]; q.first += i.size; q.second = i.folder() ? 0xFFFFFFFF : x == L".exe" || x == L".lnk" ? 0x64A0FF : KindColour(x); }
            static std::set<wstring> names; m.kinds.clear(); for (auto& [n, v] : k) if (v.first) m.kinds.push_back({v.first, {names.insert(n).first->c_str(), v.second}}); std::sort(m.kinds.begin(), m.kinds.end(), [](auto& a, auto& b) { return a.first > b.first; });
        }
        int dirs = m.dirs, files = m.files; uint64_t b = m.bytes; bool all = m.all;
        if (!t.searching() && !t.path.empty()) {
            FolderArt(t.path, R(x + 46, y + 10, iw - 92, 160)); y += 196; Text(Nice(t.path), R(x, y, iw, 22), f15, T.text); y += 28; Fill(R(x, y, iw, 1), T.line); y += 10;
            auto line = [&](const wchar_t* k, const wstring& v) { Text(k, R(x, y, 70, 20), f12, T.muted); Text(v, R(x + 74, y, iw - 74, 20), f12, T.text); y += 24; };
            line(L"Inside", F(L"%d %s, %d %s", dirs, dirs == 1 ? L"folder" : L"folders", files, files == 1 ? L"file" : L"files")); line(L"Size", Bytes((double)b) + (all || !dirs ? L"" : L" in files")); y += 8;
            if (!m.kinds.empty() && b) {
                float at = x, left = iw; size_t n = std::min<size_t>(m.kinds.size(), 6); auto col = [&](size_t i) { return m.kinds[i].second.second == 0xFFFFFFFF ? T.acc : m.kinds[i].second.second; };
                rt->PushAxisAlignedClip(R(x, y, iw, 10), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); Fill(R(x, y, iw, 10), T.line, 5); for (size_t i = 0; i < n; i++) { float ww = std::min(left, std::max(3.f, float(iw * double(m.kinds[i].first) / b))); if (ww > 5) Fill(R(at, y, ww - 2, 10), col(i), 3); else Fill(R(at, y, ww - 1, 10), col(i)); at += ww; left -= ww; } rt->PopAxisAlignedClip(); y += 22;
                for (size_t i = 0; i < n && y + 22 < c.bottom - 60; i++) { rt->FillEllipse({{x + 5, y + 10}, 4.5f, 4.5f}, B(col(i))); Text(m.kinds[i].second.first, R(x + 18, y, iw - 100, 20), f12, T.muted); Text(Bytes((double)m.kinds[i].first), R(x + iw - 90, y, 90, 20), f12, T.text, 2); y += 22; }
                y += 10;
            }
        }
        Text(L"Select a file to see it here. Press Space for a bigger look.", R(x, y, iw, 60), fWrap, T.muted); return;
    }
    NeedDetail(*e); Detail* d = DetailOf(*e); auto box = R(x, y, iw, 180); bool text = d && !d->text.empty();
    if (text) { box = R(x, y, iw, std::max(180.f, c.bottom - y - 210)); Fill(box, T.light ? Mix(T.panel, T.text, .04f) : Mix(T.panel, 0, .35f), 9); rt->PushAxisAlignedClip({box.left, box.top + 8, box.right, box.bottom - 8}, D2D1_ANTIALIAS_MODE_ALIASED); CodeView(d->path + std::to_wstring(e->time), d->text, Ext(e->name), {box.left + 12, box.top + 10, box.right - 10, box.bottom - 8}, 0, 0, 160); rt->PopAxisAlignedClip(); }
    else if (e->folder()) FolderArt(e->path(), {box.left + 46, box.top + 10, box.right - 46, box.bottom - 10}, 1, true, Peek(*e));
    else if (auto p = Thumb(*e, int(iw * g_ui / 96 * 1.2f))) DrawPicture(p, box, 1, 9, true);
    else ItemIcon(*e, R(c.left + PREVIEW / 2 - 66, y + 18, 132, 144), true, 1);
    Add(box, H_ACT, 60, [] { g_quick = true; Restart(L"quick", 0); Redraw(); });
    y = box.bottom + 16; Text(e->name, R(x, y, iw, 22), f15, T.text); y += 32; Fill(R(x, y - 4, iw, 1), T.line); y += 6;
    auto fact = [&](const wchar_t* k, const wstring& v) { if (v.empty() || y > c.bottom - 26) return; Text(k, R(x, y, 70, 20), f12, T.muted); Text(v, R(x + 74, y, iw - 74, 20), f12, T.text); y += 24; };
    fact(L"Type", TypeName(*e)); if (e->size != UNKNOWN) fact(L"Size", Bytes((double)e->size)); if (d) fact(e->folder() ? L"Inside" : d->extra.find(L':') != wstring::npos ? L"Length" : L"Pixels", d->extra); fact(L"Changed", When(e->time, true)); if (C().searching() || C().path.empty()) fact(L"Folder", e->dir);
    if (y + 40 < c.bottom) { float bw = (iw - 8) / 2, by = c.bottom - 48; struct { const wchar_t *g, *l; std::function<void()> f; } bs[] = {{L"\xE8E5", L"Open", [] { OpenPicked(); }}, {L"\xE8C8", L"Copy path", [] { auto p = Picked(); if (!p.empty()) { CopyText(p[0]); Toast(L"Path copied."); } }}}; for (int i = 0; i < 2; i++) { auto b = R(x + i * (bw + 8), by, bw, 32); bool h = In(b); if (!i) Shine(b, Mix(T.acc, 0xFFFFFF, h ? .28f : .16f), T.acc, 9); else Fill(b, T.hi, 9, h ? 1.f : .7f); float tw = TextW(bs[i].l, f12) + 22, tx = b.left + (bw - tw) / 2; UINT32 tc = i ? T.text : T.onAcc; Text(bs[i].g, R(tx, by, 18, 32), fIcon, tc); Text(bs[i].l, R(tx + 22, by, tw, 32), f12, tc); Add(b, H_ACT, 61 + i, bs[i].f); } }
}
static float g_qTo, g_qScroll, g_qMax; static wstring g_qFor; static bool g_playing;
static wstring Clock(double s) { int t = std::max(0, (int)s); return t >= 3600 ? F(L"%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60) : F(L"%d:%02d", t / 60, t % 60); }
static void DrawMedia(const Ent& e, float w, float h, float a) {
    MediaPlay(e.path()); if (!g_playing) { g_playing = true; SetTimer(g_wnd, 9, 250, nullptr); } auto m = MediaNow(); float by = h - 108, bw = std::min(w - 160, 720.f), bx = (w - bw) / 2; D2D1_RECT_F screen{50, 50, w - 50, by - 16};
    if (m.video) MediaPlace(screen); else { MediaPlace(screen); float s = std::min({300.f, w * .5f, by - 120}); auto box = R((w - s) / 2, (by - s) / 2 + 14, s, s); auto p = Thumb(e, 1600); if (p) DrawPicture(p, box, a, 14, true); else ItemIcon(e, box, true, a); if (m.failed) Text(L"Windows can't play this one. Enter opens it in its own app.", R(60, box.bottom + 14, w - 120, 24), f13, T.muted, 1); }
    if (m.failed) return; Add(R(bx - 60, by - 6, bw + 190, 52), H_BLOCK, 5);
    auto pb = R(bx - 54, by + 2, 38, 38); rt->FillEllipse({{pb.left + 19, pb.top + 19}, 19, 19}, B(T.acc, In(pb) ? 1 : .88f)); Text(m.paused ? L"\xE768" : L"\xE769", pb, fIcon, T.onAcc, 1); Add(pb, H_ACT, 71, MediaToggle);
    auto track = R(bx, by + 18, bw, 6); float part = m.length > 0 ? float(m.at / m.length) : 0; Fill(track, T.line, 3); Fill({track.left, track.top, track.left + bw * part, track.bottom}, T.acc, 3); rt->FillEllipse({{track.left + bw * part, by + 21}, 7, 7}, B(0xFFFFFF)); double len = m.length; Add(R(bx - 4, by + 4, bw + 8, 34), H_ACT, 72, [bx, bw, len] { MediaSeek(len * std::clamp((g_mouse.x - bx) / bw, 0.f, 1.f)); });
    Text(Clock(m.at), R(bx, by + 28, 80, 20), f11, T.muted); Text(Clock(m.length), R(bx + bw - 80, by + 28, 80, 20), f11, T.muted, 2); float vx = bx + bw + 46; if (vx + 70 < w) { Text(m.volume > 0 ? L"\xE767" : L"\xE74F", R(vx - 26, by + 2, 22, 38), fIcon, T.muted, 1); Fill(R(vx, by + 19, 60, 4), T.line, 2); Fill(R(vx, by + 19, 60 * m.volume, 4), T.text, 2); Add(R(vx - 4, by + 4, 68, 34), H_ACT, 73, [vx] { MediaVolume((g_mouse.x - vx) / 60); }); }
}
static void DrawQuick(float w, float h) {
    const Ent* e = Looked(); if (!e) { g_quick = false; return; }
    if (g_qFor != e->path()) { g_qFor = e->path(); g_qTo = g_qScroll = 0; } bool vid = false, media = P.play && !e->folder() && MediaKind(Ext(e->name), vid); if (!media && g_playing) { MediaStop(); g_playing = false; KillTimer(g_wnd, 9); } g_qMax = 0;
    float a = Ease(L"quick", 1, 16); Fill(R(0, 0, w, h), T.light ? 0xFFFFFF : 0x000000, 0, .86f * a); Add(R(0, 0, w, h), H_ACT, 70, [] { g_quick = false; Redraw(); });
    NeedDetail(*e); Detail* d = DetailOf(*e); float g = (1 - a) * 20; D2D1_RECT_F box{50 + g, 54 + g, w - 50 - g, h - 66 - g};
    if (d && !d->text.empty()) { box.left = std::max(box.left, w / 2 - 460); box.right = std::min(box.right, w / 2 + 460); Fill(box, T.panel, 12); rt->PushAxisAlignedClip({box.left, box.top + 12, box.right, box.bottom - 12}, D2D1_ANTIALIAS_MODE_ALIASED); if (g_qScroll != g_qTo) { g_qScroll += (g_qTo - g_qScroll) * (P.anim ? 1 - std::exp(-22 * g_dt) : 1); if (std::abs(g_qScroll - g_qTo) < .4f) g_qScroll = g_qTo; else g_anim = true; }
        float th = CodeView(d->path + std::to_wstring(e->time), d->text, Ext(e->name), {box.left + 22, box.top + 14, box.right - 18, box.bottom - 12}, g_qScroll, 1, 3000), see = box.bottom - box.top - 26; g_qMax = std::max(0.f, th - see); g_qTo = std::min(g_qTo, g_qMax); rt->PopAxisAlignedClip(); if (g_qMax > 0) { float bh = std::max(30.f, see * see / th); Fill(R(box.right - 9, box.top + 12 + g_qScroll / g_qMax * (see - bh), 4, bh), T.faint, 2, .7f); } }
    else if (media) DrawMedia(*e, w, h, a);
    else if (e->folder()) FolderArt(e->path(), R(w / 2 - 150, h / 2 - 130, 300, 250), a, true, Peek(*e));
    else { auto p = Thumb(*e, 1600); if (!p) p = Thumb(*e, int((PREVIEW - 32) * g_ui / 96 * 1.2f)); if (p) DrawPicture(p, box, a, 8, true); else ItemIcon(*e, R(w / 2 - 110, h / 2 - 130, 220, 250), true, a); }
    wstring info = e->name; if (e->size != UNKNOWN) info += L"   " + Bytes((double)e->size); if (d && !d->extra.empty()) info += L"   " + d->extra; Text(info, R(60, h - 52, w - 120, 30), f13, T.text, 1); Text(g_qMax > 0 ? L"Scroll to read, arrows for the next one, Space to close" : L"Arrows for the next one, Space to close", R(60, 16, w - 120, 24), f12, T.muted, 1);
}

// ---------- drawing: things on top ----------
static void DrawMenu(float w, float h) {
    float mw = 190, mh = 12; for (auto& e : g_menu) { mw = std::max(mw, TextW(e.label, f12) + (*e.keys ? TextW(e.keys, f11) + 40 : 0) + 64); mh += e.colour ? 40 : e.label.empty() ? 9 : 32; if (e.colour) mw = std::max(mw, 248.f); } float rh = 32; if (mh > h - 12) { int n = 0; for (auto& e : g_menu) n += !e.colour && !e.label.empty(); rh = std::max(20.f, 32 - (mh - h + 12) / std::max(1, n)); mh -= (32 - rh) * n; }
    float x = std::clamp(g_menuAt.x, 6.f, std::max(6.f, w - mw - 6)), y = g_menuAt.y + mh > h - 6 ? std::max(6.f, g_menuAt.y - mh) : g_menuAt.y, a = Ease(L"menu", 1, 22); auto m = R(x, y + (1 - a) * -6, mw, mh);
    for (int i = 4; i > 0; i--) Fill({m.left - i * 2, m.top - i, m.right + i * 2, m.bottom + i * 3}, 0x000000, 12 + i * 2, .07f * a); Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .04f), 11, a); Edge(m, T.line, 11, a); Add(m, H_BLOCK);
    float cy = m.top + 6; int i = 0;
    for (auto& e : g_menu) {
        if (e.colour) {
            static const int cs[] = {-1, 0xFF453A, 0xFF9F0A, 0xF5C93C, 0x30D158, 0x30B0C7, 0x0A84FF, 0x8E63F2, 0xFF5C93, 0x8E8E93}; auto f = e.colour; float sx = x + 14;
            for (int k : cs) { D2D1_POINT_2F o{sx + 10, cy + 20}; bool h = In(R(sx - 1, cy + 6, 22, 28)); if (k < 0) { rt->DrawEllipse({o, 8, 8}, B(h ? T.text : T.muted, a), 1.4f); Line({o.x - 5, o.y + 5}, {o.x + 5, o.y - 5}, h ? T.text : T.muted, 1.4f); } else rt->FillEllipse({o, h ? 9.5f : 8.f, h ? 9.5f : 8.f}, B(k, a)); if (k == e.now && k >= 0) rt->DrawEllipse({o, 11, 11}, B(T.text, a), 1.5f); Add(R(sx - 1, cy + 6, 22, 28), H_ACT, 200 + int(sx), [f, k] { g_menu.clear(); f(k); Redraw(); }); sx += 22.4f; }
            cy += 40; i++; continue;
        }
        if (e.label.empty()) { Fill(R(x + 12, cy + 4, mw - 24, 1), T.line, 0, a); cy += 9; i++; continue; }
        auto r = R(x + 6, cy, mw - 12, rh); if (In(r) && g_menuPick != i) g_menuPick = e.on ? i : -1; bool on = e.on && i == g_menuPick; if (on) Fill(r, T.acc, 7, a); UINT32 c = !e.on ? T.faint : on ? T.onAcc : T.text;
        Text(e.glyph, R(r.left + 10, cy, 20, rh), fIcon, on ? c : e.on ? T.muted : T.faint); Text(e.label, {r.left + 38, cy, r.right - 6, cy + rh}, f12, c); if (*e.keys) Text(e.keys, R(r.right - 112, cy, 100, rh), f11, on ? T.onAcc : T.faint, 2);
        if (e.on) { auto f = e.act; Add(r, H_ACT, 100 + i, [f] { g_menu.clear(); f(); Redraw(); }); } cy += rh; i++;
    }
}
static void DrawAsk(float w, float h) {
    float a = Ease(L"ask", 1, 18); Fill(R(0, 0, w, h), 0, 0, .5f * a); Add(R(0, 0, w, h), H_BLOCK); float mw = 420, th = WrapH(g_ask->title, mw - 48, f15), bh = WrapH(g_ask->text, mw - 48), mh = 24 + 24 + 10 + bh + 22 + 34 + 20; (void)th; auto m = R((w - mw) / 2, (h - mh) / 2 + (1 - a) * 14, mw, mh);
    Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .03f), 14, a); Edge(m, T.line, 14, a); Text(g_ask->title, R(m.left + 24, m.top + 22, mw - 48, 26), f15, T.text); Text(g_ask->text, R(m.left + 24, m.top + 56, mw - 48, bh + 4), fWrap, T.muted);
    float yw = TextW(g_ask->yes, f13b) + 32; auto y = R(m.right - 20 - yw, m.bottom - 52, yw, 34), n = R(y.left - 96, m.bottom - 52, 88, 34); Fill(y, g_ask->danger ? (T.light ? 0xC9342B : 0xFF453A) : T.acc, 9, In(y) ? .85f : 1.f); Text(g_ask->yes, y, f13b, g_ask->danger ? 0xFFFFFF : T.onAcc, 1); Fill(n, T.hi, 9, In(n) ? 1.f : .7f); Text(L"Cancel", n, f13b, T.text, 1);
    Add(n, H_ACT, 80, [] { g_ask.reset(); Redraw(); }); Add(y, H_ACT, 81, [] { auto f = std::move(g_ask->act); g_ask.reset(); f(); Redraw(); });
}
static void DrawBatch(float w, float h) {
    float a = Ease(L"ask", 1, 18); Fill(R(0, 0, w, h), 0, 0, .5f * a); Add(R(0, 0, w, h), H_BLOCK); g_batch->pattern = g_field == F_BATCH ? EditText() : g_batch->pattern; auto n = BatchNames(g_batch->paths, g_batch->pattern); int show = std::min<int>(5, (int)n.size());
    float mw = 520, mh = 182 + show * 26.f + (n.size() > 5 ? 22 : 0) + 64; auto m = R((w - mw) / 2, (h - mh) / 2 + (1 - a) * 14, mw, mh); Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .03f), 16, a); Edge(m, T.line, 16, a); float x = m.left + 24, y = m.top + 20;
    Text(F(L"Rename %d items", (int)n.size()), R(x, y, 400, 28), f15, T.text); y += 34; Text(L"# becomes a number (## gives 01, 02), * becomes the old name.", R(x, y, mw - 48, 20), f12, T.muted); y += 30;
    auto f = R(x, y, mw - 48, 36); Fill(f, T.light ? Mix(T.panel, T.text, .05f) : Mix(T.panel, 0, .35f), 9); Edge(f, T.acc, 9, 1, 1.5f); if (g_field == F_BATCH) PlaceEdit({f.left + 12, f.top, f.right - 12, f.bottom}, T.light ? Mix(T.panel, T.text, .05f) : Mix(T.panel, 0, .35f)); y += 52;
    for (int i = 0; i < show; i++) { float half = (mw - 48) / 2 - 16; Text(Leaf(g_batch->paths[i]), R(x, y, half, 24), f12, T.muted); Chevron(x + half + 14, y + 12, T.faint); Text(n[i], R(x + half + 32, y, half, 24), f12, T.text); y += 26; } if (n.size() > 5) { Text(F(L"and %d more", (int)n.size() - 5), R(x, y, 200, 20), f11, T.faint); }
    auto ok = R(m.right - 24 - 96, m.bottom - 54, 96, 34), no = R(ok.left - 96, ok.top, 88, 34); Shine(ok, Mix(T.acc, 0xFFFFFF, In(ok) ? .28f : .16f), T.acc, 9); Text(L"Rename", ok, f13b, T.onAcc, 1); Fill(no, T.hi, 9, In(no) ? 1.f : .7f); Text(L"Cancel", no, f13b, T.text, 1); Add(no, H_ACT, 82, [] { CloseField(false); g_batch.reset(); Redraw(); }); Add(ok, H_ACT, 83, RunBatch);
}
static void DrawJump(float w, float h) {
    auto& j = *g_jump; float a = Ease(L"ask", 1, 20), mw = std::min(620.f, w - 40), n = (float)j.shown.size(), mh = 62 + n * 42 + (n ? 10 : 44); Fill(R(0, 0, w, h), 0, 0, .45f * a); Add(R(0, 0, w, h), H_ACT, 92, [] { CloseField(false); g_jump.reset(); Redraw(); });
    auto m = R((w - mw) / 2, std::max(20.f, h * .16f) - (1 - a) * 12, mw, mh); for (int i = 5; i > 0; i--) Fill({m.left - i * 3, m.top - i, m.right + i * 3, m.bottom + i * 4}, 0, 18 + i * 3, .06f * a); UINT32 bg = Mix(T.panel, T.text, T.light ? 0.f : .03f); Fill(m, bg, 16, a); Edge(m, Mix(T.line, T.acc, .35f), 16, a); Add(m, H_BLOCK);
    Text(L"\xE721", R(m.left + 18, m.top + 6, 22, 48), fIcon, T.acc); auto f = R(m.left + 48, m.top + 6, mw - 70, 48); if (g_field == F_JUMP) PlaceEdit(f, bg); if (g_field == F_JUMP && EditText().empty()) { Text(g_ev == EV_READY ? L"Go to a folder, find a file or run a command" : L"Go to a folder or run a command", R(m.left + 120, m.top + 6, mw - 140, 48), f13, T.faint, 2); } Fill(R(m.left + 14, m.top + 55, mw - 28, 1), T.line, 0, a); float y = m.top + 62;
    if (j.shown.empty()) Text(L"Nothing matches.", R(m.left + 20, y, mw - 40, 34), f13, T.muted);
    for (int i = 0; i < (int)j.shown.size(); i++) {
        auto& x = j.shown[i]; auto r = R(m.left + 8, y, mw - 16, 40); static D2D1_POINT_2F was; if (In(r) && (was.x != g_mouse.x || was.y != g_mouse.y)) { j.pick = i; was = g_mouse; } bool on = i == j.pick; if (on) Fill(r, T.sel, 10, a);
        if (!x.folder.empty()) FolderArt(x.folder, R(r.left + 11, r.top + 9, 25, 22), a, false); else { Fill(R(r.left + 11, r.top + 8, 24, 24), x.colour, 7, a * .9f); Text(x.glyph, R(r.left + 11, r.top + 8, 24, 24), fIcon, Contrast(0xFFFFFF, x.colour) > 2 ? 0xFFFFFF : 0x1C1C1E, 1); }
        float nw = std::min(TextW(x.name, f13) + 4, (mw - 70) * .62f); Text(x.name, R(r.left + 46, r.top, nw, 40), f13, T.text); Text(x.hint, {r.left + 56 + nw, r.top, r.right - 14, r.bottom}, f11, on ? Mix(T.sel, T.text, .7f) : T.faint, 2); Add(r, H_ACT, 300 + i, [i] { JumpGo(i); }); y += 42;
    }
}
static void DrawTip(float w, float h) { if (g_tip.first.empty()) return; float tw = TextW(g_tip.first, f12) + 22; auto r = R(std::clamp(g_tip.second.x, 4.f, std::max(4.f, w - tw - 4)), std::clamp(g_tip.second.y - 14, 4.f, h - 32), tw, 28); Fill(r, Mix(T.hi, T.text, .1f), 8); Edge(r, T.line, 8); Text(g_tip.first, r, f12, T.text, 1); }
static void DrawToast(float w, float h) {
    static wstring last; static bool bad; if (!g_toast.empty()) { last = g_toast; bad = g_toastBad; }
    float up = Ease(L"toast", g_toast.empty() ? 0.f : 1.f, 14); if (up < .1f) return;
    float bw = g_toastAct && !g_toast.empty() ? TextW(g_toastAct, f13b) + 24 : 0, tw = std::min(TextW(last, f12) + 30, w - 2 * PAD - bw) + bw, x = (w - tw) / 2; auto r = R(x, h - FOOT - 50 + (1 - up) * 26, tw, 36);
    for (int i = 3; i > 0; i--) Fill({r.left - i * 2, r.top - i, r.right + i * 2, r.bottom + i * 2}, 0, 12 + i * 2, .07f * up); Fill(r, Mix(T.hi, T.text, .08f), 11, up); Text(last, {r.left + 15, r.top, r.right - bw - 8, r.bottom}, f12, Mix(T.hi, bad ? T.hot : T.text, up));
    if (bw) { auto b = R(r.right - bw - 4, r.top + 4, bw, 28); if (In(b)) Fill(b, T.hi, 8); Text(g_toastAct, b, f13b, T.acc, 1); Add(b, H_ACT, 90, [] { auto f = g_toastDo; g_toast.clear(); if (f) f(); Redraw(); }); }
}
static void Paint() {
    if (!BeginFrame()) return;
    RECT c; GetClientRect(g_wnd, &c); float w = c.right * 96 / g_ui, h = c.bottom * 96 / g_ui; auto real = g_mouse; bool over = !g_menu.empty() || g_ask || g_quick || g_batch || g_jump; SIDE = Ease(L"sidew", P.side ? 204.f : 56.f, 18); ROW = P.density == 0 ? 28.f : P.density == 2 ? 44.f : 35.f; g_tip.first.clear(); if (over) g_mouse = {-9, -9};
    g_dropAt.clear(); Backdrop(w, h); Add(R(0, 0, w, CAP), H_CAPTION);
    DrawTitle(w);
    if (g_settings) { if (g_field != F_NONE) CloseField(false); DrawSettings(w, h, CAP); }
    else { DrawTools(w); DrawSide(h); DrawPanes(w, h); DrawStatus(w, h); if (ShowPreview(w)) DrawPreview(w, h); }
    if (over) { g_mouse = real; if (!g_quick || g_ask || g_batch || g_jump || !g_menu.empty()) g_zones.clear(); }
    if (!g_quick && g_playing) { MediaStop(); g_playing = false; KillTimer(g_wnd, 9); }
    if (g_quick && !g_settings) { g_zones.clear(); DrawQuick(w, h); } if (!g_menu.empty()) DrawMenu(w, h); if (g_batch) DrawBatch(w, h); if (g_jump) DrawJump(w, h); if (g_ask) DrawAsk(w, h); if (!over) DrawTip(w, h); DrawToast(w, h);
    EndFrame();
}

// ---------- input ----------
static Zone Under() { for (size_t i = g_zones.size(); i--;) if (In(g_zones[i].r)) return g_zones[i]; return {{}, H_NONE, 0, {}, {}}; }
static int g_press = -1; static bool g_late, g_thumb; static D2D1_POINT_2F g_pressAt; static float g_thumbOff; static ULONGLONG g_typed; static wstring g_type;
static void Band() {
    Tab& t = C(); float x = g_mouse.x - g_list.left, y = g_mouse.y - g_list.top + t.scroll; D2D1_RECT_F b{std::min(g_from.x, x), std::min(g_from.y, y), std::max(g_from.x, x), std::max(g_from.y, y)};
    for (int i = 0; i < (int)t.items.size(); i++) { auto r = Spot(i); t.sel[i] = r.left < b.right && r.right > b.left && r.top < b.bottom && r.bottom > b.top; if (t.sel[i]) t.focus = i; }
    if (g_mouse.y < g_list.top) t.to = std::max(0.f, t.to - 14), g_anim = true; if (g_mouse.y > g_list.bottom) t.to = std::min(MaxScroll(), t.to + 14); Redraw();
}
static void Down(WPARAM keys, bool dbl) {
    Zone z = Under(); bool ctrl = keys & MK_CONTROL, shift = keys & MK_SHIFT; Tab& t = C();
    if (!g_menu.empty()) { if (z.id == H_NONE) { g_menu.clear(); Redraw(); } else if (z.act) z.act(); return; }
    if (g_field == F_BATCH || g_jump) { if (z.act) z.act(); return; }
    if (z.id == H_SPLIT) { g_splitDrag = true; SetCapture(g_wnd); return; }
    if (g_field != F_NONE && !(z.id == H_ACT && ((g_field == F_SEARCH && (z.arg == 2 || (z.arg >= 10 && z.arg < 40))) ))) { CloseField(g_field == F_RENAME); z = Under(); }
    if (z.id == H_ROW) {
        if (dbl && !ctrl && !shift && !P.oneClick) { Open(z.arg); return; }
        g_press = z.arg; g_pressAt = g_mouse; g_late = false; SetCapture(g_wnd);
        if (shift) SelRange(t.anchor, z.arg); else if (ctrl) { t.sel[z.arg] ^= 1; t.focus = t.anchor = z.arg; } else if (t.sel[z.arg]) { g_late = t.count() > 1; t.focus = z.arg; } else SelOne(z.arg);
        Redraw(); return;
    }
    if (z.id == H_LIST) { if (!ctrl) SelNone(); if (!(t.path.empty() && !t.searching())) { g_band = true; g_from = {g_mouse.x - g_list.left, g_mouse.y - g_list.top + t.scroll}; SetCapture(g_wnd); } Redraw(); return; }
    if (z.id == H_BLOCK && z.arg == 1) { g_thumb = true; g_thumbOff = g_mouse.y - z.r.top; SetCapture(g_wnd); return; }
    if (z.act) z.act();
}
static void Moved(WPARAM keys) {
    Tab& t = C();
    if (g_thumb) { float lh = g_list.bottom - g_list.top, th = std::max(36.f, lh * lh / ContentH()); t.to = t.scroll = std::clamp((g_mouse.y - g_thumbOff - g_list.top - 3) / (lh - th - 6), 0.f, 1.f) * MaxScroll(); Redraw(); return; }
    if (g_band) { Band(); return; }
    if (g_splitDrag) { P.share = (DWORD)std::clamp(std::lround((g_mouse.x - g_panes.left) / std::max(1.f, g_panes.right - g_panes.left) * 100), 25l, 75l); Redraw(); return; }
    if (g_tabDrag >= 0 && keys & MK_LBUTTON) { for (auto& z : g_zones) if (z.id == H_TAB && z.arg != g_tabDrag && g_mouse.x > z.r.left && g_mouse.x < z.r.right && (z.arg > g_tabDrag ? g_mouse.x > (z.r.left + z.r.right) / 2 : g_mouse.x < (z.r.left + z.r.right) / 2)) { std::swap(g_tabs[g_tabDrag], g_tabs[z.arg]); g_at = g_tabDrag = z.arg; Redraw(); break; } return; }
    if (g_press >= 0 && keys & MK_LBUTTON && (std::abs(g_mouse.x - g_pressAt.x) > 5 || std::abs(g_mouse.y - g_pressAt.y) > 5)) { g_press = -1; ReleaseCapture(); auto p = Picked(); if (!p.empty()) DragOut(p); g_mouse = {-1, -1}; Redraw(); return; }
    if (Map(t)) Redraw();
    static Hit li; static int la; static D2D1_RECT_F lr; Zone z = Under(); if (z.id != li || z.arg != la || memcmp(&z.r, &lr, sizeof lr)) { li = z.id; la = z.arg; lr = z.r; Redraw(); }
}
static void Up() { g_tabDrag = -1; if (g_splitDrag) { g_splitDrag = false; SavePrefs(); } int hit = g_press; if (g_press >= 0 && g_late) SelOne(g_press); g_press = -1; g_late = false; g_thumb = false; if (g_band) g_band = false; ReleaseCapture(); if (hit >= 0 && P.oneClick && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0) Open(hit); Redraw(); }
static void MoveFocus(int d, bool shift) { Tab& t = C(); int n = (int)t.items.size(); if (!n) return; int i = std::abs(d) > 1 << 20 ? (d > 0 ? n - 1 : 0) : t.focus < 0 ? (d > 0 ? 0 : n - 1) : std::clamp(t.focus + d, 0, n - 1); if (shift) SelRange(t.anchor < 0 ? i : t.anchor, i); else SelOne(i); Reveal(i); Redraw(); }
static bool Key(WPARAM k) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0; Tab& t = C();
    if (g_ask) { if (k == VK_ESCAPE) g_ask.reset(); else if (k == VK_RETURN && !g_ask->danger) { auto f = std::move(g_ask->act); g_ask.reset(); f(); } Redraw(); return true; }
    if (!g_menu.empty()) {
        if (k == VK_ESCAPE) g_menu.clear(); else if (k == VK_UP || k == VK_DOWN) { int n = (int)g_menu.size(), d = k == VK_UP ? -1 : 1, i = g_menuPick < 0 ? (d > 0 ? -1 : n) : g_menuPick; for (int s = 0; s < n; s++) { i = (i + d + n) % n; if (!g_menu[i].label.empty() && g_menu[i].on) break; } g_menuPick = i; g_mouse = {-1, -1}; }
        else if (k == VK_RETURN && g_menuPick >= 0) { auto f = g_menu[g_menuPick].act; g_menu.clear(); f(); } Redraw(); return true;
    }
    if (g_jump) return false;
    if (g_settings) { if (k == VK_ESCAPE) { g_settings = false; Redraw(); return true; } if (!ctrl) return false; }
    if (ctrl && !alt) switch (k) {
    case 'K': if (g_jump) CloseField(false); else OpenJump(); return true; case VK_OEM_5: case 0xE2: Split(); return true;
    case 'F': case 'E': FocusSearch(); return true; case 'L': EditPath(); return true; case 'T': g_settings = false; if (shift) { if (!g_closed.empty()) { wstring p = g_closed.back(); g_closed.pop_back(); NewTab(p); } } else NewTab(P.newTab ? t.path : L""); return true; case 'B': P.side = !P.side; SavePrefs(); Redraw(); return true; case 'G': P.group = !P.group; SavePrefs(); t.stamp++; Redraw(); return true; case '3': SetView(2); return true; case 'W': CloseTab(g_at); return true; case 'N': if (shift) NewItem(true); else { wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); ShellExecuteW(nullptr, nullptr, me, (L"\"" + t.path + (t.path.size() == 3 ? L"\\\"" : L"\"")).c_str(), nullptr, SW_SHOWNORMAL); } return true;
    case VK_TAB: Activate((g_at + (shift ? (int)g_tabs.size() - 1 : 1)) % (int)g_tabs.size()); return true; case 'A': std::fill(t.sel.begin(), t.sel.end(), 1); Redraw(); return true;
    case 'C': if (shift) { auto p = Picked(); if (p.empty() && !t.path.empty()) p = {t.path}; wstring s; for (auto& x : p) s += (s.empty() ? L"" : L"\r\n") + x; if (!s.empty()) { CopyText(s); Toast(L"Path copied."); } } else Copy(false); return true; case 'X': Copy(true); return true; case 'V': Paste(); return true; case 'Z': Undo(); return true;
    case 'H': P.hidden = !P.hidden; SavePrefs(); FilesChanged(); Toast(P.hidden ? L"Hidden files are showing." : L"Hidden files are hidden again."); return true; case 'P': P.preview = !P.preview; SavePrefs(); Redraw(); return true; case '1': SetView(0); return true; case '2': SetView(1); return true; case 'R': Load(t, true); return true; case VK_RETURN: OpenPicked(true); return true;
    }
    if (alt) switch (k) { case VK_LEFT: GoBack(); return true; case VK_RIGHT: GoForward(); return true; case VK_UP: GoUp(); return true; case 'D': EditPath(); return true; case VK_RETURN: Properties(Picked()); return true; }
    if (alt) return false;
    bool tiles = Tiles(t); bool grid = tiles || Home(t); int cols = grid ? Cols() : 1, page = grid ? std::max(1, int((g_list.bottom - g_list.top) / CellH())) * cols : std::max(1, int((g_list.bottom - g_list.top) / ROW) - 1);
    if (k != VK_SPACE && k >= 0x30 && k <= 0x5A) return false;
    switch (k) {
    case VK_UP: MoveFocus(-cols, shift); return true; case VK_DOWN: MoveFocus(t.focus < 0 ? 1 : cols, shift); return true; case VK_LEFT: if (grid || g_quick || Map(t)) MoveFocus(-1, shift); return true; case VK_RIGHT: if (grid || g_quick || Map(t)) MoveFocus(1, shift); return true;
    case VK_PRIOR: MoveFocus(-page, shift); return true; case VK_NEXT: MoveFocus(page, shift); return true; case VK_HOME: MoveFocus(-1 << 24, shift); return true; case VK_END: MoveFocus(1 << 24, shift); return true;
    case VK_RETURN: g_quick = false; OpenPicked(); return true; case VK_BACK: GoBack(); return true; case VK_DELETE: DeletePicked(shift); return true; case VK_F2: if (t.count() > 1) StartBatch(); else StartRename(OnlyOne()); return true; case VK_F4: EditPath(); return true; case VK_F6: FocusOther(); return true; case VK_F7: Across(false); return true; case VK_F8: Across(true); return true; case VK_F5: Load(t, true); DrivesAsync(); return true; case VK_F3: FocusSearch(); return true;
    case VK_APPS: { D2D1_POINT_2F at{g_list.left + 60, g_list.top + 20}; if (t.focus >= 0) { auto r = Spot(t.focus); at = {g_list.left + r.left + 60, std::clamp(g_list.top + r.bottom - t.scroll, g_list.top, g_list.bottom)}; } ItemMenu(at); return true; }
    case VK_ESCAPE: if (g_quick) g_quick = false; else if (t.searching()) Navigate(t.path, false); else SelNone(); Redraw(); return true;
    case VK_SPACE: if (GetTickCount64() - g_typed < 900) return false; if (g_quick) g_quick = false; else if (Looked()) { g_quick = true; Restart(L"quick", 0); } Redraw(); return true;
    }
    return false;
}
static void Typed(wchar_t ch) {         // jump to a name by typing its beginning
    if (ch < 32 || g_settings || g_ask || !g_menu.empty() || (ch == 32 && GetTickCount64() - g_typed > 900)) return;
    Tab& t = C(); if (GetTickCount64() - g_typed > 900) g_type.clear(); g_typed = GetTickCount64(); bool same = g_type.size() == 1 && towlower(g_type[0]) == towlower(ch); if (!same) g_type += ch; int n = (int)t.items.size();
    int from = t.focus < 0 ? 0 : g_type.size() == 1 ? t.focus + 1 : t.focus;
    for (int s = 0; s < n; s++) { int i = (from + s) % n; if (!_wcsnicmp(t.items[i].name.c_str(), g_type.c_str(), g_type.size())) { SelOne(i); Reveal(i); break; } } Redraw();
}
static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN) {
        if (g_field == F_JUMP) {
            if (w == VK_RETURN) { JumpGo(g_jump ? g_jump->pick : 0); return 0; } if (w == VK_ESCAPE || w == VK_TAB || (w == 'K' && GetKeyState(VK_CONTROL) < 0)) { CloseField(false); return 0; }
            if ((w == VK_DOWN || w == VK_UP) && g_jump) { int n = (int)g_jump->shown.size(); if (n) g_jump->pick = (g_jump->pick + (w == VK_DOWN ? 1 : n - 1)) % n; Redraw(); return 0; }
        }
        if (w == 'K' && GetKeyState(VK_CONTROL) < 0) { CloseField(false); OpenJump(); return 0; }
        if (w == VK_RETURN) { if (g_field == F_BATCH) RunBatch(); else if (g_field == F_SEARCH) { if (!C().items.empty()) { if (C().count() == 0) SelOne(0); SetFocus(g_wnd); } Redraw(); } else CloseField(true); return 0; }
        if (w == VK_ESCAPE) { if (g_field == F_SEARCH) { CloseField(false); Navigate(C().path, false); } else CloseField(false); return 0; }
        if (w == VK_DOWN && g_field == F_SEARCH) { SetFocus(g_wnd); if (C().focus < 0) MoveFocus(1, false); return 0; }
        if (w == VK_TAB && g_field == F_BATCH) return 0;
        if (w == VK_TAB) { CloseField(g_field == F_RENAME); SetFocus(g_wnd); return 0; }
        if (g_field != F_BATCH && GetKeyState(VK_CONTROL) < 0 && (w == 'T' || w == 'W' || w == 'L' || w == 'F')) { Key(w); return 0; }
        if (GetKeyState(VK_CONTROL) < 0 && w == VK_BACK) { DWORD a, b; SendMessageW(h, EM_GETSEL, (WPARAM)&a, (LPARAM)&b); if (a == b) { wstring s = EditText(); DWORD i = a; while (i && (s[i - 1] == L' ' || s[i - 1] == L'\\')) i--; while (i && s[i - 1] != L' ' && s[i - 1] != L'\\') i--; SendMessageW(h, EM_SETSEL, i, b); } SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L""); return 0; }
    }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE || w == VK_TAB || w == 127 || w == 11)) return 0;
    if (m == WM_KILLFOCUS && g_field == F_RENAME && GetForegroundWindow() == g_wnd) PostMessageW(g_wnd, M_PENDING, 1, 0);
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) Redraw();
    return DefSubclassProc(h, m, w, l);
}

// ---------- results coming back ----------
static void Fresh(Tab& t) {        // after new items: put selection and place back
    Tab& me = C(); if (!t.want.empty() || !t.wantMany.empty()) {
        bool first = true; if (&t == &me) SelNone();
        for (int i = 0; i < (int)t.items.size(); i++) if (t.items[i].name == t.want || t.wantMany.count(t.items[i].path())) { t.sel[i] = 1; if (first) { t.focus = t.anchor = i; first = false; if (&t == &me) { Reveal(i); t.scroll = t.to; } } }
        bool ren = t.renameWanted && !first; t.want.clear(); t.wantMany.clear(); t.renameWanted = false; if (ren && &t == &me) StartRename(t.focus);
    }
}
static void Arrived(Listed* p) {
    std::unique_ptr<Listed> r(p); Tab* t = nullptr; for (auto& x : g_tabs) if (x->gen == r->gen && x->path == r->path && !x->searching()) t = x.get(); if (!t) return;
    std::set<wstring> keep; for (size_t i = 0; i < t->sel.size() && i < t->items.size(); i++) if (t->sel[i]) keep.insert(t->items[i].name); wstring foc = t->focus >= 0 && t->focus < (int)t->items.size() ? t->items[t->focus].name : L""; bool first = !t->loaded;
    std::unordered_map<wstring, uint64_t> sizes; if (!first) for (auto& e : t->items) if (e.folder() && e.size != UNKNOWN) sizes[e.name] = e.size;        // keep folder sizes until Everything answers again
    t->items = std::move(r->items); t->error = r->error; t->loading = false; t->loaded = true; t->more = false; t->sel.assign(t->items.size(), 0); t->focus = -1; t->total = t->items.size(); int media = 0;
    for (int i = 0; i < (int)t->items.size(); i++) { auto& e = t->items[i]; if (keep.count(e.name)) t->sel[i] = 1; if (e.name == foc) t->focus = t->anchor = i; if (auto s = sizes.find(e.name); s != sizes.end() && e.folder()) e.size = s->second; if (!e.folder() && HasThumb(e)) { wstring x = Ext(e.name); static const std::set<wstring> pv{L".jpg", L".jpeg", L".png", L".webp", L".heic", L".gif", L".bmp", L".cr2", L".cr3", L".nef", L".arw", L".dng", L".mp4", L".mov", L".mkv", L".webm", L".avi"}; media += pv.count(x); } }
    if (first) t->autoTiles = P.autoView && media > 3 && media * 10 >= (int)t->items.size() * 6;
    if (P.sort == SORT_SIZE && !sizes.empty()) SortEnts(t->items, P.sort, P.desc);
    Largest(*t); if (first && t->want.empty()) if (auto s = g_spots.find(t->path); s != g_spots.end() && t == &C()) { t->to = t->scroll = s->second.first; for (int i = 0; i < (int)t->items.size(); i++) if (t->items[i].name == s->second.second) t->focus = t->anchor = i; }
    if (g_renaming >= 0 && t == &C()) { int at = -1; for (int i = 0; i < (int)t->items.size(); i++) if (t->items[i].path() == g_renamePath) at = i; if (at < 0) CloseField(false); else g_renaming = at; }
    Fresh(*t); AskSizes(*t); Redraw();
}
static void Merge(Tab& t, std::vector<Ent>&& v, bool add, uint64_t total) {
    std::set<wstring> keep; wstring foc; if (!add) { for (size_t i = 0; i < t.items.size(); i++) if (t.sel[i]) keep.insert(t.items[i].path()); if (t.focus >= 0 && t.focus < (int)t.items.size()) foc = t.items[t.focus].path(); t.items.clear(); t.sel.clear(); t.focus = -1; }
    for (auto& e : v) { t.sel.push_back(!keep.empty() && keep.count(e.path())); if (!foc.empty() && e.path() == foc) t.focus = t.anchor = (int)t.items.size(); t.items.push_back(std::move(e)); } t.total = total; t.loaded = true; Largest(t); Fresh(t);
}
static void Answer(EvReply& r) {
    if (r.kind == Q_JUMP) { if (g_jump && r.gen == g_jump->gen) { g_jump->found = std::move(r.items); wstring q = Low(EditText()); std::vector<std::pair<int, size_t>> o; for (size_t i = 0; i < g_jump->found.size(); i++) { auto& e = g_jump->found[i]; o.push_back({-(Match(e.name, q) + (e.folder() ? 40 : 0) - (Low(e.dir).find(L"\\program files") != wstring::npos || Low(e.dir).find(L"\\steamapps") != wstring::npos ? 350 : 0)), i}); } std::stable_sort(o.begin(), o.end()); std::vector<Ent> v; for (size_t i = 0; i < o.size() && i < 12; i++) v.push_back(std::move(g_jump->found[o[i].second])); g_jump->found = std::move(v); JumpFilter(); } return; }
    if (r.kind == Q_RECENT) { g_recent = std::move(r.items); for (auto& x : g_tabs) if (x->path.empty() && !x->searching()) Merge(*x, std::vector<Ent>(g_recent), false, g_recent.size()); Redraw(); return; }
    Tab* t = nullptr; for (auto& x : g_tabs) if (x->gen == r.gen) t = x.get(); if (!t) return;
    if (r.kind == Q_SEARCH && t->searching()) { t->loading = t->busy = false; if (t->again) { t->again = false; RunSearch(*t); } bool add = r.offset > 0 && r.offset == t->items.size(); if (r.offset && !add) return; bool got = !r.items.empty(); if (!add && !t->stay) { t->scroll = t->to = 0; } t->stay = false; Merge(*t, std::move(r.items), add, r.total); t->more = got && t->items.size() < r.total; }
    else if (r.kind == Q_SIZES && !t->searching()) {
        std::unordered_map<wstring, uint64_t> m; for (auto& e : r.items) m[e.name] = e.size; for (auto& e : t->items) if (e.folder()) if (auto i = m.find(e.name); i != m.end()) e.size = i->second; Largest(*t);
        if (P.sort == SORT_SIZE) { std::set<wstring> keep; wstring foc = t->focus >= 0 ? t->items[t->focus].name : L""; for (size_t i = 0; i < t->items.size(); i++) if (t->sel[i]) keep.insert(t->items[i].name); SortEnts(t->items, P.sort, P.desc); for (int i = 0; i < (int)t->items.size(); i++) { t->sel[i] = keep.count(t->items[i].name); if (t->items[i].name == foc) t->focus = t->anchor = i; } } t->stamp++;
    }
    Redraw();
}
static void Finished(OpDone* p) {
    std::unique_ptr<OpDone> r(p); Op& o = r->op; size_t n = r->made.size(); if (!r->ok && !r->cancelled && !n) Toast(o.kind == Op::Rename ? L"Windows couldn't rename it. It may be open in a program." : L"That didn't work.", true);
    if (n && !o.undo && !o.forever) { g_undo.push_back(o); if (o.kind == Op::Delete) { g_undo.back().src.clear(); for (auto& m : r->made) g_undo.back().src.push_back(m.first); } g_undoMade.push_back(r->made); if (g_undo.size() > 50) { g_undo.erase(g_undo.begin()); g_undoMade.erase(g_undoMade.begin()); } }
    Tab& t = C(); for (auto& m : r->made) if (!m.second.empty() && !lstrcmpiW(Parent(m.second).c_str(), t.path.c_str())) t.wantMany.insert(m.second); t.renameWanted = (o.kind == Op::NewFolder || o.kind == Op::NewFile) && n;
    if (n) { if (o.undo) Toast(L"Undone."); else if (o.kind == Op::Delete) Toast(Count(n) + (o.forever ? L" deleted." : L" moved to the Recycle Bin."), false, o.forever ? nullptr : L"Undo", Undo); else if (o.kind == Op::Move || o.kind == Op::Copy) Toast(Count(n) + (o.kind == Op::Move ? L" moved." : L" copied."), false, L"Undo", Undo); }
    if (g_other) for (auto& m : r->made) if (!m.second.empty() && Same(Parent(m.second), g_other->path)) g_other->wantMany.insert(m.second);
    for (auto& x : g_tabs) if (x.get() != &t && x.get() != g_other) x->loaded = x->searching() ? x->loaded : false; Load(t, true); if (g_other) Load(*g_other, true); DrivesAsync();
}
wstring DropFolderAt(POINT s) { ScreenToClient(g_wnd, &s); g_mouse = {s.x * 96 / g_ui, s.y * 96 / g_ui}; Redraw(); if (g_settings || g_quick) return L""; for (size_t i = g_dropAt.size(); i--;) if (In(g_dropAt[i].first)) return g_dropAt[i].second; return L""; }
void DropHover(bool on) { g_dropping = on; if (!on) g_mouse = {-1, -1}; Redraw(); }

// ---------- window ----------
static void ScaleUi() { static const float k[] = {.9f, 1, 1.1f, 1.25f}; g_ui = g_dpi * k[P.size]; if (rt) rt->SetDpi(g_ui, g_ui); }
void ResizeForScale() { ScaleUi(); ForgetPictures(); Redraw(); }
static void KeepPlace() {
    WINDOWPLACEMENT p{sizeof p}; GetWindowPlacement(g_wnd, &p); auto& r = p.rcNormalPosition; if (r.right - r.left > 300) { P.x = r.left; P.y = r.top; P.w = r.right - r.left; P.h = r.bottom - r.top; } P.maxed = p.showCmd == SW_SHOWMAXIMIZED;
    P.split = g_other ? IndexOf(g_other) + 1 + (g_otherRight ? 0 : 1000) : 0; P.tabs = std::to_wstring(g_at); for (auto& t : g_tabs) P.tabs += L"|" + t->path; SavePrefs();
}
static int FrameY() { UINT d = (UINT)g_dpi; return GetSystemMetricsForDpi(SM_CYFRAME, d) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d); }
static void OpenGiven(const wstring& a) { wstring p = a; p.erase(std::remove(p.begin(), p.end(), L'"'), p.end()); while (p.size() > 3 && p.back() == L'\\') p.pop_back(); if (p.size() == 2 && p[1] == L':') p += L'\\'; auto t = std::make_unique<Tab>(); if (IsDir(p)) t->path = p; else if (Exists(p)) { t->path = Parent(p); t->want = Leaf(p); } g_tabs.push_back(std::move(t)); g_at = (int)g_tabs.size() - 1; }

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto mouse = [&] { g_mouse = {GET_X_LPARAM(l) * 96 / g_ui, GET_Y_LPARAM(l) * 96 / g_ui}; }; LRESULT out = 0;
    if ((m == WM_INITMENUPOPUP || m == WM_DRAWITEM || m == WM_MEASUREITEM || m == WM_MENUCHAR) && NativeMenuMessage(m, w, l, out)) return out;
    if (g_tabs.empty() && m != WM_NCCALCSIZE) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_NCCALCSIZE: if (w) { auto* p = (NCCALCSIZE_PARAMS*)l; LONG top = p->rgrc[0].top; DefWindowProcW(h, m, w, l); p->rgrc[0].top = top + (IsZoomed(h) ? FrameY() : 0); if (IsZoomed(h)) { APPBARDATA b{sizeof b}; if (SHAppBarMessage(ABM_GETSTATE, &b) & ABS_AUTOHIDE) p->rgrc[0].bottom -= 1; } return 0; }      // leave an auto-hiding taskbar a line to come back on break;
    case WM_NCHITTEST: {
        LRESULT d = DefWindowProcW(h, m, w, l); if (d != HTCLIENT) return d; POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); if (!IsZoomed(h) && p.y < FrameY() - 2) { RECT c; GetClientRect(h, &c); int e = FrameY() * 2; return p.x < e ? HTTOPLEFT : p.x > c.right - e ? HTTOPRIGHT : HTTOP; }
        D2D1_POINT_2F keep = g_mouse; g_mouse = {p.x * 96 / g_ui, p.y * 96 / g_ui}; Zone z = Under(); g_mouse = keep; return z.id == H_CAPTION ? HTCAPTION : z.id == H_MAX ? HTMAXBUTTON : HTCLIENT;
    }
    case WM_NCMOUSEMOVE: { bool on = w == HTMAXBUTTON; if (on != g_hover_max || g_mouse.x >= 0) { g_hover_max = on; g_mouse = {-1, -1}; Redraw(); } TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_NONCLIENT, h, 0}; TrackMouseEvent(&t); break; }
    case WM_NCMOUSELEAVE: g_hover_max = g_down_max = false; Redraw(); break;
    case WM_NCLBUTTONDOWN: CloseField(g_field == F_RENAME); if (!g_menu.empty()) { g_menu.clear(); Redraw(); } if (w == HTMAXBUTTON) { g_down_max = true; return 0; } break;
    case WM_NCLBUTTONUP: if (w == HTMAXBUTTON) { if (g_down_max) ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE); g_down_max = false; return 0; } break;
    case WM_NCLBUTTONDBLCLK: if (w == HTMAXBUTTON) return 0; break;
    case WM_NCACTIVATE: g_active = w; Redraw(); return DefWindowProcW(h, m, w, -1);
    case WM_ACTIVATE: if (LOWORD(w)) { if (GetTickCount64() - g_evPoll > 2000) PollEv(); if (g_field == F_NONE) SetFocus(h); } else if (!g_menu.empty()) { g_menu.clear(); Redraw(); } return 0;
    case WM_SETFOCUS: Redraw(); return 0;
    case WM_PAINT: ValidateRect(h, nullptr); Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (rt && w != SIZE_MINIMIZED) rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l))); Redraw(); UpdateWindow(h); return 0;
    case WM_GETMINMAXINFO: { auto* i = (MINMAXINFO*)l; MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi); i->ptMinTrackSize = {std::min(LONG(680 * g_ui / 96), mi.rcWork.right - mi.rcWork.left), std::min(LONG(420 * g_ui / 96), mi.rcWork.bottom - mi.rcWork.top)}; return 0; }
    case WM_DPICHANGED: { g_dpi = LOWORD(w); ScaleUi(); ForgetPictures(); auto* r = (RECT*)l; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_MOUSEMOVE: { mouse(); g_hover_max = false; TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; TrackMouseEvent(&t); Moved(w); return 0; }
    case WM_MOUSELEAVE: if (!g_dropping) g_mouse = {-1, -1}; Redraw(); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && (HWND)w == h && (g_splitDrag || Under().id == H_SPLIT)) { SetCursor(LoadCursorW(nullptr, IDC_SIZEWE)); return TRUE; } break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: mouse(); if (Under().id == H_PANE) FocusOther(); if (g_field == F_NONE) SetFocus(h); Down(w, m == WM_LBUTTONDBLCLK); return 0;
    case WM_LBUTTONUP: mouse(); Up(); return 0;
    case WM_CAPTURECHANGED: if ((HWND)l != h) { g_band = g_thumb = g_splitDrag = false; g_press = g_tabDrag = -1; Redraw(); } return 0;
    case WM_MBUTTONDOWN: { mouse(); if (Under().id == H_PANE) FocusOther(); Zone z = Under(); if (z.alt && g_menu.empty()) z.alt(); return 0; }
    case WM_XBUTTONUP: if (g_settings) { g_settings = false; Redraw(); } else if (GET_XBUTTON_WPARAM(w) == XBUTTON1) GoBack(); else GoForward(); return TRUE;
    case WM_RBUTTONUP: {
        mouse(); if (g_settings || g_ask || g_quick || g_batch || g_jump) return 0; if (!g_menu.empty()) { g_menu.clear(); Redraw(); UpdateWindow(h); } if (Under().id == H_PANE) FocusOther(); CloseField(g_field == F_RENAME); Zone z = Under(); Tab& t = C();
        if (z.id == H_NONE) return 0; if (z.id == H_ROW) { if (!t.sel[z.arg]) SelOne(z.arg); else t.focus = z.arg; ItemMenu(g_mouse); } else if (z.id == H_LIST) { SelNone(); ItemMenu(g_mouse); }
        else if (z.id == H_TAB) { int i = z.arg; ShowMenu({{L"\xE710", L"New tab", L"Ctrl+T", [] { NewTab(L""); }}, {L"\xE8C8", L"Duplicate", L"", [i] { wstring p = g_tabs[i]->path; NewTab(p); }}, {L"", L"", L"", {}}, {L"\xE711", L"Close", L"Ctrl+W", [i] { CloseTab(i); }}, {L"\xE8BB", L"Close the others", L"", [i] { g_other = nullptr; for (int k = (int)g_tabs.size(); k--;) if (k != i) g_tabs.erase(g_tabs.begin() + k); g_at = 0; Activate(0); }, g_tabs.size() > 1}}, g_mouse); }
        else if (z.id == H_CRUMB) for (size_t i = g_dropAt.size(); i--;) if (In(g_dropAt[i].first)) { FolderMenu(g_dropAt[i].second, g_mouse); break; }
        Redraw(); return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); g_mouse = {p.x * 96 / g_ui, p.y * 96 / g_ui}; float d = GET_WHEEL_DELTA_WPARAM(w) / 120.f; if (g_settings) { SettingsWheel(d * 100); return 0; } if (g_ask || g_batch) return 0; if (g_jump) { int n = (int)g_jump->shown.size(); if (n) g_jump->pick = std::clamp(g_jump->pick + (d > 0 ? -1 : 1), 0, n - 1); Redraw(); return 0; } if (!g_menu.empty()) { g_menu.clear(); }
        if (g_quick) { if (g_qMax > 0) { g_qTo = std::clamp(g_qTo - d * 90, 0.f, g_qMax); Redraw(); } else MoveFocus(d > 0 ? -1 : 1, false); return 0; } bool far_ = g_other && Under().id == H_PANE; Tab& t = far_ ? *g_other : C();
        if (far_) { t.to = std::max(0.f, t.to - d * (Tiles(t) ? CELL[P.tile] * .75f : ROW * 3)); Redraw(); return 0; } if (w & MK_CONTROL) { if (Tiles(t)) { int s = std::clamp((int)P.tile + (d > 0 ? 1 : -1), 0, 2); if (d < 0 && !P.tile) SetView(0); else { P.tile = s; SavePrefs(); Reveal(t.focus); } } else if (d > 0) { P.tile = 0; SetView(1); } Redraw(); return 0; }
        if (g_mouse.x < PAD + SIDE) g_sideTo = std::clamp(g_sideTo - d * 90, 0.f, g_sideMax); else t.to = std::clamp(t.to - d * (Tiles(t) ? CellH() * .9f : ROW * 3), 0.f, MaxScroll()); Redraw(); return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN: if (Key(w)) return 0; break;
    case WM_SYSCHAR: if (w == VK_RETURN || w == 'd' || w == 'D') return 0; break;
    case WM_CHAR: if (GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) < 0) Typed((wchar_t)w); return 0;
    case WM_COMMAND: if (HIWORD(w) == EN_CHANGE && !g_filling) { if (g_field == F_SEARCH) SetQuery(EditText()); else if (g_field == F_BATCH) Redraw(); else if (g_field == F_JUMP) JumpTyped(); } return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)w, RGB(T.text >> 16 & 255, T.text >> 8 & 255, T.text & 255)); SetBkColor((HDC)w, RGB(g_editBg >> 16 & 255, g_editBg >> 8 & 255, g_editBg & 255)); return (LRESULT)g_editBrush;
    case WM_COPYDATA: { EvReply r; auto* c = (COPYDATASTRUCT*)l; if (EvMessage(c, r)) { Answer(r); return TRUE; } return FALSE; }
    case WM_DEVICECHANGE: if (w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE || w == DBT_DEVNODES_CHANGED) SetTimer(h, 8, 600, nullptr); return TRUE;
    case WM_TIMER:
        if (w == 2 && GetTickCount64() >= g_toastUntil) { KillTimer(h, 2); g_toast.clear(); Redraw(); }
        if (w == 4) { KillTimer(h, 4); if (g_field != F_RENAME && !g_band && g_press < 0 && !g_splitDrag) { if (!C().searching()) Load(C(), true); if (g_other && !g_other->searching()) Load(*g_other, true); } else SetTimer(h, 4, 600, nullptr); }
        if (w == 5) { KillTimer(h, 5); RunSearch(C()); }
        if (w == 6) { static int n; PollEv(); if (g_ev == EV_READY || ++n > 120) { KillTimer(h, 6); n = 0; } }
        if (w == 7) { KillTimer(h, 7); Redraw(); }
        if (w == 8) { KillTimer(h, 8); DrivesAsync(); }
        if (w == 9) Redraw();
        return 0;
    case M_LISTED: Arrived((Listed*)l); return 0;
    case M_FOUND: { std::unique_ptr<Found> f((Found*)l); for (auto& t : g_tabs) if (t->gen == f->gen && t->searching()) { Merge(*t, std::move(f->items), true, f->total); t->loading = !f->done; if (f->done) { SortEnts(t->items, P.sort, P.desc); t->sel.assign(t->items.size(), 0); t->focus = -1; t->stamp++; } Redraw(); } return 0; }
    case M_DUPS: { std::unique_ptr<DupFound> f((DupFound*)l); for (auto& t : g_tabs) if (t->gen == f->gen && t->dups) { t->dupStep = f->step; t->dupN = f->n; if (f->done) { t->items = std::move(f->items); t->sel.assign(t->items.size(), 0); t->focus = t->anchor = -1; t->total = t->items.size(); t->loading = false; Largest(*t); } Redraw(); } return 0; }
    case M_HASHED: { std::unique_ptr<wstring> s((wstring*)l); if (s->empty()) Toast(L"Windows couldn't read that file.", true); else { CopyText(*s); Toast(L"SHA-256 copied: " + s->substr(0, 16) + L"\x2026"); } return 0; }
    case M_MEDIA: Redraw(); return 0;
    case M_PIXELS: PixelsArrived(l); Redraw(); return 0;
    case M_OPDONE: Finished((OpDone*)l); return 0;
    case M_DETAIL: { std::unique_ptr<Detail> d((Detail*)l); if (g_detailFor.starts_with(d->path)) { g_detail = std::move(d); Redraw(); } return 0; }
    case M_DRIVES: { std::unique_ptr<std::vector<Drive>> v((std::vector<Drive>*)l); g_drives = *v; NameDrives(g_drives); Redraw(); return 0; }
    case M_SHELL: { LONG e = 0; PIDLIST_ABSOLUTE* p = nullptr; if (HANDLE k = SHChangeNotification_Lock((HANDLE)w, (DWORD)l, &p, &e)) SHChangeNotification_Unlock(k); SetTimer(h, 4, 250, nullptr); return 0; }
    case M_ZIPPED: { std::unique_ptr<Zipped> z((Zipped*)l); if (!z->out) g_zipping = false; if (!z->error.empty()) Toast(z->error, true); else { wstring p = z->path; if (!lstrcmpiW(Parent(p).c_str(), C().path.c_str())) C().wantMany.insert(p); g_undo.push_back({Op::Copy}); g_undoMade.push_back({{L"", p}}); bool out = z->out; Toast((out ? L"Unpacked to " : L"Made ") + Leaf(p) + L".", false, out ? L"Open" : L"Show", [p, out] { if (out) Navigate(p); else { Navigate(Parent(p)); C().want = Leaf(p); } }); } if (C().path == Parent(z->path)) Load(C(), true); return 0; }
    case M_PENDING: if (w == 1) { if (g_field == F_RENAME && GetFocus() != g_edit) CloseField(true); } else RunPending(); return 0;
    case WM_QUERYENDSESSION: KeepPlace(); return TRUE;
    case WM_DESTROY: MediaStop(); KeepPlace(); EndDrop(); Watch(L""); ShowWindow(h, SW_HIDE); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int show) {
    OleInitialize(nullptr); (void)args; int n = 0; LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &n); wstring given = n > 1 ? av[1] : L"", second = n > 2 ? av[2] : L""; LocalFree(av);
    if (given == L"--selftest") { g_ui = 96; ExitProcess(SelfTest(second.empty() ? L"selftest.txt" : second)); }
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) if (auto f = (int(WINAPI*)(int))(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135))) f(1);      // dark Windows menus
    LoadPrefs(); 
    if (!InitDrawing()) { MessageBoxW(nullptr, L"Shelf couldn't start Direct2D, the part of Windows it draws with.", APP, MB_ICONERROR); return 1; }
    for (auto& k : KNOWN) g_knownPaths.push_back(Known(*k.id));
    auto split = [](const wstring& s) { std::vector<wstring> v; size_t i = 0; while (i <= s.size()) { auto j = s.find(L'|', i); if (j == s.npos) j = s.size(); v.push_back(s.substr(i, j - i)); i = j + 1; } return v; };
    LoadColours();
    { auto v = split(P.visits); for (size_t i = 0; i + 2 < v.size() && g_visits.size() < 60; i += 3) if (!v[i].empty()) g_visits.push_back({v[i], std::clamp(_wtoi(v[i + 1].c_str()), 1, 999), _wtoi64(v[i + 2].c_str())}); }
    if (P.pins.empty()) { for (auto& p : g_knownPaths) if (!p.empty()) g_pins.push_back(p); } else for (auto& p : split(P.pins)) if (!p.empty()) g_pins.push_back(p);

    WNDCLASSEXW c{sizeof c}; c.style = CS_DBLCLKS; c.lpfnWndProc = WndProc; c.hInstance = inst; c.lpszClassName = L"ShelfWindow"; c.hCursor = LoadCursorW(nullptr, IDC_ARROW); c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)); RegisterClassExW(&c);
    g_dpi = g_ui = (float)GetDpiForSystem();
    g_wnd = CreateWindowExW(0, c.lpszClassName, APP, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, inst, nullptr);
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_wnd, nullptr, inst, nullptr); SetWindowSubclass(g_edit, EditProc, 1, 0); SendMessageW(g_edit, EM_SETLIMITTEXT, 4000, 0);
    ChangeWindowMessageFilterEx(g_wnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    int others = 0; EnumWindows([](HWND w, LPARAM p) -> BOOL { wchar_t n[32]; if (w != g_wnd && GetClassNameW(w, n, 32) && !wcscmp(n, L"ShelfWindow")) ++*(int*)p; return TRUE; }, (LPARAM)&others);
    RECT saved{(int)P.x + others * 30, (int)P.y + others * 30, int(P.x + P.w) + others * 30, int(P.y + P.h) + others * 30}; bool placed = P.w >= 300 && P.h >= 300 && MonitorFromRect(&saved, MONITOR_DEFAULTTONULL); if (placed) SetWindowPos(g_wnd, nullptr, saved.left, saved.top, P.w, P.h, SWP_NOZORDER);
    g_dpi = (float)GetDpiForWindow(g_wnd); ScaleUi(); float k = g_ui / 96;
    if (!placed) { MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(g_wnd, MONITOR_DEFAULTTONEAREST), &mi); auto& a = mi.rcWork; int ww = std::min(int(1240 * k), int(a.right - a.left)), wh = std::min(int(780 * k), int(a.bottom - a.top)); SetWindowPos(g_wnd, nullptr, a.left + (a.right - a.left - ww) / 2, a.top + (a.bottom - a.top - wh) / 2, ww, wh, SWP_NOZORDER); }
    if (!P.image.empty() && !LoadBackdropImage(P.image)) P.image.clear();

        if (!given.empty()) OpenGiven(given); else if (P.start == 1 && !P.tabs.empty() && !others) { auto v = split(P.tabs); for (size_t i = 1; i < v.size() && i < 40; i++) { auto t = std::make_unique<Tab>(); t->path = v[i].empty() || v[i].starts_with(L"\\\\") || IsDir(v[i]) ? v[i] : L""; g_tabs.push_back(std::move(t)); } g_at = std::clamp(_wtoi(v[0].c_str()), 0, std::max(0, (int)g_tabs.size() - 1)); }
    if (g_tabs.empty()) g_tabs.push_back(std::make_unique<Tab>());
    ApplyTheme(); MARGINS mg{0, 0, 1, 0}; DwmExtendFrameIntoClientArea(g_wnd, &mg); SetWindowPos(g_wnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    MendExplorer(); InitDrop(); DrivesAsync(); PollEv(); if (g_ev == EV_STOPPED && P.startEv && EvStart()) g_ev = EV_LOADING; if (g_ev == EV_LOADING) SetTimer(g_wnd, 6, 700, nullptr);
    if (given.empty() && P.split && !others) { size_t i = P.split % 1000 - 1; if (i < g_tabs.size() && (int)i != g_at) { g_other = g_tabs[i].get(); g_otherRight = P.split < 1000; Load(*g_other); } }
    Load(C()); ShowWindow(g_wnd, P.maxed && show != SW_SHOWMINNOACTIVE ? SW_SHOWMAXIMIZED : show); SetFocus(g_wnd);
    MSG msg; while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    ExitProcess(0);     // helper threads may still be reading; nothing of ours is left to finish
}
