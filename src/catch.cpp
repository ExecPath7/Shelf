// Shelf.exe --catch: waits in the background without drawing anything. When a program opens a File Explorer window by itself,
// the folder is opened in Shelf instead. Windows tells us about new windows, so nothing runs in between.
#include "app.h"
#include <exdisp.h>
#include <shlwapi.h>
#include <servprov.h>
#include <shellapi.h>
#include <map>
#include <vector>

static const wchar_t *CATCHER = L"ShelfCatcher", *RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", *RUNNAME = L"Shelf folders";
static HWND g_me; struct Pending { ULONGLONG since, seen = 0; bool clear = false; }; static std::map<HWND, Pending> g_new; static ULONGLONG g_letThrough;

static wstring NameOf(PCIDLIST_ABSOLUTE id, SIGDN k) { PWSTR s = nullptr; wstring r; if (SUCCEEDED(SHGetNameFromIDList(id, k, &s)) && s) r = s; CoTaskMemFree(s); return r; }
// 0 not ready yet, 1 a folder (with what is selected in it), 2 something only File Explorer can show
static int WhatIsIn(HWND w, wstring& path, wstring& picked) {
    ComPtr<IShellWindows> all; long n = 0; if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, (void**)all.GetAddressOf())) || FAILED(all->get_Count(&n))) return 0;
    for (long i = 0; i < n; i++) {
        VARIANT v; VariantInit(&v); v.vt = VT_I4; v.lVal = i; ComPtr<IDispatch> d; ComPtr<IWebBrowserApp> b; SHANDLE_PTR h = 0; if (all->Item(v, d.GetAddressOf()) != S_OK || !d || FAILED(d.As(&b)) || FAILED(b->get_HWND(&h)) || (HWND)h != w) continue;
        ComPtr<IServiceProvider> s; ComPtr<IShellBrowser> sb; ComPtr<IShellView> sv; ComPtr<IFolderView> fv; ComPtr<IPersistFolder2> pf; PIDLIST_ABSOLUTE id = nullptr;
        if (FAILED(b.As(&s)) || FAILED(s->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, (void**)sb.GetAddressOf())) || FAILED(sb->QueryActiveShellView(sv.GetAddressOf())) || FAILED(sv.As(&fv)) || FAILED(fv->GetFolder(IID_IPersistFolder2, (void**)pf.GetAddressOf())) || FAILED(pf->GetCurFolder(&id)) || !id) return 0;
        path = NameOf(id, SIGDN_FILESYSPATH); wstring name = path.empty() ? NameOf(id, SIGDN_DESKTOPABSOLUTEPARSING) : L""; CoTaskMemFree(id);
        if (path.empty()) { CharLowerBuffW(name.data(), (DWORD)name.size()); if (name.starts_with(L"::{20d04fe0") && name.size() < 45) path = L"home"; else if (name.starts_with(L"::{f874310e") || name.starts_with(L"::{679f85cb")) path = L"home"; else if (name.starts_with(L"::{645ff040")) path = BIN; else return 2; }
        else if (Archive(path) && Exists(path)) { path += L'\\'; return 1; } else if (!IsDir(path)) return 2;
        ComPtr<IEnumIDList> e; PITEMID_CHILD c = nullptr; ComPtr<IShellFolder> f; if (SUCCEEDED(fv->Items(SVGIO_SELECTION, IID_IEnumIDList, (void**)e.GetAddressOf())) && e && e->Next(1, &c, nullptr) == S_OK && c) { STRRET r; wchar_t x[2048] = L""; if (SUCCEEDED(fv->GetFolder(IID_IShellFolder, (void**)f.GetAddressOf())) && SUCCEEDED(f->GetDisplayNameOf(c, SHGDN_FORPARSING, &r))) StrRetToBufW(&r, c, x, 2048); picked = x; CoTaskMemFree(c); }
        return 1;
    }
    return 0;
}
static bool Folderish(HWND w) { wchar_t c[32]; return GetClassNameW(w, c, 32) && !wcscmp(c, L"CabinetWClass") && GetAncestor(w, GA_ROOT) == w; }
static void Clear(HWND w, bool on) { LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE); if (on) { SetWindowLongPtrW(w, GWL_EXSTYLE, ex | WS_EX_LAYERED); SetLayeredWindowAttributes(w, 0, 0, LWA_ALPHA); } else { SetLayeredWindowAttributes(w, 0, 255, LWA_ALPHA); SetWindowLongPtrW(w, GWL_EXSTYLE, ex & ~WS_EX_LAYERED); } }
static void CALLBACK Seen(HWINEVENTHOOK, DWORD, HWND w, LONG obj, LONG child, DWORD, DWORD) {
    if (obj != OBJID_WINDOW || child || !w || g_new.count(w) || !Folderish(w) || GetTickCount64() < g_letThrough || GetPropW(w, CATCHER)) return;
    SetPropW(w, CATCHER, (HANDLE)1); Clear(w, true); g_new[w] = {GetTickCount64(), 0, true}; SetTimer(g_me, 1, 15, nullptr);
}
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_APP) { g_letThrough = GetTickCount64() + 4000; return 1; }        // "Open in Windows Explorer" was picked in Shelf
    if (m == WM_CLOSE) { for (auto& [x, p] : g_new) Clear(x, false); DestroyWindow(h); return 0; }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (m == WM_TIMER) {
        static bool in; if (in) return 0; in = true; ULONGLONG now = GetTickCount64(); auto copy = g_new;       // asking File Explorer lets other messages in
        for (auto& [x, p] : copy) {
            if (!IsWindow(x)) { g_new.erase(x); continue; } wstring path, pick; int k = WhatIsIn(x, path, pick); auto& q = g_new[x]; if (k == 1 && !q.seen) q.seen = now;
            if (k == 2 || (k == 0 && now - p.since > 2500)) { Clear(x, false); SetForegroundWindow(x); g_new.erase(x); continue; }
            if (k != 1 || (pick.empty() && now - q.seen < 180)) continue;      // what should be selected arrives a moment later
            wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); wstring to = !pick.empty() ? pick : path; if (to == L"home") to.clear(); else if (to.back() == L'\\') to += L'\\'; AllowSetForegroundWindow(ASFW_ANY);
            if ((INT_PTR)ShellExecuteW(nullptr, nullptr, me, to.empty() ? L"" : (L"\"" + to + L"\"").c_str(), nullptr, SW_SHOWNORMAL) > 32) PostMessageW(x, WM_CLOSE, 0, 0); else Clear(x, false); g_new.erase(x);
        }
        if (g_new.empty()) { KillTimer(h, 1); SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1)); } in = false; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
int CatchRun() {
    if (HWND w = FindWindowW(CATCHER, nullptr)) { (void)w; return 0; } CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW c{}; c.lpfnWndProc = Proc; c.lpszClassName = CATCHER; RegisterClassW(&c); g_me = CreateWindowW(CATCHER, VERSION, 0, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    HWINEVENTHOOK a = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_SHOW, nullptr, Seen, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS); if (!g_me || !a) return 1;
    SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1)); MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); } UnhookWinEvent(a); return 0;
}
bool Catching() { DWORD n = 0; return !RegGetValueW(HKEY_CURRENT_USER, RUN, RUNNAME, RRF_RT_REG_SZ, nullptr, nullptr, &n); }
void SetCatching(bool on) {
    if (HWND w = FindWindowW(CATCHER, nullptr)) SendMessageTimeoutW(w, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG, 1500, nullptr);
    if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, RUNNAME); return; }
    wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); wstring s = L"\"" + wstring(me) + L"\" --catch"; RegSetKeyValueW(HKEY_CURRENT_USER, RUN, RUNNAME, REG_SZ, s.c_str(), DWORD((s.size() + 1) * 2)); ShellExecuteW(nullptr, nullptr, me, L"--catch", nullptr, SW_HIDE);
}
void MendCatching() { wchar_t b[1100]; DWORD n = sizeof b; if (RegGetValueW(HKEY_CURRENT_USER, RUN, RUNNAME, RRF_RT_REG_SZ, nullptr, b, &n)) return; wchar_t me[1024]; GetModuleFileNameW(nullptr, me, 1024); if (wstring(b) != L"\"" + wstring(me) + L"\" --catch" || !FindWindowW(CATCHER, VERSION)) SetCatching(true); }      // after an update the old one is still running: it makes room
void LetExplorerThrough() { if (HWND w = FindWindowW(CATCHER, nullptr)) SendMessageTimeoutW(w, WM_APP, 0, 0, SMTO_ABORTIFHUNG, 300, nullptr); }
