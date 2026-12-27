// Places that aren't plain folders: phones and cameras, the Recycle Bin, network computers and the inside of archives.
// Windows' shell knows how to list them. They travel through Shelf as their shell name instead of a path.
#include "app.h"
#include <shlwapi.h>
#include <shellapi.h>
#include <map>
#include <mutex>
#include <set>
#include <thread>

static std::mutex g_lock; static std::map<wstring, std::pair<wstring, wstring>> g_known;      // shell name -> (what to call it, what is above it)
static wstring Low(wstring p) { CharLowerBuffW(p.data(), (DWORD)p.size()); return p; }
void KnowPlace(const wstring& p, const wstring& name, const wstring& above) { std::lock_guard g(g_lock); if (g_known.size() > 20000) g_known.clear(); g_known[Low(p)] = {name, above}; }
bool PlaceName(const wstring& p, wstring& name, wstring& above) { if (IsBin(p)) { name = L"Recycle Bin"; above.clear(); return true; } if (p == NETWORK) { name = L"Network"; above.clear(); return true; } std::lock_guard g(g_lock); auto i = g_known.find(Low(p)); if (i == g_known.end()) return false; name = i->second.first; above = i->second.second; return true; }
static bool Server(const wstring& p) { return p.size() > 2 && p.starts_with(L"\\\\") && p[2] != L'?' && p.find(L'\\', 2) == p.npos; }
bool IsBin(const wstring& p) { return !lstrcmpiW(p.c_str(), BIN); }
bool Special(const wstring& p) { if (p.starts_with(L"::{") || Server(p)) return true; if (p.size() < 4 || p[1] != L':') return false; std::lock_guard g(g_lock); return !g_known.empty() && g_known.count(Low(p)); }

template <class T> static ComPtr<T> Make(const wstring& p, REFIID iid) { ComPtr<T> o; SHCreateItemFromParsingName(p.c_str(), nullptr, iid, (void**)o.GetAddressOf()); return o; }
static wstring Name(IShellItem* i, SIGDN k) { PWSTR s = nullptr; wstring r; if (SUCCEEDED(i->GetDisplayName(k, &s)) && s) r = s; CoTaskMemFree(s); return r; }
static const PROPERTYKEY kSize{{0xB725F130, 0x47EF, 0x101A, {0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC}}, 12}, kTime{{0xB725F130, 0x47EF, 0x101A, {0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC}}, 14}, kName{{0xB725F130, 0x47EF, 0x101A, {0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC}}, 10},
    kFrom{{0x9B174B33, 0x40FF, 0x11D2, {0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71}}, 2}, kGone{{0x9B174B33, 0x40FF, 0x11D2, {0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71}}, 3};
static wstring Str(IShellItem2* i, const PROPERTYKEY& k) { PWSTR s = nullptr; wstring r; if (SUCCEEDED(i->GetString(k, &s)) && s) r = s; CoTaskMemFree(s); return r; }

std::atomic<bool> g_listing[4096];
void PlaceAsync(const wstring& path, unsigned gen, bool hidden, int sort, bool desc) {
    g_listing[gen & 4095] = true;
    std::thread([=] {
        OleInitialize(nullptr); bool bin = IsBin(path); std::vector<Ent> all; wstring error; ULONGLONG next = GetTickCount64() + 350, step = 500;
        auto send = [&](bool more) { auto* r = new Listed{gen, path, error, all}; r->more = more; SortEnts(r->items, sort, desc, !bin || sort != 1); if (!PostMessageW(g_wnd, M_LISTED, 0, (LPARAM)r)) delete r; };
        { ComPtr<IShellItem> f = Make<IShellItem>(path, IID_IShellItem); ComPtr<IEnumShellItems> en;
          if (!f || FAILED(f->BindToHandler(nullptr, BHID_EnumItems, IID_IEnumShellItems, (void**)en.GetAddressOf())) || !en) error = path.starts_with(L"\\\\") || path == NETWORK ? L"This network place can't be reached." : L"Windows can't open this. If it's a phone, unlock it and allow access.";
          else for (IShellItem* raw = nullptr; g_listing[gen & 4095] && en->Next(1, &raw, nullptr) == S_OK; raw = nullptr) {
            ComPtr<IShellItem> i; i.Attach(raw); ComPtr<IShellItem2> two; i.As(&two); SFGAOF a = 0; i->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM | SFGAO_HIDDEN, &a); if (a & SFGAO_HIDDEN && !hidden && !bin) continue;
            Ent e; e.real = Name(i.Get(), SIGDN_DESKTOPABSOLUTEPARSING); e.dir = path; e.name = two ? Str(two.Get(), kName) : L""; if (e.name.empty()) e.name = Name(i.Get(), SIGDN_NORMALDISPLAY); if (e.name.empty() || e.real.empty()) continue;
            bool folder = (a & SFGAO_FOLDER) && !(a & SFGAO_STREAM); if (bin && IsDir(e.real)) folder = true; if (bin && !IsDir(e.real) && Exists(e.real)) folder = false; e.attr = folder ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL; e.size = UNKNOWN; ULONGLONG n = 0; FILETIME t{};
            if (two) { if ((!folder || bin) && SUCCEEDED(two->GetUInt64(kSize, &n))) e.size = n; if (SUCCEEDED(two->GetFileTime(bin ? kGone : kTime, &t))) e.time = uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; if (bin) { e.dir = Str(two.Get(), kFrom); if (Ext(e.name) != Ext(e.real) && !folder) e.name += Ext(e.real); } }
            if (folder && !bin) KnowPlace(e.real, e.name, path); all.push_back(std::move(e)); if (GetTickCount64() > next) { send(true); step *= 2; next = GetTickCount64() + step; }
          } }
        if (g_listing[gen & 4095]) send(false); OleUninitialize();
    }).detach();
}
// The things under "This PC" that aren't drives or folders: phones, cameras, players.
std::vector<Drive> Gadgets() {
    std::vector<Drive> v; ComPtr<IShellItem> pc = Make<IShellItem>(THISPC, IID_IShellItem); ComPtr<IEnumShellItems> en; if (!pc || FAILED(pc->BindToHandler(nullptr, BHID_EnumItems, IID_IEnumShellItems, (void**)en.GetAddressOf())) || !en) return v;
    for (IShellItem* raw = nullptr; v.size() < 12 && en->Next(1, &raw, nullptr) == S_OK; raw = nullptr) { ComPtr<IShellItem> i; i.Attach(raw); SFGAOF a = 0; i->GetAttributes(SFGAO_FILESYSTEM | SFGAO_FOLDER, &a); if (a & SFGAO_FILESYSTEM || !(a & SFGAO_FOLDER)) continue; Drive d; d.root = Name(i.Get(), SIGDN_DESKTOPABSOLUTEPARSING); d.name = Name(i.Get(), SIGDN_NORMALDISPLAY); d.type = GADGET; if (d.root.find(L"\\\\?\\") == wstring::npos) continue; KnowPlace(d.root, d.name, L""); v.push_back(d); }
    return v;
}
wstring ShellTarget(const wstring& s) {      // "shell:startup" and the like, as a folder or a place
    PIDLIST_ABSOLUTE id = nullptr; wstring r; if (FAILED(SHParseDisplayName(s.c_str(), nullptr, &id, 0, nullptr)) || !id) return r;
    ComPtr<IShellItem> i; if (SUCCEEDED(SHCreateItemFromIDList(id, IID_IShellItem, (void**)i.GetAddressOf()))) { SFGAOF a = 0; i->GetAttributes(SFGAO_FOLDER, &a); if (a & SFGAO_FOLDER) { r = Name(i.Get(), SIGDN_FILESYSPATH); if (r.empty()) { r = Name(i.Get(), SIGDN_DESKTOPABSOLUTEPARSING); if (r.starts_with(L"::{") && !IsBin(r)) KnowPlace(r, Name(i.Get(), SIGDN_NORMALDISPLAY), L""); } } }
    CoTaskMemFree(id); return r;
}

// ---------- the commands Windows and other programs add to a file, run by name ----------
static ComPtr<IContextMenu> MenuOf(const std::vector<wstring>& p) {
    std::vector<PIDLIST_ABSOLUTE> ids; ComPtr<IShellItemArray> a; ComPtr<IContextMenu> c; for (auto& s : p) { PIDLIST_ABSOLUTE i = nullptr; if (SUCCEEDED(SHParseDisplayName(s.c_str(), nullptr, &i, 0, nullptr)) && i) ids.push_back(i); }
    if (!ids.empty() && SUCCEEDED(SHCreateShellItemArrayFromIDLists((UINT)ids.size(), (PCIDLIST_ABSOLUTE_ARRAY)ids.data(), a.GetAddressOf()))) a->BindToHandler(nullptr, BHID_SFUIObject, IID_IContextMenu, (void**)c.GetAddressOf());
    for (auto* i : ids) CoTaskMemFree(i); return c;
}
bool RunVerb(const std::vector<wstring>& p, const wchar_t* verb, bool quiet) {       // no verb: whatever a double-click does
    auto c = MenuOf(p); if (!c) return false; HMENU m = CreatePopupMenu(); int id = -1;
    if (SUCCEEDED(c->QueryContextMenu(m, 0, 1, 0x7FFF, verb ? CMF_NORMAL | CMF_EXTENDEDVERBS : CMF_DEFAULTONLY))) {
        if (!verb) { UINT d = GetMenuDefaultItem(m, FALSE, 0); if (d != UINT(-1)) id = int(d) - 1; }
        else for (int k = 0, n = GetMenuItemCount(m); k < n && id < 0; k++) { UINT x = GetMenuItemID(m, k); wchar_t b[200] = L""; if (x == UINT(-1) || !x) continue; if (SUCCEEDED(c->GetCommandString(x - 1, GCS_VERBW, nullptr, (LPSTR)b, 199)) && !lstrcmpiW(b, verb)) id = int(x) - 1; }
    }
    bool ok = false; if (id >= 0) { CMINVOKECOMMANDINFOEX v{sizeof v}; v.fMask = CMIC_MASK_UNICODE | (quiet ? CMIC_MASK_FLAG_NO_UI : 0); v.hwnd = g_wnd; v.lpVerb = MAKEINTRESOURCEA(id); v.lpVerbW = MAKEINTRESOURCEW(id); v.nShow = SW_SHOWNORMAL; HRESULT h = c->InvokeCommand((CMINVOKECOMMANDINFO*)&v); ok = SUCCEEDED(h) || h == HRESULT_FROM_WIN32(ERROR_CANCELLED); }
    DestroyMenu(m); return ok;
}
bool ShareFiles(const std::vector<wstring>& p) {      // see share.cpp
    wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); wstring c = L"\"" + wstring(me) + L"\" --share " + std::to_wstring((UINT_PTR)g_wnd); for (auto& f : p) c += L" \"" + f + L"\""; if (c.size() > 30000) return false; STARTUPINFOW s{sizeof s}; PROCESS_INFORMATION i{}; if (!CreateProcessW(me, c.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &s, &i)) return false;
    AllowSetForegroundWindow(i.dwProcessId); CloseHandle(i.hThread); std::thread([h = i.hProcess] { DWORD e = 0; if (WaitForSingleObject(h, 25000) == WAIT_OBJECT_0 && GetExitCodeProcess(h, &e) && e > 1 && e < 10) PostMessageW(g_wnd, M_NOSHARE, e, 0); CloseHandle(h); }).detach(); return true;
}
// Everything in the bin is two files: $Rabc.txt is the thing itself and $Iabc.txt says what it was called and where it was.
static wstring Note(const wstring& real) { wstring n = Leaf(real); return InBin(real) && n.size() > 2 && n[0] == L'$' && towupper(n[1]) == L'R' && IsDir(Parent(Parent(real))) ? Join(Parent(real), L"$I" + n.substr(2)) : L""; }
wstring BinOrigin(const wstring& real) {
    wstring p = Note(real), r; if (p.empty()) return r; HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); if (f == INVALID_HANDLE_VALUE) return r;
    std::vector<BYTE> b(70000); DWORD n = 0; ReadFile(f, b.data(), (DWORD)b.size(), &n, nullptr); CloseHandle(f); if (n < 28) return r; int64_t v; memcpy(&v, b.data(), 8); size_t at = 24, len = 260; if (v == 2) { DWORD k; memcpy(&k, &b[24], 4); at = 28, len = k; } else if (v != 1) return r;
    len = std::min(len, (n - at) / 2); r.resize(len); memcpy(r.data(), &b[at], len * 2); r.resize(wcsnlen(r.data(), len)); return Leaf(r).empty() ? L"" : r;
}
void BinForget(const wstring& real) { wstring p = Note(real); if (!p.empty() && !Exists(real)) DeleteFileW(p.c_str()); }
// The bin's own idea of these things, so every program sees their real names
IDataObject* BinData(const std::vector<wstring>& reals) {
    PIDLIST_ABSOLUTE bin = nullptr; ComPtr<IShellFolder> f; ComPtr<IEnumIDList> en; IDataObject* d = nullptr; std::set<wstring> want; for (auto& r : reals) want.insert(Low(r)); std::vector<PITEMID_CHILD> hit;
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &bin))) return nullptr;
    if (SUCCEEDED(SHBindToObject(nullptr, bin, nullptr, IID_IShellFolder, (void**)f.GetAddressOf())) && SUCCEEDED(f->EnumObjects(nullptr, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, en.GetAddressOf())) && en) {
        PITEMID_CHILD it; while (en->Next(1, &it, nullptr) == S_OK) { STRRET s; wchar_t real[1024] = L""; if (SUCCEEDED(f->GetDisplayNameOf(it, SHGDN_FORPARSING, &s))) StrRetToBufW(&s, it, real, 1024); if (want.count(Low(real))) hit.push_back(it); else CoTaskMemFree(it); }
        if (!hit.empty()) f->GetUIObjectOf(nullptr, (UINT)hit.size(), (PCUITEMID_CHILD_ARRAY)hit.data(), IID_IDataObject, nullptr, (void**)&d); for (auto* p : hit) CoTaskMemFree(p);
    }
    CoTaskMemFree(bin); return d;
}
int BinVerb(const std::vector<wstring>& reals, const char* verb) {      // "undelete" or "delete", for things in the Recycle Bin
    PIDLIST_ABSOLUTE bin = nullptr; ComPtr<IShellFolder> f; ComPtr<IEnumIDList> en; int n = 0; std::set<wstring> want; for (auto& r : reals) want.insert(Low(r));
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_RecycleBinFolder, 0, nullptr, &bin))) return 0; std::vector<PITEMID_CHILD> got, hit;
    if (SUCCEEDED(SHBindToObject(nullptr, bin, nullptr, IID_IShellFolder, (void**)f.GetAddressOf())) && SUCCEEDED(f->EnumObjects(g_wnd, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS | SHCONTF_INCLUDEHIDDEN, en.GetAddressOf())) && en) {
        PITEMID_CHILD it; while (en->Next(1, &it, nullptr) == S_OK) { got.push_back(it); STRRET s; wchar_t real[1024] = L""; if (SUCCEEDED(f->GetDisplayNameOf(it, SHGDN_FORPARSING, &s))) StrRetToBufW(&s, it, real, 1024); if (want.count(Low(real))) hit.push_back(it); }
        if (*verb == 'd' && !hit.empty()) {      // Shelf has asked already: Windows' own command would ask a second time
            ComPtr<IFileOperation> op; bool cut = false; if (SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, (void**)op.GetAddressOf()))) { op->SetOwnerWindow(g_wnd); op->SetOperationFlags(FOF_NOCONFIRMATION | FOF_NOERRORUI); for (auto* h : hit) { ComPtr<IShellItem> i; if (SUCCEEDED(SHCreateItemWithParent(bin, f.Get(), h, IID_IShellItem, (void**)i.GetAddressOf()))) cut |= SUCCEEDED(op->DeleteItem(i.Get(), nullptr)); } if (cut && SUCCEEDED(op->PerformOperations())) { BOOL no = FALSE; op->GetAnyOperationsAborted(&no); if (!no) n = (int)hit.size(); } }
        }
        ComPtr<IContextMenu> c; if (*verb != 'd' && !hit.empty() && SUCCEEDED(f->GetUIObjectOf(g_wnd, (UINT)hit.size(), (PCUITEMID_CHILD_ARRAY)hit.data(), IID_IContextMenu, nullptr, (void**)c.GetAddressOf()))) { HMENU m = CreatePopupMenu(); c->QueryContextMenu(m, 0, 1, 0x7FFF, CMF_NORMAL); CMINVOKECOMMANDINFO i{sizeof i}; i.hwnd = g_wnd; i.lpVerb = verb; i.nShow = SW_SHOWNORMAL; if (SUCCEEDED(c->InvokeCommand(&i))) n = (int)hit.size(); DestroyMenu(m); }
        for (auto* p : got) CoTaskMemFree(p);
    }
    CoTaskMemFree(bin); return n;
}
bool Shortcut(const wstring& to, const wstring& dir, wstring& made) {
    ComPtr<IShellLinkW> l; ComPtr<IPersistFile> f; wstring n = Leaf(to); if (n.size() <= 3 && n.find(L':') != n.npos) n = L"Drive " + n.substr(0, 1); made = FreeName(dir, n + L" - Shortcut", L".lnk");
    return SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)l.GetAddressOf())) && SUCCEEDED(l->SetPath(to.c_str())) && SUCCEEDED(l->SetWorkingDirectory(Parent(to).c_str())) && SUCCEEDED(l.As(&f)) && SUCCEEDED(f->Save(made.c_str(), TRUE));
}
void NetworkDrive(bool add) { static auto f = (DWORD(WINAPI*)(HWND, DWORD))(void*)GetProcAddress(LoadLibraryExW(L"mpr.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "WNetConnectionDialog"), g = (DWORD(WINAPI*)(HWND, DWORD))(void*)GetProcAddress(GetModuleHandleW(L"mpr.dll"), "WNetDisconnectDialog"); if (auto x = add ? f : g) x(g_wnd, 1); DrivesAsync(); }
bool ExplorerOpens(const wstring& ext) {       // does Windows itself look after this kind of archive, or did you pick a program for it?
    wchar_t b[1024]; DWORD n = 1024; if (FAILED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, ext.c_str(), L"open", b, &n)) && FAILED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, ext.c_str(), nullptr, b, (n = 1024, &n)))) return ext == L".zip"; return Low(b).ends_with(L"\\explorer.exe") || Low(b).ends_with(L"\\shelf.exe");
}

// ---------- the "New" menu: what the programs on this PC registered with Windows ----------
std::vector<NewKind> NewKinds() {
    std::vector<NewKind> v; DWORD n = 0; const wchar_t* k = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Discardable\\PostSetup\\ShellNew"; std::vector<wstring> ext;
    if (!RegGetValueW(HKEY_CURRENT_USER, k, L"Classes", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &n) && n > 4) { std::vector<wchar_t> b(n / 2 + 2); if (!RegGetValueW(HKEY_CURRENT_USER, k, L"Classes", RRF_RT_REG_MULTI_SZ, nullptr, b.data(), &n)) for (const wchar_t* p = b.data(); *p; p += wcslen(p) + 1) if (*p == L'.' && wcslen(p) < 12) ext.push_back(p); }
    std::set<wstring> had{L".txt", L".lnk", L".library-ms", L".contact"};
    for (auto& x : ext) {
        if (!had.insert(Low(x)).second) continue; wchar_t id[200] = L""; DWORD z = sizeof id; RegGetValueW(HKEY_CLASSES_ROOT, x.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, id, &z); NewKind q; q.ext = x; bool ok = false;
        for (wstring key : {x + L"\\ShellNew", x + L"\\" + id + L"\\ShellNew"}) {
            wchar_t f[1024] = L""; DWORD fz = sizeof f, t = 0; if (!RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), L"FileName", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &t, f, &fz) && *f) { wstring p = f; if (p.find(L'\\') == p.npos) { wchar_t w[MAX_PATH]; GetWindowsDirectoryW(w, MAX_PATH); p = wstring(w) + L"\\ShellNew\\" + p; } if (Exists(p)) { q.from = p; ok = true; break; } }
            DWORD dz = 0; if (!RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), L"Data", RRF_RT_ANY, nullptr, nullptr, &dz) && dz && dz < 1 << 20) { q.data.resize(dz); if (!RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), L"Data", RRF_RT_ANY, &t, q.data.data(), &dz)) { q.data.resize(dz); if (t == REG_SZ) { std::string u; for (size_t i = 0; i + 1 < q.data.size(); i += 2) if (q.data[i]) u += char(q.data[i]); q.data.assign(u.begin(), u.end()); } ok = true; break; } }
            if (!RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), L"NullFile", RRF_RT_ANY, nullptr, nullptr, &dz)) { ok = true; break; }
        }
        if (!ok) continue; Ent e; e.name = L"x" + x; q.name = TypeName(e); v.push_back(q); if (v.size() >= 12) break;
    }
    return v;
}
bool MakeNew(const NewKind& k, const wstring& dir, wstring& made) {
    made = FreeName(dir, L"New " + k.name, k.ext); if (!k.from.empty()) return CopyFileW(k.from.c_str(), made.c_str(), TRUE); HANDLE h = CreateFileW(made.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return false; DWORD n = 0; bool ok = k.data.empty() || WriteFile(h, k.data.data(), (DWORD)k.data.size(), &n, nullptr); CloseHandle(h); return ok;
}
