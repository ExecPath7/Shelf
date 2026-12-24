// Updates, the same file in Shelf and Pulse.
//  1. Once a day (if you said yes) this asks github.com for the address of the newest release. That's one plain request and nothing about you is in it.
//  2. A newer one is downloaded from the same project over HTTPS, into memory.
//  3. The ZIP holds the program and a small signature. The key that makes signatures isn't on GitHub, so even somebody who gets into the
//     GitHub account can't hand out a program that this accepts. The name and the version are signed too: no other program, no older version.
//  4. Only then the file is swapped: the running one steps aside, the new one takes its name, and the old one is deleted at the next start.
#include "ui.h"
#include "update.h"
#include "miniz/miniz.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <ctime>
#include <memory>
#include <mutex>
#include <thread>
using std::wstring;
#ifdef UPTEST
static const wchar_t* SITE = L"http://127.0.0.1:8099/";
static const char* KEY64 = UPTEST;
#else
static const wchar_t* SITE = L"https://github.com/";
static const char* KEY64 = "46ea37c87ea30196cf20cd946f9329f92e0c3e52283e4a89ddf36f9e6bbac697b4d65e79f83e4fc1c90fd5e5da593a9079fcf3121c00075eda53079b28bb32cb";       // the public half: it can only check signatures, not make them
#endif
static const wchar_t* STATE = L"Software\\" APP L"\\Updates"; constexpr size_t MOST = 48 << 20;
UpNews g_up{UP_IDLE}; static std::mutex g_swap;

uint64_t UpdateNumber(const wstring& v) {
    uint64_t n[3]{}; int k = 0, digits = 0; for (wchar_t c : v) { if (c >= L'0' && c <= L'9') { if (++digits > 4) return 0; n[k] = n[k] * 10 + (c - L'0'); } else if (c == L'.' && digits && k < 2) k++, digits = 0; else return 0; }
    return digits && k ? n[0] << 32 | n[1] << 16 | n[2] : 0;
}
static wstring Program() { wchar_t me[2048]; DWORD n = GetModuleFileNameW(nullptr, me, 2048); return n && n < 2048 ? me : L""; }
static uint64_t OnDisk() {       // another window may have put the new version here already
    wstring p = Program(); DWORD h, n = GetFileVersionInfoSizeW(p.c_str(), &h); std::vector<BYTE> b(n); VS_FIXEDFILEINFO* f; UINT k;
    return n && GetFileVersionInfoW(p.c_str(), 0, n, b.data()) && VerQueryValueW(b.data(), L"\\", (void**)&f, &k) && k >= sizeof *f ? uint64_t(HIWORD(f->dwFileVersionMS)) << 32 | uint64_t(LOWORD(f->dwFileVersionMS)) << 16 | HIWORD(f->dwFileVersionLS) : 0;
}
static wstring Name(uint64_t v) { wstring s = std::to_wstring(v >> 32) + L"." + std::to_wstring(v >> 16 & 0xFFFF); return v & 0xFFFF ? s + L"." + std::to_wstring(v & 0xFFFF) : s; }

// ---------- the web ----------
struct Web { HINTERNET h; Web(HINTERNET x = nullptr) : h(x) {} ~Web() { if (h) WinHttpCloseHandle(h); } Web(const Web&) = delete; operator HINTERNET() const { return h; } };
int UpdateFetch(const wstring& url, bool follow, size_t most, std::vector<BYTE>* body, wstring* to) {      // the HTTP status, 0 when there was no complete answer
    URL_COMPONENTS u{sizeof u}; wchar_t host[256], path[2048]; u.lpszHostName = host; u.dwHostNameLength = 256; u.lpszUrlPath = path; u.dwUrlPathLength = 2048; if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return 0;
#ifndef UPTEST
    if (u.nScheme != INTERNET_SCHEME_HTTPS) return 0;
#endif
    Web s(WinHttpOpen(APP L"/" VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)); if (!s) return 0; WinHttpSetTimeouts(s, 10000, 10000, 20000, 20000); DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x2000; if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) { tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2; WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls); }
    Web c(WinHttpConnect(s, host, u.nPort, 0)); if (!c) return 0; Web r(WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)); if (!r) return 0;
    DWORD off = WINHTTP_DISABLE_COOKIES | (follow ? 0 : WINHTTP_DISABLE_REDIRECTS), never = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH; if (!WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off)) return 0; WinHttpSetOption(r, WINHTTP_OPTION_AUTOLOGON_POLICY, &never, sizeof never);      // never signs in anywhere with your Windows account
    if (!WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(r, nullptr)) return 0;
    DWORD code = 0, n = sizeof code; if (!WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr)) return 0;
    if (to) { wchar_t l[2048]; n = sizeof l; if (WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, nullptr, l, &n, nullptr)) to->assign(l, n / 2); }
    if (body) { body->clear(); DWORD want = 0; n = sizeof want; bool known = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &want, &n, nullptr); if (known && want > most) return 0; ULONGLONG end = GetTickCount64() + 600000;
        for (;;) { BYTE b[32768]; DWORD got = 0; if (GetTickCount64() > end || !WinHttpReadData(r, b, sizeof b, &got)) return 0; if (!got) break; if (body->size() + got > most) return 0; body->insert(body->end(), b, b + got); } if (known && body->size() != want) return 0; }
    return (int)code;
}
static bool Newest(wstring& base, wstring& tag, bool& none) {       // the address of "the newest release" leads to its version; if the project gets a new name, GitHub leads there first
    wstring url = SITE + wstring(L"ExecPath7/" APP L"/releases/latest"); none = false;
    for (int hop = 0; hop < 4; hop++) {
        wstring to; int code = UpdateFetch(url, false, 0, nullptr, &to); if (code < 300 || code > 399 || !to.starts_with(SITE)) return false;
        if (auto i = to.find(L"/releases/tag/"); i != to.npos) { base = to.substr(0, i); tag = to.substr(i + 14); return UpdateNumber(tag.starts_with(L"v") ? tag.substr(1) : tag) != 0; }
        if (to.ends_with(L"/releases")) { none = true; return true; } if (!to.ends_with(L"/releases/latest")) return false; url = to;
    }
    return false;
}

// ---------- what came ----------
bool UpdateOpen(const std::vector<BYTE>& zip, std::vector<BYTE>& exe, std::string& note) {
    mz_zip_archive z{}; if (!mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0)) return false; exe.clear(); note.clear(); bool ok = true; std::string want, sig; for (const wchar_t* c = APP; *c; c++) want += (char)*c; sig = want + ".sig"; want += ".exe";
    for (mz_uint i = 0, n = std::min<mz_uint>(mz_zip_reader_get_num_files(&z), 200); ok && i < n; i++) {
        mz_zip_archive_file_stat st; if (!mz_zip_reader_file_stat(&z, i, &st)) { ok = false; break; } std::string f = st.m_filename; f = f.substr(f.find_last_of("/\\") + 1); bool e = f == want, s = f == sig; if (!e && !s) continue;
        if (st.m_uncomp_size > (e ? MOST : 4096) || (e ? !exe.empty() : !note.empty())) { ok = false; break; } std::vector<BYTE> b((size_t)st.m_uncomp_size); if (b.empty() || !mz_zip_reader_extract_to_mem(&z, i, b.data(), b.size(), 0)) { ok = false; break; } if (e) exe = std::move(b); else note.assign(b.begin(), b.end());
    }
    mz_zip_reader_end(&z); return ok && !exe.empty() && !note.empty();
}
static bool Sha256(const void* p, size_t n, BYTE out[32]) { BCRYPT_ALG_HANDLE a = nullptr; if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) return false; BCRYPT_HASH_HANDLE h = nullptr; bool ok = !BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) && !BCryptHashData(h, (PUCHAR)p, (ULONG)n, 0) && !BCryptFinishHash(h, out, 32, 0); if (h) BCryptDestroyHash(h); BCryptCloseAlgorithmProvider(a, 0); return ok; }
static bool Unhex(const std::string& s, BYTE* out, size_t n) { if (s.size() != n * 2) return false; for (size_t i = 0; i < s.size(); i++) { char c = s[i]; int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (v < 0) return false; out[i / 2] = BYTE(i % 2 ? out[i / 2] | v : v << 4); } return true; }
// The note has three lines: the program's name, its version, and the signature. What is signed: name, version and the fingerprint (SHA-256) of the file.
bool UpdateGenuine(const BYTE* key, const std::string& note, const std::vector<BYTE>& exe, wstring& version) {
    std::vector<std::string> l(1); for (char c : note) { if (c == '\r') continue; if (c == '\n') l.emplace_back(); else l.back() += c; } if (l.size() < 3) return false;
    std::string name; for (const wchar_t* c = APP; *c; c++) name += (char)*c; wstring v(l[1].begin(), l[1].end()); BYTE sig[64], hash[32], sum[32]; if (l[0] != name || !UpdateNumber(v) || !Unhex(l[2], sig, 64) || !Sha256(exe.data(), exe.size(), hash)) return false;
    std::string text = l[0] + "\n" + l[1] + "\n"; for (BYTE b : hash) { text += "0123456789abcdef"[b >> 4]; text += "0123456789abcdef"[b & 15]; } text += "\n"; if (!Sha256(text.data(), text.size(), sum)) return false;
    struct { BCRYPT_ECCKEY_BLOB h; BYTE xy[64]; } blob{{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32}, {}}; memcpy(blob.xy, key, 64); BCRYPT_ALG_HANDLE a = nullptr; BCRYPT_KEY_HANDLE k = nullptr; if (BCryptOpenAlgorithmProvider(&a, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0)) return false;
    bool ok = !BCryptImportKeyPair(a, nullptr, BCRYPT_ECCPUBLIC_BLOB, &k, (PUCHAR)&blob, sizeof blob, 0) && !BCryptVerifySignature(k, nullptr, sum, 32, sig, 64, 0); if (k) BCryptDestroyKey(k); BCryptCloseAlgorithmProvider(a, 0); if (ok) version = v; return ok;
}
int UpdatePut(const wstring& me, const std::vector<BYTE>& exe) {
    std::lock_guard one(g_swap); if (me.empty()) return 2; wstring fresh = me + L".new", old; SetFileAttributesW(fresh.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(fresh.c_str());
    HANDLE f = CreateFileW(fresh.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr); if (f == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_ACCESS_DENIED ? 1 : 2;
    DWORD n = 0; bool ok = WriteFile(f, exe.data(), (DWORD)exe.size(), &n, nullptr) && n == exe.size() && FlushFileBuffers(f); CloseHandle(f); if (!ok) { DeleteFileW(fresh.c_str()); return 2; }
    for (int i = 1; i < 10 && old.empty(); i++) { wstring o = me + L".old" + (i > 1 ? std::to_wstring(i) : L""); if (GetFileAttributesW(o.c_str()) == INVALID_FILE_ATTRIBUTES || DeleteFileW(o.c_str())) old = o; }
    if (old.empty() || !MoveFileExW(me.c_str(), old.c_str(), 0)) { DWORD e = GetLastError(); DeleteFileW(fresh.c_str()); return e == ERROR_ACCESS_DENIED ? 1 : 2; }       // a running program can't be overwritten, but it can be renamed
    if (!MoveFileExW(fresh.c_str(), me.c_str(), MOVEFILE_WRITE_THROUGH)) { MoveFileExW(old.c_str(), me.c_str(), 0); DeleteFileW(fresh.c_str()); return 2; } return 0;
}
void UpdateFinish() { g_swap.lock(); }
void UpdateSweep() { wstring me = Program(); if (me.empty()) return; DeleteFileW((me + L".new").c_str()); for (int i = 1; i < 10; i++) DeleteFileW((me + L".old" + (i > 1 ? std::to_wstring(i) : L"")).c_str()); }

// ---------- one go ----------
static UpNews Go(bool install, bool elevated, void (*loading)(const wstring&)) {
    uint64_t mine = UpdateNumber(VERSION); if (uint64_t d = OnDisk(); !elevated && d > mine) return {UP_READY, Name(d)};
    wstring base, tag; bool none; if (!Newest(base, tag, none)) return {UP_FAILED, L"", L"GitHub didn't answer. Are you online?"}; DWORD now = DWORD(time(nullptr) / 3600); RegSetKeyValueW(HKEY_CURRENT_USER, STATE, L"Checked", REG_DWORD, &now, 4); if (none) return {UP_NEWEST};
    wstring v = tag.starts_with(L"v") ? tag.substr(1) : tag; if (UpdateNumber(v) <= mine) return {UP_NEWEST}; if (!install) return {UP_FOUND, v}; if (loading) loading(v);
    std::vector<BYTE> zip, exe, key(64); std::string note; wstring signedAs; if (UpdateFetch(base + L"/releases/download/" + tag + L"/" APP L".zip", true, MOST, &zip, nullptr) != 200) return {UP_FAILED, v, L"The download didn't finish. It's tried again later."};
    if (!Unhex(KEY64, key.data(), 64) || !UpdateOpen(zip, exe, note) || !UpdateGenuine(key.data(), note, exe, signedAs) || UpdateNumber(signedAs) != UpdateNumber(v)) return {UP_FAILED, v, L"That download isn't signed by the maker of " APP L", so it was thrown away."};
    int r = UpdatePut(Program(), exe); return r == 0 ? UpNews{UP_READY, v} : r == 1 ? UpNews{UP_LOCKED, v} : UpNews{UP_FAILED, v, L"The new version couldn't be saved. Is the drive full?"};
}
int UpdateElevated() { return Go(true, true, nullptr).step == UP_READY ? 0 : 1; }
static void Tell(UpNews n, bool asked) { n.asked = asked; auto* p = new UpNews(std::move(n)); if (!PostMessageW(g_wnd, M_UPDATE, 0, (LPARAM)p)) delete p; }
static bool g_askedNow;
void CheckForUpdate(bool install, bool asked) {
    static std::mutex busy; g_askedNow = asked; if (asked) { g_up = {UP_LOOKING}; Redraw(); }
    std::thread([=] {
        std::unique_lock one(busy, std::try_to_lock); if (!one) return; SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        HANDLE m = CreateMutexW(nullptr, FALSE, L"Local\\" APP L"Update"); DWORD w = m ? WaitForSingleObject(m, asked ? 60000 : 0) : WAIT_FAILED; if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) { UpNews n = Go(install, false, [](const wstring& v) { if (g_askedNow) Tell({UP_LOADING, v}, true); }); ReleaseMutex(m); Tell(std::move(n), asked); } else if (asked) Tell({UP_IDLE}, true); if (m) CloseHandle(m);
    }).detach();
}
static void AsAdmin(const wstring& v) {
    g_up = {UP_LOADING, v}; Redraw(); std::thread([v] {
        wstring me = Program(); SHELLEXECUTEINFOW e{sizeof e}; e.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC; e.hwnd = g_wnd; e.lpVerb = L"runas"; e.lpFile = me.c_str(); e.lpParameters = L"--update"; e.nShow = SW_HIDE; DWORD c = 1;
        if (!ShellExecuteExW(&e) || !e.hProcess) { Tell({UP_LOCKED, v}, true); return; } WaitForSingleObject(e.hProcess, 900000); GetExitCodeProcess(e.hProcess, &c); CloseHandle(e.hProcess); Tell(c ? UpNews{UP_FAILED, v, L"The update didn't work. You can try again."} : UpNews{UP_READY, v}, true);
    }).detach();
}

// ---------- what you see of it ----------
void UpdateArrived(LPARAM l) {
    std::unique_ptr<UpNews> n((UpNews*)l); n->asked |= g_up.step == UP_LOOKING || g_up.step == UP_LOADING; if (!n->asked && (n->step == UP_FAILED || n->step == UP_NEWEST)) return; bool same = g_up.step == n->step && g_up.version == n->version; g_up = *n; Redraw(); if (n->step == UP_READY && !n->asked && UpdateHidden()) { UpdateRestart(); return; }
    if (n->step == UP_READY) Toast(APP L" " + n->version + L" is installed. It opens the next time.", false, L"Restart now", UpdateRestart); else if (n->step == UP_FAILED) Toast(n->text, true); else if (n->step == UP_NEWEST) Toast(L"You have the newest version."); else if ((n->step == UP_FOUND || n->step == UP_LOCKED) && !same) Toast(APP L" " + n->version + L" is out.", false, L"Update", UpdatePress);
}
void UpdateTimer() {
    SetTimer(g_wnd, 14, 3600000, nullptr); UpdateSweep(); P.update = PrefNow(L"Update", P.update); if (P.update > 2) { if (UpdateMoment()) UpdateAsk(); else SetTimer(g_wnd, 14, 30000, nullptr); return; }
    if (!P.update || g_up.step == UP_READY || g_up.step == UP_LOOKING || g_up.step == UP_LOADING) return; DWORD at = 0, s = 4, now = DWORD(time(nullptr) / 3600); RegGetValueW(HKEY_CURRENT_USER, STATE, L"Checked", RRF_RT_REG_DWORD, nullptr, &at, &s); if (now >= at && now - at < 23) return; CheckForUpdate(P.update == 2, false);
}
void UpdateGreet() {
    wchar_t b[40] = L""; DWORD s = sizeof b; RegGetValueW(HKEY_CURRENT_USER, STATE, L"Ran", RRF_RT_REG_SZ, nullptr, b, &s); if (!wcscmp(b, VERSION)) return; RegSetKeyValueW(HKEY_CURRENT_USER, STATE, L"Ran", REG_SZ, VERSION, sizeof VERSION);
    if (UpdateNumber(b) && UpdateNumber(b) < UpdateNumber(VERSION)) Toast(L"Updated to " APP L" " VERSION L".", false, L"What's new", [] { ShellExecuteW(g_wnd, L"open", (SITE + wstring(L"ExecPath7/" APP L"/releases/tag/v" VERSION)).c_str(), nullptr, nullptr, SW_SHOWNORMAL); });
}
wstring UpdateLine() {
    switch (g_up.step) { case UP_LOOKING: return L"Asking GitHub\x2026"; case UP_LOADING: return L"Getting " APP L" " + g_up.version + L"\x2026"; case UP_NEWEST: return L"This is the newest version."; case UP_FOUND: return APP L" " + g_up.version + L" is out."; case UP_READY: return APP L" " + g_up.version + L" is installed. It opens the next time."; case UP_LOCKED: return APP L" " + g_up.version + L" is out. Windows asks for administrator rights, because of the folder " APP L" is in."; case UP_FAILED: return g_up.text; }
    return P.update == 2 ? L"Looks for a new version once a day." : P.update == 1 ? L"Looks once a day and tells you." : L"";
}
const wchar_t* UpdateButton() { switch (g_up.step) { case UP_LOOKING: case UP_LOADING: return L"One moment\x2026"; case UP_FOUND: case UP_LOCKED: return L"Update"; case UP_READY: return L"Restart now"; } return L"Check now"; }
void UpdatePress() { switch (g_up.step) { case UP_LOOKING: case UP_LOADING: return; case UP_FOUND: CheckForUpdate(true, true); return; case UP_LOCKED: AsAdmin(g_up.version); return; case UP_READY: UpdateRestart(); return; } CheckForUpdate(P.update == 2, true); }
