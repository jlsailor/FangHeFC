#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <array>
#include <string>
#include <vector>
#include <filesystem>
using std::wstring;
namespace fs = std::filesystem;
enum Action {
    Open,
    Demo,
    Pause,
    Reset,
    Save,
    Load,
    PrevSlot,
    NextSlot,
    Full,
    Integer,
    Mute,
    Softer,
    Louder,
    Keys,
    Hide,
    ExitApp,
    Slower,
    Faster,
    NormalSpeed,
    SpeedOptions,
    Library,
    ChooseFolder,
    Rescan,
    ActionCount
};
enum Control { Up, Down, Left, Right, ButtonA, ButtonB, Select, Start, TurboA, TurboB, ControlCount };
extern const wchar_t *const actionNames[ActionCount], *const gameNames[ControlCount];
inline constexpr int MinSpeed = 25, MaxSpeed = 400;
inline constexpr int MinTurboHz = 1, MaxTurboHz = 25;
extern int speedPercent, speedStep;
extern std::array<std::array<int, 2>, 2> turboHz;
wstring speedName(int percent);
bool configureSpeed();
struct Bindings {
    std::array<int, ActionCount> actions{};
    std::array<std::array<int, ControlCount>, 2> keys{}, pads{};
};
extern Bindings bindings;
extern fs::path dataDir, programDir, romFolder;
extern bool includeSubfolders;
wstring win32Path(const fs::path &path);
extern std::vector<wstring> recent;
extern HWND mainWin;
extern HINSTANCE appInstance;
extern bool muted, integral;
extern int volume, slot, hotID;
extern int capIndex;
Bindings defaults();
wstring keyName(int chord);
wstring padName(int id);
int modifiers();
unsigned long padState(unsigned player);
void readPrefs();
bool writePrefs();
bool atomicWrite(const fs::path &path, const void *data, size_t size);
bool readBytes(const fs::path &path, std::vector<unsigned char> &out, size_t limit);
bool updateGlobal(int chord);
void configure();
bool capturedGlobal(int chord);
void report(const wstring &s);
void menus();
