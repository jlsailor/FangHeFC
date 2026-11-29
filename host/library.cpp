#include "library.h"
#include "engine.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>

HWND libraryPanel;
namespace {
enum {
    Title = 300,
    FolderButton,
    FolderLabel,
    SearchLabel,
    SearchBox,
    Recursive,
    RefreshButton,
    Games,
    CountLabel,
    Launch,
    OpenFile,
    ResumeDemo
};
constexpr UINT ScanReady = WM_APP + 40;
int panelDpi = 96;
HFONT headingFont;
HBRUSH paperBrush;
struct Entry {
    wstring name, folder;
};
struct Listing {
    fs::path root;
    std::vector<Entry> files;
    DWORD error = ERROR_SUCCESS;
    size_t skipped = 0;
};
Listing listing;
std::vector<size_t> filtered;
bool busy = false;
bool settingsSaved = true;
fs::path rootFolder() {
    return romFolder.empty() ? programDir / L"games" : romFolder;
}
int ordinal(const wstring &a, const wstring &b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) - CSTR_EQUAL;
}

// One enumeration at a time. A later request invalidates both in-flight work and queued results.
class FolderScanner {
    HANDLE wake = nullptr, worker = nullptr;
    HWND target = nullptr;
    std::atomic<unsigned> generation{1};
    std::mutex lock;
    fs::path requestedFolder;
    bool recursive = false;
    std::unique_ptr<Listing> ready;
    struct SearchHandle {
        HANDLE value;
        ~SearchHandle() {
            if (value != INVALID_HANDLE_VALUE)
                FindClose(value);
        }
    };
    std::unique_ptr<Listing> enumerate(const fs::path &root, bool nested, unsigned serial) {
        auto result = std::make_unique<Listing>();
        result->root = root;
        std::vector<fs::path> pending{fs::path{}};
        while (!pending.empty() && generation == serial) {
            auto relative = std::move(pending.back());
            pending.pop_back();
            auto pattern = win32Path(root / relative / L"*");
            WIN32_FIND_DATAW data{};
            SearchHandle search{FindFirstFileW(pattern.c_str(), &data)};
            DWORD error = ERROR_SUCCESS;
            if (search.value == INVALID_HANDLE_VALUE)
                error = GetLastError();
            else {
                do {
                    if (generation != serial)
                        return {};
                    const wchar_t *name = data.cFileName;
                    if (!wcscmp(name, L".") || !wcscmp(name, L".."))
                        continue;
                    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                        if (nested && !(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                            pending.push_back(relative / name);
                    } else {
                        const wchar_t *ext = wcsrchr(name, L'.');
                        if (ext && CompareStringOrdinal(ext, -1, L".nes", -1, TRUE) == CSTR_EQUAL)
                            result->files.push_back({name, relative.wstring()});
                    }
                } while (FindNextFileW(search.value, &data));
                error = GetLastError();
            }
            if (error != ERROR_SUCCESS && error != ERROR_NO_MORE_FILES && error != ERROR_FILE_NOT_FOUND) {
                if (relative.empty())
                    result->error = error;
                else
                    ++result->skipped;
            }
        }
        if (generation != serial)
            return {};
        std::sort(result->files.begin(), result->files.end(), [](const Entry &a, const Entry &b) {
            int cmp = ordinal(a.name, b.name);
            if (cmp)
                return cmp < 0;
            cmp = ordinal(a.folder, b.folder);
            if (cmp)
                return cmp < 0;
            if (a.name != b.name)
                return a.name < b.name;
            return a.folder < b.folder;
        });
        return result;
    }
    void run() {
        for (;;) {
            WaitForSingleObject(wake, INFINITE);
            fs::path root;
            bool nested;
            unsigned serial;
            {
                std::lock_guard<std::mutex> g(lock);
                serial = generation;
                if (!serial)
                    return;
                root = requestedFolder;
                nested = recursive;
            }
            std::unique_ptr<Listing> result;
            try {
                result = enumerate(root, nested, serial);
            } catch (const std::exception &) {
                result = std::make_unique<Listing>();
                result->root = root;
                result->error = ERROR_NOT_ENOUGH_MEMORY;
            }
            {
                std::lock_guard<std::mutex> g(lock);
                if (!result || generation != serial)
                    continue;
                ready = std::move(result);
            }
            PostMessageW(target, ScanReady, serial, 0);
        }
    }
    static DWORD WINAPI entry(void *ctx) {
        static_cast<FolderScanner *>(ctx)->run();
        return 0;
    }

  public:
    bool request(HWND h, const fs::path &root, bool nested) {
        if (!worker) {
            target = h;
            wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!wake)
                return false;
            worker = CreateThread(nullptr, 0, entry, this, 0, nullptr);
            if (!worker) {
                CloseHandle(wake);
                wake = nullptr;
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> g(lock);
            ++generation;
            requestedFolder = root;
            recursive = nested;
            ready.reset();
        }
        CancelSynchronousIo(worker);
        SetEvent(wake);
        return true;
    }
    std::unique_ptr<Listing> take(unsigned serial) {
        std::lock_guard<std::mutex> g(lock);
        if (serial != generation)
            return {};
        return std::move(ready);
    }
    void stop() {
        if (!worker)
            return;
        {
            std::lock_guard<std::mutex> g(lock);
            generation = 0;
        }
        SetEvent(wake);
        CancelSynchronousIo(worker);
        WaitForSingleObject(worker, INFINITE);
        CloseHandle(worker);
        CloseHandle(wake);
        worker = nullptr;
        wake = nullptr;
    }
} scanner;
HWND control(int id) {
    return GetDlgItem(libraryPanel, id);
}
wstring windowText(HWND h) {
    int n = GetWindowTextLengthW(h);
    wstring s(size_t(n) + 1, 0);
    s.resize(GetWindowTextW(h, s.data(), n + 1));
    return s;
}
void syncLaunch() {
    EnableWindow(control(Launch), ListView_GetNextItem(control(Games), -1, LVNI_SELECTED) >= 0);
}
void filter() {
    auto list = control(Games);
    int old = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    size_t selected = old >= 0 && size_t(old) < filtered.size() ? filtered[old] : size_t(-1);
    const wstring query = windowText(control(SearchBox));
    filtered.clear();
    int active = 0;
    for (size_t i = 0; i < listing.files.size(); ++i) {
        const auto &e = listing.files[i];
        if (!query.empty() && FindStringOrdinal(FIND_FROMSTART, e.name.c_str(), -1, query.c_str(), -1, TRUE) < 0)
            continue;
        if (i == selected)
            active = int(filtered.size());
        filtered.push_back(i);
    }
    ListView_SetItemCountEx(list, int(filtered.size()), 0);
    if (!filtered.empty()) {
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(list, active, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, active, FALSE);
    }
    InvalidateRect(list, nullptr, FALSE);
    syncLaunch();
    wstring msg;
    if (busy)
        msg = L"正在扫描游戏文件夹…";
    else if (listing.error == ERROR_PATH_NOT_FOUND || listing.error == ERROR_FILE_NOT_FOUND ||
             listing.error == ERROR_NOT_READY)
        msg = L"找不到游戏文件夹，请连接磁盘或重新选择文件夹。";
    else if (listing.error)
        msg = L"无法读取游戏文件夹（错误 " + std::to_wstring(listing.error) + L"），可更换文件夹后重试。";
    else if (listing.files.empty())
        msg = L"该文件夹中没有 .nes 游戏。";
    else if (filtered.empty())
        msg = L"没有匹配的游戏，请换一个文件名关键词。";
    else if (query.empty())
        msg = L"共 " + std::to_wstring(filtered.size()) + L" 个游戏";
    else
        msg = L"显示 " + std::to_wstring(filtered.size()) + L" / " + std::to_wstring(listing.files.size()) +
              L" 个游戏";
    if (listing.skipped)
        msg += L"  ·  " + std::to_wstring(listing.skipped) + L" 个子文件夹未能读取";
    if (!settingsSaved)
        msg += L"  ·  设置未能写入";
    SetWindowTextW(control(CountLabel), msg.c_str());
}
void launch(int row) {
    if (row < 0 || size_t(row) >= filtered.size())
        return;
    const Entry &e = listing.files[filtered[row]];
    fs::path file = listing.root / e.folder / e.name;
    openPath(file);
}
void launchSelected() {
    launch(ListView_GetNextItem(control(Games), -1, LVNI_SELECTED));
}
int px(int n) {
    return MulDiv(n, panelDpi, 96);
}
void layoutPanel() {
    RECT r{};
    GetClientRect(libraryPanel, &r);
    const int w = MulDiv(r.right, 96, panelDpi), h = MulDiv(r.bottom, 96, panelDpi);
    const int m = w < 560 ? 12 : 22, width = w - 2 * m;
    auto place = [&](int id, int x, int y, int cx, int cy) {
        MoveWindow(control(id), px(x), px(y), px(std::max(1, cx)), px(std::max(1, cy)), TRUE);
    };
    place(Title, m, 10, width - 140, 42);
    place(FolderButton, w - m - 130, 15, 130, 32);
    place(FolderLabel, m, 56, width, 24);
    place(SearchLabel, m, 95, 38, 23);
    place(SearchBox, m + 42, 88, width - 252, 33);
    place(Recursive, w - m - 199, 89, 114, 31);
    place(RefreshButton, w - m - 84, 88, 84, 33);
    place(Games, m, 132, width, h - 226);
    place(CountLabel, m, h - 87, width, 23);
    place(Launch, m, h - 55, 100, 34);
    place(OpenFile, m + 108, h - 55, 106, 34);
    place(ResumeDemo, w - m - 120, h - 55, 120, 34);
    RECT inner{};
    GetClientRect(control(Games), &inner);
    int column = (inner.right - px(5)) * 62 / 100;
    ListView_SetColumnWidth(control(Games), 0, std::max(1, column));
    ListView_SetColumnWidth(control(Games), 1, std::max(1, int(inner.right) - column - px(3)));
}
template <class T> struct ReleaseCom {
    void operator()(T *p) const {
        if (p)
            p->Release();
    }
};
template <class T> using ComPtr = std::unique_ptr<T, ReleaseCom<T>>;
void browse(HWND h) {
    IFileOpenDialog *raw = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw)))) {
        SetDlgItemTextW(h, 322, L"无法打开浏览器，请直接输入文件夹路径。");
        return;
    }
    ComPtr<IFileOpenDialog> dlg(raw);
    FILEOPENDIALOGOPTIONS opts{};
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    dlg->SetTitle(L"选择存放 .nes 游戏的文件夹");
    IShellItem *item = nullptr;
    wstring start = windowText(GetDlgItem(h, 320));
    if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        ComPtr<IShellItem> initial(item);
        dlg->SetFolder(item);
    }
    if (FAILED(dlg->Show(h)))
        return;
    item = nullptr;
    if (FAILED(dlg->GetResult(&item)))
        return;
    ComPtr<IShellItem> result(item);
    PWSTR path = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        SetDlgItemTextW(h, 320, path);
        CoTaskMemFree(path);
    }
}
INT_PTR CALLBACK folderProc(HWND h, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) {
        SetDlgItemTextW(h, 320, rootFolder().c_str());
        return TRUE;
    }
    if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
        EndDialog(h, IDCANCEL);
        return TRUE;
    }
    if (m != WM_COMMAND)
        return FALSE;
    if (LOWORD(w) == 321) {
        browse(h);
        return TRUE;
    }
    if (LOWORD(w) == IDOK) {
        auto text = windowText(GetDlgItem(h, 320));
        if (text.size() > 1 && text.front() == L'"' && text.back() == L'"')
            text = text.substr(1, text.size() - 2);
        fs::path path(text);
        if (!path.is_absolute()) {
            SetDlgItemTextW(h, 322, L"请输入完整文件夹路径，或点击“浏览…”。");
            return TRUE;
        }
        romFolder = path.lexically_normal().make_preferred();
        EndDialog(h, IDOK);
        return TRUE;
    }
    return FALSE;
}
INT_PTR CALLBACK panelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_INITDIALOG: {
        libraryPanel = h;
        DragAcceptFiles(h, TRUE);
        SendDlgItemMessageW(h, Title, WM_SETFONT, reinterpret_cast<WPARAM>(headingFont), TRUE);
        SendDlgItemMessageW(h, SearchBox, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"输入游戏文件名"));
        CheckDlgButton(h, Recursive, includeSubfolders ? BST_CHECKED : BST_UNCHECKED);
        HWND list = control(Games);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.cx = 140;
        col.pszText = const_cast<wchar_t *>(L"游戏文件");
        ListView_InsertColumn(list, 0, &col);
        col.pszText = const_cast<wchar_t *>(L"所在文件夹");
        ListView_InsertColumn(list, 1, &col);
        return TRUE;
    }
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(w), RGB(245, 243, 234));
        SetTextColor(reinterpret_cast<HDC>(w), RGB(29, 40, 48));
        return reinterpret_cast<INT_PTR>(paperBrush);
    case WM_SIZE:
        if (control(Games))
            layoutPanel();
        return TRUE;
    case WM_DROPFILES:
        SendMessageW(mainWin, m, w, l);
        return TRUE;
    case ScanReady:
        if (auto result = scanner.take(unsigned(w))) {
            listing = std::move(*result);
            busy = false;
            filtered.clear();
            filter();
        }
        return TRUE;
    case WM_NOTIFY: {
        auto n = reinterpret_cast<NMHDR *>(l);
        if (n->idFrom != Games)
            break;
        if (n->code == LVN_GETDISPINFOW) {
            auto &i = reinterpret_cast<NMLVDISPINFOW *>(l)->item;
            if ((i.mask & LVIF_TEXT) && i.iItem >= 0 && size_t(i.iItem) < filtered.size()) {
                const auto &e = listing.files[filtered[i.iItem]];
                auto s = i.iSubItem == 0 ? e.name.c_str() : (e.folder.empty() ? L"（根目录）" : e.folder.c_str());
                lstrcpynW(i.pszText, s, i.cchTextMax);
            }
            return TRUE;
        }
        if (n->code == NM_DBLCLK) {
            launch(reinterpret_cast<NMITEMACTIVATE *>(l)->iItem);
            return TRUE;
        }
        if (n->code == LVN_ITEMCHANGED) {
            syncLaunch();
            return TRUE;
        }
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(w), notification = HIWORD(w);
        if (id == SearchBox && notification == EN_CHANGE) {
            filter();
            return TRUE;
        }
        if (id == FolderButton) {
            configureLibraryFolder();
            return TRUE;
        }
        if (id == Recursive) {
            includeSubfolders = IsDlgButtonChecked(h, Recursive) == BST_CHECKED;
            settingsSaved = writePrefs();
            scanLibrary();
            return TRUE;
        }
        if (id == RefreshButton) {
            scanLibrary();
            return TRUE;
        }
        if (id == Launch || id == IDOK) {
            launchSelected();
            return TRUE;
        }
        if (id == OpenFile) {
            runAction(Open);
            return TRUE;
        }
        if (id == ResumeDemo) {
            if (runningGame)
                showLibrary(false);
            else
                runAction(Demo);
            return TRUE;
        }
        if (id == IDCANCEL) {
            if (runningGame)
                showLibrary(false);
            return TRUE;
        }
        break;
    }
    case WM_DESTROY:
        scanner.stop();
        DeleteObject(paperBrush);
        paperBrush = nullptr;
        libraryPanel = nullptr;
        return TRUE;
    }
    return FALSE;
}
} // namespace
bool createLibrary(HFONT font, int dpi) {
    headingFont = font;
    panelDpi = dpi;
    paperBrush = CreateSolidBrush(RGB(245, 243, 234));
    return CreateDialogParamW(appInstance, MAKEINTRESOURCEW(102), mainWin, panelProc, 0) != nullptr;
}
void scanLibrary() {
    if (!libraryPanel)
        return;
    const auto path = rootFolder();
    SetWindowTextW(control(FolderLabel), path.c_str());
    listing = {};
    filtered.clear();
    busy = scanner.request(libraryPanel, path, includeSubfolders);
    if (!busy)
        listing.error = ERROR_NO_SYSTEM_RESOURCES;
    filter();
}
void configureLibraryFolder() {
    if (DialogBoxParamW(appInstance, MAKEINTRESOURCEW(103), mainWin, folderProc, 0) == IDOK) {
        settingsSaved = writePrefs();
        SetWindowTextW(control(SearchBox), L"");
        scanLibrary();
        focusLibrary();
    }
}
void arrangeLibrary(bool visible, int footerHeight) {
    if (!libraryPanel)
        return;
    RECT r{};
    GetClientRect(mainWin, &r);
    SetWindowTextW(control(ResumeDemo), runningGame ? L"返回当前游戏" : L"试玩《拾星》");
    MoveWindow(libraryPanel, 0, 0, r.right, std::max<LONG>(0, r.bottom - footerHeight), TRUE);
    ShowWindow(libraryPanel, visible ? SW_SHOWNA : SW_HIDE);
}
void focusLibrary() {
    SetFocus(control(SearchBox));
}
bool libraryTextKey(const MSG &msg) {
    if (msg.hwnd != control(SearchBox))
        return false;
    const int mods = modifiers();
    if (mods == (MOD_CONTROL | MOD_ALT))
        return true;
    if (mods & MOD_CONTROL)
        return !(mods & (MOD_ALT | MOD_WIN)) &&
               (msg.wParam == 'A' || msg.wParam == 'X' || msg.wParam == 'C' || msg.wParam == 'V' ||
                msg.wParam == 'Z' || msg.wParam == VK_BACK || msg.wParam == VK_LEFT || msg.wParam == VK_RIGHT);
    if (mods & (MOD_ALT | MOD_WIN))
        return false;
    return (msg.wParam >= VK_SPACE && msg.wParam <= VK_DIVIDE) ||
           (msg.wParam >= VK_OEM_1 && msg.wParam <= VK_OEM_102) || msg.wParam == VK_BACK ||
           msg.wParam == VK_PROCESSKEY || msg.wParam == VK_PACKET;
}
bool libraryNavigation(MSG &m) {
    if (!libraryPanel || !IsWindowVisible(libraryPanel) ||
        (m.hwnd != libraryPanel && !IsChild(libraryPanel, m.hwnd)))
        return false;
    if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN &&
        (m.hwnd == control(SearchBox) || m.hwnd == control(Games))) {
        if (!(m.lParam & (1ll << 30)))
            launchSelected();
        return true;
    }
    if (m.message == WM_KEYDOWN && m.wParam == VK_DOWN && m.hwnd == control(SearchBox)) {
        SetFocus(control(Games));
        return true;
    }
    if (m.message == WM_KEYDOWN && m.wParam == 'A' && m.hwnd == control(SearchBox) && modifiers() == MOD_CONTROL) {
        SendMessageW(m.hwnd, EM_SETSEL, 0, -1);
        return true;
    }
    return IsDialogMessageW(libraryPanel, &m) != FALSE;
}
