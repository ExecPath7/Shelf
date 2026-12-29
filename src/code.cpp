// Text in the preview: colours for code, numbers beside the lines. One finished layout is kept, so scrolling only moves it.
#include "ui.h"
#include <cmath>
#include <set>

extern IDWriteFactory* g_dw;
static ComPtr<IDWriteTextLayout> g_lay[2], g_nums[2]; static wstring g_key[2]; static float g_high[2], g_gut[2];
void ForgetCode() { for (int i = 0; i < 2; i++) { g_lay[i].Reset(); g_nums[i].Reset(); g_key[i].clear(); } }
static bool IsCode(const wstring& x) { return x.size() > 1 && wcsstr(L".c.cpp.h.hpp.cs.py.js.ts.tsx.jsx.html.htm.css.lua.luau.rs.go.java.kt.swift.php.rb.sql.xml.json.yml.yaml.toml.sh.ps1.cmd.bat.reg.vbs.cmake.ini.cfg.conf.inf.rc.scss.less.vue.svelte.dart.gradle.glsl.hlsl.properties.env.r.pl.csproj.vcxproj.", (x + L".").c_str()); }
struct Span { UINT32 at, n; int kind; };        // 0 word of the language, 1 text in quotes, 2 number, 3 comment, 4 name before a bracket, 5 tag or key
static std::vector<Span> Read(const wstring& s, const wstring& x) {
    static const std::set<wstring> words{L"if", L"else", L"for", L"while", L"do", L"switch", L"case", L"break", L"continue", L"return", L"function", L"local", L"end", L"then", L"elseif", L"elif", L"def", L"class", L"struct", L"enum", L"union", L"namespace", L"using", L"import", L"from", L"as", L"in", L"not", L"and", L"or", L"is", L"None", L"True", L"False", L"true", L"false", L"null", L"nullptr", L"nil", L"undefined", L"const", L"let", L"var", L"static", L"void", L"int", L"float", L"double", L"bool", L"char", L"auto", L"unsigned", L"long", L"short", L"string", L"public", L"private", L"protected", L"new", L"delete", L"this", L"self", L"super", L"try", L"catch", L"except", L"finally", L"throw", L"raise", L"with", L"lambda", L"yield", L"async", L"await", L"export", L"default", L"extends", L"implements", L"interface", L"typeof", L"fn", L"mut", L"pub", L"impl", L"use", L"match", L"trait", L"func", L"go", L"defer", L"package", L"type", L"template", L"typename", L"constexpr", L"override", L"virtual", L"inline", L"extern", L"goto", L"repeat", L"until", L"echo", L"set", L"SELECT", L"FROM", L"WHERE", L"INSERT", L"UPDATE", L"DELETE", L"JOIN", L"CREATE", L"TABLE", L"select", L"where", L"join", L"foreach", L"param", L"pass", L"global", L"readonly", L"abstract", L"final", L"include", L"define"};
    auto any = [&](const wchar_t* l) { return wcsstr(l, (x + L".").c_str()) != nullptr; };
    bool slash = any(L".c.cpp.h.hpp.cs.js.ts.tsx.jsx.rs.go.java.kt.swift.php.css.rc.scss.less.dart.gradle.glsl.hlsl."), hash = any(L".py.rb.sh.ps1.yml.yaml.toml.cmake.conf.cfg.properties.env.r.pl."), dash = any(L".lua.luau.sql."), semi = any(L".ini.reg.inf."), mark = any(L".html.htm.xml.vue.svelte.csproj.vcxproj."), rem = any(L".cmd.bat.");
    std::vector<Span> o; size_t n = s.size(), i = 0; auto word = [](wchar_t c) { return iswalnum(c) || c == L'_'; }; auto add = [&](size_t a, size_t b, int k) { o.push_back({UINT32(a), UINT32(b - a), k}); };
    auto line = [&](size_t a) { auto e = s.find(L'\n', a); return e == s.npos ? n : e; };
    while (i < n && o.size() < 20000) {
        wchar_t c = s[i], d = i + 1 < n ? s[i + 1] : 0; bool first = !i || s[i - 1] == L'\n';
        if (slash && c == L'/' && d == L'*') { auto e = s.find(L"*/", i + 2); e = e == s.npos ? n : e + 2; add(i, e, 3); i = e; continue; }
        if (mark && s.compare(i, 4, L"<!--") == 0) { auto e = s.find(L"-->", i); e = e == s.npos ? n : e + 3; add(i, e, 3); i = e; continue; }
        if ((slash && !any(L".css.") && c == L'/' && d == L'/') || (hash && c == L'#') || (dash && c == L'-' && d == L'-') || (semi && c == L';') || (rem && first && (s.compare(i, 2, L"::") == 0 || _wcsnicmp(s.c_str() + i, L"rem ", 4) == 0))) { auto e = line(i); add(i, e, 3); i = e; continue; }
        if (slash && c == L'#' && first) { size_t e = i + 1; while (e < n && word(s[e])) e++; add(i, e, 0); i = e; continue; }
        if (semi && c == L'[' && first) { auto e = line(i); add(i, e, 5); i = e; continue; }
        if (c == L'"' || (c == L'\'' && !mark) || (c == L'`' && slash)) { size_t e = i + 1; while (e < n && s[e] != c && (s[e] != L'\n' || c == L'`')) e += s[e] == L'\\' && !rem ? 2 : 1; e = std::min(n, e + 1); size_t k = e; while (k < n && s[k] == L' ') k++; add(i, e, any(L".json.") && k < n && s[k] == L':' ? 5 : 1); i = e; continue; }
        if (mark && c == L'<') { size_t e = i + 1; while (e < n && (word(s[e]) || s[e] == L'/' || s[e] == L'!' || s[e] == L'?' || s[e] == L'-' || s[e] == L':')) e++; add(i, e, 5); i = e; continue; }
        if (iswdigit(c)) { size_t e = i + 1; while (e < n && (iswalnum(s[e]) || s[e] == L'.')) e++; add(i, e, 2); i = e; continue; }
        if (iswalpha(c) || c == L'_') { size_t e = i + 1; while (e < n && word(s[e])) e++; if (!mark) { if (words.count(s.substr(i, e - i))) add(i, e, 0); else if (e < n && s[e] == L'(') add(i, e, 4); } i = e; continue; }
        i++;
    }
    return o;
}
float CodeView(const wstring& id, const wstring& text, const wstring& ext, D2D1_RECT_F r, float scroll, int slot, int most) {
    bool code = IsCode(ext); float w = r.right - r.left; wstring key = id + F(L"|%d|%d|%d|%x|%x|%d", int(w), int(text.size()), (int)T.light, T.acc, T.text, most);
    if (g_key[slot] != key || !g_lay[slot]) {
        g_key[slot] = key; g_lay[slot].Reset(); g_nums[slot].Reset(); wstring s = text; int lines = 1; for (size_t i = 0; i < s.size(); i++) if (s[i] == L'\n' && ++lines > most) { s.resize(i); lines--; break; }
        float gut = code ? 12 + 7.f * std::max(2, (int)std::to_wstring(lines).size()) : 0; g_gut[slot] = gut;
        if (FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fMono, std::max(20.f, w - gut), 1e6f, g_lay[slot].GetAddressOf()))) return 0;
        auto* l = g_lay[slot].Get();
        if (code) {
            l->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); static const UINT32 dark[] = {0xFF7AB2, 0x8FD98A, 0xD9C97C, 0x7F8C98, 0x82AAFF, 0x7FD1E0}, light[] = {0xA0208C, 0x1F7A33, 0x8A5A00, 0x6E7781, 0x2450C0, 0x0B6E80}; ComPtr<ID2D1SolidColorBrush> b[6];
            for (int i = 0; i < 6; i++) rt->CreateSolidColorBrush(D2D1::ColorF(T.light ? light[i] : dark[i]), b[i].GetAddressOf()); for (auto& p : Read(s, ext)) l->SetDrawingEffect(b[p.kind].Get(), {p.at, p.n});
            wstring nums; for (int i = 1; i <= lines; i++) nums += std::to_wstring(i) + L"\n"; g_dw->CreateTextLayout(nums.c_str(), (UINT32)nums.size(), fMono, gut - 10, 1e6f, g_nums[slot].GetAddressOf()); if (g_nums[slot]) g_nums[slot]->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        DWRITE_TEXT_METRICS m{}; l->GetMetrics(&m); g_high[slot] = m.height;
    }
    rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    if (g_nums[slot]) rt->DrawTextLayout({r.left, r.top - scroll}, g_nums[slot].Get(), B(T.faint, .7f)); rt->DrawTextLayout({r.left + g_gut[slot], r.top - scroll}, g_lay[slot].Get(), B(T.text));
    rt->PopAxisAlignedClip(); return g_high[slot];
}
