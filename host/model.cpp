#include "model.h"
#include <xinput.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>

const wchar_t *const actionNames[] = {
    L"打开游戏", L"试玩《拾星》",    L"暂停 / 继续",   L"复位游戏", L"快速存档",
    L"快速读档", L"上一个存档槽",    L"下一个存档槽",  L"切换全屏", L"整数倍缩放",
    L"静音",     L"减小音量",        L"增大音量",      L"键位设置", L"隐藏 / 恢复（全局）",
    L"退出程序", L"游戏减速",        L"游戏加速",      L"恢复原速", L"速度设置…",
    L"游戏库",   L"选择游戏文件夹…", L"重新扫描游戏库"};
const wchar_t *const gameNames[] = {
    L"上", L"下", L"左", L"右", L"A", L"B", L"选择（Select）", L"开始（Start）", L"A 连发", L"B 连发"};
static const wchar_t *const padNames[] = {
    L"未绑定",   L"方向键 ↑",   L"方向键 ↓",    L"方向键 ←",     L"方向键 →", L"A",        L"B",
    L"X",        L"Y",          L"Back / View", L"Start / Menu", L"LB",       L"RB",       L"LT",
    L"RT",       L"左摇杆按下", L"右摇杆按下",  L"左摇杆 ↑",     L"左摇杆 ↓", L"左摇杆 ←", L"左摇杆 →",
    L"右摇杆 ↑", L"右摇杆 ↓",   L"右摇杆 ←",    L"右摇杆 →"};
Bindings bindings;
fs::path dataDir, programDir, romFolder;
bool includeSubfolders = false;
wstring win32Path(const fs::path &path) {
    const wstring &s = path.native();
    if (s.size() < MAX_PATH - 1 || !path.is_absolute() || s.rfind(LR"(\\?\)", 0) == 0)
        return s;
    wstring absolute = path.lexically_normal().make_preferred().wstring();
    if (absolute.rfind(LR"(\\)", 0) == 0)
        return LR"(\\?\UNC\)" + absolute.substr(2);
    return LR"(\\?\)" + absolute;
}
std::vector<wstring> recent;
bool muted = false, integral = false;
int volume = 80, slot = 1, hotID = 0;
int speedPercent = 100, speedStep = 25;
std::array<std::array<int, 2>, 2> turboHz = {{{10, 10}, {10, 10}}};
wstring speedName(int percent) {
    wstring s = std::to_wstring(percent / 100);
    int fraction = percent % 100;
    if (fraction) {
        s += L"." + std::to_wstring(fraction + 100).substr(1);
        if (s.back() == L'0')
            s.pop_back();
    }
    return s + L"×";
}
static int registeredChord = 0;
Bindings defaults() {
    Bindings b;
    b.actions = {('O' | MOD_CONTROL << 8),
                 0,
                 VK_F2,
                 ('R' | MOD_CONTROL << 8),
                 VK_F5,
                 VK_F8,
                 VK_F6,
                 VK_F7,
                 (VK_RETURN | MOD_ALT << 8),
                 0,
                 ('M' | MOD_CONTROL << 8),
                 VK_SUBTRACT,
                 VK_ADD,
                 VK_F10,
                 (VK_F10 | (MOD_CONTROL | MOD_SHIFT) << 8),
                 0,
                 VK_F3,
                 VK_F4,
                 VK_F1,
                 0,
                 ('L' | MOD_CONTROL << 8),
                 0,
                 ('R' | (MOD_CONTROL | MOD_SHIFT) << 8)};
    b.keys[0] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 'X', 'Z', VK_TAB, VK_RETURN, 'C', 'V'};
    b.keys[1] = {'W', 'S', 'A', 'D', 'K', 'J', 'U', 'I', 'O', 'P'};
    b.pads[0] = {1, 2, 3, 4, 5, 7, 9, 10, 12, 11};
    b.pads[1] = b.pads[0];
    return b;
}
int modifiers() {
    int m = 0;
    if (GetKeyState(VK_CONTROL) < 0)
        m |= MOD_CONTROL;
    if (GetKeyState(VK_SHIFT) < 0)
        m |= MOD_SHIFT;
    if (GetKeyState(VK_MENU) < 0)
        m |= MOD_ALT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0)
        m |= MOD_WIN;
    return m;
}
wstring keyName(int n) {
    if (!n)
        return L"未绑定";
    wstring s;
    int m = n >> 8, k = n & 255;
    if (m & MOD_CONTROL)
        s += L"Ctrl + ";
    if (m & MOD_SHIFT)
        s += L"Shift + ";
    if (m & MOD_ALT)
        s += L"Alt + ";
    if (m & MOD_WIN)
        s += L"Win + ";
    if (k >= VK_F1 && k <= VK_F24)
        return s + L"F" + std::to_wstring(k - VK_F1 + 1);
    if (k >= 'A' && k <= 'Z')
        return s + wchar_t(k);
    if (k >= '0' && k <= '9')
        return s + wchar_t(k);
    switch (k) {
    case VK_UP:
        return s + L"↑";
    case VK_DOWN:
        return s + L"↓";
    case VK_LEFT:
        return s + L"←";
    case VK_RIGHT:
        return s + L"→";
    case VK_RETURN:
        return s + L"Enter";
    case VK_ESCAPE:
        return s + L"Esc";
    case VK_TAB:
        return s + L"Tab";
    case VK_SPACE:
        return s + L"Space";
    case VK_ADD:
        return s + L"Num +";
    case VK_SUBTRACT:
        return s + L"Num −";
    }
    wchar_t name[80]{};
    LONG sc = MapVirtualKeyW(k, MAPVK_VK_TO_VSC) << 16;
    if (k >= VK_PRIOR && k <= VK_DELETE)
        sc |= 1 << 24;
    GetKeyNameTextW(sc, name, 80);
    return s + (name[0] ? wstring(name) : L"VK " + std::to_wstring(k));
}
wstring padName(int id) {
    return id >= 0 && id < int(std::size(padNames)) ? padNames[id] : L"未绑定";
}
unsigned long padState(unsigned player) {
    XINPUT_STATE state{};
    if (XInputGetState(player, &state) != ERROR_SUCCESS)
        return 0;
    const auto &g = state.Gamepad;
    const WORD masks[] = {XINPUT_GAMEPAD_DPAD_UP,
                          XINPUT_GAMEPAD_DPAD_DOWN,
                          XINPUT_GAMEPAD_DPAD_LEFT,
                          XINPUT_GAMEPAD_DPAD_RIGHT,
                          XINPUT_GAMEPAD_A,
                          XINPUT_GAMEPAD_B,
                          XINPUT_GAMEPAD_X,
                          XINPUT_GAMEPAD_Y,
                          XINPUT_GAMEPAD_BACK,
                          XINPUT_GAMEPAD_START,
                          XINPUT_GAMEPAD_LEFT_SHOULDER,
                          XINPUT_GAMEPAD_RIGHT_SHOULDER};
    unsigned long bits = 0;
    for (unsigned i = 0; i < std::size(masks); ++i)
        if (g.wButtons & masks[i])
            bits |= 1ul << (i + 1);
    const bool extra[] = {g.bLeftTrigger > 128,
                          g.bRightTrigger > 128,
                          (g.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) != 0,
                          (g.wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) != 0,
                          g.sThumbLY > 16000,
                          g.sThumbLY < -16000,
                          g.sThumbLX < -16000,
                          g.sThumbLX > 16000,
                          g.sThumbRY > 16000,
                          g.sThumbRY < -16000,
                          g.sThumbRX < -16000,
                          g.sThumbRX > 16000};
    for (unsigned i = 0; i < std::size(extra); ++i)
        if (extra[i])
            bits |= 1ul << (i + 13);
    return bits;
}
bool atomicWrite(const fs::path &path, const void *data, size_t size) {
    auto tmp = path.wstring() + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD n = 0;
    bool ok = WriteFile(f, data, DWORD(size), &n, nullptr) && n == size && FlushFileBuffers(f);
    CloseHandle(f);
    if (ok)
        ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok)
        DeleteFileW(tmp.c_str());
    return ok;
}
bool readBytes(const fs::path &path, std::vector<unsigned char> &out, size_t limit) {
    HANDLE f = CreateFileW(win32Path(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0 && (unsigned long long)size.QuadPart <= limit;
    if (ok) {
        out.resize(size_t(size.QuadPart));
        DWORD n = 0;
        ok = ReadFile(f, out.data(), DWORD(out.size()), &n, nullptr) && n == out.size();
    }
    CloseHandle(f);
    return ok;
}
void readPrefs() {
    wchar_t dir[MAX_PATH]{}, exe[32768]{};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE, nullptr, SHGFP_TYPE_CURRENT, dir);
    GetModuleFileNameW(nullptr, exe, 32768);
    programDir = fs::path(exe).parent_path();
    dataDir = fs::path(dir) / L"FangHeFC";
    std::error_code ec;
    fs::create_directories(dataDir / L"saves", ec);
    auto file = (dataDir / L"settings.ini").wstring();
    auto read = [&](const wchar_t *section, int i, int def) {
        return int(GetPrivateProfileIntW(section, std::to_wstring(i).c_str(), def, file.c_str()));
    };
    std::vector<wchar_t> folder(32768);
    GetPrivateProfileStringW(L"Library", L"Folder", L"", folder.data(), DWORD(folder.size()), file.c_str());
    romFolder = folder.data();
    includeSubfolders = GetPrivateProfileIntW(L"Library", L"Recursive", 0, file.c_str()) != 0;
    const Bindings factory = defaults();
    bindings = {};
    // Explicit entries, including cleared bindings, always take precedence over new defaults.
    std::vector<std::pair<int *, int>> missingKeys;
    auto readKey = [&](const wchar_t *section, int index, int &target, int fallback, int maxValue) {
        int v = read(section, index, -1);
        if (v == -1)
            missingKeys.emplace_back(&target, fallback);
        else
            target = std::clamp(v, 0, maxValue);
    };
    for (int i = 0; i < ActionCount; ++i)
        readKey(L"Actions", i, bindings.actions[i], factory.actions[i], 4095);
    for (int p = 0; p < 2; ++p) {
        std::vector<int> missingPad;
        for (int i = 0; i < ControlCount; ++i) {
            readKey(p ? L"Keys2" : L"Keys1", i, bindings.keys[p][i], factory.keys[p][i], 255);
            int v = read(p ? L"Pad2" : L"Pad1", i, -1);
            if (v == -1)
                missingPad.push_back(i);
            else
                bindings.pads[p][i] = std::clamp(v, 0, 24);
        }
        for (int i : missingPad) {
            const auto &pad = bindings.pads[p];
            int candidate = factory.pads[p][i];
            if (std::find(pad.begin(), pad.end(), candidate) == pad.end())
                bindings.pads[p][i] = candidate;
        }
        for (int t = 0; t < 2; ++t)
            turboHz[p][t] = std::clamp(read(p ? L"Turbo2" : L"Turbo1", t, 10), MinTurboHz, MaxTurboHz);
    }
    for (auto [target, candidate] : missingKeys) {
        auto used = [&](const auto &a) { return std::find(a.begin(), a.end(), candidate) != a.end(); };
        if (candidate && !used(bindings.actions) && !used(bindings.keys[0]) && !used(bindings.keys[1]))
            *target = candidate;
    }
    if (!bindings.actions[Hide])
        bindings.actions[Hide] = factory.actions[Hide];
    muted = read(L"Options", 0, 0) != 0;
    integral = read(L"Options", 1, 0) != 0;
    volume = std::clamp(read(L"Options", 2, 80), 0, 100);
    slot = std::clamp(read(L"Options", 3, 1), 1, 5);
    speedPercent = std::clamp(read(L"Options", 4, 100), MinSpeed, MaxSpeed);
    speedStep = std::clamp(read(L"Options", 5, 25), 1, 100);
    for (int i = 0; i < 5; ++i) {
        wchar_t path[32768]{};
        GetPrivateProfileStringW(L"Recent", std::to_wstring(i).c_str(), L"", path, 32768, file.c_str());
        if (*path)
            recent.emplace_back(path);
    }
}
bool writePrefs() {
    wstring s = L"\ufeff";
    auto section = [&](const wchar_t *name, const auto &values) {
        s += L"[" + wstring(name) + L"]\r\n";
        int i = 0;
        for (auto v : values)
            s += std::to_wstring(i++) + L"=" + std::to_wstring(v) + L"\r\n";
    };
    section(L"Actions", bindings.actions);
    section(L"Keys1", bindings.keys[0]);
    section(L"Keys2", bindings.keys[1]);
    section(L"Pad1", bindings.pads[0]);
    section(L"Pad2", bindings.pads[1]);
    section(L"Options", std::array<int, 6>{muted, integral, volume, slot, speedPercent, speedStep});
    section(L"Turbo1", turboHz[0]);
    section(L"Turbo2", turboHz[1]);
    s += L"[Library]\r\nFolder=" + romFolder.wstring() + L"\r\nRecursive=" + (includeSubfolders ? L"1" : L"0") +
         L"\r\n";
    s += L"[Recent]\r\n";
    for (size_t i = 0; i < recent.size(); ++i)
        s += std::to_wstring(i) + L"=" + recent[i] + L"\r\n";
    return atomicWrite(dataDir / L"settings.ini", s.data(), s.size() * sizeof(wchar_t));
}
bool updateGlobal(int chord) {
    if (hotID && registeredChord == chord)
        return true;
    int next = hotID == 87 ? 88 : 87;
    if (!RegisterHotKey(mainWin, next, (chord >> 8) | MOD_NOREPEAT, chord & 255))
        return false;
    if (hotID)
        UnregisterHotKey(mainWin, hotID);
    hotID = next;
    registeredChord = chord;
    return true;
}
