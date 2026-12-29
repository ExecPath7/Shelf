// ZIP files, made and opened by Shelf itself (miniz does the compression), so names in any alphabet survive.
#include "app.h"
#include "miniz/miniz.h"
#include <memory>
#include <set>
#include <thread>
wstring LongPath(const wstring& p); wstring FreeName(const wstring& dir, const wstring& stem, const wstring& ext); DWORD RunTar(const wstring& archive, const wstring& to);

static std::string U8(const wstring& s) { int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string o(n, 0); WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), o.data(), n, nullptr, nullptr); return o; }
static wstring Wide(const std::string& s, UINT cp) { int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0); wstring o(n, 0); MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), o.data(), n); return o; }
// Macs and some tools write UTF-8 names without marking them as such. Real old names almost never happen to be valid UTF-8.
static wstring NameIn(const std::string& s, bool marked) { return Wide(s, marked || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0) ? CP_UTF8 : CP_OEMCP); }
struct File {
    HANDLE h = INVALID_HANDLE_VALUE; bool bad = false; uint64_t pos = 0;
    File(const wstring& p, bool write) { h = CreateFileW(LongPath(p).c_str(), write ? GENERIC_WRITE : GENERIC_READ, write ? 0 : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, write ? CREATE_ALWAYS : OPEN_EXISTING, write ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_SEQUENTIAL_SCAN, nullptr); }
    ~File() { Close(); }
    void Close() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); h = INVALID_HANDLE_VALUE; }
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
    bool Seek(uint64_t at) { if (at == pos) return true; LARGE_INTEGER l; l.QuadPart = (LONGLONG)at; if (!SetFilePointerEx(h, l, nullptr, FILE_BEGIN)) { bad = true; return false; } pos = at; return true; }
    static size_t Read(void* o, mz_uint64 at, void* b, size_t n) { auto& f = *(File*)o; size_t done = 0; if (!f.Seek(at)) return 0; while (done < n) { DWORD r = 0; if (!ReadFile(f.h, (char*)b + done, (DWORD)std::min<size_t>(n - done, 1 << 20), &r, nullptr)) { f.bad = true; break; } if (!r) break; done += r; f.pos += r; } return done; }
    static size_t Write(void* o, mz_uint64 at, const void* b, size_t n) { auto& f = *(File*)o; size_t done = 0; if (!f.Seek(at)) return 0; while (done < n) { DWORD w = 0; if (!WriteFile(f.h, (const char*)b + done, (DWORD)std::min<size_t>(n - done, 1 << 20), &w, nullptr) || !w) { f.bad = true; break; } done += w; f.pos += w; } return done; }
};
static MZ_TIME_T Clock(FILETIME t) { return MZ_TIME_T(((uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) - 116444736000000000ull) / 10000000); }
struct Item { wstring path; std::string name; uint64_t size; MZ_TIME_T time; bool dir; };
static void Gather(const wstring& p, const std::string& name, std::vector<Item>& out) {
    WIN32_FILE_ATTRIBUTE_DATA a; if (!GetFileAttributesExW(LongPath(p).c_str(), GetFileExInfoStandard, &a)) return;
    bool dir = a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY; out.push_back({p, dir ? name + "/" : name, uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow, Clock(a.ftLastWriteTime), dir}); if (!dir) return;
    WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW(LongPath(Join(p, L"*")).c_str(), &d); if (h == INVALID_HANDLE_VALUE) return;
    do { wstring n = d.cFileName; if (n == L"." || n == L"..") continue; if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT && IsReparseTagNameSurrogate(d.dwReserved0)) continue; Gather(Join(p, n), name + "/" + U8(n), out); } while (FindNextFileW(h, &d));      // links would lead out of the folder, or round in circles
    FindClose(h);
}
static void Tell(const wstring& p, const wstring& e, bool out) { auto* z = new Zipped{p, e, out}; if (!PostMessageW(g_wnd, M_ZIPPED, 0, (LPARAM)z)) delete z; }

static wstring MakeZip(const std::vector<wstring>& p, const wstring& to) {
    static const std::set<wstring> packed{L".zip", L".7z", L".rar", L".gz", L".xz", L".jpg", L".jpeg", L".png", L".webp", L".heic", L".mp4", L".mkv", L".mov", L".webm", L".mp3", L".m4a", L".ogg", L".opus", L".flac"};
    std::vector<Item> all; for (auto& x : p) Gather(x, U8(Leaf(x)), all); uint64_t total = 0; for (auto& i : all) total += i.size + 1000;
    if (all.empty()) return L"These files don't exist anymore.";
    File f(to, true); if (!f.ok()) return L"Windows doesn't let Shelf save a ZIP file here.";
    mz_zip_archive z{}; z.m_pWrite = File::Write; z.m_pIO_opaque = &f;
    if (!mz_zip_writer_init_v2(&z, 0, total > 3500000000ull || all.size() > 60000 ? MZ_ZIP_FLAG_WRITE_ZIP64 : 0)) return L"Shelf couldn't make the ZIP file.";
    wstring err;
    for (auto& i : all) {
        bool ok;
        if (i.dir) ok = mz_zip_writer_add_mem_ex_v2(&z, i.name.c_str(), nullptr, 0, nullptr, 0, 0, 0, 0, &i.time, nullptr, 0, nullptr, 0);
        else { File in(i.path, false); if (!in.ok()) { err = L"\x201C" + Leaf(i.path) + L"\x201D can't be read. Another app may be using it."; break; }
            ok = mz_zip_writer_add_read_buf_callback(&z, i.name.c_str(), File::Read, &in, i.size, &i.time, nullptr, 0, packed.count(Ext(i.path)) ? 0 : 6, nullptr, 0, nullptr, 0); if (in.bad) { err = L"\x201C" + Leaf(i.path) + L"\x201D can't be read. Another app may be using it."; break; } }
        if (!ok) { err = f.bad ? L"The ZIP file couldn't be saved. The drive may be full." : L"Shelf couldn't add \x201C" + Leaf(i.path) + L"\x201D to the ZIP file."; break; }
    }
    if (err.empty() && !mz_zip_writer_finalize_archive(&z)) err = L"The ZIP file couldn't be saved. The drive may be full.";
    mz_zip_writer_end(&z); return err;
}
void ZipAsync(const std::vector<wstring>& p) {
    std::thread([p] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        wstring dir = Parent(p[0]), stem = p.size() == 1 ? Leaf(p[0]) : Leaf(dir); if (p.size() == 1 && !IsDir(p[0])) stem = stem.substr(0, stem.size() - Ext(stem).size()); if (dir.size() <= 3 && p.size() > 1) stem = L"Archive";
        wstring to = FreeName(dir, stem, L".zip"), e = MakeZip(p, to); if (!e.empty()) DeleteFileW(LongPath(to).c_str());
        Tell(to, e, false);
    }).detach();
}

// A name from a ZIP can be anything: keep it inside the folder, and keep it a name Windows accepts.
static wstring Safe(const wstring& n) {
    wstring out; size_t i = 0;
    while (i <= n.size()) {
        size_t e = n.find_first_of(L"\\/", i); if (e == n.npos) e = n.size(); wstring s = n.substr(i, e - i); i = e + 1;
        for (auto& c : s) if (c < 32 || wcschr(L"<>:\"|?*", c)) c = L'_';
        while (!s.empty() && (s.back() == L'.' || s.back() == L' ')) s.pop_back();
        if (s.empty()) continue;       // also drops . and ..
        wstring b = s.substr(0, s.find(L'.')); CharUpperBuffW(b.data(), (DWORD)b.size()); static const std::set<wstring> dev{L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"};
        if (dev.count(b) || (b.size() == 4 && (b.starts_with(L"COM") || b.starts_with(L"LPT")) && iswdigit(b[3]))) s = L"_" + s;
        out += (out.empty() ? L"" : L"\\") + s;
    }
    return out;
}
static void MakeDirs(const wstring& root, const wstring& rel) { for (size_t i = rel.find(L'\\'); ; i = rel.find(L'\\', i + 1)) { CreateDirectoryW(LongPath(Join(root, rel.substr(0, i))).c_str(), nullptr); if (i == rel.npos) return; } }
static std::string Zone(const wstring& p) { File m(p + L":Zone.Identifier", false); char b[1024]; return m.ok() ? std::string(b, File::Read(&m, 0, b, sizeof b)) : ""; }       // a file from the internet stays marked as one
static void Mark(const wstring& p, const std::string& zone) { File m(p + L":Zone.Identifier", true); if (m.ok()) File::Write(&m, 0, zone.data(), zone.size()); }
static void MarkAll(const wstring& dir, const std::string& zone, int deep = 0) {
    WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW(LongPath(Join(dir, L"*")).c_str(), &d); if (h == INVALID_HANDLE_VALUE) return;
    do { wstring n = d.cFileName; if (n == L"." || n == L".." || d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (deep < 200) MarkAll(Join(dir, n), zone, deep + 1); } else Mark(Join(dir, n), zone); } while (FindNextFileW(h, &d)); FindClose(h);
}
static bool OpenZip(const wstring& p, const wstring& to, wstring& err) {       // false: not a kind of ZIP this reads
    File f(p, false); LARGE_INTEGER sz; if (!f.ok() || !GetFileSizeEx(f.h, &sz)) { err = L"This file can't be read. Another app may be using it."; return true; }
    mz_zip_archive z{}; z.m_pRead = File::Read; z.m_pIO_opaque = &f; if (!mz_zip_reader_init(&z, sz.QuadPart, 0)) return false;
    std::shared_ptr<void> end(nullptr, [&](void*) { mz_zip_reader_end(&z); }); mz_uint n = mz_zip_reader_get_num_files(&z); int bad = 0;
    auto st = std::make_unique<mz_zip_archive_file_stat>();
    for (mz_uint i = 0; i < n; i++) { if (!mz_zip_reader_file_stat(&z, i, st.get())) return false; if (st->m_is_encrypted) { err = L"This ZIP file has a password. Shelf can't open those yet."; return true; } if (!st->m_is_supported) return false; }
    std::string zone = Zone(p);
    for (mz_uint i = 0; i < n; i++) {
        mz_zip_reader_file_stat(&z, i, st.get()); std::string raw(mz_zip_reader_get_filename(&z, i, nullptr, 0), 0); mz_zip_reader_get_filename(&z, i, raw.data(), (mz_uint)raw.size()); while (!raw.empty() && !raw.back()) raw.pop_back();
        wstring rel = Safe(NameIn(raw, st->m_bit_flag & 0x800)); if (rel.empty()) continue;
        if (st->m_is_directory) { MakeDirs(to, rel); continue; }
        if (auto k = rel.find_last_of(L'\\'); k != rel.npos) MakeDirs(to, rel.substr(0, k));
        wstring path = Join(to, rel); File o(path, true); if (!o.ok()) { bad++; continue; }
        bool ok = mz_zip_reader_extract_to_callback(&z, i, File::Write, &o, 0); bool full = o.bad;
        if (ok && st->m_time > 0) { uint64_t t = uint64_t(st->m_time) * 10000000 + 116444736000000000ull; FILETIME ft{DWORD(t), DWORD(t >> 32)}; SetFileTime(o.h, nullptr, nullptr, &ft); }
        o.Close(); if (!ok) { DeleteFileW(LongPath(path).c_str()); bad++; if (full) { err = L"The files couldn't be saved. The drive may be full."; return true; } continue; }
        if (!zone.empty()) Mark(path, zone);
    }
    if (bad) err = L"Some files in the archive are damaged and couldn't be unpacked."; return true;
}
static wstring Unwrap(const wstring& to, const wstring& dir) {       // an archive that holds just one folder: no folder in a folder
    WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW(LongPath(Join(to, L"*")).c_str(), &d); if (h == INVALID_HANDLE_VALUE) return to; wstring only; int n = 0;
    do if (wcscmp(d.cFileName, L".") && wcscmp(d.cFileName, L"..")) { n++; if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) only = d.cFileName; } while (n < 2 && FindNextFileW(h, &d)); FindClose(h);
    if (n != 1 || only.empty()) return to; wstring mid = FreeName(dir, only + L" ~", L""); if (!MoveFileW(LongPath(Join(to, only)).c_str(), LongPath(mid).c_str())) return to;
    if (!RemoveDirectoryW(LongPath(to).c_str())) { MoveFileW(LongPath(mid).c_str(), LongPath(Join(to, only)).c_str()); return to; }
    wstring last = FreeName(dir, only, L""); return MoveFileW(LongPath(mid).c_str(), LongPath(last).c_str()) ? last : mid;
}
wstring ZipList(const wstring& p, wstring& extra) {
    File f(p, false); LARGE_INTEGER sz; mz_zip_archive z{}; if (!f.ok() || !GetFileSizeEx(f.h, &sz)) return L""; z.m_pRead = File::Read; z.m_pIO_opaque = &f; if (!mz_zip_reader_init(&z, sz.QuadPart, 0)) return L"";
    std::shared_ptr<void> end(nullptr, [&](void*) { mz_zip_reader_end(&z); }); auto st = std::make_unique<mz_zip_archive_file_stat>(); mz_uint n = mz_zip_reader_get_num_files(&z); int files = 0; uint64_t all = 0; wstring s;
    for (mz_uint i = 0; i < n; i++) {
        if (!mz_zip_reader_file_stat(&z, i, st.get())) break; if (!st->m_is_directory) files++, all += st->m_uncomp_size; if (i >= 1000) continue; std::string raw(st->m_filename); wstring name = NameIn(raw, st->m_bit_flag & 0x800);
        for (auto& c : name) if (c < 32) c = L'_'; s += name; if (!st->m_is_directory) s += L"    " + Bytes((double)st->m_uncomp_size); if (st->m_is_encrypted) s += L"    (password)"; s += L"\n";
    }
    if (n > 1000) s += F(L"and %u more\n", n - 1000); extra = (files == 1 ? wstring(L"1 file") : F(L"%d files", files)) + L", " + Bytes((double)all) + L" unpacked"; return s;
}
void UnzipAsync(const wstring& p) {
    std::thread([p] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        wstring dir = Parent(p), n = Leaf(p), stem = n.substr(0, n.size() - Ext(n).size()); if (Ext(stem) == L".tar") stem = stem.substr(0, stem.size() - 4); wstring to = FreeName(dir, stem, L"");
        if (!CreateDirectoryW(LongPath(to).c_str(), nullptr)) { Tell(to, L"Shelf can't make a folder here.", true); return; }
        wstring e; bool done = Ext(n) == L".zip" && OpenZip(p, to, e);
        if (!done) { if (RunTar(p, to)) e = L"Some files in the archive couldn't be unpacked."; if (auto zone = Zone(p); !zone.empty()) MarkAll(to, zone); }
        if (RemoveDirectoryW(LongPath(to).c_str()) && (e.empty() || !done)) e = L"Windows couldn't open this archive. It may be damaged, empty or have a password.";      // only succeeds when nothing came out
        else if (e.empty()) to = Unwrap(to, dir);
        Tell(to, e, true);
    }).detach();
}
