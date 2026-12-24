// Shelf.exe --share <window> <files>: shows Windows' share window for some files, in a process of its own,
// so nothing that goes wrong inside Windows' sharing can reach the window you work in.
#include "app.h"
#include "ui.h"
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>
#include <asyncinfo.h>
#include <eventtoken.h>

static const IID kInterop{0x3A3DCD6C, 0x3EAB, 0x43DC, {0xBC, 0xDE, 0x45, 0x67, 0x1C, 0xE8, 0x00, 0xC8}}, kManager{0xA5CAEE9B, 0x8708, 0x49D1, {0x8D, 0x36, 0x67, 0xD2, 0x5A, 0x8D, 0xA0, 0x0C}}, kHandler{0xEC6F9CC8, 0x46D0, 0x5E0E, {0xB4, 0xD2, 0x7D, 0x77, 0x73, 0xAE, 0x37, 0xA0}},
    kFiles{0x5984C710, 0xDAF2, 0x43C8, {0x8B, 0xB4, 0xA4, 0xD3, 0xEA, 0xCF, 0xD0, 0x3F}}, kItem{0x4207A996, 0xCA2F, 0x42F7, {0xBD, 0xE8, 0x8B, 0x10, 0x45, 0x7A, 0x7F, 0x30}}, kList{0xBB8B8418, 0x65D1, 0x544B, {0xB0, 0x83, 0x6D, 0x17, 0x2F, 0x56, 0x8C, 0x73}}, kWalk{0x05B487C2, 0x3830, 0x5D3C, {0x98, 0xDA, 0x25, 0xFA, 0x11, 0x54, 0x2D, 0xBD}};
static const IID kAgile{0x94EA2B94, 0xE9CC, 0x49E0, {0xC0, 0xFF, 0xEE, 0x64, 0xCA, 0x8F, 0x5B, 0x90}}, kInspect{0xAF86E2E0, 0xB12D, 0x4C6A, {0x9C, 0x5A, 0xD7, 0xAA, 0x65, 0x10, 0x1E, 0x90}}, kInfo{0x00000036, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
#define CALL(n) virtual HRESULT STDMETHODCALLTYPE n
struct Props : IInspectable { CALL(get_Title)(HSTRING*) = 0; CALL(put_Title)(HSTRING) = 0; };
struct Walk : IInspectable { CALL(get_Current)(IInspectable**) = 0; CALL(get_HasCurrent)(boolean*) = 0; CALL(MoveNext)(boolean*) = 0; CALL(GetMany)(UINT32, IInspectable**, UINT32*) = 0; };
struct List : IInspectable { CALL(First)(Walk**) = 0; };
struct Package : IInspectable { CALL(GetView)(void**) = 0; CALL(get_Properties)(Props**) = 0; CALL(a1)() = 0; CALL(a2)() = 0; CALL(a3)() = 0; CALL(a4)() = 0; CALL(a5)() = 0; CALL(a6)() = 0; CALL(a7)() = 0; CALL(a8)() = 0; CALL(a9)() = 0; CALL(b1)() = 0; CALL(b2)() = 0; CALL(b3)() = 0; CALL(b4)() = 0; CALL(b5)() = 0; CALL(SetStorageItemsReadOnly)(List*) = 0; };
struct Request : IInspectable { CALL(get_Data)(Package**) = 0; };
struct Asked : IInspectable { CALL(get_Request)(Request**) = 0; };
struct Handler : IUnknown { CALL(Invoke)(IInspectable*, Asked*) = 0; };
struct Manager : IInspectable { CALL(add_DataRequested)(Handler*, EventRegistrationToken*) = 0; };
struct Interop : IUnknown { CALL(GetForWindow)(HWND, REFIID, void**) = 0; CALL(ShowShareUIForWindow)(HWND) = 0; };
struct Job : IInspectable { CALL(put_Completed)(void*) = 0; CALL(get_Completed)(void**) = 0; CALL(GetResults)(IInspectable**) = 0; };
struct Files : IInspectable { CALL(GetFileFromPathAsync)(HSTRING, Job**) = 0; };

static HRESULT(WINAPI* g_make)(PCNZWCH, UINT32, HSTRING*); static std::vector<ComPtr<IInspectable>> g_items; static wstring g_title; static bool g_asked;
static HSTRING Str(const wstring& s) { HSTRING h = nullptr; g_make(s.c_str(), (UINT32)s.size(), &h); return h; }
template <class T> struct Counted : T {
    LONG n = 1; STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&n); } STDMETHODIMP_(ULONG) Release() override { LONG k = InterlockedDecrement(&n); if (!k) delete this; return k; } virtual ~Counted() = default;
    HRESULT Give(REFIID i, void** o, const IID& mine, bool inspect) { if (i == IID_IUnknown || i == mine || i == kAgile || (inspect && i == kInspect)) { *o = (T*)this; AddRef(); return S_OK; } *o = nullptr; return E_NOINTERFACE; }
};
template <class T> struct Seen : Counted<T> { STDMETHODIMP GetIids(ULONG* n, IID** i) override { *n = 0; *i = nullptr; return S_OK; } STDMETHODIMP GetRuntimeClassName(HSTRING* h) override { *h = nullptr; return S_OK; } STDMETHODIMP GetTrustLevel(TrustLevel* t) override { *t = BaseTrust; return S_OK; } };
struct Walker : Seen<Walk> {
    size_t at = 0; STDMETHODIMP QueryInterface(REFIID i, void** o) override { return Give(i, o, kWalk, true); }
    HRESULT STDMETHODCALLTYPE get_Current(IInspectable** o) override { *o = nullptr; if (at >= g_items.size()) return (HRESULT)0x8000000B; return g_items[at].Get()->QueryInterface(kItem, (void**)o); }
    HRESULT STDMETHODCALLTYPE get_HasCurrent(boolean* b) override { *b = at < g_items.size(); return S_OK; } HRESULT STDMETHODCALLTYPE MoveNext(boolean* b) override { if (at < g_items.size()) at++; return get_HasCurrent(b); }
    HRESULT STDMETHODCALLTYPE GetMany(UINT32 room, IInspectable** o, UINT32* got) override { *got = 0; while (*got < room && at < g_items.size()) { if (FAILED(g_items[at].Get()->QueryInterface(kItem, (void**)&o[*got]))) return E_FAIL; at++; ++*got; } return S_OK; }
};
struct Lister : Seen<List> { STDMETHODIMP QueryInterface(REFIID i, void** o) override { return Give(i, o, kList, true); } HRESULT STDMETHODCALLTYPE First(Walk** o) override { *o = new Walker; return S_OK; } };
struct Asker : Counted<Handler> {
    STDMETHODIMP QueryInterface(REFIID i, void** o) override { return Give(i, o, kHandler, false); }
    HRESULT STDMETHODCALLTYPE Invoke(IInspectable*, Asked* a) override {
        ComPtr<Request> r; ComPtr<Package> d; ComPtr<Props> p; g_asked = true; if (!a || FAILED(a->get_Request(r.GetAddressOf())) || FAILED(r->get_Data(d.GetAddressOf())) || FAILED(d->get_Properties(p.GetAddressOf()))) return S_OK;
        p->put_Title(Str(g_title)); auto* l = new Lister; d->SetStorageItemsReadOnly(l); l->Release(); return S_OK;
    }
};
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static bool away; if (m == WM_ACTIVATE) { if (!LOWORD(w)) away = true; else if (away) SetTimer(h, 1, 2500, nullptr); }        // back again: the share window is gone, give the other program a moment
    if (m == WM_TIMER) { DestroyWindow(h); return 0; } if (m == WM_DESTROY) { PostQuitMessage(0); return 0; } return DefWindowProcW(h, m, w, l);
}
int ShareRun(HWND over, const std::vector<wstring>& files) {
    HMODULE c = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); if (!c || files.empty()) return 2; auto get = (HRESULT(WINAPI*)(HSTRING, REFIID, void**))(void*)GetProcAddress(c, "RoGetActivationFactory"); g_make = (HRESULT(WINAPI*)(PCNZWCH, UINT32, HSTRING*))(void*)GetProcAddress(c, "WindowsCreateString"); if (!get || !g_make) return 2;
    ComPtr<Files> f; ComPtr<Interop> i; ComPtr<Manager> m; if (FAILED(get(Str(L"Windows.Storage.StorageFile"), kFiles, (void**)f.GetAddressOf())) || FAILED(get(Str(L"Windows.ApplicationModel.DataTransfer.DataTransferManager"), kInterop, (void**)i.GetAddressOf()))) return 3;
    ULONGLONG end = GetTickCount64() + 12000; MSG q;
    for (auto& p : files) { ComPtr<Job> j; ComPtr<IAsyncInfo> n; if (FAILED(f->GetFileFromPathAsync(Str(p), j.GetAddressOf())) || FAILED(j.Get()->QueryInterface(kInfo, (void**)n.GetAddressOf()))) continue; AsyncStatus s = AsyncStatus::Started; while (SUCCEEDED(n->get_Status(&s)) && s == AsyncStatus::Started && GetTickCount64() < end) { while (PeekMessageW(&q, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&q); Sleep(5); } ComPtr<IInspectable> o; if (s == AsyncStatus::Completed && SUCCEEDED(j->GetResults(o.GetAddressOf())) && o) g_items.push_back(o); }
    if (g_items.empty()) return 4; g_title = files.size() == 1 ? Leaf(files[0]) : std::to_wstring(files.size()) + L" files";
    WNDCLASSW k{}; k.lpfnWndProc = Proc; k.lpszClassName = L"ShelfShare"; RegisterClassW(&k); RECT r{200, 200, 600, 500}; if (IsWindow(over)) GetWindowRect(over, &r); int w = r.right - r.left, h = r.bottom - r.top;
    HWND me = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, L"ShelfShare", L"Shelf", WS_POPUP, r.left + w / 4, r.top + h / 4, w / 2, h / 2, nullptr, nullptr, nullptr, nullptr); SetLayeredWindowAttributes(me, 0, 1, LWA_ALPHA); ShowWindow(me, SW_SHOW); SetForegroundWindow(me);
    EventRegistrationToken t{}; auto* a = new Asker; HRESULT hr = i->GetForWindow(me, kManager, (void**)m.GetAddressOf()); if (SUCCEEDED(hr)) hr = m->add_DataRequested(a, &t); if (SUCCEEDED(hr)) hr = i->ShowShareUIForWindow(me); if (FAILED(hr)) return 5;
    end = GetTickCount64() + 6000; while (!g_asked && GetTickCount64() < end) { while (PeekMessageW(&q, nullptr, 0, 0, PM_REMOVE)) { if (q.message == WM_QUIT) return g_asked ? 0 : 6; TranslateMessage(&q); DispatchMessageW(&q); } MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT); } if (!g_asked) return 6;
    UINT_PTR last = SetTimer(nullptr, 0, 600000, nullptr); while (GetMessageW(&q, nullptr, 0, 0) > 0) { if (q.message == WM_TIMER && !q.hwnd && q.wParam == last) break; TranslateMessage(&q); DispatchMessageW(&q); } return 0;
}
