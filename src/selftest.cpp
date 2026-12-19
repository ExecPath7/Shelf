// Shelf.exe --selftest <report.txt>: checks the parts that need real Windows, inside its own temporary folder.
#include "app.h"
#include "miniz/miniz.h"
#include <cstdio>
#include <shlwapi.h>
static FILE* g_out; static int g_bad, g_good;
static void Say(bool ok, const wchar_t* what, const wstring& more = L"") { (ok ? g_good : g_bad)++; wstring s = wstring(ok ? L"PASS  " : L"FAIL  ") + what + (more.empty() ? L"" : L"   (" + more + L")"); char b[2000]; int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, b, 2000, nullptr, nullptr); if (n) fprintf(g_out, "%s\r\n", b); fflush(g_out); }
static EvReply g_rep; static bool g_got; static Listed* g_listed; static std::vector<Drive>* g_dr; static Detail* g_det; static Zipped* g_zip; static DupFound* g_dup;
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COPYDATA) { EvReply r; if (EvMessage((COPYDATASTRUCT*)l, r)) { g_rep = std::move(r); g_got = true; return TRUE; } }
    if (m == M_LISTED) { g_listed = (Listed*)l; return 0; } if (m == M_DRIVES) { g_dr = (std::vector<Drive>*)l; return 0; } if (m == M_DETAIL) { g_det = (Detail*)l; return 0; } if (m == M_DUPS) { auto* d = (DupFound*)l; if (d->done) g_dup = d; else delete d; return 0; } if (m == M_ZIPPED) { g_zip = (Zipped*)l; return 0; } if (m == M_PIXELS) { PixelsArrived(l); return 0; }
    return DefWindowProcW(h, m, w, l);
}
template <class F> static double Wait(F done, int ms = 5000) { LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); ULONGLONG e = GetTickCount64() + ms; MSG m; while (!done() && GetTickCount64() < e) { while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); if (!done()) Sleep(1); } QueryPerformanceCounter(&b); return double(b.QuadPart - a.QuadPart) * 1000 / f.QuadPart; }
static void Put(const wstring& p, const char* s) { HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n; WriteFile(h, s, (DWORD)strlen(s), &n, nullptr); CloseHandle(h); }
static OpDone Do(Op o) { OpDone d{o, false, false}; d.ok = RunOpNow(o, d); return d; }
int SelfTest(const wstring& report) {
    g_out = _wfopen(report.c_str(), L"wb"); if (!g_out) return 2;
    WNDCLASSW c{}; c.lpfnWndProc = Proc; c.lpszClassName = L"ShelfTest"; RegisterClassW(&c); g_wnd = CreateWindowW(L"ShelfTest", L"", 0, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr); ChangeWindowMessageFilterEx(g_wnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    wchar_t t[MAX_PATH]; GetTempPathW(MAX_PATH, t); wchar_t lng[1024]; GetLongPathNameW(t, lng, 1024); wstring root = Join(lng, L"Shelf-selftest-") + std::to_wstring(GetCurrentProcessId()); CreateDirectoryW(root.c_str(), nullptr);

    auto d = Do({Op::NewFolder, {}, root, L"New folder"}); wstring a = Join(root, L"New folder"); Say(d.ok && IsDir(a) && d.made.size() == 1 && !lstrcmpiW(d.made[0].second.c_str(), a.c_str()), L"new folder", d.made.empty() ? L"" : d.made[0].second);
    d = Do({Op::NewFolder, {}, root, L"New folder"}); Say(d.ok && IsDir(Join(root, L"New folder (2)")), L"second new folder gets its own name", d.made.empty() ? L"" : Leaf(d.made[0].second));
    d = Do({Op::NewFile, {}, root, L"note.txt"}); Say(d.ok && Exists(Join(root, L"note.txt")), L"new text file");
    wstring f = Join(root, L"one.txt"), he = Join(root, L"\x05E9\x05DC\x05D5\x05DD.txt"); Put(f, "hello");
    d = Do({Op::Rename, {f}, L"", Leaf(he)}); Say(d.ok && Exists(he) && !Exists(f) && d.made.size() == 1 && !lstrcmpiW(d.made[0].second.c_str(), he.c_str()), L"rename (to a Hebrew name)");
    d = Do({Op::Copy, {he}, a}); wstring b = Join(a, Leaf(he)); Say(d.ok && Exists(b) && Exists(he) && d.made.size() == 1, L"copy into a folder");
    d = Do({Op::Copy, {he}, root}); Say(d.ok && d.made.size() == 1 && Exists(d.made[0].second) && d.made[0].second != he, L"copy next to itself", d.made.empty() ? L"" : Leaf(d.made[0].second));
    wstring two = Join(root, L"New folder (2)"); d = Do({Op::Move, {b}, two}); Say(d.ok && !Exists(b) && Exists(Join(two, Leaf(he))) && d.made.size() == 1, L"move");
    wstring gone = Join(root, L"delete me.txt"); Put(gone, "x"); d = Do({Op::Delete, {gone}}); Say(d.ok && !Exists(gone) && !d.made.empty(), L"move to the Recycle Bin", d.made.empty() ? L"nothing reported" : d.made[0].first);
    int n = RestoreDeleted({gone}); Say(n == 1 && Exists(gone), L"undo a delete", std::to_wstring(n) + L" restored");
    Op ev{Op::Delete, {gone}}; ev.forever = true; d = Do(ev); Say(d.ok && !Exists(gone) && !RestoreDeleted({gone}), L"delete for good");

    { wstring a1 = Join(root, L"IMG 1.jpg"), a2 = Join(root, L"IMG 2.jpg"); Put(a1, "1"); Put(a2, "2"); Op o{Op::Rename, {a1, a2}}; o.names = {L"Trip 01.jpg", L"Trip 02.jpg"}; d = Do(o); Say(d.ok && d.made.size() == 2 && Exists(Join(root, L"Trip 01.jpg")) && Exists(Join(root, L"Trip 02.jpg")), L"rename several at once", F(L"%d", (int)d.made.size())); }
    { wstring zd = Join(root, L"zip"), in = Join(zd, L"\x05EA\x05D9\x05E7\x05D9\x05D9\x05D4"), he2 = Join(zd, L"\x05E9\x05DC\x05D5\x05DD.txt"); CreateDirectoryW(zd.c_str(), nullptr); CreateDirectoryW(in.c_str(), nullptr); CreateDirectoryW(Join(in, L"empty").c_str(), nullptr);
      std::string big; while (big.size() < 300000) big += std::to_string(big.size() * 7919) + " shelf\n"; Put(he2, big.c_str()); Put(Join(in, L"photo.jpg"), big.c_str()); Put(Join(in, L"nothing.txt"), "");
      auto same = [&](const wstring& p) { FILE* f = _wfopen(p.c_str(), L"rb"); if (!f) return false; std::string s(big.size() + 10, 0); s.resize(fread(s.data(), 1, s.size(), f)); fclose(f); return s == big; };
      g_zip = nullptr; ZipAsync({he2, in}); Wait([] { return g_zip; }, 20000); bool ok = g_zip && g_zip->error.empty() && Exists(g_zip->path); wstring z = g_zip ? g_zip->path : L""; Say(ok, L"make a ZIP", g_zip ? Leaf(z) + L" " + g_zip->error : L"no answer");
      g_zip = nullptr; if (ok) UnzipAsync(z); Wait([] { return g_zip; }, ok ? 20000 : 0); wstring q = g_zip ? g_zip->path : L"", qi = Join(q, Leaf(in)); Say(g_zip && g_zip->error.empty() && same(Join(q, Leaf(he2))) && same(Join(qi, L"photo.jpg")) && Exists(Join(qi, L"nothing.txt")) && IsDir(Join(qi, L"empty")), L"unpack it again, Hebrew names included", g_zip ? Leaf(q) + L" " + g_zip->error : L"no answer");
      mz_zip_archive m{}; mz_zip_writer_init_heap(&m, 0, 0); for (const char* n : {"../out.txt", "a/../../out.txt", "C:/out.txt", "fine.txt"}) mz_zip_writer_add_mem(&m, n, "x", 1, 6); void* b = nullptr; size_t bn = 0; mz_zip_writer_finalize_heap_archive(&m, &b, &bn); mz_zip_writer_end(&m);
      wstring tz = Join(zd, L"trick.zip"); HANDLE h = CreateFileW(tz.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD w; WriteFile(h, b, (DWORD)bn, &w, nullptr); CloseHandle(h); mz_free(b);
      g_zip = nullptr; UnzipAsync(tz); Wait([] { return g_zip; }, 20000); Say(g_zip && Exists(Join(g_zip->path, L"fine.txt")) && !Exists(Join(zd, L"out.txt")) && !Exists(Join(root, L"out.txt")) && !Exists(L"C:\\out.txt"), L"a harmful ZIP can't write outside its folder"); }
    if (OpenClipboard(g_wnd)) { EmptyClipboard(); HDC dc = GetDC(nullptr); SetClipboardData(CF_BITMAP, CreateCompatibleBitmap(dc, 40, 30)); ReleaseDC(nullptr, dc); CloseClipboard(); wstring z = SaveClipboard(root); Say(Ext(z) == L".png" && Exists(z), L"paste a copied picture as a file", Leaf(z)); CopyText(L"hello \x05E9\x05DC\x05D5\x05DD"); z = SaveClipboard(root); Say(Ext(z) == L".txt" && Exists(z), L"paste copied text as a file", Leaf(z)); }
    for (const wchar_t* x : {L"file10.txt", L"file2.txt", L"File1.txt"}) Put(Join(two, x), "12345");
    ListAsync(two, 5, false, 0, false); double ms = Wait([] { return g_listed; }); bool ok = g_listed && g_listed->items.size() == 4 && g_listed->items[0].name == L"File1.txt" && g_listed->items[1].name == L"file2.txt" && g_listed->items[2].name == L"file10.txt"; Say(ok, L"list a folder in natural order", F(L"%.1f ms", ms));
    g_listed = nullptr; ListAsync(L"C:\\Windows\\System32", 6, true, 0, false); ms = Wait([] { return g_listed; }, 15000); Say(g_listed && g_listed->items.size() > 1000, L"list a big folder", g_listed ? F(L"%d items in %.0f ms", (int)g_listed->items.size(), ms) : L"");
    wstring deep = root; for (int i = 0; i < 12; i++) { deep = Join(deep, L"a folder with quite a long name"); CreateDirectoryW((L"\\\\?\\" + deep).c_str(), nullptr); } Put(L"\\\\?\\" + Join(deep, L"end.txt"), "x");
    g_listed = nullptr; ListAsync(deep, 7, false, 0, false); Wait([] { return g_listed; }); Say(g_listed && g_listed->items.size() == 1 && g_listed->error.empty(), L"very long paths", F(L"%d letters", (int)deep.size()));
    g_listed = nullptr; ListAsync(L"C:\\System Volume Information", 8, false, 0, false); Wait([] { return g_listed; }); Say(g_listed && !g_listed->error.empty(), L"a folder Windows won't open", g_listed ? g_listed->error : L"");
    DrivesAsync(); Wait([] { return g_dr; }); Say(g_dr && !g_dr->empty() && g_dr->front().total, L"drives", g_dr ? F(L"%d", (int)g_dr->size()) : L"");

    std::vector<wstring> got; bool cut = false; ToClipboard({he, two}, true); Say(FromClipboard(got, cut) && cut && got.size() == 2 && got[0] == he, L"cut and paste with Windows Explorer's format"); if (OpenClipboard(g_wnd)) { EmptyClipboard(); CloseClipboard(); }
    {
        const wstring b = L"Software\\Shelf selftest"; auto get = [&](const wchar_t* k) { wchar_t t[600]{}; DWORD n = sizeof t; RegGetValueW(HKEY_CURRENT_USER, (b + k).c_str(), nullptr, RRF_RT_REG_SZ, nullptr, t, &n); return wstring(t); };
        RegDeleteTreeW(HKEY_CURRENT_USER, b.c_str()); RegSetKeyValueW(HKEY_CURRENT_USER, (b + L"\\Drive\\shell").c_str(), nullptr, REG_SZ, L"Other", 12); const wchar_t* we = L"\\CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\\shell\\opennewwindow\\command";
        SetDefault(true, b); bool on = IsDefault(b) && InExplorer(b) && get(L"\\Drive\\shell") == L"Shelf" && !get(we).empty() && get(L"\\Directory\\shell\\open\\command").find(L"%1") != wstring::npos && get(L"\\Drive\\shell\\explore\\command").find(L"%1") != wstring::npos; SetDefault(true, b);
        SetDefault(false, b); bool off = !IsDefault(b) && get(L"\\Directory\\shell").empty() && get(L"\\Drive\\shell") == L"Other" && get(we).empty() && get(L"\\Directory\\shell\\open\\command").empty() && get(L"\\Drive\\shell\\explore\\command").empty(); SetDefault(true, b); SetInExplorer(false, b);
        Say(on && off && !InExplorer(b) && !IsDefault(b) && get(L"\\Drive\\shell") == L"Other", L"opening folders with Shelf, on and off (in a practice copy)"); RegDeleteTreeW(HKEY_CURRENT_USER, b.c_str());
    }
    Ent e; e.name = L"explorer.exe"; e.dir = L"C:\\Windows"; std::shared_ptr<const Pixels> p; ms = Wait([&] { return bool(p = FileIcon(e, true)); }); Say(p && p->w >= 48, L"program icons", p ? F(L"%d px, %.0f ms", p->w, ms) : L"");
    Ent w; for (const wchar_t* x : {L"C:\\Windows\\Web\\Wallpaper\\Windows\\img0.jpg", L"C:\\Windows\\Web\\Screen\\img100.jpg", L"C:\\Windows\\Web\\Screen\\img101.jpg"}) if (Exists(x)) { w.dir = Parent(x); w.name = Leaf(x); w.size = 1; break; }
    if (!w.name.empty()) { p.reset(); ms = Wait([&] { return bool(p = Thumb(w, 256)); }); bool colour = false; if (p) for (auto x : p->px) if ((x & 0xFFFFFF) && (x & 0xFFFFFF) != (p->px[0] & 0xFFFFFF)) { colour = true; break; } Say(colour, L"picture thumbnails", p ? F(L"%d x %d, %.0f ms", p->w, p->h, ms) : L""); DetailAsync(w); Wait([] { return g_det; }); Say(g_det && !g_det->extra.empty(), L"picture size", g_det ? g_det->extra : L""); }

    EvState st = EvCheck(); const wchar_t* sn[] = {L"not found", L"installed, not running", L"reading drives", L"ready"}; bool began = false; if (st == EV_STOPPED) began = EvStart();
    Wait([&] { return (st = EvCheck()) == EV_READY; }, began ? 40000 : 3000); Say(st == EV_READY, L"Everything is connected", wstring(sn[st]) + (began ? L", started by this test" : L""));
    if (st == EV_READY) {
        g_got = false; bool sent = EvQuery(Q_SEARCH, 3, L"ext:exe", 0, false, 1000); ms = Wait([] { return g_got; }); Say(sent && g_got && g_rep.gen == 3 && g_rep.total > 50 && !g_rep.items.empty() && !g_rep.items[0].name.empty() && !g_rep.items[0].dir.empty(), L"search the whole PC", F(L"%d programs found in %.1f ms", (int)g_rep.total, ms));
        g_got = false; EvQuery(Q_SEARCH, 4, EvInside(L"C:\\Windows\\Fonts") + L"ext:ttf", 3, true, 1000); Wait([] { return g_got; }); bool in = !g_rep.items.empty(); for (auto& x : g_rep.items) in &= !_wcsnicmp(x.dir.c_str(), L"C:\\Windows\\Fonts", 16); Say(in, L"search inside one folder", F(L"%d fonts", (int)g_rep.total));
        g_got = false; EvQuery(Q_RECENT, 1, L"file: <" + EvInside(Known(FOLDERID_Downloads)) + L"|" + EvInside(Known(FOLDERID_Documents)) + L"|" + EvInside(Known(FOLDERID_Desktop)) + L"> !ext:lnk;ini;tmp !attrib:H !\\node_modules\\ !\\.git\\", 1, true, 30); Wait([] { return g_got; }); Say(g_got && !g_rep.items.empty(), L"newest files for Home", F(L"%d of %d", (int)g_rep.items.size(), (int)g_rep.total));
        bool fs = EvHasFolderSizes(); g_got = false; EvQuery(Q_SIZES, 5, L"folder: parent:\"C:\\\"", 3, true, 20000); Wait([] { return g_got; }); wstring s; for (auto& x : g_rep.items) if (x.name == L"Windows") s = x.size == UNKNOWN ? L"unknown" : Bytes((double)x.size); Say(!g_rep.items.empty(), L"folders in C:", F(L"%d, Windows is ", (int)g_rep.items.size()) + s + (fs ? L", folder sizes on" : L", folder sizes are OFF in Everything"));
    }
    { std::vector<Ent> v; unsigned s = 1; for (int i = 0; i < 20000; i++) { s = s * 1664525 + 1013904223; Ent x; x.name = F(L"holiday photo %d (%d).jpg", (s >> 16) % 3000, (s >> 8) & 63); x.size = s; v.push_back(x); } LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); SortEnts(v, 0, false); QueryPerformanceCounter(&b); bool ok = true; int odd = 0; for (size_t i = 1; i < v.size(); i++) odd += StrCmpLogicalW(v[i - 1].name.c_str(), v[i].name.c_str()) > 0; ok = !odd; double ms = double(b.QuadPart - a.QuadPart) * 1000 / f.QuadPart;
      auto o = v; std::reverse(o.begin(), o.end()); QueryPerformanceCounter(&a); std::sort(o.begin(), o.end(), [](auto& x, auto& y) { return StrCmpLogicalW(x.name.c_str(), y.name.c_str()) < 0; }); QueryPerformanceCounter(&b); Say(ok, L"sort 20,000 files in Windows' order", F(L"%.0f ms, asking Windows pair by pair takes %.0f ms, %d out of place", ms, double(b.QuadPart - a.QuadPart) * 1000 / f.QuadPart, odd)); }
    { wstring h = Join(root, L"abc.txt"); CreateDirectoryW(root.c_str(), nullptr); Put(h, "abc"); wstring x = Hex(HashFile(h)); Say(x == L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", L"SHA-256 checksum", x.substr(0, 12)); }
    { wstring dd = Join(root, L"dups"), in = Join(dd, L"\x05E2\x05D5\x05EA\x05E7"); CreateDirectoryW(dd.c_str(), nullptr); CreateDirectoryW(in.c_str(), nullptr); std::string big(200000, 'a'); Put(Join(dd, L"a.bin"), big.c_str()); Put(Join(in, L"b.bin"), big.c_str()); big[199990] = 'b'; Put(Join(dd, L"almost.bin"), big.c_str()); Put(Join(dd, L"e1"), ""); Put(Join(dd, L"e2"), ""); CreateHardLinkW(Join(dd, L"link.bin").c_str(), Join(dd, L"a.bin").c_str(), nullptr);
      g_dup = nullptr; DupsAsync(dd, 9); Wait([] { return g_dup; }, 15000); Say(g_dup && g_dup->items.size() == 2 && g_dup->items[0].size == 200000, L"find duplicates (not fooled by nearly equal, empty or linked files)", g_dup ? F(L"%d found", (int)g_dup->items.size()) : L"no answer"); }
    Op all{Op::Delete, {root}}; all.forever = true; Do(all); Say(!Exists(root), L"clean up");
    fprintf(g_out, "\r\nRESULT: %d passed, %d failed\r\n", g_good, g_bad); fclose(g_out); return g_bad != 0;
}
