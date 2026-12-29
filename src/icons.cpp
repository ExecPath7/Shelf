// What a file looks like. Every common type has its own colour and its own sign, so files are easy to tell apart, also when small.
// Two things live here: the group a file belongs to (for the size map and the sums), and the picture of its type.
#include "ui.h"
#include <cmath>
#include <map>
#include <unordered_map>

extern ID2D1Factory* g_d2d; extern ID2D1StrokeStyle* g_round; ID2D1LinearGradientBrush* Grad(UINT32 a, UINT32 b);

// ---------- groups ----------
struct KindOf { const wchar_t* exts; UINT32 c; const wchar_t* name; };
static const KindOf KINDS[] = {{L".jpg.jpeg.png.gif.webp.bmp.heic.heif.avif.jxl.tif.tiff.svg.ico.jfif.cr2.cr3.nef.arw.dng.raf.", 0xAF52DE, L"Pictures"}, {L".mp4.mkv.mov.avi.webm.wmv.m4v.mpg.mpeg.flv.", 0xF5315F, L"Videos"}, {L".mp3.flac.wav.m4a.ogg.opus.aac.wma.mid.midi.m3u.m3u8.pls.flp.als.", 0xFF6A3D, L"Music"},
    {L".psd.psb.ai.eps.afphoto.afdesign.afpub.xcf.fig.sketch.xd.kra.clip.", 0x5E5CE6, L"Design"}, {L".pdf.", 0xD9291C, L"PDF"}, {L".docx.doc.docm.dotx.rtf.odt.pages.", 0x2F6FED, L"Documents"}, {L".epub.mobi.azw3.fb2.djvu.cbz.cbr.", 0x9A6A3C, L"Books"}, {L".xlsx.xls.xlsm.csv.ods.tsv.numbers.", 0x1FA24C, L"Spreadsheets"}, {L".pptx.ppt.odp.key.", 0xE8590C, L"Presentations"},
    {L".zip.rar.7z.tar.gz.xz.bz2.zst.tgz.cab.", 0xF0A92B, L"Archives"}, {L".iso.img.vhd.vhdx.dmg.", 0x7B8794, L"Disk images"}, {L".exe.lnk.com.scr.msi.msix.appx.msixbundle.appinstaller.apk.jar.", 0x4F8DF7, L"Programs"},
    {L".c.cc.cxx.cpp.h.hpp.hxx.cs.py.pyw.ipynb.js.mjs.cjs.ts.mts.tsx.jsx.html.htm.css.scss.sass.less.lua.luau.rs.go.java.kt.swift.php.rb.dart.r.pl.vue.svelte.gd.glsl.hlsl.sql.xml.xaml.json.jsonc.sh.ps1.psm1.cmd.bat.vbs.ahk.cmake.gradle.sln.csproj.vcxproj.rc.asm.diff.patch.", 0x2FB5A8, L"Code"},
    {L".txt.md.markdown.log.nfo.srt.vtt.ass.sub.tex.bib.", 0x7D93B2, L"Text"}, {L".ini.cfg.conf.config.toml.yml.yaml.properties.env.reg.inf.gitignore.gitattributes.editorconfig.", 0x5F7A94, L"Settings files"}, {L".ttf.otf.woff.woff2.ttc.", 0x6366F1, L"Fonts"}, {L".db.sqlite.sqlite3.mdb.accdb.dbf.", 0x3E7CB1, L"Databases"}, {L".eml.msg.pst.ost.mbox.ics.", 0x2F9BE8, L"Mail and dates"},
    {L".torrent.", 0x20A4B8, L"Torrents"}, {L".blend.stl.obj.3mf.glb.gltf.fbx.step.stp.dae.ply.gcode.", 0xF5872A, L"3D"}, {L".rbxl.rbxlx.rbxm.rbxmx.", 0x0A9BF5, L"Roblox"}, {L".dll.sys.drv.ocx.cpl.mui.bin.dat.", 0x6B7280, L"System files"}};
static const KindOf OTHER{L"", 0x8A8A92, L"Other"};
static const KindOf& KindFor(const wstring& e) {
    if (e.size() < 2) return OTHER; static std::unordered_map<wstring, const KindOf*> known; if (known.size() > 3000) known.clear(); auto [it, fresh] = known.try_emplace(e, &OTHER);
    if (fresh) for (auto& k : KINDS) if (wcsstr(k.exts, (e + L".").c_str())) { it->second = &k; break; } return *it->second;
}
UINT32 KindColour(const wstring& e) { return KindFor(e).c; }
const wchar_t* KindName(const wstring& e) { return KindFor(e).name; }
bool Watchable(const wstring& e) { return &KindFor(e) == &KINDS[1]; }
bool Pictured(const wstring& e) { auto* k = &KindFor(e); return k == &KINDS[0] || k == &KINDS[1]; }       // says enough as a tiny picture of itself

// ---------- the picture of a type ----------
enum Mark { LINES, PAGE, PIC, PLAY, NOTE, TABLE, PIE, ZIPPER, DISC, GEAR, SLIDERS, PROMPT, CUBE, MAGNET, STACK, MAIL, DATES, BOOK, KEYS, INSTALL, BRUSH, WAIT, GLOBE, ANGLE, BLOCK, WINDOW, LETTERS };
struct Look { const wchar_t* exts; UINT32 c; int mark; const wchar_t* letters; int ink; };        // letters: what the small page says instead of showing the sign
static const Look LOOKS[] = {
    {L".gif.", 0xD6409F, PIC, L"GIF", -1}, {L".svg.", 0xF08C00, PIC, L"SVG", -1}, {L".cr2.cr3.nef.arw.dng.raf.", 0x7D4CC9, PIC, L"RAW", -1}, {L".jpg.jpeg.png.webp.bmp.heic.heif.avif.jxl.tif.tiff.jfif.ico.cur.", 0xAF52DE, PIC, nullptr, -1},
    {L".mp4.m4v.mov.mkv.avi.webm.wmv.mpg.mpeg.flv.", 0xF5315F, PLAY, nullptr, -1}, {L".mp3.wav.flac.m4a.ogg.opus.aac.wma.mid.midi.m3u.m3u8.pls.flp.als.", 0xFF6A3D, NOTE, nullptr, -1},
    {L".psd.psb.", 0x1D6FE0, BRUSH, L"Ps", -1}, {L".ai.eps.", 0xE8870C, BRUSH, L"Ai", -1}, {L".afphoto.afdesign.afpub.xcf.kra.clip.fig.sketch.xd.", 0x7A4FF2, BRUSH, nullptr, -1},
    {L".pdf.", 0xD9291C, PAGE, L"PDF", -1}, {L".docx.doc.docm.dotx.", 0x2563EB, LINES, L"W", -1}, {L".rtf.odt.pages.", 0x4C86F0, PAGE, nullptr, -1}, {L".epub.mobi.azw3.fb2.djvu.cbz.cbr.", 0x9A6A3C, BOOK, nullptr, -1},
    {L".xlsx.xls.xlsm.ods.numbers.", 0x178A41, TABLE, nullptr, -1}, {L".csv.tsv.", 0x3FAE6E, TABLE, L"CSV", -1}, {L".pptx.ppt.odp.key.", 0xE8590C, PIE, nullptr, -1},
    {L".zip.rar.7z.tar.gz.xz.bz2.zst.tgz.cab.", 0xF0A92B, ZIPPER, nullptr, -1}, {L".iso.img.vhd.vhdx.dmg.", 0x7B8794, DISC, nullptr, -1}, {L".exe.com.scr.lnk.appref-ms.", 0x4F8DF7, WINDOW, nullptr, -1}, {L".msi.msix.appx.msixbundle.appinstaller.", 0x0E9FE0, INSTALL, nullptr, -1}, {L".apk.", 0x3DDC84, INSTALL, L"APK", 0x0B3B20}, {L".jar.", 0xC2571A, INSTALL, L"JAR", -1},
    {L".bat.cmd.ps1.psm1.sh.vbs.ahk.", 0x4B5A70, PROMPT, nullptr, -1}, {L".js.mjs.cjs.", 0xEFCB20, ANGLE, L"JS", 0x2B2508}, {L".ts.mts.", 0x3178C6, ANGLE, L"TS", -1}, {L".jsx.tsx.", 0x18A7C9, ANGLE, L"JSX", -1}, {L".py.pyw.ipynb.", 0x30699C, ANGLE, L"PY", 0xFFE066}, {L".html.htm.", 0xE4552B, ANGLE, nullptr, -1}, {L".css.scss.sass.less.", 0x7A45C0, ANGLE, L"CSS", -1},
    {L".json.jsonc.", 0xB28A1C, ANGLE, L"{ }", -1}, {L".xml.xaml.", 0x6E8B3D, ANGLE, nullptr, -1}, {L".c.", 0x5C6BC0, ANGLE, L"C", -1}, {L".cpp.cc.cxx.", 0x1F6FB5, ANGLE, L"C++", -1}, {L".h.hpp.hxx.", 0x8E6BC8, ANGLE, L"H", -1}, {L".cs.", 0x8A3FA0, ANGLE, L"C#", -1}, {L".java.", 0xD9661F, ANGLE, L"JV", -1}, {L".kt.", 0x8A54F7, ANGLE, L"KT", -1}, {L".swift.", 0xF05138, ANGLE, L"SW", -1},
    {L".go.", 0x00A0C6, ANGLE, L"GO", -1}, {L".rs.", 0xB7481A, ANGLE, L"RS", -1}, {L".php.", 0x6D77B8, ANGLE, L"PHP", -1}, {L".rb.", 0xC5281C, ANGLE, L"RB", -1}, {L".lua.luau.", 0x3B4BD0, ANGLE, L"LUA", -1}, {L".vue.svelte.", 0x35A97A, ANGLE, L"VUE", -1}, {L".gd.", 0x478CBF, ANGLE, L"GD", -1}, {L".dart.r.pl.glsl.hlsl.asm.rc.diff.patch.", 0x2FA59A, ANGLE, nullptr, -1}, {L".sln.csproj.vcxproj.cmake.gradle.", 0x7B4FC9, GEAR, nullptr, -1},
    {L".txt.nfo.", 0x7D93B2, LINES, nullptr, -1}, {L".md.markdown.", 0x55708F, LINES, L"MD", -1}, {L".log.", 0x9A8466, LINES, L"LOG", -1}, {L".srt.vtt.ass.sub.", 0xB0567A, LINES, L"CC", -1}, {L".tex.bib.", 0x3D8A7A, LINES, L"TEX", -1}, {L".ini.cfg.conf.config.toml.yml.yaml.properties.env.reg.inf.gitignore.gitattributes.editorconfig.", 0x5F7A94, SLIDERS, nullptr, -1},
    {L".ttf.otf.woff.woff2.ttc.", 0x6366F1, LETTERS, L"Aa", -1}, {L".db.sqlite.sqlite3.mdb.accdb.dbf.sql.", 0x3E7CB1, STACK, nullptr, -1}, {L".eml.msg.pst.ost.mbox.", 0x2F9BE8, MAIL, nullptr, -1}, {L".ics.", 0xE5484D, DATES, nullptr, -1}, {L".pem.crt.cer.pfx.p12.pub.asc.gpg.ppk.kdbx.", 0xC2922A, KEYS, nullptr, -1}, {L".url.website.webloc.", 0x3B82F6, GLOBE, nullptr, -1},
    {L".torrent.", 0x20A4B8, MAGNET, nullptr, -1}, {L".blend.stl.obj.3mf.glb.gltf.fbx.step.stp.dae.ply.gcode.", 0xF5872A, CUBE, nullptr, -1}, {L".rbxl.rbxlx.rbxm.rbxmx.", 0x0A9BF5, BLOCK, nullptr, -1}, {L".crdownload.part.partial.tmp.temp.download.opdownload.", 0x8B93A1, WAIT, nullptr, -1}, {L".dll.sys.drv.ocx.cpl.mui.", 0x6B7280, GEAR, nullptr, -1}};
struct Known { UINT32 c; int mark; wstring letters; UINT32 ink; };
static const Known& LookOf(const wstring& e) {
    static std::unordered_map<wstring, Known> had; if (had.size() > 3000) had.clear(); auto [it, fresh] = had.try_emplace(e); Known& k = it->second; if (!fresh) return k;
    for (auto& l : LOOKS) if (e.size() > 1 && wcsstr(l.exts, (e + L".").c_str())) return k = {l.c, l.mark, l.letters ? l.letters : L"", l.ink >= 0 ? (UINT32)l.ink : 0xFFFFFF}, k;
    static const UINT32 quiet[] = {0x8A7FA6, 0x6F93A3, 0xA3866F, 0x74997F, 0xA3748A, 0x8E9468}; unsigned n = 7; for (wchar_t c : e) n = n * 31 + c;      // an unknown type says its own name, in a quiet colour of its own
    k = {e.size() > 1 ? quiet[n % 6] : 0x8A8A92, e.size() > 1 ? LETTERS : LINES, e.size() > 1 ? e.substr(1, 3) : L"", 0xFFFFFF}; CharUpperBuffW(k.letters.data(), (DWORD)k.letters.size()); return k;
}
UINT32 LookColour(const wstring& e) { return LookOf(e).c; }

using P2 = D2D1_POINT_2F;
static ID2D1PathGeometry* Shape(int id, const std::function<void(ID2D1GeometrySink*)>& draw) {
    static std::map<int, ComPtr<ID2D1PathGeometry>> had; auto& g = had[id]; if (g) return g.Get(); ComPtr<ID2D1GeometrySink> k;
    if (FAILED(g_d2d->CreatePathGeometry(g.GetAddressOf())) || FAILED(g->Open(k.GetAddressOf()))) { g.Reset(); return nullptr; } draw(k.Get()); k->Close(); return g.Get();
}
static void Poly(int id, std::initializer_list<P2> p, UINT32 c, float a, float round = 0) {
    auto* g = Shape(id, [&](ID2D1GeometrySink* k) { k->BeginFigure(*p.begin(), D2D1_FIGURE_BEGIN_FILLED); for (auto* q = p.begin() + 1; q != p.end(); q++) k->AddLine(*q); k->EndFigure(D2D1_FIGURE_END_CLOSED); });
    if (!g) return; rt->FillGeometry(g, B(c, a)); if (round > 0) rt->DrawGeometry(g, B(c, a), round, g_round);
}
// Signs live on a grid from -26 to 26. c is their colour, p that of the page behind them, for what is cut out.
static void Sign(int mark, UINT32 c, UINT32 p, float a) {
    auto line = [&](float x, float y, float x2, float y2, float w) { rt->DrawLine({x, y}, {x2, y2}, B(c, a), w, g_round); }; auto box = [&](float x, float y, float w, float h, float r, bool cut = false) { Fill(R(x, y, w, h), cut ? p : c, r, a); };
    auto dot = [&](float x, float y, float rx, float ry, bool cut = false) { rt->FillEllipse({{x, y}, rx, ry}, B(cut ? p : c, a)); }; auto ring = [&](float x, float y, float rx, float ry, float w) { rt->DrawEllipse({{x, y}, rx, ry}, B(c, a), w); };
    switch (mark) {
    case LINES: box(-23, -18, 46, 8, 4); box(-23, -3, 46, 8, 4); box(-23, 12, 28, 8, 4); break;
    case PAGE: box(-23, -20, 20, 19, 3); box(3, -20, 20, 7, 3); box(3, -8, 20, 7, 3); box(-23, 5, 46, 7, 3); box(-23, 17, 32, 7, 3); break;
    case PIC: dot(13, -13, 7, 7); Poly(1, {{-24, 18}, {-8, -7}, {3, 9}, {10, 0}, {23, 18}}, c, a, 4); break;
    case PLAY: Poly(2, {{-12, -18}, {18, 0}, {-12, 18}}, c, a, 8); break;
    case NOTE: dot(-13, 15, 9, 7.5f); dot(13, 9, 9, 7.5f); box(-9.5f, -16, 5.5f, 31, 0); box(16.5f, -22, 5.5f, 31, 0); Poly(3, {{-9.5f, -17}, {22, -25}, {22, -13}, {-9.5f, -5}}, c, a, 0); break;
    case TABLE: box(-24, -20, 48, 11, 3); box(-24, -5, 14, 11, 2); box(-6, -5, 30, 11, 2); box(-24, 10, 14, 11, 2); box(-6, 10, 30, 11, 2); break;
    case PIE: {
        if (auto* g = Shape(4, [](ID2D1GeometrySink* k) { k->BeginFigure({-3, 3}, D2D1_FIGURE_BEGIN_FILLED); k->AddLine({18, 3}); k->AddArc({{-3, -18}, {21, 21}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE}); k->EndFigure(D2D1_FIGURE_END_CLOSED); })) rt->FillGeometry(g, B(c, a));
        if (auto* g = Shape(5, [](ID2D1GeometrySink* k) { k->BeginFigure({4, -4}, D2D1_FIGURE_BEGIN_FILLED); k->AddLine({4, -24}); k->AddArc({{24, -4}, {20, 20}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL}); k->EndFigure(D2D1_FIGURE_END_CLOSED); })) rt->FillGeometry(g, B(c, a)); break; }
    case ZIPPER: for (int i = 0; i < 4; i++) box(i % 2 ? 0.f : -10.f, -26 + i * 8.f, 10, 8, 0); box(-11, 6, 22, 21, 5); box(-4, 14, 8, 8, 2, true); break;
    case DISC: dot(0, 0, 24, 24); dot(0, 0, 8.5f, 8.5f, true); dot(0, 0, 3.5f, 3.5f); break;
    case GEAR: ring(0, 0, 12.5f, 12.5f, 9); for (int i = 0; i < 8; i++) { float s = std::sin(i * .7854f), o = std::cos(i * .7854f); line(s * 17, o * 17, s * 21, o * 21, 7.5f); } break;
    case SLIDERS: for (int i = 0; i < 3; i++) { static const float at[] = {10, -10, 5}; float y = -16 + i * 16.f; line(-21, y, 21, y, 5.5f); dot(at[i], y, 8, 8, true); dot(at[i], y, 6.5f, 6.5f); } break;
    case PROMPT: line(-20, -14, -6, 0, 8); line(-6, 0, -20, 14, 8); line(4, 15, 21, 15, 8); break;
    case CUBE: Poly(6, {{0, -25}, {21, -13}, {0, -1}, {-21, -13}}, c, a); Poly(7, {{-23, -8}, {-2.5f, 3.5f}, {-2.5f, 26}, {-23, 14}}, c, a * .78f); Poly(8, {{23, -8}, {2.5f, 3.5f}, {2.5f, 26}, {23, 14}}, c, a * .58f); break;
    case MAGNET: if (auto* g = Shape(9, [](ID2D1GeometrySink* k) { k->BeginFigure({-15, -22}, D2D1_FIGURE_BEGIN_HOLLOW); k->AddLine({-15, 3}); k->AddArc({{15, 3}, {15, 15}, 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL}); k->AddLine({15, -22}); k->EndFigure(D2D1_FIGURE_END_OPEN); })) rt->DrawGeometry(g, B(c, a), 12); box(-22, -13, 14, 5, 0, true); box(8, -13, 14, 5, 0, true); break;
    case STACK: for (int i = 0; i < 3; i++) box(-21, -22 + i * 15.5f, 42, 12.5f, 6); break;
    case MAIL: box(-25, -18, 50, 36, 6); rt->DrawLine({-19, -11}, {0, 4}, B(p, a), 5, g_round); rt->DrawLine({0, 4}, {19, -11}, B(p, a), 5, g_round); break;
    case DATES: line(-11, -24, -11, -16, 6); line(11, -24, 11, -16, 6); box(-23, -19, 46, 42, 7); box(-17, -6, 34, 23, 3, true); for (int i = 0; i < 6; i++) dot(-10 + i % 3 * 10.f, 1 + i / 3 * 9.f, 3, 3); break;
    case BOOK: Poly(10, {{-3, -12}, {-11, -17}, {-24, -17}, {-24, 13}, {-11, 13}, {-3, 18}}, c, a, 2); Poly(11, {{3, -12}, {11, -17}, {24, -17}, {24, 13}, {11, 13}, {3, 18}}, c, a, 2); break;
    case KEYS: ring(-10, -10, 10, 10, 8); line(-2, -2, 20, 20, 7.5f); line(10, 10, 17, 3, 7); line(18, 18, 24, 12, 7); break;
    case INSTALL: line(0, -22, 0, 4, 8); line(-11, -6, 0, 5, 8); line(0, 5, 11, -6, 8); line(-21, 8, -21, 20, 7); line(-21, 20, 21, 20, 7); line(21, 20, 21, 8, 7); break;
    case BRUSH: line(20, -20, 3, -1, 10); dot(-7, 9, 11, 10); Poly(12, {{-17, 9}, {-22, 21}, {-5, 19}}, c, a, 2); break;
    case WAIT: line(-14, -21, 14, -21, 6); line(-14, 21, 14, 21, 6); Poly(13, {{-11, -17}, {11, -17}, {0, 1}}, c, a, 2); Poly(14, {{-11, 17}, {11, 17}, {0, -1}}, c, a, 2); break;
    case GLOBE: ring(0, 0, 21, 21, 5.5f); ring(0, 0, 9, 21, 4.5f); line(-20, 0, 20, 0, 4.5f); break;
    case ANGLE: line(-10, -13, -22, 0, 7); line(-22, 0, -10, 13, 7); line(10, -13, 22, 0, 7); line(22, 0, 10, 13, 7); line(4, -17, -4, 17, 5.5f); break;
    case BLOCK: Poly(15, {{-13, -23}, {23, -13}, {13, 23}, {-23, 13}}, c, a, 2); Poly(16, {{-4, -8}, {8, -4}, {4, 8}, {-8, 4}}, p, a, 0); break;
    case WINDOW: box(-25, -20, 50, 40, 7); box(-19, -8, 38, 22, 3, true); break;
    default:;
    }
}
static ComPtr<ID2D1PathGeometry> g_page, g_fold, g_band;
static bool Page() {        // a page with a turned corner, on an 80 x 100 grid
    if (g_page && g_fold && g_band) return true; ComPtr<ID2D1GeometrySink> k; auto arc = [&](float x, float y, float rad) { k->AddArc({{x, y}, {rad, rad}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL}); };
    auto open = [&](ComPtr<ID2D1PathGeometry>& g) { k.Reset(); g.Reset(); if (SUCCEEDED(g_d2d->CreatePathGeometry(g.GetAddressOf())) && SUCCEEDED(g->Open(k.GetAddressOf()))) return true; g.Reset(); return false; }; auto done = [&] { k->EndFigure(D2D1_FIGURE_END_CLOSED); k->Close(); };
    if (!open(g_page)) return false; k->BeginFigure({0, 10}, D2D1_FIGURE_BEGIN_FILLED); arc(10, 0, 10); k->AddLine({56, 0}); k->AddLine({80, 24}); k->AddLine({80, 90}); arc(70, 100, 10); k->AddLine({10, 100}); arc(0, 90, 10); done();
    if (!open(g_fold)) return false; k->BeginFigure({56, 0}, D2D1_FIGURE_BEGIN_FILLED); k->AddLine({80, 24}); k->AddLine({63, 24}); arc(56, 17, 7); done();
    if (!open(g_band)) return false; k->BeginFigure({0, 73}, D2D1_FIGURE_BEGIN_FILLED); k->AddLine({80, 73}); k->AddLine({80, 90}); arc(70, 100, 10); k->AddLine({10, 100}); arc(0, 90, 10); done(); return true;
}
// Small: a page in the colour of its type with a big white sign or a few letters. Large: a white page with the sign in colour and a band that says the type.
void FilePic(D2D1_RECT_F r, const wstring& ext, float a) {
    if (!Page()) return; auto& k = LookOf(ext); float w = r.right - r.left, h = r.bottom - r.top, s = std::min(w / 80, h / 100), x = r.left + (w - 80 * s) / 2, y = r.top + (h - 100 * s) / 2; bool big = w > 40;
    D2D1_MATRIX_3X2_F old; rt->GetTransform(&old); auto world = *D2D1::Matrix3x2F::ReinterpretBaseType(&old), base = D2D1::Matrix3x2F(s, 0, 0, s, x, y) * world; rt->SetTransform(base); DWORD cs = P.corners; P.corners = 0;
    auto sheet = [&](UINT32 hi, UINT32 lo) { if (auto* g = Grad(hi, lo)) { g->SetStartPoint({0, 0}); g->SetEndPoint({0, 100}); g->SetOpacity(a * g_alpha); rt->FillGeometry(g_page.Get(), g); } };
    auto at = [&](float cx, float cy, float z) { rt->SetTransform(D2D1::Matrix3x2F(z, 0, 0, z, cx, cy) * base); }; auto words = [&](const wstring& l, float cx, float cy, float room, float most, UINT32 c) { float z = std::min(most, room / std::max(1.f, TextW(l, f13b))); at(cx, cy, z); Text(l, R(-50, -20, 100, 40), f13b, c, 1); rt->SetTransform(base); };
    if (!big) {
        sheet(Mix(k.c, 0xFFFFFF, .14f), k.c); rt->FillGeometry(g_fold.Get(), B(Mix(k.c, 0xFFFFFF, .62f), a));
        if (!k.letters.empty()) words(k.letters, 40, 62, 66, 3, k.ink); else { at(40, 60, 1.06f); Sign(k.mark, k.ink, k.c, a); }
    } else {
        sheet(0xFFFFFF, T.light ? 0xEDF0F5 : 0xDDE2EA); if (T.light) rt->DrawGeometry(g_page.Get(), B(0xC9D0DA, a), .8f); UINT32 c = Contrast(k.c, 0xFFFFFF) < 2 ? Mix(k.c, 0, .16f) : k.c; rt->FillGeometry(g_fold.Get(), B(Mix(k.c, 0xFFFFFF, .5f), a));
        if (k.mark == LETTERS) { if (ext == L".ttf" || ext == L".otf" || ext.starts_with(L".woff") || ext == L".ttc") words(k.letters, 40, 42, 52, 2.8f, c); else for (int i = 0; i < 3; i++) rt->FillEllipse({{26 + i * 14.f, 42}, 4, 4}, B(Mix(k.c, 0xFFFFFF, .35f), a)); } else { at(39, 41, .96f); Sign(k.mark, c, 0xF7F9FC, a); }
        rt->SetTransform(base); if (ext.size() > 1) { rt->FillGeometry(g_band.Get(), B(k.c, a)); wstring l = ext.substr(1, 6); CharUpperBuffW(l.data(), (DWORD)l.size()); words(l, 40, 86.5f, 66, 1.35f, k.ink); }
    }
    P.corners = cs; rt->SetTransform(old);
}
// On top of a preview: a play sign for videos, otherwise the small page of its type, so a PDF, a song and a photo never look the same.
void TypeMark(D2D1_RECT_F r, const wstring& ext, bool big, float a) {
    if (Watchable(ext)) { D2D1_POINT_2F o{(r.left + r.right) / 2, (r.top + r.bottom) / 2}; float q = big ? 15.f : 7.f; rt->FillEllipse({o, q, q}, B(0, .55f * a)); D2D1_MATRIX_3X2_F old; rt->GetTransform(&old); rt->SetTransform(D2D1::Matrix3x2F(q / 40, 0, 0, q / 40, o.x + q * .04f, o.y) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old)); Sign(PLAY, 0xFFFFFF, 0, a); rt->SetTransform(old); }
    else if (big && !Pictured(ext)) FilePic(R(r.left - 4, r.bottom - 27, 25, 31), ext, a);
}
