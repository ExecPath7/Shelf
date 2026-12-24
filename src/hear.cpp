// "Show in folder" in browsers and other programs works in two steps: Windows opens the folder, then asks the window
// that opened to select the file. For a few seconds after another program opens a folder, Shelf listens for that second step
// the way File Explorer does: it signs up in Windows' list of folder windows and answers for it.
#include "app.h"
#include <exdisp.h>
#include <servprov.h>
#include <shlguid.h>
#include <shlwapi.h>
#include <shldisp.h>

static HWND g_at; static wstring g_dir; static PIDLIST_ABSOLUTE g_id; static std::vector<wstring> g_picked; static bool g_edit1; static void (*g_done)(const wstring&, const std::vector<wstring>&, bool); static ComPtr<IShellWindows> g_all;
static void Heard() { g_done(g_dir, g_picked, g_edit1); }
static void CALLBACK Later(HWND, UINT, UINT_PTR id, DWORD) { KillTimer(nullptr, id); if (!g_picked.empty()) Heard(); }
static void Pick(const wstring& name, int how) { if (how & SVSI_DESELECTOTHERS) g_picked.clear(); if (!name.empty() && (how & SVSI_SELECT)) { g_picked.push_back(name); g_edit1 = (how & 3) == 3; SetTimer(nullptr, 0, 60, Later); } }
static wstring NameOf(PCUITEMID_CHILD c) { ComPtr<IShellFolder> f; STRRET r; wchar_t b[1024] = L""; if (FAILED(SHBindToObject(nullptr, g_id, nullptr, IID_IShellFolder, (void**)f.GetAddressOf())) || FAILED(f->GetDisplayNameOf(c, SHGDN_FORPARSING | SHGDN_INFOLDER, &r)) || FAILED(StrRetToBufW(&r, c, b, 1024))) return L""; return b; }
struct Ref { LONG n = 1; virtual ~Ref() = default; };
#define COUNT STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&n); } STDMETHODIMP_(ULONG) Release() override { LONG k = InterlockedDecrement(&n); if (!k) delete this; return k; }
#define NO(...) { return E_NOTIMPL; }
struct View : Ref, IShellView, IFolderView {
    COUNT STDMETHODIMP QueryInterface(REFIID i, void** o) override { if (i == IID_IUnknown || i == IID_IOleWindow || i == IID_IShellView) *o = (IShellView*)this; else if (i == IID_IFolderView) *o = (IFolderView*)this; else { *o = nullptr; return E_NOINTERFACE; } AddRef(); return S_OK; }
    STDMETHODIMP GetWindow(HWND* h) override { *h = g_at; return S_OK; } STDMETHODIMP ContextSensitiveHelp(BOOL) override NO() STDMETHODIMP TranslateAccelerator(MSG*) override NO() STDMETHODIMP EnableModeless(BOOL) override NO()
    STDMETHODIMP UIActivate(UINT) override { return S_OK; } STDMETHODIMP Refresh() override { return S_OK; } STDMETHODIMP CreateViewWindow(IShellView*, LPCFOLDERSETTINGS, IShellBrowser*, RECT*, HWND*) override NO() STDMETHODIMP DestroyViewWindow() override NO() STDMETHODIMP GetCurrentInfo(LPFOLDERSETTINGS s) override { s->ViewMode = FVM_DETAILS; s->fFlags = 0; return S_OK; }
    STDMETHODIMP AddPropertySheetPages(DWORD, LPFNSVADDPROPSHEETPAGE, LPARAM) override NO() STDMETHODIMP SaveViewState() override { return S_OK; } STDMETHODIMP GetItemObject(UINT, REFIID, void** o) override { *o = nullptr; return E_NOTIMPL; }
    STDMETHODIMP SelectItem(PCUITEMID_CHILD c, SVSIF how) override { Pick(c ? NameOf(c) : L"", (int)how); return S_OK; }
    STDMETHODIMP GetCurrentViewMode(UINT* m) override { *m = FVM_DETAILS; return S_OK; } STDMETHODIMP SetCurrentViewMode(UINT) override { return S_OK; } STDMETHODIMP GetFolder(REFIID i, void** o) override { return SHBindToObject(nullptr, g_id, nullptr, i, o); } STDMETHODIMP Item(int, PITEMID_CHILD* c) override { *c = nullptr; return E_NOTIMPL; } STDMETHODIMP ItemCount(UINT, int* n2) override { *n2 = 0; return S_OK; } STDMETHODIMP Items(UINT, REFIID, void** o) override { *o = nullptr; return E_NOTIMPL; }
    STDMETHODIMP GetSelectionMarkedItem(int*) override NO() STDMETHODIMP GetFocusedItem(int*) override NO() STDMETHODIMP GetItemPosition(PCUITEMID_CHILD, POINT*) override NO() STDMETHODIMP GetSpacing(POINT*) override NO() STDMETHODIMP GetDefaultSpacing(POINT*) override NO() STDMETHODIMP GetAutoArrange() override { return S_FALSE; } STDMETHODIMP SelectItem(int, DWORD) override NO()
    STDMETHODIMP SelectAndPositionItems(UINT k, PCUITEMID_CHILD_ARRAY a, POINT*, DWORD how) override { for (UINT i = 0; i < k; i++) SelectItem(a[i], (SVSIF)(i ? how & ~SVSI_DESELECTOTHERS : how)); return S_OK; }
};
struct Document : Ref, IShellFolderViewDual, IServiceProvider {      // what programs get when they ask the folder window for its contents
    COUNT STDMETHODIMP QueryInterface(REFIID i, void** o) override { if (i == IID_IUnknown || i == IID_IDispatch || i == IID_IShellFolderViewDual) *o = (IShellFolderViewDual*)this; else if (i == IID_IServiceProvider) *o = (IServiceProvider*)this; else { *o = nullptr; return E_NOINTERFACE; } AddRef(); return S_OK; }
    STDMETHODIMP GetTypeInfoCount(UINT* c) override { *c = 0; return S_OK; } STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo** t) override { *t = nullptr; return E_NOTIMPL; } STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return DISP_E_UNKNOWNNAME; } STDMETHODIMP Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override { return DISP_E_MEMBERNOTFOUND; }
    STDMETHODIMP QueryService(REFGUID g, REFIID i, void** o) override { ComPtr<IShellView> v; v.Attach(new View); return v.Get()->QueryInterface(i, o); }
    STDMETHODIMP get_Application(IDispatch** d) override { *d = nullptr; return E_NOTIMPL; } STDMETHODIMP get_Parent(IDispatch** d) override { *d = nullptr; return E_NOTIMPL; } STDMETHODIMP get_Folder(Folder** f) override { *f = nullptr; return E_NOTIMPL; } STDMETHODIMP SelectedItems(FolderItems** f) override { *f = nullptr; return E_NOTIMPL; } STDMETHODIMP get_FocusedItem(FolderItem** f) override { *f = nullptr; return E_NOTIMPL; }
    STDMETHODIMP SelectItem(VARIANT* v, int how) override {
        while (v && v->vt == (VT_VARIANT | VT_BYREF)) v = v->pvarVal; if (!v) return E_INVALIDARG;
        if (v->vt == (VT_ARRAY | VT_UI1) && v->parray && v->parray->rgsabound[0].cElements >= 2) { auto* id = (PCUIDLIST_RELATIVE)v->parray->pvData; Pick(NameOf(ILFindLastID(id)), how); }
        else if (v->vt == VT_BSTR) Pick(Leaf(v->bstrVal), how); else if (v->vt == VT_DISPATCH && v->pdispVal) { ComPtr<FolderItem> f; BSTR b = nullptr; if (SUCCEEDED(v->pdispVal->QueryInterface(IID_FolderItem, (void**)f.GetAddressOf())) && SUCCEEDED(f->get_Path(&b)) && b) { Pick(Leaf(b), how); SysFreeString(b); } } else if (how & SVSI_DESELECTOTHERS) g_picked.clear();
        return S_OK;
    }
    STDMETHODIMP PopupItemMenu(FolderItem*, VARIANT, VARIANT, BSTR* b) override { *b = nullptr; return E_NOTIMPL; } STDMETHODIMP get_Script(IDispatch** d) override { *d = nullptr; return E_NOTIMPL; } STDMETHODIMP get_ViewOptions(LONG* l) override { *l = 0; return S_OK; }
};
struct Browser : Ref, IWebBrowserApp, IServiceProvider, IShellBrowser {
    HWND at; explicit Browser(HWND w) : at(w) {}
    COUNT STDMETHODIMP QueryInterface(REFIID i, void** o) override { if (i == IID_IUnknown || i == IID_IDispatch || i == IID_IWebBrowser || i == IID_IWebBrowserApp) *o = (IWebBrowserApp*)this; else if (i == IID_IServiceProvider) *o = (IServiceProvider*)this; else if (i == IID_IOleWindow || i == IID_IShellBrowser) *o = (IShellBrowser*)this; else { *o = nullptr; return E_NOINTERFACE; } AddRef(); return S_OK; }
    STDMETHODIMP GetTypeInfoCount(UINT* c) override { *c = 0; return S_OK; } STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo** t) override { *t = nullptr; return E_NOTIMPL; } STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return DISP_E_UNKNOWNNAME; } STDMETHODIMP Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override { return DISP_E_MEMBERNOTFOUND; }
    STDMETHODIMP QueryService(REFGUID s, REFIID i, void** o) override { *o = nullptr; if (i == IID_IShellView || i == IID_IFolderView) { ComPtr<IShellView> v; v.Attach(new View); return v.Get()->QueryInterface(i, o); } return QueryInterface(i, o); }
    STDMETHODIMP GetWindow(HWND* h) override { *h = g_at; return S_OK; } STDMETHODIMP ContextSensitiveHelp(BOOL) override NO() STDMETHODIMP InsertMenusSB(HMENU, LPOLEMENUGROUPWIDTHS) override NO() STDMETHODIMP SetMenuSB(HMENU, HOLEMENU, HWND) override NO() STDMETHODIMP RemoveMenusSB(HMENU) override NO() STDMETHODIMP SetStatusTextSB(LPCOLESTR) override NO() STDMETHODIMP EnableModelessSB(BOOL) override NO() STDMETHODIMP TranslateAcceleratorSB(MSG*, WORD) override NO()
    STDMETHODIMP BrowseObject(PCUIDLIST_RELATIVE, UINT) override NO() STDMETHODIMP GetViewStateStream(DWORD, IStream** s) override { *s = nullptr; return E_NOTIMPL; } STDMETHODIMP GetControlWindow(UINT, HWND* h) override { *h = nullptr; return E_NOTIMPL; } STDMETHODIMP SendControlMsg(UINT, UINT, WPARAM, LPARAM, LRESULT*) override NO() STDMETHODIMP OnViewWindowActive(IShellView*) override NO() STDMETHODIMP SetToolbarItems(LPTBBUTTONSB, UINT, UINT) override NO()
    STDMETHODIMP GoBack() override NO() STDMETHODIMP GoForward() override NO() STDMETHODIMP GoHome() override NO() STDMETHODIMP GoSearch() override NO() STDMETHODIMP Navigate(BSTR, VARIANT*, VARIANT*, VARIANT*, VARIANT*) override NO() STDMETHODIMP Refresh() override { return S_OK; } STDMETHODIMP Refresh2(VARIANT*) override { return S_OK; } STDMETHODIMP Stop() override { return S_OK; }
    static HRESULT None(IDispatch** d) { *d = nullptr; return E_NOTIMPL; } static HRESULT Text(BSTR* b, const wchar_t* t) { *b = SysAllocString(t); return S_OK; } static HRESULT Yes(VARIANT_BOOL* b, bool y) { *b = y ? VARIANT_TRUE : VARIANT_FALSE; return S_OK; } static HRESULT Side(LONG* l, int k) { RECT r{}; GetWindowRect(g_at, &r); *l = k == 0 ? r.left : k == 1 ? r.top : k == 2 ? r.right - r.left : r.bottom - r.top; return S_OK; }
    STDMETHODIMP get_Application(IDispatch** d) override { return None(d); } STDMETHODIMP get_Parent(IDispatch** d) override { return None(d); } STDMETHODIMP get_Container(IDispatch** d) override { return None(d); } STDMETHODIMP get_Document(IDispatch** d) override { *d = new Document; return S_OK; } STDMETHODIMP get_TopLevelContainer(VARIANT_BOOL* b) override { return Yes(b, true); } STDMETHODIMP get_Type(BSTR* b) override { return Text(b, L"Folder"); }
    STDMETHODIMP get_Left(LONG* l) override { return Side(l, 0); } STDMETHODIMP put_Left(LONG) override NO() STDMETHODIMP get_Top(LONG* l) override { return Side(l, 1); } STDMETHODIMP put_Top(LONG) override NO() STDMETHODIMP get_Width(LONG* l) override { return Side(l, 2); } STDMETHODIMP put_Width(LONG) override NO() STDMETHODIMP get_Height(LONG* l) override { return Side(l, 3); } STDMETHODIMP put_Height(LONG) override NO()
    STDMETHODIMP get_LocationName(BSTR* b) override { return Text(b, Leaf(g_dir).c_str()); } STDMETHODIMP get_LocationURL(BSTR* b) override { wchar_t u[2100] = L""; DWORD k = 2100; UrlCreateFromPathW(g_dir.c_str(), u, &k, 0); return Text(b, u); } STDMETHODIMP get_Busy(VARIANT_BOOL* b) override { return Yes(b, false); }
    STDMETHODIMP Quit() override NO() STDMETHODIMP ClientToWindow(int*, int*) override NO() STDMETHODIMP PutProperty(BSTR, VARIANT) override NO() STDMETHODIMP GetProperty(BSTR, VARIANT* v) override { VariantInit(v); return E_NOTIMPL; } STDMETHODIMP get_Name(BSTR* b) override { return Text(b, L"Shelf"); } STDMETHODIMP get_HWND(SHANDLE_PTR* h) override { *h = (SHANDLE_PTR)at; return S_OK; }
    STDMETHODIMP get_FullName(BSTR* b) override { wchar_t m[1024]; GetModuleFileNameW(nullptr, m, 1024); return Text(b, m); } STDMETHODIMP get_Path(BSTR* b) override { wchar_t m[1024]; GetModuleFileNameW(nullptr, m, 1024); return Text(b, (Parent(m) + L"\\").c_str()); } STDMETHODIMP get_Visible(VARIANT_BOOL* b) override { return Yes(b, true); } STDMETHODIMP put_Visible(VARIANT_BOOL) override { return S_OK; }
    STDMETHODIMP get_StatusBar(VARIANT_BOOL* b) override { return Yes(b, false); } STDMETHODIMP put_StatusBar(VARIANT_BOOL) override { return S_OK; } STDMETHODIMP get_StatusText(BSTR* b) override { return Text(b, L""); } STDMETHODIMP put_StatusText(BSTR) override { return S_OK; } STDMETHODIMP get_ToolBar(int* v) override { *v = 0; return S_OK; } STDMETHODIMP put_ToolBar(int) override { return S_OK; }
    STDMETHODIMP get_MenuBar(VARIANT_BOOL* b) override { return Yes(b, false); } STDMETHODIMP put_MenuBar(VARIANT_BOOL) override { return S_OK; } STDMETHODIMP get_FullScreen(VARIANT_BOOL* b) override { return Yes(b, false); } STDMETHODIMP put_FullScreen(VARIANT_BOOL) override { return S_OK; }
    STDMETHODIMP QueryActiveShellView(IShellView** v) override { *v = new View; return S_OK; }
};
static VARIANT Bytes(PCIDLIST_ABSOLUTE p) { VARIANT v; VariantInit(&v); UINT n = ILGetSize(p); if (SAFEARRAY* a = SafeArrayCreateVector(VT_UI1, 0, n)) { memcpy(a->pvData, p, n); v.vt = VT_ARRAY | VT_UI1; v.parray = a; } return v; }
// Windows has several ways to write down one and the same folder (through the desktop, through This PC, ...) and doesn't see that they match.
static std::vector<PIDLIST_ABSOLUTE> Spellings(const wstring& dir) {
    std::vector<PIDLIST_ABSOLUTE> v; auto add = [&](PIDLIST_ABSOLUTE p) { if (!p) return; for (auto* o : v) if (ILGetSize(o) == ILGetSize(p) && !memcmp(o, p, ILGetSize(p))) { CoTaskMemFree(p); return; } v.push_back(p); }; PIDLIST_ABSOLUTE p = nullptr;
    if (SUCCEEDED(SHParseDisplayName(dir.c_str(), nullptr, &p, 0, nullptr))) add(p); add(ILCreateFromPathW(dir.c_str())); add(SHSimpleIDListFromPath(dir.c_str())); wstring d = dir; ComPtr<IShellFolder> desk, pc; PIDLIST_RELATIVE r = nullptr; PIDLIST_ABSOLUTE me = nullptr;
    if (SUCCEEDED(SHGetDesktopFolder(desk.GetAddressOf())) && SUCCEEDED(desk->ParseDisplayName(nullptr, nullptr, d.data(), nullptr, &r, nullptr))) add((PIDLIST_ABSOLUTE)r);
    if (dir.size() > 2 && dir[1] == L':' && SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder, 0, nullptr, &me))) { r = nullptr; if (SUCCEEDED(SHBindToObject(nullptr, me, nullptr, IID_IShellFolder, (void**)pc.GetAddressOf())) && SUCCEEDED(pc->ParseDisplayName(nullptr, nullptr, d.data(), nullptr, &r, nullptr)) && r) { add(ILCombine(me, r)); CoTaskMemFree(r); } CoTaskMemFree(me); }
    return v;
}
static std::vector<std::pair<LONG, HWND>> g_signs;
void StopHearing() { for (auto& [c, w] : g_signs) { if (g_all) g_all->Revoke(c); DestroyWindow(w); } g_signs.clear(); g_all.Reset(); if (g_id) CoTaskMemFree(g_id); g_id = nullptr; g_dir.clear(); g_picked.clear(); }
bool HearSelection(const wstring& dir, void (*done)(const wstring&, const std::vector<wstring>&, bool)) {
    StopHearing(); auto all = Spellings(dir); if (all.empty()) return false; g_dir = dir; g_id = all[0]; g_done = done; if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, (void**)g_all.GetAddressOf()))) { for (size_t i = 1; i < all.size(); i++) CoTaskMemFree(all[i]); StopHearing(); return false; }
    for (size_t i = 0; i < all.size(); i++) {      // one sign for each spelling; they need a window each
        VARIANT where = Bytes(all[i]), none; VariantInit(&none); long c = 0; HWND w = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Shelf", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr); g_at = w; bool ok = false;
        if (w && SUCCEEDED(g_all->RegisterPending(GetCurrentThreadId(), &where, &none, SWC_BROWSER, &c))) { auto* b = new Browser(w); long c2 = c; ok = SUCCEEDED(g_all->Register((IWebBrowserApp*)b, (long)(LONG_PTR)w, SWC_BROWSER, &c2)); if (ok) c = c2; g_all->OnNavigate(c, &where); g_all->OnActivated(c, VARIANT_TRUE); b->Release(); }
        if (ok) g_signs.push_back({c, w}); else if (w) DestroyWindow(w); VariantClear(&where); if (i) CoTaskMemFree(all[i]);
    }
    if (g_signs.empty()) { StopHearing(); return false; } return true;
}
