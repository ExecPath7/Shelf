#include "app.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commoncontrols.h>
#include <wincodec.h>
#include <cwctype>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

// ---------- paths ----------
wstring Ent::path() const { return real.empty() ? Join(dir, name) : real; }
wstring Join(const wstring& d, const wstring& n) { return d.empty() ? n : d.back() == L'\\' ? d + n : d + L'\\' + n; }
wstring Leaf(const wstring& p) { if (wstring n, a; Special(p) && PlaceName(p, n, a)) return n; auto i = p.find_last_of(L'\\'); return i == p.npos || i + 1 == p.size() ? p : p.substr(i + 1); }
wstring Parent(const wstring& p) {
    if (p.size() <= 3) return L""; if (wstring n, a; Special(p)) return PlaceName(p, n, a) ? a : p.starts_with(L"\\\\") ? wstring(NETWORK) : L"";
    auto i = p.find_last_of(L'\\'); if (i == p.npos) return L"";
    if (p.starts_with(L"\\\\")) { auto s = p.find(L'\\', 2); return s == p.npos || s == i ? L"" : p.substr(0, i); }      // \\server\share has nothing above it we can list
    return i == 2 ? p.substr(0, 3) : p.substr(0, i);
}
wstring Ext(const wstring& n) { auto i = n.find_last_of(L".\\"); if (i == n.npos || n[i] != L'.' || i == 0) return L""; wstring e = n.substr(i); CharLowerBuffW(e.data(), (DWORD)e.size()); return e; }
static wstring Long(const wstring& p) { return p.size() < 240 || p.starts_with(L"\\\\?\\") ? p : p.starts_with(L"\\\\") ? L"\\\\?\\UNC" + p.substr(1) : L"\\\\?\\" + p; }
bool Exists(const wstring& p) { return !p.empty() && GetFileAttributesW(Long(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
bool IsDir(const wstring& p) { DWORD a = p.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(Long(p).c_str()); return a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_DIRECTORY; }
wstring Known(REFKNOWNFOLDERID id) { PWSTR s = nullptr; wstring r; if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &s)) && s) r = s; CoTaskMemFree(s); return r; }
static std::map<wstring, wstring> g_driveNames;     // filled when the drives arrive, used on the window's thread only
wstring Nice(const wstring& p) {
    if (p.empty()) return L"Home";
    if (p.size() <= 3) { auto it = g_driveNames.find(p); return it == g_driveNames.end() ? p.substr(0, 2) : it->second; }
    return Leaf(p);
}
static std::mutex g_typeLock; static std::unordered_map<wstring, wstring> g_types;
wstring TypeName(const Ent& e) {
    wstring k = e.folder() ? L"\\" : Ext(e.name);
    { std::lock_guard g(g_typeLock); if (auto it = g_types.find(k); it != g_types.end()) return it->second; }
    SHFILEINFOW i{}; wstring t;
    if (e.folder()) t = L"Folder";
    else if (SHGetFileInfoW((L"x" + k).c_str(), FILE_ATTRIBUTE_NORMAL, &i, sizeof i, SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES) && i.szTypeName[0]) t = i.szTypeName;
    else { t = k.empty() ? L"File" : k.substr(1) + L" file"; CharUpperBuffW(t.data(), k.empty() ? 0 : DWORD(k.size() - 1)); }
    std::lock_guard g(g_typeLock); return g_types[k] = t;
}
wstring When(uint64_t t, bool full) {
    if (!t) return L"";
    FILETIME f{DWORD(t), DWORD(t >> 32)}; SYSTEMTIME u, s, n; if (!FileTimeToSystemTime(&f, &u) || !SystemTimeToTzSpecificLocalTime(nullptr, &u, &s)) return L"";
    static const wchar_t* mo[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    GetLocalTime(&n); wstring hm = F(L"%02d:%02d", s.wHour, s.wMinute);
    if (full) return F(L"%d %s %d, ", s.wDay, mo[(s.wMonth - 1) % 12], s.wYear) + hm;
    auto days = [](SYSTEMTIME x) { x.wHour = x.wMinute = x.wSecond = x.wMilliseconds = 0; FILETIME q; SystemTimeToFileTime(&x, &q); return (uint64_t(q.dwHighDateTime) << 32 | q.dwLowDateTime) / 864000000000ull; };
    auto d = (long long)days(n) - (long long)days(s);
    if (d == 0) return L"Today, " + hm;
    if (d == 1) return L"Yesterday, " + hm;
    return s.wYear == n.wYear ? F(L"%d %s, ", s.wDay, mo[(s.wMonth - 1) % 12]) + hm : F(L"%d %s %d", s.wDay, mo[(s.wMonth - 1) % 12], s.wYear);
}
void SortEnts(std::vector<Ent>& v, int by, bool desc, bool folders) {
    std::vector<wstring> types; std::vector<unsigned> at(v.size()); for (unsigned i = 0; i < at.size(); i++) at[i] = i;
    // Windows' natural order ("file 2" before "file 10") is slow to ask for pair by pair. It can be turned into a plain key once per name instead.
    std::vector<std::pair<unsigned, unsigned>> key; std::vector<BYTE> pool;
    if (v.size() > 64) {
        key.reserve(v.size()); pool.reserve(v.size() * 48); BYTE b[2100];
        for (auto& e : v) { int n = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_SORTKEY | NORM_IGNORECASE | SORT_DIGITSASNUMBERS, e.name.c_str(), (int)std::min<size_t>(e.name.size(), 260), (LPWSTR)b, sizeof b, nullptr, nullptr, 0); if (n <= 0) { key.clear(); break; } key.push_back({(unsigned)pool.size(), (unsigned)n}); pool.insert(pool.end(), b, b + n); }
    }
    auto names = [&](unsigned x, unsigned y) { if (key.empty()) return StrCmpLogicalW(v[x].name.c_str(), v[y].name.c_str()); auto a = key[x], b = key[y]; int c = memcmp(&pool[a.first], &pool[b.first], std::min(a.second, b.second)); return c ? c : int(a.second) - int(b.second); };
    if (by == 2) for (auto& e : v) types.push_back(TypeName(e));
    std::sort(at.begin(), at.end(), [&](unsigned x, unsigned y) {
        auto &a = v[x], &b = v[y]; if (folders && a.folder() != b.folder()) return a.folder();
        int c = 0; auto num = [](uint64_t p, uint64_t q) { return p < q ? -1 : p > q; };
        if (by == 1) c = num(a.time, b.time); else if (by == 2) c = lstrcmpiW(types[x].c_str(), types[y].c_str()); else if (by == 3) c = num(a.size + 1, b.size + 1); else if (by == 4) c = num(a.made, b.made);       // unknown sizes count as nothing
        if (!c) { c = names(x, y); if (by) return c < 0 || (!c && x < y); }
        return c ? desc ? c > 0 : c < 0 : x < y;
    });
    std::vector<Ent> o; o.reserve(v.size()); for (unsigned i : at) o.push_back(std::move(v[i])); v = std::move(o);
}

// ---------- reading folders ----------
static std::mutex g_treeLock;
static uint64_t U(FILETIME f) { return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime; }
static wstring Problem(DWORD e) {
    switch (e) {
    case ERROR_ACCESS_DENIED: return L"Windows doesn't let your account open this folder.";
    case ERROR_PATH_NOT_FOUND: case ERROR_FILE_NOT_FOUND: case ERROR_INVALID_NAME: case ERROR_DIRECTORY: return L"This folder doesn't exist anymore.";
    case ERROR_NOT_READY: return L"There's nothing in this drive.";
    case ERROR_BAD_NETPATH: case ERROR_BAD_NET_NAME: case ERROR_NETWORK_UNREACHABLE: return L"This network place can't be reached.";
    }
    wchar_t b[300]; return FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, b, 300, nullptr) ? b : L"This folder can't be opened.";
}
static Ent FromFind(const WIN32_FIND_DATAW& d, const wstring& dir) {
    Ent e; e.name = d.cFileName; e.dir = dir; e.attr = d.dwFileAttributes; e.time = U(d.ftLastWriteTime); e.made = U(d.ftCreationTime); e.size = e.folder() ? UNKNOWN : uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow; return e;
}
static bool Dots(const wchar_t* n) { return n[0] == L'.' && (!n[1] || (n[1] == L'.' && !n[2])); }
static bool Shown(DWORD a, bool hidden) { return (hidden || !(a & FILE_ATTRIBUTE_HIDDEN)) && (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM); }
void ListAsync(const wstring& path, unsigned gen, bool hidden, int sort, bool desc) {
    if (Special(path)) return PlaceAsync(path, gen, hidden, sort, desc);
    std::thread([=] {
        auto* r = new Listed{gen, path}; WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileExW(Long(Join(path, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) { DWORD e = GetLastError(); if (e != ERROR_FILE_NOT_FOUND || !IsDir(path)) r->error = Problem(e); }     // an empty drive has no "." entry
        else { do if (!Dots(d.cFileName) && Shown(d.dwFileAttributes, hidden)) r->items.push_back(FromFind(d, path)); while (FindNextFileW(h, &d)); FindClose(h); }
        SortEnts(r->items, sort, desc);
        if (!PostMessageW(g_wnd, M_LISTED, 0, (LPARAM)r)) delete r;
    }).detach();
}
void ScanAsync(std::vector<wstring> roots, const wstring& text, const wstring& exts, unsigned gen) {
    g_listing[gen & 4095] = true; auto go = [gen] { return g_listing[gen & 4095].load(); };      // each search has its own switch, so other tabs and the other half keep theirs
    std::thread([=] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::vector<wstring> words; { size_t i = 0; while (i < text.size()) { auto j = text.find(L' ', i); if (j == text.npos) j = text.size(); if (j > i) words.push_back(text.substr(i, j - i)); i = j + 1; } }
        std::deque<wstring> todo(roots.begin(), roots.end()); auto* f = new Found{gen}; uint64_t n = 0; ULONGLONG last = GetTickCount64();
        auto send = [&](bool done) { f->total = n; f->done = done; if (!PostMessageW(g_wnd, M_FOUND, 0, (LPARAM)f)) delete f; f = done ? nullptr : new Found{gen}; last = GetTickCount64(); };
        while (!todo.empty() && go() && n < 5000) {
            wstring dir = std::move(todo.front()); todo.pop_front(); WIN32_FIND_DATAW d;
            HANDLE h = FindFirstFileExW(Long(Join(dir, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH); if (h == INVALID_HANDLE_VALUE) continue;
            do {
                if (Dots(d.cFileName)) continue;
                bool folder = d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
                if (folder && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) todo.push_back(Join(dir, d.cFileName));      // links could send us round in circles
                bool ok = exts == L"\\" ? folder : exts.empty() || (!folder && !Ext(d.cFileName).empty() && (exts + L";").find(Ext(d.cFileName).substr(1) + L";") != wstring::npos);
                for (auto& w : words) if (ok) ok = FindStringOrdinal(FIND_FROMSTART, d.cFileName, -1, w.c_str(), (int)w.size(), TRUE) >= 0;
                if (ok) { f->items.push_back(FromFind(d, dir)); n++; }
            } while (FindNextFileW(h, &d) && go());
            FindClose(h); if (GetTickCount64() - last > 150) send(false);
        }
        if (go()) send(true); else delete f;
    }).detach();
}
void DrivesAsync() {
    std::thread([] {
        auto* v = new std::vector<Drive>; DWORD m = GetLogicalDrives(), old; SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old);
        for (int i = 0; i < 26; i++) if (m >> i & 1) {
            Drive d; d.root = wstring(1, wchar_t(L'A' + i)) + L":\\"; d.type = GetDriveTypeW(d.root.c_str()); wchar_t n[MAX_PATH] = L""; ULARGE_INTEGER f{}, t{};
            GetVolumeInformationW(d.root.c_str(), n, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
            if (GetDiskFreeSpaceExW(d.root.c_str(), &f, &t, nullptr)) d.total = t.QuadPart, d.free = f.QuadPart;
            d.name = (n[0] ? wstring(n) : d.type == DRIVE_REMOVABLE ? L"USB drive" : d.type == DRIVE_CDROM ? L"DVD drive" : d.type == DRIVE_REMOTE ? L"Network drive" : L"Local disk") + L" (" + d.root.substr(0, 2) + L")";
            v->push_back(d);
        }
        static std::mutex one; static std::vector<Drive> had; { std::lock_guard g(one); for (auto& d : had) v->push_back(d); } auto* again = new std::vector<Drive>(*v);
        if (!PostMessageW(g_wnd, M_DRIVES, 0, (LPARAM)v)) delete v;
        OleInitialize(nullptr); auto now = Gadgets(); OleUninitialize(); bool same = true; { std::lock_guard g(one); same = now.size() == had.size(); for (size_t i = 0; same && i < now.size(); i++) same = now[i].root == had[i].root; had = now; }      // phones take Windows longer, so they follow
        if (same) { delete again; return; } std::erase_if(*again, [](auto& d) { return d.type == GADGET; }); for (auto& d : now) again->push_back(d); if (!PostMessageW(g_wnd, M_DRIVES, 0, (LPARAM)again)) delete again;
    }).detach();
}
void BranchAsync(const wstring& path, bool hidden) {
    std::thread([=] {
        auto* b = new Branch{path, {}}; std::vector<Ent> v; WIN32_FIND_DATAW d; HANDLE h = FindFirstFileExW(Long(Join(path, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) { do if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY && !Dots(d.cFileName) && Shown(d.dwFileAttributes, hidden) && v.size() < 2000) v.push_back(FromFind(d, path)); while (FindNextFileW(h, &d)); FindClose(h); }
        SortEnts(v, 0, false); for (auto& e : v) b->kids.push_back(e.path()); if (!PostMessageW(g_wnd, M_TREE, 0, (LPARAM)b)) delete b;
    }).detach();
}
void RecentLinksAsync() {
    std::thread([] {
        OleInitialize(nullptr); auto* o = new std::vector<Ent>; std::vector<std::pair<uint64_t, wstring>> l; WIN32_FIND_DATAW d; wstring dir = Known(FOLDERID_Recent); HANDLE h = dir.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW(Join(dir, L"*.lnk").c_str(), &d);
        if (h != INVALID_HANDLE_VALUE) { do l.push_back({U(d.ftLastWriteTime), Join(dir, d.cFileName)}); while (FindNextFileW(h, &d)); FindClose(h); }
        std::sort(l.rbegin(), l.rend()); std::set<wstring> had; for (auto& [t, p] : l) { if (o->size() >= 30) break; wstring to = LinkTarget(p); if (to.size() < 4 || to[1] != L':' || !had.insert(to).second) continue; WIN32_FILE_ATTRIBUTE_DATA a; if (!GetFileAttributesExW(Long(to).c_str(), GetFileExInfoStandard, &a) || a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue; Ent e; e.name = Leaf(to); e.dir = Parent(to); e.attr = a.dwFileAttributes; e.time = U(a.ftLastWriteTime); e.size = uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow; o->push_back(e); }
        if (!PostMessageW(g_wnd, M_LINKS, 0, (LPARAM)o)) delete o; OleUninitialize();
    }).detach();
}
void NameDrives(const std::vector<Drive>& v) { g_driveNames.clear(); for (auto& d : v) if (d.type != GADGET) g_driveNames[d.root] = d.name; }

static const IID ImageListId{0x46EB5926, 0x582E, 0x4017, {0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50}};
// ---------- icons and thumbnails ----------
static std::shared_ptr<Pixels> FromBitmap(HBITMAP h) {
    BITMAP b{}; if (!h || !GetObjectW(h, sizeof b, &b) || b.bmWidth <= 0 || b.bmHeight == 0 || b.bmWidth > 8192 || abs(b.bmHeight) > 8192) return nullptr;
    auto p = std::make_shared<Pixels>(); p->w = b.bmWidth; p->h = abs(b.bmHeight); p->px.resize(size_t(p->w) * p->h);
    BITMAPINFO i{{sizeof(BITMAPINFOHEADER), p->w, -p->h, 1, 32, BI_RGB}}; HDC dc = GetDC(nullptr); int got = GetDIBits(dc, h, 0, p->h, p->px.data(), &i, DIB_RGB_COLORS); ReleaseDC(nullptr, dc); if (!got) return nullptr;
    bool any = false; for (auto c : p->px) if (c >> 24) { any = true; break; }
    if (!any) for (auto& c : p->px) c |= 0xFF000000;
    else for (auto& c : p->px) { UINT a = c >> 24, r = c >> 16 & 255, g = c >> 8 & 255, bl = c & 255; if (r > a || g > a || bl > a) c = a << 24 | std::min(r, a) << 16 | std::min(g, a) << 8 | std::min(bl, a); }
    return p;
}
static std::shared_ptr<Pixels> FromIcon(HICON ic, int s) {
    if (!ic) return nullptr;
    BITMAPINFO i{{sizeof(BITMAPINFOHEADER), s, -s, 1, 32, BI_RGB}}; void *bits = nullptr; HDC dc = CreateCompatibleDC(nullptr); HBITMAP h = CreateDIBSection(dc, &i, 0, &bits, nullptr, 0);
    if (!h) { DeleteDC(dc); return nullptr; }
    auto old = SelectObject(dc, h); auto p = std::make_shared<Pixels>(); p->w = p->h = s; DrawIconEx(dc, 0, 0, ic, s, s, 0, nullptr, DI_NORMAL); GdiFlush();
    p->px.assign((uint32_t*)bits, (uint32_t*)bits + s * s); bool any = false; for (auto c : p->px) any |= c >> 24 != 0;
    if (!any) {     // an old icon without transparency of its own: work it out from the mask
        std::vector<uint32_t> a = p->px; std::fill((uint32_t*)bits, (uint32_t*)bits + s * s, 0xFFFFFF); DrawIconEx(dc, 0, 0, ic, s, s, 0, nullptr, DI_NORMAL); GdiFlush();
        for (int k = 0; k < s * s; k++) p->px[k] = (((uint32_t*)bits)[k] & 0xFFFFFF) == (a[k] & 0xFFFFFF) ? a[k] | 0xFF000000 : 0;
    } else for (auto& c : p->px) { UINT al = c >> 24; if ((c >> 16 & 255) > al || (c >> 8 & 255) > al || (c & 255) > al) c = al << 24 | (c >> 16 & 255) * al / 255 << 16 | (c >> 8 & 255) * al / 255 << 8 | (c & 255) * al / 255; }
    SelectObject(dc, old); DeleteObject(h); DeleteDC(dc); return p;
}
static std::shared_ptr<Pixels> Decode(const wstring& path, int px) {        // straight from the picture file
    ComPtr<IWICImagingFactory> w; ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> f; ComPtr<IWICBitmapScaler> s; ComPtr<IWICFormatConverter> c; UINT x = 0, y = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)w.GetAddressOf())) || FAILED(w->CreateDecoderFromFilename(Long(path).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, d.GetAddressOf())) || FAILED(d->GetFrame(0, f.GetAddressOf())) || FAILED(f->GetSize(&x, &y)) || !x || !y) return nullptr;
    float k = std::min(1.f, px / float(std::max(x, y))); x = std::max(1u, UINT(x * k)); y = std::max(1u, UINT(y * k));
    if (FAILED(w->CreateBitmapScaler(s.GetAddressOf())) || FAILED(s->Initialize(f.Get(), x, y, WICBitmapInterpolationModeFant)) || FAILED(w->CreateFormatConverter(c.GetAddressOf())) || FAILED(c->Initialize(s.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return nullptr;
    auto p = std::make_shared<Pixels>(); p->w = x; p->h = y; p->px.resize(size_t(x) * y); return SUCCEEDED(c->CopyPixels(nullptr, x * 4, UINT(p->px.size() * 4), (BYTE*)p->px.data())) ? p : nullptr;
}
static UINT Meta(IWICMetadataQueryReader* q, const wchar_t* n) { PROPVARIANT v; PropVariantInit(&v); UINT r = 0; if (q && SUCCEEDED(q->GetMetadataByName(n, &v))) r = v.vt == VT_UI1 ? v.bVal : v.vt == VT_UI2 ? v.uiVal : v.vt == VT_BOOL ? v.boolVal != 0 : 0; PropVariantClear(&v); return r; }
std::shared_ptr<Movie> LoadMoving(const wstring& path) {      // every picture of a GIF, each one complete
    ComPtr<IWICImagingFactory> w; ComPtr<IWICBitmapDecoder> d; ComPtr<IWICMetadataQueryReader> g; UINT n = 0; auto m = std::make_shared<Movie>(); m->path = path;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)w.GetAddressOf())) || FAILED(w->CreateDecoderFromFilename(Long(path).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, d.GetAddressOf())) || FAILED(d->GetFrameCount(&n)) || n < 2) return m;
    d->GetMetadataQueryReader(g.GetAddressOf()); UINT W = Meta(g.Get(), L"/logscrdesc/Width"), H = Meta(g.Get(), L"/logscrdesc/Height"); if (!W || !H || uint64_t(W) * H > 4000000) return m;
    n = std::min<UINT>(n, UINT(std::max<uint64_t>(2, (120u << 20) / (uint64_t(W) * H * 4)))); std::vector<uint32_t> all(size_t(W) * H), was, one;
    for (UINT i = 0; i < n; i++) {
        ComPtr<IWICBitmapFrameDecode> f; ComPtr<IWICFormatConverter> c; ComPtr<IWICMetadataQueryReader> q; UINT x = 0, y = 0; if (FAILED(d->GetFrame(i, f.GetAddressOf())) || FAILED(f->GetSize(&x, &y)) || !x || !y || x > 8000 || y > 8000 || FAILED(w->CreateFormatConverter(c.GetAddressOf())) || FAILED(c->Initialize(f.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) break;
        one.resize(size_t(x) * y); if (FAILED(c->CopyPixels(nullptr, x * 4, UINT(one.size() * 4), (BYTE*)one.data()))) break;
        f->GetMetadataQueryReader(q.GetAddressOf()); UINT left = Meta(q.Get(), L"/imgdesc/Left"), top = Meta(q.Get(), L"/imgdesc/Top"), wait = Meta(q.Get(), L"/grctlext/Delay") * 10, after = Meta(q.Get(), L"/grctlext/Disposal"); if (after == 3) was = all;
        for (UINT r = 0; r < y && top + r < H; r++) for (UINT k = 0; k < x && left + k < W; k++) if (uint32_t v = one[size_t(r) * x + k]; v >> 24) all[size_t(top + r) * W + left + k] = v;
        auto p = std::make_shared<Pixels>(); p->w = W; p->h = H; p->px = all; m->frames.push_back(p); m->ms.push_back(wait < 20 ? 100 : wait); m->all += m->ms.back();
        if (after == 3) all = was; else if (after == 2) for (UINT r = top; r < top + y && r < H; r++) for (UINT k = left; k < left + x && k < W; k++) all[size_t(r) * W + k] = 0;
    }
    return m;
}
struct Want { wstring key, path; DWORD attr; int px; bool thumb, real, peek = false; int page = -1; };
struct Got { wstring key; std::shared_ptr<const Pixels> p; };
static std::mutex g_lock; static std::condition_variable g_cv; static std::vector<Want> g_want;    // newest first: what's on screen now matters most
static std::shared_ptr<Pixels> LoadOne(const Want& w0) {
    Want w = w0; if (w.page >= 0) return PdfPage(w.path, w.page, w.px);
    if (w.peek) {
        static const std::set<wstring> pic{L".jpg", L".jpeg", L".png", L".webp", L".heic", L".mp4", L".mov", L".mkv"}; WIN32_FIND_DATAW d; wstring hit; int n = 0;
        HANDLE h = FindFirstFileExW(Long(Join(w.path, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH); if (h == INVALID_HANDLE_VALUE) return nullptr;
        do if (!(d.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_OFFLINE | 0x400000)) && pic.count(Ext(d.cFileName))) { hit = Join(w.path, d.cFileName); break; } while (FindNextFileW(h, &d) && ++n < 300);
        FindClose(h); if (hit.empty()) return nullptr; w.path = hit;
    }
    if (w.thumb) {
        ComPtr<IShellItemImageFactory> f; HBITMAP h = nullptr; std::shared_ptr<Pixels> p;
        if (SUCCEEDED(SHCreateItemFromParsingName(w.path.c_str(), nullptr, __uuidof(IShellItemImageFactory), (void**)f.GetAddressOf())) && SUCCEEDED(f->GetImage({w.px, w.px}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &h))) { p = FromBitmap(h); DeleteObject(h); }
        return p ? p : Decode(w.path, w.px);
    }
    SHFILEINFOW i{}; UINT fl = SHGFI_SYSICONINDEX | (w.real ? 0 : SHGFI_USEFILEATTRIBUTES);
    if (!SHGetFileInfoW(w.path.c_str(), w.attr, &i, sizeof i, fl)) return nullptr;
    ComPtr<IImageList> l; HICON ic = nullptr; int cx = w.px, cy = w.px;
    if (w.px > 64) {
        // Only use the 256-pixel list when the icon really is that big; small ones sit lost in its corner.
        if (SUCCEEDED(SHGetImageList(SHIL_JUMBO, ImageListId, (void**)l.GetAddressOf())) && SUCCEEDED(l->GetIcon(i.iIcon, ILD_TRANSPARENT, &ic))) {
            auto p = FromIcon(ic, 256); DestroyIcon(ic); bool big = false;
            if (p) for (int y = 0; y < 256 && !big; y++) for (int x = 0; x < 256; x++) if ((x > 80 || y > 80) && p->px[y * 256 + x] >> 24) { big = true; break; }
            if (big) return p;
        }
        l.Reset(); ic = nullptr;
    }
    if (FAILED(SHGetImageList(w.px > 32 ? SHIL_EXTRALARGE : SHIL_LARGE, ImageListId, (void**)l.GetAddressOf())) || FAILED(l->GetIcon(i.iIcon, ILD_TRANSPARENT, &ic))) return nullptr;
    l->GetIconSize(&cx, &cy); auto p = FromIcon(ic, cx); DestroyIcon(ic); return p;
}
static void Worker() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        Want w; { std::unique_lock g(g_lock); g_cv.wait(g, [] { return !g_want.empty(); }); w = std::move(g_want.back()); g_want.pop_back(); }
        auto* o = new Got{w.key, LoadOne(w)}; if (!PostMessageW(g_wnd, M_PIXELS, 0, (LPARAM)o)) delete o;
    }
}
struct Cached { std::shared_ptr<const Pixels> p; bool ready = false; unsigned used = 0; };
static std::unordered_map<wstring, Cached> g_cache; static size_t g_held;       // bytes of pictures kept
static std::shared_ptr<const Pixels> Fetch(Want w) {
    auto [it, fresh] = g_cache.try_emplace(w.key); it->second.used = g_frame;
    if (fresh) {
        static bool on = false; if (!on) { on = true; for (unsigned i = 0, n = std::clamp(std::thread::hardware_concurrency() / 2, 3u, 6u); i < n; i++) std::thread(Worker).detach(); }
        std::lock_guard g(g_lock); g_want.push_back(std::move(w));
        if (g_want.size() > 300) { for (int i = 0; i < 100; i++) g_cache.erase(g_want[i].key); g_want.erase(g_want.begin(), g_want.begin() + 100); }       // scrolled far past these
        g_cv.notify_one();
    }
    return it->second.p;
}
static bool OwnIcon(const wstring& x) { static const std::set<wstring> s{L".exe", L".lnk", L".ico", L".url", L".appref-ms", L".cur", L".ani", L".scr"}; return s.count(x); }
std::shared_ptr<const Pixels> FileIcon(const Ent& e, bool big) {
    wstring x = Ext(e.name); bool own = OwnIcon(x); int px = big ? 256 : g_ui > 130 ? 48 : 32;
    return Fetch({F(L"i%d:", px) + (own ? e.path() : x), own ? e.path() : L"x" + x, FILE_ATTRIBUTE_NORMAL, px, false, own});
}
bool HasThumb(const Ent& e) {
    static const std::set<wstring> s{L".jpg", L".jpeg", L".png", L".gif", L".bmp", L".webp", L".tif", L".tiff", L".heic", L".heif", L".avif", L".jxl", L".cr2", L".cr3", L".nef", L".arw", L".dng", L".raf", L".svg", L".psd", L".jfif",
        L".mp4", L".mkv", L".mov", L".avi", L".webm", L".wmv", L".m4v", L".mpg", L".mpeg", L".pdf", L".docx", L".pptx", L".xlsx", L".blend", L".stl", L".3mf", L".glb", L".mp3", L".flac", L".m4a", L".epub"};
    return !e.folder() && s.count(Ext(e.name)) && !(e.attr & (FILE_ATTRIBUTE_OFFLINE | 0x400000));      // never pull a cloud file down just to draw it
}
std::shared_ptr<const Pixels> Thumb(const Ent& e, int px) { return HasThumb(e) ? Fetch({F(L"t%d:%llu:", px, e.time) + e.path(), e.path(), 0, px, true, true}) : nullptr; }
std::shared_ptr<const Pixels> PdfPic(const Ent& e, int page, int px) { return !e.folder() && Ext(e.name) == L".pdf" && !(e.attr & (FILE_ATTRIBUTE_OFFLINE | 0x400000)) ? Fetch({F(L"d%d:%d:%llu:", page, px, e.time) + e.path(), e.path(), 0, px, true, true, false, page}) : nullptr; }
std::shared_ptr<const Pixels> Peek(const Ent& e) { return P.peek && e.folder() && e.real.empty() && !e.path().starts_with(L"\\\\") ? Fetch({F(L"p%llu:", e.time) + e.path(), e.path(), 0, 256, true, true, true}) : nullptr; }
void PixelsArrived(LPARAM l) {
    std::unique_ptr<Got> g((Got*)l); auto& c = g_cache[g->key]; if (c.p) g_held -= c.p->px.size() * 4; if (g->p) g_held += g->p->px.size() * 4; c.p = g->p; c.ready = true; c.used = g_frame;
    size_t sum = g_held;
    if (sum > 96u << 20) {      // keep at most about 100 MB of pictures: drop the ones not seen for longest
        std::vector<std::pair<unsigned, wstring>> v; for (auto& [k, x] : g_cache) if (x.ready && x.used + 5 < g_frame) v.push_back({x.used, k});
        std::sort(v.begin(), v.end()); for (size_t i = 0; i < v.size() && sum > 64u << 20; i++) { auto it = g_cache.find(v[i].second); if (it->second.p) sum -= it->second.p->px.size() * 4; g_cache.erase(it); } g_held = sum;
    }
}
void ForgetPictures() { { std::lock_guard g(g_lock); g_want.clear(); } g_cache.clear(); g_held = 0; }

// ---------- what the preview panel says about a file ----------
static bool Binary(const std::string& s) { for (unsigned char c : s) if (!c) return true; return false; }
void DetailAsync(const Ent& e) {
    std::thread([=] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto* d = new Detail{e.path()}; static const std::set<wstring> known{L".txt", L".md", L".log", L".ini", L".cfg", L".conf", L".json", L".xml", L".yml", L".yaml", L".csv", L".tsv", L".c", L".cpp", L".h", L".hpp", L".cs", L".py", L".js", L".ts", L".tsx", L".jsx", L".html", L".htm", L".css", L".lua", L".luau", L".rs", L".go", L".java", L".kt", L".swift", L".sh", L".ps1", L".cmd", L".bat", L".reg", L".sql", L".toml", L".srt", L".gitignore", L".rc", L".cmake", L".vbs", L".inf", L".nfo", L".scss", L".less", L".vue", L".svelte", L".dart", L".gradle", L".properties", L".env", L".csproj", L".vcxproj", L".sln", L".tex", L".r", L".pl", L".php", L".rb", L".glsl", L".hlsl", L".diff", L".patch", L".vtt", L".ass", L".m3u", L".m3u8"};
        wstring x = Ext(e.name);
        if (e.folder()) {
            WIN32_FIND_DATAW f; int dirs = 0, files = 0; HANDLE h = FindFirstFileExW(Long(Join(e.path(), L"*")).c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (h != INVALID_HANDLE_VALUE) { do if (!Dots(f.cFileName)) (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? dirs : files)++; while (FindNextFileW(h, &f)); FindClose(h); d->extra = F(L"%d %s, %d %s", dirs, dirs == 1 ? L"folder" : L"folders", files, files == 1 ? L"file" : L"files"); }
        } else if ((known.count(x) || (x.empty() && e.size < 1 << 20)) && e.size > 0 && !(e.attr & (FILE_ATTRIBUTE_OFFLINE | 0x400000))) {
            HANDLE h = CreateFileW(Long(e.path()).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                std::string b(160000, 0); DWORD n = 0; ReadFile(h, b.data(), (DWORD)b.size(), &n, nullptr); CloseHandle(h); b.resize(n);
                if (n >= 2 && (BYTE)b[0] == 0xFF && (BYTE)b[1] == 0xFE) d->text.assign((wchar_t*)(b.data() + 2), (n - 2) / 2);
                else if (!Binary(b)) {
                    int skip = n >= 3 && (BYTE)b[0] == 0xEF && (BYTE)b[1] == 0xBB ? 3 : 0, len = (int)n - skip; UINT cp = CP_UTF8; DWORD fl = MB_ERR_INVALID_CHARS;
                    if (n == 160000) while (len > 0 && ((BYTE)b[skip + len - 1] & 0x80)) len--;     // don't end in the middle of a letter
                    int c = MultiByteToWideChar(cp, fl, b.data() + skip, len, nullptr, 0); if (!c) { cp = CP_ACP; fl = 0; c = MultiByteToWideChar(cp, fl, b.data() + skip, len, nullptr, 0); }
                    d->text.resize(c); MultiByteToWideChar(cp, fl, b.data() + skip, len, d->text.data(), c);
                }
                wstring t; int lines = 0; for (wchar_t c : d->text) { if (c == L'\r') continue; if (c == L'\t') { t += L"    "; continue; } if (c == L'\n' && ++lines > 3000) break; t += c; } d->text = t;
            }
        } else if (x == L".zip" && !(e.attr & (FILE_ATTRIBUTE_OFFLINE | 0x400000))) d->text = ZipList(e.path(), d->extra);
        else if (HasThumb(e)) {
            ComPtr<IShellItem2> it; PWSTR s = nullptr;      // "1920 x 1080", "00:03:12"
            static const PROPERTYKEY dim{{0x6444048F, 0x4C8B, 0x11D1, {0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03}}, 13}, len{{0x64440490, 0x4C8B, 0x11D1, {0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03}}, 3};
            if (SUCCEEDED(SHCreateItemFromParsingName(e.path().c_str(), nullptr, IID_IShellItem2, (void**)it.GetAddressOf()))) {
                if (SUCCEEDED(it->GetString(dim, &s)) && s) { for (wchar_t* c = s; *c; c++) if (*c >= 32 && *c < 0x200E) d->extra += *c == L'x' ? L'\xD7' : *c; CoTaskMemFree(s); }
                ULONGLONG t = 0; if (d->extra.empty() && SUCCEEDED(it->GetUInt64(len, &t)) && t) { t /= 10000000; d->extra = t >= 3600 ? F(L"%d:%02d:%02d", int(t / 3600), int(t / 60 % 60), int(t % 60)) : F(L"%d:%02d", int(t / 60), int(t % 60)); }
            }
        }
        if (!PostMessageW(g_wnd, M_DETAIL, 0, (LPARAM)d)) delete d;
        CoUninitialize();
    }).detach();
}

// ---------- changing files: Windows does the work, so you get its progress window, conflict questions and Recycle Bin ----------
static wstring Low(wstring s) { if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size()); return s; }
struct Sink : IFileOperationProgressSink {
    ULONGLONG told = 0; int kind = 0, count = 0; LONG refs = 1; std::vector<std::pair<wstring, wstring>> made; std::vector<wstring> shown; std::set<wstring> asked, there, dests;
    static bool Went(HRESULT h) { DWORD c = (DWORD)h; return SUCCEEDED(h) && c != 0x00270004 && c != 0x00270005 && c != 0x0027000B && c != 0x0027000D; }      // Try Again, Skip, not yet, close the program first: Windows calls those a success too
    static bool Under(const std::set<wstring>& s, const wstring& p) { if (s.empty()) return false; for (wstring d = Low(p);;) { wstring u = Parent(d); if (u.empty() || u.size() >= d.size()) return false; if (s.count(u)) return true; d = u; } }
    void Before(IShellItem* i, IShellItem* to, LPCWSTR n) { wstring d = Path(to); if (d.empty()) return; wstring p = Join(d, n && *n ? wstring(n) : Leaf(Path(i))); if (Exists(p)) there.insert(Low(p)); }
    // Undo must never touch what was in the place already: a folder that was joined with another, or a file that was replaced
    void After(IShellItem* i, IShellItem* m) {
        wstring a = Path(i), b = Path(m); bool inner = a.empty() ? Under(dests, b) : !asked.count(Low(a)) && Under(asked, a), joined = there.count(Low(b)) != 0; if (!inner) { count++; shown.push_back(b); }
        if (b.empty() || Under(dests, b) || (joined && (kind == Op::Copy || IsDir(b))) || !dests.insert(Low(b)).second) return; made.push_back({a, b});
    }
    static wstring Path(IShellItem* i) { PWSTR s = nullptr; wstring r; if (i && SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &s)) && s) r = s; CoTaskMemFree(s); return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override { if (r == IID_IUnknown || r == IID_IFileOperationProgressSink) { *o = this; AddRef(); return S_OK; } *o = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&refs); }      // lives on the stack of RunOp's thread
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem* i, LPCWSTR n, HRESULT h, IShellItem* m) override { if (Went(h)) { count++; wstring a = Path(i), b = Path(m); if (b.empty() && n) b = Join(Parent(a), n); made.push_back({a, b}); shown.push_back(b); } return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem* i, IShellItem* d, LPCWSTR n) override { Before(i, d, n); return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem* i, IShellItem*, LPCWSTR, HRESULT h, IShellItem* m) override { if (Went(h) && m) After(i, m); return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem* i, IShellItem* d, LPCWSTR n) override { Before(i, d, n); return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem* i, IShellItem*, LPCWSTR, HRESULT h, IShellItem* m) override { if (Went(h) && m) After(i, m); return S_OK; }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem* i, HRESULT h, IShellItem*) override { wstring p = Path(i); if (Went(h) && (p.empty() || ((asked.count(Low(p)) || !Under(asked, p)) && dests.insert(Low(p)).second))) { count++; made.push_back({p, L""}); } return S_OK; }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT h, IShellItem* m) override { if (Went(h) && m) { count++; made.push_back({L"", Path(m)}); shown.push_back(Path(m)); } return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT all, UINT done) override { if (GetTickCount64() - told > 60) { told = GetTickCount64(); PostMessageW(g_wnd, M_PROGRESS, all ? WPARAM(done * 1000.0 / all) : 0, kind); } return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
};
static bool Perform(Op& op, OpDone& r) {
    ComPtr<IFileOperation> f; ComPtr<IShellItem> to; Sink sink; DWORD cookie = 0;
    auto item = [](const wstring& p) { ComPtr<IShellItem> i; SHCreateItemFromParsingName(p.c_str(), nullptr, IID_IShellItem, (void**)i.GetAddressOf()); return i; };
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, (void**)f.GetAddressOf()))) return false;
    DWORD fl = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
    if (op.kind == Op::Delete) fl = op.forever ? FOF_NOCONFIRMATION : FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;      // still warns when something is too big for the Recycle Bin
    if (op.kind == Op::NewFolder || op.kind == Op::NewFile || (op.kind == Op::Copy && !op.src.empty() && !lstrcmpiW(Parent(op.src[0]).c_str(), op.to.c_str()))) fl |= FOF_RENAMEONCOLLISION;
    bool out = (op.kind == Op::Copy || op.kind == Op::Move) && !op.src.empty() && InBin(op.src[0]); if (out) { op.kind = Op::Move; if (op.names.empty()) for (auto& s : op.src) { wstring n = Leaf(BinOrigin(s)); op.names.push_back(n.empty() ? Leaf(s) : n); } }      // out of the Recycle Bin, with the name it had
    if (out) fl |= FOF_RENAMEONCOLLISION;      // that name is taken by now: keep both. Windows' own question would talk about "$R4F2K1.txt"
    sink.kind = op.kind; for (auto& s : op.src) sink.asked.insert(Low(s)); f->SetOperationFlags(fl); f->SetOwnerWindow(g_wnd); f->Advise(&sink, &cookie);
    bool home = out && op.to.empty();      // back to where each one came from, making its folder again if that's gone too
    if (!home && (op.kind == Op::Copy || op.kind == Op::Move || op.kind == Op::NewFolder || op.kind == Op::NewFile)) { to = item(op.to); if (!to) return false; }
    int n = 0;
    if (op.kind == Op::NewFolder) n += SUCCEEDED(f->NewItem(to.Get(), FILE_ATTRIBUTE_DIRECTORY, op.name.c_str(), nullptr, nullptr));
    else if (op.kind == Op::NewFile) n += SUCCEEDED(f->NewItem(to.Get(), FILE_ATTRIBUTE_NORMAL, op.name.c_str(), nullptr, nullptr));
    else for (size_t k = 0; k < op.src.size(); k++) if (auto i = item(op.src[k])) {
        if (home) { wstring d = Parent(BinOrigin(op.src[k])); if (d.empty()) continue; if (!Exists(d)) SHCreateDirectoryExW(nullptr, d.c_str(), nullptr); to = item(d); if (!to) continue; }
        HRESULT h = op.kind == Op::Copy ? f->CopyItem(i.Get(), to.Get(), nullptr, nullptr) : op.kind == Op::Move ? f->MoveItem(i.Get(), to.Get(), op.names.empty() ? nullptr : op.names[k].c_str(), nullptr) : op.kind == Op::Delete ? f->DeleteItem(i.Get(), nullptr) : f->RenameItem(i.Get(), (op.names.empty() ? op.name : op.names[k]).c_str(), nullptr);
        n += SUCCEEDED(h);
    }
    HRESULT h = n ? f->PerformOperations() : E_FAIL; BOOL ab = FALSE; f->GetAnyOperationsAborted(&ab); f->Unadvise(cookie);
    r.made = std::move(sink.made); r.shown = std::move(sink.shown); r.count = op.kind == Op::Delete ? std::min(sink.count, (int)op.src.size()) : sink.count; r.cancelled = ab; if (out) { std::set<wstring> right; for (auto& s : op.names) right.insert(Low(s)); int odd = 0; for (auto& s : r.shown) odd += !right.count(Low(Leaf(s))); r.op.name = odd ? std::to_wstring(odd) : L""; r.op.kind = Op::Move; for (auto& s : op.src) BinForget(s); r.made.clear(); } return SUCCEEDED(h) && !ab;
}
bool RunOpNow(Op& op, OpDone& r) { return Perform(op, r); }
void RunOp(Op op) {
    std::thread([op]() mutable {
        OleInitialize(nullptr); auto* r = new OpDone{op, false, false}; r->ok = Perform(op, *r);
        if (!PostMessageW(g_wnd, M_OPDONE, 0, (LPARAM)r)) delete r;
        OleUninitialize();
    }).detach();
}

// ---------- read-only ----------
bool Lockable(const Ent& e) { return !e.folder() && e.real.empty() && !Special(e.dir) && !InBin(e.path()); }
Locked SetReadOnly(const std::vector<wstring>& p, bool on) {
    Locked r; for (auto& x : p) {
        wstring l = Long(x); DWORD a = GetFileAttributesW(l.c_str()), e = 0; if (a == INVALID_FILE_ATTRIBUTES) e = GetLastError(); else if (a & FILE_ATTRIBUTE_DIRECTORY || !(a & FILE_ATTRIBUTE_READONLY) == !on) continue;
        else { DWORD to = on ? (a & ~FILE_ATTRIBUTE_NORMAL) | FILE_ATTRIBUTE_READONLY : a & ~FILE_ATTRIBUTE_READONLY; if (!SetFileAttributesW(l.c_str(), to ? to : FILE_ATTRIBUTE_NORMAL)) e = GetLastError(); }
        if (!e) { r.changed.push_back(x); SHChangeNotify(SHCNE_ATTRIBUTES, SHCNF_PATHW, x.c_str(), nullptr); continue; }
        if (!r.refused++) r.why = e == ERROR_ACCESS_DENIED ? L"Windows doesn't let your account change " : e == ERROR_WRITE_PROTECT ? L"The drive is write-protected, so Windows can't change " : e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? L"Windows can't find " : L"Windows couldn't change ";
    }
    if (r.refused) r.why += r.refused > 1 ? F(L"%d of these files.", r.refused) : p.size() > 1 ? wstring(L"one of these files.") : L"\x201C" + Leaf(p[0]) + L"\x201D."; return r;
}

// ---------- clipboard, in the same form Windows Explorer uses, so copy and paste work between the two ----------
static HGLOBAL Files(const std::vector<wstring>& p) {
    size_t n = 1; for (auto& s : p) n += s.size() + 1;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + n * 2); if (!g) return nullptr;
    auto* d = (DROPFILES*)GlobalLock(g); d->pFiles = sizeof(DROPFILES); d->fWide = TRUE; auto* o = (wchar_t*)(d + 1); for (auto& s : p) { memcpy(o, s.c_str(), (s.size() + 1) * 2); o += s.size() + 1; }
    GlobalUnlock(g); return g;
}
static UINT EffectFormat() { static UINT f = RegisterClipboardFormatW(L"Preferred DropEffect"); return f; }
template <class T> static ComPtr<T> FromItems(const std::vector<wstring>& p, REFGUID handler, REFIID iid);
IDataObject* BinData(const std::vector<wstring>& reals);
void ToClipboard(const std::vector<wstring>& p, bool cut) {
    if (!p.empty() && InBin(p[0])) { ComPtr<IDataObject> d; d.Attach(BinData(p)); if (d) { OleSetClipboard(d.Get()); return; } }
    if (!p.empty() && Special(Parent(p[0]))) { if (auto d = FromItems<IDataObject>(p, BHID_DataObject, IID_IDataObject)) OleSetClipboard(d.Get()); return; }
    if (p.empty() || !OpenClipboard(g_wnd)) return;
    EmptyClipboard(); SetClipboardData(CF_HDROP, Files(p)); HGLOBAL e = GlobalAlloc(GMEM_MOVEABLE, 4); *(DWORD*)GlobalLock(e) = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY | DROPEFFECT_LINK; GlobalUnlock(e); SetClipboardData(EffectFormat(), e); CloseClipboard();
}
static UINT ItemsFormat() { static UINT f = RegisterClipboardFormatW(CFSTR_SHELLIDLIST); return f; }
bool ClipboardHasFiles() { return IsClipboardFormatAvailable(CF_HDROP) || IsClipboardFormatAvailable(ItemsFormat()); }
static std::vector<wstring> Unpack(HDROP h) { std::vector<wstring> v; UINT n = DragQueryFileW(h, ~0u, nullptr, 0); for (UINT i = 0; i < n; i++) { wstring s(DragQueryFileW(h, i, nullptr, 0) + 1, 0); DragQueryFileW(h, i, s.data(), (UINT)s.size()); s.pop_back(); v.push_back(s); } return v; }
bool FromClipboard(std::vector<wstring>& p, bool& cut) {
    cut = false; if (!ClipboardHasFiles()) return false;
    if (!IsClipboardFormatAvailable(CF_HDROP)) {      // from a phone or an archive: no paths, but Windows can name them
        ComPtr<IDataObject> d; ComPtr<IShellItemArray> a; DWORD n = 0; if (FAILED(OleGetClipboard(d.GetAddressOf())) || FAILED(SHCreateShellItemArrayFromDataObject(d.Get(), IID_IShellItemArray, (void**)a.GetAddressOf())) || FAILED(a->GetCount(&n))) return false;
        for (DWORD i = 0; i < n; i++) { ComPtr<IShellItem> x; PWSTR s = nullptr; if (SUCCEEDED(a->GetItemAt(i, x.GetAddressOf())) && SUCCEEDED(x->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &s)) && s) p.push_back(s); CoTaskMemFree(s); } return !p.empty();
    }
    if (!OpenClipboard(g_wnd)) return false;
    if (HANDLE h = GetClipboardData(CF_HDROP)) p = Unpack((HDROP)h);
    if (HANDLE e = GetClipboardData(EffectFormat())) if (auto* d = (DWORD*)GlobalLock(e)) { cut = *d & DROPEFFECT_MOVE; GlobalUnlock(e); }
    CloseClipboard(); if (!p.empty() && InBin(p[0])) cut = true; return !p.empty();
}
void CopyText(const wstring& s) {
    if (!OpenClipboard(g_wnd)) return;
    EmptyClipboard(); HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * 2); memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * 2); GlobalUnlock(g); SetClipboardData(CF_UNICODETEXT, g); CloseClipboard();
}

wstring SaveClipboard(const wstring& dir) {
    SYSTEMTIME t; GetLocalTime(&t); wstring at = F(L" %04d-%02d-%02d %02d.%02d.%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond), out;
    if (!OpenClipboard(g_wnd)) return L"";
    if (HBITMAP h = (HBITMAP)GetClipboardData(CF_BITMAP)) {
        ComPtr<IWICImagingFactory> w; ComPtr<IWICBitmap> b; ComPtr<IWICStream> s; ComPtr<IWICBitmapEncoder> e; ComPtr<IWICBitmapFrameEncode> f; wstring p = Join(dir, L"Picture" + at + L".png"); WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)w.GetAddressOf())) && SUCCEEDED(w->CreateBitmapFromHBITMAP(h, nullptr, WICBitmapIgnoreAlpha, b.GetAddressOf())) && SUCCEEDED(w->CreateStream(s.GetAddressOf())) && SUCCEEDED(s->InitializeFromFilename(p.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(w->CreateEncoder(GUID_ContainerFormatPng, nullptr, e.GetAddressOf())) && SUCCEEDED(e->Initialize(s.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(f.GetAddressOf(), nullptr)) && SUCCEEDED(f->Initialize(nullptr)) && SUCCEEDED(f->SetPixelFormat(&pf)) && SUCCEEDED(f->WriteSource(b.Get(), nullptr)) && SUCCEEDED(f->Commit()) && SUCCEEDED(e->Commit())) out = p;
    } else if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* s = (wchar_t*)GlobalLock(h)) {
        wstring p = Join(dir, L"Text" + at + L".txt"); int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr); std::string u(std::max(n, 1), 0); WideCharToMultiByte(CP_UTF8, 0, s, -1, u.data(), n, nullptr, nullptr); GlobalUnlock(h); DWORD got = 0;
        HANDLE f = CreateFileW(Long(p).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr); if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), DWORD(u.size() - 1), &got, nullptr); CloseHandle(f); out = p; }
    }
    CloseClipboard(); return out;
}

// ---------- archives: Windows 10 and 11 come with a tool that reads and writes them ----------
bool Archive(const wstring& n) { static const std::set<wstring> s{L".zip", L".rar", L".7z", L".tar", L".gz", L".tgz", L".xz", L".bz2"}; return s.count(Ext(n)); }
DWORD RunTar(const wstring& archive, const wstring& to) {       // the archive goes in as input, so its name never meets the old Windows code page
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE}; HANDLE in = CreateFileW(Long(archive).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, &sa, OPEN_EXISTING, 0, nullptr); if (in == INVALID_HANDLE_VALUE) return GetLastError();
    HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); wstring exe = Join(sys, L"tar.exe"), cmd = L"\"" + exe + L"\" -xf -"; STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESTDHANDLES; si.hStdInput = in; si.hStdOutput = si.hStdError = nul; PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, to.c_str(), &si, &pi); DWORD c = ok ? 1 : GetLastError(); CloseHandle(in); CloseHandle(nul); if (!ok) return c;
    WaitForSingleObject(pi.hProcess, INFINITE); GetExitCodeProcess(pi.hProcess, &c); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); return c;
}
wstring LongPath(const wstring& p) { return Long(p); }
wstring FreeName(const wstring& dir, const wstring& stem, const wstring& ext) { wstring p = Join(dir, stem + ext); for (int i = 2; Exists(p); i++) p = Join(dir, stem + F(L" (%d)", i) + ext); return p; }

// ---------- shell ----------
// The program that really belongs to a bare name like "cmd". Windows by itself would first take a file with that name out of the folder it starts in.
wstring RealProgram(const wstring& name) {
    if (name.empty() || name.find_first_of(L"\\/:") != wstring::npos) return name; wchar_t b[2048]; std::vector<wstring> dirs; wstring dot = name.find(L'.') == wstring::npos ? L".exe" : L"";
    auto there = [](const wstring& p) { WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW(p.c_str(), &d); if (h == INVALID_HANDLE_VALUE) return false; FindClose(h); return !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY); }; if (name.find_first_of(L"*?") != wstring::npos) return name;
    if (GetSystemDirectoryW(b, 2048)) for (const wchar_t* s : {L"\\", L"\\WindowsPowerShell\\v1.0\\"}) dirs.push_back(wstring(b) + s); if (GetWindowsDirectoryW(b, 2048)) dirs.push_back(wstring(b) + L"\\"); if (PWSTR l = nullptr; SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &l))) { dirs.push_back(wstring(l) + L"\\Microsoft\\WindowsApps\\"); CoTaskMemFree(l); }
    for (auto& d : dirs) if (there(d + name + dot)) return d + name + dot;
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) { DWORD n = sizeof b; if (!RegGetValueW(root, (L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + name + dot).c_str(), nullptr, RRF_RT_REG_SZ, nullptr, b, &n)) { wstring p = b; std::erase(p, L'"'); if (there(p)) return p; } }
    if (DWORD n = GetEnvironmentVariableW(L"PATH", nullptr, 0)) { wstring path(n, 0); path.resize(GetEnvironmentVariableW(L"PATH", path.data(), n)); if (DWORD k = SearchPathW(path.c_str(), name.c_str(), L".exe", 2048, b, nullptr); k && k < 2048 && b[1] == L':') return b; } return name;
}
bool OpenPath(const wstring& p, const wstring& dir, const wchar_t* verb) {
    if (!verb && dir.empty() && Special(Parent(p)) && !IsBin(Parent(p))) return RunVerb({p}, nullptr);      // Windows fetches it from the phone or out of the archive first
    SHELLEXECUTEINFOW e{sizeof e}; e.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_LOG_USAGE; e.hwnd = g_wnd; e.lpVerb = verb; e.lpFile = p.c_str(); wstring d = dir.empty() ? Parent(p) : dir; e.lpDirectory = d.empty() ? nullptr : d.c_str(); e.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&e) || GetLastError() == ERROR_CANCELLED;
}
wstring LinkTarget(const wstring& p) {
    ComPtr<IShellLinkW> l; ComPtr<IPersistFile> f; wchar_t b[1024] = L"";
    if (Ext(p) != L".lnk" || FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)l.GetAddressOf())) || FAILED(l->QueryInterface(IID_IPersistFile, (void**)f.GetAddressOf())) || FAILED(f->Load(p.c_str(), STGM_READ)) || FAILED(l->GetPath(b, 1024, nullptr, 0))) return L"";
    return b;
}
void OpenWith(const wstring& p) { OPENASINFO o{p.c_str(), nullptr, OAIF_ALLOW_REGISTRATION | OAIF_EXEC}; SHOpenWithDialog(g_wnd, &o); }
template <class T> static ComPtr<T> FromItems(const std::vector<wstring>& p, REFGUID handler, REFIID iid) {
    std::vector<PIDLIST_ABSOLUTE> ids; ComPtr<IShellItemArray> a; ComPtr<T> o;
    for (auto& s : p) { PIDLIST_ABSOLUTE i = nullptr; if (SUCCEEDED(SHParseDisplayName(s.c_str(), nullptr, &i, 0, nullptr)) && i) ids.push_back(i); }
    if (!ids.empty() && SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)ids.size(), (PCIDLIST_ABSOLUTE_ARRAY)ids.data(), a.GetAddressOf()))) a->BindToHandler(nullptr, handler, iid, (void**)o.GetAddressOf());
    for (auto* i : ids) CoTaskMemFree(i);
    return o;
}
void Properties(const std::vector<wstring>& p) {
    if (p.size() > 1) { if (auto d = FromItems<IDataObject>(p, BHID_DataObject, IID_IDataObject)) SHMultiFileProperties(d.Get(), 0); return; }
    if (p.empty()) return;
    SHELLEXECUTEINFOW e{sizeof e}; e.fMask = SEE_MASK_INVOKEIDLIST; e.hwnd = g_wnd; e.lpVerb = L"properties"; e.lpFile = p[0].c_str(); e.nShow = SW_SHOW; ShellExecuteExW(&e);
}
static ComPtr<IContextMenu2> g_m2; static ComPtr<IContextMenu3> g_m3;
bool NativeMenuMessage(UINT m, WPARAM w, LPARAM l, LRESULT& out) {
    if (g_m3) return SUCCEEDED(g_m3->HandleMenuMsg2(m, w, l, &out));
    if (g_m2) { out = m == WM_INITMENUPOPUP ? 0 : TRUE; return SUCCEEDED(g_m2->HandleMenuMsg(m, w, l)); }
    return false;
}
void NativeMenu(const std::vector<wstring>& p, const wstring& folder, POINT at, bool background) {
    ComPtr<IContextMenu> c;
    if (background) { ComPtr<IShellItem> i; ComPtr<IShellFolder> f; if (SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_IShellItem, (void**)i.GetAddressOf())) && SUCCEEDED(i->BindToHandler(nullptr, BHID_SFObject, IID_IShellFolder, (void**)f.GetAddressOf()))) f->CreateViewObject(g_wnd, IID_IContextMenu, (void**)c.GetAddressOf()); }
    else c = FromItems<IContextMenu>(p, BHID_SFUIObject, IID_IContextMenu);
    if (!c) { Toast(L"Windows has no menu for this.", true); return; }
    HMENU m = CreatePopupMenu();
    if (SUCCEEDED(c->QueryContextMenu(m, 0, 1, 0x7FFF, CMF_NORMAL | (GetKeyState(VK_SHIFT) < 0 ? CMF_EXTENDEDVERBS : 0)))) {
        c->QueryInterface(IID_IContextMenu2, (void**)g_m2.GetAddressOf()); c->QueryInterface(IID_IContextMenu3, (void**)g_m3.GetAddressOf());
        SetForegroundWindow(g_wnd); int id = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, g_wnd, nullptr); g_m2.Reset(); g_m3.Reset();
        if (id > 0) {
            CMINVOKECOMMANDINFOEX v{sizeof v}; v.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE | (GetKeyState(VK_CONTROL) < 0 ? CMIC_MASK_CONTROL_DOWN : 0) | (GetKeyState(VK_SHIFT) < 0 ? CMIC_MASK_SHIFT_DOWN : 0);
            v.hwnd = g_wnd; v.lpVerb = MAKEINTRESOURCEA(id - 1); v.lpVerbW = MAKEINTRESOURCEW(id - 1); v.lpDirectoryW = folder.empty() ? nullptr : folder.c_str(); v.nShow = SW_SHOWNORMAL; v.ptInvoke = at;
            HRESULT h = c->InvokeCommand((CMINVOKECOMMANDINFO*)&v); if (FAILED(h) && h != HRESULT_FROM_WIN32(ERROR_CANCELLED)) Toast(L"That didn't work.", true);
        }
    }
    DestroyMenu(m);
}
// Windows tells us when something in the folder changes; we hold no handle on it, so USB drives can still be ejected.
void Watch(const wstring& path, const wstring& other) {
    static wstring was; wstring now = path + L"|" + other; if (now == was) return; was = now;
    static ULONG id; static PIDLIST_ABSOLUTE pid, pid2;
    if (id) { SHChangeNotifyDeregister(id); id = 0; }
    CoTaskMemFree(pid); CoTaskMemFree(pid2); pid = pid2 = nullptr; SHChangeNotifyEntry e[2]; int n = 0;
    if (!path.empty() && SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &pid, 0, nullptr))) e[n++] = {pid, FALSE};
    if (!other.empty() && SUCCEEDED(SHParseDisplayName(other.c_str(), nullptr, &pid2, 0, nullptr))) e[n++] = {pid2, FALSE};
    if (!n) return;
    id = SHChangeNotifyRegister(g_wnd, SHCNRF_InterruptLevel | SHCNRF_ShellLevel | SHCNRF_NewDelivery, SHCNE_DISKEVENTS | SHCNE_FREESPACE, M_SHELL, n, e);
}

// ---------- drag and drop ----------
static std::vector<wstring> g_dragging;
void DragOut(const std::vector<wstring>& p) {
    ComPtr<IDataObject> d; if (!p.empty() && InBin(p[0])) d.Attach(BinData(p)); if (!d) d = FromItems<IDataObject>(p, BHID_DataObject, IID_IDataObject); if (!d) return;
    g_dragging = p; DWORD e = 0; SHDoDragDrop(g_wnd, d.Get(), nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &e); g_dragging.clear();
}
static std::vector<wstring> Dropped(IDataObject* d) {
    FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; STGMEDIUM m{}; std::vector<wstring> v;
    if (SUCCEEDED(d->GetData(&f, &m))) { v = Unpack((HDROP)m.hGlobal); ReleaseStgMedium(&m); }
    return v;
}
struct DropIn : IDropTarget {
    LONG refs = 1; ComPtr<IDataObject> data; std::vector<wstring> files; ComPtr<IDropTargetHelper> help;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override { if (r == IID_IUnknown || r == IID_IDropTarget) { *o = this; AddRef(); return S_OK; } *o = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&refs); }
    DWORD Choose(DWORD keys, POINTL pt, DWORD ok, wstring& to) {
        to = DropFolderAt({pt.x, pt.y}); if (to.empty()) return DROPEFFECT_NONE;
        if (files.empty()) return ok & DROPEFFECT_COPY ? DROPEFFECT_COPY : ok; if (InBin(files[0])) return IsBin(to) ? DROPEFFECT_NONE : DROPEFFECT_MOVE;      // things only leave the Recycle Bin, they are never copied
        for (auto& f : files) { if (!lstrcmpiW(f.c_str(), to.c_str())) return DROPEFFECT_NONE; wstring in = f + L"\\"; if (to.size() >= in.size() && !_wcsnicmp(to.c_str(), in.c_str(), in.size())) return DROPEFFECT_NONE; }   // a folder can't go inside itself
        bool same = !lstrcmpiW(Parent(files[0]).c_str(), to.c_str()), ctrl = keys & MK_CONTROL, shift = keys & MK_SHIFT; if ((keys & 0x20 || (ctrl && shift)) && ok & DROPEFFECT_LINK) return DROPEFFECT_LINK; if (IsBin(to)) return DROPEFFECT_MOVE;
        if (same && !ctrl) return DROPEFFECT_NONE;
        auto root = [](const wstring& p) { if (!p.starts_with(L"\\\\")) return p.substr(0, 2); auto k = p.find(L'\\', 2); return k == p.npos ? p : p.substr(0, p.find(L'\\', k + 1)); }; bool disk = files[0].size() > 1 && to.size() > 1 && Low(root(files[0])) == Low(root(to));
        DWORD e = ctrl ? DROPEFFECT_COPY : shift || disk ? DROPEFFECT_MOVE : DROPEFFECT_COPY; return e & ok ? e : ok & DROPEFFECT_COPY;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD k, POINTL pt, DWORD* e) override { data = d; files = Dropped(d); wstring to; DropHover(true); *e = Choose(k, pt, *e, to); POINT p{pt.x, pt.y}; if (help) help->DragEnter(g_wnd, d, &p, *e); return S_OK; }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD k, POINTL pt, DWORD* e) override { wstring to; *e = Choose(k, pt, *e, to); POINT p{pt.x, pt.y}; if (help) help->DragOver(&p, *e); return S_OK; }
    HRESULT STDMETHODCALLTYPE DragLeave() override { data.Reset(); DropHover(false); if (help) help->DragLeave(); return S_OK; }
    HRESULT STDMETHODCALLTYPE Drop_(IDataObject* d, DWORD k, POINTL pt, DWORD* e) {
        wstring to; DWORD ok = *e; *e = Choose(k, pt, ok, to); POINT p{pt.x, pt.y}; if (help) help->Drop(d, &p, *e);
        if (*e && !to.empty()) {
            if (!files.empty() && IsBin(to)) { RunOp({Op::Delete, files}); *e = DROPEFFECT_NONE; }
            else if (!files.empty() && *e == DROPEFFECT_LINK) { std::vector<wstring> made; for (auto& f : files) { wstring m; if (Shortcut(f, to, m)) made.push_back(m); } DropMade(made); }
            else if (!files.empty()) { RunOp({*e == DROPEFFECT_MOVE ? Op::Move : Op::Copy, files, to}); if (*e == DROPEFFECT_MOVE) *e = DROPEFFECT_NONE; }        // we move them ourselves: the other side must not delete anything
            else {      // a picture from a browser, an attachment, a file out of a zip: Windows knows how to save those
                ComPtr<IShellItem> i; ComPtr<IDropTarget> t; DWORD x = ok;
                if (SUCCEEDED(SHCreateItemFromParsingName(to.c_str(), nullptr, IID_IShellItem, (void**)i.GetAddressOf())) && SUCCEEDED(i->BindToHandler(nullptr, BHID_SFUIObject, IID_IDropTarget, (void**)t.GetAddressOf())) && SUCCEEDED(t->DragEnter(d, k, pt, &x))) { x = ok; t->DragOver(k, pt, &x); x = ok; t->Drop(d, k, pt, &x); *e = x; }
            }
        }
        data.Reset(); DropHover(false); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* d, DWORD k, POINTL pt, DWORD* e) override { return Drop_(d, k, pt, e); }
};
static DropIn* g_drop;
void InitDrop() { g_drop = new DropIn; CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_IDropTargetHelper, (void**)g_drop->help.GetAddressOf()); RegisterDragDrop(g_wnd, g_drop); }
void EndDrop() { RevokeDragDrop(g_wnd); }

// ---------- undoing a delete: ask the Recycle Bin for the things that came from these places ----------
int RestoreDeleted(const std::vector<wstring>& paths) {
    PIDLIST_ABSOLUTE bin = nullptr; ComPtr<IShellFolder2> f; ComPtr<IEnumIDList> en; int n = 0; std::set<wstring> want;
    auto low = [](wstring s) { CharLowerBuffW(s.data(), (DWORD)s.size()); return s; }; for (auto& p : paths) want.insert(low(p));
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &bin))) return 0;
    if (SUCCEEDED(SHBindToObject(nullptr, bin, nullptr, IID_IShellFolder2, (void**)f.GetAddressOf())) && SUCCEEDED(f->EnumObjects(g_wnd, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, en.GetAddressOf())) && en) {
        static const PROPERTYKEY from{{0x9B174B33, 0x40FF, 0x11D2, {0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71}}, 2};
        PITEMID_CHILD it; std::vector<PITEMID_CHILD> got; std::map<wstring, std::pair<double, PITEMID_CHILD>> best;
        while (en->Next(1, &it, nullptr) == S_OK) {
            got.push_back(it); VARIANT v; VariantInit(&v); STRRET s; wchar_t name[MAX_PATH] = L"", real[1024] = L"";
            if (FAILED(f->GetDetailsEx(it, &from, &v)) || v.vt != VT_BSTR) { VariantClear(&v); continue; }
            if (SUCCEEDED(f->GetDisplayNameOf(it, SHGDN_INFOLDER, &s))) StrRetToBufW(&s, it, name, MAX_PATH);
            if (SUCCEEDED(f->GetDisplayNameOf(it, SHGDN_FORPARSING, &s))) StrRetToBufW(&s, it, real, 1024);
            wstring p = low(Join(v.bstrVal, name)), x = Ext(real); VariantClear(&v); if (!want.count(p)) p += x;       // Windows may leave the ending off the name
            if (!want.count(p)) continue; double when = 0; static const PROPERTYKEY gone{{0x9B174B33, 0x40FF, 0x11D2, {0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71}}, 3}; if (SUCCEEDED(f->GetDetailsEx(it, &gone, &v)) && v.vt == VT_DATE) when = v.date; VariantClear(&v);
            WIN32_FILE_ATTRIBUTE_DATA a{}; wstring note = real; if (auto k = note.rfind(L"\\$R"); k != wstring::npos) { note[k + 2] = L'I'; if (GetFileAttributesExW(note.c_str(), GetFileExInfoStandard, &a)) when += double(uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32 | a.ftLastWriteTime.dwLowDateTime) / 864000000000.0 * 1e-9; }
            if (auto [b, fresh] = best.try_emplace(p, when, it); !fresh && when >= b->second.first) b->second = {when, it};        // the same name deleted twice: the newest one comes back
        }
        for (auto& [p, b] : best) {
            ComPtr<IContextMenu> c; PCUITEMID_CHILD one = b.second; if (FAILED(f->GetUIObjectOf(g_wnd, 1, &one, IID_IContextMenu, nullptr, (void**)c.GetAddressOf()))) continue;
            HMENU m = CreatePopupMenu(); c->QueryContextMenu(m, 0, 1, 0x7FFF, CMF_NORMAL); CMINVOKECOMMANDINFO i{sizeof i}; i.hwnd = g_wnd; i.lpVerb = "undelete"; i.fMask = CMIC_MASK_FLAG_NO_UI; if (SUCCEEDED(c->InvokeCommand(&i))) n++; DestroyMenu(m);
        }
        for (auto* p : got) CoTaskMemFree(p);
    }
    CoTaskMemFree(bin); return n;
}
