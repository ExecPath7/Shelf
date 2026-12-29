#pragma once
#include "ui.h"
#include <shlobj.h>
#include <atomic>
#include <mutex>

constexpr uint64_t UNKNOWN = ~0ull;
struct Ent {
    wstring name, dir;                  // dir has no trailing backslash, except for a drive root
    uint64_t size = 0, time = 0; DWORD attr = 0; unsigned group = 0;      // group: which set of copies it belongs to, in the duplicate finder
    bool folder() const { return attr & FILE_ATTRIBUTE_DIRECTORY; }
    wstring real;                       // its shell name, when it isn't a plain file (phones, the Recycle Bin, inside archives)
    uint64_t made = 0;
    wstring path() const;
};
enum { M_LISTED = WM_APP + 1, M_FOUND, M_PIXELS, M_OPDONE, M_SHELL, M_PENDING, M_DETAIL, M_DRIVES, M_OPEN, M_ZIPPED, M_DUPS, M_HASHED, M_MEDIA, M_TREE, M_PROGRESS, M_LINKS, M_NOSHARE, M_CALL };
inline bool InBin(const wstring& p) { return p.size() > 15 && p[1] == L':' && !_wcsnicmp(p.c_str() + 2, L"\\$Recycle.Bin\\", 14); }       // the hidden file behind something in the Recycle Bin
wstring BinOrigin(const wstring& real);      // where it was, with its real name
void BinForget(const wstring& real);          // it was moved out: take its note away too
struct Zipped { wstring path, error; bool out; };

// ---------- paths ----------
wstring Join(const wstring& dir, const wstring& name);
wstring Parent(const wstring& p);       // "" above a drive or share
wstring Leaf(const wstring& p);
wstring Ext(const wstring& name);       // lower case with the dot, "" for none
bool IsDir(const wstring& p);
wstring RealProgram(const wstring& name);
inline const wchar_t* CLASSES = L"Software\\Classes";
bool InExplorer(const wstring& base = CLASSES), IsDefault(const wstring& base = CLASSES);
void SetInExplorer(bool on, const wstring& base = CLASSES), SetDefault(bool on, const wstring& base = CLASSES), MendExplorer(const wstring& base = CLASSES);
bool Exists(const wstring& p);
wstring Known(REFKNOWNFOLDERID id);
wstring Nice(const wstring& p);         // "Local Disk (C:)" for drives, the folder name for the rest
wstring TypeName(const Ent& e);
wstring When(uint64_t t, bool full = false);
void SortEnts(std::vector<Ent>& v, int by, bool desc, bool folders = true);     // 0 name, 1 modified, 2 type, 3 size, 4 created

// ---------- reading folders ----------
struct Listed { unsigned gen; wstring path, error; std::vector<Ent> items; bool more = false; };
void ListAsync(const wstring& path, unsigned gen, bool hidden, int sort, bool desc);
struct Found { unsigned gen; std::vector<Ent> items; uint64_t total; bool done; };
void ScanAsync(std::vector<wstring> roots, const wstring& text, const wstring& exts, unsigned gen);   // plain search, when Everything isn't there
struct DupFound { unsigned gen; std::vector<Ent> items; uint64_t n; int step; bool done; };      // step 0: n files seen so far, 1: n percent compared, 2: finished
void DupsAsync(const wstring& root, unsigned gen);
void StopDups();
std::string HashFile(const wstring& path, uint64_t most = ~0ull, const std::function<bool()>& stop = {}, uint64_t* id = nullptr);
wstring Hex(const std::string& s);
void HashAsync(const wstring& path);

struct Drive { wstring root, name; uint64_t total = 0, free = 0; UINT type = 0; };
constexpr UINT GADGET = 99;             // a phone or a camera
void DrivesAsync();
struct Branch { wstring path; std::vector<wstring> kids; };
void BranchAsync(const wstring& path, bool hidden);       // the folders inside a folder, for the tree in the sidebar
void RecentLinksAsync();                // files you opened lately, from Windows, for when Everything isn't there

// ---------- places Windows' shell has to list ----------
inline const wchar_t *BIN = L"::{645FF040-5081-101B-9F08-00AA002F954E}", *NETWORK = L"::{F02C1A0D-BE21-4350-88B0-7367FC96EF3C}", *THISPC = L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}";
extern std::atomic<bool> g_listing[4096];
bool Special(const wstring& p), IsBin(const wstring& p); void KnowPlace(const wstring& p, const wstring& name, const wstring& above); bool PlaceName(const wstring& p, wstring& name, wstring& above);
void PlaceAsync(const wstring& path, unsigned gen, bool hidden, int sort, bool desc);
std::vector<Drive> Gadgets(); wstring ShellTarget(const wstring& s); bool ExplorerOpens(const wstring& ext);
bool RunVerb(const std::vector<wstring>& p, const wchar_t* verb, bool quiet = false); bool ShareFiles(const std::vector<wstring>& p); int BinVerb(const std::vector<wstring>& reals, const char* verb);
bool Shortcut(const wstring& to, const wstring& dir, wstring& made); void NetworkDrive(bool add); struct NewKind { wstring ext, name, from; std::vector<BYTE> data; }; std::vector<NewKind> NewKinds(); bool MakeNew(const NewKind& k, const wstring& dir, wstring& made); wstring FreeName(const wstring& dir, const wstring& stem, const wstring& ext);

// ---------- File Explorer windows other programs open ----------
bool HearSelection(const wstring& dir, void (*done)(const wstring&, const std::vector<wstring>&, bool)); void StopHearing(); int ShareRun(HWND over, const std::vector<wstring>& files); int CatchRun(); bool Catching(); void SetCatching(bool on); void MendCatching(); void LetExplorerThrough();
void NameDrives(const std::vector<Drive>& v);

// ---------- icons, thumbnails and previews ----------
std::shared_ptr<const Pixels> FileIcon(const Ent& e, bool big);         // null until it is ready
std::shared_ptr<const Pixels> Thumb(const Ent& e, int px);              // pictures, videos, PDFs...; null when there is none (yet)
bool HasThumb(const Ent& e);
std::shared_ptr<const Pixels> PdfPic(const Ent& e, int page, int px);       // one page; null until it's drawn, or when it isn't a PDF
std::shared_ptr<const Pixels> Peek(const Ent& folder);                  // the first picture inside a folder, if there is one
void PixelsArrived(LPARAM l);
void ForgetPictures();
struct Detail { wstring path, text, extra; };
void DetailAsync(const Ent& e);

// ---------- music and video ----------
struct MediaState { bool ready = false, failed = false, paused = false, video = false; double at = 0, length = 0; float volume = 1; };
bool MediaKind(const wstring& ext, bool& video);
void MediaPlay(const wstring& path); void MediaStop(); void MediaToggle(); void MediaSeek(double s); void MediaVolume(float v); void MediaPlace(D2D1_RECT_F r); MediaState MediaNow();

// ---------- changing files ----------
struct Op { enum Kind { Copy, Move, Delete, Rename, NewFolder, NewFile, Turn, Lock } kind; std::vector<wstring> src; wstring to, name; std::vector<wstring> names; bool forever = false, undo = false, redo = false; };
struct OpDone { Op op; bool ok, cancelled; std::vector<std::pair<wstring, wstring>> made; int count = 0; std::vector<wstring> shown; };     // made: from, to, only what Undo may take back; count: how many of the asked things went through; shown: what to select
void RunOp(Op op);
bool RunOpNow(Op& op, OpDone& r);       // the same, on this thread
int SelfTest(const wstring& report);
struct Locked { std::vector<wstring> changed; int refused = 0; wstring why; };      // changed: only the ones that were different before, so Undo leaves the rest alone
bool Lockable(const Ent& e);            // real files only: no folders, nothing in the Recycle Bin or inside a ZIP
inline bool ReadOnly(const Ent& e) { return e.attr & FILE_ATTRIBUTE_READONLY && Lockable(e); }
Locked SetReadOnly(const std::vector<wstring>& p, bool on);
int RestoreDeleted(const std::vector<wstring>& paths);
wstring ZipList(const wstring& p, wstring& extra);       // what's in a ZIP, as text
void ToClipboard(const std::vector<wstring>& p, bool cut);
bool ClipboardHasFiles();
bool FromClipboard(std::vector<wstring>& p, bool& cut);
void CopyText(const wstring& s);
wstring SaveClipboard(const wstring& dir);       // a copied picture or text becomes a file; "" when there is neither
void ZipAsync(const std::vector<wstring>& p);
void UnzipAsync(const wstring& p);
bool Archive(const wstring& name);

void ViewChanged();

// ---------- Windows' shell ----------
bool OpenPath(const wstring& p, const wstring& dir = L"", const wchar_t* verb = nullptr);
wstring LinkTarget(const wstring& p);
void NativeMenu(const std::vector<wstring>& p, const wstring& folder, POINT at, bool background);
bool NativeMenuMessage(UINT m, WPARAM w, LPARAM l, LRESULT& out);
void OpenWith(const wstring& p);
void Properties(const std::vector<wstring>& p);
void Watch(const wstring& path, const wstring& other = L"");
void DragOut(const std::vector<wstring>& p);
void InitDrop();
void EndDrop();
// asked by the drop code: the folder under the pointer ("" when there is none)
wstring DropFolderAt(POINT screen);
void DropHover(bool on);
void DropMade(const std::vector<wstring>& links);

// ---------- Everything (voidtools.com) ----------
enum EvState { EV_MISSING, EV_STOPPED, EV_LOADING, EV_READY };
EvState EvCheck();
bool EvStart();
bool EvHasFolderSizes();
enum EvKind { Q_SEARCH = 1, Q_SIZES, Q_RECENT, Q_JUMP };
bool EvQuery(EvKind kind, unsigned gen, const wstring& text, int sort, bool desc, DWORD max, DWORD offset = 0);
struct EvReply { EvKind kind; unsigned gen; DWORD total, offset; std::vector<Ent> items; };
bool EvMessage(const COPYDATASTRUCT* c, EvReply& out);       // true when it was an answer for us
wstring EvInside(const wstring& folder);     // the search text for "in this folder and below"
