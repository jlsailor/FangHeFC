#include "engine.h"
#include <shellapi.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>

HINSTANCE appInstance;
HWND mainWin;
static HWND openButton, demoButton, priorPopup;
static HMENU bar;
static NOTIFYICONDATAW tray{};
static UINT taskbarCreated;
static bool hidden = false, fullscreen = false, trayAdded = false;
static WINDOWPLACEMENT normalPlace{sizeof(WINDOWPLACEMENT)};
static DWORD normalStyle;
static RECT normalBounds{};
static std::vector<HWND> owned;
static wstring notice, pendingRom;
static ULONGLONG noticeUntil = 0;
static HFONT fonts[4]{};
static const wchar_t *windowClass = L"FangHeFC.Main.1";
static const int ActionBase = 1000, RecentBase = 1100, SlotBase = 1200, TrayShow = 1300;
static constexpr int SpeedBase = 1400;
static constexpr int speedPresets[] = {25, 50, 75, 100, 125, 150, 200, 300, 400};
static constexpr UINT TrayMessage = WM_APP + 3;
static constexpr COLORREF paper = RGB(245, 243, 234), ink = RGB(29, 40, 48), mutedInk = RGB(82, 92, 93),
                          accent = RGB(166, 57, 40);
static double dpiScale = 1.;
static int dp(int px) {
    return int(std::round(px * dpiScale));
}
static void rect(HDC dc, int x, int y, int w, int h, COLORREF c) {
    if (w <= 0 || h <= 0)
        return;
    RECT r{x, y, x + w, y + h};
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void printText(HDC dc, RECT r, const wstring &text, HFONT font, COLORREF c,
                      UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) {
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, text.c_str(), -1, &r, fmt | DT_NOPREFIX);
    SelectObject(dc, old);
}
static void status(const wstring &msg) {
    notice = msg;
    noticeUntil = GetTickCount64() + 2300;
    InvalidateRect(mainWin, nullptr, FALSE);
}
void report(const wstring &msg) {
    silence();
    clearKeys();
    MessageBoxW(mainWin, msg.c_str(), L"方盒 FC", MB_OK | MB_ICONINFORMATION);
}
static void updateTitle() {
    wstring title = L"方盒 FC";
    if (runningGame)
        title = L"方盒 FC  ·  " + currentRom.stem().wstring() + (paused ? L"  [已暂停]" : L"");
    SetWindowTextW(mainWin, title.c_str());
}
void menus() {
    HMENU old = bar;
    bar = CreateMenu();
    auto menu = [&](const wchar_t *label) {
        auto h = CreatePopupMenu();
        AppendMenuW(bar, MF_POPUP, (UINT_PTR)h, label);
        return h;
    };
    auto item = [&](HMENU h, Action a, bool enabled = true, bool check = false) {
        wstring s = actionNames[a];
        if (bindings.actions[a])
            s += L"\t" + keyName(bindings.actions[a]);
        AppendMenuW(h, MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED) | (check ? MF_CHECKED : 0), ActionBase + a,
                    s.c_str());
    };
    auto sep = [](HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
    auto file = menu(L"文件");
    item(file, Open);
    item(file, Demo);
    HMENU hist = CreatePopupMenu();
    AppendMenuW(file, MF_POPUP, (UINT_PTR)hist, L"最近打开");
    if (recent.empty())
        AppendMenuW(hist, MF_GRAYED, 0, L"暂无记录");
    for (size_t i = 0; i < recent.size(); ++i) {
        wstring t = recent[i];
        for (size_t pos = 0; (pos = t.find(L'&', pos)) != wstring::npos; pos += 2)
            t.insert(pos, L"&");
        AppendMenuW(hist, MF_STRING, RecentBase + i, t.c_str());
    }
    sep(file);
    item(file, ExitApp);
    auto game = menu(L"游戏");
    item(game, Pause, runningGame, paused);
    item(game, Reset, runningGame);
    sep(game);
    item(game, Save, runningGame);
    item(game, Load, runningGame);
    auto sl = CreatePopupMenu();
    AppendMenuW(game, MF_POPUP, (UINT_PTR)sl, L"存档槽");
    for (int i = 1; i <= 5; ++i)
        AppendMenuW(sl, MF_STRING | (i == slot ? MF_CHECKED : 0), SlotBase + i,
                    (L"槽 " + std::to_wstring(i)).c_str());
    item(game, PrevSlot);
    item(game, NextSlot);
    auto video = menu(L"画面");
    item(video, Full, true, fullscreen);
    item(video, Integer, true, integral);
    HMENU speeds = CreatePopupMenu();
    AppendMenuW(video, MF_POPUP, (UINT_PTR)speeds, L"游戏速度");
    item(speeds, Slower, speedPercent > MinSpeed);
    item(speeds, Faster, speedPercent < MaxSpeed);
    item(speeds, NormalSpeed);
    sep(speeds);
    for (int percent : speedPresets)
        AppendMenuW(speeds, MF_STRING | (percent == speedPercent ? MF_CHECKED : 0), SpeedBase + percent,
                    speedName(percent).c_str());
    sep(speeds);
    item(speeds, SpeedOptions);
    auto sound = menu(L"声音");
    item(sound, Mute, true, muted);
    item(sound, Softer);
    item(sound, Louder);
    auto options = menu(L"设置");
    item(options, Keys);
    sep(options);
    item(options, Hide);
    if (!fullscreen) {
        SetMenu(mainWin, bar);
        DrawMenuBar(mainWin);
    }
    if (old)
        DestroyMenu(old);
}
static void layout() {
    RECT r{};
    GetClientRect(mainWin, &r);
    int cx = r.right / 2, cy = (r.bottom - dp(36)) / 2;
    for (auto h : {openButton, demoButton})
        ShowWindow(h, runningGame ? SW_HIDE : SW_SHOWNA);
    MoveWindow(openButton, cx - dp(138), cy + dp(91), dp(132), dp(42), TRUE);
    MoveWindow(demoButton, cx + dp(6), cy + dp(91), dp(132), dp(42), TRUE);
}
static void refresh() {
    updateTitle();
    menus();
    layout();
    InvalidateRect(mainWin, nullptr, FALSE);
}
static void openPath(const fs::path &path) {
    wstring msg;
    silence();
    clearKeys();
    if (!openGame(path, msg)) {
        refresh();
        report(msg);
        return;
    }
    auto name = path.wstring();
    recent.erase(std::remove(recent.begin(), recent.end(), name), recent.end());
    recent.insert(recent.begin(), name);
    if (recent.size() > 5)
        recent.resize(5);
    writePrefs();
    notice.clear();
    refresh();
    SetFocus(mainWin);
}
static void choose() {
    silence();
    clearKeys();
    std::vector<wchar_t> file(32768);
    OPENFILENAMEW d{sizeof(d)};
    d.hwndOwner = mainWin;
    d.lpstrFilter = L"FC / NES 游戏 (*.nes)\0*.nes\0所有文件 (*.*)\0*.*\0";
    d.lpstrFile = file.data();
    d.nMaxFile = DWORD(file.size());
    d.lpstrTitle = L"打开 FC 游戏";
    d.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&d))
        openPath(file.data());
}
static void toggleFull() {
    if (!fullscreen) {
        normalStyle = DWORD(GetWindowLongPtrW(mainWin, GWL_STYLE));
        GetWindowPlacement(mainWin, &normalPlace);
        GetWindowRect(mainWin, &normalBounds);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(mainWin, MONITOR_DEFAULTTONEAREST), &mi);
        fullscreen = true;
        SetMenu(mainWin, nullptr);
        SetWindowLongPtrW(mainWin, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN);
        RECT r = mi.rcMonitor;
        SetWindowPos(mainWin, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
    } else {
        fullscreen = false;
        ShowWindow(mainWin, SW_HIDE);
        SetWindowLongPtrW(mainWin, GWL_STYLE, normalStyle);
        SetMenu(mainWin, bar);
        SetWindowPlacement(mainWin, &normalPlace);
        ShowWindow(mainWin, normalPlace.showCmd == SW_SHOWMAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
        SetWindowPos(mainWin, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        if (normalPlace.showCmd != SW_SHOWMAXIMIZED) {
            SetWindowPos(mainWin, nullptr, normalBounds.left, normalBounds.top,
                         normalBounds.right - normalBounds.left, normalBounds.bottom - normalBounds.top,
                         SWP_NOZORDER);
            SetTimer(mainWin, 4, 80, nullptr);
        }
    }
    refresh();
}
static void addTray() {
    trayAdded = Shell_NotifyIconW(NIM_ADD, &tray) != FALSE;
}
static BOOL CALLBACK findPopup(HWND h, LPARAM) {
    if (h != mainWin && IsWindowVisible(h) && GetAncestor(h, GA_ROOTOWNER) == mainWin)
        owned.push_back(h);
    return TRUE;
}
static void hideShow() {
    if (!hidden) {
        if (!hotID && !trayAdded) {
            report(L"系统托盘和全局快捷键均不可用。请先在键位设置中更换隐藏快捷键。");
            return;
        }
        hidden = true;
        silence();
        clearKeys();
        priorPopup = GetLastActivePopup(mainWin);
        owned.clear();
        EnumThreadWindows(GetCurrentThreadId(), findPopup, 0);
        for (auto h : owned)
            ShowWindow(h, SW_HIDE);
        ShowWindow(mainWin, SW_HIDE);
    } else {
        hidden = false;
        ShowWindow(mainWin, IsIconic(mainWin) ? SW_RESTORE : SW_SHOW);
        for (auto it = owned.rbegin(); it != owned.rend(); ++it)
            if (IsWindow(*it))
                ShowWindow(*it, SW_SHOWNA);
        HWND active = IsWindow(priorPopup) && IsWindowVisible(priorPopup) ? priorPopup : mainWin;
        SetForegroundWindow(active);
        SetActiveWindow(active);
        if (active == mainWin)
            SetFocus(mainWin);
        InvalidateRect(mainWin, nullptr, FALSE);
    }
}
static void setSlot(int n) {
    slot = n;
    writePrefs();
    menus();
    status(L"当前存档槽 " + std::to_wstring(slot));
}
static void setSpeed(int percent) {
    speedPercent = std::clamp(percent, MinSpeed, MaxSpeed);
    silence();
    bool ok = writePrefs();
    menus();
    status(L"游戏速度 " + speedName(speedPercent) + (ok ? L"" : L"（设置未能写入）"));
}
static void action(int a) {
    switch (a) {
    case Open:
        choose();
        break;
    case Demo:
        openPath(programDir / L"games" / L"StarTrail.nes");
        break;
    case Pause:
        if (runningGame) {
            paused = !paused;
            silence();
            clearKeys();
            refresh();
        }
        break;
    case Reset:
        if (runningGame) {
            resetGame();
            status(L"游戏已复位");
        }
        break;
    case Save:
    case Load:
        if (runningGame) {
            wstring err = saveSlot(a == Load);
            if (!err.empty())
                report(err);
            else
                status((a == Save ? L"已保存到槽 " : L"已读取槽 ") + std::to_wstring(slot));
        }
        break;
    case PrevSlot:
        setSlot((slot + 3) % 5 + 1);
        break;
    case NextSlot:
        setSlot(slot % 5 + 1);
        break;
    case Slower:
        setSpeed(speedPercent - speedStep);
        break;
    case Faster:
        setSpeed(speedPercent + speedStep);
        break;
    case NormalSpeed:
        setSpeed(100);
        break;
    case SpeedOptions:
        if (configureSpeed())
            setSpeed(speedPercent);
        break;
    case Full:
        toggleFull();
        break;
    case Integer:
        integral = !integral;
        writePrefs();
        refresh();
        break;
    case Mute:
        muted = !muted;
        silence();
        writePrefs();
        refresh();
        status(muted ? L"已静音" : L"声音已开启");
        break;
    case Softer:
    case Louder:
        volume = std::clamp(volume + (a == Louder ? 10 : -10), 0, 100);
        writePrefs();
        status(L"音量 " + std::to_wstring(volume) + L"%");
        break;
    case Keys:
        configure();
        SetFocus(mainWin);
        refresh();
        break;
    case Hide:
        hideShow();
        break;
    case ExitApp:
        PostMessageW(mainWin, WM_CLOSE, 0, 0);
        break;
    }
}
static void controller(HDC dc, int cx, int cy) {
    auto tile = [&](int x, int y, int w, int h, COLORREF c) { rect(dc, cx + dp(x), cy + dp(y), dp(w), dp(h), c); };
    COLORREF dark = RGB(52, 55, 54), red = RGB(169, 62, 46), cream = RGB(224, 215, 183);
    tile(-113, -36, 226, 65, RGB(213, 207, 189));
    tile(-116, -43, 226, 65, dark);
    tile(-113, -40, 220, 59, cream);
    tile(-108, -35, 210, 48, red);
    tile(-104, -31, 104, 40, dark);
    tile(-87, -25, 10, 27, cream);
    tile(-95, -17, 26, 10, cream);
    tile(-85, -23, 6, 23, ink);
    tile(-93, -15, 22, 6, ink);
    tile(-54, -15, 16, 5, cream);
    tile(-31, -15, 16, 5, cream);
    for (int x : {25, 59}) {
        tile(x, -22, 21, 21, cream);
        tile(x + 4, -18, 13, 13, dark);
    }
    for (int i = 0; i < 4; ++i)
        tile(9 + 13 * i, -32, 8, 2, cream);
}
static void paint(HWND h) {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(h, &ps);
    RECT r{};
    GetClientRect(h, &r);
    int w = r.right, hh = r.bottom, foot = fullscreen && runningGame ? 0 : dp(36), height = hh - foot;
    if (!runningGame) {
        rect(dc, 0, 0, w, height, paper);
        int cx = w / 2, cy = height / 2;
        controller(dc, cx, cy - dp(77));
        printText(dc, {0, cy - dp(34), w, cy + dp(25)}, L"方盒 FC", fonts[0], ink,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        printText(dc, {0, cy + dp(28), w, cy + dp(66)}, L"将 .nes 游戏拖入窗口，或从本机打开", fonts[1], mutedInk,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        int tw = 0, th = 0;
        if (frameW && frameH && height > 0) {
            double f = std::min(double(w) / frameW, double(height) / frameH);
            if (integral && f >= 1)
                f = std::floor(f);
            tw = int(std::round(frameW * f));
            th = int(std::round(frameH * f));
        }
        int x = (w - tw) / 2, y = (height - th) / 2;
        rect(dc, 0, 0, w, y, RGB(12, 14, 16));
        rect(dc, 0, y + th, w, height - y - th, RGB(12, 14, 16));
        rect(dc, 0, y, x, th, RGB(12, 14, 16));
        rect(dc, x + tw, y, w - x - tw, th, RGB(12, 14, 16));
        if (tw && th) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = LONG(frameW);
            info.bmiHeader.biHeight = -LONG(frameH);
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, x, y, tw, th, 0, 0, frameW, frameH, pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        }
    }
    bool activeNotice = !notice.empty() && GetTickCount64() < noticeUntil;
    if (foot) {
        rect(dc, 0, height, w, foot, RGB(232, 230, 220));
        rect(dc, 0, height, w, dp(1), RGB(211, 209, 197));
        wstring left = activeNotice ? notice : (runningGame ? (paused ? L"已暂停" : L"运行中") : L"等待打开游戏");
        if (runningGame && !activeNotice)
            left += L"    ·    槽 " + std::to_wstring(slot) + (muted ? L"    ·    静音" : L"");
        if (!activeNotice && speedPercent != 100)
            left += L"    ·    " + speedName(speedPercent);
        printText(dc, {dp(16), height, w / 2, hh}, left, fonts[2], ink);
        printText(dc, {w / 2, height, w - dp(16), hh},
                  hotID ? L"隐藏 / 恢复    " + keyName(bindings.actions[Hide]) : L"请在设置中更换全局快捷键",
                  fonts[2], mutedInk, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    } else if (activeNotice || paused) {
        const wstring msg = activeNotice ? notice : L"已暂停";
        int len = dp(38 + int(msg.size()) * 15);
        rect(dc, dp(18), dp(18), len, dp(34), ink);
        printText(dc, {dp(28), dp(18), dp(18) + len, dp(52)}, msg, fonts[2], paper);
    }
    EndPaint(h, &ps);
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (taskbarCreated && m == taskbarCreated) {
        addTray();
        return 0;
    }
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(h);
        return 0;
    case WM_SIZE:
        if (openButton)
            layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto *p = (MINMAXINFO *)l;
        p->ptMinTrackSize = {dp(460), dp(420)};
        return 0;
    }
    case WM_DRAWITEM: {
        auto *d = (DRAWITEMSTRUCT *)l;
        if (d->CtlType != ODT_BUTTON)
            break;
        bool primary = d->hwndItem == openButton;
        RECT r = d->rcItem;
        bool pressed = d->itemState & ODS_SELECTED;
        COLORREF bg = primary ? (pressed ? RGB(123, 43, 32) : accent) : (pressed ? RGB(219, 217, 206) : paper);
        rect(d->hDC, 0, 0, r.right, r.bottom, primary ? bg : RGB(169, 171, 161));
        rect(d->hDC, dp(1), dp(1), r.right - dp(2), r.bottom - dp(2), bg);
        wchar_t text[60]{};
        GetWindowTextW(d->hwndItem, text, 60);
        printText(d->hDC, r, text, fonts[3], primary ? RGB(255, 253, 245) : ink,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (d->itemState & ODS_FOCUS) {
            InflateRect(&r, -dp(4), -dp(4));
            DrawFocusRect(d->hDC, &r);
        }
        return TRUE;
    }
    case WM_ENTERMENULOOP:
    case WM_ENTERSIZEMOVE:
        silence();
        clearKeys();
        return 0;
    case WM_KILLFOCUS:
        clearKeys();
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id >= ActionBase && id < ActionBase + ActionCount) {
            action(id - ActionBase);
            return 0;
        }
        if (id >= RecentBase && id < int(RecentBase + recent.size())) {
            auto s = recent[id - RecentBase];
            openPath(s);
            return 0;
        }
        if (id > SlotBase && id <= SlotBase + 5) {
            setSlot(id - SlotBase);
            return 0;
        }
        if (id >= SpeedBase + MinSpeed && id <= SpeedBase + MaxSpeed) {
            setSpeed(id - SpeedBase);
            return 0;
        }
        if (id == TrayShow) {
            if (hidden)
                hideShow();
            else {
                if (IsIconic(h))
                    ShowWindow(h, SW_RESTORE);
                SetForegroundWindow(GetLastActivePopup(h));
            }
            return 0;
        }
        break;
    }
    case WM_HOTKEY:
        if (int(w) == hotID && !capturedGlobal(bindings.actions[Hide]))
            hideShow();
        return 0;
    case WM_COPYDATA: {
        auto request = reinterpret_cast<const COPYDATASTRUCT *>(l);
        if (!request || request->dwData != 0x4648524d || !request->lpData || request->cbData < 4 ||
            request->cbData > 65536 || request->cbData % sizeof(wchar_t))
            return FALSE;
        auto path = static_cast<const wchar_t *>(request->lpData);
        size_t n = request->cbData / sizeof(wchar_t);
        if (path[n - 1] || !path[0] || wcsnlen(path, n) != n - 1)
            return FALSE;
        pendingRom.assign(path, n - 1);
        SetTimer(h, 5, 80, nullptr);
        return TRUE;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)w;
        UINT n = DragQueryFileW(drop, 0, nullptr, 0);
        std::vector<wchar_t> file(n + 1);
        DragQueryFileW(drop, 0, file.data(), n + 1);
        DragFinish(drop);
        if (n)
            openPath(file.data());
        return 0;
    }
    case TrayMessage:
        if (l == WM_LBUTTONDBLCLK || l == WM_LBUTTONUP) {
            if (l == WM_LBUTTONUP)
                SendMessageW(h, WM_COMMAND, TrayShow, 0);
            return 0;
        }
        if (l == WM_RBUTTONUP) {
            HMENU p = CreatePopupMenu();
            AppendMenuW(p, MF_STRING, TrayShow, L"显示主窗口");
            AppendMenuW(p, MF_STRING, ActionBase + ExitApp, L"退出方盒 FC");
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(h);
            int id = TrackPopupMenu(p, TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(p);
            if (id)
                PostMessageW(h, WM_COMMAND, id, 0);
            PostMessageW(h, WM_NULL, 0, 0);
            return 0;
        }
        break;
    case WM_TIMER:
        if (w == 5 && IsWindowEnabled(h)) {
            KillTimer(h, 5);
            wstring path;
            path.swap(pendingRom);
            if (!path.empty())
                openPath(path);
        }
        if (w == 4) {
            KillTimer(h, 4);
            RECT actual{};
            GetWindowRect(h, &actual);
            // Some window managers finish restoring the window decorations asynchronously.
            if (!fullscreen && !hidden && !EqualRect(&actual, &normalBounds)) {
                if (IsZoomed(h))
                    ShowWindow(h, SW_RESTORE);
                SetWindowPos(h, nullptr, normalBounds.left, normalBounds.top,
                             normalBounds.right - normalBounds.left, normalBounds.bottom - normalBounds.top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        if (w == 2 && runningGame && !batterySave())
            status(L"电池存档写入失败");
        if (w == 3 && !notice.empty() && GetTickCount64() >= noticeUntil) {
            notice.clear();
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((w & 0xfff0) == SC_KEYMENU && l == 0)
            return 0;
        break;
    case WM_CLOSE:
        if (!batterySave()) {
            if (hidden)
                hideShow();
            if (MessageBoxW(h, L"电池存档写入失败。仍然退出？", L"方盒 FC", MB_YESNO | MB_ICONWARNING) != IDYES)
                return 0;
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (hotID)
            UnregisterHotKey(h, hotID);
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static bool intercept(const MSG &m) {
    if ((m.hwnd != mainWin && !IsChild(mainWin, m.hwnd)) || hidden)
        return false;
    bool down = m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN;
    if (!down && m.message != WM_KEYUP && m.message != WM_SYSKEYUP)
        return false;
    int k = int(m.wParam);
    if (k <= 0 || k > 255)
        return false;
    if (down) {
        int chord = k | (modifiers() << 8);
        for (int i = 0; i < ActionCount; ++i)
            if (i != Hide && bindings.actions[i] == chord) {
                if (!(m.lParam & (1ll << 30)))
                    action(i);
                return true;
            }
    }
    if (runningGame && m.hwnd == mainWin) {
        keyboard(k, down);
        for (auto &p : bindings.keys)
            if (std::find(p.begin(), p.end(), k) != p.end())
                return true;
    }
    if (!runningGame && down && k == VK_TAB) {
        SetFocus(GetFocus() == openButton ? demoButton : openButton);
        return true;
    }
    if (!runningGame && down && k == VK_RETURN && (m.hwnd == openButton || m.hwnd == demoButton)) {
        SendMessageW(m.hwnd, BM_CLICK, 0, 0);
        return true;
    }
    return false;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    appInstance = instance;
    SetProcessDPIAware();
    readPrefs();
    HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\FangHeFC-Desktop-v1");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(windowClass, nullptr);
        if (other) {
            DWORD pid = 0;
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(other, WM_COMMAND, TrayShow, 0);
            int n = 0;
            auto args = CommandLineToArgvW(GetCommandLineW(), &n);
            if (args && n > 1) {
                std::error_code ec;
                auto path = fs::absolute(args[1], ec).wstring();
                if (!ec && path.size() < 32768) {
                    COPYDATASTRUCT request{0x4648524d, DWORD((path.size() + 1) * sizeof(wchar_t)), path.data()};
                    DWORD_PTR result;
                    SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&request),
                                        SMTO_ABORTIFHUNG, 2000, &result);
                }
            }
            if (args)
                LocalFree(args);
        }
        CloseHandle(single);
        return 0;
    }
    HDC screen = GetDC(nullptr);
    dpiScale = GetDeviceCaps(screen, LOGPIXELSX) / 96.;
    ReleaseDC(nullptr, screen);
    int sizes[] = {39, 17, 13, 15};
    for (int i = 0; i < 4; ++i)
        fonts[i] = CreateFontW(-dp(sizes[i]), 0, 0, 0, (i == 0 || i == 3) ? FW_BOLD : FW_NORMAL, FALSE, FALSE,
                               FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH, L"Microsoft YaHei UI");
    INITCOMMONCONTROLSEX cc{sizeof(cc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&cc);
    HICON icon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    WNDCLASSW cls{};
    cls.style = CS_HREDRAW | CS_VREDRAW;
    cls.lpfnWndProc = proc;
    cls.hInstance = instance;
    cls.hIcon = icon;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.lpszClassName = windowClass;
    if (!RegisterClassW(&cls))
        return 1;
    mainWin = CreateWindowExW(WS_EX_ACCEPTFILES, windowClass, L"方盒 FC", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                              CW_USEDEFAULT, CW_USEDEFAULT, dp(770), dp(650), nullptr, nullptr, instance, nullptr);
    if (!mainWin)
        return 1;
    auto button = [&](const wchar_t *s, Action a) {
        return CreateWindowW(L"BUTTON", s, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 1, 1, mainWin,
                             (HMENU)(INT_PTR)(ActionBase + a), instance, nullptr);
    };
    openButton = button(L"打开游戏…", Open);
    demoButton = button(L"试玩《拾星》", Demo);
    tray.cbSize = sizeof(tray);
    tray.hWnd = mainWin;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray.uCallbackMessage = TrayMessage;
    tray.hIcon = icon;
    wcscpy(tray.szTip, L"方盒 FC · 点击显示主窗口");
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    addTray();
    initEngine();
    bool hot = updateGlobal(bindings.actions[Hide]);
    refresh();
    ShowWindow(mainWin, show);
    UpdateWindow(mainWin);
    if (!hot)
        report(L"全局隐藏快捷键已被其他程序占用。请打开“设置 → 键位设置”，为“隐藏 / 恢复”选择其他组合。");
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc > 1)
        openPath(argv[1]);
    if (argv)
        LocalFree(argv);
    SetTimer(mainWin, 2, 5000, nullptr);
    SetTimer(mainWin, 3, 300, nullptr);
    using Clock = std::chrono::steady_clock;
    auto next = Clock::now();
    auto nextPaint = next;
    int scheduledSpeed = speedPercent;
    timeBeginPeriod(1);
    MSG m{};
    bool done = false;
    while (!done) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) {
                done = true;
                break;
            }
            if (!intercept(m)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        if (done)
            break;
        bool playing = runningGame && !paused && !hidden && !IsIconic(mainWin);
        auto now = Clock::now();
        DWORD delay = INFINITE;
        if (playing) {
            if (scheduledSpeed != speedPercent) {
                next = now;
                nextPaint = now;
                scheduledSpeed = speedPercent;
            }
            auto period = std::chrono::nanoseconds((long long)(1e11 / (frameRate * speedPercent)));
            if (now >= next) {
                if (now - next > period * 3)
                    next = now;
                frame();
                // Simulate every frame at high speed; the window only needs the latest image.
                if (speedPercent <= 100 || now >= nextPaint) {
                    InvalidateRect(mainWin, nullptr, FALSE);
                    UpdateWindow(mainWin);
                    nextPaint = now + std::chrono::milliseconds(15);
                }
                next += period;
            }
            auto ms = std::chrono::duration<double, std::milli>(next - Clock::now()).count();
            delay = DWORD(std::max(0., std::ceil(ms)));
        } else
            next = now;
        MsgWaitForMultipleObjectsEx(0, nullptr, delay, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
    timeEndPeriod(1);
    finishEngine();
    for (auto f : fonts)
        DeleteObject(f);
    if (single)
        CloseHandle(single);
    return 0;
}
