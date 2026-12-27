#include "ui.h"
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <cmath>
#include <cstdarg>
#include <unordered_map>

Prefs P; Palette T;
HWND g_wnd;
ID2D1HwndRenderTarget* rt;
IDWriteTextFormat *f11, *f12, *f13, *f13b, *f15, *f20, *f26, *fIcon, *fIconBig, *fWrap, *fMono, *fTile, *fBig;
float g_dpi = 96, g_ui = 96, g_dt = .016f; D2D1_POINT_2F g_mouse{-1, -1};
bool g_anim; unsigned g_frame;
std::vector<Zone> g_zones;

static ID2D1Factory* g_d2d; IDWriteFactory* g_dw; static ID2D1StrokeStyle* g_round;
static ComPtr<IDWriteFontCollection> g_inter;
static ID2D1SolidColorBrush* br;
static ComPtr<ID2D1Bitmap> g_back, g_photo;
static ComPtr<IWICBitmapSource> g_picture;
static D2D1_SIZE_F g_backSize, g_photoSize;
static ComPtr<ID2D1PathGeometry> g_folder, g_page, g_fold;
static std::unordered_map<uint64_t, ComPtr<ID2D1LinearGradientBrush>> g_grads;
struct Pic { std::shared_ptr<const Pixels> src; ComPtr<ID2D1Bitmap> bmp; ComPtr<ID2D1BitmapBrush> brush; unsigned used; };
static std::unordered_map<const Pixels*, Pic> g_pics;
struct Eased { float v; unsigned used; };
static std::unordered_map<wstring, Eased> g_ease;
static LARGE_INTEGER g_freq, g_last; static bool g_wasMoving, g_motion = true;

// Laying out text is by far the most expensive part of a frame, so finished layouts are kept while they're in use.
struct Laid { ComPtr<IDWriteTextLayout> layout; float width = 0, height = 0; unsigned used = 0; };
static std::unordered_map<wstring, Laid> g_text; 
static Laid& Lay(const wstring& s, IDWriteTextFormat* f, float w, float h, int align) {
    static wstring key; key = s; key += L'\1';
    key.append({wchar_t(UINT_PTR(f) >> 4 & 0xFFFF), wchar_t(UINT_PTR(f) >> 20 & 0xFFFF), wchar_t(std::lround(w * 4) & 0xFFFF), wchar_t(std::lround(h * 4) & 0xFFFF), wchar_t(align + 1)});
    auto [it, fresh] = g_text.try_emplace(key); Laid& l = it->second; l.used = g_frame;
    if (fresh && SUCCEEDED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, w, h, l.layout.GetAddressOf()))) {
        l.layout->SetTextAlignment(align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : align ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
        DWRITE_TEXT_METRICS m{}; l.layout->GetMetrics(&m); l.width = std::ceil(m.widthIncludingTrailingWhitespace); l.height = std::ceil(m.height);
    }
    return l;
}

// ---------- settings storage ----------
static const wchar_t* KEY = L"Software\\Shelf";
template <class F> static void EachPref(F f) {
    f(L"Bg", P.bg); f(L"Text", P.text); f(L"Accent", P.accent); f(L"Panels", P.panels); f(L"Glow", P.glow); f(L"Dim", P.dim); f(L"Size", P.size); f(L"GpuDraw", P.gpuDraw); f(L"Anim", P.anim);
    f(L"X", P.x); f(L"Y", P.y); f(L"W", P.w); f(L"H", P.h); f(L"Maximized", P.maxed);
    f(L"Hidden", P.hidden); f(L"Extensions", P.ext); f(L"AutoView", P.autoView); f(L"View", P.view); f(L"Tile", P.tile); f(L"Preview", P.preview); f(L"Sort", P.sort); f(L"SortDesc", P.desc); f(L"BinSort", P.binSort); f(L"BinSortDesc", P.binDesc);
    f(L"Start", P.start); f(L"AskDelete", P.askDelete); f(L"StartEverything", P.startEv); f(L"FolderSizes", P.folderSizes); f(L"Scope", P.scope); f(L"FolderStyle", P.folderStyle);
    f(L"Ver", P.ver); f(L"Density", P.density); f(L"Corners", P.corners); f(L"Icons", P.icons); f(L"Group", P.group); f(L"Sidebar", P.side); f(L"OneClick", P.oneClick); f(L"ExactDates", P.exactDates); f(L"Bars", P.bars); f(L"NewTab", P.newTab); f(L"ColType", P.colType); f(L"ColDate", P.colDate); f(L"Peek", P.peek);
    f(L"HomeHello", P.homeHello); f(L"HomeDrives", P.homeDrives); f(L"HomePins", P.homePins); f(L"HomeRecent", P.homeRecent); f(L"HomeOften", P.homeOften); f(L"Split", P.split); f(L"Share", P.share); f(L"Play", P.play); f(L"SideDrives", P.sideDrives); f(L"SideBin", P.sideBin);
    f(L"Toolbar", P.tools); f(L"Checks", P.checks); f(L"BlankUp", P.blankUp); f(L"Reuse", P.reuse); f(L"SideNetwork", P.sideNet); f(L"SideGallery", P.sideGallery); f(L"ColCreated", P.colMade); f(L"WidthDate", P.wDate); f(L"WidthType", P.wType); f(L"WidthSize", P.wSize); f(L"WidthCreated", P.wMade); f(L"Suggest", P.sugg); f(L"Update", P.update);
}
template <class F> static void EachText(F f) { f(L"Font", P.font); f(L"Image", P.image); f(L"Tabs", P.tabs); f(L"Pins", P.pins); f(L"Visits", P.visits); f(L"Tree", P.tree); }
static std::unordered_map<wstring, wstring> g_saved;       // what the registry holds, so a change only writes what is different
void SavePrefs() {
    HKEY k = nullptr; auto fresh = [&](const wchar_t* n, wstring v) { auto [i, isNew] = g_saved.try_emplace(n); if (!isNew && i->second == v) return false; i->second = std::move(v); return k || !RegCreateKeyExW(HKEY_CURRENT_USER, KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr); };
    EachPref([&](const wchar_t* n, DWORD& v) { if (fresh(n, std::to_wstring(v))) RegSetValueExW(k, n, 0, REG_DWORD, (BYTE*)&v, 4); });
    EachText([&](const wchar_t* n, wstring& v) { if (fresh(n, v)) RegSetValueExW(k, n, 0, REG_SZ, (BYTE*)v.c_str(), DWORD((v.size() + 1) * 2)); });
    if (k) RegCloseKey(k);
}
DWORD PrefNow(const wchar_t* n, DWORD v) { DWORD x, s = 4; return RegGetValueW(HKEY_CURRENT_USER, KEY, n, RRF_RT_REG_DWORD, nullptr, &x, &s) ? v : x; }      // another window may have changed it
void LoadPrefs() {
    EachPref([](const wchar_t* n, DWORD& v) { DWORD x, s = 4; if (!RegGetValueW(HKEY_CURRENT_USER, KEY, n, RRF_RT_REG_DWORD, nullptr, &x, &s)) v = x; });
    EachText([](const wchar_t* n, wstring& v) {
        DWORD s = 0; if (RegGetValueW(HKEY_CURRENT_USER, KEY, n, RRF_RT_REG_SZ, nullptr, nullptr, &s) || s > 1 << 18) return;
        wstring b(s / 2 + 1, 0); s = DWORD(b.size() * 2); if (!RegGetValueW(HKEY_CURRENT_USER, KEY, n, RRF_RT_REG_SZ, nullptr, b.data(), &s)) v = b.c_str();
    });
    // Never trust stored values blindly: a bad one must not break the window.
    P.panels = std::min<DWORD>(P.panels, 2); P.glow = std::min<DWORD>(P.glow, 3); P.share = std::clamp<DWORD>(P.share, 25, 75); P.dim = std::min<DWORD>(P.dim, 2); P.size = std::min<DWORD>(P.size, 3);
    if (P.ver < 2) { P.ver = 2; if (!P.glow && P.image.empty()) P.glow = 1; }       // 0.2 comes with a soft light in the corner
    if (P.ver < 3) { P.ver = 3; if (P.glow && P.image.empty()) P.glow = 3; }        // 0.5 comes with Aurora
    P.density = std::min<DWORD>(P.density, 2); P.corners = std::min<DWORD>(P.corners, 2); P.icons = std::min<DWORD>(P.icons, 1); P.newTab = std::min<DWORD>(P.newTab, 1);
    P.view = std::min<DWORD>(P.view, 1); P.tile = std::min<DWORD>(P.tile, 2); P.sort = std::min<DWORD>(P.sort, 4); P.binSort = std::min<DWORD>(P.binSort, 3); for (DWORD* c : {&P.wDate, &P.wType, &P.wSize, &P.wMade}) *c = std::clamp<DWORD>(*c, 70, 400); P.start = std::min<DWORD>(P.start, 1); P.scope = std::min<DWORD>(P.scope, 1);
    for (DWORD* c : {&P.bg, &P.text, &P.accent}) *c &= 0xFFFFFF;
}

// ---------- colour ----------
UINT32 Mix(UINT32 a, UINT32 b, float t) {
    UINT32 o = 0;
    for (int s = 0; s < 24; s += 8) { float x = float(a >> s & 255), y = float(b >> s & 255); o |= UINT32(std::lround(x + (y - x) * t)) << s; }
    return o;
}
static float Lum(UINT32 c) {
    auto f = [](float v) { v /= 255; return v <= .03928f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f); };
    return .2126f * f(float(c >> 16 & 255)) + .7152f * f(float(c >> 8 & 255)) + .0722f * f(float(c & 255));
}
float Contrast(UINT32 a, UINT32 b) { float x = Lum(a), y = Lum(b); return (std::max(x, y) + .05f) / (std::min(x, y) + .05f); }
void ApplyTheme() {
    UINT32 b = P.bg, t = P.text;
    T.light = Lum(b) > .35f;
    T.bg = b; T.text = t; T.acc = P.accent;
    T.panel = T.light ? Mix(b, 0xFFFFFF, .85f) : Mix(b, t, .095f);
    T.hi = Mix(T.panel, t, T.light ? .07f : .10f); T.line = Mix(T.panel, t, .12f);
    T.muted = Mix(T.panel, t, T.light ? .62f : .55f); T.faint = Mix(T.panel, t, T.light ? .55f : .46f);
    T.sel = Mix(T.panel, P.accent, T.light ? .18f : .32f);
    T.hot = T.light ? 0xC9342B : 0xFF7A6B; T.green = T.light ? 0x34C759 : 0x30D158;
    T.onAcc = Contrast(0xFFFFFF, P.accent) >= 2.6f ? 0xFFFFFF : 0x1C1C1E;
    T.panelAlpha = P.image.empty() && !P.glow ? 1.f : P.panels == 0 ? 1.f : P.panels == 1 ? .85f : .6f;
    g_back.Reset();
    if (g_wnd) {
        Fonts();
        typedef HRESULT(WINAPI * Set)(HWND, DWORD, LPCVOID, DWORD);
        static Set set = (Set)(void*)GetProcAddress(LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "DwmSetWindowAttribute");
        BOOL dark = !T.light; COLORREF cap = RGB(b >> 16 & 255, b >> 8 & 255, b & 255), ct = RGB(t >> 16 & 255, t >> 8 & 255, t & 255);
        if (set) { set(g_wnd, 20, &dark, 4); set(g_wnd, 35, &cap, 4); set(g_wnd, 36, &ct, 4); }
        Redraw();
    }
}

// ---------- fonts: the same Inter files EarShape EQ uses, carried inside the program ----------
static void LoadInter() {
    ComPtr<IDWriteFactory5> f5; ComPtr<IDWriteInMemoryFontFileLoader> ld; ComPtr<IDWriteFontSetBuilder1> sb;
    if (FAILED(g_dw->QueryInterface(__uuidof(IDWriteFactory5), (void**)f5.GetAddressOf())) ||
        FAILED(f5->CreateInMemoryFontFileLoader(ld.GetAddressOf())) || FAILED(f5->RegisterFontFileLoader(ld.Get())) ||
        FAILED(f5->CreateFontSetBuilder(sb.GetAddressOf()))) return;
    for (int id : {10, 11, 12}) {
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); if (!r) return;
        ComPtr<IDWriteFontFile> file;
        if (FAILED(ld->CreateInMemoryFontFileReference(f5.Get(), LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r), nullptr, file.GetAddressOf())) ||
            FAILED(sb->AddFontFile(file.Get()))) return;
    }
    ComPtr<IDWriteFontSet> set; ComPtr<IDWriteFontCollection1> col;
    if (SUCCEEDED(sb->CreateFontSet(set.GetAddressOf())) && SUCCEEDED(f5->CreateFontCollectionFromFontSet(set.Get(), col.GetAddressOf()))) g_inter = col;
    ld.Detach();    // stays registered for as long as the app runs
}
void Fonts() {
    static wstring made; wstring want = P.font;
    if (made == want && f11) return;
    made = want; g_text.clear(); ForgetCode();
    for (auto** f : {&f11, &f12, &f13, &f13b, &f15, &f20, &f26, &fIcon, &fIconBig, &fWrap, &fMono, &fTile, &fBig}) if (*f) { (*f)->Release(); *f = nullptr; }
    ComPtr<IDWriteFontCollection> sys; g_dw->GetSystemFontCollection(sys.GetAddressOf());
    auto has = [&](IDWriteFontCollection* c, const wstring& n) { UINT32 i; BOOL ok = FALSE; return c && SUCCEEDED(c->FindFamilyName(n.c_str(), &i, &ok)) && ok; };
    IDWriteFontCollection* col = nullptr; wstring ui = want;
    if (want == L"Inter" && has(g_inter.Get(), L"Inter")) col = g_inter.Get(); else if (!has(sys.Get(), want)) ui = L"Segoe UI";
    wstring ic = has(sys.Get(), L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    auto mk = [&](IDWriteFontCollection* c, const wstring& n, int wt, float sz, IDWriteTextFormat** o, bool wrap = false) {
        g_dw->CreateTextFormat(n.c_str(), c, (DWRITE_FONT_WEIGHT)wt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"en-us", o);
        if (wrap) return;
        (*o)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER); (*o)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* dots; DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        if (SUCCEEDED(g_dw->CreateEllipsisTrimmingSign(*o, &dots))) { (*o)->SetTrimming(&tr, dots); dots->Release(); }
    };
    mk(col, ui, 400, 11, &f11); mk(col, ui, 400, 12, &f12); mk(col, ui, 400, 13, &f13); mk(col, ui, 500, 13, &f13b); mk(col, ui, 600, 15, &f15);
    mk(col, ui, 600, 20, &f20); mk(col, ui, 600, 26, &f26); mk(col, ui, 600, 30, &fBig); mk(col, ui, 400, 11.5f, &fWrap, true); mk(nullptr, ic, 400, 14, &fIcon); mk(nullptr, ic, 400, 40, &fIconBig);
    mk(nullptr, has(sys.Get(), L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas", 400, 11, &fMono, true); fMono->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
    g_dw->CreateTextFormat(ui.c_str(), col, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12, L"en-us", &fTile);
    fTile->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK); { IDWriteInlineObject* dots; DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0}; if (SUCCEEDED(g_dw->CreateEllipsisTrimmingSign(fTile, &dots))) { fTile->SetTrimming(&tr, dots); dots->Release(); } }
}

// ---------- device ----------
bool InitDrawing() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dw))) return false;
    g_d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &g_round);
    QueryPerformanceFrequency(&g_freq);
    BOOL on = TRUE; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0); g_motion = on;
    LoadInter(); Fonts();
    return true;
}
void DropTarget() {
    g_pics.clear(); g_grads.clear(); ForgetCode(); g_back.Reset(); g_photo.Reset();
    if (br) br->Release();
    if (rt) rt->Release();
    br = nullptr; rt = nullptr;
}
void Redraw() { if (g_wnd) InvalidateRect(g_wnd, nullptr, FALSE); }
bool BeginFrame() {
    RECT c; GetClientRect(g_wnd, &c); if (!c.right || !c.bottom) return false;
    if (!rt) {
        auto pf = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
        auto make = [&](D2D1_RENDER_TARGET_TYPE t) {
            return SUCCEEDED(g_d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(t, pf, g_ui, g_ui),
                D2D1::HwndRenderTargetProperties(g_wnd, {(UINT32)c.right, (UINT32)c.bottom}, D2D1_PRESENT_OPTIONS_NONE), &rt));
        };
        if (!(P.gpuDraw && make(D2D1_RENDER_TARGET_TYPE_DEFAULT)) && !make(D2D1_RENDER_TARGET_TYPE_SOFTWARE)) { rt = nullptr; return false; }
        rt->CreateSolidColorBrush(D2D1::ColorF(0), &br);
    }
        LARGE_INTEGER n; QueryPerformanceCounter(&n);
    g_dt = g_wasMoving ? std::clamp(float(n.QuadPart - g_last.QuadPart) / g_freq.QuadPart, .001f, .05f) : .008f;
    if (g_anim && g_dt < .003f) Sleep(3);      // in case nothing paces us to the monitor
    g_last = n; g_anim = false;
    g_zones.clear();
    if (!(++g_frame % 64)) std::erase_if(g_text, [](auto& e) { return g_frame - e.second.used > 240; }), std::erase_if(g_ease, [](auto& e) { return g_frame - e.second.used > 600; }), std::erase_if(g_pics, [](auto& e) { return g_frame - e.second.used > 180; });
    rt->BeginDraw();
    return true;
}
void EndFrame() {
    g_wasMoving = g_anim;
    static int bad; if (FAILED(rt->EndDraw())) { DropTarget(); if (bad++ < 5) Redraw(); } else bad = 0;      // whatever went wrong, start with a clean slate
    if (g_anim) Redraw();
}
static float Step(const wstring& key, float target, float speed, bool on, bool& moving, float close) {
    auto [it, fresh] = g_ease.try_emplace(key, Eased{target, g_frame});
    float& v = it->second.v; it->second.used = g_frame;
    if (fresh || !on) return v = target;
    v += (target - v) * (1 - std::exp(-speed * g_dt));
    if (std::abs(v - target) < close) v = target; else moving = true;
    return v;
}
wstring g_tag;
float Ease(const wstring& key, float target, float speed) { return Step(g_tag.empty() ? key : g_tag + key, target, speed, P.anim && g_motion, g_anim, .004f); }
void Restart(const wstring& key, float from) { g_ease[key] = {from, g_frame}; }
float Spring(const wstring& key) { float t = Ease(key, 1, 9); return t >= 1 ? 1 : 1 - (1 - t) * (1 - t) * std::cos(t * 6); }

// ---------- background: painted once, then reused as a single bitmap ----------
bool LoadBackdropImage(const wstring& path) {
    g_picture.Reset(); g_photo.Reset(); g_back.Reset();
    if (path.empty()) return true;
    ComPtr<IWICImagingFactory> w; ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> f; ComPtr<IWICBitmapScaler> sc; ComPtr<IWICFormatConverter> cv; ComPtr<IWICBitmap> bm;
    UINT x = 0, y = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)w.GetAddressOf())) ||
        FAILED(w->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, d.GetAddressOf())) ||
        FAILED(d->GetFrame(0, f.GetAddressOf())) || FAILED(f->GetSize(&x, &y)) || !x || !y) return false;
    float k = std::min(1.f, 2560.f / std::max(x, y));       // a 50-megapixel photo shouldn't cost 200 MB
    x = std::max(1u, UINT(x * k)); y = std::max(1u, UINT(y * k));
    if (FAILED(w->CreateBitmapScaler(sc.GetAddressOf())) || FAILED(sc->Initialize(f.Get(), x, y, WICBitmapInterpolationModeFant)) ||
        FAILED(w->CreateFormatConverter(cv.GetAddressOf())) ||
        FAILED(cv->Initialize(sc.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) ||
        FAILED(w->CreateBitmapFromSource(cv.Get(), WICBitmapCacheOnLoad, bm.GetAddressOf()))) return false;
    g_picture = bm; g_photoSize = {float(x), float(y)};
    return true;
}
void Backdrop(float w, float h) {
    rt->Clear(D2D1::ColorF(T.bg));
    if (!g_picture && !P.glow) return;
    if (!g_back || g_backSize.width != w || g_backSize.height != h) {
        g_back.Reset(); g_backSize = {w, h};
        ComPtr<ID2D1BitmapRenderTarget> off;
        D2D1_SIZE_F size{w, h};
        if (FAILED(rt->CreateCompatibleRenderTarget(size, off.GetAddressOf()))) return;
        ComPtr<ID2D1SolidColorBrush> b; off->CreateSolidColorBrush(D2D1::ColorF(T.bg), b.GetAddressOf());
        off->BeginDraw(); off->Clear(D2D1::ColorF(T.bg));
        if (g_picture) {
            if (!g_photo) rt->CreateBitmapFromWicBitmap(g_picture.Get(), g_photo.GetAddressOf());
            if (g_photo) {
                float k = std::max(w / g_photoSize.width, h / g_photoSize.height), pw = g_photoSize.width * k, ph = g_photoSize.height * k;
                off->DrawBitmap(g_photo.Get(), R((w - pw) / 2, (h - ph) / 2, pw, ph));
                b->SetOpacity(P.dim == 0 ? .35f : P.dim == 1 ? .55f : .75f); off->FillRectangle(R(0, 0, w, h), b.Get());
            }
        }
        if (P.glow) {       // worked out per pixel at a small size, then stretched smoothly
            constexpr int GW = 128, GH = 96; std::vector<uint32_t> px(GW * GH);
            float a = P.glow == 1 ? .22f : .42f, cr = float(T.acc >> 16 & 255), cg = float(T.acc >> 8 & 255), cb = float(T.acc & 255);
            if (P.glow == 3) {      // Aurora: the accent and its two neighbours on the colour wheel, melting into each other
                auto turn = [](UINT32 c, float deg) { float r = (c >> 16 & 255) / 255.f, g = (c >> 8 & 255) / 255.f, b = (c & 255) / 255.f, u = std::cos(deg * .0174533f), w = std::sin(deg * .0174533f);
                    auto f = [](float v) { return std::clamp(v, 0.f, 1.f); }; return D2D1_COLOR_F{f((.299f + .701f * u + .168f * w) * r + (.587f - .587f * u + .330f * w) * g + (.114f - .114f * u - .497f * w) * b), f((.299f - .299f * u - .328f * w) * r + (.587f + .413f * u + .035f * w) * g + (.114f - .114f * u + .292f * w) * b), f((.299f - .3f * u + 1.25f * w) * r + (.587f - .588f * u - 1.05f * w) * g + (.114f + .886f * u - .203f * w) * b), 1}; };
                struct { D2D1_COLOR_F c; float x, y, rx, ry, a; } const blob[] = {{turn(T.acc, 0), .86f, -.02f, .62f, .75f, .50f}, {turn(T.acc, -34), .34f, -.14f, .58f, .60f, .34f}, {turn(T.acc, -72), 1.06f, .95f, .58f, .64f, .30f}, {turn(T.acc, 16), -.08f, 1.02f, .52f, .60f, .26f}};
                unsigned seed = 7; for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) {
                    float r = 0, g = 0, b = 0, k = 0; for (auto& o : blob) { float dx = (x / float(GW - 1) - o.x) / o.rx, dy = (y / float(GH - 1) - o.y) / o.ry, d = std::min(1.f, std::sqrt(dx * dx + dy * dy)), m = o.a * (T.light ? .55f : 1) * (1 - d) * (1 - d) * (1 + 2 * d); r = r * (1 - m) + o.c.r * m; g = g * (1 - m) + o.c.g * m; b = b * (1 - m) + o.c.b * m; k = k + m - k * m; }
                    seed = seed * 1664525 + 1013904223; float n = (seed >> 24) / 255.f;        // a little noise, so dark gradients don't show steps
                    auto q = [&](float v) { return UINT32(std::clamp(v * 255 + n, 0.f, 255.f)); }; UINT32 al = std::min(255u, q(k) + 1); px[y * GW + x] = al << 24 | std::min(q(r), al) << 16 | std::min(q(g), al) << 8 | std::min(q(b), al);
                }
            } else for (int y = 0; y < GH; y++) for (int x = 0; x < GW; x++) {
                float dx = (x / float(GW - 1) - .85f) / .75f, dy = y / float(GH - 1) / .85f, d = std::min(1.f, std::sqrt(dx * dx + dy * dy));
                float k = a * (1 - d) * (1 - d) * (1 + 2 * d);      // smooth fall-off to nothing
                px[y * GW + x] = UINT32(k * 255 + .5f) << 24 | UINT32(cr * k + .5f) << 16 | UINT32(cg * k + .5f) << 8 | UINT32(cb * k + .5f);
            }
            ComPtr<ID2D1Bitmap> g;
            if (SUCCEEDED(off->CreateBitmap({GW, GH}, px.data(), GW * 4, {{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96, 96}, g.GetAddressOf())))
                off->DrawBitmap(g.Get(), R(0, 0, w, h), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        if (SUCCEEDED(off->EndDraw())) off->GetBitmap(g_back.GetAddressOf());
    }
    if (g_back) rt->DrawBitmap(g_back.Get(), R(0, 0, w, h), 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
}

// ---------- drawing helpers ----------
D2D1_RECT_F R(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
bool In(const D2D1_RECT_F& r) { return g_mouse.x >= r.left && g_mouse.x < r.right && g_mouse.y >= r.top && g_mouse.y < r.bottom; }
float g_alpha = 1, g_lid = 0;
ID2D1Brush* B(UINT32 c, float a) { br->SetColor(D2D1::ColorF(c, a * g_alpha)); return br; }
Zoom::Zoom(D2D1_POINT_2F at, float k) { rt->GetTransform(&old); rt->SetTransform(D2D1::Matrix3x2F::Scale(k, k, at) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old)); }
Zoom::~Zoom() { rt->SetTransform(old); }
// "Corners" in the settings; anything drawn as a pill or a circle stays one.
static float Rad(const D2D1_RECT_F& r, float rad) { if (!P.corners || rad >= std::min(r.right - r.left, r.bottom - r.top) / 2 - .6f) return rad; return rad * (P.corners == 1 ? .5f : 0); }
void Fill(D2D1_RECT_F r, UINT32 c, float rad, float a) { rad = Rad(r, rad); if (rad) rt->FillRoundedRectangle({r, rad, rad}, B(c, a)); else rt->FillRectangle(r, B(c, a)); }
void Edge(D2D1_RECT_F r, UINT32 c, float rad, float a, float width) { rad = Rad(r, rad); float i = width / 2; rt->DrawRoundedRectangle({{r.left + i, r.top + i, r.right - i, r.bottom - i}, rad, rad}, B(c, a), width); }
void Card(D2D1_RECT_F r) { Shine(r, Mix(T.panel, T.light ? 0xFFFFFF : T.text, T.light ? .5f : .035f), T.panel, 14, T.panelAlpha); Edge(r, T.light ? Mix(T.bg, 0, .07f) : Mix(T.panel, T.text, .075f), 14, 1); }
static ID2D1LinearGradientBrush* Grad(UINT32 a, UINT32 b) {
    auto& g = g_grads[uint64_t(a) << 32 | b];
    if (!g) { D2D1_GRADIENT_STOP st[] = {{0, D2D1::ColorF(a)}, {1, D2D1::ColorF(b)}}; ComPtr<ID2D1GradientStopCollection> c; if (SUCCEEDED(rt->CreateGradientStopCollection(st, 2, c.GetAddressOf()))) rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {0, 1}), c.Get(), g.GetAddressOf()); }
    return g.Get();
}
void Shine(D2D1_RECT_F r, UINT32 top, UINT32 bottom, float rad, float a) { rad = Rad(r, rad); auto* g = Grad(top, bottom); if (!g) { Fill(r, bottom, rad, a); return; } g->SetStartPoint({0, r.top}); g->SetEndPoint({0, r.bottom}); g->SetOpacity(a * g_alpha); rt->FillRoundedRectangle({r, rad, rad}, g); }
void Ring(D2D1_POINT_2F c, float rad, float width, float part, UINT32 col, UINT32 back) {
    rt->DrawEllipse({c, rad, rad}, B(back), width); part = std::clamp(part, 0.f, .9999f); if (part <= .004f) return;
    ComPtr<ID2D1PathGeometry> g; ComPtr<ID2D1GeometrySink> k; if (FAILED(g_d2d->CreatePathGeometry(g.GetAddressOf())) || FAILED(g->Open(k.GetAddressOf()))) return;
    k->BeginFigure({c.x, c.y - rad}, D2D1_FIGURE_BEGIN_HOLLOW); int n = std::max(2, int(part * 90)); for (int i = 1; i <= n; i++) { float t = part * 6.2831853f * i / n; k->AddLine({c.x + rad * std::sin(t), c.y - rad * std::cos(t)}); } k->EndFigure(D2D1_FIGURE_END_OPEN); k->Close();
    rt->DrawGeometry(g.Get(), B(col), width, g_round);
}
void Line(D2D1_POINT_2F a, D2D1_POINT_2F b, UINT32 c, float width) { rt->DrawLine(a, b, B(c), width, g_round); }
void Text(const wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, UINT32 c, int align) {
    if (s.empty() || r.right <= r.left) return;
    if (auto& l = Lay(s, f, r.right - r.left, r.bottom - r.top, align); l.layout) rt->DrawTextLayout({r.left, r.top}, l.layout.Get(), B(c), D2D1_DRAW_TEXT_OPTIONS(D2D1_DRAW_TEXT_OPTIONS_CLIP | 4));
}
float TextW(const wstring& s, IDWriteTextFormat* f) { return s.empty() ? 0 : Lay(s, f, 4000, 40, 0).width; }
float WrapH(const wstring& s, float w, IDWriteTextFormat* f) { return s.empty() ? 0 : Lay(s, f ? f : fWrap, w, 1000, 0).height; }
void Add(D2D1_RECT_F r, Hit id, int arg, std::function<void()> act, std::function<void()> alt) { g_zones.push_back({r, id, arg, std::move(act), std::move(alt)}); }
static Pic* Pict(const std::shared_ptr<const Pixels>& p) {
    if (!p || p->w <= 0 || p->h <= 0) return nullptr;
    auto& e = g_pics[p.get()]; e.used = g_frame;
    if (!e.bmp) { e.src = p; if (FAILED(rt->CreateBitmap({(UINT32)p->w, (UINT32)p->h}, p->px.data(), p->w * 4, {{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96, 96}, e.bmp.GetAddressOf()))) return nullptr; }
    return &e;
}
ID2D1Bitmap* Picture(const std::shared_ptr<const Pixels>& p) { auto* e = Pict(p); return e ? e->bmp.Get() : nullptr; }
void DrawPicture(const std::shared_ptr<const Pixels>& p, D2D1_RECT_F box, float alpha, float round, bool grow) {
    auto* e = Pict(p); if (!e) return;
    float bw = box.right - box.left, bh = box.bottom - box.top, k = std::min(bw / p->w, bh / p->h); if (!grow) k = std::min(k, 96 / g_ui);
    float w = p->w * k, h = p->h * k, x = box.left + (bw - w) / 2, y = box.top + (bh - h) / 2;
    float px = g_ui / 96; x = std::round(x * px) / px; y = std::round(y * px) / px;
    if (!round) { rt->DrawBitmap(e->bmp.Get(), R(x, y, w, h), alpha * g_alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR); return; }
    if (!e->brush) rt->CreateBitmapBrush(e->bmp.Get(), e->brush.GetAddressOf());
    if (!e->brush) return;
    e->brush->SetTransform(D2D1::Matrix3x2F(k, 0, 0, k, x, y)); e->brush->SetOpacity(alpha * g_alpha); rt->FillRoundedRectangle({R(x, y, w, h), round, round}, e->brush.Get());
}

void DrawCover(const std::shared_ptr<const Pixels>& p, D2D1_RECT_F r, float alpha, float round) {
    auto* e = Pict(p); if (!e) return;
    if (!e->brush) rt->CreateBitmapBrush(e->bmp.Get(), e->brush.GetAddressOf());
    if (!e->brush) return;
    float w = r.right - r.left, h = r.bottom - r.top, k = std::max(w / p->w, h / p->h); round = Rad(r, round);
    e->brush->SetTransform(D2D1::Matrix3x2F(k, 0, 0, k, r.left + (w - p->w * k) / 2, r.top + (h - p->h * k) / 2)); e->brush->SetOpacity(alpha * g_alpha); rt->FillRoundedRectangle({r, round, round}, e->brush.Get());
}

// ---------- Shelf's own artwork ----------
// A folder on a 100 x 82 grid: the back with its tab, something peeking out, and a front panel with a soft shine.
void FolderPic(D2D1_RECT_F r, UINT32 c, float a, bool paper, const wchar_t* glyph, const std::shared_ptr<const Pixels>& peek) {
    if (!g_folder) {
        ComPtr<ID2D1GeometrySink> k;
        if (FAILED(g_d2d->CreatePathGeometry(g_folder.GetAddressOf())) || FAILED(g_folder->Open(k.GetAddressOf()))) { g_folder.Reset(); return; }
        auto arc = [&](float x, float y, float rad) { k->AddArc({{x, y}, {rad, rad}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL}); };
        k->BeginFigure({0, 12}, D2D1_FIGURE_BEGIN_FILLED); arc(10, 2, 10); k->AddLine({33, 2}); k->AddBezier({{39, 2}, {41, 4}, {44, 7}}); k->AddBezier({{47, 10}, {49, 11}, {54, 11}}); k->AddLine({90, 11}); arc(100, 21, 10);
        k->AddLine({100, 72}); arc(90, 82, 10); k->AddLine({10, 82}); arc(0, 72, 10); k->EndFigure(D2D1_FIGURE_END_CLOSED); k->Close();
    }
    float w = r.right - r.left, h = r.bottom - r.top, s = std::min(w / 100, h / 84), x = r.left + (w - 100 * s) / 2, y = r.top + (h - 84 * s) / 2; bool big = w > 60;
    D2D1_MATRIX_3X2_F old; rt->GetTransform(&old); rt->SetTransform(D2D1::Matrix3x2F(s, 0, 0, s, x, y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old)); DWORD cs = P.corners; P.corners = 0;
    if (auto* g = Grad(Mix(c, 0, .18f), Mix(c, 0, .38f))) { g->SetStartPoint({0, 0}); g->SetEndPoint({0, 60}); g->SetOpacity(a * g_alpha); rt->FillGeometry(g_folder.Get(), g); }
    float lid = std::clamp(g_lid, 0.f, 1.2f); g_lid = 0;       // hovering lifts the paper and lowers the front a little
    if (peek) { Fill(R(8, 14 - 9 * lid, 84, 40), 0xFFFFFF, 5, a); DrawCover(peek, R(10, 16 - 9 * lid, 80, 46), a, 4); }
    else if (paper) { if (big) Fill(R(13, 14 - 11 * lid, 74, 30), Mix(c, 0xFFFFFF, .62f), 4, a); Fill(R(9, 18 - 6 * lid, 82, 30), Mix(c, 0xFFFFFF, .9f), 4, a); }
    float low = (peek ? 38.f : 26.f) + 5 * lid; auto front = R(0, low, 100, 82 - low); Shine(front, Mix(c, 0xFFFFFF, .26f), Mix(c, 0, .06f), 10, a); if (big) Fill(R(9, front.top + .8f, 82, .9f), 0xFFFFFF, 0, .35f * a);
    if (glyph && big) { D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F(s * .62f, 0, 0, s * .62f, x, y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old); rt->SetTransform(m); float gy = (front.top + front.bottom) / 2 / .62f; Text(glyph, R(50 / .62f - 30, gy - 30, 60, 60), fIconBig, Mix(c, 0xFFFFFF, .88f), 1); }
    P.corners = cs; rt->SetTransform(old);
}
struct KindOf { const wchar_t* exts; UINT32 c; const wchar_t* glyph; const wchar_t* name; };
static const KindOf& KindFor(const wstring& e) {
    static const KindOf k[] = {{L".jpg.jpeg.png.gif.webp.bmp.heic.avif.tif.tiff.svg.ico.jfif.cr2.cr3.nef.arw.dng.raf.", 0xBF5AF2, L"\xE8B9", L"Pictures"}, {L".psd.ai.afphoto.afdesign.xcf.fig.kra.", 0x5E5CE6, L"\xE790", L"Design"}, {L".mp4.mkv.mov.avi.webm.wmv.m4v.mpg.mpeg.flv.ts.", 0xFF375F, L"\xE8B2", L"Videos"}, {L".mp3.flac.wav.m4a.ogg.opus.aac.wma.mid.", 0xFF453A, L"\xE8D6", L"Music"},
        {L".pdf.", 0xE5352B, L"\xE8A5", L"PDF"}, {L".docx.doc.rtf.odt.epub.", 0x2F7CF6, L"\xE8A5", L"Documents"}, {L".xlsx.xls.csv.ods.tsv.", 0x28A745, L"\xE80A", L"Spreadsheets"}, {L".pptx.ppt.odp.key.", 0xF2711C, L"\xE7F4", L"Presentations"}, {L".zip.rar.7z.tar.gz.xz.cab.", 0xF0A92B, L"\xF012", L"Archives"}, {L".iso.img.vhd.vhdx.", 0x8E8E93, L"\xE958", L"Disk images"},
        {L".c.cpp.h.hpp.cs.py.js.ts.tsx.jsx.html.htm.css.lua.luau.rs.go.java.kt.swift.php.rb.sql.xml.json.yml.yaml.toml.sh.ps1.cmd.bat.reg.vbs.cmake.", 0x2FB5A8, L"\xE943", L"Code"}, {L".txt.md.log.ini.cfg.nfo.srt.", 0x8E8E93, L"\xE8A4", L"Text"}, {L".ttf.otf.woff.woff2.", 0x636AE8, L"\xE8D2", L"Fonts"}, {L".dll.sys.bin.dat.msi.drv.", 0x7C7C82, L"\xE713", L"System files"}, {L".torrent.", 0x30B0C7, L"\xE896", L"Torrents"}, {L".blend.stl.obj.3mf.glb.fbx.step.", 0xFF8A3D, L"\xF158", L"3D"}};
    static const KindOf other{L"", 0x7C7C82, L"\xE7C3", L"Other"}; if (e.size() > 1) for (auto& x : k) if (wcsstr(x.exts, (e + L".").c_str())) return x; return other;
}
UINT32 KindColour(const wstring& e) { return KindFor(e).c; }
const wchar_t* KindName(const wstring& e) { return KindFor(e).name; }
// A page with a turned corner, on an 80 x 100 grid.
void FilePic(D2D1_RECT_F r, const wstring& ext, float a) {
    if (!g_page) {
        ComPtr<ID2D1GeometrySink> k; auto arc = [&](float x, float y, float rad) { k->AddArc({{x, y}, {rad, rad}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL}); };
        if (FAILED(g_d2d->CreatePathGeometry(g_page.GetAddressOf())) || FAILED(g_page->Open(k.GetAddressOf()))) { g_page.Reset(); return; }
        k->BeginFigure({0, 10}, D2D1_FIGURE_BEGIN_FILLED); arc(10, 0, 10); k->AddLine({54, 0}); k->AddLine({80, 26}); k->AddLine({80, 90}); arc(70, 100, 10); k->AddLine({10, 100}); arc(0, 90, 10); k->EndFigure(D2D1_FIGURE_END_CLOSED); k->Close(); k.Reset();
        if (FAILED(g_d2d->CreatePathGeometry(g_fold.GetAddressOf())) || FAILED(g_fold->Open(k.GetAddressOf()))) { g_fold.Reset(); return; }
        k->BeginFigure({54, 0}, D2D1_FIGURE_BEGIN_FILLED); k->AddLine({80, 26}); k->AddLine({62, 26}); k->AddArc({{54, 18}, {8, 8}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL}); k->EndFigure(D2D1_FIGURE_END_CLOSED); k->Close();
    }
    if (!g_page || !g_fold) return;
    auto& k = KindFor(ext); float w = r.right - r.left, h = r.bottom - r.top, s = std::min(w / 80, h / 100), x = r.left + (w - 80 * s) / 2, y = r.top + (h - 100 * s) / 2; bool big = w > 40;
    D2D1_MATRIX_3X2_F old; rt->GetTransform(&old); auto world = *D2D1::Matrix3x2F::ReinterpretBaseType(&old), base = D2D1::Matrix3x2F(s, 0, 0, s, x, y) * world; rt->SetTransform(base); DWORD cs = P.corners; P.corners = 0;
    if (!big) {     // in the list: a small coloured page
        if (auto* g = Grad(Mix(k.c, 0xFFFFFF, .18f), k.c)) { g->SetStartPoint({0, 0}); g->SetEndPoint({0, 100}); g->SetOpacity(a * g_alpha); rt->FillGeometry(g_page.Get(), g); } rt->FillGeometry(g_fold.Get(), B(Mix(k.c, 0xFFFFFF, .6f), a));
        Fill(R(17, 47, 46, 8), 0xFFFFFF, 4, .9f * a); Fill(R(17, 67, 32, 8), 0xFFFFFF, 4, .9f * a);
    } else {
        UINT32 lo = T.light ? 0xE9EDF3 : 0xD5DAE2; if (auto* g = Grad(0xFFFFFF, lo)) { g->SetStartPoint({0, 0}); g->SetEndPoint({0, 100}); g->SetOpacity(a * g_alpha); rt->FillGeometry(g_page.Get(), g); } if (T.light) rt->DrawGeometry(g_page.Get(), B(0xC9D0DA, a), .8f); rt->FillGeometry(g_fold.Get(), B(Mix(k.c, 0xFFFFFF, .45f), a));
        rt->SetTransform(D2D1::Matrix3x2F(s * .75f, 0, 0, s * .75f, x, y) * world); Text(k.glyph, R(40 / .75f - 30, 43 / .75f - 30, 60, 60), fIconBig, k.c, 1); rt->SetTransform(base);
        wstring l = ext.size() > 1 ? ext.substr(1, 5) : L""; CharUpperBuffW(l.data(), (DWORD)l.size()); if (!l.empty()) { float lw = TextW(l, f13b) + 14; auto b = R(40 - lw / 2, 70, lw, 20); Shine(b, Mix(k.c, 0xFFFFFF, .12f), k.c, 6, a); Text(l, b, f13b, 0xFFFFFF, 1); }
    }
    P.corners = cs; rt->SetTransform(old);
}

// ---------- the font for the real text box (Windows draws that one, so it needs the font too) ----------
HFONT EditFont() {
    static HFONT f; static wstring of; static float at; static bool loaded;
    if (!loaded) {
        loaded = true;
        for (int id : {10, 11, 12}) if (HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10))) { DWORD n = 0; AddFontMemResourceEx(LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r), nullptr, &n); }
    }
    if (!f || of != P.font || at != g_ui) {
        if (f) DeleteObject(f);
        of = P.font; at = g_ui; f = CreateFontW(-(int)std::lround(13 * g_ui / 96), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, P.font.c_str());
    }
    return f;
}

wstring F(const wchar_t* f, ...) { wchar_t b[512]; va_list a; va_start(a, f); _vsnwprintf(b, 511, f, a); va_end(a); b[511] = 0; return b; }
wstring Bytes(double b) {
    const wchar_t* u[] = {L"bytes", L"KB", L"MB", L"GB", L"TB", L"PB"}; int i = 0;
    while (b >= 1000 && i < 5) { b /= 1024; i++; }
    return !i ? F(L"%.0f %s", b, b == 1 ? L"byte" : u[0]) : b < 10 ? F(L"%.1f %s", b, u[i]) : F(L"%.0f %s", b, u[i]);
}
