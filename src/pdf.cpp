// A page of a PDF as a picture, drawn by the PDF reader that's part of Windows. Only for the file you're looking at,
// never for a whole folder of them, so a PDF you just downloaded isn't read until you look at it.
#include "app.h"
#include "ui.h"
#include <inspectable.h>
#include <roapi.h>
#include <asyncinfo.h>
#include <wincodec.h>
#include <memory>
#include <mutex>
#include <map>
#include <thread>

static const IID kPdf{0x433A0B5F, 0xC007, 0x4788, {0x90, 0xF2, 0x08, 0x14, 0x3D, 0x92, 0x25, 0x99}}, kOptions{0x3C98056F, 0xB7CF, 0x4C29, {0x9A, 0x04, 0x52, 0xD9, 0x02, 0x67, 0xF4, 0x25}},
    kStream{0x905A0FE1, 0xBC53, 0x11DF, {0x8C, 0x49, 0x00, 0x1E, 0x4F, 0xC6, 0x86, 0xDA}}, kInfo{0x00000036, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
#define CALL(n) virtual HRESULT STDMETHODCALLTYPE n
struct Wide2 { float w, h; };
struct Job : IInspectable { CALL(put_Completed)(void*) = 0; CALL(get_Completed)(void**) = 0; CALL(GetResults)(void**) = 0; };
struct Options : IInspectable { CALL(a1)() = 0; CALL(a2)() = 0; CALL(a3)() = 0; CALL(put_DestinationWidth)(UINT32) = 0; CALL(a4)() = 0; CALL(put_DestinationHeight)(UINT32) = 0; };
struct Page : IInspectable { CALL(RenderToStreamAsync)(void*, Job**) = 0; CALL(RenderWithOptionsToStreamAsync)(void*, Options*, Job**) = 0; CALL(PreparePageAsync)(Job**) = 0; CALL(get_Index)(UINT32*) = 0; CALL(get_Size)(Wide2*) = 0; };
struct Pdf : IInspectable { CALL(GetPage)(UINT32, Page**) = 0; CALL(get_PageCount)(UINT32*) = 0; CALL(get_IsPasswordProtected)(boolean*) = 0; };
struct Statics : IInspectable { CALL(LoadFromFileAsync)(void*, Job**) = 0; CALL(LoadFromFileWithPasswordAsync)(void*, HSTRING, Job**) = 0; CALL(LoadFromStreamAsync)(void*, Job**) = 0; };

static std::mutex g_lock; static std::map<wstring, int> g_pages;
int PdfPages(const wstring& path) { std::lock_guard g(g_lock); auto i = g_pages.find(path); return i == g_pages.end() ? 0 : i->second; }

static bool Done(Job* j) {      // wait for Windows, but never for good
    ComPtr<IAsyncInfo> n; if (!j || FAILED(j->QueryInterface(kInfo, (void**)n.GetAddressOf()))) return false; AsyncStatus s = AsyncStatus::Started;
    for (ULONGLONG end = GetTickCount64() + 15000; SUCCEEDED(n->get_Status(&s)) && s == AsyncStatus::Started && GetTickCount64() < end;) Sleep(4);
    if (s == AsyncStatus::Started) n->Cancel(); return s == AsyncStatus::Completed;
}
static std::shared_ptr<Pixels> Read(IStream* st) {
    ComPtr<IWICImagingFactory> w; ComPtr<IWICBitmapDecoder> d; ComPtr<IWICBitmapFrameDecode> f; ComPtr<IWICFormatConverter> c; UINT x = 0, y = 0; LARGE_INTEGER zero{};
    if (FAILED(st->Seek(zero, STREAM_SEEK_SET, nullptr)) || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), (void**)w.GetAddressOf())) || FAILED(w->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, d.GetAddressOf())) || FAILED(d->GetFrame(0, f.GetAddressOf())) || FAILED(f->GetSize(&x, &y)) || !x || !y || x > 8000 || y > 8000) return nullptr;
    if (FAILED(w->CreateFormatConverter(c.GetAddressOf())) || FAILED(c->Initialize(f.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return nullptr;
    auto p = std::make_shared<Pixels>(); p->w = x; p->h = y; p->px.resize(size_t(x) * y); return SUCCEEDED(c->CopyPixels(nullptr, x * 4, UINT(p->px.size() * 4), (BYTE*)p->px.data())) ? p : nullptr;
}
static std::shared_ptr<Pixels> Draw(const wstring& path, int page, int px) {
    HMODULE c = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), s = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); if (!c || !s) return nullptr;
    auto make = (HRESULT(WINAPI*)(PCNZWCH, UINT32, HSTRING*))(void*)GetProcAddress(c, "WindowsCreateString"); auto drop = (HRESULT(WINAPI*)(HSTRING))(void*)GetProcAddress(c, "WindowsDeleteString");
    auto get = (HRESULT(WINAPI*)(HSTRING, REFIID, void**))(void*)GetProcAddress(c, "RoGetActivationFactory"); auto fresh = (HRESULT(WINAPI*)(HSTRING, IInspectable**))(void*)GetProcAddress(c, "RoActivateInstance");
    auto file = (HRESULT(WINAPI*)(PCWSTR, DWORD, REFIID, void**))(void*)GetProcAddress(s, "CreateRandomAccessStreamOnFile"); auto over = (HRESULT(WINAPI*)(IStream*, int, REFIID, void**))(void*)GetProcAddress(s, "CreateRandomAccessStreamOverStream"); if (!make || !drop || !get || !fresh || !file || !over) return nullptr;
    auto name = [&](const wchar_t* n) { HSTRING h = nullptr; make(n, (UINT32)wcslen(n), &h); return h; }; HSTRING n1 = name(L"Windows.Data.Pdf.PdfDocument"), n2 = name(L"Windows.Data.Pdf.PdfPageRenderOptions"); std::shared_ptr<void> end(nullptr, [&](void*) { drop(n1); drop(n2); });
    ComPtr<Statics> all; ComPtr<IUnknown> in, out; ComPtr<Job> j, k; ComPtr<Pdf> doc; ComPtr<Page> p; ComPtr<IInspectable> oi; ComPtr<Options> o; ComPtr<IStream> mem; UINT32 count = 0; Wide2 z{};
    if (FAILED(get(n1, kPdf, (void**)all.GetAddressOf())) || FAILED(file(path.c_str(), GENERIC_READ, kStream, (void**)in.GetAddressOf())) || FAILED(all->LoadFromStreamAsync(in.Get(), j.GetAddressOf())) || !Done(j.Get()) || FAILED(j->GetResults((void**)doc.GetAddressOf())) || !doc) return nullptr;
    if (FAILED(doc->get_PageCount(&count)) || !count) return nullptr; { std::lock_guard g(g_lock); if (g_pages.size() > 500) g_pages.clear(); g_pages[path] = (int)count; }
    if (page < 0 || (UINT32)page >= count || FAILED(doc->GetPage(page, p.GetAddressOf())) || FAILED(p->get_Size(&z)) || !(z.w > 0) || !(z.h > 0)) return nullptr;
    float f = px / std::max(z.w, z.h); if (FAILED(fresh(n2, oi.GetAddressOf())) || FAILED(oi->QueryInterface(kOptions, (void**)o.GetAddressOf()))) return nullptr;
    o->put_DestinationWidth(std::clamp(UINT32(z.w * f), 1u, 4000u)); o->put_DestinationHeight(std::clamp(UINT32(z.h * f), 1u, 4000u));
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, mem.GetAddressOf())) || FAILED(over(mem.Get(), 0, kStream, (void**)out.GetAddressOf())) || FAILED(p->RenderWithOptionsToStreamAsync(out.Get(), o.Get(), k.GetAddressOf())) || !Done(k.Get())) return nullptr;
    return Read(mem.Get());
}
std::shared_ptr<Pixels> PdfPage(const wstring& path, int page, int px) {
    std::shared_ptr<Pixels> r; std::thread([&] { if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return; r = Draw(path, page, px); CoUninitialize(); }).join(); return r;       // a thread of its own: Windows' reader wants one without a window
}
