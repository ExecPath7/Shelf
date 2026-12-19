// Files with exactly the same content: first by size, then by their beginning, then by a SHA-256 of everything.
#include "app.h"
#include <bcrypt.h>
#include <atomic>
#include <deque>
#include <map>
#include <set>
#include <thread>
#include <unordered_map>

static std::atomic<unsigned> g_run{0};
static wstring Long(const wstring& p) { return p.size() < 240 || p.starts_with(L"\\\\?\\") ? p : p.starts_with(L"\\\\") ? L"\\\\?\\UNC" + p.substr(1) : L"\\\\?\\" + p; }
// The hash of a file, or of its first `most` bytes. Empty when it can't be read. `id` tells two names of one file (hard links) apart from two copies.
std::string HashFile(const wstring& path, uint64_t most, const std::function<bool()>& stop, uint64_t* id) {
    static BCRYPT_ALG_HANDLE alg = [] { BCRYPT_ALG_HANDLE a = nullptr; BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0); return a; }();
    HANDLE h = CreateFileW(Long(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr); if (h == INVALID_HANDLE_VALUE) return "";
    if (id) { BY_HANDLE_FILE_INFORMATION i{}; *id = GetFileInformationByHandle(h, &i) ? (uint64_t(i.nFileIndexHigh) << 32 | i.nFileIndexLow) ^ uint64_t(i.dwVolumeSerialNumber) << 20 : 0; }
    BCRYPT_HASH_HANDLE x = nullptr; std::string out; if (!alg || BCryptCreateHash(alg, &x, nullptr, 0, nullptr, 0, 0)) { CloseHandle(h); return ""; }
    std::vector<BYTE> b(size_t(std::min<uint64_t>(most, 1 << 20))); uint64_t left = most; bool ok = true;
    while (left) { DWORD n = 0; if (!ReadFile(h, b.data(), (DWORD)std::min<uint64_t>(left, b.size()), &n, nullptr)) { ok = false; break; } if (!n) break; BCryptHashData(x, b.data(), n, 0); left -= n; if (stop && stop()) { ok = false; break; } }
    if (ok) { out.resize(32); BCryptFinishHash(x, (PUCHAR)out.data(), 32, 0); }
    BCryptDestroyHash(x); CloseHandle(h); return out;
}
wstring Hex(const std::string& s) { wstring o; for (unsigned char c : s) o += F(L"%02x", c); return o; }
void HashAsync(const wstring& path) {
    std::thread([path] { auto s = HashFile(path); auto* t = new wstring(s.empty() ? L"" : Hex(s)); if (!PostMessageW(g_wnd, M_HASHED, 0, (LPARAM)t)) delete t; }).detach();
}
void StopDups() { g_run++; }
void DupsAsync(const wstring& root, unsigned gen) {
    unsigned me = ++g_run;
    std::thread([=] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); auto stop = [me] { return g_run != me; };
        auto tell = [&](std::vector<Ent>&& v, uint64_t looked, int step, bool done) { auto* f = new DupFound{gen, std::move(v), looked, step, done}; if (!PostMessageW(g_wnd, M_DUPS, 0, (LPARAM)f)) delete f; };
        std::unordered_map<uint64_t, std::vector<Ent>> by; std::deque<wstring> todo{root}; uint64_t looked = 0; ULONGLONG last = GetTickCount64();
        while (!todo.empty() && !stop()) {
            wstring dir = std::move(todo.front()); todo.pop_front(); WIN32_FIND_DATAW d;
            HANDLE h = FindFirstFileExW(Long(Join(dir, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH); if (h == INVALID_HANDLE_VALUE) continue;
            do {
                wstring n = d.cFileName; if (n == L"." || n == L"..") continue; if (d.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_SYSTEM | 0x400000)) continue;      // links, files that only live in the cloud, and Windows' own
                if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { todo.push_back(Join(dir, n)); continue; }
                Ent e; e.name = n; e.dir = dir; e.attr = d.dwFileAttributes; e.size = uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow; e.time = uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime;
                looked++; if (e.size) by[e.size].push_back(std::move(e));
            } while (FindNextFileW(h, &d) && !stop());
            FindClose(h); if (GetTickCount64() - last > 200) { last = GetTickCount64(); tell({}, looked, 0, false); }
        }
        std::vector<std::vector<Ent>> groups; uint64_t todoN = 0, doneN = 0; for (auto& [s, v] : by) if (v.size() > 1) todoN += v.size();
        for (auto& [s, v] : by) {
            if (v.size() < 2 || stop()) continue;
            std::map<std::string, std::vector<Ent>> head; std::set<uint64_t> ids;
            for (auto& e : v) { uint64_t id = 0; auto k = HashFile(e.path(), 65536, stop, &id); doneN++; if (!k.empty() && (!id || ids.insert(id).second)) head[k].push_back(std::move(e)); if (GetTickCount64() - last > 200) { last = GetTickCount64(); tell({}, todoN ? doneN * 100 / todoN : 100, 1, false); } }
            for (auto& [k, g] : head) {
                if (g.size() < 2) continue; if (s <= 65536) { groups.push_back(std::move(g)); continue; }
                std::map<std::string, std::vector<Ent>> full; for (auto& e : g) { if (stop()) break; auto f = HashFile(e.path(), ~0ull, stop); if (!f.empty()) full[f].push_back(std::move(e)); }
                for (auto& [x, y] : full) if (y.size() > 1) groups.push_back(std::move(y));
            }
        }
        if (stop()) return;
        std::sort(groups.begin(), groups.end(), [](auto& a, auto& b) { auto x = a[0].size * (a.size() - 1), y = b[0].size * (b.size() - 1); return x != y ? x > y : a[0].path() < b[0].path(); });      // the most space to win first
        std::vector<Ent> out; unsigned n = 0; for (auto& g : groups) { n++; std::sort(g.begin(), g.end(), [](auto& a, auto& b) { return a.time != b.time ? a.time < b.time : a.path() < b.path(); }); for (auto& e : g) { e.group = n; out.push_back(std::move(e)); } if (out.size() > 20000) break; }
        tell(std::move(out), looked, 2, true);
    }).detach();
}
