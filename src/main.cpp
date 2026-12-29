#include "app.h"
#include "update.h"
#include <thread>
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
enum { SORT_NAME, SORT_DATE, SORT_TYPE, SORT_SIZE, SORT_MADE };

// ---------- tabs ----------
struct Tab {
    wstring path, query, error, filter; std::vector<wstring> back, fwd; std::vector<Ent> all;       // filter, all: what you typed in the Recycle Bin, and everything that is in there
    std::vector<Ent> items; std::vector<char> sel; int focus = -1, anchor = -1;
    int scope = 0, kind = 0, view = -1;         // view: -1 worked out from the folder
    float scroll = 0, to = 0; bool loaded = false, loading = false, more = false, autoTiles = false; unsigned gen = 0; uint64_t total = 0, largest = 0;
    ULONGLONG asked = 0; wstring want;          // want: select this one once the folder is read
    std::set<wstring> wantMany; bool renameWanted = false, stay = false, busy = false, again = false;
    unsigned stamp = 0, placed = ~0u, mapped = ~0u; float rowWas = 0, mapW = 0, mapH = 0;       // stamp grows when the items change, so positions are only worked out again when needed
    std::vector<float> tops; std::vector<std::pair<float, wstring>> heads; std::vector<D2D1_RECT_F> map;
    bool gallery = false;                       // every photo and video, newest first: also a kind of search
    std::vector<unsigned short> col; float colW = 0;      // tiles in groups: which column each one is in
    struct Flow { float x, y; unsigned drawn; }; std::unordered_map<wstring, Flow> flow; std::unordered_map<wstring, double> born; double came = -1e9, sized = -1e9; int dir = 0;      // for moving things to their new place smoothly
    bool dups = false; int dupStep = 0; uint64_t dupN = 0;      // the duplicate finder is a kind of search
    struct { unsigned stamp = ~0u; int dirs = 0, files = 0; uint64_t bytes = 0, inFiles = 0; bool all = true; std::vector<std::pair<uint64_t, std::pair<const wchar_t*, UINT32>>> kinds; } sum;       // what's inside, for the preview
    bool searching() const { return !query.empty() || kind || dups || gallery; }
    int count() const { int n = 0; for (char c : sel) n += c; return n; }
};
static std::vector<std::unique_ptr<Tab>> g_tabs; static int g_at = 0; static unsigned g_gen = 1;
static Tab& C() { return *g_tabs[g_at]; }
static double Clock() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER n; QueryPerformanceCounter(&n); return double(n.QuadPart) * 1000 / f.QuadPart; }
static Tab* g_other; static bool g_otherRight = true, g_mainPane = true, g_splitDrag; static D2D1_RECT_F g_panes{};       // split view: the tab in the other half, and which half that is
static int IndexOf(const Tab* p) { for (size_t i = 0; i < g_tabs.size(); i++) if (g_tabs[i].get() == p) return (int)i; return -1; }
static void WatchAll() { Watch(C().path, g_other ? g_other->path : L""); }
struct Visit { wstring path; int count; long long day; }; static std::vector<Visit> g_visits;      // folders you go to, for Home and the command box
static long long Today() { FILETIME f; GetSystemTimeAsFileTime(&f); return (long long)((uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 864000000000ull); }
static double Worth(const Visit& v) { return v.count / (1 + .15 * double(std::max(0ll, Today() - v.day))); }
static bool Same(const wstring& a, const wstring& b) { return !lstrcmpiW(a.c_str(), b.c_str()); }
static void KeepVisits() { P.visits.clear(); for (auto& v : g_visits) P.visits += v.path + L"|" + std::to_wstring(v.count) + L"|" + std::to_wstring(v.day) + L"|"; }
static void OnUi(std::function<void()> f);
static void PruneVisits() {      // folders that are gone don't belong on Home. A drive that isn't plugged in right now is another matter
    std::vector<wstring> p; for (auto& v : g_visits) if (v.path.size() > 3 && v.path[1] == L':') p.push_back(v.path); if (p.empty()) return;
    std::thread([p] { std::set<wstring> gone; for (auto& x : p) if (x.size() < 248 && Exists(x.substr(0, 3)) && !Exists(x)) gone.insert(x); if (!gone.empty()) OnUi([gone] { std::erase_if(g_visits, [&](auto& v) { return gone.count(v.path) > 0; }); KeepVisits(); SavePrefs(); Redraw(); }); }).detach();
}
static void Visited(const wstring& p) {
    if (p.empty()) return; bool hit = false; for (auto& v : g_visits) if (Same(v.path, p)) { if (v.count < 999) v.count++; v.day = Today(); hit = true; } if (!hit) g_visits.push_back({p, 1, Today()});
    std::stable_sort(g_visits.begin(), g_visits.end(), [](auto& a, auto& b) { return Worth(a) > Worth(b); }); if (g_visits.size() > 60) { auto keep = std::find_if(g_visits.begin(), g_visits.end(), [&](auto& v) { return Same(v.path, p); }); if (keep - g_visits.begin() >= 60) g_visits[59] = *keep; g_visits.resize(60); }
    KeepVisits();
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
static std::vector<Op> g_redo; static std::set<wstring> g_treeOpen, g_treeAsked; static std::map<wstring, std::vector<wstring>> g_tree; static std::map<wstring, std::vector<Ent>> g_colItems; static std::map<wstring, float> g_colScroll; static int g_opPart = -1, g_opKind; static ULONGLONG g_opAt; static D2D1_RECT_F g_quickFrom{}, g_pathBar{}; static int g_headDrag; static float g_headRight;
constexpr unsigned COLGEN = 0x10000;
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
struct Ask { wstring title, text; const wchar_t* yes; bool danger; std::function<void()> act, no; const wchar_t* noText = L"Cancel"; };
static std::unique_ptr<Ask> g_ask;
static ULONGLONG g_askAt;
static void LeaveSearch();
static void Question(wstring title, wstring text, const wchar_t* yes, bool danger, std::function<void()> f) { LeaveSearch(); g_askAt = GetTickCount64(); g_ask.reset(new Ask{std::move(title), std::move(text), yes, danger, std::move(f)}); Restart(L"ask", 0); Redraw(); }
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
static void LeaveSearch() { if (g_field == F_SEARCH || g_field == F_PATH) CloseField(false); }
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
static bool Bin(const Tab& t) { return !t.searching() && IsBin(t.path); }
static DWORD& SortOf(const Tab& t) { return Bin(t) ? P.binSort : P.sort; }       // the Recycle Bin has its own order: newest first
static DWORD& DescOf(const Tab& t) { return Bin(t) ? P.binDesc : P.desc; }
static const wstring& Typed(const Tab& t) { return Bin(t) ? t.filter : t.query; }
static int View(const Tab& t) { if (t.gallery) return 1; if (t.searching()) return t.view == 1; if (t.path.empty() || Bin(t)) return 0; int v = t.view >= 0 ? t.view : t.autoTiles ? 1 : (int)P.view; return v == 3 && g_other ? 0 : v; }
static bool Grouped(const Tab& t) { return t.gallery || (P.group && !t.searching() && !t.path.empty() && View(t) < 2); }
static bool Tiles(const Tab& t) { return View(t) == 1; }
static bool Map(const Tab& t) { return View(t) == 2; }
static bool Home(const Tab& t) { return t.path.empty() && !t.searching(); }
static float HomeHead(float w);
static float ListW() { return g_list.right - g_list.left; }
static int Cols() { float w = ListW() - 16; return Home(C()) ? std::max(1, int((w - 8) / 176)) : std::max(1, int(w / CELL[P.tile])); }
static float CellH() { return Home(C()) ? 168 : CELL[P.tile] * .78f + 46; }
static void Place(Tab& t);
static float ContentTop() { return Home(C()) ? HomeHead(ListW()) : 0; }
// ---------- groups: they follow whatever the list is sorted by ----------
static wstring GroupOf(const Ent& e, DWORD by, bool months = false) {
    if (months || by == SORT_DATE || by == SORT_MADE) {
        uint64_t at = by == SORT_MADE && !months ? e.made : e.time; if (!at) return L"Unknown"; FILETIME f{DWORD(at), DWORD(at >> 32)}; SYSTEMTIME u, s, n; FileTimeToSystemTime(&f, &u); SystemTimeToTzSpecificLocalTime(nullptr, &u, &s); GetLocalTime(&n);
        auto day = [](SYSTEMTIME x) { x.wHour = x.wMinute = x.wSecond = x.wMilliseconds = 0; FILETIME q; SystemTimeToFileTime(&x, &q); return (long long)((uint64_t(q.dwHighDateTime) << 32 | q.dwLowDateTime) / 864000000000ull); }; long long d = day(n) - day(s);
        static const wchar_t* mo[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"}; if (months && d >= 7) return wstring(mo[(s.wMonth - 1) % 12]) + L" " + std::to_wstring(s.wYear);
        return d < 0 ? L"In the future" : d == 0 ? L"Today" : d == 1 ? L"Yesterday" : d < 7 ? L"Last 7 days" : d < 31 ? L"Last month" : s.wYear == n.wYear ? L"Earlier this year" : std::to_wstring(s.wYear);
    }
    if (e.folder() && by != SORT_SIZE) return L"Folders";
    if (by == SORT_TYPE) return TypeName(e);
    if (by == SORT_SIZE) return e.size == UNKNOWN ? L"Size not known" : e.size >= 1ull << 30 ? L"Over 1 GB" : e.size >= 100u << 20 ? L"100 MB to 1 GB" : e.size >= 10u << 20 ? L"10 to 100 MB" : e.size >= 1u << 20 ? L"1 to 10 MB" : e.size ? L"Under 1 MB" : L"Empty";
    wchar_t c = e.name.empty() ? L'#' : e.name[0]; CharUpperBuffW(&c, 1); return IsCharAlphaW(c) ? wstring(1, c) : L"0\x2013" L"9 and signs";
}
static void Place(Tab& t) {
    bool tiles = View(t) == 1; int across = tiles ? Cols() : 0; float key = tiles ? 1000 + across * 1000 + CellH() : ROW;
    if (t.placed == t.stamp && t.rowWas == key && t.tops.size() == t.items.size() + 1) return;
    t.placed = t.stamp; t.rowWas = key; t.tops.clear(); t.heads.clear(); float y = 0; wstring last; bool g = Grouped(t);
    if (tiles) {
        t.col.clear(); int at = 0; float ch = CellH(); y = 4; for (auto& e : t.items) { wstring k = GroupOf(e, SortOf(t), t.gallery); if (k != last || t.heads.empty()) { if (at) y += ch, at = 0; t.heads.push_back({y, k}); y += GROUP; last = k; } t.tops.push_back(y); t.col.push_back((unsigned short)at); if (++at == across) at = 0, y += ch; }
        t.tops.push_back(at ? y + ch : y); return;
    }
    if (t.dups) {
        for (size_t i = 0; i < t.items.size(); i++) { auto& e = t.items[i]; if (!i || t.items[i - 1].group != e.group) { size_t n = i; while (n < t.items.size() && t.items[n].group == e.group) n++; t.heads.push_back({y, F(L"%d copies  \x00B7  %s each", int(n - i), Bytes((double)e.size).c_str())}); y += GROUP; } t.tops.push_back(y); y += ROW; }
        t.tops.push_back(y); return;
    }
    for (auto& e : t.items) { if (g) { wstring k = GroupOf(e, SortOf(t)); if (k != last || t.heads.empty()) { t.heads.push_back({y, k}); y += GROUP; last = k; } } t.tops.push_back(y); y += ROW; }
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
    int c = Cols(); float w = (ListW() - 16) / c; if (Grouped(t)) { Place(t); return R(8 + t.col[i] * w, t.tops[i], w, CellH()); } return R(8 + i % c * w, 6 + i / c * CellH(), w, CellH());
}
static float ContentH() {
    Tab& t = C(); int n = (int)t.items.size(), c = Cols(); if (Map(t)) return 0; if (Home(t)) return ContentTop() + (P.homeRecent ? (n + c - 1) / c * CellH() : 0) + 16;
    if (!Tiles(t) || Grouped(t)) { Place(t); return t.tops[n] + 8; } return (n + c - 1) / c * CellH() + 14;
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
static void Cancel(Tab& t) { g_listing[t.gen & 4095] = false; t.gen = ++g_gen & 0xFFF; if (!t.gen) t.gen = ++g_gen & 0xFFF; }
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
    if (t.path.empty()) { PruneVisits(); t.stamp++; t.items = g_recent; t.sel.assign(t.items.size(), 0); if (t.focus >= (int)t.items.size()) t.focus = t.anchor = -1; t.total = t.items.size(); t.loading = false; t.loaded = true; t.error.clear(); DrivesAsync(); if (g_ev == EV_READY) AskRecent(); else if (P.homeRecent) RecentLinksAsync(); }
    else ListAsync(t.path, t.gen, P.hidden, SortOf(t), DescOf(t));
    if (&t == &C()) SetWindowTextW(g_wnd, (Nice(t.path) + L" - " APP).c_str()); WatchAll();
    if (keep) SetTimer(g_wnd, 15, 1600, nullptr);
    SetTimer(g_wnd, 7, 160, nullptr); Redraw();       // "Reading..." only shows when it takes a moment
}
static const wchar_t* SEEN = L"jpg;jpeg;png;gif;webp;bmp;heic;heif;avif;tif;tiff;cr2;cr3;nef;arw;dng;raf;mp4;mov;mkv;webm;avi;m4v";      // what the gallery shows
static std::vector<wstring> GalleryRoots() { std::vector<wstring> v; for (auto id : {FOLDERID_Pictures, FOLDERID_Videos, FOLDERID_Desktop, FOLDERID_Downloads, FOLDERID_Documents}) if (wstring k = Known(id); !k.empty()) v.push_back(k); return v; }
static void RunSearch(Tab& t, bool more) {
    if (!t.searching()) { Load(t); return; }
    if (t.dups) { if (more) return; Cancel(t); t.items.clear(); t.sel.clear(); t.stamp++; t.focus = t.anchor = -1; t.scroll = t.to = 0; t.total = 0; t.more = t.busy = t.again = false; t.error.clear(); t.loading = true; t.loaded = true; t.dupStep = 0; t.dupN = 0; t.asked = GetTickCount64(); DupsAsync(t.path, t.gen); SetTimer(g_wnd, 7, 160, nullptr); Redraw(); return; }
    if (!more) { if (t.busy && g_ev == EV_READY && GetTickCount64() - t.asked < 2000) { t.again = true; return; } Cancel(t); t.error.clear(); }       // ask again once the running question is answered
    t.loading = true; t.asked = GetTickCount64(); const Kind& k = KINDS[t.kind]; bool here = !t.scope && !t.path.empty();
    if (g_ev != EV_READY && GetTickCount64() - g_evPoll > 1500) PollEv();
    if (g_ev == EV_READY) {
        wstring q = (here ? EvInside(t.path) : L"") + (t.kind == 1 ? L"folder: " : *k.exts ? wstring(L"ext:") + k.exts + L" " : L"") + (t.query.find_first_of(L"|<>") != wstring::npos ? L"<" + t.query + L">" : t.query); int by = P.sort == SORT_MADE ? SORT_DATE : (int)P.sort; bool down = P.desc;
        if (t.gallery) { wstring f; for (auto& r : GalleryRoots()) f += (f.empty() ? L"<" : L"|") + EvInside(r); q = f + L"> ext:" + SEEN + L" !\\AppData\\ !\\node_modules\\ !\\.git\\ " + t.query; by = SORT_DATE; down = true; }
        if (EvQuery(Q_SEARCH, t.gen, q, by, down, t.stay ? std::max<DWORD>(1000, (DWORD)t.items.size()) : 1000, more ? (DWORD)t.items.size() : 0)) { t.busy = true; SetTimer(g_wnd, 7, 160, nullptr); return; }
        g_ev = EvCheck();
    }
    if (more) { t.loading = false; return; }
    t.items.clear(); t.sel.clear(); t.focus = t.anchor = -1; t.total = 0; t.scroll = t.to = 0; t.more = false; t.stamp++;
    std::vector<wstring> roots; if (here) roots = {t.path}; else for (auto& d : g_drives) if (d.type == DRIVE_FIXED) roots.push_back(d.root);
    if (t.gallery) roots = GalleryRoots(); ScanAsync(roots, t.query, t.gallery ? SEEN : k.exts, t.gen); Redraw();
}
static void Refilter(Tab& t); static Tab* g_asking;      // the tab whose search text is still being typed
static void SetQuery(const wstring& q) {
    Tab& t = C(); if (Bin(t)) { if (t.filter != q) { t.filter = q; Refilter(t); } return; } if (t.query == q) return;
    if (t.dups) { StopDups(); t.dups = false; } bool was = t.searching(); t.query = q; if (!was) t.scope = t.path.empty() ? 1 : (int)P.scope;
    if (!t.searching()) { Load(t); return; }
    if (g_ev == EV_READY) RunSearch(t); else g_asking = &t, SetTimer(g_wnd, 5, 260, nullptr);
}
static void Remember(Tab& t) { if (!t.searching()) g_spots[t.path] = {t.to, t.focus >= 0 && t.focus < (int)t.items.size() ? t.items[t.focus].name : L""}; }
static void Navigate(const wstring& p0, bool push) {
    CloseField(false); g_quick = false; Tab& t = C(); wstring p = p0; if (p.size() == 2 && p[1] == L':') p += L'\\'; while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    Remember(t); wstring from = t.path; if (push && (p != t.path || t.searching())) { t.back.push_back(t.path); t.fwd.clear(); if (t.back.size() > 100) t.back.erase(t.back.begin()); }
    bool fromSearch = t.searching(); if (t.dups) StopDups(), t.dups = false; t.gallery = false; t.query.clear(), t.filter.clear(); t.kind = 0; t.path = p; if (p.empty()) for (auto& d : g_drives) Restart(L"ring" + d.root, 0); t.dir = fromSearch ? 0 : p.size() > from.size() && p.starts_with(from) && !from.empty() ? 1 : from.starts_with(p) || (!from.empty() && Parent(from) == p) ? -1 : Parent(p) == from && !from.empty() ? 1 : 0; t.flow.clear(); t.born.clear(); if (push) Visited(p); if (Parent(from) == p && !from.empty()) t.want = from.size() <= 3 ? from : Leaf(from);      // going up: stay on the folder we came out of
    Load(t); Restart(L"page", 0);
}
static void GoBack() { Tab& t = C(); if (t.gallery && !t.back.empty()) { wstring p = t.back.back(); t.back.pop_back(); Navigate(p, false); return; } if (t.searching()) { Navigate(t.path, false); return; } if (t.back.empty()) return; t.fwd.push_back(t.path); wstring p = t.back.back(); t.back.pop_back(); Navigate(p, false); }
static void GoForward() { Tab& t = C(); if (t.fwd.empty()) return; t.back.push_back(t.path); wstring p = t.fwd.back(); t.fwd.pop_back(); Navigate(p, false); }
static void OpenGallery() { CloseField(false); g_quick = false; if (g_settings) g_settings = false; Tab& t = C(); if (t.gallery) return; Remember(t); if (t.dups) StopDups(), t.dups = false; t.back.push_back(t.path); t.fwd.clear(); t.path.clear(); t.query.clear(), t.filter.clear(); t.kind = 0; t.gallery = true; t.view = -1; t.dir = 0; t.items.clear(); t.sel.clear(); t.stamp++; t.focus = t.anchor = -1; t.scroll = t.to = 0; t.flow.clear(); t.born.clear(); t.came = -1e9; RunSearch(t); SetWindowTextW(g_wnd, L"Gallery - " APP); Restart(L"page", 0); }
static void GoUp() { Tab& t = C(); if (t.searching() || !t.path.empty()) Navigate(t.searching() ? t.path : Parent(t.path)); }
static void FocusOther() {      // the other half becomes the one in use; nothing moves on screen
    if (!g_other) return; CloseField(g_field == F_RENAME); Tab* me = &C(); int i = IndexOf(g_other); if (i < 0) { g_other = nullptr; return; }
    g_at = i; g_other = me; g_otherRight = !g_otherRight; SetWindowTextW(g_wnd, (Nice(C().path) + L" - " APP).c_str()); Redraw(); UpdateWindow(g_wnd);
}
static void Activate(int i) { i = std::clamp(i, 0, (int)g_tabs.size() - 1); if (g_other && g_tabs[i].get() == g_other) { FocusOther(); return; } CloseField(g_field == F_RENAME); g_quick = false; g_at = i; Tab& t = C(); if (!t.loaded && !t.loading) Load(t); else { WatchAll(); Load(t, true); } SetWindowTextW(g_wnd, (Nice(t.path) + L" - " APP).c_str()); Restart(L"page", 0); t.came = Clock(); t.dir = 0; t.flow.clear(); Redraw(); }
static void NewTab(const wstring& p, bool show = true) { auto t = std::make_unique<Tab>(); t->path = p; Restart(L"tabw" + std::to_wstring((UINT_PTR)t.get()), 30); g_tabs.insert(g_tabs.begin() + std::min<size_t>(g_at + 1, g_tabs.size()), std::move(t)); if (show) Activate(g_at + 1); else Redraw(); }
static void CloseTab(int i) {
    if (g_tabs.size() == 1) { PostMessageW(g_wnd, WM_CLOSE, 0, 0); return; }
    g_closed.push_back(g_tabs[i]->path); if (g_closed.size() > 20) g_closed.erase(g_closed.begin());
    if (g_tabs[i]->dups) StopDups(); g_listing[g_tabs[i]->gen & 4095] = false;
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
static void EmptyBin(); static void RestorePicked(); static void SortMenu(D2D1_POINT_2F at); static void NewMenu(D2D1_POINT_2F at);
static bool InZip(const wstring& p) { return Special(p) && !p.starts_with(L"::") && !p.starts_with(L"\\\\"); }
static bool ZipStop(const wstring& p) {      // Windows' own ZIP folders fail at changes when another program is set for ZIPs, so inside one you only look and copy out
    if (!InZip(p)) return false; wstring z = p; while (!z.empty() && Special(Parent(z))) z = Parent(z);
    Toast(L"A ZIP can't be changed from here. Unpack it first.", false, L"Unpack", [z] { UnzipAsync(z); Toast(L"Unpacking\x2026"); }); return true;
}
static void Open(int i, bool tab = false) {
    Tab& t = C(); if (i < 0 || i >= (int)t.items.size()) return; Ent e = t.items[i]; wstring p = e.path();
    if (Bin(t)) { Toast(L"Restore it first, then you can open it.", false, L"Restore", RestorePicked); return; }
    if (!e.folder() && Archive(p) && !Special(t.path) && ExplorerOpens(Ext(p))) { KnowPlace(p, Leaf(p), Parent(p)); if (tab) NewTab(p, false); else Navigate(p); return; }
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
    auto p = Picked(); if (p.empty()) return; Tab& t = C();
    wstring what = p.size() == 1 ? L"\x201C" + t.items[std::find_if(t.sel.begin(), t.sel.end(), [](char c) { return c; }) - t.sel.begin()].name + L"\x201D" : Count(p.size());
    auto go = [p, forever] { Op o{Op::Delete, p}; o.forever = forever; RunOp(o); };
    if (Bin(t)) { Question(L"Delete " + what + L" for good?", p.size() == 1 ? L"You can't get it back." : L"You can't get them back.", L"Delete for good", true, [p] { Later([p] { int n = BinVerb(p, "delete"); Toast(n ? Count(n) + L" deleted for good." : L"Windows couldn't delete that.", !n); Load(C(), true); DrivesAsync(); }); }); return; }
    if (!t.searching() && ZipStop(t.path)) return; if (Special(t.path)) forever = true;      // phones and archives have no Recycle Bin
    if (forever) Question(L"Delete " + what + L" for good?", p.size() == 1 ? L"This skips the Recycle Bin. You can't get it back." : L"This skips the Recycle Bin. You can't get them back.", L"Delete for good", true, go);
    else if (P.askDelete) Question(L"Move " + what + L" to the Recycle Bin?", p.size() == 1 ? L"You can bring it back with Ctrl+Z." : L"You can bring them back with Ctrl+Z.", L"Move to Recycle Bin", false, go);
    else go();
}
static void OnUi(std::function<void()> f) { auto* p = new std::function<void()>(std::move(f)); if (!PostMessageW(g_wnd, M_CALL, 0, (LPARAM)p)) delete p; }      // from another thread
static void BinsChanged() { for (auto& x : g_tabs) if (Bin(*x)) { if (x.get() == &C() || x.get() == g_other) Load(*x, true); else x->loaded = false; } DrivesAsync(); }
static void SendHome(const std::vector<wstring>& p) {       // out of the bin, back to where things came from, with their own names
    std::vector<wstring> known, odd; for (auto& x : p) (BinOrigin(x).empty() ? odd : known).push_back(x); if (!known.empty()) RunOp({Op::Move, known, L""});
    if (!odd.empty()) Later([odd] { int n = BinVerb(odd, "undelete"); if (!n) Toast(L"Windows couldn't restore that.", true); BinsChanged(); });
}
static void RestoreAll() {
    Tab& t = C(); if (!Bin(t) || t.items.empty()) return; std::vector<wstring> p; for (auto& e : t.items) p.push_back(e.path());
    Question(t.filter.empty() ? L"Restore everything?" : L"Restore all of these?", Count(p.size()) + (p.size() == 1 ? L" goes back to where it came from." : L" go back to where they came from."), L"Restore", false, [p] { SendHome(p); });
}
static void RestorePicked() { auto p = Picked(); if (!p.empty()) SendHome(p); }
static void Copy(bool cut) { auto p = Picked(); if (p.empty()) return; if (Bin(C()) && !cut) { Toast(L"Restore it, or use Cut to put it somewhere else.", false, L"Restore", RestorePicked); return; } if (cut && InZip(C().path)) cut = false; ToClipboard(p, cut); g_cut.clear(); if (cut) g_cut.insert(p.begin(), p.end()); g_cutSeq = GetClipboardSequenceNumber(); Toast((cut ? L"Cut " : L"Copied ") + Count(p.size()) + L"."); }
static bool CanWriteHere() { Tab& t = C(); return !t.path.empty() && !t.searching() && !IsBin(t.path) && !InZip(t.path) && t.path != NETWORK && !(t.path.starts_with(L"\\\\") && t.path.find(L'\\', 2) == wstring::npos); }
static void Undo(); static void Turn(const std::vector<wstring>& p, bool right, int why = 0); static void Lock(const std::vector<wstring>& p, bool on, int why = 0);
static void Added(const wstring& made) { g_undo.push_back({Op::Copy}); g_undoMade.push_back({{L"", made}}); C().wantMany.insert(made); Load(C(), true); }       // something we made ourselves: show it and let Ctrl+Z take it away
static void Paste() {
    std::vector<wstring> p; bool cut; if (ZipStop(C().path)) return; if (!CanWriteHere()) { Toast(L"Open a folder first, then paste.", true); return; }
    if (!FromClipboard(p, cut)) { wstring made = SaveClipboard(C().path); if (made.empty()) { Toast(L"There's nothing to paste."); return; } Added(made); Toast(Ext(made) == L".png" ? L"The picture you copied is now a file." : L"The text you copied is now a file.", false, L"Undo", Undo); return; }
    if (cut && !lstrcmpiW(Parent(p[0]).c_str(), C().path.c_str())) return;
    RunOp({cut ? Op::Move : Op::Copy, p, C().path}); if (cut && OpenClipboard(g_wnd)) { EmptyClipboard(); CloseClipboard(); g_cut.clear(); }
}
static void NewItem(bool folder) { if (!ZipStop(C().path) && CanWriteHere()) RunOp({folder ? Op::NewFolder : Op::NewFile, {}, C().path, folder ? L"New folder" : L"New text file.txt"}); }
static void Undo() {
    if (g_undo.empty()) { Toast(L"Nothing to undo."); return; }
    Op o = g_undo.back(); auto made = g_undoMade.back(); g_undo.pop_back(); g_undoMade.pop_back(); if (!o.src.empty() || o.kind == Op::NewFolder || o.kind == Op::NewFile) { g_redo.push_back(o); if (g_redo.size() > 50) g_redo.erase(g_redo.begin()); }
    if (o.kind == Op::Turn) { Turn(o.src, o.name != L"r", 1); return; } if (o.kind == Op::Lock) { Lock(o.src, o.name.empty(), 1); return; }
    if (o.kind == Op::Rename) { Op r{Op::Rename}; for (auto& [a, b] : made) { r.src.push_back(b); r.names.push_back(Leaf(a)); } r.undo = true; RunOp(r); }
    else if (o.kind == Op::Move) { std::map<wstring, Op> by; for (auto& [a, b] : made) { Op& r = by.try_emplace(Parent(a), Op{Op::Move, {}, Parent(a)}).first->second; r.src.push_back(b); r.names.push_back(Leaf(a)); } for (auto& [d, r] : by) { SHCreateDirectoryExW(nullptr, d.c_str(), nullptr); r.undo = true; RunOp(r); } }
    else if (o.kind == Op::Delete) { int n = RestoreDeleted(o.src); Toast(n ? L"Brought back " + Count(n) + L" from the Recycle Bin." : L"It isn't in the Recycle Bin anymore.", !n); Load(C(), true); }
    else { Op r{Op::Delete}; for (auto& m : made) r.src.push_back(m.second); r.undo = true; RunOp(r); }
}
static void Redo() { if (g_redo.empty()) { Toast(L"Nothing to redo."); return; } Op o = g_redo.back(); g_redo.pop_back(); if (o.kind == Op::Turn) { Turn(o.src, o.name == L"r", 2); return; } if (o.kind == Op::Lock) { Lock(o.src, !o.name.empty(), 2); return; } o.undo = false; o.redo = true; RunOp(o); }
static void Explorer(const wstring& d) { LetExplorerThrough(); ShellExecuteW(g_wnd, nullptr, RealProgram(L"explorer").c_str(), d.empty() ? L"shell:MyComputerFolder" : d.back() == L'\\' ? d.c_str() : (L"\"" + d + L"\"").c_str(), nullptr, SW_SHOWNORMAL); }
static void Terminal(const wstring& d) { wstring t = RealProgram(L"wt"); if (t == L"wt" || (INT_PTR)ShellExecuteW(g_wnd, nullptr, t.c_str(), L"-d .", d.c_str(), SW_SHOWNORMAL) <= 32) ShellExecuteW(g_wnd, nullptr, RealProgram(L"powershell").c_str(), nullptr, d.c_str(), SW_SHOWNORMAL); }      // the folder isn't put in the command: Terminal reads a ; in its name as the start of another one
static bool Pinned(const wstring& p) { for (auto& x : g_pins) if (!lstrcmpiW(x.c_str(), p.c_str())) return true; return false; }
static void SavePins() { P.pins.clear(); for (auto& x : g_pins) P.pins += x + L"|"; if (P.pins.empty()) P.pins = L"|"; SavePrefs(); }
static void Pin(const wstring& p) { if (Pinned(p)) std::erase_if(g_pins, [&](auto& x) { return !lstrcmpiW(x.c_str(), p.c_str()); }); else g_pins.push_back(p); SavePins(); Redraw(); }
static void SetView(int v) { Tab& t = C(); if (t.gallery || Bin(t) || (t.searching() ? v > 1 : t.path.empty())) return; if (v == 3 && g_other) { Toast(L"Columns need the whole window. Close split view first."); return; } t.stamp++; t.view = v; if (!t.searching()) g_views[t.path] = v; if (v == 1 || v == 0) t.came = Clock(), t.dir = 0; t.scroll = t.to = 0; Restart(L"page", 0); Reveal(t.focus); Redraw(); }
static void SetSort(int s) {
    DWORD &by = SortOf(C()), &down = DescOf(C()); if ((int)by == s) down = !down; else { by = s; down = s == SORT_DATE || s == SORT_SIZE || s == SORT_MADE; }
    SavePrefs(); Tab& t = C(); if (Bin(t)) { Load(t, true); Redraw(); return; } if (t.path.empty() && !t.searching()) { SortEnts(t.items, P.sort, P.desc); SelNone(); t.stamp++; } else Load(t, true); for (auto& x : g_tabs) if (x.get() != &t) x->loaded = false; Redraw();
}
static POINT Screen(D2D1_POINT_2F p) { POINT q{LONG(p.x * g_ui / 96), LONG(p.y * g_ui / 96)}; ClientToScreen(g_wnd, &q); return q; }
static Entry Colours(const wstring& p) { Entry e{L"", L"Color", L"", [] {}, false}; e.colour = [p](int c) { ColourFolder(p, c); }; auto i = g_colours.find(Low(p)); e.now = i == g_colours.end() ? -1 : (int)i->second; return e; }
static void Zip() { auto p = Picked(); if (p.empty()) return; if (g_zipping) { Toast(L"One archive at a time, please. The last one is still being made."); return; } g_zipping = true; ZipAsync(p); Toast(L"Making a ZIP file\x2026"); }
static void ToTab(const wstring& p) { wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); ShellExecuteW(nullptr, nullptr, me, (L"--new \"" + p + (!p.empty() && p.back() == L'\\' ? L"\\\"" : L"\"")).c_str(), nullptr, SW_SHOWNORMAL); }      // a window of its own
static void MakeShortcut(const std::vector<wstring>& p, const wstring& dir) { std::vector<wstring> v; for (auto& f : p) { wstring m; if (Shortcut(f, dir, m)) v.push_back(m); } DropMade(v); if (v.empty()) Toast(L"Windows couldn't make a shortcut there.", true); }
static void Share() { auto p = Picked(); std::erase_if(p, [](auto& x) { return IsDir(x); }); if (p.empty()) { Toast(L"Select a file to share. Folders can go in a ZIP file first."); return; } Later([p] { if (!ShareFiles(p)) Toast(L"Windows' sharing isn't available for this.", true); }); }
static bool Photo(const wstring& x) { static const std::set<wstring> s{L".jpg", L".jpeg", L".png", L".bmp", L".webp", L".heic", L".tif", L".tiff"}; return s.count(x); }
static void Wallpaper(const wstring& p) { if (SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, (void*)p.c_str(), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)) Toast(L"That's your desktop background now."); else Toast(L"Windows can't use this picture as a background.", true); }
static void Turn(const std::vector<wstring>& p, bool right, int why) {      // why: 0 asked for, 1 undo, 2 redo
    Later([p, right, why] {
        if (!RunVerb(p, right ? L"rotate90" : L"rotate270", true)) { Toast(L"Windows can't rotate this one.", true); return; }
        if (why != 1) { Op o{Op::Turn, p}; o.name = right ? L"r" : L"l"; g_undo.push_back(o); g_undoMade.push_back({}); if (!why) g_redo.clear(); } ForgetPictures(); Load(C(), true); Toast(why == 1 ? L"Undone." : right ? L"Turned right." : L"Turned left.", false, why == 1 ? nullptr : L"Undo", Undo);
    });
}
static void Lock(const std::vector<wstring>& p, bool on, int why) {      // read-only on or off, on its own thread: a network drive can take its time. why: 0 asked for, 1 undo, 2 redo
    if (!p.empty()) std::thread([p, on, why] { auto r = SetReadOnly(p, on); OnUi([p, on, why, r] {
        std::set<wstring> had(r.changed.begin(), r.changed.end()); auto mark = [&](std::vector<Ent>& v) { for (auto& e : v) if (!e.folder() && had.count(e.path())) e.attr = on ? e.attr | FILE_ATTRIBUTE_READONLY : e.attr & ~FILE_ATTRIBUTE_READONLY; }; if (!had.empty()) { for (auto& t : g_tabs) mark(t->items); mark(g_recent); }
        if (!had.empty() && why != 1) { Op o{Op::Lock, r.changed}; o.name = on ? L"on" : L""; g_undo.push_back(o); g_undoMade.push_back({}); if (g_undo.size() > 50) { g_undo.erase(g_undo.begin()); g_undoMade.erase(g_undoMade.begin()); } if (!why) g_redo.clear(); }
        wstring what = had.size() == 1 ? L"\x201C" + Leaf(r.changed[0]) + L"\x201D" : Count(had.size()); const wchar_t* undo = had.empty() || why == 1 ? nullptr : L"Undo";
        if (r.refused) Toast(r.why + (had.empty() ? L"" : L" The other " + (had.size() == 1 ? wstring(L"one is done.") : F(L"%d are done.", (int)had.size()))), true, undo, Undo); else if (why == 1) Toast(L"Undone."); else if (had.empty()) Toast(on ? L"Already read-only." : L"Already not read-only."); else Toast(what + (on ? had.size() == 1 ? L" is read-only now." : L" are read-only now." : had.size() == 1 ? L" isn't read-only anymore." : L" aren't read-only anymore."), false, undo, Undo);
    }); }).detach();
}
static void Eject(const wstring& p) { Later([p] { if (!RunVerb({p}, L"eject")) Toast(L"Windows couldn't eject it. Something may still be using it.", true); else DrivesAsync(); }); }
static void Invert() { Tab& t = C(); for (auto& c : t.sel) c = !c; Redraw(); }
static void Grouping() { P.group = !P.group; SavePrefs(); for (auto& t : g_tabs) t->stamp++; Redraw(); }
static void NewMenu(D2D1_POINT_2F at) {
    static std::vector<NewKind> kinds; static bool asked; if (!asked) { asked = true; kinds = NewKinds(); } wstring d = C().path; bool plain = !Special(d);
    std::vector<Entry> m{{L"\xE8F4", L"Folder", L"Ctrl+Shift+N", [] { NewItem(true); }}, {L"\xE8A5", L"Text file", L"", [] { NewItem(false); }, plain}};
    if (plain && !kinds.empty()) { m.push_back({L"", L"", L"", {}}); for (auto& k : kinds) m.push_back({L"\xE8A5", k.name, L"", [&k, d] { wstring made; if (MakeNew(k, d, made)) { Added(made); C().renameWanted = true; } else Toast(L"Windows couldn't make that here.", true); }}); }
    ShowMenu(m, at);
}
static void SortMenu(D2D1_POINT_2F at) {
    std::vector<Entry> m; static const wchar_t* n[] = {L"Name", L"Changed", L"Type", L"Size", L"Created"}; bool bin = Bin(C()); DWORD by = SortOf(C()), down = DescOf(C()); for (int i = 0; i < (bin ? 4 : 5); i++) m.push_back({(int)by == i ? L"\xE73E" : L"", bin && i == 1 ? L"Deleted" : n[i], L"", [i] { if ((int)SortOf(C()) != i) SetSort(i); }});
    m.push_back({L"", L"", L"", {}}); m.push_back({down ? L"" : L"\xE73E", L"Going up", L"A \x2192 Z", [] { if (DescOf(C())) SetSort(SortOf(C())); }}); m.push_back({down ? L"\xE73E" : L"", L"Going down", L"Z \x2192 A", [] { if (!DescOf(C())) SetSort(SortOf(C())); }});
    m.push_back({L"", L"", L"", {}}); m.push_back({P.group ? L"\xE73E" : L"", L"In groups", L"Ctrl+G", Grouping}); ShowMenu(m, at);
}
static void ColumnMenu(D2D1_POINT_2F at) {
    auto e = [](const wchar_t* n, DWORD& v) { DWORD* p = &v; return Entry{v ? L"\xE73E" : L"", n, L"", [p] { *p = !*p; SavePrefs(); ViewChanged(); }}; };
    ShowMenu({e(L"Changed", P.colDate), e(L"Created", P.colMade), e(L"Type", P.colType), {L"", L"", L"", {}}, e(L"Size bars", P.bars), {L"\xE72C", L"Columns back to normal", L"", [] { P.wDate = P.wMade = 128; P.wType = 130; P.wSize = 108; P.colDate = P.colType = 1; P.colMade = 0; SavePrefs(); ViewChanged(); }}}, at);
}
static void MoreMenu(D2D1_POINT_2F at) {
    wstring d = C().path; bool plain = !d.empty() && !C().searching() && !Special(d);
    ShowMenu({{L"\xE8B3", L"Select everything", L"Ctrl+A", [] { std::fill(C().sel.begin(), C().sel.end(), 1); Redraw(); }}, {L"\xE8AB", L"Swap the selection", L"Ctrl+I", Invert}, {L"", L"", L"", {}},
        {L"\xE7A7", L"Undo", L"Ctrl+Z", Undo, !g_undo.empty()}, {L"\xE7A6", L"Redo", L"Ctrl+Y", Redo, !g_redo.empty()}, {L"", L"", L"", {}},
        {P.hidden ? L"\xE73E" : L"", L"Hidden files", L"Ctrl+H", [] { P.hidden = !P.hidden; SavePrefs(); FilesChanged(); }}, {L"", L"", L"", {}},
        {L"\xE8C8", L"Find duplicates in here", L"", [d] { FindDups(d); }, plain}, {L"\xE756", L"Open terminal here", L"", [d] { Terminal(d); }, plain}, {L"\xE946", L"Properties", L"Alt+Enter", [d] { Later([d] { auto p = Picked(); Properties(p.empty() ? std::vector<wstring>{d} : p); }); }, !d.empty()}}, at);
}
static void FolderMenu(const wstring& p, D2D1_POINT_2F at) {      // for the sidebar and Home
    if (IsBin(p)) { ShowMenu({{L"\xE8E5", L"Open", L"", [p] { Navigate(p); }}, {L"\xE8A7", L"Open in new tab", L"", [p] { NewTab(p); }}, {L"", L"", L"", {}}, {L"\xE74D", L"Empty the Recycle Bin", L"", EmptyBin}, {L"\xE946", L"Properties", L"", [p] { Later([p] { Properties({p}); }); }}}, at); return; }
    if (Special(p)) { ShowMenu({{L"\xE8E5", L"Open", L"", [p] { Navigate(p); }}, {L"\xE8A7", L"Open in new tab", L"", [p] { NewTab(p); }}, {L"\xE8DA", L"Open in Windows Explorer", L"", [p] { Explorer(p); }}, {L"", L"", L"", {}}, {L"\xE946", L"Properties", L"", [p] { Later([p] { Properties({p}); }); }}}, at); return; }
    std::vector<Entry> m{{L"\xE8E5", L"Open", L"", [p] { Navigate(p); }}, {L"\xE8A7", L"Open in new tab", L"", [p] { NewTab(p); }}, {L"", L"", L"", {}}, {L"\xE8C8", L"Copy path", L"", [p] { CopyText(p); Toast(L"Path copied."); }}, {L"\xE756", L"Open terminal here", L"", [p] { Terminal(p); }}, {L"\xE8DA", L"Open in Windows Explorer", L"", [p] { Explorer(p); }}};
    m.insert(m.begin() + 2, {L"\xE78B", L"Open in new window", L"", [p] { ToTab(p); }}); for (auto& d : g_drives) if (Same(d.root, p) && (d.type == DRIVE_REMOVABLE || d.type == DRIVE_CDROM)) m.push_back({L"\xF847", L"Eject", L"", [p] { Eject(p); }}); for (auto& d : g_drives) if (Same(d.root, p) && d.type == DRIVE_REMOTE) m.push_back({L"\xE8CD", L"Disconnect", L"", [] { Later([] { NetworkDrive(false); }); }});
    if (p.size() > 3) m.push_back({Pinned(p) ? L"\xE77A" : L"\xE718", Pinned(p) ? L"Unpin from sidebar" : L"Pin to sidebar", L"", [p] { Pin(p); }}), m.push_back(Colours(p));
    m.push_back({L"", L"", L"", {}}); m.push_back({L"\xE946", L"Properties", L"", [p] { Later([p] { Properties({p}); }); }}); m.push_back({L"\xE712", L"More from Windows\x2026", L"", [p, at] { Later([p, at] { NativeMenu({p}, Parent(p), Screen(at), false); }); }});
    ShowMenu(m, at);
}
static void StartBatch();
static void Across(bool move) {     // from this half to the other
    auto p = Picked(); if (!g_other) { Toast(L"Turn on split view first (Ctrl+\\).", true); return; } if (p.empty()) { Toast(L"Select something first."); return; } if (g_other->path.empty() || g_other->searching()) { Toast(L"Open a folder on the other side first.", true); return; }
    if (IsBin(g_other->path)) { if (move) DeletePicked(false); else Toast(L"Nothing can be copied into the Recycle Bin.", true); return; } if (ZipStop(g_other->path)) return; if (InZip(p[0])) move = false;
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
static void ItemMenu(D2D1_POINT_2F at, bool rest = false) {      // everyday things first, the rest behind "More"
    Tab& t = C(); auto p = Picked(); int one = OnlyOne(); std::vector<Entry> m; const Entry line{L"", L"", L"", {}}, back{L"\xE72B", L"Back", L"", [at] { ItemMenu(at); }}, more{L"\xE712", L"More\x2026", L"", [at] { ItemMenu(at, true); }};
    if (p.empty()) {
        if (t.path.empty() || t.searching()) return;
        wstring d = t.path;
        if (Bin(t)) { ShowMenu({{L"\xE7A7", L"Restore everything", L"", RestoreAll, !t.items.empty()}, {L"\xE74D", L"Empty the Recycle Bin", L"", EmptyBin, !t.items.empty()}, {L"\xE8CB", L"Sort by\x2026", L"", [at] { SortMenu(at); }}, {L"\xE72C", L"Reload", L"F5", [] { Load(C(), true); }}, {L"\xE946", L"Properties", L"", [d] { Later([d] { Properties({d}); }); }}}, at); return; }
        if (InZip(d)) { wstring z = d; while (!z.empty() && Special(Parent(z))) z = Parent(z); ShowMenu({{L"\xE7B8", L"Unpack everything", L"", [z] { UnzipAsync(z); Toast(L"Unpacking\x2026"); }}, {L"\xE8CB", L"Sort by\x2026", L"", [at] { SortMenu(at); }}, {L"\xE72C", L"Reload", L"F5", [] { Load(C(), true); }}}, at); return; }
        if (rest) m = {back, line, {L"\xE7A6", L"Redo", L"Ctrl+Y", Redo, !g_redo.empty()}, {P.hidden ? L"\xE73E" : L"", L"Hidden files", L"Ctrl+H", [] { P.hidden = !P.hidden; SavePrefs(); FilesChanged(); }}, {L"\xE8C8", L"Find duplicates in here", L"", [d] { FindDups(d); }}, {L"\xE8C8", L"Copy path", L"", [d] { CopyText(d); Toast(L"Path copied."); }}, {L"\xE8DA", L"Open in Windows Explorer", L"", [d] { Explorer(d); }}, line, {L"\xE8A9", L"More from Windows\x2026", L"", [d, at] { Later([d, at] { NativeMenu({}, d, Screen(at), true); }); }}};
        else m = {{L"\xE8F4", L"New folder", L"Ctrl+Shift+N", [] { NewItem(true); }}, {L"\xE710", L"New\x2026", L"", [at] { NewMenu(at); }}, line, {L"\xE77F", L"Paste", L"Ctrl+V", Paste, ClipboardHasFiles() || IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(CF_UNICODETEXT)}, {L"\xE7A7", L"Undo", L"Ctrl+Z", Undo, !g_undo.empty()}, line,
             {L"\xE8CB", L"Sort by\x2026", L"", [at] { SortMenu(at); }}, {L"\xE72C", L"Reload", L"F5", [] { Load(C(), true); }}, {L"\xE756", L"Open terminal here", L"", [d] { Terminal(d); }}, line, {L"\xE946", L"Properties", L"", [d] { Later([d] { Properties({d}); }); }}, more};
        ShowMenu(m, at); return;
    }
    bool dir = one >= 0 && t.items[one].folder(); wstring first = p[0], here = t.searching() || t.path.empty() ? L"" : t.path;
    if (Bin(t)) { wstring was = one >= 0 ? t.items[one].dir : L""; ShowMenu({{L"\xE7A7", L"Restore", L"Enter", RestorePicked}, {L"\xE74D", L"Delete for good", L"Del", [] { DeletePicked(true); }}, {L"", L"", L"", {}}, {L"\xE8C6", L"Cut", L"Ctrl+X", [] { Copy(true); }}, {L"\xE838", L"Go to the folder it came from", L"", [was] { if (IsDir(was)) Navigate(was); else Toast(L"That folder is gone too.", true); }, one >= 0}, {L"\xE946", L"Properties", L"Alt+Enter", [p] { Later([p] { Properties(p); }); }}}, at); return; }
    bool odd = Special(t.path), pic = one >= 0 && !dir && Photo(Ext(t.items[one].name)) && !odd, zip = InZip(t.path) && !t.searching();
    if (rest) {
        m = {back, line}; if (!odd) m.push_back({L"\xE72D", L"Share", L"", Share, !dir});
        if (pic) { m.push_back({L"\xE7AD", L"Rotate right", L"", [p] { Turn(p, true); }}); m.push_back({L"\xE7AD", L"Rotate left", L"", [p] { Turn(p, false); }}); m.push_back({L"\xE7B5", L"Set as desktop background", L"", [first] { Wallpaper(first); }}); }
        if (!odd && one >= 0) { if (here.empty()) m.push_back({L"\xE71B", L"Shortcut on the desktop", L"", [p] { MakeShortcut(p, Known(FOLDERID_Desktop)); }}); else m.push_back({L"\xE71B", L"Make a shortcut", L"", [p, here] { MakeShortcut(p, here); }}); }
        if (one >= 0 && !dir && !odd) m.push_back({L"\xE8D7", L"Copy SHA-256 checksum", L"", [first] { HashAsync(first); Toast(L"Reading the file\x2026"); }});
        if (dir && !odd) { m.push_back({L"\xE8C8", L"Find duplicates in here", L"", [first] { FindDups(first); }}); m.push_back({L"\xE756", L"Open terminal here", L"", [first] { Terminal(first); }}); m.push_back({L"\xE8DA", L"Open in Windows Explorer", L"", [first] { Explorer(first); }}); }
        if (m.size() > 2) m.push_back(line); m.push_back({L"\xE8A9", L"More from Windows\x2026", L"", [p, here, at] { Later([p, here, at] { NativeMenu(p, here, Screen(at), false); }); }});
        ShowMenu(m, at); return;
    }
    m.push_back({dir ? L"\xE8B7" : L"\xE8E5", L"Open", L"Enter", [] { OpenPicked(); }});
    if (dir) m.push_back({L"\xE8A7", L"Open in new tab", L"", [first] { NewTab(first); }});
    if (one >= 0 && !dir) m.push_back({L"\xE7AC", L"Open with\x2026", L"", [first] { Later([first] { OpenWith(first); }); }});
    if (one >= 0 && !dir && Ext(first) == L".zip" && !odd && !ExplorerOpens(L".zip")) m.push_back({L"\xE8A7", L"Look inside", L"", [first] { KnowPlace(first, Leaf(first), Parent(first)); Navigate(first); }});
    if (one >= 0 && !dir && Archive(first)) m.push_back({L"\xE7B8", L"Unpack here", L"", [first] { UnzipAsync(first); Toast(L"Unpacking\x2026"); }});
    if (t.searching() || t.path.empty()) m.push_back({L"\xE838", L"Go to its folder", L"", [first] { Navigate(Parent(first)); C().want = Leaf(first); }, one >= 0});
    m.push_back(line); if (!zip) m.push_back({L"\xE8C6", L"Cut", L"Ctrl+X", [] { Copy(true); }}); m.push_back({L"\xE8C8", L"Copy", L"Ctrl+C", [] { Copy(false); }});
    m.push_back({L"\xE71B", p.size() > 1 ? L"Copy paths" : L"Copy path", L"Ctrl+Shift+C", [p] { wstring s; for (auto& x : p) s += (s.empty() ? L"" : L"\r\n") + x; CopyText(s); Toast(L"Path copied."); }});
    if (g_other) { m.push_back({L"\xE8AB", L"Copy to the other side", L"F7", [] { Across(false); }}); m.push_back({L"\xE8DE", L"Move to the other side", L"F8", [] { Across(true); }}); }
    if (!zip) { m.push_back(line); m.push_back({L"\xE8AC", L"Rename", L"F2", [one] { if (one >= 0) StartRename(one); else StartBatch(); }}); m.push_back({L"\xE74D", L"Delete", L"Del", [] { DeletePicked(false); }}); }
    if (!odd && !(one >= 0 && !dir && Archive(first))) m.push_back({L"\xE7B8", L"Make a ZIP file", L"", Zip});
    m.push_back(line); if (one >= 0 && !odd) m.push_back(Colours(first)); if (dir && !odd) m.push_back({L"\xE718", Pinned(first) ? L"Unpin from sidebar" : L"Pin to sidebar", L"", [first] { Pin(first); }});
    { std::vector<wstring> files; bool every = true; for (size_t i = 0; i < t.items.size() && i < t.sel.size(); i++) if (t.sel[i] && Lockable(t.items[i])) { files.push_back(t.items[i].path()); every &= ReadOnly(t.items[i]); } if (!files.empty()) m.push_back({every ? L"\xE73E" : L"", L"Read-only", L"", [files, every] { Lock(files, !every); }}); }
    m.push_back({L"\xE946", L"Properties", L"Alt+Enter", [p] { Later([p] { Properties(p); }); }}); m.push_back(more);
    ShowMenu(m, at);
}

// ---------- rename ----------
static wstring Shown(const Ent& e) { if (P.ext || e.folder()) return e.name; wstring x = Ext(e.name); return x.empty() ? e.name : e.name.substr(0, e.name.size() - x.size()); }
static void StartRename(int i) {
    Tab& t = C(); if (Bin(t)) { Toast(L"Restore it first, then you can rename it.", false, L"Restore", RestorePicked); return; } if (i < 0 || i >= (int)t.items.size() || (!t.searching() && ZipStop(t.path))) return; Reveal(i); t.scroll = t.to; const Ent& e = t.items[i];
    g_renaming = i; g_renamePath = e.path(); wstring x = e.folder() ? L"" : Ext(e.name); OpenField(F_RENAME, e.name, 0, int(e.name.size() - x.size()));
}
static void CloseField(bool commit) {
    if (g_field == F_NONE) return;
    Field f = g_field; wstring s = EditText(); if (f == F_BATCH) { g_batch.reset(); } if (f == F_JUMP) g_jump.reset(); g_field = F_NONE; bool had = GetFocus() == g_edit; ShowWindow(g_edit, SW_HIDE); if (had) SetFocus(g_wnd);
    if (f == F_RENAME) {
        wstring p = g_renamePath; g_renaming = -1; while (!s.empty() && (s.back() == L' ' || s.back() == L'.')) s.pop_back(); while (!s.empty() && s[0] == L' ') s.erase(0, 1);
        if (commit && !s.empty() && s != Leaf(p)) { if (s.find_first_of(L"\\/:*?\"<>|") != wstring::npos) Toast(L"A name can't contain  \\ / : * ? \" < > |", true); else { RunOp({Op::Rename, {p}, L"", s}); } }
    } else if (f == F_PATH && commit) {
        std::erase_if(s, [](wchar_t c) { return c == L'"' || c < 32 || (c >= 0x200E && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || c == 0xFEFF; }); wchar_t b[4096]; if (DWORD n = ExpandEnvironmentStringsW(s.c_str(), b, 4096); n && n <= 4096) s = b;
        while (!s.empty() && s[0] == L' ') s.erase(0, 1);
        while (!s.empty() && s.back() == L' ') s.pop_back();
        if (!s.empty() && s[0] == L'~') s = Known(FOLDERID_Profile) + s.substr(1); for (size_t i; s.size() > 2 && (i = s.find(L"\\\\", 2)) != wstring::npos;) s.erase(i, 1);      // paths copied out of code have doubled backslashes
        std::replace(s.begin(), s.end(), L'/', L'\\'); if (s.size() == 2 && s[1] == L':') s += L'\\';
        wstring cur = C().path, in = cur.empty() ? L"" : Join(cur, s); bool word = s.find(L':') == wstring::npos && !s.starts_with(L"\\\\");
        if (s.empty()) Navigate(L""); else if (s.size() > 6 && !_wcsnicmp(s.c_str(), L"shell:", 6)) { wstring to = ShellTarget(s); if (to.empty()) Toast(L"Windows doesn't know " + s, true); else Navigate(to); }
        else if (word && !in.empty() && !Special(cur) && IsDir(in)) Navigate(in); else if (!Same(s, L"network") && s.starts_with(L"\\\\") && Special(s)) { KnowPlace(s, s.substr(2), NETWORK); Navigate(s); }
        else if (word && s.find(L'\\') == wstring::npos) {      // like in File Explorer: "cmd", "notepad" and so on start right here
            auto sp = s.find(L' '); wstring exe = s.substr(0, sp), rest = sp == s.npos ? L"" : s.substr(sp + 1); exe = RealProgram(exe); if ((INT_PTR)ShellExecuteW(g_wnd, nullptr, exe.c_str(), rest.empty() ? nullptr : rest.c_str(), cur.empty() || Special(cur) ? nullptr : cur.c_str(), SW_SHOWNORMAL) <= 32) Toast(L"There's no folder or program called " + s, true); }
        else if (IsDir(s)) Navigate(s); else if (Exists(s)) { Navigate(Parent(s)); C().want = Leaf(s); }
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
static void StartBatch() { auto p = Picked(); if (p.size() < 2) return; if (Bin(C()) || InZip(C().path)) { StartRename(0); return; } wstring b = Leaf(p[0]); b = b.substr(0, b.size() - Ext(b).size()); g_batch.reset(new Batch{p, b + L" #"}); Restart(L"ask", 0); OpenField(F_BATCH, g_batch->pattern, 0, -1); }
static void RunBatch() {
    auto b = std::move(g_batch); if (g_field == F_BATCH) { g_field = F_NONE; ShowWindow(g_edit, SW_HIDE); SetFocus(g_wnd); } if (!b) return; auto n = BatchNames(b->paths, b->pattern);
    for (auto& x : n) if (x.find_first_of(L"\\/:*?\"<>|") != wstring::npos || x.empty()) { Toast(L"A name can't contain  \\ / : ? \" < > |", true); return; }
    Op o{Op::Rename, b->paths}; o.names = n; RunOp(o);
}
static void FocusSearch() { if (g_settings) g_settings = false; OpenField(F_SEARCH, Typed(C()), 0, -1); }
static void EmptyBin() {
    SHQUERYRBINFO q{sizeof q}; bool known = SUCCEEDED(SHQueryRecycleBinW(nullptr, &q)); if (known && !q.i64NumItems) { Toast(L"The Recycle Bin is already empty."); BinsChanged(); return; }
    Question(L"Empty the Recycle Bin?", (known ? Count((size_t)q.i64NumItems) + L", " + Bytes((double)q.i64Size) + L". " : wstring()) + L"It's all deleted for good, on every drive.", L"Empty it", true, [q] {
        std::thread([q] { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); HRESULT h = SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION); SHQUERYRBINFO left{sizeof left}; bool ok = SUCCEEDED(h) || (SUCCEEDED(SHQueryRecycleBinW(nullptr, &left)) && !left.i64NumItems); CoUninitialize();
            OnUi([q, ok] { if (ok) Toast(L"The Recycle Bin is empty. " + Bytes((double)q.i64Size) + L" freed."); else Toast(L"Windows couldn't empty the whole Recycle Bin.", true); BinsChanged(); }); }).detach();
    });
}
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
    cmd(L"\xE80F", L"Home", L"", [] { Navigate(L""); }); cmd(L"\xE89F", g_other ? L"Close split view" : L"Split view", L"Ctrl+\\", Split); if (!here.empty() && !Special(here)) cmd(L"\xE8C8", L"Find duplicates in this folder", L"", [here] { FindDups(here); }); cmd(L"\xE710", L"New tab", L"Ctrl+T", [] { NewTab(L""); }); cmd(L"\xE8F4", L"New folder", L"Ctrl+Shift+N", [] { NewItem(true); }); cmd(L"\xE8A5", L"New text file", L"", [] { NewItem(false); });
    cmd(L"\xE8FD", L"View as a list", L"Ctrl+1", [] { SetView(0); }); cmd(L"\xECA5", L"View as tiles", L"Ctrl+2", [] { SetView(1); }); cmd(L"\xF158", L"View as a size map", L"Ctrl+3", [] { SetView(2); }); cmd(L"\xF57E", L"View in columns", L"Ctrl+4", [] { SetView(3); }); cmd(L"\xF168", P.group ? L"Stop grouping" : L"Show in groups", L"Ctrl+G", Grouping); cmd(L"\xE890", P.hidden ? L"Hide hidden files" : L"Show hidden files", L"Ctrl+H", [] { P.hidden = !P.hidden; SavePrefs(); FilesChanged(); });
    cmd(L"\xE90D", P.preview ? L"Hide the preview" : L"Show the preview", L"Ctrl+P", [] { P.preview = !P.preview; SavePrefs(); Redraw(); }); cmd(L"\xE756", L"Open terminal here", L"", [here] { if (!here.empty()) Terminal(here); }); cmd(L"\xE8DA", L"Open in Windows Explorer", L"", [here] { Explorer(here); }); cmd(L"\xE7A7", L"Undo", L"Ctrl+Z", Undo); cmd(L"\xE7A6", L"Redo", L"Ctrl+Y", Redo); cmd(L"\xE74D", L"Recycle Bin", L"", [] { Navigate(BIN); }); cmd(L"\xE74D", L"Empty the Recycle Bin", L"", EmptyBin); cmd(L"\xE8B9", L"Gallery", L"", OpenGallery); cmd(L"\xE968", L"Network", L"", [] { Navigate(NETWORK); }); cmd(L"\xE8CE", L"Connect a network drive", L"", [] { Later([] { NetworkDrive(true); }); }); cmd(L"\xE8CD", L"Disconnect a network drive", L"", [] { Later([] { NetworkDrive(false); }); }); cmd(L"\xE8AB", L"Swap the selection", L"Ctrl+I", Invert); cmd(L"\xE713", L"Settings", L"", [] { g_settings = true; Restart(L"page", 0); Redraw(); });
    for (auto& t : Themes()) v.push_back({L"\xE790", t.accent, wstring(L"Theme: ") + t.name, L"", [&t] { UseTheme(t); }, L"", 0});
    g_jump = std::move(j); Restart(L"ask", 0); JumpFilter(); OpenField(F_JUMP, L"", 0, 0);
}
static void JumpFilter() {
    if (!g_jump) return; auto& j = *g_jump; wstring q = Low(g_field == F_JUMP ? EditText() : L""); while (!q.empty() && q.back() == L' ') q.pop_back(); std::vector<std::pair<int, const Jump*>> hit; std::set<wstring> had;
    for (auto& x : j.all) { if (q.empty() && x.bonus < 10) continue; int m = Match(x.name, q); if (m) hit.push_back({m + x.bonus, &x}); }
    std::stable_sort(hit.begin(), hit.end(), [](auto& a, auto& b) { return a.first > b.first; }); j.shown.clear(); size_t folders = 0; for (auto& [m, x] : hit) { if (j.shown.size() >= (q.empty() ? 9u : j.found.empty() ? 9u : 5u)) break; if (q.empty() && !x->folder.empty() && ++folders > 5) continue; j.shown.push_back(*x); if (!x->folder.empty()) had.insert(Low(x->folder)); }
    if (!q.empty()) for (auto& e : j.found) { if (j.shown.size() >= 9) break; wstring p = e.path(); if (!had.insert(Low(p)).second) continue; bool dir = e.folder(); Jump x{nullptr, 0, e.name, e.dir, {}, dir ? p : L"", 0}; if (dir) x.act = [p] { Navigate(p); }; else x.act = [p] { Navigate(Parent(p)); C().want = Leaf(p); }; j.shown.push_back(std::move(x)); }
    j.pick = std::clamp(j.pick, 0, std::max(0, (int)j.shown.size() - 1)); Redraw();
}
static void JumpTyped() { if (!g_jump) return; g_jump->pick = 0; wstring q = EditText(); if (q.size() < 2) g_jump->found.clear(); else if (g_ev == EV_READY) EvQuery(Q_JUMP, g_jump->gen = (g_jump->gen + 1) & 0xFFF, q + L" !\\$Recycle.Bin\\ !\\Windows\\ !\\AppData\\ !\\ProgramData\\ !\\node_modules\\ !\\.git\\ !ext:tmp;log", SORT_DATE, true, 300); JumpFilter(); }
static void JumpGo(int i) { if (!g_jump || i < 0 || i >= (int)g_jump->shown.size()) return; auto f = g_jump->shown[i].act; CloseField(false); g_jump.reset(); if (f) f(); Redraw(); }
static std::vector<std::pair<wstring, wstring>> g_sugg; static int g_suggPick = -1; static wstring g_suggHead;      // folders that fit what is typed in the path bar
static void PathTyped() {
    g_sugg.clear(); g_suggPick = -1; if (g_field != F_PATH || !P.sugg) return; wstring s = EditText(); std::erase(s, L'"'); std::replace(s.begin(), s.end(), L'/', L'\\'); if (s.empty() || Same(s, C().path)) { g_suggHead = L"Folders you use"; for (auto& v : g_visits) if (g_sugg.size() < 7 && !Same(v.path, C().path)) g_sugg.push_back({Nice(v.path), v.path}); Redraw(); return; }
    if (s[0] == L'~') s = Known(FOLDERID_Profile) + s.substr(1); wchar_t b[2048]; if (DWORD n = ExpandEnvironmentStringsW(s.c_str(), b, 2048); n && n <= 2048) s = b; if (s.starts_with(L"\\\\") || s.starts_with(L"::") || s.starts_with(L"shell:")) { Redraw(); return; }      // asking a network computer could take long
    auto cut = s.rfind(L'\\'); wstring dir = cut == s.npos ? C().path : s.substr(0, cut + (cut == 2)), part = Low(cut == s.npos ? s : s.substr(cut + 1)); if (dir.empty() || Special(dir)) { Redraw(); return; } g_suggHead = L"In " + Nice(dir);
    WIN32_FIND_DATAW d; int seen = 0; std::vector<Ent> v; HANDLE h = FindFirstFileExW(Join(dir, L"*").c_str(), FindExInfoBasic, &d, FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE) { do { wstring n = d.cFileName; if (n == L"." || n == L".." || !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (d.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN && !P.hidden && part.empty())) continue; if (!part.empty() && Low(n).find(part) == wstring::npos) continue; Ent e; e.name = n; e.dir = dir; e.size = Low(n).starts_with(part) ? 0 : 1; e.attr = d.dwFileAttributes; v.push_back(e); } while (FindNextFileW(h, &d) && ++seen < 4000); FindClose(h); }
    SortEnts(v, 0, false); std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.size < b.size; }); for (auto& e : v) if (g_sugg.size() < 8) g_sugg.push_back({e.name, e.path()}); Redraw();
}
static void PathPick(int i, bool go) { if (i < 0 || i >= (int)g_sugg.size()) return; wstring p = g_sugg[i].second; if (go) { CloseField(false); Navigate(p); return; } if (p.back() != L'\\') p += L'\\'; g_filling = true; SetWindowTextW(g_edit, p.c_str()); SendMessageW(g_edit, EM_SETSEL, p.size(), p.size()); g_filling = false; PathTyped(); }
static void EditPath() { if (g_settings) g_settings = false; OpenField(F_PATH, C().path.starts_with(L"::") ? L"" : C().path, 0, -1); PathTyped(); Restart(L"sugg", 0); }

// ---------- drawing: small pieces ----------
static void Tool(const wchar_t* glyph, D2D1_RECT_F r, const wchar_t* key, std::function<void()> act, bool on = true, bool lit = false) {
    wstring tap = wstring(L"tap") + key; float h = Ease(wstring(L"tool") + key, on && In(r) ? 1.f : 0.f), l = Ease(wstring(L"lit") + key, lit ? 1.f : 0.f), k = .7f + .3f * Spring(tap); if (l > 0) Fill(r, T.panel, 8, T.panelAlpha * l); if (h > 0) Fill(r, T.hi, 8, h);
    { Zoom z({(r.left + r.right) / 2, (r.top + r.bottom) / 2}, k); Text(glyph, r, fIcon, !on ? Mix(T.bg, T.text, .28f) : Mix(T.text, T.acc, l), 1); } if (on) Add(r, H_ACT, 0, [act = std::move(act), tap] { Restart(tap, 0); act(); });
}
static void Chevron(float x, float y, UINT32 c) { Line({x - 2, y - 4}, {x + 2, y}, c, 1.4f); Line({x + 2, y}, {x - 2, y + 4}, c, 1.4f); }
static void Cross(float x, float y, UINT32 c, float s = 4) { Line({x - s, y - s}, {x + s, y + s}, c, 1.4f); Line({x + s, y - s}, {x - s, y + s}, c, 1.4f); }
static void FolderArt(const wstring& p, D2D1_RECT_F r, float a = 1, bool paper = true, const std::shared_ptr<const Pixels>& peek = nullptr) { int k = r.right - r.left > 60 ? KnownAt(p) : -1; FolderPic(r, FolderColour(p), a, paper, k >= 0 ? KNOWN[k].glyph : nullptr, peek); }
static bool OwnPicture(const wstring& x) { return x == L".exe" || x == L".lnk" || x == L".url" || x == L".appref-ms" || x == L".ico"; }       // programs keep their own icon
static void ItemIcon(const Ent& e, D2D1_RECT_F r, bool big, float alpha) {
    if (e.folder()) { float in = (r.right - r.left) * (big ? .1f : .02f); FolderArt(e.path(), {r.left + in, r.top, r.right - in, r.bottom}, alpha, true, big ? Peek(e) : nullptr); return; }
    if (HasThumb(e) && (big || Pictured(Ext(e.name)))) {
        static std::unordered_map<wstring, bool> waiting; wstring k = (big ? L"th" : L"tl") + e.path(); if (auto p = Thumb(e, big ? int(CELL[P.tile] * g_ui / 96) : 96)) {
            if (auto w = waiting.find(k); w != waiting.end()) { waiting.erase(w); Restart(g_tag + k, 0); } float in = Ease(k, 1, 9); if (in < 1) { Fade f(1 - in); float s = std::min(r.right - r.left, r.bottom - r.top), q = big ? s * .86f : s; FilePic(R((r.left + r.right) / 2 - q * .4f, (r.top + r.bottom - q) / 2, q * .8f, q), Ext(e.name), alpha); }
            Fade f(in); Zoom z({(r.left + r.right) / 2, (r.top + r.bottom) / 2}, .94f + .06f * in); if (big) { DrawPicture(p, r, alpha, 7); float bw = r.right - r.left, bh = r.bottom - r.top, k = std::min({bw / p->w, bh / p->h, 96 / g_ui}); TypeMark(R(r.left + (bw - p->w * k) / 2, r.top + (bh - p->h * k) / 2, p->w * k, p->h * k), Ext(e.name), true, alpha); } else { DrawCover(p, r, alpha, 5); TypeMark(r, Ext(e.name), false, alpha); } return; }
        if (waiting.size() > 4000) waiting.clear(); waiting[k] = true;
    }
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
    int n = (int)g_tabs.size(); float room = bx - PAD - 44 - 24, full = std::clamp(room / n, 48.f, 210.f), x = PAD; int fit = std::max(1, int(room / full + .01f)); static int first; first = n <= fit ? 0 : std::clamp(first, std::max(0, std::min(g_at - fit + 1, n - fit)), std::min(g_at, n - fit));      // more tabs than fit: the open one is always among them
    for (int i = first; i < n; i++) {
        Tab& t = *g_tabs[i]; wstring id = std::to_wstring((UINT_PTR)&t), key = L"tab" + id; float tw = Ease(L"tabw" + id, full, 18), gx = Ease(L"tabx" + id, x, 20); auto r = R(gx, 7, tw - 6, 32); if (x + tw - 6 > bx - 40) break; bool on = i == g_at && !g_settings, hot = In(r);
        float a = Ease(key, on ? 1.f : hot ? .5f : 0.f); if (a > 0) Fill(r, T.panel, 9, a * T.panelAlpha); if (g_tabDrag == i) Edge(r, T.acc, 9, .7f, 1.3f);
        float tx = r.left + 12; if (tw > 80) { if (t.gallery) { Text(L"\xE8B9", R(tx, r.top, 18, 32), fIcon, T.acc); } else if (IsBin(t.path) && !t.searching()) { Text(L"\xE74D", R(tx, r.top, 18, 32), fIcon, T.muted); } else if (t.dups) { Text(L"\xE8C8", R(tx, r.top, 18, 32), fIcon, T.acc); } else if (t.searching()) { Text(L"\xE721", R(tx, r.top, 18, 32), fIcon, T.muted); } else if (t.path.empty()) Text(L"\xE80F", R(tx, r.top, 18, 32), fIcon, T.muted); else FolderArt(t.path, R(tx, r.top + 8, 17, 16), 1, false); tx += 25; }
        Text(t.gallery ? wstring(L"Gallery") : t.dups ? L"Duplicates in " + Nice(t.path) : t.searching() ? (t.query.empty() ? wstring(KINDS[t.kind].name) : L"\x201C" + t.query + L"\x201D") : Nice(t.path), {tx, r.top, r.right - (on || hot ? 28 : 8), r.bottom}, f12, on || &t == g_other ? T.text : T.muted); if (&t == g_other && !g_settings) Fill(R(r.left + 12, r.bottom - 3, r.right - r.left - 24, 2), T.acc, 1, .55f);
        Add(r, H_TAB, i, [i] { if (g_settings) { g_settings = false; } if (i != g_at) Activate(i); g_tabDrag = i; SetCapture(g_wnd); Redraw(); }, [i] { CloseTab(i); });
        if (!t.path.empty()) g_dropAt.push_back({r, t.path});
        if (tw > 70) { auto c = R(r.right - 26, r.top + 6, 20, 20); if (on || hot) { if (In(c)) Fill(c, T.hi, 6); Cross(c.left + 10, c.top + 10, In(c) ? T.text : T.muted, 3.5f); } Add(c, H_ACT, i, [i] { CloseTab(i); }); }
        x += tw;
    }
    auto p = R(Ease(L"newtabx", x, 20), 7, 32, 32); float h = Ease(L"newtab", In(p) ? 1.f : 0.f); if (h > 0) Fill(p, T.hi, 8, h); Line({p.left + 11, 23}, {p.left + 21, 23}, T.muted, 1.5f); Line({p.left + 16, 18}, {p.left + 16, 28}, T.muted, 1.5f); Add(p, H_ACT, 0, [] { g_settings = false; NewTab(P.newTab ? C().path : L""); });
}
static void DrawTools(float w) {
    Tab& t = C(); float y = 50, x = PAD; Tool(L"\xE700", R(x, y, 32, 32), L"side", [] { P.side = !P.side; SavePrefs(); Redraw(); }); x += 34;
    Tool(L"\xE72B", R(x, y, 32, 32), L"back", GoBack, !t.back.empty() || t.searching()); Tool(L"\xE72A", R(x + 34, y, 32, 32), L"fwd", GoForward, !t.fwd.empty()); Tool(L"\xE74A", R(x + 68, y, 32, 32), L"up", GoUp, !t.path.empty() || t.searching()); Tool(L"\xE72C", R(x + 102, y, 32, 32), L"reload", [] { Load(C(), true); });
    Tool(L"\xE713", R(w - PAD - 32, y, 32, 32), L"gear", [] { CloseField(false); g_settings = true; Restart(L"page", 0); Redraw(); }); if (UpdateWaits()) rt->FillEllipse({{w - PAD - 8, y + 8}, 4, 4}, B(T.acc));
    Tool(L"\xE90D", R(w - PAD - 66, y, 32, 32), L"prev", [] { P.preview = !P.preview; SavePrefs(); Redraw(); }, true, P.preview);
    { auto q = R(w - PAD - 100, y, 32, 32); Tool(L"", q, L"split", Split, true, g_other != nullptr); SplitGlyph(q, g_other ? T.acc : T.text); if (In(q)) g_tip = {g_other ? L"Close split view  (Ctrl+\\)" : L"Split view  (Ctrl+\\)", {q.left - 40, q.bottom + 18}}; }
    bool can = !t.gallery && !Bin(t) && (t.searching() || !t.path.empty()); float vw = Ease(L"views", can ? 1.f : 0.f, 16); if (vw > .02f) { Fade shown(vw); static const int ids[] = {0, 1, 3, 2}; int v = View(t), vi = v == 3 ? 2 : v == 2 ? 3 : v; static const wchar_t *gl[] = {L"\xE8FD", L"\xECA5", L"\xF57E", L"\xF158"}, *nm[] = {L"List  (Ctrl+1)", L"Tiles  (Ctrl+2)", L"Columns  (Ctrl+4)", L"Size map  (Ctrl+3)"}; auto g = R(w - PAD - 100 - 8 - 130, y, 130, 32); Fill(g, T.panel, 9, T.panelAlpha * (can ? 1 : .5f));
        if (can) { float at = Ease(L"viewat", float(vi), 18); Fill(R(g.left + 2 + at * 32, y + 2, 30, 28), Mix(T.panel, T.text, T.light ? .16f : .24f), 8); }
        for (int i = 0; i < 4; i++) { auto b = R(g.left + 1 + i * 32, y, 32, 32); bool ok = can && (!t.searching() || i < 2); if (i == 2) { float mx = std::round((b.left + b.right) / 2), my = y + 16; UINT32 gc = !ok ? T.faint : i == vi || In(b) ? T.text : T.muted; for (int q = 0; q < 3; q++) Edge(R(mx - 7 + q * 5, my - 6, 4, 12), gc, 1, 1, 1.1f); } else Text(gl[i], b, fIcon, !ok ? T.faint : i == vi ? T.text : In(b) ? T.text : T.muted, 1); int id = ids[i]; if (ok) Add(b, H_ACT, 4 + i, [id] { SetView(id); }); if (ok && In(b)) g_tip = {nm[i], {b.left - 40, b.bottom + 18}}; } }
    float sw = std::clamp(w * .27f, w < 900 ? 150.f : 200.f, 340.f), sx = w - PAD - 100 - 8 - 138 * vw - sw; auto s = R(sx, y, sw, 32);
    float left = SIDE + PAD * 2 - 8 < x + 142 ? x + 142 : SIDE + PAD + 8; auto c = R(left, y, sx - 8 - left, 32);

    // path
    g_pathBar = c; Fill(c, T.panel, 9, T.panelAlpha); if (float f = Ease(L"fpath", g_field == F_PATH ? 1.f : 0.f); f > 0) Edge(c, T.acc, 9, f, 1.5f);
    Add(c, H_ACT, 0, EditPath);
    if (g_field == F_PATH) PlaceEdit({c.left + 12, c.top, c.right - 12, c.bottom}, T.panel);
    else {
        std::vector<std::pair<wstring, wstring>> seg; for (wstring p = t.path; !p.empty(); p = Parent(p)) seg.insert(seg.begin(), {Nice(p), p});
        float room = c.right - c.left - 48, all = 0; size_t from = 0; std::vector<float> ws; for (auto& g : seg) { ws.push_back(std::min(TextW(g.first, f13), 220.f) + 12); all += ws.back() + 14; }
        while (from + 1 < seg.size() && all > room) all -= ws[from++] + 14;
        float cx = c.left + 4; auto home = R(cx, y + 2, 32, 28); if (In(home)) Fill(home, T.hi, 7); Text(from ? L"\xE712" : L"\xE80F", home, fIcon, T.muted, 1); wstring hp = from ? seg[from - 1].second : L""; Add(home, H_CRUMB, 1000, [hp] { Navigate(hp); }, [hp] { NewTab(hp, false); }); cx += 34;
        if (seg.empty()) Text(t.gallery ? L"Gallery" : L"Home", R(cx + 4, y, 200, 32), f13, T.text);
        for (size_t i = from; i < seg.size(); i++) {
            { wstring up = i ? seg[i - 1].second : L""; auto q = R(cx - 2, y + 3, 13, 26); if (In(q)) Fill(q, T.hi, 5); Chevron(cx + 4, y + 16, In(q) ? T.text : T.faint); Add(q, H_ACT, 2000 + (int)i, [up, q] { SubMenu(up, {q.left, q.bottom + 6}); }); } cx += 12; float ww = std::min(ws[i], c.right - cx - 6); if (ww < 12) break; auto r = R(cx, y + 2, ww, 28); bool last = i + 1 == seg.size(); if (In(r)) Fill(r, T.hi, 7);
            Text(seg[i].first, {r.left + 6, r.top, r.right - 2, r.bottom}, f13, last ? T.text : T.muted); wstring p = seg[i].second; Add(r, H_CRUMB, (int)i, [p] { if (p != C().path || C().searching()) Navigate(p); else EditPath(); }, [p] { NewTab(p, false); }); g_dropAt.push_back({r, p}); cx += ww + 2;
        }
        if (!seg.empty() && cx + 16 < c.right) { wstring in = t.path; auto q = R(cx - 2, y + 3, 13, 26); if (In(q)) Fill(q, T.hi, 5); Chevron(cx + 4, y + 16, In(q) ? T.text : T.faint); Add(q, H_ACT, 1999, [in, q] { SubMenu(in, {q.left, q.bottom + 6}); }); }
    }
    // search
    Fill(s, T.panel, 9, T.panelAlpha); if (float f = Ease(L"fsearch", g_field == F_SEARCH ? 1.f : 0.f); f > 0) Edge(s, T.acc, 9, f, 1.5f);
    Text(L"\xE721", R(s.left + 11, y, 18, 32), fIcon, g_ev == EV_READY ? T.acc : T.muted); Add(s, H_ACT, 1, FocusSearch);
    bool any = t.searching() || !t.filter.empty(); auto tr = D2D1_RECT_F{s.left + 36, y, s.right - (any ? 32 : 10), y + 32};
    if (g_field == F_SEARCH) PlaceEdit(tr, T.panel);
    else if (Typed(t).empty()) Text(Bin(t) ? L"Search the Recycle Bin" : t.gallery ? L"Search your photos" : g_ev == EV_READY ? L"Search with Everything" : L"Search", tr, f13, T.faint); else Text(Typed(t), tr, f13, T.text);
    if (any) { auto q = R(s.right - 30, y + 4, 24, 24); if (In(q)) Fill(q, T.hi, 7); Cross(q.left + 12, q.top + 12, In(q) ? T.text : T.muted); Add(q, H_ACT, 2, [] { bool f = g_field == F_SEARCH; if (f) { g_filling = true; SetWindowTextW(g_edit, L""); g_filling = false; } if (Bin(C())) { SetQuery(L""); if (!f) CloseField(false); return; } if (C().dups) StopDups(); if (C().gallery && C().query.empty()) { GoBack(); return; } C().dups = false; C().kind = 0; C().query.clear(); Load(C()); if (!f) CloseField(false); }); }
}

// ---------- drawing: sidebar ----------
static const wchar_t* DriveGlyph(const Drive& d) { return d.type == GADGET ? L"\xE8EA" : d.type == DRIVE_REMOVABLE ? L"\xE88E" : d.type == DRIVE_REMOTE ? L"\xE968" : d.type == DRIVE_CDROM ? L"\xE958" : L"\xEDA2"; }
static void Badge(D2D1_RECT_F r, const wchar_t* g, UINT32 c) { Fill(r, c, (r.right - r.left) * .27f); Text(g, r, fIcon, 0xFFFFFF, 1); }
static void Usage(D2D1_RECT_F r, const Drive& d) { Fill(r, T.line, 2); if (!d.total) return; float f = 1 - float(double(d.free) / d.total); f = Ease(L"use" + d.root, f, 8); auto u = r; u.right = u.left + std::max(4.f, (r.right - r.left) * f); Fill(u, f > .92f ? T.hot : T.acc, 2); }
static void SaveTree() { P.tree.clear(); for (auto& p : g_treeOpen) if (P.tree.size() < 8000) P.tree += p + L"|"; SavePrefs(); }
static void Branches(const wstring& p, bool open) { if (open) { g_treeOpen.insert(p); g_treeAsked.insert(p); BranchAsync(p, P.hidden); } else g_treeOpen.erase(p); SaveTree(); Redraw(); }
static void TreeStale() { for (auto& p : g_treeOpen) if (g_treeAsked.insert(p).second || g_tree.count(p)) BranchAsync(p, P.hidden); for (auto& [p, v] : g_colItems) ListAsync(p, COLGEN, P.hidden, P.sort, P.desc); }
static void DrawSide(float h) {
    auto c = R(PAD, TOP, SIDE - 4, h - TOP - PAD); Card(c); Tab& t = C(); if (g_sideScroll != g_sideTo) { g_sideScroll += (g_sideTo - g_sideScroll) * (1 - std::exp(-22 * g_dt)); if (std::abs(g_sideScroll - g_sideTo) < .4f) g_sideScroll = g_sideTo; else g_anim = true; }
    rt->PushAxisAlignedClip({c.left, c.top + 2, c.right, c.bottom - 2}, D2D1_ANTIALIAS_MODE_ALIASED); float x = c.left + 8, w = c.right - c.left - 16, y = c.top + 8 - g_sideScroll, barY = -1; Add(c, H_SIDE); bool slim = SIDE < 120;
    auto zone = [&](D2D1_RECT_F r) { return D2D1_RECT_F{r.left, std::max(r.top, c.top), r.right, std::min(r.bottom, c.bottom)}; };
    auto row = [&](const wstring& name, const wstring& path, const wchar_t* glyph, UINT32 col, const Drive* d, std::function<void()> act = {}, bool lit = false, int deep = 0, bool opens = false, float grow = 1) {
        bool two = d && !slim && d->type != GADGET; float rh = (deep ? 29.f : two ? 44.f : 34.f), in = slim ? 0.f : deep * 14.f; auto r = R(x, y, w, rh - 2); y += rh * grow; if (r.bottom < c.top || r.top > c.bottom) return; Fade f(grow); bool on = act ? lit : !lstrcmpiW(t.path.c_str(), path.c_str()) && !t.searching(), hot = In(r) && grow > .9f;
        wstring key = L"side" + path + name + (deep ? L"~" : L""); float a = Ease(key, on ? 1.f : hot ? .5f : 0.f); if (a > 0) Fill(r, T.hi, 8, a); if (on && (barY < 0 || !deep)) barY = (r.top + r.bottom) / 2; if (g_dropping && hot && !path.empty()) Edge(r, T.acc, 8, 1, 1.5f);
        float pop = 1 + .12f * Ease(L"si" + key, hot ? 1.f : 0.f, 14), s = deep ? 18.f : 22.f; auto ib = R(r.left + 8 + in, r.top + (deep ? 4.5f : two ? 10.f : 5.f), s, s); { Zoom z({(ib.left + ib.right) / 2, (ib.top + ib.bottom) / 2}, pop); if (glyph) Badge(ib, glyph, col); else FolderArt(path, {ib.left, ib.top + 2, ib.right, ib.bottom - 1}, 1, false); }
        if (slim && d && d->total) Ring({(ib.left + ib.right) / 2, (ib.top + ib.bottom) / 2}, 14.5f, 2, 1 - float(double(d->free) / d->total), T.acc, T.line);
        bool arrow = opens && !slim && (hot || g_treeOpen.count(path)); if (slim) { if (hot) g_tip = {name, {r.right + 14, (r.top + r.bottom) / 2}}; } else Text(name, {ib.right + 10, r.top + (two ? 3 : 0), r.right - (arrow ? 26 : 8), two ? r.top + 23 : r.bottom}, deep ? f12 : f13, T.text);
        if (two) { if (d->total) { Usage(R(r.left + 40, r.top + 27, w - 52, 4), *d); } else Text(L"Empty", R(r.left + 40, r.top + 20, 100, 18), f11, T.faint); }
        wstring p = path; if (grow < .9f) return; if (act) Add(zone(r), H_ACT, 0, act); else { Add(zone(r), H_CRUMB, 2000 + int(y), [p] { Navigate(p); }, [p] { NewTab(p, false); }); if (!p.empty()) g_dropAt.push_back({r, p}); }
        if (opens && !slim) { auto q = R(r.right - 25, r.top + (two ? 1 : (rh - 26) / 2), 22, 24); bool up = g_treeOpen.count(path); float t1 = Ease(L"tw" + key, up ? 1.f : 0.f, 18), show = Ease(L"ts" + key, arrow ? 1.f : 0.f); if (show > 0) { Fade f2(show); if (In(q)) Fill(q, Mix(T.hi, T.text, .1f), 6); D2D1_POINT_2F o{(q.left + q.right) / 2, (q.top + q.bottom) / 2}; float an = t1 * 1.5708f, ca = std::cos(an), sa = std::sin(an); auto pt = [&](float px, float py) { return D2D1_POINT_2F{o.x + px * ca - py * sa, o.y + px * sa + py * ca}; }; Line(pt(-2, -4), pt(2, 0), T.muted, 1.5f); Line(pt(2, 0), pt(-2, 4), T.muted, 1.5f); } Add(zone(q), H_ACT, 2100, [p, up] { Branches(p, !up); }); }
    };
    std::function<void(const wstring&, int)> kids = [&](const wstring& p, int deep) {       // the folders below an opened one, sliding in and out
        if (slim || deep > 9) return; float g = Ease(L"tree" + p, g_treeOpen.count(p) && g_tree.count(p) ? 1.f : 0.f, 15); if (g <= .01f) return; auto it = g_tree.find(p); if (it == g_tree.end()) return; float top = y; rt->PushAxisAlignedClip({c.left, std::max(c.top, top - 1), c.right, c.bottom}, D2D1_ANTIALIAS_MODE_ALIASED);
        for (auto& k : it->second) { row(Leaf(k), k, nullptr, 0, nullptr, {}, false, deep, true, g); if (g_treeOpen.count(k)) kids(k, deep + 1); } if (it->second.empty()) { Text(L"No folders inside", R(x + 8 + deep * 14 + 28, y, w, 26), f11, T.faint); y += 26 * g; } rt->PopAxisAlignedClip();
    };
    auto title = [&](const wchar_t* s) { y += 8; if (slim) { Fill(R(x + 6, y, w - 12, 1), T.line); y += 8; return; } Text(s, R(x + 8, y, w, 20), f11, T.faint); y += 24; };
    row(L"Home", L"", L"\xE80F", 0x8E8E93, nullptr); if (P.sideGallery) row(L"Gallery", L"", L"\xE8B9", 0xFF9F0A, nullptr, OpenGallery, t.gallery);
    if (!g_pins.empty()) title(L"Pinned");
    for (auto& p : g_pins) { int k = KnownAt(p); row(Nice(p), p, k >= 0 ? KNOWN[k].glyph : nullptr, k >= 0 ? KNOWN[k].c : 0, nullptr, {}, false, 0, true); kids(p, 1); }
    if (P.sideDrives) { title(L"Drives"); for (auto& d : g_drives) if (d.type != GADGET) { row(d.name, d.root, DriveGlyph(d), d.type == DRIVE_FIXED ? 0x636366 : 0x30B0C7, &d, {}, false, 0, d.total > 0); kids(d.root, 1); } }
    bool any = false; for (auto& d : g_drives) if (d.type == GADGET) { if (!any) title(L"Phones and cameras"), any = true; row(d.name, d.root, L"\xE8EA", 0x5E5CE6, &d); }
    y += 8; if (P.sideNet) row(L"Network", NETWORK, L"\xE968", 0x30B0C7, nullptr); if (P.sideBin) row(L"Recycle Bin", BIN, L"\xE74D", 0x8E8E93, nullptr);
    if (barY >= 0) { static float was; static bool had; if (!had) Restart(L"sidebar", barY); had = true; was = Ease(L"sidebar", barY + g_sideScroll, 20) - g_sideScroll; if (was > c.top && was < c.bottom) Fill(R(c.left + 3, was - 8, 3, 16), T.acc, 1.5f); }      // slides to the place you're in
    rt->PopAxisAlignedClip(); g_sideMax = std::max(0.f, y + g_sideScroll - c.top + 8 - (c.bottom - c.top)); g_sideTo = std::min(g_sideTo, g_sideMax);
}

// ---------- drawing: home ----------
static int HomeCols(float w) { return std::max(1, int((w - 24) / 232)); }
static int PinCols(float w) { return std::max(1, int((w - 24) / 128)); }
static std::vector<wstring> Often() { std::vector<wstring> v; for (auto& x : g_visits) { if (v.size() >= 8) break; if (x.count < 2 || x.path.size() <= 3 || IsBin(x.path)) continue; bool pin = false; for (auto& p : g_pins) pin |= Same(p, x.path); if (!pin) v.push_back(x.path); } return v; }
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
            Text(d.name, {r.left + 82, r.top + 18, r.right - 10, r.top + 40}, f13b, T.text); Text(d.total ? Bytes((double)d.free) + L" free of " + Bytes((double)d.total) : d.type == GADGET ? wstring(L"Phone or camera") : L"Nothing in it", {r.left + 82, r.top + 40, r.right - 10, r.top + 60}, f11, T.muted); zone(r, 3000 + i, d.root); i++;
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
    auto pic = D2D1_RECT_F{b.left + 6, b.top + 6, b.right - 6, b.bottom - 50}; auto th = HasThumb(e) ? Thumb(e, 320) : nullptr; if (th) { DrawCover(th, pic, 1, 10); TypeMark({pic.left + 10, pic.top, pic.right, pic.bottom - 6}, Ext(e.name), true); } else { Fill(pic, LookColour(Ext(e.name)), 10, T.light ? .10f : .13f); ItemIcon(e, {pic.left, pic.top + 12, pic.right, pic.bottom - 12}, true, 1); }
    Text(Shown(e), {b.left + 10, b.bottom - 45, b.right - 8, b.bottom - 25}, f12, T.text); Text(When(e.time, P.exactDates), {b.left + 10, b.bottom - 26, b.right - 8, b.bottom - 8}, f11, T.muted);
}

// ---------- drawing: the files ----------
struct Columns { float where, date, type, size, made; };     // left edges, 0 when there is no room
static Columns Cut(float w, bool where) {
    Columns c{}; float r = w - 12; r -= P.wSize; c.size = r; float left = r - (where ? 330 : 190); auto take = [&](DWORD on, DWORD ww, float& at) { if (on && left >= ww) { at = r -= ww; left -= ww; } }; float ty = 0, da = 0, ma = 0; { float need = 0; bool dt = P.colDate && left >= (need = float(P.wDate)); if (P.colType && left >= need * dt + P.wType) take(1, P.wType, ty); if (P.colMade && !where && left >= need * dt + P.wMade) take(1, P.wMade, ma); if (dt) take(1, P.wDate, da); } c.type = ty; c.made = ma; c.date = da; if (where && w > 700) c.where = r -= (r - 60) * .45f; return c;
}
static float IconX() { return P.checks ? 42.f : 18.f; }
static float NameX() { return IconX() - 18 + (ROW > 38 ? 64 : ROW < 32 ? 50 : 56); }
static float NameEnd(const Columns& c) { return (c.where ? c.where : c.date ? c.date : c.made ? c.made : c.type ? c.type : c.size) - 12; }
static void Tick(D2D1_RECT_F r, float on) { Edge(r, Mix(T.faint, T.acc, on), 5, 1, 1.3f); if (on > 0) { Fill(r, T.acc, 5, on); D2D1_POINT_2F o{(r.left + r.right) / 2, (r.top + r.bottom) / 2}; Line({o.x - 4, o.y}, {o.x - 1.2f, o.y + 3}, T.onAcc, 1.6f); Line({o.x - 1.2f, o.y + 3}, {o.x + 4, o.y - 3}, T.onAcc, 1.6f); } }
static wstring EndOf(const wstring& s, float w, IDWriteTextFormat* f) {       // a path that doesn't fit loses its beginning: the end says more
    if (TextW(s, f) <= w) return s; wstring r = s; for (size_t k; TextW(r, f) > w && (k = r.find(L'\\', 2)) != wstring::npos;) r = L"\x2026" + r.substr(k); return r;
}
static D2D1_RECT_F g_lockAt; static ULONGLONG g_unlocked; constexpr int LOCKS = 1 << 24;      // where the lock of the item drawn last is, and when one was clicked
static void LockPic(D2D1_RECT_F r, UINT32 c, bool badge) {
    bool hot = g_mainPane && In(r) && In(g_list); float h = Ease(F(L"lk%.0f:%.0f", r.left, r.top), hot ? 1.f : 0.f, 24); D2D1_POINT_2F o{(r.left + r.right) / 2, (r.top + r.bottom) / 2}; if (badge) { rt->FillEllipse({o, 11, 11}, B(Mix(T.panel, T.hi, h), .94f)); rt->DrawEllipse({o, 11, 11}, B(T.line)); } else if (h > 0) Fill(R(o.x - 11, o.y - 11, 22, 22), T.hi, 7, h);
    { Zoom z(o, .82f); Text(L"\xE72E", R(o.x - 14, o.y - 14, 28, 28), fIcon, Mix(c, T.acc, h), 1); } if (hot) g_tip = {L"Read-only. Click to turn it off.", {r.left, r.bottom + 16}}; g_lockAt = r;
}
static void DrawRow(int i, D2D1_RECT_F r, const Columns& c, bool where) {
    Tab& t = C(); const Ent& e = t.items[i]; bool sel = t.sel[i], hot = In(r) && In(g_list); auto b = D2D1_RECT_F{r.left + 8, r.top + 1, r.right - 8, r.bottom - 1};
    float so = Ease(L"rs" + e.path(), sel ? 1.f : 0.f, 24), ho = Ease(L"rh" + e.path(), hot && !sel ? 1.f : 0.f, 26); if (ho > 0) Fill(b, T.hi, 9, .75f * ho); if (so > 0) { Fill(b, T.sel, 9, so); float bh = (b.bottom - b.top - 16) * so; Fill(R(b.left + 4, (b.top + b.bottom - bh) / 2, 3, bh), T.acc, 1.5f, so); }
    if (P.checks) Tick(R(r.left + 18, (r.top + r.bottom) / 2 - 8, 16, 16), so); if (i == t.focus && !sel && GetFocus() == g_wnd) Edge(b, T.faint, 9, .7f);
    if (g_dropping && hot && e.folder()) Edge(b, T.acc, 9, 1, 1.5f);
    float a = (e.attr & FILE_ATTRIBUTE_HIDDEN) || (!g_cut.empty() && g_cut.count(e.path())) ? .5f : 1.f; float is = ROW > 38 ? 34.f : ROW < 32 ? 22.f : 27.f; if (e.folder()) g_lid = ho * .8f; ItemIcon(e, R(r.left + IconX(), r.top + (ROW - is) / 2, is, is), false, a); g_lid = 0; UINT32 nc = a < 1 ? T.muted : T.text;
    auto n = D2D1_RECT_F{r.left + NameX(), r.top, r.left + NameEnd(c), r.bottom};
    if (g_mainPane && g_field == F_RENAME && i == g_renaming) { auto q = D2D1_RECT_F{n.left - 6, r.top + 3, std::min(n.right, n.left + 420), r.bottom - 3}; Fill(q, T.panel, 6); Edge(q, T.acc, 6, 1, 1.5f); bool vis = q.top >= g_list.top - 4 && q.bottom <= g_list.bottom + 4; if (vis) PlaceEdit({q.left + 6, q.top, q.right - 6, q.bottom}, T.panel); else ShowWindow(g_edit, SW_HIDE); }
    else { bool lock = ReadOnly(e); float end = n.right; if (lock) n.right = std::max(n.left, n.right - 28); Text(Shown(e), n, f13, nc); float at = n.left + std::min(TextW(Shown(e), f13), n.right - n.left) + 10; if (lock) LockPic(R(at - 5, (r.top + r.bottom) / 2 - 11, 22, 22), sel ? Mix(T.sel, T.text, .72f) : T.muted, false), at += 24; n.right = end; if (!e.folder() && !g_colours.empty()) if (auto q = g_colours.find(Low(e.path())); q != g_colours.end() && at + 8 < n.right) rt->FillEllipse({{at + 3, (r.top + r.bottom) / 2 + .5f}, 4, 4}, B(q->second)), at += 14; if (e.attr & (FILE_ATTRIBUTE_OFFLINE | 0x400000) && at + 16 < n.right) Text(L"\xE753", R(at, r.top, 18, ROW), fIcon, T.faint); }
    auto col = [&](float x, float ww, const wstring& s, UINT32 k) { Text(s, R(r.left + x, r.top, ww, ROW), f12, k); };
    UINT32 m = sel ? Mix(T.sel, T.text, .72f) : T.muted;
    if (where && c.where) col(c.where, (c.date ? c.date : c.made ? c.made : c.type ? c.type : c.size) - c.where - 14, EndOf(e.dir, (c.date ? c.date : c.made ? c.made : c.type ? c.type : c.size) - c.where - 14, f12), m);
    if (c.date) col(c.date, P.wDate - 8.f, When(e.time, P.exactDates), m); if (c.made) col(c.made, P.wMade - 8.f, When(e.made, P.exactDates), m);
    if (c.type) col(c.type, P.wType - 8.f, TypeName(e), m);
    if (c.size && e.size != UNKNOWN) {
        if (P.bars && ROW > 30 && t.largest && !t.searching() && !t.path.empty() && e.size) { float f = (float)std::sqrt(double(e.size) / t.largest) * std::clamp(float((Clock() - t.sized) / 420), 0.f, 1.f), bw = P.wSize - 18.f; f = f * (2 - f / std::max(.001f, (float)std::sqrt(double(e.size) / t.largest))); float by = (r.top + r.bottom) / 2; Fill(R(r.left + c.size, by + 8, std::max(3.f, bw * f), 3), T.acc, 1.5f, .5f); Text(Bytes((double)e.size), R(r.left + c.size, by - 14, bw, 20), f12, m); }
        else Text(Bytes((double)e.size), R(r.left + c.size, r.top, P.wSize - 18.f, ROW), f12, m);
    }
}
static void DrawTile(int i, D2D1_RECT_F r) {
    Tab& t = C(); const Ent& e = t.items[i]; bool sel = t.sel[i], hot = In(r) && In(g_list); auto b = D2D1_RECT_F{r.left + 4, r.top + 3, r.right - 4, r.bottom - 3};
    float lift = Ease(L"tl" + e.path(), hot ? 1.f : 0.f); if (sel) { Fill(b, T.sel, 12); Edge(b, T.acc, 12, .7f); } else if (lift > 0) Fill(b, T.hi, 12, .75f * lift); if (i == t.focus && !sel && GetFocus() == g_wnd) Edge(b, T.faint, 11, .7f); if (g_dropping && hot && e.folder()) Edge(b, T.acc, 11, 1, 1.5f);
    float a = (e.attr & FILE_ATTRIBUTE_HIDDEN) || (!g_cut.empty() && g_cut.count(e.path())) ? .5f : 1.f; { float up = 2.5f * lift; if (e.folder()) g_lid = lift; ItemIcon(e, {b.left + 8 - up, b.top + 8 - up * 1.4f, b.right - 8 + up, b.bottom - 42 + up * .4f}, true, a); }
    g_lid = 0; if (P.checks && (hot || sel || t.count())) Tick(R(b.left + 9, b.top + 9, 17, 17), Ease(L"rs" + e.path(), sel ? 1.f : 0.f, 24));
    if (!e.folder() && !g_colours.empty()) if (auto q = g_colours.find(Low(e.path())); q != g_colours.end()) rt->FillEllipse({{b.right - 14, b.top + 14}, 5, 5}, B(q->second));
    if (ReadOnly(e)) LockPic(R(b.right - 34, b.bottom - 68, 24, 24), T.text, true);
    if (g_mainPane && g_field == F_RENAME && i == g_renaming) { auto q = D2D1_RECT_F{b.left + 4, b.bottom - 36, b.right - 4, b.bottom - 10}; Fill(q, T.panel, 6); Edge(q, T.acc, 6, 1, 1.5f); PlaceEdit({q.left + 5, q.top, q.right - 5, q.bottom}, T.panel); }
    else Text(Shown(e), {b.left + 6, b.bottom - 38, b.right - 6, b.bottom - 5}, fTile, a < 1 ? T.muted : T.text, 1);
}
static void DrawBox(int i, D2D1_RECT_F r) {     // one item of the size map
    Tab& t = C(); const Ent& e = t.items[i]; float w = r.right - r.left, h = r.bottom - r.top; if (w < 3 || h < 3) return; auto b = D2D1_RECT_F{r.left + 1.5f, r.top + 1.5f, r.right - 1.5f, r.bottom - 1.5f}; w -= 3; h -= 3; if (w < 1 || h < 1) return;
    UINT32 c = e.folder() ? FolderColour(e.path()) : KindColour(Ext(e.name)); bool sel = t.sel[i], hot = In(b); float rad = std::min({10.f, w / 4, h / 4}); Shine(b, Mix(T.panel, c, hot ? .82f : .66f), Mix(T.panel, c, hot ? .62f : .46f), rad); if (sel) Edge(b, T.text, rad, 1, 2); if (hot) g_tip = {e.name + L"   " + Bytes((double)e.size), {g_mouse.x + 16, g_mouse.y + 18}};
    UINT32 tc = T.light ? 0x1C1C1E : 0xFFFFFF; if (w > 54 && h > 24) { bool ic = w > 110 && h > 60; if (ic) ItemIcon(e, R(b.left + 10, b.top + 10, 26, 26), false, 1); Text(Shown(e), R(b.left + (ic ? 43 : 8), b.top + (ic ? 8 : 3), w - (ic ? 50 : 12), 18), f12, tc); if (h > 44) Text(Bytes((double)e.size), R(b.left + (ic ? 43 : 8), b.top + (ic ? 24 : 19), w - 16, 16), f11, Mix(Mix(T.panel, c, .6f), tc, .78f)); }
}
static void ShowQuick();
static bool ShowPreview(float w) { Tab& t = C(); return P.preview && w > (g_other ? 1240 : 820) && !(Home(t) && !t.count()); }
static bool g_thumb;
static bool Moving() { static int on = -1; if (on < 0) { BOOL b = TRUE; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &b, 0); on = b; } return P.anim && on; }
static bool g_band; static std::vector<char> g_bandHad; static D2D1_POINT_2F g_from;     // rubber band, its start in list coordinates
// ---------- toolbar over the list: what you can do with what's selected ----------
static float DrawActions(D2D1_RECT_F c, float y) {
    Tab& t = C(); int k = t.count(), one = OnlyOne(); bool bin = Bin(t), write = CanWriteHere(), odd = Special(t.path), narrow = c.right - c.left < 620; float x = c.left + 10, by = y + 8, end = c.right - 10; wstring d = t.path;
    auto btn = [&](const wchar_t* g, const wchar_t* label, const wchar_t* keys, bool words, bool on, std::function<void()> f, bool right = false, bool more = false, bool strong = false) {
        float ww = (words && *label ? TextW(label, f12) + 38 : 34) + (more ? 14 : 0); if (right) end -= ww; auto r = right ? R(end, by, ww, 30) : R(x, by, ww, 30); if (right) end -= 2; else { if (x + ww > end) return; x += ww + 2; } wstring key = wstring(L"act") + label; bool hot = on && In(r); float h = Ease(key, hot ? 1.f : 0.f), o = Ease(key + L"o", on ? 1.f : .38f, 14); Fade dim(o);
        if (strong) Shine(r, Mix(T.acc, 0xFFFFFF, .16f + .12f * h), T.acc, 9); else if (h > 0) Fill(r, T.hi, 8, h); UINT32 tc = strong ? T.onAcc : T.text; { Zoom z({r.left + 17, by + 15}, .7f + .3f * Spring(L"tap" + key)); Text(g, R(r.left + 8, by, 18, 30), fIcon, strong ? T.onAcc : on ? Mix(T.text, T.acc, h) : T.text, 1); }
        if (words && *label) Text(label, R(r.left + 30, by, ww - 34, 30), f12, tc); if (more) { float ax = r.right - 13, ay = by + 15; Line({ax - 3, ay - 1.5f}, {ax, ay + 1.5f}, strong ? tc : T.muted, 1.3f); Line({ax, ay + 1.5f}, {ax + 3, ay - 1.5f}, strong ? tc : T.muted, 1.3f); }
        if (on) { Add(r, H_ACT, 400 + int(r.left), [f, key] { Restart(L"tap" + key, 0); f(); }); if (hot && !words) g_tip = {*keys ? wstring(label) + L"  (" + keys + L")" : wstring(label), {r.left, r.bottom + 18}}; }
    };
    auto gap = [&] { if (x + 12 < end) Fill(R(x + 4, by + 6, 1, 18), T.line); x += 10; }; D2D1_POINT_2F under{0, by + 34};
    if (bin) { btn(L"\xE7A7", k ? L"Restore" : L"Restore everything", L"", true, !t.items.empty(), k ? RestorePicked : RestoreAll, false, false, k > 0); btn(L"\xE74D", L"Delete for good", L"", !narrow, k > 0, [] { DeletePicked(true); }); btn(L"\xE107", L"Empty the Recycle Bin", L"", !narrow, !t.items.empty(), EmptyBin, true); return 46; }
    btn(L"\xE712", L"More", L"", false, true, [end, under] { MoreMenu({end - 200, under.y}); }, true); btn(L"\xE8CB", L"Sort", L"", !narrow, !t.gallery, [end, under] { SortMenu({end - 40, under.y}); }, true, true); if (Tiles(t) && !t.gallery && !narrow) end -= Seg(end - 6, by + 15, {L"S", L"M", L"L"}, P.tile, L"tile", [](int i) { P.tile = i; SavePrefs(); Reveal(C().focus); Redraw(); }) + 14;
    if (!t.gallery && !t.searching()) { float nx = x; btn(L"\xE710", L"New", L"", true, write, [nx, under] { NewMenu({nx, under.y}); }, false, true, write); x += 4; }
    bool paste = write && (ClipboardHasFiles() || IsClipboardFormatAvailable(CF_BITMAP) || IsClipboardFormatAvailable(CF_UNICODETEXT)), zip = InZip(d); if (paste) btn(L"\xE77F", L"Paste", L"Ctrl+V", false, true, Paste);
    if (float in = Ease(L"acts", k > 0 ? 1.f : 0.f, 20); in > .02f) {      // these need something selected, so they only show up then
        Fade shown(in); if (paste) gap(); if (!odd) btn(L"\xE8C6", L"Cut", L"Ctrl+X", false, k > 0, [] { Copy(true); }); btn(L"\xE8C8", L"Copy", L"Ctrl+C", false, k > 0, [] { Copy(false); });
        if (!zip) btn(L"\xE8AC", L"Rename", L"F2", false, k > 0, [one] { if (one >= 0) StartRename(one); else StartBatch(); }); if (!odd) btn(L"\xE72D", L"Share", L"", false, k > 0, Share); if (!zip) btn(L"\xE74D", L"Delete", L"Del", false, k > 0, [] { DeletePicked(false); });
    }
    if (one >= 0) { const Ent& e = t.items[one]; wstring p = e.path(), ext = Ext(e.name); if (!e.folder() && !odd && Archive(p)) { gap(); btn(L"\xE7B8", L"Unpack", L"", !narrow, true, [p] { UnzipAsync(p); Toast(L"Unpacking\x2026"); }); } else if (!e.folder() && !odd && Photo(ext)) { gap(); btn(L"\xE7AD", L"Rotate right", L"", false, true, [p] { Turn({p}, true); }); btn(L"\xE7B5", L"Set as desktop background", L"", false, true, [p] { Wallpaper(p); }); } }
    else if (!k && odd && !d.starts_with(L"::") && !d.starts_with(L"\\\\")) { wstring z = d; while (!z.empty() && Special(Parent(z))) z = Parent(z); gap(); btn(L"\xE7B8", L"Unpack everything", L"", !narrow, true, [z] { UnzipAsync(z); Toast(L"Unpacking\x2026 It lands next to the archive."); }); }
    return 46;
}
// ---------- columns: the folders above the open one, each in a column of its own ----------
static float DrawColumns(D2D1_RECT_F c, float top) {
    Tab& t = C(); constexpr float CW = 224; float all = c.right - c.left; std::vector<wstring> up; for (wstring p = Parent(t.path), kid = t.path; !p.empty(); p = Parent(p)) { up.push_back(p); if (up.size() > 12) break; } int n = std::clamp(int((all - 330) / CW), 0, (int)up.size()); float x = c.left; float in = Ease(L"colin", 1, 13);
    rt->PushAxisAlignedClip({c.left, top, c.right, c.bottom - 4}, D2D1_ANTIALIAS_MODE_ALIASED);
    for (int k = n; k--;) {
        const wstring& p = up[k]; wstring kid = k ? up[k - 1] : t.path; auto it = g_colItems.find(p); if (it == g_colItems.end()) { g_colItems[p]; ListAsync(p, COLGEN, P.hidden, P.sort, P.desc); x += CW; continue; }
        float gx = x + (1 - in) * 30 * t.dir, vh = c.bottom - 4 - top, all_ = it->second.size() * 30.f + 12, mx = std::max(0.f, all_ - vh); auto [sc, fresh] = g_colScroll.try_emplace(p, 0.f); if (fresh) for (size_t i = 0; i < it->second.size(); i++) if (Same(it->second[i].path(), kid) && i * 30.f > vh * .8f) sc->second = i * 30.f - vh / 2; sc->second = std::clamp(sc->second, 0.f, mx); float at = Ease(L"cs" + p, sc->second, 22);
        auto strip = D2D1_RECT_F{x, top, x + CW, c.bottom - 4}; Add(strip, H_COLUMN, k); if (!Special(p)) g_dropAt.push_back({strip, p}); rt->PushAxisAlignedClip(strip, D2D1_ANTIALIAS_MODE_ALIASED); int first = std::max(0, int((at - 6) / 30)), last = std::min((int)it->second.size(), int((at + vh) / 30 + 1));
        for (int i = first; i < last; i++) { auto& e = it->second[i]; wstring q = e.path(); auto r = R(gx + 8, top + 6 + i * 30 - at, CW - 16, 28); bool on = Same(q, kid), hot = In(r); float a = Ease(L"cr" + q, on ? 1.f : hot ? .45f : 0.f); if (a > 0) Fill(r, on ? T.sel : T.hi, 8, on ? a : a * 1.6f); ItemIcon(e, R(r.left + 8, r.top + 5, 18, 18), false, 1); Text(Shown(e), {r.left + 34, r.top, r.right - (e.folder() ? 20 : 6), r.bottom}, f12, on || hot ? T.text : Mix(T.muted, T.text, .5f)); if (e.folder()) Chevron(r.right - 10, r.top + 14, on ? T.text : T.faint);
            auto z = r; z.top = std::max(z.top, top); if (z.bottom > z.top) { bool dir = e.folder(); wstring name = e.name; Add(z, H_ACT, 6000 + k * 500 + i % 500, [q, p, dir, name] { if (dir) Navigate(q); else { Navigate(p); C().want = name; } }, [q, dir] { if (dir) NewTab(q, false); }); if (dir && !Special(q)) g_dropAt.push_back({z, q}); } }
        rt->PopAxisAlignedClip(); if (mx > 0) { float th = std::max(26.f, vh * vh / all_); Fill(R(x + CW - 6, top + at / mx * (vh - th - 6) + 3, 3, th), T.faint, 1.5f, .5f); } Fill(R(x + CW - 1, top + 6, 1, vh - 12), T.line); x += CW;
    }
    rt->PopAxisAlignedClip(); return x;
}
static void DrawFiles(D2D1_RECT_F c, float h) {
    OpenStrip(h); Tab& t = C(); Card(c); bool home = t.path.empty() && !t.searching(), tiles = Tiles(t), map = Map(t), bin = Bin(t), cols3 = View(t) == 3, narrow = c.right - c.left < 440; float y = c.top;
    if (g_other) {      // each half says which folder it is
        FolderArt(t.path, R(c.left + 16, y + 11, 20, 18), 1, false); wstring n = t.gallery ? L"Gallery" : t.dups ? L"Duplicates in " + Nice(t.path) : t.searching() ? L"Search" : Nice(t.path); float nw = std::min(TextW(n, f13b), (c.right - c.left) * .6f); Text(n, R(c.left + 44, y + 5, nw + 2, 30), f13b, g_mainPane ? T.text : T.muted);
        if (t.path.size() > 3 && !Special(t.path)) Text(Parent(t.path), {c.left + 56 + nw, y + 5, c.right - 14, y + 35}, f11, T.faint); y += 34;
    }
    if (P.tools && !home && !t.dups) { y += DrawActions(c, y); if (!t.searching() || t.gallery) { Fill(R(c.left + 12, y, c.right - c.left - 24, 1), T.line); y += 1; } }
    if (t.dups) {
        uint64_t win = 0; int sets = 0; for (size_t i = 0; i < t.items.size(); i++) { if (i && t.items[i].group == t.items[i - 1].group) win += t.items[i].size; else sets++; }
        wstring s = t.loading ? (t.dupStep ? F(L"Comparing files\x2026 %d%%", (int)t.dupN) : F(L"Looking through the folder\x2026 %d files so far", (int)t.dupN)) : sets ? Bytes((double)win) + F(L" to free up, in %d %s of copies", sets, sets == 1 ? L"set" : L"sets") : L"";
        const wchar_t* l = L"Select the extra copies"; float bw = TextW(l, f12) + 24; bool can = !t.loading && sets; Text(s, {c.left + 20, y + 10, c.right - (can ? bw + 30 : 16), y + 40}, f13, T.text);
        if (t.loading && t.dupStep) { Fill(R(c.left + 20, y + 42, c.right - c.left - 40, 3), T.line, 1.5f); Fill(R(c.left + 20, y + 42, std::max(3.f, (c.right - c.left - 40) * Ease(L"dupbar", t.dupN / 100.f, 8)), 3), T.acc, 1.5f); }
        if (can) Btn(c.right - bw - 12, y + 25, l, [] { Tab& t = C(); SelNone(); for (size_t i = 1; i < t.items.size(); i++) t.sel[i] = t.items[i].group == t.items[i - 1].group; Toast(L"The oldest of each is left out. Delete moves the rest to the Recycle Bin."); Redraw(); });
        y += 48;
    } else if (t.gallery) {
        wstring n = t.loading && t.items.empty() ? L"Looking for your photos\x2026" : F(L"%llu photos and videos", std::max<uint64_t>(t.total, t.items.size())); Text(n, {c.left + 20, y + 10, c.right - 130, y + 40}, f13, T.text); Seg(c.right - 12, y + 25, {L"S", L"M", L"L"}, P.tile, L"tile", [](int i) { P.tile = i; SavePrefs(); Reveal(C().focus); Redraw(); }); y += 48;
    } else if (t.searching()) {       // what kind, and where
        float x = c.left + 12; const wchar_t* here = t.path.empty() ? nullptr : L"This folder"; float sw = 0;
        if (here) sw = Seg(c.right - 12, y + 24, {here, L"Whole PC"}, t.scope, L"scope", [](int i) { C().scope = i; P.scope = i; SavePrefs(); RunSearch(C()); });
        for (int i = 0; i < 8; i++) { float bw = TextW(KINDS[i].name, f12) + 22; if (x + bw > c.right - sw - 24) break; auto r = R(x, y + 10, bw, 28); bool on = i == t.kind; float a = Ease(F(L"kind%d", i), on ? 1.f : 0.f); Fill(r, T.hi, 14, .6f + .4f * Ease(F(L"kindh%d", i), In(r) ? 1.f : 0.f)); if (a > 0) Fill(r, T.acc, 14, a); Text(KINDS[i].name, r, f12, on ? T.onAcc : T.text, 1); Add(r, H_ACT, 10 + i, [i] { Tab& t = C(); t.kind = i; RunSearch(t); }); x += bw + 6; }
        y += 46;
    }
    D2D1_RECT_F whole = c; if (cols3) { c.left = DrawColumns(c, y); if (c.left > whole.left) narrow = true; }
    Columns cols = Cut(c.right - c.left, (t.searching() && !t.gallery) || home || bin); if (cols3) cols.date = cols.type = cols.made = 0;
    if (!home && !t.gallery && !(tiles && P.tools && !t.dups && !bin)) {
        struct { const wchar_t* n; float x, w; int s; } hs[] = {{L"Name", NameX(), 0, SORT_NAME}, {t.searching() ? L"Folder" : bin ? L"Came from" : L"", cols.where, 0, -1}, {bin ? L"Deleted" : L"Changed", cols.date, 120, SORT_DATE}, {L"Created", cols.made, 120, SORT_MADE}, {L"Type", cols.type, 120, SORT_TYPE}, {L"Size", cols.size, 90, SORT_SIZE}};
        if (tiles) { hs[3].x = 0; hs[2].x = 130; hs[4].x = 230; hs[5].x = 310; hs[0].x = 20; }
        if (map) { for (auto& k : hs) k.x = 0; Text(L"Bigger box, bigger file. Open a folder to look inside.", R(c.left + 18, y + 8, c.right - c.left - 36, 24), f11, T.muted); }
        else if (P.checks && !tiles) { bool every = t.count() && t.count() == (int)t.items.size(); auto q = R(c.left + 18, y + 12, 16, 16); Tick(q, Ease(L"tickall", every ? 1.f : 0.f)); Add(R(c.left + 10, y + 4, 30, 30), H_ACT, 29, [every] { std::fill(C().sel.begin(), C().sel.end(), every ? 0 : 1); Redraw(); }); }
        Add(R(c.left, y, c.right - c.left, HEAD), H_HEAD, 0);
        for (auto& k : hs) { if (!k.x || !*k.n) continue; float tw = TextW(k.n, f11); if (k.x + tw + 24 > c.right - c.left - (tiles && !narrow ? 120 : 0)) continue; bool on = k.s == (int)SortOf(t); auto r = R(c.left + k.x - 8, y + 8, tw + 30, 24); if (k.s >= 0) if (float a = Ease(wstring(L"hd") + k.n, In(r) ? 1.f : 0.f); a > 0) Fill(r, T.hi, 7, a); Text(k.n, R(c.left + k.x, y + 8, tw + 4, 24), f11, on ? T.text : T.muted); if (on) { float ax = c.left + k.x + tw + 10, ay = y + 20, d = 1.5f * Ease(L"sortup", DescOf(t) ? 1.f : -1.f, 18); Line({ax - 3, ay - d}, {ax, ay + d}, T.text, 1.3f); Line({ax, ay + d}, {ax + 3, ay - d}, T.text, 1.3f); } int s = k.s; if (s >= 0) Add(r, H_ACT, 30 + s, [s] { SetSort(s); }); }
        if (!tiles && !map && !cols3) { struct { float x; int id; } es[] = {{cols.date, 1}, {cols.made, 4}, {cols.type, 2}, {cols.size, 3}}; for (auto& e : es) if (e.x) { auto z = R(c.left + e.x - 17, y + 4, 9, HEAD - 8); bool hot = In(z) || g_headDrag == e.id; Fill(R(z.left + 4, z.top + 6, 1, 18), hot ? T.acc : T.line); Add(z, H_HEAD, e.id); } }      // drag these to make columns wider
        if (tiles && !narrow) { float sr = c.right - 12; Seg(sr, y + 20, {L"S", L"M", L"L"}, P.tile, L"tile", [](int i) { P.tile = i; SavePrefs(); Reveal(C().focus); Redraw(); }); }
        y += HEAD; Fill(R(c.left + 12, y, c.right - c.left - 24, 1), T.line);
    }
    g_list = {c.left, y + 1, c.right, c.bottom - 4}; t.to = std::clamp(t.to, 0.f, MaxScroll());
    if (t.scroll != t.to) { t.scroll = P.anim ? t.scroll + (t.to - t.scroll) * (1 - std::exp(-24 * g_dt)) : t.to; if (std::abs(t.scroll - t.to) < .5f) t.scroll = t.to; else g_anim = true; }
    Add(g_list, H_LIST); if (CanWriteHere()) g_dropAt.insert(g_dropAt.begin(), {g_list, t.path});
    double now = Clock(); float page = Ease(L"page", 1, 13), in = home ? (1 - page) * 14 : 0; rt->PushAxisAlignedClip(g_list, D2D1_ANTIALIAS_MODE_ALIASED);
    if (home) { Fade f(.15f + .85f * page); DrawHome(g_list, t.scroll - in); }
    int n = (int)t.items.size(), first = 0, last = n; float lh = g_list.bottom - g_list.top;
    float top = ContentTop();
    if (map) MapOut(t, ListW(), lh); else if (home) { int k = Cols(); first = std::max(0, int((t.scroll - top) / CellH())) * k; last = P.homeRecent ? std::min(n, std::max(0, int((t.scroll + lh - top) / CellH() + 1)) * k) : 0; if (t.scroll + lh < top) last = 0; }
    else if (tiles && !Grouped(t)) { int k = Cols(); first = std::max(0, int((t.scroll - 6) / CellH()) * k); last = std::min(n, int((t.scroll + lh) / CellH() + 1) * k); }
    else { Place(t); float rh = tiles ? CellH() : ROW; first = int(std::upper_bound(t.tops.begin(), t.tops.begin() + n, t.scroll - rh) - t.tops.begin()); last = int(std::lower_bound(t.tops.begin(), t.tops.begin() + n, t.scroll + lh) - t.tops.begin());
        for (auto& [gy, name] : t.heads) { float ay = g_list.top + gy - t.scroll; if (ay < g_list.top - GROUP || ay > g_list.bottom) continue; float tw = TextW(name, f13b); Text(name, R(g_list.left + 20, ay + 8, tw + 4, GROUP - 10), f13b, T.acc); Fill(R(g_list.left + 34 + tw, ay + GROUP / 2 + 3, std::max(0.f, ListW() - tw - 56), 1), T.line); } }
    // Things move to their new place instead of jumping: after sorting, deleting, resizing or switching the view. New ones fade in, and a freshly opened folder arrives row by row.
    bool placed = g_field != F_RENAME || !g_mainPane, move = Moving() && !map && !home; int across = tiles ? Cols() : 1; double age = now - t.came; if (move && age < 480) g_anim = true; if (t.flow.size() > 3000) std::erase_if(t.flow, [](auto& f) { return g_frame - f.second.drawn > 120; }); if (!t.born.empty()) { std::erase_if(t.born, [&](auto& b) { return now - b.second > 400; }); g_anim = true; }
    for (int i = first; i < last; i++) {
        auto r = Spot(i); if (map && r.right - r.left < 3) continue; const Ent& e = t.items[i]; float ox = g_list.left, oy = g_list.top - t.scroll + in; auto z = D2D1_RECT_F{r.left + ox, r.top + oy, r.right + ox, r.bottom + oy}; if (g_mainPane && i == g_renaming) placed = true;
        float a = 1, dx = 0, dy = 0, grow = 1;
        if (move) {
            auto& f = t.flow[e.path()]; if (g_frame - f.drawn > 2 || !f.drawn) f.x = r.left, f.y = r.top; f.drawn = g_frame;
            if (f.x != r.left || f.y != r.top) { float far_ = 5 * (tiles ? CellH() : ROW); f.y = std::clamp(f.y, r.top - far_, r.top + far_); f.x = std::clamp(f.x, r.left - 420, r.left + 420); float q = 1 - std::exp(-17 * g_dt); f.x += (r.left - f.x) * q; f.y += (r.top - f.y) * q; if (std::abs(f.x - r.left) < .4f && std::abs(f.y - r.top) < .4f) f.x = r.left, f.y = r.top; else g_anim = true; }
            dx = f.x - r.left; dy = f.y - r.top;
            if (age < 480) { int k = std::min(i - first, 40 * across); float d = float(tiles ? (k / across + k % across) * 16 : k * 9), u = std::clamp(float((age - d) / 200), 0.f, 1.f), o = 1 - (1 - u) * (1 - u) * (1 - u); a *= o; if (t.dir) dx += t.dir * (1 - o) * 22; else dy += (1 - o) * 12; }
            if (!t.born.empty()) if (auto b = t.born.find(e.path()); b != t.born.end()) { float u = std::clamp(float((now - b->second) / 320), 0.f, 1.f), o = 1 - (1 - u) * (1 - u) * (1 - u); a *= o; grow = .9f + .1f * o; }
        }
        auto v = D2D1_RECT_F{z.left + dx, z.top + dy, z.right + dx, z.bottom + dy};
        g_lockAt = {}; if (a > .01f) { Fade f(a); Zoom g({(v.left + v.right) / 2, (v.top + v.bottom) / 2}, grow); if (map) DrawBox(i, v); else if (home) DrawRecent(i, v); else if (tiles) DrawTile(i, v); else DrawRow(i, v, cols, t.searching() || bin); }
        if (!tiles && !map && !home) z.left += 8, z.right -= 8; if (home) z.right -= 10, z.bottom -= 10; auto full = z; z.top = std::max(z.top, g_list.top); z.bottom = std::min(z.bottom, g_list.bottom); if (z.bottom > z.top) { Add(z, H_ROW, i, {}, [i] { Open(i, true); }); if (e.folder() && !bin && !InZip(e.path())) g_dropAt.push_back({z, e.path()});
            if (auto q = g_lockAt; q.right > q.left) { q.top = std::max(q.top, g_list.top); q.bottom = std::min(q.bottom, g_list.bottom); if (q.bottom > q.top) Add(q, H_ACT, LOCKS + i, [p = e.path()] { g_unlocked = GetTickCount64(); Lock({p}, false); }, [i] { Open(i, true); }); }
            if (P.checks && !map && !home) { auto q = tiles ? R(full.left + 6, full.top + 6, 30, 30) : D2D1_RECT_F{z.left, z.top, z.left + 34, z.bottom}; q.top = std::max(q.top, g_list.top); q.bottom = std::min(q.bottom, g_list.bottom); if (q.bottom > q.top) Add(q, H_ACT, 7000 + i, [i] { Tab& t = C(); if (i < (int)t.sel.size()) { t.sel[i] ^= 1; t.focus = t.anchor = i; Redraw(); } }); } }
    }
    if (map && n && !t.largest) Text(g_evSizes ? L"Nothing here takes up any space." : L"The size map needs Everything running, with folder sizes on (see Settings > Search).", R(g_list.left + 20, g_list.top + lh * .4f, ListW() - 40, 26), f13, T.muted, 1);
    if (!placed && g_mainPane) ShowWindow(g_edit, SW_HIDE);
    if (t.searching() && t.more && !t.loading && t.scroll + lh * 2 > ContentH()) RunSearch(t, true);
    if (!n && !home) {
        bool wait = t.loading && GetTickCount64() - t.asked > 140; wstring s = !t.error.empty() ? t.error : t.dups ? (t.loading ? L"" : L"No duplicates in here. Every file is one of a kind.") : wait ? (t.gallery || t.searching() ? L"Searching\x2026" : L"Reading\x2026") : t.loading ? L"" : t.gallery ? L"No photos or videos in your folders yet." : t.searching() ? L"Nothing found." : bin ? !t.filter.empty() && !t.all.empty() ? L"Nothing in the Recycle Bin matches that." : L"The Recycle Bin is empty." : L"This folder is empty.";
        float my = g_list.top + lh * .36f, mx = (g_list.left + g_list.right) / 2; if (!s.empty()) { Fade f(wait ? 1 : page); if (t.error.empty() && !wait && !t.searching()) { if (bin) Text(L"\xE74D", R(mx - 40, my - 84, 80, 70), fIconBig, T.faint, 1); else FolderPic(R(mx - 44, my - 92, 88, 76), FolderColour(t.path), .55f, false); } if (wait) { float turn = float(std::fmod(now, 900) / 900) * 6.2832f; g_anim = true; for (int q = 0; q < 8; q++) { float an = turn - q * .42f; rt->FillEllipse({{mx + 15 * std::sin(an), my - 36 - 15 * std::cos(an)}, 2.6f, 2.6f}, B(T.acc, 1 - q * .12f)); } } Text(s, R(g_list.left + 20, my, g_list.right - g_list.left - 40, 26), f13, T.muted, 1); }
        if (t.searching() && !t.gallery && !t.dups && !t.loading && !t.scope && !t.path.empty()) { const wchar_t* l = L"Search the whole PC"; float bw = TextW(l, f12) + 24; Btn((g_list.left + g_list.right - bw) / 2, my + 48, l, [] { C().scope = 1; RunSearch(C()); }); }
    }
    if (g_band && g_mainPane) { float ox = g_list.left, oy = g_list.top - t.scroll; D2D1_RECT_F b{std::min(g_from.x + ox, g_mouse.x), std::min(g_from.y + oy, g_mouse.y), std::max(g_from.x + ox, g_mouse.x), std::max(g_from.y + oy, g_mouse.y)}; Fill(b, T.acc, 4, .16f); Edge(b, T.acc, 4, .8f); }
    rt->PopAxisAlignedClip();
    if (float mx = MaxScroll(); mx > 0) { float th = std::max(36.f, lh * lh / ContentH()), ty = g_list.top + t.scroll / mx * (lh - th - 6) + 3; auto r = R(g_list.right - 7, ty, 4, th), z = R(g_list.right - 12, ty, 12, th); float wide = Ease(L"thumb", In(z) || g_thumb ? 1.f : 0.f); r.left -= 2 * wide; Fill(r, wide > .3f ? T.muted : T.faint, 2 + wide, .75f); Add(z, H_BLOCK, 1); }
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
    else if (Bin(t)) { uint64_t b = 0; for (auto& e : t.items) if (e.size != UNKNOWN) b += e.size; s = Count(t.items.size()) + (t.items.empty() ? L"" : L"  \x00B7  " + Bytes((double)b)) + (t.filter.empty() ? L"" : F(L"  \x00B7  of %d", (int)t.all.size())); }
    else if (!t.path.empty()) { s = Count(t.items.size()); for (auto& d : g_drives) if (!_wcsnicmp(d.root.c_str(), t.path.c_str(), 2) && d.total) s += L"  \x00B7  " + Bytes((double)d.free) + L" free"; }
    if (t.gallery) s = k ? s : L"";
    Text(s, R(PAD + SIDE + 16, y, w - SIDE - 40, 30), f12, T.faint);
    float on = Ease(L"opbar", g_opPart >= 0 && GetTickCount64() - g_opAt < 4000 ? 1.f : 0.f, 12); static int last; if (g_opPart >= 0) last = g_opPart; if (on > .01f) {       // what's being copied right now
        Fade f(on); static const wchar_t* v[] = {L"Copying", L"Moving", L"Deleting", L"Renaming", L"Working", L"Working"}; float part = Ease(L"oppart", last / 1000.f, 8); wstring l = wstring(v[std::clamp(g_opKind, 0, 5)]) + F(L"  %.0f%%", part * 100); float lw = TextW(l, f12) + 46; auto r = R(w - PAD - (ShowPreview(w) ? PREVIEW + 8 : 0) - lw, y + 1 + (1 - on) * 8, lw, 26); Fill(r, T.panel, 13, T.panelAlpha); Ring({r.left + 15, r.top + 13}, 7, 2.4f, part, T.acc, T.line); Text(l, {r.left + 30, r.top, r.right, r.bottom}, f12, T.text); }
}

// ---------- drawing: preview ----------
static const Ent* Looked() { Tab& t = C(); if (int i = OnlyOne(); i >= 0) return &t.items[i]; return nullptr; }
static void NeedDetail(const Ent& e) { wstring p = e.path() + std::to_wstring(e.time); if (g_detailFor != p) { g_detailFor = p; g_detail.reset(); DetailAsync(e); } }
static Detail* DetailOf(const Ent& e) { return g_detail && g_detail->path == e.path() ? g_detail.get() : nullptr; }
static wstring KindIn(const Ent& e) { wstring x = Ext(e.name); return e.folder() ? L"Folders" : x == L".exe" || x == L".lnk" ? L"Programs" : KindName(x); }
static void SelectKind(const wstring& k) { Tab& t = C(); SelNone(); for (size_t i = 0; i < t.items.size() && i < t.sel.size(); i++) if (KindIn(t.items[i]) == k) { if (!t.count()) t.focus = t.anchor = (int)i; t.sel[i] = 1; } Redraw(); }
static void DrawPreview(float w, float h) {
    auto c = R(w - PAD - PREVIEW, TOP, PREVIEW, h - TOP - PAD); Card(c); const Ent* e = Looked(); float x = c.left + 16, iw = PREVIEW - 32, y = c.top + 16; Add(c, H_SIDE, 1);
    if (!e) {
        Tab& t = C(); int k = t.count(); if (k > 1) {
            int s = 0; for (size_t i = 0; i < t.items.size() && s < 3; i++) if (t.sel[i]) { D2D1_MATRIX_3X2_F o; rt->GetTransform(&o); D2D1_POINT_2F m{c.left + PREVIEW / 2, y + 90}; rt->SetTransform(D2D1::Matrix3x2F::Rotation((s - 1) * 9.f, m) * D2D1::Matrix3x2F::Translation((s - 1) * 26.f, std::abs(s - 1) * 5.f)); ItemIcon(t.items[i], R(m.x - 52, m.y - 62, 104, 124), true, 1); rt->SetTransform(o); s++; }
            Text(F(L"%d selected", k), R(x, y + 196, iw, 24), f15, T.text, 1); return;
        }
        auto& m = t.sum; if (m.stamp != t.stamp) {
            m.stamp = t.stamp; m.dirs = m.files = 0; m.bytes = 0; m.all = true; std::map<wstring, std::pair<uint64_t, UINT32>> k; for (auto& i : t.items) { (i.folder() ? m.dirs : m.files)++; if (i.size == UNKNOWN) { m.all = false; continue; } m.bytes += i.size; wstring x = Ext(i.name); auto& q = k[KindIn(i)]; q.first += i.size; q.second = i.folder() ? 0xFFFFFFFF : x == L".exe" || x == L".lnk" ? 0x64A0FF : KindColour(x); }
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
                for (size_t i = 0; i < n && y + 22 < c.bottom - 60; i++) { const wchar_t* kn = m.kinds[i].second.first; auto z = R(x - 6, y - 1, iw + 12, 22); if (In(z)) { Fill(z, T.hi, 6); g_tip = {L"Click to select these", {z.left, z.bottom + 14}}; } Add(z, H_ACT, 90 + (int)i, [kn] { SelectKind(kn); }); rt->FillEllipse({{x + 5, y + 10}, 4.5f, 4.5f}, B(col(i))); Text(m.kinds[i].second.first, R(x + 18, y, iw - 100, 20), f12, T.muted); Text(Bytes((double)m.kinds[i].first), R(x + iw - 90, y, 90, 20), f12, T.text, 2); y += 22; }
                y += 10;
            }
        }
        if (t.gallery) { Badge(R(x + iw / 2 - 44, y + 40, 88, 88), L"", 0xFF9F0A); { Zoom z({x + iw / 2, y + 84}, 2.6f); Text(L"\xE8B9", R(x + iw / 2 - 20, y + 64, 40, 40), fIcon, 0xFFFFFF, 1); } y += 160; Text(L"Gallery", R(x, y, iw, 24), f15, T.text, 1); Text(L"Pictures, Videos, Desktop, Downloads and Documents, newest first.", R(x + 10, y + 34, iw - 20, 60), fWrap, T.muted); y += 84; }
        Text(L"Select a file to see it here. Press Space for a bigger look.", R(x, y, iw, 60), fWrap, T.muted); return;
    }
    NeedDetail(*e); Detail* d = DetailOf(*e); auto box = R(x, y, iw, 180); bool text = d && !d->text.empty();
    if (text) { box = R(x, y, iw, std::max(180.f, c.bottom - y - (Lockable(*e) ? 238 : 210))); Fill(box, T.light ? Mix(T.panel, T.text, .04f) : Mix(T.panel, 0, .35f), 9); rt->PushAxisAlignedClip({box.left, box.top + 8, box.right, box.bottom - 8}, D2D1_ANTIALIAS_MODE_ALIASED); CodeView(d->path + std::to_wstring(e->time), d->text, Ext(e->name), {box.left + 12, box.top + 10, box.right - 10, box.bottom - 8}, 0, 0, 160); rt->PopAxisAlignedClip(); }
    else if (e->folder()) FolderArt(e->path(), {box.left + 46, box.top + 10, box.right - 46, box.bottom - 10}, 1, true, Peek(*e));
    else if (auto p = PdfPic(*e, 0, 1000)) { Fill(box, T.hi, 9, .5f); DrawPicture(p, {box.left + 8, box.top + 8, box.right - 8, box.bottom - 8}, 1, 3, true); }
    else if (auto p = Thumb(*e, int(iw * g_ui / 96 * 1.2f))) DrawPicture(p, box, 1, 9, true);
    else ItemIcon(*e, R(c.left + PREVIEW / 2 - 66, y + 18, 132, 144), true, 1);
    Add(box, H_ACT, 60, ShowQuick);
    y = box.bottom + 16; Text(e->name, R(x, y, iw, 22), f15, T.text); y += 32; Fill(R(x, y - 4, iw, 1), T.line); y += 6;
    auto fact = [&](const wchar_t* k, const wstring& v) { if (v.empty() || y > c.bottom - 26) return; Text(k, R(x, y, 70, 20), f12, T.muted); Text(v, R(x + 74, y, iw - 74, 20), f12, T.text); y += 24; };
    fact(L"Type", TypeName(*e)); if (e->size != UNKNOWN) fact(L"Size", Bytes((double)e->size)); if (d) fact(e->folder() || Ext(e->name) == L".zip" ? L"Inside" : d->extra.find(L':') != wstring::npos ? L"Length" : L"Pixels", d->extra); if (int n = Ext(e->name) == L".pdf" ? PdfPages(e->path()) : 0) fact(L"Pages", std::to_wstring(n)); fact(L"Changed", When(e->time, true)); if (C().searching() || C().path.empty()) fact(L"Folder", e->dir);
    if (Lockable(*e) && y + 26 < c.bottom - (y + 66 < c.bottom ? 48 : 0)) { wstring p = e->path(); bool on = ReadOnly(*e); Text(L"Read-only", R(x, y + 2, 100, 24), f12, T.muted); Switch(x + iw, y + 14, on, (L"ro" + p).c_str(), [p, on] { Lock({p}, !on); }); y += 28; }
    if (y + 40 < c.bottom) { float bw = (iw - 8) / 2, by = c.bottom - 48; struct { const wchar_t *g, *l; std::function<void()> f; } bs[] = {{L"\xE8E5", L"Open", [] { OpenPicked(); }}, {L"\xE8C8", L"Copy path", [] { auto p = Picked(); if (!p.empty()) { CopyText(p[0]); Toast(L"Path copied."); } }}}; for (int i = 0; i < 2; i++) { auto b = R(x + i * (bw + 8), by, bw, 32); bool h = In(b); if (!i) Shine(b, Mix(T.acc, 0xFFFFFF, h ? .28f : .16f), T.acc, 9); else Fill(b, T.hi, 9, h ? 1.f : .7f); float tw = TextW(bs[i].l, f12) + 22, tx = b.left + (bw - tw) / 2; UINT32 tc = i ? T.text : T.onAcc; Text(bs[i].g, R(tx, by, 18, 32), fIcon, tc); Text(bs[i].l, R(tx + 22, by, tw, 32), f12, tc); Add(b, H_ACT, 61 + i, bs[i].f); } }
}
static float g_qTo, g_qScroll, g_qMax; static wstring g_qFor; static bool g_playing; static int g_qPage, g_qPages; static std::shared_ptr<const Pixels> g_qShown; static std::shared_ptr<Movie> g_moving; static wstring g_movingFor;
static void QuickPage(int by) { int to = std::clamp(g_qPage + by, 0, std::max(0, g_qPages - 1)); if (to != g_qPage) { g_qPage = to; Redraw(); } }
static wstring Length(double s) { int t = std::max(0, (int)s); return t >= 3600 ? F(L"%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60) : F(L"%d:%02d", t / 60, t % 60); }
static void DrawMedia(const Ent& e, float w, float h, float a) {
    MediaPlay(e.path()); if (!g_playing) { g_playing = true; SetTimer(g_wnd, 9, 250, nullptr); } auto m = MediaNow(); float by = h - 108, bw = std::min(w - 160, 720.f), bx = (w - bw) / 2; D2D1_RECT_F screen{50, 50, w - 50, by - 16};
    if (m.video) MediaPlace(screen); else { MediaPlace(screen); float s = std::min({300.f, w * .5f, by - 120}); auto box = R((w - s) / 2, (by - s) / 2 + 14, s, s); auto p = Thumb(e, 1600); if (p) DrawPicture(p, box, a, 14, true); else ItemIcon(e, box, true, a); if (m.failed) Text(L"Windows can't play this one. Enter opens it in its own app.", R(60, box.bottom + 14, w - 120, 24), f13, T.muted, 1); }
    if (m.failed) return; Add(R(bx - 60, by - 6, bw + 190, 52), H_BLOCK, 5);
    auto pb = R(bx - 54, by + 2, 38, 38); rt->FillEllipse({{pb.left + 19, pb.top + 19}, 19, 19}, B(T.acc, In(pb) ? 1 : .88f)); Text(m.paused ? L"\xE768" : L"\xE769", pb, fIcon, T.onAcc, 1); Add(pb, H_ACT, 71, MediaToggle);
    auto track = R(bx, by + 18, bw, 6); float part = m.length > 0 ? float(m.at / m.length) : 0; Fill(track, T.line, 3); Fill({track.left, track.top, track.left + bw * part, track.bottom}, T.acc, 3); rt->FillEllipse({{track.left + bw * part, by + 21}, 7, 7}, B(0xFFFFFF)); double len = m.length; Add(R(bx - 4, by + 4, bw + 8, 34), H_ACT, 72, [bx, bw, len] { MediaSeek(len * std::clamp((g_mouse.x - bx) / bw, 0.f, 1.f)); });
    Text(Length(m.at), R(bx, by + 28, 80, 20), f11, T.muted); Text(Length(m.length), R(bx + bw - 80, by + 28, 80, 20), f11, T.muted, 2); float vx = bx + bw + 46; if (vx + 70 < w) { Text(m.volume > 0 ? L"\xE767" : L"\xE74F", R(vx - 26, by + 2, 22, 38), fIcon, T.muted, 1); Fill(R(vx, by + 19, 60, 4), T.line, 2); Fill(R(vx, by + 19, 60 * m.volume, 4), T.text, 2); Add(R(vx - 4, by + 4, 68, 34), H_ACT, 73, [vx] { MediaVolume((g_mouse.x - vx) / 60); }); }
}
static void ShowQuick() {      // from where the file is on screen
    Tab& t = C(); int i = OnlyOne(); if (i < 0) return; g_quick = true; g_quickFrom = {}; if (!Map(t) && i < (int)t.items.size()) { auto r = Spot(i); bool tl = Tiles(t) || Home(t); g_quickFrom = {g_list.left + r.left + (tl ? 8 : IconX()), g_list.top + r.top - t.scroll + (tl ? 8 : 4), 0, 0}; g_quickFrom.right = tl ? g_list.left + r.right - 8 : g_quickFrom.left + ROW - 8; g_quickFrom.bottom = tl ? g_list.top + r.bottom - t.scroll - 42 : g_quickFrom.top + ROW - 8; } Restart(L"quick", 0); Redraw();
}
static bool Gif(const Ent& e) {       // true once a GIF that moves is ready to play
    wstring id = e.path() + std::to_wstring(e.time); if (g_movingFor != id) { g_movingFor = id; g_moving.reset(); if (e.size < 60u << 20 && !(e.attr & (FILE_ATTRIBUTE_OFFLINE | 0x400000))) std::thread([p = e.path(), id] { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); auto m = LoadMoving(p); CoUninitialize(); OnUi([m, id] { if (g_movingFor == id && g_quick) { g_moving = m; Redraw(); } }); }).detach(); }
    return g_moving && g_moving->frames.size() > 1 && g_moving->all > 0;
}
static void DrawQuick(float w, float h) {
    const Ent* e = Looked(); if (!e) { g_quick = false; return; }
    if (g_qFor != e->path()) { g_qFor = e->path(); g_qTo = g_qScroll = 0; g_qPage = 0; g_qShown.reset(); } g_qPages = 0; bool vid = false, media = P.play && !e->folder() && MediaKind(Ext(e->name), vid); if (!media && g_playing) { MediaStop(); g_playing = false; KillTimer(g_wnd, 9); } g_qMax = 0;
    float a = Ease(L"quick", g_quick ? 1.f : 0.f, 15); Fill(R(0, 0, w, h), T.light ? 0xFFFFFF : 0x000000, 0, .86f * a); if (g_quick) Add(R(0, 0, w, h), H_ACT, 70, [] { g_quick = false; Redraw(); }); Fade shown(std::min(1.f, a * 1.6f));
    NeedDetail(*e); Detail* d = DetailOf(*e); float g = 1 - a; D2D1_RECT_F box{50, 54, w - 50, h - 66}; if (g > 0 && !media) { auto f = g_quickFrom.right > g_quickFrom.left ? g_quickFrom : D2D1_RECT_F{w / 2 - 60, h / 2 - 60, w / 2 + 60, h / 2 + 60}; box = {box.left + (f.left - box.left) * g, box.top + (f.top - box.top) * g, box.right + (f.right - box.right) * g, box.bottom + (f.bottom - box.bottom) * g}; }
    if (d && !d->text.empty()) { box.left = std::max(box.left, w / 2 - 460); box.right = std::min(box.right, w / 2 + 460); Fill(box, T.panel, 12); rt->PushAxisAlignedClip({box.left, box.top + 12, box.right, box.bottom - 12}, D2D1_ANTIALIAS_MODE_ALIASED); if (g_qScroll != g_qTo) { g_qScroll += (g_qTo - g_qScroll) * (P.anim ? 1 - std::exp(-22 * g_dt) : 1); if (std::abs(g_qScroll - g_qTo) < .4f) g_qScroll = g_qTo; else g_anim = true; }
        float th = CodeView(d->path + std::to_wstring(e->time), d->text, Ext(e->name), {box.left + 22, box.top + 14, box.right - 18, box.bottom - 12}, g_qScroll, 1, 3000), see = box.bottom - box.top - 26; g_qMax = std::max(0.f, th - see); g_qTo = std::min(g_qTo, g_qMax); rt->PopAxisAlignedClip(); if (g_qMax > 0) { float bh = std::max(30.f, see * see / th); Fill(R(box.right - 9, box.top + 12 + g_qScroll / g_qMax * (see - bh), 4, bh), T.faint, 2, .7f); } }
    else if (media) DrawMedia(*e, w, h, a);
    else if (e->folder()) { float mx = (box.left + box.right) / 2, my = (box.top + box.bottom) / 2, fs = .2f + .8f * a; FolderArt(e->path(), R(mx - 150 * fs, my - 130 * fs, 300 * fs, 250 * fs), a, true, Peek(*e)); }
    else if (Ext(e->name) == L".pdf" && (PdfPic(*e, g_qPage, 1800) || g_qShown)) { if (auto p = PdfPic(*e, g_qPage, 1800)) g_qShown = p; g_qPages = PdfPages(e->path()); DrawPicture(g_qShown, box, a, 4, true); if (g_qPage + 1 < g_qPages) PdfPic(*e, g_qPage + 1, 1800); }
    else if (Ext(e->name) == L".gif" && Gif(*e)) { auto& v = *g_moving; int at = int(GetTickCount64() % v.all), i = 0; while (i + 1 < (int)v.ms.size() && at >= v.ms[i]) at -= v.ms[i++]; DrawPicture(v.frames[i], box, a, 8, true); SetTimer(g_wnd, 16, std::max(10, v.ms[i] - at), nullptr); }
    else { auto p = Thumb(*e, 1600); if (!p) p = Thumb(*e, int((PREVIEW - 32) * g_ui / 96 * 1.2f)); if (p) DrawPicture(p, box, a, 8, true); else { float mx = (box.left + box.right) / 2, my = (box.top + box.bottom) / 2, fs = .2f + .8f * a; ItemIcon(*e, R(mx - 110 * fs, my - 130 * fs, 220 * fs, 250 * fs), true, a); } }
    wstring info = e->name; if (e->size != UNKNOWN) info += L"   " + Bytes((double)e->size); if (d && !d->extra.empty()) info += L"   " + d->extra; if (g_qPages > 1) info += F(L"   page %d of %d", g_qPage + 1, g_qPages); Text(info, R(60, h - 52, w - 120, 30), f13, T.text, 1); Text(g_qPages > 1 ? L"Scroll for the next page, arrows for the next file, Space to close" : g_qMax > 0 ? L"Scroll to read, arrows for the next one, Space to close" : L"Arrows for the next one, Space to close", R(60, 16, w - 120, 24), f12, T.muted, 1);
}

// ---------- drawing: things on top ----------
static void DrawMenu(float w, float h) {
    float mw = 190, mh = 12; for (auto& e : g_menu) { mw = std::max(mw, TextW(e.label, f12) + (*e.keys ? TextW(e.keys, f11) + 40 : 0) + 64); mh += e.colour ? 40 : e.label.empty() ? 9 : 32; if (e.colour) mw = std::max(mw, 248.f); } float rh = 32; if (mh > h - 12) { int n = 0; for (auto& e : g_menu) n += !e.colour && !e.label.empty(); rh = std::max(20.f, 32 - (mh - h + 12) / std::max(1, n)); mh -= (32 - rh) * n; }
    float x = std::clamp(g_menuAt.x, 6.f, std::max(6.f, w - mw - 6)), y = g_menuAt.y + mh > h - 6 ? std::max(6.f, g_menuAt.y - mh) : g_menuAt.y, a = Ease(L"menu", 1, 20); auto m = R(x, y, mw, mh); Zoom zoom({std::clamp(g_menuAt.x, x, x + mw), g_menuAt.y > y + 4 ? y + mh : y}, .9f + .1f * a); Fade shown(a); int nth = 0;
    for (int i = 4; i > 0; i--) Fill({m.left - i * 2, m.top - i, m.right + i * 2, m.bottom + i * 3}, 0x000000, 12 + i * 2, .07f * a); Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .04f), 11, a); Edge(m, T.line, 11, a); Add(m, H_BLOCK);
    float cy = m.top + 6; int i = 0;
    for (auto& e : g_menu) {
        if (e.colour) {
            static const int cs[] = {-1, 0xFF453A, 0xFF9F0A, 0xF5C93C, 0x30D158, 0x30B0C7, 0x0A84FF, 0x8E63F2, 0xFF5C93, 0x8E8E93}; auto f = e.colour; float sx = x + 14;
            for (int k : cs) { D2D1_POINT_2F o{sx + 10, cy + 20}; bool h = In(R(sx - 1, cy + 6, 22, 28)); if (k < 0) { rt->DrawEllipse({o, 8, 8}, B(h ? T.text : T.muted, a), 1.4f); Line({o.x - 5, o.y + 5}, {o.x + 5, o.y - 5}, h ? T.text : T.muted, 1.4f); } else rt->FillEllipse({o, h ? 9.5f : 8.f, h ? 9.5f : 8.f}, B(k, a)); if (k == e.now && k >= 0) rt->DrawEllipse({o, 11, 11}, B(T.text, a), 1.5f); Add(R(sx - 1, cy + 6, 22, 28), H_ACT, 200 + int(sx), [f, k] { g_menu.clear(); f(k); Redraw(); }); sx += 22.4f; }
            cy += 40; i++; continue;
        }
        if (e.label.empty()) { Fill(R(x + 12, cy + 4, mw - 24, 1), T.line, 0, a); cy += 9; i++; continue; }
        float late = std::clamp(a * 1.9f - .035f * nth++, 0.f, 1.f); Fade f2(late); auto r = R(x + 6, cy, mw - 12, rh); if (In(r) && g_menuPick != i) g_menuPick = e.on ? i : -1; bool on = e.on && i == g_menuPick; if (on) { static float py; static int was = -1; if (was < 0 || a < .3f) Restart(L"menuy", cy); was = i; py = Ease(L"menuy", cy, 34); Fill(R(r.left, py, r.right - r.left, rh), T.acc, 7, a); } UINT32 c = !e.on ? T.faint : on ? T.onAcc : T.text;
        Text(e.glyph, R(r.left + 10, cy, 20, rh), fIcon, on ? c : e.on ? T.muted : T.faint); Text(e.label, {r.left + 38, cy, r.right - 6, cy + rh}, f12, c); if (*e.keys) Text(e.keys, R(r.right - 112, cy, 100, rh), f11, on ? T.onAcc : T.faint, 2);
        if (e.on) { auto f = e.act; Add(r, H_ACT, 100 + i, [f] { g_menu.clear(); f(); Redraw(); }); } cy += rh; i++;
    }
}
static void DrawAsk(float w, float h) {
    float a = Ease(L"ask", 1, 18); Fill(R(0, 0, w, h), 0, 0, .5f * a); Add(R(0, 0, w, h), H_BLOCK); float mw = 420, th = WrapH(g_ask->title, mw - 48, f15), bh = WrapH(g_ask->text, mw - 48), mh = 24 + 24 + 10 + bh + 22 + 34 + 20; (void)th; auto m = R((w - mw) / 2, (h - mh) / 2, mw, mh); Zoom zoom({w / 2, h / 2}, .92f + .08f * a); Fade shown(a);
    Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .03f), 14, a); Edge(m, T.line, 14, a); Text(g_ask->title, R(m.left + 24, m.top + 22, mw - 48, 26), f15, T.text); Text(g_ask->text, R(m.left + 24, m.top + 56, mw - 48, bh + 4), fWrap, T.muted);
    float yw = TextW(g_ask->yes, f13b) + 32; auto y = R(m.right - 20 - yw, m.bottom - 52, yw, 34), n = R(y.left - 96, m.bottom - 52, 88, 34); Fill(y, g_ask->danger ? (T.light ? 0xC9342B : 0xFF453A) : T.acc, 9, In(y) ? .85f : 1.f); Text(g_ask->yes, y, f13b, g_ask->danger ? 0xFFFFFF : T.onAcc, 1); Fill(n, T.hi, 9, In(n) ? 1.f : .7f); Text(g_ask->noText, n, f13b, T.text, 1);
    Add(n, H_ACT, 80, [] { auto f = std::move(g_ask->no); g_ask.reset(); if (f) f(); Redraw(); }); Add(y, H_ACT, 81, [] { auto f = std::move(g_ask->act); g_ask.reset(); f(); Redraw(); });
}
static void DrawBatch(float w, float h) {
    float a = Ease(L"ask", 1, 18); Fill(R(0, 0, w, h), 0, 0, .5f * a); Add(R(0, 0, w, h), H_BLOCK); g_batch->pattern = g_field == F_BATCH ? EditText() : g_batch->pattern; auto n = BatchNames(g_batch->paths, g_batch->pattern); int show = std::min<int>(5, (int)n.size());
    float mw = 520, mh = 182 + show * 26.f + (n.size() > 5 ? 22 : 0) + 64; auto m = R((w - mw) / 2, (h - mh) / 2, mw, mh); Zoom zoom({w / 2, h / 2}, .92f + .08f * a); Fade shown(a); Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .03f), 16, a); Edge(m, T.line, 16, a); float x = m.left + 24, y = m.top + 20;
    Text(F(L"Rename %d items", (int)n.size()), R(x, y, 400, 28), f15, T.text); y += 34; Text(L"# becomes a number (## gives 01, 02), * becomes the old name.", R(x, y, mw - 48, 20), f12, T.muted); y += 30;
    auto f = R(x, y, mw - 48, 36); Fill(f, T.light ? Mix(T.panel, T.text, .05f) : Mix(T.panel, 0, .35f), 9); Edge(f, T.acc, 9, 1, 1.5f); if (g_field == F_BATCH) PlaceEdit({f.left + 12, f.top, f.right - 12, f.bottom}, T.light ? Mix(T.panel, T.text, .05f) : Mix(T.panel, 0, .35f)); y += 52;
    for (int i = 0; i < show; i++) { float half = (mw - 48) / 2 - 16; Text(Leaf(g_batch->paths[i]), R(x, y, half, 24), f12, T.muted); Chevron(x + half + 14, y + 12, T.faint); Text(n[i], R(x + half + 32, y, half, 24), f12, T.text); y += 26; } if (n.size() > 5) { Text(F(L"and %d more", (int)n.size() - 5), R(x, y, 200, 20), f11, T.faint); }
    auto ok = R(m.right - 24 - 96, m.bottom - 54, 96, 34), no = R(ok.left - 96, ok.top, 88, 34); Shine(ok, Mix(T.acc, 0xFFFFFF, In(ok) ? .28f : .16f), T.acc, 9); Text(L"Rename", ok, f13b, T.onAcc, 1); Fill(no, T.hi, 9, In(no) ? 1.f : .7f); Text(L"Cancel", no, f13b, T.text, 1); Add(no, H_ACT, 82, [] { CloseField(false); g_batch.reset(); Redraw(); }); Add(ok, H_ACT, 83, RunBatch);
}
static void DrawJump(float w, float h) {
    auto& j = *g_jump; float a = Ease(L"ask", 1, 20), mw = std::min(620.f, w - 40), n = (float)j.shown.size(), mh = Ease(L"jumph", 62 + n * 42 + (n ? 10 : 44), 24); Fill(R(0, 0, w, h), 0, 0, .45f * a); Add(R(0, 0, w, h), H_ACT, 92, [] { CloseField(false); g_jump.reset(); Redraw(); });
    auto m = R((w - mw) / 2, std::max(20.f, h * .16f) - (1 - a) * 12, mw, mh); for (int i = 5; i > 0; i--) Fill({m.left - i * 3, m.top - i, m.right + i * 3, m.bottom + i * 4}, 0, 18 + i * 3, .06f * a); UINT32 bg = Mix(T.panel, T.text, T.light ? 0.f : .03f); Fill(m, bg, 16, a); Edge(m, Mix(T.line, T.acc, .35f), 16, a); Add(m, H_BLOCK);
    Text(L"\xE721", R(m.left + 18, m.top + 6, 22, 48), fIcon, T.acc); auto f = R(m.left + 48, m.top + 6, mw - 70, 48); if (g_field == F_JUMP) PlaceEdit(f, bg); if (g_field == F_JUMP && EditText().empty()) { Text(g_ev == EV_READY ? L"Go to a folder, find a file or run a command" : L"Go to a folder or run a command", R(m.left + 120, m.top + 6, mw - 140, 48), f13, T.faint, 2); } Fill(R(m.left + 14, m.top + 55, mw - 28, 1), T.line, 0, a); float y = m.top + 62;
    if (j.shown.empty()) Text(L"Nothing matches.", R(m.left + 20, y, mw - 40, 34), f13, T.muted);
    for (int i = 0; i < (int)j.shown.size(); i++) {
        if (y + 20 > m.bottom) break; auto& x = j.shown[i]; auto r = R(m.left + 8, y, mw - 16, 40); static D2D1_POINT_2F was; if (In(r) && (was.x != g_mouse.x || was.y != g_mouse.y)) { j.pick = i; was = g_mouse; } bool on = i == j.pick; if (on) { float py = Ease(L"jumpy", y, 30); if (a < .3f) Restart(L"jumpy", y); Fill(R(r.left, py, r.right - r.left, 40), T.sel, 10, a); }
        if (!x.folder.empty()) FolderArt(x.folder, R(r.left + 11, r.top + 9, 25, 22), a, false); else if (!x.glyph) FilePic(R(r.left + 12, r.top + 6, 23, 28), Ext(x.name), a); else { Fill(R(r.left + 11, r.top + 8, 24, 24), x.colour, 7, a * .9f); Text(x.glyph, R(r.left + 11, r.top + 8, 24, 24), fIcon, Contrast(0xFFFFFF, x.colour) > 2 ? 0xFFFFFF : 0x1C1C1E, 1); }
        float nw = std::min(TextW(x.name, f13) + 4, (mw - 70) * .62f); Text(x.name, R(r.left + 46, r.top, nw, 40), f13, T.text); Text(x.hint, {r.left + 56 + nw, r.top, r.right - 14, r.bottom}, f11, on ? Mix(T.sel, T.text, .7f) : T.faint, 2); Add(r, H_ACT, 300 + i, [i] { JumpGo(i); }); y += 42;
    }
}
static void DrawSugg(float w, float h) {
    if (g_field != F_PATH || g_sugg.empty()) return; float a = Ease(L"sugg", 1, 20), n = (float)g_sugg.size(), mh = Ease(L"suggh", 34 + n * 32, 24); auto m = R(g_pathBar.left, g_pathBar.bottom + 6, std::max(320.f, g_pathBar.right - g_pathBar.left), mh); Fade f(a); if (m.right > w - 8) m.left -= m.right - w + 8, m.right = w - 8;
    for (int i = 4; i > 0; i--) Fill({m.left - i * 2, m.top - i, m.right + i * 2, m.bottom + i * 3}, 0, 12 + i * 2, .07f); Fill(m, Mix(T.panel, T.text, T.light ? 0.f : .04f), 12); Edge(m, T.line, 12); Add(m, H_ACT, 499, [] {}); Text(g_suggHead, R(m.left + 14, m.top + 5, 300, 22), f11, T.faint); Text(L"Tab fills it in", {m.left, m.top + 5, m.right - 14, m.top + 27}, f11, T.faint, 2); float y = m.top + 28;
    for (int i = 0; i < (int)g_sugg.size() && y + 20 < m.bottom; i++, y += 32) { auto r = R(m.left + 6, y, m.right - m.left - 12, 30); bool on = i == g_suggPick, hot = In(r); if (on || hot) Fill(r, on ? T.sel : T.hi, 8); FolderArt(g_sugg[i].second, R(r.left + 10, y + 7, 18, 16), 1, false); float nw = std::min(TextW(g_sugg[i].first, f12) + 6, (m.right - m.left) * .6f); Text(g_sugg[i].first, R(r.left + 38, y, nw, 30), f12, T.text); Text(Parent(g_sugg[i].second), {r.left + 46 + nw, y, r.right - 10, y + 30}, f11, T.faint, 2); Add(r, H_ACT, 480 + i, [i] { PathPick(i, true); }); }
    (void)h;
}
static void DrawTip(float w, float h) { if (g_tip.first.empty()) return; float tw = TextW(g_tip.first, f12) + 22; auto r = R(std::clamp(g_tip.second.x, 4.f, std::max(4.f, w - tw - 4)), std::clamp(g_tip.second.y - 14, 4.f, h - 32), tw, 28); Fill(r, Mix(T.hi, T.text, .1f), 8); Edge(r, T.line, 8); Text(g_tip.first, r, f12, T.text, 1); }
static void DrawToast(float w, float h) {
    static wstring last; static bool bad; if (!g_toast.empty()) { last = g_toast; bad = g_toastBad; }
    float up = Ease(L"toast", g_toast.empty() ? 0.f : 1.f, 14); if (up < .1f) return;
    float bw = g_toastAct && !g_toast.empty() ? TextW(g_toastAct, f13b) + 24 : 0, tw = std::min(TextW(last, f12) + 30, w - 2 * PAD - bw) + bw, x = (w - tw) / 2; auto r = R(x, h - FOOT - 50 + (1 - up) * 30, tw, 36); Zoom zoom({w / 2, r.bottom}, .9f + .1f * up);
    for (int i = 3; i > 0; i--) Fill({r.left - i * 2, r.top - i, r.right + i * 2, r.bottom + i * 2}, 0, 12 + i * 2, .07f * up); Fill(r, Mix(T.hi, T.text, .08f), 11, up); Text(last, {r.left + 15, r.top, r.right - bw - 8, r.bottom}, f12, Mix(T.hi, bad ? T.hot : T.text, up));
    if (bw) { auto b = R(r.right - bw - 4, r.top + 4, bw, 28); if (In(b)) Fill(b, T.hi, 8); Text(g_toastAct, b, f13b, T.acc, 1); Add(b, H_ACT, 90, [] { auto f = g_toastDo; g_toast.clear(); if (f) f(); Redraw(); }); }
}
static void Paint() {
    if (!BeginFrame()) return;
    RECT c; GetClientRect(g_wnd, &c); float w = c.right * 96 / g_ui, h = c.bottom * 96 / g_ui; auto real = g_mouse; g_alpha = 1; g_lid = 0; bool closing = !g_quick && Looked() && Ease(L"quick", g_quick ? 1.f : 0.f, 15) > .02f, over = !g_menu.empty() || g_ask || g_quick || g_batch || g_jump; SIDE = Ease(L"sidew", P.side ? 204.f : 56.f, 18); ROW = P.density == 0 ? 28.f : P.density == 2 ? 44.f : 35.f; g_tip.first.clear(); if (over) g_mouse = {-9, -9};
    g_dropAt.clear(); Backdrop(w, h); Add(R(0, 0, w, CAP), H_CAPTION);
    DrawTitle(w);
    if (g_settings) { if (g_field != F_NONE) CloseField(false); DrawSettings(w, h, CAP); }
    else { DrawTools(w); DrawSide(h); DrawPanes(w, h); DrawStatus(w, h); if (ShowPreview(w)) DrawPreview(w, h); }
    if (over) { g_mouse = real; if (!g_quick || g_ask || g_batch || g_jump || !g_menu.empty()) g_zones.clear(); }
    if (!g_quick && g_playing) { MediaStop(); g_playing = false; KillTimer(g_wnd, 9); }
    if (!g_settings) DrawSugg(w, h); if (g_quick && !g_settings) { g_zones.clear(); DrawQuick(w, h); } else if (closing && !g_settings && !g_playing) DrawQuick(w, h); if (!g_menu.empty()) DrawMenu(w, h); if (g_batch) DrawBatch(w, h); if (g_jump) DrawJump(w, h); if (g_ask) DrawAsk(w, h); if (!over) DrawTip(w, h); DrawToast(w, h);
    EndFrame();
}

// ---------- input ----------
static Zone Under() { for (size_t i = g_zones.size(); i--;) if (In(g_zones[i].r) && !(g_zones[i].id == H_ROW && g_zones[i].arg >= (int)C().items.size())) return g_zones[i]; return {{}, H_NONE, 0, {}, {}}; }
static int g_press = -1; static bool g_late; static D2D1_POINT_2F g_pressAt; static float g_thumbOff; static ULONGLONG g_typed; static wstring g_type;
static void Band() {
    Tab& t = C(); float x = g_mouse.x - g_list.left, y = g_mouse.y - g_list.top + t.scroll; D2D1_RECT_F b{std::min(g_from.x, x), std::min(g_from.y, y), std::max(g_from.x, x), std::max(g_from.y, y)};
    for (int i = 0; i < (int)t.items.size(); i++) { auto r = Spot(i); bool in = r.left < b.right && r.right > b.left && r.top < b.bottom && r.bottom > b.top; t.sel[i] = in || (g_bandHad.size() == t.items.size() && g_bandHad[i]); if (in) t.focus = i; }
    if (g_mouse.y < g_list.top) t.to = std::max(0.f, t.to - 14), g_anim = true; if (g_mouse.y > g_list.bottom) t.to = std::min(MaxScroll(), t.to + 14); Redraw();
}
static void Down(WPARAM keys, bool dbl) {
    Zone z = Under(); if (z.id == H_HEAD && z.arg) { g_headDrag = z.arg; g_headRight = z.r.left + 17 - (z.arg == 1 ? 0 : 0); SetCapture(g_wnd); DWORD& v = z.arg == 1 ? P.wDate : z.arg == 2 ? P.wType : z.arg == 3 ? P.wSize : P.wMade; g_headRight = z.r.left + 17 + v; if (dbl) { v = z.arg == 3 ? 108 : z.arg == 2 ? 130 : 128; g_headDrag = 0; ViewChanged(); } return; } bool ctrl = keys & MK_CONTROL, shift = keys & MK_SHIFT; Tab& t = C();
    if (!g_menu.empty()) { if (z.id == H_NONE) { g_menu.clear(); Redraw(); } else if (z.act) z.act(); return; }
    if (g_field == F_BATCH || g_jump) { if (z.act) z.act(); return; }
    if (z.id == H_SPLIT) { g_splitDrag = true; SetCapture(g_wnd); return; }
    if (g_field == F_PATH && z.id == H_ACT && z.arg >= 480 && z.arg < 500) { if (z.act) z.act(); return; }
    if (g_field != F_NONE && !(z.id == H_ACT && ((g_field == F_SEARCH && (z.arg == 2 || (z.arg >= 10 && z.arg < 40))) ))) { CloseField(g_field == F_RENAME); z = Under(); }
    if (z.id == H_ROW) {
        if (GetTickCount64() - g_unlocked < GetDoubleClickTime()) return;      // the second half of a double click on a lock that is gone by now
        if (dbl && !ctrl && !shift && !P.oneClick) { Open(z.arg); return; }
        g_press = z.arg; g_pressAt = g_mouse; g_late = false; SetCapture(g_wnd);
        if (shift) SelRange(t.anchor, z.arg); else if (ctrl) { t.sel[z.arg] ^= 1; t.focus = t.anchor = z.arg; } else if (t.sel[z.arg]) { g_late = t.count() > 1; t.focus = z.arg; } else SelOne(z.arg);
        Redraw(); return;
    }
    if (z.id == H_LIST) { if (dbl && !ctrl && P.blankUp && !t.searching() && !t.path.empty()) { GoUp(); return; } if (!ctrl) SelNone(); if (!(t.path.empty() && !t.searching())) { g_band = true; g_bandHad = t.sel; g_from = {g_mouse.x - g_list.left, g_mouse.y - g_list.top + t.scroll}; SetCapture(g_wnd); } Redraw(); return; }
    if (z.id == H_BLOCK && z.arg == 1) { g_thumb = true; g_thumbOff = g_mouse.y - z.r.top; SetCapture(g_wnd); return; }
    if (z.act) z.act();
}
static void Moved(WPARAM keys) {
    Tab& t = C();
    if (g_thumb) { float lh = g_list.bottom - g_list.top, th = std::max(36.f, lh * lh / ContentH()); t.to = t.scroll = std::clamp((g_mouse.y - g_thumbOff - g_list.top - 3) / (lh - th - 6), 0.f, 1.f) * MaxScroll(); Redraw(); return; }
    if (g_band) { Band(); return; } if (g_headDrag) { DWORD& v = g_headDrag == 1 ? P.wDate : g_headDrag == 2 ? P.wType : g_headDrag == 3 ? P.wSize : P.wMade; v = (DWORD)std::clamp(g_headRight - g_mouse.x, 70.f, 400.f); Redraw(); return; }
    if (g_splitDrag) { P.share = (DWORD)std::clamp(std::lround((g_mouse.x - g_panes.left) / std::max(1.f, g_panes.right - g_panes.left) * 100), 25l, 75l); Redraw(); return; }
    if (g_tabDrag >= 0 && keys & MK_LBUTTON) { for (auto& z : g_zones) if (z.id == H_TAB && z.arg != g_tabDrag && g_mouse.x > z.r.left && g_mouse.x < z.r.right && (z.arg > g_tabDrag ? g_mouse.x > (z.r.left + z.r.right) / 2 : g_mouse.x < (z.r.left + z.r.right) / 2)) { std::swap(g_tabs[g_tabDrag], g_tabs[z.arg]); g_at = g_tabDrag = z.arg; Redraw(); break; } return; }
    if (g_press >= 0 && keys & MK_LBUTTON && (std::abs(g_mouse.x - g_pressAt.x) > 5 || std::abs(g_mouse.y - g_pressAt.y) > 5)) { g_press = -1; ReleaseCapture(); auto p = Picked(); if (!p.empty()) DragOut(p); g_mouse = {-1, -1}; Redraw(); return; }
    if (Map(t)) Redraw();
    static Hit li; static int la; static D2D1_RECT_F lr; Zone z = Under(); if (z.id != li || z.arg != la || memcmp(&z.r, &lr, sizeof lr)) { li = z.id; la = z.arg; lr = z.r; Redraw(); }
}
static void Up() { g_tabDrag = -1; if (g_headDrag) { g_headDrag = 0; SavePrefs(); } if (g_splitDrag) { g_splitDrag = false; SavePrefs(); } int hit = g_press; if (g_press >= 0 && g_late) SelOne(g_press); g_press = -1; g_late = false; g_thumb = false; if (g_band) g_band = false; ReleaseCapture(); if (hit >= 0 && hit < (int)C().items.size() && (P.oneClick || (View(C()) == 3 && C().items[hit].folder())) && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0) Open(hit); Redraw(); }
static void MoveFocus(int d, bool shift) { Tab& t = C(); int n = (int)t.items.size(); if (!n) return; if (Tiles(t) && Grouped(t) && t.focus >= 0 && std::abs(d) == Cols() && Cols() > 1) {      // the tile right above or below, across group titles
        Place(t); int from = t.focus, col = t.col[from], best = -1; float y = t.tops[from], row = -1; for (int i = from + (d > 0 ? 1 : -1); i >= 0 && i < n; i += d > 0 ? 1 : -1) { if (t.tops[i] == y) continue; if (row < 0) row = t.tops[i]; if (t.tops[i] != row) break; if (best < 0 || std::abs(t.col[i] - col) < std::abs(t.col[best] - col)) best = i; } if (best < 0) return; if (shift) SelRange(t.anchor < 0 ? best : t.anchor, best); else SelOne(best); Reveal(best); Redraw(); return; }
    int i = std::abs(d) > 1 << 20 ? (d > 0 ? n - 1 : 0) : t.focus < 0 ? (d > 0 ? 0 : n - 1) : std::clamp(t.focus + d, 0, n - 1); if (shift) SelRange(t.anchor < 0 ? i : t.anchor, i); else SelOne(i); Reveal(i); Redraw(); }
static bool Key(WPARAM k) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0; Tab& t = C();
    if (g_ask) { if (k == VK_ESCAPE) { auto f = std::move(g_ask->no); g_ask.reset(); if (f) f(); } else if (k == VK_RETURN && (!g_ask->danger || GetTickCount64() - g_askAt > 500)) { auto f = std::move(g_ask->act); g_ask.reset(); f(); } Redraw(); return true; }
    if (!g_menu.empty()) {
        if (k == VK_ESCAPE) g_menu.clear(); else if (k == VK_UP || k == VK_DOWN) { int n = (int)g_menu.size(), d = k == VK_UP ? -1 : 1, i = g_menuPick < 0 ? (d > 0 ? -1 : n) : g_menuPick; for (int s = 0; s < n; s++) { i = (i + d + n) % n; if (!g_menu[i].label.empty() && g_menu[i].on) break; } g_menuPick = i; g_mouse = {-1, -1}; }
        else if (k == VK_RETURN && g_menuPick >= 0) { auto f = g_menu[g_menuPick].act; g_menu.clear(); f(); } Redraw(); return true;
    }
    if (g_jump) return false;
    if (g_settings) { if (k == VK_ESCAPE) { g_settings = false; Redraw(); return true; } if (!ctrl || alt || !(k == 'K' || k == 'F' || k == 'E' || k == 'L' || k == 'T' || k == 'W' || k == VK_TAB || (k == 'N' && !shift))) return false; if (k == 'W' || k == VK_TAB) { g_settings = false; Redraw(); return true; } }      // nothing here may touch files you can't see
    if (ctrl && !alt) switch (k) {
    case 'K': if (g_jump) CloseField(false); else OpenJump(); return true; case VK_OEM_5: case 0xE2: Split(); return true;
    case 'F': case 'E': FocusSearch(); return true; case 'L': EditPath(); return true; case 'T': g_settings = false; if (shift) { if (!g_closed.empty()) { wstring p = g_closed.back(); g_closed.pop_back(); NewTab(p); } } else NewTab(P.newTab ? t.path : L""); return true; case 'B': P.side = !P.side; SavePrefs(); Redraw(); return true; case 'G': Grouping(); return true; case '3': SetView(2); return true; case 'W': CloseTab(g_at); return true; case 'N': if (shift) NewItem(true); else ToTab(t.path); return true;
    case VK_TAB: Activate((g_at + (shift ? (int)g_tabs.size() - 1 : 1)) % (int)g_tabs.size()); return true; case 'A': std::fill(t.sel.begin(), t.sel.end(), 1); Redraw(); return true;
    case 'C': if (shift) { auto p = Picked(); if (Bin(t)) { p.clear(); for (size_t i = 0; i < t.items.size(); i++) if (t.sel[i]) p.push_back(Join(t.items[i].dir, t.items[i].name)); } else if (p.empty() && !t.path.empty()) p = {t.path}; wstring s; for (auto& x : p) s += (s.empty() ? L"" : L"\r\n") + x; if (!s.empty()) { CopyText(s); Toast(L"Path copied."); } } else Copy(false); return true; case 'X': Copy(true); return true; case 'V': Paste(); return true; case 'Z': if (shift) Redo(); else Undo(); return true; case 'Y': Redo(); return true; case 'I': Invert(); return true; case '4': SetView(3); return true; case 'D': DeletePicked(false); return true;
    case 'H': P.hidden = !P.hidden; SavePrefs(); FilesChanged(); Toast(P.hidden ? L"Hidden files are showing." : L"Hidden files are hidden again."); return true; case 'P': P.preview = !P.preview; SavePrefs(); Redraw(); return true; case '1': SetView(0); return true; case '2': SetView(1); return true; case 'R': Load(t, true); return true; case VK_RETURN: OpenPicked(true); return true;
    }
    if (alt) switch (k) { case VK_LEFT: GoBack(); return true; case VK_RIGHT: GoForward(); return true; case VK_UP: GoUp(); return true; case 'D': EditPath(); return true; case VK_RETURN: Properties(Picked()); return true; }
    if (alt) return false;
    if (View(t) == 3 && !g_quick && (k == VK_LEFT || k == VK_RIGHT)) { if (k == VK_LEFT) { if (!Parent(t.path).empty()) GoUp(); } else if (int i = OnlyOne(); i >= 0 && t.items[i].folder()) Open(i); else if (t.focus < 0) MoveFocus(1, false); return true; }
    bool tiles = Tiles(t); bool grid = tiles || Home(t); int cols = grid ? Cols() : 1, page = grid ? std::max(1, int((g_list.bottom - g_list.top) / CellH())) * cols : std::max(1, int((g_list.bottom - g_list.top) / ROW) - 1);
    if (k != VK_SPACE && k >= 0x30 && k <= 0x5A) return false;
    if (g_quick && (k == VK_PRIOR || k == VK_NEXT || k == VK_HOME || k == VK_END) && (g_qPages > 1 || g_qMax > 0)) {      // read on in the file, don't jump to another one
        int d = k == VK_PRIOR ? -1 : k == VK_NEXT ? 1 : k == VK_HOME ? -100000 : 100000; if (g_qPages > 1) QuickPage(d); else { g_qTo = std::clamp(g_qTo + d * 600.f, 0.f, g_qMax); Redraw(); } return true;
    }
    switch (k) {
    case VK_UP: MoveFocus(-cols, shift); return true; case VK_DOWN: MoveFocus(t.focus < 0 ? 1 : cols, shift); return true; case VK_LEFT: if (grid || g_quick || Map(t)) MoveFocus(-1, shift); return true; case VK_RIGHT: if (grid || g_quick || Map(t)) MoveFocus(1, shift); return true;
    case VK_PRIOR: MoveFocus(-page, shift); return true; case VK_NEXT: MoveFocus(page, shift); return true; case VK_HOME: MoveFocus(-1 << 24, shift); return true; case VK_END: MoveFocus(1 << 24, shift); return true;
    case VK_RETURN: g_quick = false; OpenPicked(); return true; case VK_BACK: GoBack(); return true; case VK_DELETE: DeletePicked(shift); return true; case VK_F2: if (t.count() > 1) StartBatch(); else StartRename(OnlyOne()); return true; case VK_F4: EditPath(); return true; case VK_F6: FocusOther(); return true; case VK_F7: Across(false); return true; case VK_F8: Across(true); return true; case VK_F5: Load(t, true); DrivesAsync(); return true; case VK_F3: FocusSearch(); return true;
    case VK_F10: if (!shift) return false; [[fallthrough]];
    case VK_APPS: { D2D1_POINT_2F at{g_list.left + 60, g_list.top + 20}; if (t.focus >= 0) { auto r = Spot(t.focus); at = {g_list.left + r.left + 60, std::clamp(g_list.top + r.bottom - t.scroll, g_list.top, g_list.bottom)}; } ItemMenu(at); return true; }
    case VK_ESCAPE: if (g_quick) g_quick = false; else if (t.searching()) Navigate(t.path, false); else SelNone(); Redraw(); return true;
    case VK_SPACE: if (GetTickCount64() - g_typed < 900) return false; if (g_quick) g_quick = false; else if (Looked()) ShowQuick(); Redraw(); return true;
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
        if (g_field == F_PATH && !g_sugg.empty()) { int n = (int)g_sugg.size(); if (w == VK_DOWN || w == VK_UP) { g_suggPick = w == VK_DOWN ? (g_suggPick + 1) % n : g_suggPick <= 0 ? n - 1 : g_suggPick - 1; Redraw(); return 0; } if (w == VK_TAB) { PathPick(std::max(0, g_suggPick), false); return 0; } if (w == VK_RETURN && g_suggPick >= 0) { PathPick(g_suggPick, true); return 0; } }
        if (w == 'K' && GetKeyState(VK_CONTROL) < 0) { CloseField(false); OpenJump(); return 0; }
        if (w == VK_RETURN) { if (g_field == F_BATCH) RunBatch(); else if (g_field == F_SEARCH) { if (!C().items.empty()) { if (C().count() == 0) SelOne(0); SetFocus(g_wnd); } Redraw(); } else CloseField(true); return 0; }
        if (w == VK_ESCAPE) { if (g_field == F_SEARCH) { CloseField(false); if (Bin(C())) SetQuery(L""); else Navigate(C().path, false); } else CloseField(false); return 0; }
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

// Brings a window to the front even when Windows would only flash its taskbar button: the person just asked for it.
void ToFront(HWND h, bool stay) {
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE); HWND f = GetForegroundWindow(); if (f == h) return; SetForegroundWindow(h); if (GetForegroundWindow() == h) return;
    DWORD me = GetCurrentThreadId(), it = f ? GetWindowThreadProcessId(f, nullptr) : 0; bool joined = it && it != me && !IsHungAppWindow(f) && AttachThreadInput(me, it, TRUE);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); if (!stay) SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(h); if (joined) AttachThreadInput(me, it, FALSE);
    if (GetForegroundWindow() != h) { INPUT k[2]{}; k[0].type = k[1].type = INPUT_KEYBOARD; k[0].ki.wVk = k[1].ki.wVk = 0xE8; k[1].ki.dwFlags = KEYEVENTF_KEYUP; SendInput(2, k, sizeof *k); SetForegroundWindow(h); }      // 0xE8 is a key that means nothing to anyone
    if (GetForegroundWindow() == h) { FLASHWINFO x{sizeof x, h, FLASHW_STOP, 0, 0}; FlashWindowEx(&x); }
}
// ---------- results coming back ----------
static void Fresh(Tab& t) {        // after new items: put selection and place back
    Tab& me = C(); if (!t.want.empty() || !t.wantMany.empty()) {
        bool first = true; if (&t == &me) SelNone();
        for (int i = 0; i < (int)t.items.size(); i++) if (t.items[i].name == t.want || t.wantMany.count(t.items[i].path())) { t.sel[i] = 1; if (first) { t.focus = t.anchor = i; first = false; if (&t == &me) { Reveal(i); t.scroll = t.to; } } }
        bool ren = t.renameWanted && !first; t.want.clear(); t.wantMany.clear(); t.renameWanted = false; if (ren && &t == &me) StartRename(t.focus);
    }
}
static void Sift(const Tab& t, std::vector<Ent>& v) { wstring f = Low(t.filter); std::erase_if(v, [&](auto& e) { return Low(e.name).find(f) == wstring::npos && Low(e.dir).find(f) == wstring::npos; }); }
static void Refilter(Tab& t) { auto v = t.all; if (!t.filter.empty()) Sift(t, v); t.items = std::move(v); t.sel.assign(t.items.size(), 0); t.focus = t.anchor = -1; t.total = t.items.size(); t.scroll = t.to = 0; Largest(t); Redraw(); }
static void Arrived(Listed* p) {
    std::unique_ptr<Listed> r(p); if (r->gen == COLGEN) { g_colItems[r->path] = std::move(r->items); if (g_colItems.size() > 60) { auto keep = C().path; std::erase_if(g_colItems, [&](auto& e) { return !Low(keep).starts_with(Low(e.first)); }); } Redraw(); return; } Tab* t = nullptr; for (auto& x : g_tabs) if (x->gen == r->gen && x->path == r->path && !x->searching()) t = x.get(); if (!t) return;
    std::set<wstring> keep; for (size_t i = 0; i < t->sel.size() && i < t->items.size(); i++) if (t->sel[i]) keep.insert(t->items[i].path()); wstring foc = t->focus >= 0 && t->focus < (int)t->items.size() ? t->items[t->focus].path() : L""; bool first = !t->loaded; std::set<wstring> was; if (!first && t->items.size() < 5000) for (auto& e : t->items) was.insert(e.path());
    std::unordered_map<wstring, uint64_t> sizes; if (!first) for (auto& e : t->items) if (e.folder() && e.size != UNKNOWN) sizes[e.path()] = e.size;        // keep folder sizes until Everything answers again
    if (Bin(*t)) { t->all = r->items; if (!t->filter.empty()) Sift(*t, r->items); } t->items = std::move(r->items); t->error = r->error; t->loading = r->more; t->loaded = true; if (first) { t->came = Clock(); t->sized = t->came + 120; t->born.clear(); } else if (!was.empty() && t->items.size() < 5000) { size_t k = 0; for (auto& e : t->items) if (!was.count(e.path())) k++; if (k && k < 60) for (auto& e : t->items) if (!was.count(e.path())) t->born[e.path()] = Clock(); }
    t->more = false; t->sel.assign(t->items.size(), 0); t->focus = -1; t->total = t->items.size(); int media = 0;
    for (int i = 0; i < (int)t->items.size(); i++) { auto& e = t->items[i]; wstring id = e.path(); if (keep.count(id)) t->sel[i] = 1; if (id == foc) t->focus = t->anchor = i; if (auto s = sizes.find(id); s != sizes.end() && e.folder()) e.size = s->second; if (!e.folder() && HasThumb(e)) { wstring x = Ext(e.name); static const std::set<wstring> pv{L".jpg", L".jpeg", L".png", L".webp", L".heic", L".gif", L".bmp", L".cr2", L".cr3", L".nef", L".arw", L".dng", L".mp4", L".mov", L".mkv", L".webm", L".avi"}; media += pv.count(x); } }
    if (first) t->autoTiles = P.autoView && !Bin(*t) && media > 3 && media * 10 >= (int)t->items.size() * 6;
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
    if (r.kind == Q_SEARCH && t->searching()) { t->loading = t->busy = false; if (t->again) { t->again = false; RunSearch(*t); } bool add = r.offset > 0 && r.offset == t->items.size(); if (r.offset && !add) return; if (!add && !t->stay) t->came = Clock(), t->dir = 0, t->sized = 0; bool got = !r.items.empty(); if (!add && !t->stay) { t->scroll = t->to = 0; } t->stay = false; Merge(*t, std::move(r.items), add, r.total); t->more = got && t->items.size() < r.total; }
    else if (r.kind == Q_SIZES && !t->searching()) {
        if (t->sized < 0 || std::none_of(t->items.begin(), t->items.end(), [](auto& e) { return e.folder() && e.size != UNKNOWN; })) t->sized = std::max(t->sized, Clock());
        std::unordered_map<wstring, uint64_t> m; for (auto& e : r.items) m[e.name] = e.size; for (auto& e : t->items) if (e.folder()) if (auto i = m.find(e.name); i != m.end()) e.size = i->second; Largest(*t);
        if (P.sort == SORT_SIZE) { std::set<wstring> keep; wstring foc = t->focus >= 0 ? t->items[t->focus].path() : L""; for (size_t i = 0; i < t->items.size(); i++) if (t->sel[i]) keep.insert(t->items[i].path()); SortEnts(t->items, P.sort, P.desc); for (int i = 0; i < (int)t->items.size(); i++) { t->sel[i] = keep.count(t->items[i].path()); if (t->items[i].path() == foc) t->focus = t->anchor = i; } } t->stamp++;
    }
    Redraw();
}
static void Finished(OpDone* p) {
    std::unique_ptr<OpDone> r(p); Op& o = r->op; size_t n = r->count; bool back = !r->made.empty(); g_opPart = -1; if (!o.undo && !o.redo && n) g_redo.clear(); if (!r->ok && !r->cancelled && !n) Toast(o.kind == Op::Rename ? L"Windows couldn't rename it. It may be open in a program." : L"That didn't work.", true);
    if (back && !o.undo && !o.forever) { g_undo.push_back(o); if (o.kind == Op::Delete) { g_undo.back().src.clear(); for (auto& m : r->made) g_undo.back().src.push_back(m.first); } g_undoMade.push_back(r->made); if (g_undo.size() > 50) { g_undo.erase(g_undo.begin()); g_undoMade.erase(g_undoMade.begin()); } }
    Tab& t = C(); if (o.kind == Op::Rename) { auto keep = Picked(); std::set<wstring> had(keep.begin(), keep.end()); bool any = false; for (auto& m : r->made) any |= had.count(m.first) > 0; if (!any) r->shown.clear(); }
    for (auto& m : r->shown) if (!m.empty() && !lstrcmpiW(Parent(m).c_str(), t.path.c_str())) t.wantMany.insert(m); t.renameWanted = (o.kind == Op::NewFolder || o.kind == Op::NewFile) && n;
    wstring taken = o.kind == Op::Move && !o.name.empty() ? (o.name == L"1" ? wstring(L" One name was taken already, so it got a new one.") : L" " + o.name + L" names were taken already, so those got new ones.") : L"";
    if (n) { if (o.undo) Toast(L"Undone."); else if (o.kind == Op::Delete) Toast(Count(n) + (o.forever ? L" deleted." : L" moved to the Recycle Bin."), false, o.forever || !back ? nullptr : L"Undo", Undo); else if (o.kind == Op::Move && o.to.empty()) Toast(Count(n) + L" back where " + (n == 1 ? L"it" : L"they") + L" came from." + taken); else if (o.kind == Op::Move || o.kind == Op::Copy) Toast(Count(n) + (o.kind == Op::Move ? L" moved." : L" copied.") + taken, false, back ? L"Undo" : nullptr, Undo); }
    if (g_other) for (auto& m : r->shown) if (!m.empty() && Same(Parent(m), g_other->path)) g_other->wantMany.insert(m);
    for (auto& x : g_tabs) if (x.get() != &t && x.get() != g_other) x->loaded = x->searching() ? x->loaded : false; Load(t, true); if (g_other) Load(*g_other, true); DrivesAsync(); TreeStale();
}
void DropMade(const std::vector<wstring>& v) { if (v.empty()) return; g_undo.push_back({Op::Copy}); g_undoMade.push_back({}); for (auto& m : v) { g_undoMade.back().push_back({L"", m}); if (Same(Parent(m), C().path)) C().wantMany.insert(m); } Load(C(), true); if (g_other) Load(*g_other, true); Toast(v.size() == 1 ? L"Shortcut made." : F(L"%d shortcuts made.", (int)v.size()), false, L"Undo", Undo); }
wstring DropFolderAt(POINT s) { ScreenToClient(g_wnd, &s); g_mouse = {s.x * 96 / g_ui, s.y * 96 / g_ui}; Redraw(); if (g_settings || g_quick) return L"";
    float edge = 46; if (In(g_list)) { Tab& t = C(); if (g_mouse.y < g_list.top + edge) t.to = std::max(0.f, t.to - (g_list.top + edge - g_mouse.y) * .5f); else if (g_mouse.y > g_list.bottom - edge) t.to = std::min(MaxScroll(), t.to + (g_mouse.y - g_list.bottom + edge) * .5f); }
    static wstring over; static ULONGLONG since; static bool did; wstring to; Zone z{{}, H_NONE, 0, {}, {}}; for (size_t i = g_zones.size(); i-- && z.id == H_NONE;) if (In(g_zones[i].r)) z = g_zones[i]; for (size_t i = g_dropAt.size(); i--;) if (In(g_dropAt[i].first)) { to = g_dropAt[i].second; break; }
    wstring key = to + L"|" + std::to_wstring(z.id) + (z.id == H_TAB ? std::to_wstring(z.arg) : L""); if (key != over) over = key, since = GetTickCount64(), did = false;
    if (!did && GetTickCount64() - since > (z.id == H_TAB ? 500u : 1100u)) { did = true; if (z.id == H_TAB && z.arg != g_at) Activate(z.arg); else if (z.id == H_PANE) FocusOther(); else if (!to.empty() && !IsBin(to) && !Same(to, C().path) && (z.id == H_ROW || z.id == H_CRUMB)) Navigate(to); }      // hold still over a folder to open it
    return to; }
void DropHover(bool on) { g_dropping = on; if (on) SetTimer(g_wnd, 10, 40, nullptr); else KillTimer(g_wnd, 10); if (!on) g_mouse = {-1, -1}; Redraw(); }

// ---------- window ----------
static void ScaleUi() { static const float k[] = {.9f, 1, 1.1f, 1.25f}; g_ui = g_dpi * k[P.size]; if (rt) rt->SetDpi(g_ui, g_ui); }
void ResizeForScale() { ScaleUi(); ForgetPictures(); Redraw(); }
static bool g_again;
bool UpdateMoment() { return GetForegroundWindow() == g_wnd && !g_ask && g_menu.empty() && !g_quick && !g_batch && !g_jump && !g_settings && g_field == F_NONE && g_opPart < 0 && !g_dropping && !GetCapture(); }
void UpdateAsk() {
    Question(L"Keep Shelf up to date?", L"Once a day Shelf asks GitHub whether a newer version is out, and installs it by itself. You can change this in Settings any time.", L"Yes, keep it new", false, [] { P.update = 2; SavePrefs(); CheckForUpdate(true, false); });
    g_ask->no = [] { P.update = 0; SavePrefs(); }; g_ask->noText = L"No";
}
void UpdateRestart() { Later([] { g_again = true; DestroyWindow(g_wnd); }); }
bool UpdateHidden() { return false; }
static void KeepPlace() {
    WINDOWPLACEMENT p{sizeof p}; GetWindowPlacement(g_wnd, &p); auto& r = p.rcNormalPosition; if (r.right - r.left > 300) { P.x = r.left; P.y = r.top; P.w = r.right - r.left; P.h = r.bottom - r.top; } P.maxed = p.showCmd == SW_SHOWMAXIMIZED;
    P.split = g_other ? IndexOf(g_other) + 1 + (g_otherRight ? 0 : 1000) : 0; P.tabs = std::to_wstring(g_at); for (auto& t : g_tabs) P.tabs += L"|" + t->path; SavePrefs();
}
static int FrameY() { UINT d = (UINT)g_dpi; return GetSystemMetricsForDpi(SM_CYFRAME, d) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d); }
constexpr ULONG_PTR HANDOVER = 0x53484C46, SELECTED = 0x53484C47;      // another program opened a folder: the window that is already there takes it
static void OpenGiven(const wstring& a) { wstring p = a; if (!p.empty() && p.back() == L'"') p.pop_back(); if (p.size() > 5 && p.back() == L'\\') { wstring z = p.substr(0, p.size() - 1); if (Archive(z) && Exists(z) && !IsDir(z)) { KnowPlace(z, Leaf(z), Parent(z)); auto t = std::make_unique<Tab>(); t->path = z; g_tabs.push_back(std::move(t)); g_at = (int)g_tabs.size() - 1; return; } }
    p.erase(std::remove(p.begin(), p.end(), L'"'), p.end()); while (p.size() > 3 && p.back() == L'\\') p.pop_back(); if (p.size() == 2 && p[1] == L':') p += L'\\'; auto t = std::make_unique<Tab>(); if (IsBin(p)) t->path = BIN; else if (IsDir(p)) t->path = p; else if (Exists(p)) { t->path = Parent(p); t->want = Leaf(p); } g_tabs.push_back(std::move(t)); g_at = (int)g_tabs.size() - 1; }

// Another program wants these things selected in a folder it just opened.
static void SelectIn(const wstring& dir, const std::vector<wstring>& names, bool edit) {
    for (int i = (int)g_tabs.size(); i-- > 0;) { Tab& t = *g_tabs[i]; if (lstrcmpiW(t.path.c_str(), dir.c_str()) || t.searching()) continue; t.wantMany.clear(); for (auto& n : names) t.wantMany.insert(Join(dir, n)); t.want = names[0]; t.renameWanted = edit && names.size() == 1; if (t.loaded) Fresh(t); if (i != g_at) Activate(i); ToFront(g_wnd, false); Redraw(); return; }
}
static HWND g_handTo; static bool g_heard, g_lateEdit; static wstring g_lateDir; static std::vector<wstring> g_lateNames;
static void PassOn(const wstring& d, const std::vector<wstring>& v, bool edit) {      // what was heard goes to the window that shows the folder
    g_heard = true; if (!g_handTo) { if (g_tabs.empty()) { g_lateDir = d; g_lateNames = v; g_lateEdit = edit; } else SelectIn(d, v, edit); return; }
    wstring a = (edit ? L"1|" : L"0|") + d + L"|"; for (auto& n : v) if (a.size() < 30000) a += n + L"|"; COPYDATASTRUCT c{SELECTED, DWORD(a.size() * 2), a.data()}; DWORD_PTR r = 0; DWORD pid = 0; GetWindowThreadProcessId(g_handTo, &pid); AllowSetForegroundWindow(pid); SendMessageTimeoutW(g_handTo, WM_COPYDATA, 0, (LPARAM)&c, SMTO_ABORTIFHUNG, 2000, &r);
}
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
    case WM_ACTIVATE: if (LOWORD(w)) { SetTimer(h, 7, 30, nullptr); if (GetTickCount64() - g_evPoll > 2000) PollEv(); SetFocus(g_field == F_NONE ? h : g_edit); } else if (!g_menu.empty()) { g_menu.clear(); Redraw(); } return 0;
    case WM_SETFOCUS: Redraw(); return 0;
    case WM_PAINT: ValidateRect(h, nullptr); Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: if (rt && w != SIZE_MINIMIZED) rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l))); Redraw(); UpdateWindow(h); return 0;
    case WM_GETMINMAXINFO: { auto* i = (MINMAXINFO*)l; MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi); i->ptMinTrackSize = {std::min(LONG(680 * g_ui / 96), mi.rcWork.right - mi.rcWork.left), std::min(LONG(420 * g_ui / 96), mi.rcWork.bottom - mi.rcWork.top)}; return 0; }
    case WM_DPICHANGED: { g_dpi = LOWORD(w); ScaleUi(); ForgetPictures(); auto* r = (RECT*)l; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_MOUSEMOVE: { mouse(); g_hover_max = false; TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; TrackMouseEvent(&t); Moved(w); return 0; }
    case WM_MOUSELEAVE: if (!g_dropping) g_mouse = {-1, -1}; Redraw(); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && (HWND)w == h && (g_splitDrag || g_headDrag || Under().id == H_SPLIT || (Under().id == H_HEAD && Under().arg))) { SetCursor(LoadCursorW(nullptr, IDC_SIZEWE)); return TRUE; } break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: mouse(); UpdateWindow(h); if (Under().id == H_PANE) FocusOther(); if (g_field == F_NONE) SetFocus(h); Down(w, m == WM_LBUTTONDBLCLK); return 0;
    case WM_LBUTTONUP: mouse(); Up(); return 0;
    case WM_CAPTURECHANGED: if ((HWND)l != h) { g_headDrag = 0; g_band = g_thumb = g_splitDrag = false; g_press = g_tabDrag = -1; Redraw(); } return 0;
    case WM_MBUTTONDOWN: { mouse(); UpdateWindow(h); if (Under().id == H_PANE) FocusOther(); Zone z = Under(); if (z.alt && g_menu.empty()) z.alt(); return 0; }
    case WM_XBUTTONUP: if (g_settings) { g_settings = false; Redraw(); } else if (GET_XBUTTON_WPARAM(w) == XBUTTON1) GoBack(); else GoForward(); return TRUE;
    case WM_RBUTTONUP: {
        mouse(); UpdateWindow(h); if (g_settings || g_ask || g_quick || g_batch || g_jump) return 0; if (!g_menu.empty()) { g_menu.clear(); Redraw(); UpdateWindow(h); } if (Under().id == H_PANE) FocusOther(); CloseField(g_field == F_RENAME); Zone z = Under(); Tab& t = C(); if (z.id == H_ACT && z.arg >= LOCKS) z.id = H_ROW, z.arg -= LOCKS;
        if (z.id == H_NONE) return 0; if (z.id == H_ROW) { if (!t.sel[z.arg]) SelOne(z.arg); else t.focus = z.arg; if (w & MK_SHIFT && !Bin(t)) Later([p = Picked(), here = t.searching() || t.path.empty() ? wstring() : t.path, at = g_mouse] { NativeMenu(p, here, Screen(at), false); }); else ItemMenu(g_mouse); } else if (z.id == H_LIST) { SelNone(); ItemMenu(g_mouse); }
        else if (z.id == H_HEAD || (z.id == H_ACT && z.arg >= 30 && z.arg < 35)) ColumnMenu(g_mouse); else if (z.id == H_TAB) { int i = z.arg; ShowMenu({{L"\xE710", L"New tab", L"Ctrl+T", [] { NewTab(L""); }}, {L"\xE8C8", L"Duplicate", L"", [i] { wstring p = g_tabs[i]->path; NewTab(p); }}, {L"\xE78B", L"Move to a new window", L"", [i] { wstring p = g_tabs[i]->path; CloseTab(i); ToTab(p); }, g_tabs.size() > 1}, {L"", L"", L"", {}}, {L"\xE711", L"Close", L"Ctrl+W", [i] { CloseTab(i); }}, {L"\xE8BB", L"Close the others", L"", [i] { g_other = nullptr; for (int k = (int)g_tabs.size(); k--;) if (k != i) { if (g_tabs[k]->dups) StopDups(); g_listing[g_tabs[k]->gen & 4095] = false; g_closed.push_back(g_tabs[k]->path); g_tabs.erase(g_tabs.begin() + k); } while (g_closed.size() > 20) g_closed.erase(g_closed.begin()); g_at = 0; Activate(0); }, g_tabs.size() > 1}}, g_mouse); }
        else if (z.id == H_CRUMB) for (size_t i = g_dropAt.size(); i--;) if (In(g_dropAt[i].first)) { FolderMenu(g_dropAt[i].second, g_mouse); break; }
        Redraw(); return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); g_mouse = {p.x * 96 / g_ui, p.y * 96 / g_ui}; float d = GET_WHEEL_DELTA_WPARAM(w) / 120.f; if (g_settings) { SettingsWheel(d * 100); return 0; } if (g_ask || g_batch) return 0; if (g_jump) { int n = (int)g_jump->shown.size(); if (n) g_jump->pick = std::clamp(g_jump->pick + (d > 0 ? -1 : 1), 0, n - 1); Redraw(); return 0; } if (!g_menu.empty()) { g_menu.clear(); }
        if (g_quick) { if (g_qPages > 1) QuickPage(d > 0 ? -1 : 1); else if (g_qMax > 0) { g_qTo = std::clamp(g_qTo - d * 90, 0.f, g_qMax); Redraw(); } else MoveFocus(d > 0 ? -1 : 1, false); return 0; } bool far_ = g_other && Under().id == H_PANE; Tab& t = far_ ? *g_other : C();
        if (far_) { t.to = std::max(0.f, t.to - d * (Tiles(t) ? CELL[P.tile] * .75f : ROW * 3)); Redraw(); return 0; } if (w & MK_CONTROL) { if (Tiles(t)) { int s = std::clamp((int)P.tile + (d > 0 ? 1 : -1), 0, 2); if (d < 0 && !P.tile && !t.gallery) SetView(0); else { P.tile = s; SavePrefs(); Reveal(t.focus); } } else if (d > 0) { P.tile = 0; SetView(1); } Redraw(); return 0; }
        if (g_mouse.x < PAD + SIDE) g_sideTo = std::clamp(g_sideTo - d * 90, 0.f, g_sideMax); else if (Zone z = Under(); View(t) == 3 && g_mouse.x < g_list.left) { wstring p = t.path; int k = 0; for (auto q = g_zones.rbegin(); q != g_zones.rend(); ++q) if (q->id == H_COLUMN && In(q->r)) { k = q->arg; break; } for (int i = 0; i <= k; i++) p = Parent(p); g_colScroll[p] -= d * 90; } else t.to = std::clamp(t.to - d * (Tiles(t) ? CellH() * .9f : ROW * 3), 0.f, MaxScroll()); Redraw(); return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN: if (Key(w)) return 0; break;
    case WM_SYSCHAR: if (w == VK_RETURN || w == 'd' || w == 'D') return 0; break;
    case WM_CHAR: if (GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) < 0) Typed((wchar_t)w); return 0;
    case WM_COMMAND: if (HIWORD(w) == EN_CHANGE && !g_filling) { if (g_field == F_SEARCH) SetQuery(EditText()); else if (g_field == F_BATCH) Redraw(); else if (g_field == F_JUMP) JumpTyped(); else if (g_field == F_PATH) PathTyped(); } return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)w, RGB(T.text >> 16 & 255, T.text >> 8 & 255, T.text & 255)); SetBkColor((HDC)w, RGB(g_editBg >> 16 & 255, g_editBg >> 8 & 255, g_editBg & 255)); return (LRESULT)g_editBrush;
    case WM_COPYDATA: { EvReply r; auto* c = (COPYDATASTRUCT*)l; if (c->dwData == HANDOVER && c->cbData >= 2 && c->cbData < 70000) { static wstring p; p.assign((wchar_t*)c->lpData, c->cbData / 2); while (!p.empty() && !p.back()) p.pop_back(); PostMessageW(h, M_OPEN, 0, (LPARAM)&p); return TRUE; } if (c->dwData == SELECTED && c->cbData >= 4 && c->cbData < 70000) { wstring a((wchar_t*)c->lpData, c->cbData / 2); std::vector<wstring> v; for (size_t i = 0, j; i < a.size() && (j = a.find(L'|', i)) != a.npos; i = j + 1) v.push_back(a.substr(i, j - i)); if (v.size() > 2) SelectIn(v[1], {v.begin() + 2, v.end()}, v[0] == L"1"); return TRUE; } if (EvMessage(c, r)) { Answer(r); return TRUE; } return FALSE; }
    case WM_DEVICECHANGE: if (w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE || w == DBT_DEVNODES_CHANGED) SetTimer(h, 8, 600, nullptr); return TRUE;
    case WM_TIMER:
        if (w == 13) { KillTimer(h, 13); StopHearing(); }
        if (w == 2 && GetTickCount64() >= g_toastUntil) { KillTimer(h, 2); g_toast.clear(); Redraw(); }
        if (w == 4) { KillTimer(h, 4); if (g_field != F_RENAME && !g_band && g_press < 0 && !g_splitDrag) { if (!C().searching()) Load(C(), true); if (g_other && !g_other->searching()) Load(*g_other, true); } else SetTimer(h, 4, 600, nullptr); }
        if (w == 5) { KillTimer(h, 5); for (auto& x : g_tabs) if (x.get() == g_asking && x->searching()) { RunSearch(*x); break; } g_asking = nullptr; }
        if (w == 6) { static int n; PollEv(); if (g_ev == EV_READY || ++n > 120) { KillTimer(h, 6); n = 0; } }
        if (w == 7) { KillTimer(h, 7); Redraw(); } if (w == 11) { KillTimer(h, 11); Redraw(); }
        if (w == 8) { KillTimer(h, 8); DrivesAsync(); } if (w == 12) { KillTimer(h, 12); TreeStale(); }
        if (w == 9 || w == 10) Redraw(); if (w == 14) UpdateTimer(); if (w == 15) { KillTimer(h, 15); AskSizes(C()); if (g_other) AskSizes(*g_other); } if (w == 16) { KillTimer(h, 16); if (g_quick) Redraw(); else { g_moving.reset(); g_movingFor.clear(); } }
        return 0;
    case M_UPDATE: UpdateArrived(l); return 0;
    case M_CALL: { std::unique_ptr<std::function<void()>> f((std::function<void()>*)l); (*f)(); return 0; }
    case M_NOSHARE: Toast(L"Windows' own sharing doesn't work on this PC.", true); return 0;
    case M_LISTED: Arrived((Listed*)l); return 0;
    case M_FOUND: { std::unique_ptr<Found> f((Found*)l); for (auto& t : g_tabs) if (t->gen == f->gen && t->searching()) { Merge(*t, std::move(f->items), true, f->total); t->loading = !f->done; if (f->done) { std::set<wstring> had; wstring foc = t->focus >= 0 && t->focus < (int)t->items.size() ? t->items[t->focus].path() : L""; for (size_t i = 0; i < t->items.size(); i++) if (t->sel[i]) had.insert(t->items[i].path()); if (t->gallery) SortEnts(t->items, SORT_DATE, true, false); else SortEnts(t->items, P.sort, P.desc); t->focus = -1; for (int i = 0; i < (int)t->items.size(); i++) { wstring p = foc.empty() && had.empty() ? L"" : t->items[i].path(); t->sel[i] = !had.empty() && had.count(p); if (!foc.empty() && p == foc) t->focus = t->anchor = i; } t->stamp++; } Redraw(); } return 0; }
    case M_DUPS: { std::unique_ptr<DupFound> f((DupFound*)l); for (auto& t : g_tabs) if (t->gen == f->gen && t->dups) { t->dupStep = f->step; t->dupN = f->n; if (f->done) { t->items = std::move(f->items); t->sel.assign(t->items.size(), 0); t->focus = t->anchor = -1; t->total = t->items.size(); t->loading = false; Largest(*t); } Redraw(); } return 0; }
    case M_HASHED: { std::unique_ptr<wstring> s((wstring*)l); if (s->empty()) Toast(L"Windows couldn't read that file.", true); else { CopyText(*s); Toast(L"SHA-256 copied: " + s->substr(0, 16) + L"\x2026"); } return 0; }
    case M_MEDIA: Redraw(); return 0;
    case M_OPEN: { wstring p = *(wstring*)l; ToFront(h, false); g_settings = g_quick = false; CloseField(false); g_menu.clear(); Tab& t = C(); size_t before = g_tabs.size(); bool blank = t.path.empty() && !t.searching() && t.back.empty(); OpenGiven(p); if (g_tabs.size() > before) { int to = g_at; Tab* made = g_tabs[to].get(); wstring want = made->want, path = made->path; g_at = IndexOf(&t); if (blank) { g_tabs.pop_back(); Navigate(path); C().want = want; } else { Restart(L"tabw" + std::to_wstring((UINT_PTR)made), 30); Activate(to); } } Redraw(); return 0; }
    case M_PIXELS: PixelsArrived(l); Redraw(); return 0;
    case M_OPDONE: Finished((OpDone*)l); return 0;
    case M_DETAIL: { std::unique_ptr<Detail> d((Detail*)l); if (g_detailFor.starts_with(d->path)) { g_detail = std::move(d); Redraw(); } return 0; }
    case M_DRIVES: { std::unique_ptr<std::vector<Drive>> v((std::vector<Drive>*)l); g_drives = *v; NameDrives(g_drives); static bool once; if (!once) { once = true; TreeStale(); } Redraw(); return 0; }
    case M_TREE: { std::unique_ptr<Branch> b((Branch*)l); g_tree[b->path] = std::move(b->kids); Redraw(); return 0; }
    case M_PROGRESS: g_opPart = (int)w; g_opKind = (int)l; g_opAt = GetTickCount64(); SetTimer(h, 11, 4100, nullptr); Redraw(); return 0;
    case M_LINKS: { std::unique_ptr<std::vector<Ent>> v((std::vector<Ent>*)l); if (g_ev == EV_READY) return 0; g_recent = std::move(*v); for (auto& x : g_tabs) if (x->path.empty() && !x->searching()) Merge(*x, std::vector<Ent>(g_recent), false, g_recent.size()); Redraw(); return 0; }
    case M_SHELL: { SetTimer(h, 12, 1200, nullptr); LONG e = 0; PIDLIST_ABSOLUTE* p = nullptr; if (HANDLE k = SHChangeNotification_Lock((HANDLE)w, (DWORD)l, &p, &e)) SHChangeNotification_Unlock(k); SetTimer(h, 4, 250, nullptr); return 0; }
    case M_ZIPPED: { std::unique_ptr<Zipped> z((Zipped*)l); if (!z->out) g_zipping = false; if (!z->error.empty()) Toast(z->error, true); else { wstring p = z->path; if (!lstrcmpiW(Parent(p).c_str(), C().path.c_str())) C().wantMany.insert(p); g_undo.push_back({Op::Copy}); g_undoMade.push_back({{L"", p}}); bool out = z->out; Toast((out ? L"Unpacked to " : L"Made ") + Leaf(p) + L".", false, out ? L"Open" : L"Show", [p, out] { if (out) Navigate(p); else { Navigate(Parent(p)); C().want = Leaf(p); } }); } if (C().path == Parent(z->path)) Load(C(), true); return 0; }
    case M_PENDING: if (w == 1) { if (g_field == F_RENAME && GetFocus() != g_edit) CloseField(true); } else RunPending(); return 0;
    case WM_QUERYENDSESSION: KeepPlace(); return TRUE;
    case WM_DESTROY: MediaStop(); KeepPlace(); EndDrop(); Watch(L""); ShowWindow(h, SW_HIDE); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Windows looks for a program's DLLs in the program's own folder first, and that folder may well be Downloads, where anything can land.
// This asks for the ones in System32 only. (Visual Studio has a linker switch for it, see CMakeLists.txt.)
#ifdef __MINGW32__
struct alignas(8) LoadConfig { DWORD size; BYTE zero[74]; WORD dependentLoadFlags; BYTE rest[68]; };      // IMAGE_LOAD_CONFIG_DIRECTORY64; older MinGW headers don't name the field
static_assert(offsetof(LoadConfig, dependentLoadFlags) == 78);
extern "C" { __attribute__((used)) extern constexpr LoadConfig _load_config_used{148, {}, LOAD_LIBRARY_SEARCH_SYSTEM32, {}}; }
#endif
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int show) {
    OleInitialize(nullptr); (void)args; int n = 0; LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &n); wstring given = n > 1 ? av[1] : L"", second = n > 2 ? av[2] : L""; if (given == L"--share") { std::vector<wstring> f; for (int i = 3; i < n; i++) f.push_back(av[i]); TerminateProcess(GetCurrentProcess(), ShareRun((HWND)(UINT_PTR)_wcstoui64(second.c_str(), nullptr, 10), f)); } LocalFree(av);
    if (given == L"--selftest-wait") { Sleep(8000); return 0; }
    if (given == L"--catch") return CatchRun(); if (given == L"--update") return UpdateElevated(); bool again = given == L"--again"; if (again) given.clear(); bool own = given == L"--new"; if (own) given = second.empty() ? L"" : second;
    if (!given.empty() && !given.starts_with(L"--") && !given.starts_with(L"::") && given.find(L':') == wstring::npos && !given.starts_with(L"\\\\")) { wchar_t f[2048]; if (DWORD k = GetFullPathNameW(given.c_str(), 2048, f, nullptr); k && k < 2048 && Exists(f)) given = f; }
    if (given != L"--selftest") if (PWSTR home = nullptr; SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &home))) { SetCurrentDirectoryW(home); CoTaskMemFree(home); }      // not the folder it was started in: that can be anyone's
    if (given == L"--selftest") { g_ui = 96; ExitProcess(SelfTest(second.empty() ? L"selftest.txt" : second)); }
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) if (auto f = (int(WINAPI*)(int))(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135))) f(1);      // dark Windows menus
    LoadPrefs();
    // Another program may be waiting to select something in this folder: listen before anything else, it doesn't wait long.
    bool hearing = false; if (!given.empty() && !own) { wstring dir = given; dir.erase(std::remove(dir.begin(), dir.end(), L'"'), dir.end()); while (dir.size() > 3 && dir.back() == L'\\') dir.pop_back(); if (IsDir(dir)) hearing = HearSelection(dir, PassOn); }
    if (!given.empty() && !own && P.reuse) {      // a window is already open: hand it the folder and leave
        HWND there = nullptr; EnumWindows([](HWND w, LPARAM p) -> BOOL { wchar_t n[32]; if (GetClassNameW(w, n, 32) && !wcscmp(n, L"ShelfWindow") && IsWindowVisible(w)) { *(HWND*)p = w; return FALSE; } return TRUE; }, (LPARAM)&there);
        if (there) { DWORD pid = 0; GetWindowThreadProcessId(there, &pid); AllowSetForegroundWindow(pid); COPYDATASTRUCT c{HANDOVER, DWORD((given.size() + 1) * 2), given.data()}; DWORD_PTR r = 0; if (SendMessageTimeoutW(there, WM_COPYDATA, 0, (LPARAM)&c, SMTO_ABORTIFHUNG, 2000, &r) && r) {
            g_handTo = there; if (!hearing) return 0; MSG q; for (ULONGLONG end = GetTickCount64() + 4000; !g_heard && GetTickCount64() < end; MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT)) while (PeekMessageW(&q, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&q);
            StopHearing(); return 0;
        } }
    }
    if (!InitDrawing()) { MessageBoxW(nullptr, L"Shelf couldn't start Direct2D, the part of Windows it draws with.", APP, MB_ICONERROR); return 1; }
    for (auto& k : KNOWN) g_knownPaths.push_back(Known(*k.id));
    auto split = [](const wstring& s) { std::vector<wstring> v; size_t i = 0; while (i <= s.size()) { auto j = s.find(L'|', i); if (j == s.npos) j = s.size(); v.push_back(s.substr(i, j - i)); i = j + 1; } return v; };
    LoadColours(); for (auto& p : split(P.tree)) if (!p.empty()) g_treeOpen.insert(p);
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

        if (!given.empty()) OpenGiven(given); else if (!own && (P.start == 1 || again) && !P.tabs.empty() && (!others || again)) { auto v = split(P.tabs); for (size_t i = 1; i < v.size() && i < 40; i++) { auto t = std::make_unique<Tab>(); t->path = v[i].empty() || IsBin(v[i]) || (v[i].starts_with(L"\\\\") && !Special(v[i])) || IsDir(v[i]) ? v[i] : L""; g_tabs.push_back(std::move(t)); } g_at = std::clamp(_wtoi(v[0].c_str()), 0, std::max(0, (int)g_tabs.size() - 1)); }
    if (g_tabs.empty()) g_tabs.push_back(std::make_unique<Tab>());
    ApplyTheme(); MARGINS mg{0, 0, 1, 0}; DwmExtendFrameIntoClientArea(g_wnd, &mg); SetWindowPos(g_wnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    MendExplorer(); if (Catching()) MendCatching(); InitDrop(); DrivesAsync(); PollEv(); if (g_ev == EV_STOPPED && P.startEv && EvStart()) g_ev = EV_LOADING; if (g_ev == EV_LOADING) SetTimer(g_wnd, 6, 700, nullptr);
    if (given.empty() && P.split && !others) { size_t i = P.split % 1000 - 1; if (i < g_tabs.size() && (int)i != g_at) { g_other = g_tabs[i].get(); g_otherRight = P.split < 1000; Load(*g_other); } }
    Load(C()); ShowWindow(g_wnd, P.maxed && show != SW_SHOWMINNOACTIVE ? SW_SHOWMAXIMIZED : show); if (show != SW_SHOWMINNOACTIVE && show != SW_SHOWMINIMIZED && show != SW_HIDE) ToFront(g_wnd, false); SetFocus(g_wnd);
    if (hearing) SetTimer(g_wnd, 13, 5000, nullptr); UpdateGreet(); SetTimer(g_wnd, 14, 20000, nullptr); if (!g_lateNames.empty()) SelectIn(g_lateDir, g_lateNames, g_lateEdit);
    MSG msg; while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    UpdateFinish(); if (g_again) { wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); ShellExecuteW(nullptr, nullptr, me, L"--again", nullptr, SW_SHOWNORMAL); }
    ExitProcess(0);     // helper threads may still be reading; nothing of ours is left to finish
}
