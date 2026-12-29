#pragma once
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using std::wstring;
using Microsoft::WRL::ComPtr;
#define APP L"Shelf"
#define VERSION L"0.8"

// ---------- settings ----------
struct Prefs {
    DWORD bg = 0x000000, text = 0xFFFFFF, accent = 0x0A84FF;
    DWORD panels = 1, glow = 0, dim = 1, size = 1, gpuDraw = 1, anim = 1;
    DWORD x = 0, y = 0, w = 0, h = 0, maxed = 0;
    DWORD hidden = 0, ext = 1, autoView = 1, view = 0, tile = 1, preview = 1, sort = 0, desc = 0;
    DWORD start = 1;            // 0 Home, 1 the tabs from last time
    DWORD askDelete = 0, startEv = 0, folderSizes = 1, scope = 0, folderStyle = 0;
    DWORD ver = 0, density = 1, corners = 0, icons = 0, group = 0, side = 1, oneClick = 0, exactDates = 0, bars = 1, newTab = 0, colType = 1, colDate = 1, peek = 1;
    DWORD homeHello = 1, homeDrives = 1, homePins = 1, homeRecent = 1, homeOften = 1, split = 0, share = 50, play = 1, sideDrives = 1, sideBin = 1;
    DWORD tools = 1, checks = 0, blankUp = 1, reuse = 1, sideNet = 0, sideGallery = 1, colMade = 0, wDate = 128, wType = 130, wSize = 108, wMade = 128, sugg = 1, binSort = 1, binDesc = 1;
    DWORD update = 3;           // 0 never, 1 tell me, 2 by itself, 3 not asked yet
    wstring font = L"Inter", image, tabs, pins, visits, tree;
};
extern Prefs P;
void LoadPrefs();
void SavePrefs(); DWORD PrefNow(const wchar_t* n, DWORD v);

// ---------- theme, worked out from background + text + accent like EarShape EQ and Pulse ----------
struct Palette { UINT32 bg, panel, hi, line, text, muted, faint, sel, hot, acc, onAcc, green; bool light; float panelAlpha; };
extern Palette T;
void ApplyTheme();
UINT32 Mix(UINT32 a, UINT32 b, float t);
float Contrast(UINT32 a, UINT32 b);

// ---------- window and drawing ----------
extern HWND g_wnd;
extern ID2D1HwndRenderTarget* rt;
extern IDWriteTextFormat *f11, *f12, *f13, *f13b, *f15, *f20, *f26, *fIcon, *fIconBig, *fWrap, *fMono, *fTile, *fBig;
extern float g_dpi, g_ui;   // monitor DPI, and the DPI we draw at (DPI x interface size)
extern D2D1_POINT_2F g_mouse;
extern bool g_anim;         // something is still moving: draw another frame
extern float g_dt;
extern unsigned g_frame;
extern float g_alpha;       // everything drawn is multiplied by this, for fading
extern float g_lid;         // how far the next folder picture is open, 0 to 1

struct Pixels { int w = 0, h = 0; std::vector<uint32_t> px; };       // premultiplied BGRA
struct Movie { wstring path; std::vector<std::shared_ptr<const Pixels>> frames; std::vector<int> ms; int all = 0; };       // a GIF that moves
std::shared_ptr<Movie> LoadMoving(const wstring& path);
std::shared_ptr<Pixels> PdfPage(const wstring& path, int page, int px); int PdfPages(const wstring& path);       // pages: 0 until the first one was drawn

enum Hit { H_NONE, H_ACT, H_ROW, H_LIST, H_TAB, H_CAPTION, H_MAX, H_SIDE, H_CRUMB, H_BLOCK, H_PANE, H_SPLIT, H_COLUMN, H_HEAD };
struct Zone { D2D1_RECT_F r; Hit id; int arg; std::function<void()> act, alt; };     // alt: middle click
extern std::vector<Zone> g_zones;

bool InitDrawing();
void Fonts();
HFONT EditFont();           // the interface font for the one real text box
void DropTarget();
void Redraw();
bool BeginFrame();
void EndFrame();
void Backdrop(float w, float h);
D2D1_RECT_F R(float x, float y, float w, float h);
bool In(const D2D1_RECT_F& r);
ID2D1Brush* B(UINT32 c, float a = 1);
void Fill(D2D1_RECT_F r, UINT32 c, float rad = 0, float a = 1);
void Edge(D2D1_RECT_F r, UINT32 c, float rad, float a = 1, float width = 1);
void Card(D2D1_RECT_F r);
void Text(const wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, UINT32 c, int align = 0);
float TextW(const wstring& s, IDWriteTextFormat* f);
float WrapH(const wstring& s, float w, IDWriteTextFormat* f = nullptr);
void Line(D2D1_POINT_2F a, D2D1_POINT_2F b, UINT32 c, float width);
void FolderPic(D2D1_RECT_F r, UINT32 c, float alpha = 1, bool paper = true, const wchar_t* glyph = nullptr, const std::shared_ptr<const struct Pixels>& peek = nullptr);      // Shelf's own folder drawing
void FilePic(D2D1_RECT_F r, const wstring& ext, float alpha = 1);      // and its own page for a kind of file
UINT32 KindColour(const wstring& ext);
const wchar_t* KindName(const wstring& ext);
UINT32 LookColour(const wstring& ext);      // the colour of its picture; KindColour is that of its group
bool Pictured(const wstring& ext);          // a photo or a video
void TypeMark(D2D1_RECT_F r, const wstring& ext, bool big, float alpha = 1);       // goes on top of a preview, says what it is
void Ring(D2D1_POINT_2F c, float rad, float width, float part, UINT32 col, UINT32 back);
void Shine(D2D1_RECT_F r, UINT32 top, UINT32 bottom, float rad, float a = 1);      // a soft vertical gradient
ID2D1Bitmap* Picture(const std::shared_ptr<const Pixels>& p);
void DrawCover(const std::shared_ptr<const Pixels>& p, D2D1_RECT_F r, float alpha = 1, float round = 0);     // fills the box, cutting off what sticks out
void DrawPicture(const std::shared_ptr<const Pixels>& p, D2D1_RECT_F box, float alpha = 1, float round = 0, bool grow = false);
extern wstring g_tag;                    // put before every Ease key, so two panes showing the same thing move on their own
float Ease(const wstring& key, float target, float speed = 16);
void Restart(const wstring& key, float from);
float Spring(const wstring& key);       // 0 to 1 with a little overshoot after a Restart, for things that pop
struct Fade { float old; Fade(float a) : old(g_alpha) { g_alpha *= a; } ~Fade() { g_alpha = old; } };
struct Zoom { D2D1_MATRIX_3X2_F old; Zoom(D2D1_POINT_2F at, float k); ~Zoom(); };
void Add(D2D1_RECT_F r, Hit id, int arg = 0, std::function<void()> act = {}, std::function<void()> alt = {});
bool LoadBackdropImage(const wstring& path);
void Toast(wstring t, bool bad = false, const wchar_t* action = nullptr, std::function<void()> act = {});

float CodeView(const wstring& id, const wstring& text, const wstring& ext, D2D1_RECT_F r, float scroll, int slot, int mostLines);       // returns the full height
void ForgetCode();

wstring F(const wchar_t* f, ...);
wstring Bytes(double b);

// ---------- controls for the settings page ----------
void OpenStrip(float h);
float Seg(float right, float cy, std::vector<const wchar_t*> l, int sel, const wchar_t* key, std::function<void(int)> pick);
float Switch(float right, float cy, bool on, const wchar_t* key, std::function<void()> flip);
float Btn(float x, float cy, const wstring& s, std::function<void()> f, bool sel = false, int dot = -1, int dotBg = 0);
struct Theme { const wchar_t* name; DWORD bg, text, accent; };
const std::vector<Theme>& Themes();
void UseTheme(const Theme& t);
extern bool g_settings;
void DrawSettings(float w, float h, float top);
void SettingsWheel(float d);
void Later(std::function<void()> f);    // run once the current click is finished (dialogs)
void RunPending();
void ResizeForScale();
void FilesChanged();                    // a setting changed what the list shows
