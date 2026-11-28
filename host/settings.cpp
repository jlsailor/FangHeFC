#include "model.h"
#include "engine.h"
#include <algorithm>
static HWND dlg;
static int group;
int capIndex = -1;
static unsigned long prevPad;
static bool rawActive;
static int rawMods;
static bool padGroup() {
    return group == 2 || group == 4;
}
static int player() {
    return group >= 3 ? 1 : 0;
}
static int count() {
    return group ? int(ControlCount) : int(ActionCount);
}
static int &binding(Bindings &b, int i) {
    if (!group)
        return b.actions[i];
    return padGroup() ? b.pads[player()][i] : b.keys[player()][i];
}
static void hint(const wstring &s) {
    SetDlgItemTextW(dlg, 203, s.c_str());
}
static void refresh(int sel) {
    for (int id = 207; id <= 211; ++id)
        ShowWindow(GetDlgItem(dlg, id), group ? SW_SHOW : SW_HIDE);
    if (group)
        for (int t = 0; t < 2; ++t)
            SendDlgItemMessageW(dlg, 210 + t, CB_SETCURSEL, turboHz[player()][t] - MinTurboHz, 0);
    HWND list = GetDlgItem(dlg, 202);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < count(); ++i) {
        int v = binding(bindings, i);
        wstring row = group ? gameNames[i] : actionNames[i];
        row += L"\t";
        row += padGroup() ? padName(v) : keyName(v);
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
    }
    SendMessageW(list, LB_SETCURSEL, sel, 0);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
}
static void stopCapture() {
    capIndex = -1;
    if (rawActive) {
        RAWINPUTDEVICE keyboard{1, 6, RIDEV_REMOVE, nullptr};
        RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
        rawActive = false;
    }
    SetDlgItemTextW(dlg, 204, L"录入按键");
    KillTimer(dlg, 1);
}
static wstring conflict(const Bindings &b) {
    for (int i = 0; i < ActionCount; ++i)
        if (b.actions[i]) {
            for (int j = 0; j < i; ++j)
                if (b.actions[i] == b.actions[j])
                    return wstring(actionNames[i]) + L" 与 “" + actionNames[j] + L"” 使用了同一快捷键。";
            for (int p = 0; p < 2; ++p)
                for (int k = 0; k < ControlCount; ++k)
                    if (b.actions[i] == b.keys[p][k])
                        return wstring(actionNames[i]) + L" 与 " + std::to_wstring(p + 1) + L"P 的 “" +
                               gameNames[k] + L"” 冲突。";
        }
    for (int p = 0; p < 2; ++p)
        for (int i = 0; i < ControlCount; ++i) {
            for (int q = 0; q <= p; ++q)
                for (int j = 0; j < (q == p ? i : int(ControlCount)); ++j)
                    if (b.keys[p][i] && b.keys[p][i] == b.keys[q][j])
                        return std::to_wstring(p + 1) + L"P “" + gameNames[i] + L"” 与 " + std::to_wstring(q + 1) +
                               L"P “" + gameNames[j] + L"” 的键盘绑定冲突。";
            for (int j = 0; j < i; ++j)
                if (b.pads[p][i] && b.pads[p][i] == b.pads[p][j])
                    return wstring(L"手柄上的 “") + gameNames[i] + L"” 和 “" + gameNames[j] +
                           L"” 使用了同一个键。";
        }
    return {};
}
static void apply(const Bindings &proposed, int index, bool restoreRates = false) {
    stopCapture();
    auto issue = conflict(proposed);
    if (!issue.empty()) {
        hint(issue);
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (proposed.actions[Hide] != bindings.actions[Hide] || (!hotID && !group && index == Hide)) {
        if (!updateGlobal(proposed.actions[Hide])) {
            hint(L"全局快捷键已被占用或由系统保留，请换一个组合。");
            MessageBeep(MB_ICONWARNING);
            return;
        }
    }
    bindings = proposed;
    if (restoreRates && group)
        turboHz[player()] = {10, 10};
    bool ok = writePrefs();
    refresh(index);
    menus();
    hint(ok ? L"已保存，下次启动时自动使用。" : L"已应用，但设置文件写入失败。");
}
static void assignKey(int v) {
    if (capIndex < 0)
        return;
    int i = capIndex;
    Bindings next = bindings;
    binding(next, i) = v;
    apply(next, i);
}
bool capturedGlobal(int chord) {
    if (!dlg || capIndex < 0 || group)
        return false;
    assignKey(chord);
    return true;
}
static void beginCapture() {
    int i = int(SendDlgItemMessageW(dlg, 202, LB_GETCURSEL, 0, 0));
    if (i < 0)
        return;
    capIndex = i;
    SetFocus(GetDlgItem(dlg, 204));
    SetDlgItemTextW(dlg, 204, L"取消录入");
    if (padGroup()) {
        prevPad = padState(player());
        SetTimer(dlg, 1, 24, nullptr);
        hint(L"请按第 " + std::to_wstring(player() + 1) + L" 只 XInput 手柄上的按钮，或推动摇杆。");
    } else {
        RAWINPUTDEVICE keyboard{1, 6, 0, dlg};
        rawMods = modifiers();
        rawActive = RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard)) != FALSE;
        hint(group ? L"请按下一个键盘按键。" : L"请按下单键或组合键，例如 Ctrl + Shift + F9。");
    }
}
static LRESULT CALLBACK captureProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (capIndex >= 0) {
        if (m == WM_GETDLGCODE)
            return DLGC_WANTALLKEYS;
        if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN || m == WM_KEYUP || m == WM_SYSKEYUP) {
            bool up = (m == WM_KEYUP || m == WM_SYSKEYUP);
            bool mod = (w == VK_SHIFT || w == VK_CONTROL || w == VK_MENU || w == VK_LWIN || w == VK_RWIN);
            if (!padGroup() && w > 0 && w < 256 && ((group && mod && up) || (!mod && !up && !(l & (1ll << 30))))) {
                int v = int(w);
                if (!group)
                    v |= modifiers() << 8;
                assignKey(v);
            } else if (padGroup() && !up && w == VK_ESCAPE) {
                stopCapture();
                hint(L"已取消录入。");
            }
            return 0;
        }
        if (m == WM_CHAR || m == WM_SYSCHAR)
            return 0;
        if (m == WM_KILLFOCUS) {
            stopCapture();
            hint(L"已取消录入。");
        }
    }
    return DefSubclassProc(h, m, w, l);
}
static INT_PTR CALLBACK dialogProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_INITDIALOG: {
        dlg = h;
        group = 0;
        capIndex = -1;
        HWND combo = GetDlgItem(h, 201);
        const wchar_t *groups[] = {L"功能快捷键", L"1P  ·  键盘", L"1P  ·  手柄", L"2P  ·  键盘", L"2P  ·  手柄"};
        for (auto name : groups)
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
        for (int id : {210, 211}) {
            for (int hz = MinTurboHz; hz <= MaxTurboHz; ++hz) {
                auto value = std::to_wstring(hz);
                SendDlgItemMessageW(h, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value.c_str()));
            }
        }
        int tab = 135;
        SendDlgItemMessageW(h, 202, LB_SETTABSTOPS, 1, reinterpret_cast<LPARAM>(&tab));
        SetWindowSubclass(GetDlgItem(h, 204), captureProc, 1, 0);
        refresh(0);
        hint(L"双击要修改的动作，或选中后点击“录入按键”。");
        return TRUE;
    }
    case WM_INPUT: {
        if (!rawActive || capIndex < 0 || GetForegroundWindow() != h)
            break;
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) ||
            input.header.dwType != RIM_TYPEKEYBOARD)
            break;
        const auto &raw = input.data.keyboard;
        int vk = raw.VKey;
        int flag = 0;
        if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL)
            flag = MOD_CONTROL;
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT)
            flag = MOD_SHIFT;
        if (vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU)
            flag = MOD_ALT;
        if (vk == VK_LWIN || vk == VK_RWIN)
            flag = MOD_WIN;
        if (flag) {
            if (raw.Flags & RI_KEY_BREAK)
                rawMods &= ~flag;
            else
                rawMods |= flag;
        }
        // Windows omits ordinary key messages for a shortcut owned by another process.
        if (!group && !flag && !(raw.Flags & RI_KEY_BREAK) && vk > 0 && vk < 255) {
            // Defer to normal keyboard handling if it arrives before this probe.
            PostMessageW(h, WM_APP + 12, capIndex, vk | (rawMods << 8));
        }
        break;
    }
    case WM_APP + 12:
        if (capIndex == int(w) && !group)
            assignKey(int(l));
        return TRUE;
    case WM_TIMER:
        if (capIndex >= 0 && padGroup()) {
            auto now = padState(player()), edge = now & ~prevPad;
            prevPad = now;
            for (int i = 1; i <= 24; ++i)
                if (edge & (1ul << i)) {
                    assignKey(i);
                    break;
                }
        }
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w), notice = HIWORD(w);
        if ((id == 210 || id == 211) && notice == CBN_SELCHANGE && group) {
            int n = int(SendDlgItemMessageW(h, id, CB_GETCURSEL, 0, 0));
            if (n != CB_ERR) {
                turboHz[player()][id - 210] = n + MinTurboHz;
                hint(writePrefs() ? L"连发频率已保存，键盘和手柄共用。" : L"频率已应用，但设置文件写入失败。");
            }
            return TRUE;
        }
        if (id == 201 && notice == CBN_SELCHANGE) {
            stopCapture();
            group = int(SendDlgItemMessageW(h, 201, CB_GETCURSEL, 0, 0));
            refresh(0);
            hint(padGroup() ? L"使用对应编号的 XInput 手柄进行录入。"
                            : L"双击要修改的动作，或选中后点击“录入按键”。");
            return TRUE;
        }
        if ((id == 202 && notice == LBN_DBLCLK) || id == 204) {
            if (capIndex >= 0) {
                stopCapture();
                hint(L"已取消录入。");
            } else
                beginCapture();
            return TRUE;
        }
        int sel = int(SendDlgItemMessageW(h, 202, LB_GETCURSEL, 0, 0));
        if (id == 205 && sel >= 0) {
            if (!group && sel == Hide) {
                hint(L"请为隐藏 / 恢复保留一个可用的快捷键。");
                return TRUE;
            }
            auto next = bindings;
            binding(next, sel) = 0;
            apply(next, sel);
            return TRUE;
        }
        if (id == 206) {
            Bindings d = defaults(), next = bindings;
            for (int i = 0; i < count(); ++i)
                binding(next, i) = binding(d, i);
            apply(next, std::max(sel, 0), true);
            return TRUE;
        }
        if (id == IDOK || id == IDCANCEL) {
            EndDialog(h, id);
            return TRUE;
        }
        break;
    }
    case WM_CLOSE:
        EndDialog(h, IDCANCEL);
        return TRUE;
    case WM_DESTROY:
        stopCapture();
        dlg = nullptr;
        return TRUE;
    }
    return FALSE;
}
void configure() {
    silence();
    clearKeys();
    DialogBoxParamW(appInstance, MAKEINTRESOURCEW(100), mainWin, dialogProc, 0);
}

static INT_PTR CALLBACK speedDialog(HWND h, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) {
        SetDlgItemInt(h, 220, speedPercent, FALSE);
        SetDlgItemInt(h, 221, speedStep, FALSE);
        return TRUE;
    }
    if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        EndDialog(h, IDCANCEL);
        return TRUE;
    }
    if (m != WM_COMMAND || LOWORD(w) != IDOK)
        return FALSE;
    BOOL validRate, validStep;
    UINT rate = GetDlgItemInt(h, 220, &validRate, FALSE), step = GetDlgItemInt(h, 221, &validStep, FALSE);
    if (!validRate || rate < MinSpeed || rate > MaxSpeed || !validStep || step < 1 || step > 100) {
        SetDlgItemTextW(h, 222, L"倍率范围为 25–400%，步长范围为 1–100%。");
        return TRUE;
    }
    speedPercent = int(rate);
    speedStep = int(step);
    EndDialog(h, IDOK);
    return TRUE;
}
bool configureSpeed() {
    silence();
    clearKeys();
    return DialogBoxParamW(appInstance, MAKEINTRESOURCEW(101), mainWin, speedDialog, 0) == IDOK;
}
