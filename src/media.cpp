// Music and video in quick look. Windows' own player does the work (mfplay.dll), loaded only when something is played.
#include "app.h"
#include <mfapi.h>
#include <mfplay.h>

static IMFPMediaPlayer* g_player; static HWND g_screen; static wstring g_playing; static bool g_paused, g_hasVideo, g_failed, g_ready, g_ended; static float g_volume = .7f;
static struct Listener : IMFPMediaPlayerCallback {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** o) override { if (r == IID_IUnknown || r == __uuidof(IMFPMediaPlayerCallback)) { *o = this; return S_OK; } *o = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }       // lives as long as the app
    void STDMETHODCALLTYPE OnMediaPlayerEvent(MFP_EVENT_HEADER* e) override {
        if (!g_player) return;
        if (FAILED(e->hrEvent)) { g_failed = true; PostMessageW(g_wnd, M_MEDIA, 0, 0); return; }
        if (e->eEventType == MFP_EVENT_TYPE_MEDIAITEM_CREATED) { auto* c = (MFP_MEDIAITEM_CREATED_EVENT*)e; BOOL has = FALSE, sel = FALSE; if (c->pMediaItem) { c->pMediaItem->HasVideo(&has, &sel); g_hasVideo = has && sel; g_player->SetMediaItem(c->pMediaItem); } }
        if (e->eEventType == MFP_EVENT_TYPE_MEDIAITEM_SET) { g_ready = true; g_player->SetVolume(g_volume); if (!g_paused) g_player->Play(); }
        if (e->eEventType == MFP_EVENT_TYPE_PLAYBACK_ENDED) { g_ended = g_paused = true; }
        PostMessageW(g_wnd, M_MEDIA, 0, 0);
    }
} g_listen;
static LRESULT CALLBACK ScreenProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_LBUTTONUP) { MediaToggle(); return 0; }
    if (m == WM_MOUSEWHEEL || m == WM_KEYDOWN || m == WM_CHAR) return SendMessageW(g_wnd, m, w, l);
    if (m == WM_LBUTTONDOWN) { SetFocus(g_wnd); return 0; }
    if (m == WM_ERASEBKGND) { RECT r; GetClientRect(h, &r); FillRect((HDC)w, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); return 1; }
    if (m == WM_PAINT) { PAINTSTRUCT p; BeginPaint(h, &p); EndPaint(h, &p); if (g_player && g_hasVideo) g_player->UpdateVideo(); return 0; }
    if (m == WM_SIZE && g_player && g_hasVideo) g_player->UpdateVideo();
    return DefWindowProcW(h, m, w, l);
}
bool MediaKind(const wstring& x, bool& video) {
    static const wchar_t *v = L".mp4.mkv.mov.avi.webm.wmv.m4v.mpg.mpeg.", *a = L".mp3.flac.wav.m4a.aac.wma.ogg.opus."; if (x.size() < 2) return false;
    video = wcsstr(v, (x + L".").c_str()); return video || wcsstr(a, (x + L".").c_str());
}
void MediaStop() {
    if (g_player) { auto* p = g_player; g_player = nullptr; p->Shutdown(); p->Release(); }
    if (g_screen) ShowWindow(g_screen, SW_HIDE);
    g_playing.clear(); g_ready = g_hasVideo = g_failed = g_paused = g_ended = false;
}
void MediaPlay(const wstring& path) {
    if (g_playing == path) return;
    MediaStop(); g_playing = path;
    if (!g_screen) {
        WNDCLASSEXW c{sizeof c}; c.lpfnWndProc = ScreenProc; c.hInstance = GetModuleHandleW(nullptr); c.lpszClassName = L"ShelfScreen"; c.hCursor = LoadCursorW(nullptr, IDC_HAND); RegisterClassExW(&c);
        g_screen = CreateWindowExW(0, c.lpszClassName, L"", WS_CHILD, 0, 0, 16, 16, g_wnd, nullptr, c.hInstance, nullptr);
    }
    static auto make = (HRESULT(WINAPI*)(LPCWSTR, BOOL, MFP_CREATION_OPTIONS, IMFPMediaPlayerCallback*, HWND, IMFPMediaPlayer**))(void*)GetProcAddress(LoadLibraryExW(L"mfplay.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "MFPCreateMediaPlayer");
    if (!make || FAILED(make(nullptr, FALSE, MFP_OPTION_NONE, &g_listen, g_screen, &g_player)) || FAILED(g_player->CreateMediaItemFromURL(path.c_str(), FALSE, 0, nullptr))) { MediaStop(); g_playing = path; g_failed = true; }
}
void MediaToggle() { if (!g_player || !g_ready) return; if (g_ended) { g_ended = false; MediaSeek(0); } g_paused = !g_paused; if (g_paused) g_player->Pause(); else g_player->Play(); Redraw(); }
void MediaSeek(double s) { if (!g_player) return; PROPVARIANT v; PropVariantInit(&v); v.vt = VT_I8; v.hVal.QuadPart = (LONGLONG)(std::max(0., s) * 1e7); g_player->SetPosition(MFP_POSITIONTYPE_100NS, &v); if (g_ended && s > 0) g_ended = false; Redraw(); }
void MediaVolume(float v) { g_volume = std::clamp(v, 0.f, 1.f); if (g_player) g_player->SetVolume(g_volume); Redraw(); }
MediaState MediaNow() {
    MediaState m; m.failed = g_failed; m.ready = g_ready; m.paused = g_paused; m.video = g_hasVideo; m.volume = g_volume; if (!g_player || !g_ready) return m;
    PROPVARIANT v; PropVariantInit(&v); if (SUCCEEDED(g_player->GetPosition(MFP_POSITIONTYPE_100NS, &v)) && (v.vt == VT_I8 || v.vt == VT_UI8)) m.at = v.hVal.QuadPart / 1e7;
    PropVariantInit(&v); if (SUCCEEDED(g_player->GetDuration(MFP_POSITIONTYPE_100NS, &v)) && (v.vt == VT_I8 || v.vt == VT_UI8)) m.length = v.hVal.QuadPart / 1e7;
    if (g_ended) m.at = m.length; return m;
}
void MediaPlace(D2D1_RECT_F r) {
    if (!g_screen) return; if (!g_hasVideo || !g_ready) { ShowWindow(g_screen, SW_HIDE); return; }
    float k = g_ui / 96; int x = int(r.left * k), y = int(r.top * k), w = int((r.right - r.left) * k), h = int((r.bottom - r.top) * k); RECT q; GetWindowRect(g_screen, &q); MapWindowPoints(nullptr, g_wnd, (POINT*)&q, 2);
    if (q.left != x || q.top != y || q.right - q.left != w || q.bottom - q.top != h || !IsWindowVisible(g_screen)) SetWindowPos(g_screen, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
