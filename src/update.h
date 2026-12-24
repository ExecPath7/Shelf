// Updates. See update.cpp for how they work and what keeps them safe.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
constexpr UINT M_UPDATE = WM_APP + 70;
enum { UP_IDLE, UP_LOOKING, UP_LOADING, UP_NEWEST, UP_FOUND, UP_READY, UP_LOCKED, UP_FAILED };
struct UpNews { int step; std::wstring version, text; bool asked; };
extern UpNews g_up;

void CheckForUpdate(bool install, bool asked);      // in the background; the answer comes as M_UPDATE
void UpdateArrived(LPARAM l);
void UpdateTimer();                                 // 20 seconds after the start, then every hour
void UpdateGreet();                                 // the first start after an update
void UpdateSweep();                                 // takes away the old version
void UpdateFinish();                                // before leaving: never stop halfway through the swap
int UpdateElevated();                               // --update, as administrator
std::wstring UpdateLine(); const wchar_t* UpdateButton(); void UpdatePress(); inline bool UpdateWaits() { return g_up.step == UP_FOUND || g_up.step == UP_READY || g_up.step == UP_LOCKED; }

// Every program has its own way to do these.
bool UpdateMoment();                                // is now a good time for a question?
void UpdateAsk();
void UpdateRestart();
bool UpdateHidden();                                // nobody is looking: restart right away

// Used by the self-test too.
bool UpdateGenuine(const BYTE* key, const std::string& note, const std::vector<BYTE>& exe, std::wstring& version);
bool UpdateOpen(const std::vector<BYTE>& zip, std::vector<BYTE>& exe, std::string& note);
int UpdatePut(const std::wstring& program, const std::vector<BYTE>& exe);      // 0 done, 1 needs administrator rights, 2 didn't work
uint64_t UpdateNumber(const std::wstring& version);                            // 0 when it isn't one
int UpdateFetch(const std::wstring& url, bool follow, size_t most, std::vector<BYTE>* body, std::wstring* to);
