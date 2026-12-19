// Talks to voidtools' Everything the way its SDK does: window messages, no DLL and no plugin to install.
#include "app.h"
#include <shellapi.h>

#pragma pack(push, 1)
struct Query2 { DWORD reply, id, flags, offset, max, request, sort; };      // the search text follows
struct List2 { DWORD total, count, offset, request, sort; };
struct Item2 { DWORD flags, data; };
#pragma pack(pop)
enum { NAME_ = 1, PATH_ = 2, SIZE_ = 0x10, MODIFIED_ = 0x40, ATTR_ = 0x100 };
static const DWORD WANT = NAME_ | PATH_ | SIZE_ | MODIFIED_ | ATTR_;

static HWND Ev() {
    for (const wchar_t* c : {L"EVERYTHING_TASKBAR_NOTIFICATION", L"EVERYTHING_TASKBAR_NOTIFICATION_(1.5a)"}) if (HWND w = FindWindowW(c, nullptr)) return w;
    return nullptr;
}
static DWORD_PTR Ask(HWND w, WPARAM what, LPARAM l = 0) { DWORD_PTR r = 0; return SendMessageTimeoutW(w, WM_USER, what, l, SMTO_ABORTIFHUNG, 300, &r) ? r : 0; }

static wstring EvExe() {
    static wstring found; if (!found.empty() && Exists(found)) return found;
    wchar_t b[1024]; std::vector<wstring> tries;
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) for (DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
        DWORD s = sizeof b; if (!RegGetValueW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\Everything.exe", nullptr, RRF_RT_REG_SZ | view, nullptr, b, &s)) tries.push_back(b);
        for (const wchar_t* k : {L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Everything", L"SOFTWARE\\voidtools\\Everything"})
            for (const wchar_t* v : {L"InstallLocation", L"DisplayIcon"}) { s = sizeof b; if (!RegGetValueW(root, k, v, RRF_RT_REG_SZ | view, nullptr, b, &s)) tries.push_back(b); }
    }
    for (const wchar_t* e : {L"ProgramW6432", L"ProgramFiles(x86)", L"LOCALAPPDATA"}) if (GetEnvironmentVariableW(e, b, 1024)) for (const wchar_t* n : {L"\\Everything", L"\\Everything 1.5a", L"\\Programs\\Everything"}) tries.push_back(wstring(b) + n);
    for (auto t : tries) {
        t.erase(std::remove(t.begin(), t.end(), L'"'), t.end()); if (auto c = t.rfind(L','); c != t.npos && c > t.size() - 4) t.resize(c);
        for (const wstring& p : {t, Join(t, L"Everything.exe"), Join(t, L"Everything64.exe")}) if (Ext(p) == L".exe" && Leaf(p).find(L"verything") != wstring::npos && Exists(p) && !IsDir(p)) return found = p;
    }
    return L"";
}
EvState EvCheck() {
    HWND w = Ev(); if (!w) return EvExe().empty() ? EV_MISSING : EV_STOPPED;
    return Ask(w, 401) ? EV_READY : EV_LOADING;
}
bool EvStart() {
    wstring e = EvExe(); if (e.empty()) return false;
    return (INT_PTR)ShellExecuteW(g_wnd, nullptr, e.c_str(), L"-startup", Parent(e).c_str(), SW_SHOWMINNOACTIVE) > 32;
}
bool EvHasFolderSizes() { HWND w = Ev(); return w && Ask(w, 411, 2); }
wstring EvInside(const wstring& f) { return L"\"" + f + (f.empty() || f.back() != L'\\' ? L"\\" : L"") + L"\" "; }

bool EvQuery(EvKind kind, unsigned gen, const wstring& text, int sort, bool desc, DWORD max, DWORD offset) {
    HWND w = Ev(); if (!w) return false;
    static const DWORD by[] = {1, 13, 7, 5};       // name, modified, extension, size
    std::vector<BYTE> b(sizeof(Query2) + (text.size() + 1) * 2); auto* q = (Query2*)b.data();
    *q = {(DWORD)(UINT_PTR)g_wnd, 0x53480000u | DWORD(kind) << 12 | (gen & 0xFFF), 0, offset, max, WANT, by[sort & 3] + (desc ? 1 : 0)};
    memcpy(b.data() + sizeof(Query2), text.c_str(), (text.size() + 1) * 2);
    COPYDATASTRUCT c{18, (DWORD)b.size(), b.data()}; DWORD_PTR r = 0;
    return SendMessageTimeoutW(w, WM_COPYDATA, (WPARAM)g_wnd, (LPARAM)&c, SMTO_ABORTIFHUNG, 1000, &r) && r;
}
// Everything here comes from another program, so every length and offset is checked against what was really sent.
bool EvMessage(const COPYDATASTRUCT* c, EvReply& o) {
    if ((c->dwData & 0xFFFF0000u) != 0x53480000u || c->cbData < sizeof(List2) || !c->lpData) return false;
    const BYTE *b = (const BYTE*)c->lpData, *end = b + c->cbData; List2 l; memcpy(&l, b, sizeof l);
    o.kind = EvKind(c->dwData >> 12 & 15); o.gen = c->dwData & 0xFFF; o.total = l.total; o.offset = l.offset;
    if (l.count > (c->cbData - sizeof(List2)) / sizeof(Item2)) return true;
    o.items.reserve(l.count);
    for (DWORD i = 0; i < l.count; i++) {
        Item2 it; memcpy(&it, b + sizeof(List2) + i * sizeof(Item2), sizeof it); if (it.data >= c->cbData) break;
        const BYTE* p = b + it.data; Ent e; e.size = UNKNOWN; bool ok = true;
        auto num = [&](auto& v) { if (size_t(end - p) < sizeof v) ok = false; else memcpy(&v, p, sizeof v), p += sizeof v; };
        auto str = [&](wstring& v) { DWORD n = 0; num(n); if (!ok || n > 33000 || size_t(end - p) < (size_t(n) + 1) * 2) { ok = false; return; } v.resize(n); memcpy(v.data(), p, n * 2); p += (n + 1) * 2; };
        if (l.request & NAME_) str(e.name);
        if (ok && l.request & PATH_) str(e.dir);
        if (ok && l.request & SIZE_) num(e.size);
        if (ok && l.request & MODIFIED_) num(e.time);
        if (ok && l.request & ATTR_) num(e.attr);
        if (!ok) break;
        if (it.flags & 3) e.attr |= FILE_ATTRIBUTE_DIRECTORY;
        if (e.attr == INVALID_FILE_ATTRIBUTES) e.attr = it.flags & 3 ? FILE_ATTRIBUTE_DIRECTORY : 0;
        if (e.time == UNKNOWN) e.time = 0;
        if (e.dir.size() == 2 && e.dir[1] == L':') e.dir += L'\\';
        o.items.push_back(std::move(e));
    }
    return true;
}
