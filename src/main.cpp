// ============================================================================
//  应用启动器 - 便携式快捷方式启动器 (单文件，免安装，不写注册表)
//  原生 Win32 + GDI+，静态链接，无运行库依赖
// ============================================================================
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <ole2.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

using namespace Gdiplus;
using std::wstring;
using std::vector;

// ---------------------------------------------------------------- 全局常量 --
static const wchar_t* KWND       = L"AppLauncherMainWnd";
static const wchar_t* KWND_DETAIL= L"AppLauncherDetailWnd";
static const wchar_t* KDATA      = L"启动器列表.txt";
static const wchar_t* KSHORTCUT  = L"应用启动器.lnk";
static const wchar_t* KLINKCACHE = L"_links";
static const wchar_t* KTITLE     = L"应用启动器";

static HINSTANCE g_hInst = nullptr;
static HWND      g_hwnd  = nullptr;

static wstring g_exePath, g_exeDir, g_dataPath;
static int     g_dpi = 96;
static bool    g_sortByName = true;
static bool    g_quitting = false;
static wstring g_statusMsg;      // 状态栏临时提示（几秒后自动消失）

// 自检/截图用
static wstring g_winShotPath;
static int     g_testDetail = -1;
static int     g_testLaunch = -1;
static int     g_testToDesktop = -1;
static bool    g_captureDetail = false;
static void CaptureWindowTo(HWND h, const wstring& path);

static inline float S()  { return g_dpi / 96.0f; }
static inline int   Sc(double v) { return (int)lround(v * g_dpi / 96.0); }
static inline Color C(BYTE r, BYTE g, BYTE b, BYTE a = 255) { return Color(a, r, g, b); }

// 主题色
static const Color kBg        = C(237, 240, 246);
static const Color kCard      = C(255, 255, 255);
static const Color kCardHover = C(238, 245, 255);
static const Color kCardPress = C(230, 239, 255);
static const Color kBorder    = C(227, 231, 240);
static const Color kBorderHov = C(163, 196, 255);
static const Color kAccent    = C(46, 106, 235);
static const Color kAccentHov = C(68, 125, 244);
static const Color kAccentPrs = C(36, 88, 205);
static const Color kTitle     = C(28, 32, 40);
static const Color kText      = C(42, 47, 58);
static const Color kMuted     = C(125, 133, 146);
static const Color kFaint     = C(158, 165, 176);
static const Color kLine      = C(235, 237, 243);

// 窗口内控件 ID
enum { HT_NONE = 0, HT_CARD = 1000, HT_IMPORT = 2001, HT_MIN = 2002, HT_CLOSE = 2003 };

// ---------------------------------------------------------------- 数据结构 --
struct Entry {
    wstring file;      // 源路径（.lnk/.exe/.url）；可能已被用户删除
    wstring name;      // 显示名（与资源管理器一致：去掉 .lnk）
    wstring target;    // 真实目标路径（持久化：源快捷方式被删后仍靠它启动）
    wstring args;      // 命令行参数
    wstring workdir;   // 起始位置
    wstring desc;      // 说明
    wstring iconloc;   // 图标位置
    bool    isLink = false;   // 来源是快捷方式
    bool    runAs = false;    // 源快捷方式要求「以管理员身份运行」
    bool    owned = false;    // file 是本程序复制到 _links 缓存里的副本
    Bitmap* bmp = nullptr;
};

static vector<Entry> g_items;

// 布局与交互状态
struct Ui {
    int W = 520, H = 400;
    int headerH = 56, footerH = 30, padX = 18, padTop = 10;
    int cardW = 104, cardH = 104, gapX = 10, gapY = 10;
    int cols = 3, rows = 1, gridTop = 0, gridLeft = 0;
    int contentH = 0, scrollY = 0, maxScroll = 0;
    int hoverCard = -1, pressCard = -1;
    int hoverBtn = 0;          // HT_IMPORT / HT_MIN / HT_CLOSE
    int pressBtn = 0;
    bool dragging = false;
    POINT dragStart{};
    RECT  dragRect{};
    POINT pressPt{};           // 在卡片上按下时的屏幕坐标（判断是否拖出）
    RectF rImport, rMin, rClose;
} g_ui;

// 字体
static FontFamily* g_fam = nullptr;
static Font *g_fTitle=nullptr, *g_fSub=nullptr, *g_fName=nullptr, *g_fBtn=nullptr,
            *g_fFoot=nullptr, *g_fEmpty=nullptr, *g_fEmpty2=nullptr,
            *g_fDlgTitle=nullptr, *g_fDlgLabel=nullptr, *g_fDlgVal=nullptr;

// ---------------------------------------------------------------- 路径工具 --
static wstring DirOf(const wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return (i == wstring::npos) ? wstring() : p.substr(0, i);
}
static wstring ExtOf(const wstring& p) {
    size_t d = p.find_last_of(L'\\'); size_t i = p.find_last_of(L'.');
    if (i == wstring::npos || (d != wstring::npos && i < d)) return L"";
    return p.substr(i);
}
static wstring BaseNoExt(const wstring& p) {
    size_t d = p.find_last_of(L'\\');
    wstring fn = (d == wstring::npos) ? p : p.substr(d + 1);
    size_t i = fn.find_last_of(L'.');
    if (i != wstring::npos && i > 0) fn = fn.substr(0, i);
    return fn;
}
static bool FileExists(const wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static wstring DisplayName(const wstring& path) {
    wstring n = BaseNoExt(path);
    if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".exe") == 0) n.resize(n.size() - 4);
    if (n.empty()) n = path;
    return n;
}

static wstring ExpandEnv(const wstring& s) {
    if (s.find(L'%') == wstring::npos) return s;
    wchar_t buf[32768];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, 32768);
    return (n > 0 && n < 32768) ? wstring(buf) : s;
}

// 列表文件以 TAB 分隔字段，写入前把字段里的 TAB/换行换成空格
// （Windows 文件名本身不允许这些字符，只有命令行参数可能出现）
static wstring SanitizeField(const wstring& s) {
    wstring o;
    o.reserve(s.size());
    for (wchar_t c : s) o.push_back((c == L'\t' || c == L'\r' || c == L'\n') ? L' ' : c);
    return o;
}

static vector<wstring> SplitTabs(const wstring& line) {
    vector<wstring> out;
    size_t pos = 0;
    while (true) {
        size_t t = line.find(L'\t', pos);
        if (t == wstring::npos) { out.push_back(line.substr(pos)); break; }
        out.push_back(line.substr(pos, t - pos));
        pos = t + 1;
    }
    return out;
}

// 相对本程序目录的条目只写文件名，整个文件夹搬走后依然可用
static wstring RelPathFor(const wstring& full) {
    wstring d = DirOf(full);
    if (!d.empty() && _wcsicmp(d.c_str(), g_exeDir.c_str()) == 0) return full.substr(d.size() + 1);
    return full;
}

static wstring AbsPathFor(const wstring& p) {
    if (p.size() > 2 && p[1] != L':' && p.find(L'\\') == wstring::npos)
        return g_exeDir + L"\\" + p;
    return p;
}

// 在注册表 App Paths 里按 exe 名重新定位（程序被移动/重装后的自愈手段）
static bool TryAppPaths(const wstring& exeName, wstring& outPath) {
    if (exeName.empty()) return false;
    struct Root { HKEY h; const wchar_t* sub; };
    const Root roots[] = {
        { HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\App Paths" },
    };
    for (const auto& r : roots) {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(r.h, r.sub, 0, KEY_READ | KEY_WOW64_64KEY, &hk) != ERROR_SUCCESS) continue;
        HKEY sub = nullptr;
        if (RegOpenKeyExW(hk, exeName.c_str(), 0, KEY_READ, &sub) == ERROR_SUCCESS) {
            wchar_t buf[2048];
            DWORD n = sizeof(buf), type = 0;
            if (RegQueryValueExW(sub, nullptr, nullptr, &type, (LPBYTE)buf, &n) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ)) {
                wstring v = buf;
                RegCloseKey(sub);
                RegCloseKey(hk);
                if (v.size() >= 2 && v.front() == L'"' && v.back() == L'"') v = v.substr(1, v.size() - 2);
                v = ExpandEnv(v);
                if (FileExists(v)) { outPath = v; return true; }
                continue;
            }
            RegCloseKey(sub);
        }
        RegCloseKey(hk);
    }
    return false;
}

// ------------------------------------------------------------ 文本文件读写 --
static bool ReadTextFile(const wstring& path, wstring& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
    if (sz.QuadPart > 16 * 1024 * 1024) { CloseHandle(h); return false; }
    std::string data((size_t)sz.QuadPart, '\0');
    DWORD read = 0;
    if (!data.empty()) ReadFile(h, &data[0], (DWORD)data.size(), &read, nullptr);
    CloseHandle(h);
    data.resize(read);
    size_t off = 0;
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) off = 3;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, data.data() + off, (int)(data.size() - off), nullptr, 0);
    std::wstring w(wlen, L'\0');
    if (wlen > 0) MultiByteToWideChar(CP_UTF8, 0, data.data() + off, (int)(data.size() - off), &w[0], wlen);
    out = w;
    return true;
}

static bool WriteTextFile(const wstring& path, const wstring& text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string data;
    data.reserve(n + 3);
    data += "\xEF\xBB\xBF";
    if (n > 0) {
        data.resize((size_t)n + 3);
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &data[3], n, nullptr, nullptr);
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    WriteFile(h, data.data(), (DWORD)data.size(), &wr, nullptr);
    CloseHandle(h);
    return true;
}

// ------------------------------------------------------- 快捷方式属性解析 --
static bool ResolveLink(Entry& e) {
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, (void**)&psl)))
        return false;

    bool ok = false;
    IPersistFile* ppf = nullptr;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
        if (SUCCEEDED(ppf->Load(e.file.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE))) {
            wchar_t buf[MAX_PATH * 2 + 8];
            WIN32_FIND_DATAW fd{};
            buf[0] = 0;
            if (SUCCEEDED(psl->GetPath(buf, MAX_PATH * 2, &fd, SLGP_UNCPRIORITY)) && buf[0])
                e.target = ExpandEnv(buf);
            if (e.target.empty()) {
                buf[0] = 0;
                if (SUCCEEDED(psl->GetPath(buf, MAX_PATH * 2, &fd, SLGP_RAWPATH)) && buf[0])
                    e.target = ExpandEnv(buf);
            }
            buf[0] = 0;
            if (SUCCEEDED(psl->GetArguments(buf, MAX_PATH * 2))) e.args = buf;
            buf[0] = 0;
            if (SUCCEEDED(psl->GetWorkingDirectory(buf, MAX_PATH * 2))) e.workdir = ExpandEnv(buf);
            buf[0] = 0;
            if (SUCCEEDED(psl->GetDescription(buf, MAX_PATH * 2))) e.desc = buf;
            buf[0] = 0;
            int iconIdx = 0;
            if (SUCCEEDED(psl->GetIconLocation(buf, MAX_PATH * 2, &iconIdx)) && buf[0])
                e.iconloc = ExpandEnv(buf);
            // 「以管理员身份运行」标记：源快捷方式删掉后要靠它继续提权启动
            IShellLinkDataList* dl = nullptr;
            if (SUCCEEDED(psl->QueryInterface(IID_IShellLinkDataList, (void**)&dl))) {
                DWORD flags = 0;
                if (SUCCEEDED(dl->GetFlags(&flags)) && (flags & SLDF_RUNAS_USER)) e.runAs = true;
                dl->Release();
            }
            ok = true;
        }
        ppf->Release();
    }
    psl->Release();
    return ok;
}

// ------------------------------------------------------------ 图标 -> 位图 --
static Bitmap* IconToBitmap(HICON hIcon, int outSize) {
    ICONINFO ii{};
    if (!GetIconInfo(hIcon, &ii)) return nullptr;
    if (!ii.hbmColor) {
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        return nullptr;
    }
    BITMAP bm{};
    GetObject(ii.hbmColor, sizeof(bm), &bm);
    int w = bm.bmWidth, h = bm.bmHeight;
    if (w <= 0 || h <= 0) {
        DeleteObject(ii.hbmColor); DeleteObject(ii.hbmMask);
        return nullptr;
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    vector<BYTE> px((size_t)w * h * 4, 0);
    HDC hdc = GetDC(nullptr);
    int lines = GetDIBits(hdc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, hdc);
    if (lines <= 0) {
        DeleteObject(ii.hbmColor); DeleteObject(ii.hbmMask);
        return nullptr;
    }
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);

    bool hasAlpha = false;
    for (size_t i = 3; i < px.size(); i += 4) if (px[i]) { hasAlpha = true; break; }
    if (!hasAlpha) for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;

    Bitmap* src = new Bitmap(w, h, PixelFormat32bppARGB);
    {
        Rect r(0, 0, w, h);
        BitmapData bd{};
        if (src->LockBits(&r, ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Ok) {
            for (int y = 0; y < h; ++y)
                memcpy((BYTE*)bd.Scan0 + (size_t)y * bd.Stride, px.data() + (size_t)y * w * 4, (size_t)w * 4);
            src->UnlockBits(&bd);
        }
    }
    if (outSize <= 0 || (outSize == w && outSize == h)) return src;

    Bitmap* dst = new Bitmap(outSize, outSize, PixelFormat32bppARGB);
    {
        Graphics g(dst);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.SetSmoothingMode(SmoothingModeHighQuality);
        g.DrawImage(src, 0, 0, outSize, outSize);
    }
    delete src;
    return dst;
}

static void LoadEntryIcon(Entry& e) {
    HICON hi = nullptr;

    // 1) 快捷方式指定的图标
    if (!e.iconloc.empty()) {
        wstring p = e.iconloc;
        int idx = 0;
        size_t comma = p.rfind(L',');
        if (comma != wstring::npos) {
            idx = _wtoi(p.c_str() + comma + 1);
            p = p.substr(0, comma);
        }
        if (!p.empty()) {
            HICON lg = nullptr;
            UINT n = ExtractIconExW(p.c_str(), idx, &lg, nullptr, 1);
            if (n > 0 && lg) hi = lg;
        }
    }
    // 2) 目标程序自带的图标
    if (!hi && !e.target.empty() && GetFileAttributesW(e.target.c_str()) != INVALID_FILE_ATTRIBUTES) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(e.target.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON))
            hi = sfi.hIcon;
    }
    // 3) 外壳图标兜底
    if (!hi) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(e.file.c_str(), 0, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES))
            hi = sfi.hIcon;
        if (!hi && SHGetFileInfoW(e.file.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON))
            hi = sfi.hIcon;
    }
    if (hi) {
        e.bmp = IconToBitmap(hi, Sc(46));
        DestroyIcon(hi);
    }
}

// ---------------------------------------------------------------- 数据管理 --
static void SortItems() {
    if (!g_sortByName) return;
    std::stable_sort(g_items.begin(), g_items.end(), [](const Entry& a, const Entry& b) {
        return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
    });
}

static bool IsSelfTarget(const wstring& target) {
    if (target.empty()) return false;
    return _wcsicmp(target.c_str(), g_exePath.c_str()) == 0;
}

// 条目当前还能不能启动：目标在，或者源文件还在
static bool EntryCanLaunch(const Entry& e) {
    if (!e.target.empty() && FileExists(e.target)) return true;
    if (!e.file.empty() && FileExists(e.file)) return true;
    return false;
}

// 源快捷方式已被用户删除（但目标还在，属于可自愈状态）
static bool EntrySourceGone(const Entry& e) {
    return e.isLink && !e.file.empty() && !FileExists(e.file);
}

// 把 .lnk 复制到程序目录下的 _links 缓存：应用商店(UWP)一类没有目标路径的
// 快捷方式只有靠副本才能脱离源文件独立工作
static bool CacheLink(const wstring& src, wstring& outPath) {
    wstring dir = g_exeDir + L"\\" + KLINKCACHE;
    CreateDirectoryW(dir.c_str(), nullptr);
    wstring dst = dir + L"\\" + BaseNoExt(src) + L".lnk";
    if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) return false;
    outPath = dst;
    return true;
}

static bool BuildEntryFromPath(const wstring& path, Entry& e, bool allowMissing = false) {
    if (!FileExists(path)) {
        if (!allowMissing) return false;
        e.file = path;
        e.name = DisplayName(path);
        return true;
    }
    e.file = path;
    wstring ext = ExtOf(path);
    if (_wcsicmp(ext.c_str(), L".lnk") == 0) {
        e.isLink = true;
        ResolveLink(e);
        if (IsSelfTarget(e.target)) return false;   // 不收录指向自己的快捷方式
        if (e.target.empty()) {
            // 没有目标路径（UWP / 特殊链接）：留一份副本，彻底摆脱对源文件的依赖
            wstring cached;
            if (CacheLink(path, cached)) { e.file = cached; e.owned = true; }
        }
    } else {
        e.target = path;
        e.workdir = DirOf(path);
    }
    e.name = DisplayName(path);
    return true;
}

// 列表文件 v2：每行一条，字段以 TAB 分隔
//   2 | 显示名 | 目标路径 | 命令行参数 | 起始位置 | 图标位置 | 源路径 | 说明
// 源路径只是「出处」，删掉桌面上的原始快捷方式不影响启动；
// 目标路径才是真正的启动依据。
static void SaveData() {
    wstring out;
    out += L"# 应用启动器 · 列表文件 v2\r\n";
    out += L"# 字段以 TAB 分隔：显示名 / 目标 / 参数 / 起始位置 / 图标 / 源路径 / 说明\r\n";
    out += L"# 源路径只是出处，删除后仍会按「目标」直接启动；可手工编辑\r\n";
    out += g_sortByName ? L"# sort=name\r\n" : L"# sort=added\r\n";
    for (size_t i = 0; i < g_items.size(); ++i) {
        Entry& e = g_items[i];
        out += L"2\t";
        out += SanitizeField(e.name);       out += L"\t";
        out += SanitizeField(e.target);     out += L"\t";
        out += SanitizeField(e.args);       out += L"\t";
        out += SanitizeField(e.workdir);    out += L"\t";
        out += SanitizeField(e.iconloc);    out += L"\t";
        out += SanitizeField(RelPathFor(e.file)); out += L"\t";
        out += SanitizeField(e.desc);
        out += L"\r\n";
    }
    WriteTextFile(g_dataPath, out);
}

static void RefreshIcons() {
    for (auto& e : g_items) {
        if (e.bmp) { delete e.bmp; e.bmp = nullptr; }
        LoadEntryIcon(e);
    }
}

static void Layout(bool center);

static bool AddPaths(const vector<wstring>& paths, bool silent) {
    int added = 0;
    for (const auto& p : paths) {
        Entry e;
        if (!BuildEntryFromPath(p, e)) continue;
        // 去重按「目标 + 参数」判定：桌面和开始菜单各有一个快捷方式指向同一程序时，
        // 不应该出现两条
        bool dup = false;
        for (const auto& it : g_items) {
            if (!e.target.empty() && !it.target.empty()) {
                if (_wcsicmp(e.target.c_str(), it.target.c_str()) == 0 &&
                    _wcsicmp(e.args.c_str(), it.args.c_str()) == 0) { dup = true; break; }
            } else if (_wcsicmp(it.file.c_str(), p.c_str()) == 0) {
                dup = true; break;
            }
        }
        if (dup) continue;
        g_items.push_back(e);
        ++added;
    }
    if (added > 0) {
        SortItems();
        RefreshIcons();
        Layout(false);
        SaveData();
        InvalidateRect(g_hwnd, nullptr, FALSE);
    } else if (!silent) {
        MessageBoxW(g_hwnd, L"所选文件已在列表中，或不是有效的快捷方式。",
                    KTITLE, MB_OK | MB_ICONINFORMATION);
    }
    return added > 0;
}

static void ScanExeFolder() {
    vector<wstring> found;
    const wchar_t* pats[] = { L"\\*.lnk", L"\\*.url" };
    for (const wchar_t* pat : pats) {
        wstring search = g_exeDir + pat;
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(search.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            wstring full = g_exeDir + L"\\" + fd.cFileName;
            if (_wcsicmp(fd.cFileName, KSHORTCUT) == 0) continue;
            found.push_back(full);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    AddPaths(found, true);
}

static void LoadData() {
    wstring txt;
    if (!ReadTextFile(g_dataPath, txt)) {
        ScanExeFolder();
        SaveData();
        return;
    }
    bool upgraded = false;   // 是否需要把旧格式写回新格式
    size_t pos = 0;
    while (pos <= txt.size()) {
        size_t nl = txt.find(L'\n', pos);
        wstring line = (nl == wstring::npos) ? txt.substr(pos) : txt.substr(pos, nl - pos);
        pos = (nl == wstring::npos) ? txt.size() + 1 : nl + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n' || line.back() == L' ')) line.pop_back();
        while (!line.empty() && line.front() == L' ') line.erase(line.begin());
        if (line.empty()) continue;
        if (line[0] == L'#') {
            if (line.find(L"sort=added") != wstring::npos) g_sortByName = false;
            continue;
        }

        if (line.rfind(L"2\t", 0) == 0) {
            // ---- v2：直接使用已解析好的启动配方，不再依赖源快捷方式 ----
            vector<wstring> f = SplitTabs(line);
            if (f.size() < 7) continue;
            Entry e;
            e.name    = f[1];
            e.target  = f[2];
            e.args    = f[3];
            e.workdir = f[4];
            e.iconloc = f[5];
            e.file    = AbsPathFor(f[6]);
            e.desc    = (f.size() > 7) ? f[7] : L"";
            e.isLink  = (_wcsicmp(ExtOf(e.file).c_str(), L".lnk") == 0);
            if (e.target.empty() && e.file.empty()) continue;
            if (IsSelfTarget(e.target)) continue;
            g_items.push_back(e);
        } else {
            // ---- v1 旧格式：一行一个路径，现场解析后升级 ----
            wstring p = AbsPathFor(line);
            Entry e;
            if (!BuildEntryFromPath(p, e, true)) continue;   // 指向自己，跳过
            if (e.target.empty() && !FileExists(p)) {
                // 源文件已经不在了：按名字去注册表 App Paths 里找一次
                wstring guess = BaseNoExt(p);
                if (ExtOf(guess).empty()) guess += L".exe";
                wstring found;
                if (TryAppPaths(guess, found)) {
                    e.target = found;
                    e.workdir = DirOf(found);
                }
            }
            upgraded = true;
            g_items.push_back(e);
        }
    }
    SortItems();
    RefreshIcons();
    if (upgraded) SaveData();   // 旧格式原地升级为 v2
}

// ------------------------------------------------------------ 生成主快捷方式 --
static void EnsureSelfShortcut() {
    wstring lnk = g_exeDir + L"\\" + KSHORTCUT;
    if (FileExists(lnk)) return;
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, (void**)&psl)))
        return;
    psl->SetPath(g_exePath.c_str());
    psl->SetWorkingDirectory(g_exeDir.c_str());
    psl->SetDescription(L"便携式快捷方式启动器");
    wstring icon = g_exePath + L",0";
    psl->SetIconLocation(icon.c_str(), 0);
    IPersistFile* ppf = nullptr;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
        ppf->Save(lnk.c_str(), TRUE);
        ppf->Release();
    }
    psl->Release();
}

// ---------------------------------------------------------------- 字体准备 --
static void BuildFonts() {
    if (g_fam) { delete g_fam; g_fam = nullptr; }
    g_fam = new FontFamily(L"Microsoft YaHei UI");
    if (!g_fam->IsAvailable()) {
        delete g_fam;
        g_fam = new FontFamily(L"Microsoft YaHei");
        if (!g_fam->IsAvailable()) {
            delete g_fam;
            g_fam = new FontFamily(L"Segoe UI");
        }
    }
    auto mk = [](Font*& f, double px, int style) {
        if (f) { delete f; f = nullptr; }
        f = new Font(g_fam, (REAL)(px * S()), style, UnitPixel);
    };
    mk(g_fTitle,     19.0, FontStyleRegular);
    mk(g_fSub,       11.5, FontStyleRegular);
    mk(g_fName,      12.0, FontStyleRegular);
    mk(g_fBtn,       12.0, FontStyleRegular);
    mk(g_fFoot,      11.0, FontStyleRegular);
    mk(g_fEmpty,     14.5, FontStyleRegular);
    mk(g_fEmpty2,    11.5, FontStyleRegular);
    mk(g_fDlgTitle,  15.0, FontStyleRegular);
    mk(g_fDlgLabel,  11.5, FontStyleRegular);
    mk(g_fDlgVal,    12.0, FontStyleRegular);
}

// ---------------------------------------------------------------- 布局计算 --
static void Layout(bool center) {
    int n = (int)g_items.size();
    int cardW = Sc(106), cardH = Sc(106), gapX = Sc(10), gapY = Sc(10);
    int padX = Sc(18), padTop = Sc(10), headerH = Sc(56), footerH = Sc(30);

    int cols;
    if (n <= 0) cols = 3;
    else {
        cols = (int)ceil(sqrt((double)n));
        if (cols < 3) cols = 3;
        if (cols > 7) cols = 7;
    }
    int rows = (n > 0) ? (n + cols - 1) / cols : 1;

    int gridW = cols * cardW + (cols - 1) * gapX;
    int minW = Sc(470);
    int W = std::max(minW, gridW + 2 * padX);
    int gridH = rows * cardH + (rows - 1) * gapY;
    int H = headerH + padTop + gridH + padTop + footerH;

    RECT wa{ 0, 0, 1920, 1080 };
    HMONITOR mon = MonitorFromWindow(g_hwnd ? g_hwnd : GetForegroundWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (GetMonitorInfoW(mon, &mi)) wa = mi.rcWork;
    int maxH = (int)((wa.bottom - wa.top) * 0.88);
    int maxW = (int)((wa.right - wa.left) * 0.94);
    if (W > maxW) W = maxW;
    if (H > maxH) H = maxH;

    g_ui.W = W; g_ui.H = H;
    g_ui.headerH = headerH; g_ui.footerH = footerH;
    g_ui.padX = padX; g_ui.padTop = padTop;
    g_ui.cardW = cardW; g_ui.cardH = cardH;
    g_ui.gapX = gapX; g_ui.gapY = gapY;
    g_ui.cols = cols; g_ui.rows = rows;
    g_ui.gridLeft = (W - gridW) / 2;
    if (g_ui.gridLeft < padX) g_ui.gridLeft = padX;
    g_ui.gridTop = headerH + padTop;
    g_ui.contentH = gridH + 2 * padTop;

    int viewport = H - headerH - footerH;
    g_ui.maxScroll = std::max(0, g_ui.contentH - viewport);
    if (g_ui.scrollY > g_ui.maxScroll) g_ui.scrollY = g_ui.maxScroll;
    if (g_ui.scrollY < 0) g_ui.scrollY = 0;

    // 头部按钮位置
    float bw = Sc(84), bh = Sc(28), gap = Sc(4);
    float closeW = Sc(30);
    g_ui.rClose = RectF((REAL)(W - padX - closeW), (REAL)Sc(14), (REAL)closeW, (REAL)bh);
    g_ui.rMin   = RectF((REAL)(W - padX - closeW - gap - closeW), (REAL)Sc(14), (REAL)closeW, (REAL)bh);
    g_ui.rImport= RectF((REAL)(W - padX - closeW * 2 - gap * 2 - Sc(8) - bw), (REAL)Sc(14), (REAL)bw, (REAL)bh);

    if (g_hwnd) {
        int x = 0, y = 0;
        if (center) {
            x = wa.left + ((wa.right - wa.left) - W) / 2;
            y = wa.top + ((wa.bottom - wa.top) - H) / 2 - Sc(20);
            if (y < wa.top) y = wa.top;
        } else {
            RECT r{}; GetWindowRect(g_hwnd, &r);
            x = r.left; y = r.top;
        }
        SetWindowPos(g_hwnd, nullptr, x, y, W, H, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// ---------------------------------------------------------------- 绘制工具 --
static void AddRound(GraphicsPath& p, const RectF& r, float rad) {
    float d = rad * 2;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}

static void FillRound(Graphics& g, const RectF& r, float rad, const Color& c) {
    GraphicsPath p; AddRound(p, r, rad);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}

static void StrokeRound(Graphics& g, const RectF& r, float rad, const Color& c, float w = 1.0f) {
    RectF rr(r.X + 0.5f, r.Y + 0.5f, r.Width - 1.0f, r.Height - 1.0f);
    GraphicsPath p; AddRound(p, rr, rad);
    Pen pen(c, w);
    g.DrawPath(&pen, &p);
}

static void DrawString1(Graphics& g, const wstring& s, const RectF& r, Font* f,
                        const Color& c, StringAlignment al = StringAlignmentNear,
                        bool ellipsis = true) {
    StringFormat sf;
    sf.SetAlignment(al);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    if (ellipsis) sf.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush b(c);
    g.DrawString(s.c_str(), (INT)s.size(), f, r, &sf, &b);
}

static void DrawBtn(Graphics& g, const RectF& r, const wstring& text, bool accent, bool hover, bool press) {
    float rad = Sc(8);
    if (accent) {
        Color c = press ? kAccentPrs : (hover ? kAccentHov : kAccent);
        FillRound(g, r, rad, c);
        SolidBrush b(C(255, 255, 255));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        sf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(text.c_str(), (INT)text.size(), g_fBtn, r, &sf, &b);
    } else {
        if (hover || press) FillRound(g, r, rad, press ? C(226, 230, 238) : C(235, 238, 244));
        SolidBrush b(C(70, 78, 92));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        sf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(text.c_str(), (INT)text.size(), g_fBtn, r, &sf, &b);
    }
}

static void DrawMinGlyph(Graphics& g, const RectF& r, bool hover) {
    float rad = Sc(8);
    if (hover) FillRound(g, r, rad, C(235, 238, 244));
    Pen pen(C(80, 88, 102), 1.2f * S());
    float w = Sc(10);
    float cy = r.Y + r.Height / 2;
    g.DrawLine(&pen, (REAL)(r.X + (r.Width - w) / 2), (REAL)cy, (REAL)(r.X + (r.Width + w) / 2), (REAL)cy);
}

static void DrawCloseGlyph(Graphics& g, const RectF& r, bool hover) {
    float rad = Sc(8);
    if (hover) FillRound(g, r, rad, C(238, 90, 84));
    Pen pen(hover ? C(255, 255, 255) : C(80, 88, 102), 1.2f * S());
    float w = Sc(9);
    float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2;
    g.DrawLine(&pen, (REAL)(cx - w / 2), (REAL)(cy - w / 2), (REAL)(cx + w / 2), (REAL)(cy + w / 2));
    g.DrawLine(&pen, (REAL)(cx + w / 2), (REAL)(cy - w / 2), (REAL)(cx - w / 2), (REAL)(cy + w / 2));
}

static void DrawPlusGlyph(Graphics& g, RectF r, const Color& c) {
    Pen pen(c, 1.5f * S());
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
    float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2, w = Sc(5);
    g.DrawLine(&pen, (REAL)(cx - w), (REAL)cy, (REAL)(cx + w), (REAL)cy);
    g.DrawLine(&pen, (REAL)cx, (REAL)(cy - w), (REAL)cx, (REAL)(cy + w));
}

// ---------------------------------------------------------------- 内容绘制 --
static void DrawCard(Graphics& g, int i, const RectF& r) {
    Entry& e = g_items[i];
    bool hov = (g_ui.hoverCard == i);
    bool prs = (g_ui.pressCard == i);
    bool alive = EntryCanLaunch(e);

    Color fill = prs ? kCardPress : (hov ? kCardHover : kCard);
    Color border = (hov || prs) ? kBorderHov : kBorder;
    FillRound(g, r, Sc(10), fill);
    StrokeRound(g, r, Sc(10), border);

    float iconS = (float)Sc(46);
    float ix = r.X + (r.Width - iconS) / 2;
    float iy = r.Y + Sc(13);
    if (e.bmp) g.DrawImage(e.bmp, RectF(ix, iy, iconS, iconS));

    RectF tr(r.X + Sc(7), iy + iconS + Sc(7), r.Width - Sc(14), Sc(31));
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentNear);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    sf.SetFormatFlags(StringFormatFlagsLineLimit);
    SolidBrush b(alive ? (hov ? C(20, 60, 160) : kText) : kFaint);
    g.DrawString(e.name.c_str(), (INT)e.name.size(), g_fName, tr, &sf, &b);
}

static void PaintContent(Graphics& g, int W, int H) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    SolidBrush bg(kBg);
    g.FillRectangle(&bg, 0, 0, W, H);
    {
        Pen edge(C(214, 220, 232), 1.0f);
        g.DrawRectangle(&edge, RectF(0.5f, 0.5f, (REAL)(W - 1), (REAL)(H - 1)));
    }

    // ---- 顶部标题 ----
    RectF rt((REAL)g_ui.padX, (REAL)Sc(11), (REAL)(W - g_ui.padX * 2 - Sc(200)), (REAL)Sc(24));
    DrawString1(g, KTITLE, rt, g_fTitle, kTitle);

    wchar_t sub[128];
    swprintf(sub, 128, L"%d 个快捷方式", (int)g_items.size());
    RectF rs((REAL)g_ui.padX, (REAL)Sc(33), (REAL)Sc(240), (REAL)Sc(16));
    DrawString1(g, sub, rs, g_fSub, kMuted);

    // ---- 导入按钮 ----
    {
        RectF rb = g_ui.rImport;
        bool hv = (g_ui.hoverBtn == HT_IMPORT), pr = (g_ui.pressBtn == HT_IMPORT && hv);
        float rad = Sc(8);
        FillRound(g, rb, rad, pr ? kAccentPrs : (hv ? kAccentHov : kAccent));
        RectF plus(rb.X + Sc(10), rb.Y, (REAL)Sc(16), rb.Height);
        DrawPlusGlyph(g, plus, C(255, 255, 255));
        RectF txt(rb.X + Sc(24), rb.Y, rb.Width - Sc(30), rb.Height);
        DrawString1(g, L"导入", txt, g_fBtn, C(255, 255, 255));
    }

    DrawMinGlyph(g, g_ui.rMin, g_ui.hoverBtn == HT_MIN);
    DrawCloseGlyph(g, g_ui.rClose, g_ui.hoverBtn == HT_CLOSE);

    // ---- 分隔线 ----
    {
        Pen pen(kLine, 1.0f);
        g.DrawLine(&pen, (REAL)0, (REAL)(g_ui.headerH - 1), (REAL)W, (REAL)(g_ui.headerH - 1));
    }

    // ---- 网格 ----
    RectF gridClip(0, (REAL)g_ui.headerH, (REAL)W, (REAL)(H - g_ui.headerH - g_ui.footerH));
    g.SetClip(gridClip);

    if (g_items.empty()) {
        float cy = g_ui.headerH + (H - g_ui.headerH - g_ui.footerH) / 2.0f;
        RectF r1(0, (REAL)(cy - Sc(26)), (REAL)W, (REAL)Sc(24));
        DrawString1(g, L"这里还没有快捷方式", r1, g_fEmpty, kMuted, StringAlignmentCenter);
        RectF r2(0, (REAL)(cy + Sc(2)), (REAL)W, (REAL)Sc(20));
        DrawString1(g, L"点击右上角「导入」，或把 .lnk 文件拖进这个窗口", r2, g_fEmpty2, kFaint,
                    StringAlignmentCenter);
    } else {
        for (int i = 0; i < (int)g_items.size(); ++i) {
            int col = i % g_ui.cols, row = i / g_ui.cols;
            float x = g_ui.gridLeft + col * (g_ui.cardW + g_ui.gapX);
            float y = g_ui.gridTop + row * (g_ui.cardH + g_ui.gapY) - g_ui.scrollY;
            if (y + g_ui.cardH < g_ui.headerH - 4 || y > H) continue;
            DrawCard(g, i, RectF(x, y, (REAL)g_ui.cardW, (REAL)g_ui.cardH));
        }
    }
    g.ResetClip();

    // ---- 滚动条指示 ----
    if (g_ui.maxScroll > 0) {
        int viewport = H - g_ui.headerH - g_ui.footerH;
        float trackTop = (float)g_ui.headerH + Sc(6);
        float trackH = (float)viewport - Sc(12);
        float thumbH = std::max((float)Sc(28), trackH * viewport / (float)g_ui.contentH);
        float t = g_ui.maxScroll ? (float)g_ui.scrollY / (float)g_ui.maxScroll : 0.f;
        float ty = trackTop + (trackH - thumbH) * t;
        FillRound(g, RectF((REAL)(W - Sc(6)), (REAL)ty, (REAL)Sc(3), (REAL)thumbH), Sc(1.5f),
                  C(190, 197, 210));
    }

    // ---- 底部状态栏 ----
    {
        Pen pen(kLine, 1.0f);
        g.DrawLine(&pen, (REAL)0, (REAL)(H - g_ui.footerH), (REAL)W, (REAL)(H - g_ui.footerH));
        wstring s;
        Color col = kFaint;
        if (g_ui.hoverCard >= 0 && g_ui.hoverCard < (int)g_items.size()) {
            Entry& e = g_items[g_ui.hoverCard];
            if (!EntryCanLaunch(e)) {
                s = L"目标不可用：" + (e.target.empty() ? e.file : e.target);
                col = C(200, 92, 84);
            } else if (EntrySourceGone(e)) {
                s = L"源快捷方式已移除 · 直接启动：" + e.target;
                col = C(178, 116, 24);
            } else if (!e.target.empty()) {
                s = L"目标：" + e.target;
            } else {
                s = L"位置：" + e.file;
            }
        } else if (!g_statusMsg.empty()) {
            s = g_statusMsg;
            col = C(22, 104, 66);
        } else {
            s = L"左键启动 · 右键菜单 · 可拖入 .lnk 添加 · 拖出可放回桌面";
        }
        RectF rf((REAL)g_ui.padX, (REAL)(H - g_ui.footerH), (REAL)(W - g_ui.padX * 2), (REAL)g_ui.footerH);
        DrawString1(g, s, rf, g_fFoot, col);
    }
}

// ---------------------------------------------------------------- 双缓冲绘制 --
static void PaintAll(HDC hdc, const RECT& rc) {
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    if (W <= 0 || H <= 0) return;

    HDC mem = CreateCompatibleDC(hdc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hb = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, hb);
    {
        Graphics g(mem);
        PaintContent(g, W, H);
    }
    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
}

// ---------------------------------------------------------------- 命中测试 --
static bool InRect(const RectF& r, POINT p) {
    return p.x >= r.X && p.y >= r.Y && p.x <= r.X + r.Width && p.y <= r.Y + r.Height;
}

static int HitCard(POINT p) {
    if (g_items.empty()) return -1;
    if (p.y < g_ui.gridTop - g_ui.scrollY || p.y > g_ui.H - g_ui.footerH) return -1;
    int ly = p.y - g_ui.gridTop + g_ui.scrollY;
    int lx = p.x - g_ui.gridLeft;
    if (lx < 0 || ly < 0) return -1;
    int col = lx / (g_ui.cardW + g_ui.gapX);
    int row = ly / (g_ui.cardH + g_ui.gapY);
    if (col >= g_ui.cols) return -1;
    int ix = lx - col * (g_ui.cardW + g_ui.gapX);
    int iy = ly - row * (g_ui.cardH + g_ui.gapY);
    if (ix > g_ui.cardW || iy > g_ui.cardH) return -1;
    int idx = row * g_ui.cols + col;
    if (idx < 0 || idx >= (int)g_items.size()) return -1;
    return idx;
}

static int HitButton(POINT p) {
    if (InRect(g_ui.rImport, p)) return HT_IMPORT;
    if (InRect(g_ui.rMin, p)) return HT_MIN;
    if (InRect(g_ui.rClose, p)) return HT_CLOSE;
    return HT_NONE;
}

static void UpdateHover(POINT p) {
    int btn = HitButton(p);
    int card = (btn == HT_NONE) ? HitCard(p) : -1;
    if (btn != g_ui.hoverBtn || card != g_ui.hoverCard) {
        g_ui.hoverBtn = btn;
        g_ui.hoverCard = card;
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

// ---------------------------------------------------------------- 动作实现 --
// 自动重新定位：目标不见了就按 exe 名去注册表 App Paths 找一次（重装/升级场景）
static bool AutoRelocate(Entry& e) {
    wstring guess = BaseNoExt(e.target.empty() ? e.file : e.target);
    if (ExtOf(guess).empty()) guess += L".exe";
    wstring found;
    if (!TryAppPaths(guess, found)) return false;
    e.target = found;
    if (e.workdir.empty()) e.workdir = DirOf(found);
    SaveData();
    if (e.bmp) { delete e.bmp; e.bmp = nullptr; }
    LoadEntryIcon(e);
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}

static void LaunchEntry(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Entry& e = g_items[idx];

    wstring lpFile, lpParams, lpDir;
    bool viaLink = false;

    if (!e.target.empty() && FileExists(e.target)) {
        if (e.isLink && FileExists(e.file)) {
            // 源快捷方式还在：交给 shell 启动，保留「以管理员身份运行」等语义
            lpFile = e.file;
            viaLink = true;
        } else {
            // 源快捷方式已被删除：直接按持久化的「目标 + 参数 + 起始位置」启动
            lpFile = e.target;
            lpParams = e.args;
            lpDir = e.workdir.empty() ? DirOf(e.target) : e.workdir;
        }
    } else if (!e.file.empty() && FileExists(e.file)) {
        lpFile = e.file;      // 目标为空或已失效，但快捷方式/程序本身还在
    } else if (AutoRelocate(e)) {
        lpFile = e.target;
        lpParams = e.args;
        lpDir = e.workdir.empty() ? DirOf(e.target) : e.workdir;
    } else {
        wstring buf = L"找不到这个程序了：\r\n";
        buf += (e.target.empty() ? e.file : e.target);
        buf += L"\r\n\r\n源快捷方式：\r\n" + e.file +
               L"\r\n\r\n它可能被移动、卸载，或被清理软件清理了。\r\n右键选择「重新定位…」可以指定新的程序位置。";
        MessageBoxW(g_hwnd, buf.c_str(), KTITLE, MB_OK | MB_ICONWARNING);
        return;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.hwnd = g_hwnd;
    sei.lpVerb = (e.runAs && !viaLink) ? L"runas" : L"open";
    sei.lpFile = lpFile.c_str();
    sei.lpParameters = lpParams.empty() ? nullptr : lpParams.c_str();
    sei.lpDirectory = lpDir.empty() ? nullptr : lpDir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        wchar_t buf[1024];
        swprintf(buf, 1024, L"无法启动「%s」。\r\n\r\n系统错误代码：%lu", e.name.c_str(), GetLastError());
        MessageBoxW(g_hwnd, buf, KTITLE, MB_OK | MB_ICONERROR);
        return;
    }
    // 启动成功 —— 本程序立即退出，不留后台进程
    g_quitting = true;
    DestroyWindow(g_hwnd);
}

// 手动重新定位：让用户重新挑一个 exe / lnk
static void RelocateEntry(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    wchar_t buf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"程序与快捷方式 (*.exe;*.lnk)\0*.exe;*.lnk\0程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"为该条目重新选择程序位置";
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;

    Entry fresh;
    if (!BuildEntryFromPath(buf, fresh)) return;
    Entry& e = g_items[idx];
    e.file = fresh.file;
    e.target = fresh.target;
    e.args = fresh.args;
    e.workdir = fresh.workdir;
    e.iconloc = fresh.iconloc;
    e.desc = fresh.desc;
    e.isLink = fresh.isLink;
    e.runAs = fresh.runAs;
    e.owned = fresh.owned;
    if (e.bmp) { delete e.bmp; e.bmp = nullptr; }
    LoadEntryIcon(e);
    SaveData();
    Layout(false);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// ------------------------------------------------- 拖出到桌面 / 还原桌面快捷方式 --
static void SetStatus(const wstring& msg) {
    g_statusMsg = msg;
    if (g_hwnd) {
        SetTimer(g_hwnd, 9, 5000, nullptr);
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

static wstring SafeFileName(const wstring& s) {
    wstring out;
    for (wchar_t c : s) {
        if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) out.push_back(L'_');
        else out.push_back(c);
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    if (out.empty()) out = L"快捷方式";
    return out;
}

// 按条目持久化的「配方」生成标准 .lnk（不依赖源文件是否存在）
static bool CreateLinkFile(const wstring& outLnk, const Entry& e) {
    if (e.target.empty() || !FileExists(e.target)) return false;
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&psl)))
        return false;
    psl->SetPath(e.target.c_str());
    if (!e.args.empty()) psl->SetArguments(e.args.c_str());
    wstring dir = e.workdir.empty() ? DirOf(e.target) : e.workdir;
    psl->SetWorkingDirectory(dir.c_str());
    if (!e.desc.empty()) psl->SetDescription(e.desc.c_str());
    wstring icon = e.iconloc.empty() ? (e.target + L",0") : e.iconloc;
    if (icon.find(L',') == wstring::npos) icon += L",0";
    psl->SetIconLocation(icon.c_str(), 0);
    if (e.runAs) {
        IShellLinkDataList* dl = nullptr;
        if (SUCCEEDED(psl->QueryInterface(IID_IShellLinkDataList, (void**)&dl))) {
            DWORD flags = 0;
            if (SUCCEEDED(dl->GetFlags(&flags))) dl->SetFlags(flags | SLDF_RUNAS_USER);
            dl->Release();
        }
    }
    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
        ok = SUCCEEDED(ppf->Save(outLnk.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

// ---- 极简 CF_HDROP 数据对象：把 .lnk 交给 shell 拖放 ----
class FileDropData : public IDataObject {
    LONG m_ref = 1;
    wstring m_path;
public:
    explicit FileDropData(const wstring& p) : m_path(p) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDataObject)) {
            *ppv = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return (ULONG)c;
    }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* pfe, STGMEDIUM* pstg) override {
        if (!pfe || !pstg) return E_POINTER;
        if (pfe->cfFormat != CF_HDROP || !(pfe->tymed & TYMED_HGLOBAL) || pfe->dwAspect != DVASPECT_CONTENT)
            return DV_E_FORMATETC;
        SIZE_T strBytes = (m_path.size() + 2) * sizeof(wchar_t);
        HGLOBAL h = GlobalAlloc(GHND, sizeof(DROPFILES) + strBytes);
        if (!h) return E_OUTOFMEMORY;
        DROPFILES* df = (DROPFILES*)GlobalLock(h);
        if (!df) { GlobalFree(h); return E_OUTOFMEMORY; }
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        wchar_t* dst = (wchar_t*)((BYTE*)df + sizeof(DROPFILES));
        memcpy(dst, m_path.c_str(), (m_path.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(h);
        pstg->tymed = TYMED_HGLOBAL;
        pstg->hGlobal = h;
        pstg->pUnkForRelease = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* pfe) override {
        if (!pfe) return E_POINTER;
        if (pfe->cfFormat == CF_HDROP && (pfe->tymed & TYMED_HGLOBAL) && pfe->dwAspect == DVASPECT_CONTENT)
            return S_OK;
        return DV_E_FORMATETC;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* pfeOut) override {
        if (!pfeOut) return E_POINTER;
        pfeOut->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD dir, IEnumFORMATETC** ppenum) override;
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
};

class FormatEnum : public IEnumFORMATETC {
    LONG m_ref = 1;
    UINT m_pos = 0;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IEnumFORMATETC)) {
            *ppv = static_cast<IEnumFORMATETC*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return (ULONG)c;
    }
    HRESULT STDMETHODCALLTYPE Next(ULONG celt, FORMATETC* rgelt, ULONG* pceltFetched) override {
        if (pceltFetched) *pceltFetched = 0;
        if (!rgelt && celt) return E_POINTER;
        ULONG got = 0;
        while (got < celt && m_pos < 1) {
            rgelt[got].cfFormat = CF_HDROP;
            rgelt[got].ptd = nullptr;
            rgelt[got].dwAspect = DVASPECT_CONTENT;
            rgelt[got].lindex = -1;
            rgelt[got].tymed = TYMED_HGLOBAL;
            ++got;
            ++m_pos;
        }
        if (pceltFetched) *pceltFetched = got;
        return (got == celt) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG celt) override {
        m_pos = (UINT)std::min<ULONGLONG>(1, (ULONGLONG)m_pos + celt);
        return (m_pos >= 1) ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override { m_pos = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC** ppenum) override {
        if (!ppenum) return E_POINTER;
        FormatEnum* c = new FormatEnum();
        c->m_pos = m_pos;
        *ppenum = c;
        return S_OK;
    }
};

HRESULT FileDropData::EnumFormatEtc(DWORD dir, IEnumFORMATETC** ppenum) {
    if (!ppenum) return E_POINTER;
    if (dir != DATADIR_GET) { *ppenum = nullptr; return E_NOTIMPL; }
    *ppenum = new FormatEnum();
    return S_OK;
}

class DropSrc : public IDropSource {
    LONG m_ref = 1;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDropSource)) {
            *ppv = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG c = InterlockedDecrement(&m_ref);
        if (c == 0) delete this;
        return (ULONG)c;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL esc, DWORD keys) override {
        if (esc) return DRAGDROP_S_CANCEL;
        if (!(keys & MK_LBUTTON)) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
};

// ---- 桌面文件夹与「拖放前后对比」 ----
static vector<wstring> DesktopDirs() {
    vector<wstring> dirs;
    wchar_t buf[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, buf))) dirs.push_back(buf);
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_DESKTOPDIRECTORY, nullptr, 0, buf))) dirs.push_back(buf);
    return dirs;
}

struct LinkStamp { wstring path; ULONGLONG mtime; };

static vector<LinkStamp> SnapshotDesktopLinks() {
    vector<LinkStamp> out;
    for (const auto& d : DesktopDirs()) {
        WIN32_FIND_DATAW fd{};
        wstring pat = d + L"\\*.lnk";
        HANDLE h = FindFirstFileW(pat.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            ULONGLONG t = ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
            out.push_back({ d + L"\\" + fd.cFileName, t });
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return out;
}

// 拖放结束后，桌面上新增或被覆盖写过的那个 .lnk 就是这次拖出去的
static wstring FindNewDesktopLink(const vector<LinkStamp>& before) {
    wstring best;
    ULONGLONG bestTime = 0;
    for (const auto& cur : SnapshotDesktopLinks()) {
        bool seen = false;
        for (const auto& b : before) {
            if (_wcsicmp(b.path.c_str(), cur.path.c_str()) == 0 && b.mtime == cur.mtime) { seen = true; break; }
        }
        if (!seen && cur.mtime >= bestTime) { bestTime = cur.mtime; best = cur.path; }
    }
    return best;
}

// 从卡片拖出：用 OLE 拖放把 .lnk 交给资源管理器（可见拖拽影像，可放到桌面或任意文件夹）
static void DragOutEntry(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Entry& e = g_items[idx];

    wstring payload;   // 真正交给 shell 的文件路径
    wstring tempLnk;   // 临时生成的 .lnk，拖完即删

    if (!e.target.empty() && FileExists(e.target)) {
        wstring cacheDir = g_exeDir + L"\\" + KLINKCACHE;
        CreateDirectoryW(cacheDir.c_str(), nullptr);
        wstring out = cacheDir + L"\\" + SafeFileName(e.name) + L".lnk";
        if (CreateLinkFile(out, e)) { payload = out; tempLnk = out; }
    }
    if (payload.empty() && !e.file.empty() && FileExists(e.file)) payload = e.file;  // UWP 等无目标链接
    if (payload.empty()) {
        MessageBoxW(g_hwnd, L"这个条目当前没有可用的目标，无法拖出。\r\n可以先右键「重新定位…」指定程序位置。",
                    KTITLE, MB_OK | MB_ICONINFORMATION);
        return;
    }

    vector<LinkStamp> before = SnapshotDesktopLinks();

    FileDropData* data = new FileDropData(payload);
    DropSrc* src = new DropSrc();
    DWORD effect = 0;
    HRESULT hr = SHDoDragDrop(g_hwnd, data, src, DROPEFFECT_COPY, &effect);
    if (FAILED(hr)) {
        effect = 0;
        hr = DoDragDrop(data, src, DROPEFFECT_COPY, &effect);
    }
    data->Release();
    src->Release();
    if (!tempLnk.empty()) DeleteFileW(tempLnk.c_str());

    if (FAILED(hr) || effect == DROPEFFECT_NONE) return;   // 用户取消

    wstring landed = FindNewDesktopLink(before);
    if (!landed.empty()) {
        Entry& cur = g_items[idx];
        cur.file = landed;     // 来源同步为桌面上的新快捷方式
        cur.isLink = true;
        cur.owned = false;
        SaveData();
        SetStatus(L"已放回桌面：" + landed);
    } else {
        SetStatus(L"已拖出快捷方式");
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// 右键「发送到桌面快捷方式」与 --to-desktop 自检共用
static void RestoreToDesktop(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Entry& e = g_items[idx];
    vector<wstring> dirs = DesktopDirs();
    if (dirs.empty()) {
        MessageBoxW(g_hwnd, L"找不到桌面文件夹。", KTITLE, MB_OK | MB_ICONWARNING);
        return;
    }
    wstring target = dirs[0] + L"\\" + SafeFileName(e.name) + L".lnk";
    bool ok = false;
    if (!e.target.empty() && FileExists(e.target)) ok = CreateLinkFile(target, e);
    else if (!e.file.empty() && FileExists(e.file)) ok = CopyFileW(e.file.c_str(), target.c_str(), FALSE) != 0;
    if (!ok) {
        MessageBoxW(g_hwnd, L"无法在桌面创建快捷方式：目标程序不可用。\r\n可以先右键「重新定位…」。",
                    KTITLE, MB_OK | MB_ICONWARNING);
        return;
    }
    e.file = target;
    e.isLink = true;
    e.owned = false;
    SaveData();
    SetStatus(L"已创建桌面快捷方式：" + target);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void OpenLocation(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Entry& e = g_items[idx];
    if (!e.target.empty() && FileExists(e.target)) {
        wstring params = L"/select,\"" + e.target + L"\"";
        ShellExecuteW(g_hwnd, L"open", L"explorer.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
        return;
    }
    wstring dir = e.target.empty() ? DirOf(e.file) : DirOf(e.target);
    if (dir.empty()) dir = g_exeDir;
    ShellExecuteW(g_hwnd, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void ShowProperties(int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    Entry& e = g_items[idx];
    wstring f = e.file;
    if (f.empty() || !FileExists(f)) f = e.target;   // 源快捷方式没了就看目标的属性
    if (f.empty() || !FileExists(f)) {
        MessageBoxW(g_hwnd, L"该条目的源文件和目标都不存在，无法显示属性。", KTITLE,
                    MB_OK | MB_ICONINFORMATION);
        return;
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_INVOKEIDLIST;
    sei.hwnd = g_hwnd;
    sei.lpVerb = L"properties";
    sei.lpFile = f.c_str();
    sei.nShow = SW_SHOW;
    ShellExecuteExW(&sei);
}

static void CopyText(HWND owner, const wstring& s) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h) {
        void* p = GlobalLock(h);
        if (p) { memcpy(p, s.c_str(), bytes); GlobalUnlock(h); SetClipboardData(CF_UNICODETEXT, h); }
        else GlobalFree(h);
    }
    CloseClipboard();
}

// ---------------------------------------------------------------- 详细信息窗 --
struct DetailState {
    HWND hwnd = nullptr;
    int  idx = -1;
    int  hover = 0;
    bool pressed = false;
    RectF rCopy, rLocate, rClose, rCloseX;
    POINT dragStart{};
    bool dragging = false;
    RECT dragRect{};
} g_det;

static wstring DetailValue(int idx, int row) {
    if (idx < 0 || idx >= (int)g_items.size()) return L"";
    Entry& e = g_items[idx];
    switch (row) {
    case 0: return e.name;
    case 1:
        if (e.isLink) return EntrySourceGone(e) ? L"快捷方式（.lnk，源已移除）" : L"快捷方式 (.lnk)";
        if (_wcsicmp(ExtOf(e.file).c_str(), L".url") == 0) return L"Internet 快捷方式 (.url)";
        return L"应用程序 (.exe)";
    case 2: return e.target.empty() ? L"（未解析到目标）" : e.target;
    case 3: return e.workdir;
    case 4: return e.args;
    case 5: return e.desc;
    case 6:
        if (e.file.empty()) return L"";
        return e.file + (FileExists(e.file) ? L"" : L"　（已删除，仍可按「目标」启动）");
    }
    return L"";
}
static const wchar_t* kRowNames[7] = { L"名称", L"类型", L"目标", L"起始位置", L"参数", L"说明", L"来源" };

static void PaintDetail(HWND hwnd, HDC hdc) {
    RECT rc{}; GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hb = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, hb);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush bg(C(252, 252, 253));
        g.FillRectangle(&bg, 0, 0, W, H);
        {
            Pen edge(C(214, 220, 232), 1.0f);
            g.DrawRectangle(&edge, RectF(0.5f, 0.5f, (REAL)(W - 1), (REAL)(H - 1)));
        }

        DrawString1(g, L"详细信息", RectF((REAL)Sc(22), (REAL)Sc(12), (REAL)Sc(220), (REAL)Sc(26)),
                    g_fDlgTitle, kTitle);
        {
            Pen pen(kLine, 1.0f);
            g.DrawLine(&pen, (REAL)0, (REAL)Sc(46), (REAL)W, (REAL)Sc(46));
        }

        int labelW = Sc(70);
        int top = Sc(54), rowH = Sc(38);
        for (int i = 0; i < 7; ++i) {
            int y = top + i * rowH;
            DrawString1(g, kRowNames[i],
                        RectF((REAL)Sc(22), (REAL)y, (REAL)labelW, (REAL)rowH), g_fDlgLabel, kFaint);
            RectF vr((REAL)(Sc(22) + labelW), (REAL)y, (REAL)(W - Sc(44) - labelW), (REAL)rowH);
            DrawString1(g, DetailValue(g_det.idx, i), vr, g_fDlgVal, kText);
        }

        // 底部按钮
        DrawBtn(g, g_det.rLocate, L"打开所在位置", false, g_det.hover == 2, g_det.pressed && g_det.hover == 2);
        DrawBtn(g, g_det.rCopy, L"复制路径", false, g_det.hover == 3, g_det.pressed && g_det.hover == 3);
        DrawBtn(g, g_det.rClose, L"关闭", true, g_det.hover == 1, g_det.pressed && g_det.hover == 1);
        DrawCloseGlyph(g, g_det.rCloseX, g_det.hover == 4);
    }
    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
}

static LRESULT CALLBACK DetailProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        PaintDetail(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_det.dragging) {
            RECT r = g_det.dragRect;
            int nx = r.left + (p.x - g_det.dragStart.x);
            int ny = r.top + (p.y - g_det.dragStart.y);
            SetWindowPos(hwnd, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        int hv = 0;
        if (InRect(g_det.rClose, p)) hv = 1;
        else if (InRect(g_det.rLocate, p)) hv = 2;
        else if (InRect(g_det.rCopy, p)) hv = 3;
        else if (InRect(g_det.rCloseX, p)) hv = 4;
        if (hv != g_det.hover) { g_det.hover = hv; InvalidateRect(hwnd, nullptr, FALSE); }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_det.hover) { g_det.hover = 0; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_SETCURSOR: {
        POINT p{}; GetCursorPos(&p); ScreenToClient(hwnd, &p);
        if (InRect(g_det.rClose, p) || InRect(g_det.rCopy, p) || InRect(g_det.rLocate, p) ||
            InRect(g_det.rCloseX, p)) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    case WM_LBUTTONDOWN: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        g_det.pressed = true;
        if (p.y < Sc(46) && !InRect(g_det.rCloseX, p)) {
            g_det.dragging = true;
            g_det.dragStart = p;
            GetWindowRect(hwnd, &g_det.dragRect);
            SetCapture(hwnd);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        bool was = g_det.pressed;
        g_det.pressed = false;
        if (g_det.dragging) { g_det.dragging = false; ReleaseCapture(); return 0; }
        if (!was) return 0;
        if (InRect(g_det.rClose, p) || InRect(g_det.rCloseX, p)) {
            DestroyWindow(hwnd);
        } else if (InRect(g_det.rCopy, p)) {
            CopyText(hwnd, g_items[g_det.idx].target.empty() ? g_items[g_det.idx].file
                                                             : g_items[g_det.idx].target);
        } else if (InRect(g_det.rLocate, p)) {
            HWND save = g_hwnd;
            g_hwnd = hwnd;
            OpenLocation(g_det.idx);
            g_hwnd = save;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER:
        if (wp == 7) {
            KillTimer(hwnd, 7);
            if (!g_winShotPath.empty()) CaptureWindowTo(hwnd, g_winShotPath);
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) DestroyWindow(hwnd);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        g_det.hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ShowDetail(HWND owner, int idx) {
    if (idx < 0 || idx >= (int)g_items.size()) return;
    g_det.idx = idx;
    g_det.hover = 0;
    g_det.pressed = false;
    g_det.dragging = false;

    int W = Sc(620), H = Sc(54 + 7 * 38 + 62);
    RECT orc{}; GetWindowRect(owner, &orc);
    int x = orc.left + ((orc.right - orc.left) - W) / 2;
    int y = orc.top + ((orc.bottom - orc.top) - H) / 2;

    float bw = Sc(112), bh = Sc(30), gap = Sc(8);
    g_det.rClose  = RectF((REAL)(W - Sc(22) - bw), (REAL)(H - Sc(46)), (REAL)bw, (REAL)bh);
    g_det.rCopy   = RectF((REAL)(W - Sc(22) - bw * 2 - gap), (REAL)(H - Sc(46)), (REAL)bw, (REAL)bh);
    g_det.rLocate = RectF((REAL)(W - Sc(22) - bw * 3 - gap * 2), (REAL)(H - Sc(46)), (REAL)(bw + Sc(20)), (REAL)bh);
    g_det.rCloseX = RectF((REAL)(W - Sc(40)), (REAL)Sc(10), (REAL)Sc(28), (REAL)Sc(28));

    HWND h = CreateWindowExW(WS_EX_APPWINDOW, KWND_DETAIL, L"详细信息",
                             WS_POPUP | WS_SYSMENU, x, y, W, H, owner, nullptr, g_hInst, nullptr);
    if (!h) return;
    g_det.hwnd = h;
    int pref = 2;
    DwmSetWindowAttribute(h, 33, &pref, sizeof(pref));
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    EnableWindow(owner, FALSE);
    if (g_captureDetail) SetTimer(h, 7, 420, nullptr);

    MSG m;
    while (g_det.hwnd && GetMessageW(&m, nullptr, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
}

// ---------------------------------------------------------------- 右键菜单 --
static void ShowItemMenu(int idx, POINT pt) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"打开(&O)");
    AppendMenuW(m, MF_STRING, 2, L"打开文件所在位置(&F)");
    AppendMenuW(m, MF_STRING, 3, L"详细信息(&I)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 7, L"发送到桌面快捷方式(&D)");
    AppendMenuW(m, MF_STRING, 6, L"重新定位…(&L)");
    AppendMenuW(m, MF_STRING, 4, L"从列表中移除(&R)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 5, L"属性(&P)");
    SetMenuDefaultItem(m, 1, FALSE);

    SetForegroundWindow(g_hwnd);
    int cmd = (int)TrackPopupMenuEx(m, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_LEFTALIGN,
                                    pt.x, pt.y, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 0) return;

    switch (cmd) {
    case 1: LaunchEntry(idx); break;
    case 2: OpenLocation(idx); break;
    case 3: ShowDetail(g_hwnd, idx); break;
    case 4: {
        wstring nm = g_items[idx].name;
        if (MessageBoxW(g_hwnd, (L"从列表中移除「" + nm + L"」？\r\n\r\n（只从这个启动器的列表移除，不会删除原文件）").c_str(),
                        KTITLE, MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
            return;
        if (g_items[idx].owned && !g_items[idx].file.empty()) DeleteFileW(g_items[idx].file.c_str());
        if (g_items[idx].bmp) delete g_items[idx].bmp;
        g_items.erase(g_items.begin() + idx);
        SaveData();
        Layout(false);
        InvalidateRect(g_hwnd, nullptr, FALSE);
        break;
    }
    case 5: ShowProperties(idx); break;
    case 6: RelocateEntry(idx); break;
    case 7: RestoreToDesktop(idx); break;
    }
}

static void ShowBackMenu(POINT pt) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 11, L"导入快捷方式…(&I)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_sortByName ? MF_CHECKED : 0), 12, L"按名称排序(&N)");
    AppendMenuW(m, MF_STRING | (!g_sortByName ? MF_CHECKED : 0), 13, L"按添加顺序(&A)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 14, L"刷新图标(&R)\tF5");
    AppendMenuW(m, MF_STRING, 16, L"扫描本文件夹中的快捷方式(&S)");
    AppendMenuW(m, MF_STRING, 15, L"打开程序所在文件夹(&D)");

    SetForegroundWindow(g_hwnd);
    int cmd = (int)TrackPopupMenuEx(m, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_LEFTALIGN,
                                    pt.x, pt.y, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 0) return;

    if (cmd == 11) {
        SendMessageW(g_hwnd, WM_COMMAND, 9001, 0);
    } else if (cmd == 12 || cmd == 13) {
        g_sortByName = (cmd == 12);
        SortItems();
        SaveData();
        Layout(false);
        InvalidateRect(g_hwnd, nullptr, FALSE);
    } else if (cmd == 14) {
        RefreshIcons();
        InvalidateRect(g_hwnd, nullptr, FALSE);
    } else if (cmd == 16) {
        size_t before = g_items.size();
        ScanExeFolder();
        if (g_items.size() == before)
            MessageBoxW(g_hwnd, L"本文件夹中没有新的快捷方式。", KTITLE, MB_OK | MB_ICONINFORMATION);
    } else if (cmd == 15) {
        ShellExecuteW(g_hwnd, L"open", g_exeDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

// ---------------------------------------------------------------- 导入对话框 --
static void DoImport() {
    wchar_t buf[65536] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"快捷方式 (*.lnk;*.url)\0*.lnk;*.url\0程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 65536;
    ofn.lpstrTitle = L"选择要加入列表的快捷方式";
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST |
                OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;

    vector<wstring> paths;
    wstring dir = buf;
    wchar_t* p = buf + dir.size() + 1;
    if (*p == 0) {
        paths.push_back(dir);
    } else {
        while (*p) {
            wstring nm = p;
            paths.push_back(dir + L"\\" + nm);
            p += nm.size() + 1;
        }
    }
    AddPaths(paths, false);
}

static bool SaveBmp(const wstring& path, HBITMAP hb);

static void CaptureWindowTo(HWND h, const wstring& path) {
    RECT rc{};
    GetWindowRect(h, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    if (W <= 0 || H <= 0) return;
    HDC wdc = GetWindowDC(h);
    HDC mdc = CreateCompatibleDC(wdc);
    HBITMAP hb = CreateCompatibleBitmap(wdc, W, H);
    HGDIOBJ oldb = SelectObject(mdc, hb);
    PrintWindow(h, mdc, 2 /* PW_RENDERFULLCONTENT */);
    SelectObject(mdc, oldb);
    SaveBmp(path, hb);
    DeleteObject(hb);
    DeleteDC(mdc);
    ReleaseDC(h, wdc);
}

// ---------------------------------------------------------------- 主窗口过程 --
static void LaunchEntry(int idx);

static void StartDrag() {
    GetCursorPos(&g_ui.dragStart);
    GetWindowRect(g_hwnd, &g_ui.dragRect);
    g_ui.dragging = true;
    SetCapture(g_hwnd);
}

static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        // DPI
        HDC hdc = GetDC(nullptr);
        g_dpi = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(nullptr, hdc);
        if (g_dpi <= 0) g_dpi = 96;
        BuildFonts();
        LoadData();
        Layout(true);
        return 0;
    }
    case WM_DPICHANGED: {
        int nd = HIWORD(wp);
        if (nd > 0 && nd != g_dpi) {
            g_dpi = nd;
            BuildFonts();
            Layout(false);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{}; GetClientRect(hwnd, &rc);
        PaintAll(hdc, rc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_ui.dragging) {
            POINT cur{}; GetCursorPos(&cur);
            int nx = g_ui.dragRect.left + (cur.x - g_ui.dragStart.x);
            int ny = g_ui.dragRect.top + (cur.y - g_ui.dragStart.y);
            SetWindowPos(hwnd, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (g_ui.pressCard >= 0) {
            POINT cur{}; GetCursorPos(&cur);
            if (abs(cur.x - g_ui.pressPt.x) > Sc(7) || abs(cur.y - g_ui.pressPt.y) > Sc(7)) {
                int idx = g_ui.pressCard;
                g_ui.pressCard = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
                DragOutEntry(idx);           // 模态拖放，返回时已完成落点
                return 0;
            }
        }
        UpdateHover(p);
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }

    case WM_MOUSELEAVE:
        if (g_ui.hoverCard != -1 || g_ui.hoverBtn != HT_NONE) {
            g_ui.hoverCard = -1;
            g_ui.hoverBtn = HT_NONE;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_SETCURSOR: {
        POINT p{}; GetCursorPos(&p); ScreenToClient(hwnd, &p);
        if (HitButton(p) != HT_NONE || HitCard(p) >= 0) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }

    case WM_LBUTTONDOWN: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        SetFocus(hwnd);
        int btn = HitButton(p);
        if (btn != HT_NONE) {
            g_ui.pressBtn = btn;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        int card = HitCard(p);
        if (card >= 0) {
            g_ui.pressCard = card;
            GetCursorPos(&g_ui.pressPt);
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (p.y < g_ui.headerH) {
            StartDrag();
            return 0;
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_ui.dragging) { g_ui.dragging = false; ReleaseCapture(); return 0; }
        if (GetCapture() == hwnd) ReleaseCapture();
        int pressBtn = g_ui.pressBtn;
        int pressCard = g_ui.pressCard;
        g_ui.pressBtn = HT_NONE;
        g_ui.pressCard = -1;
        UpdateHover(p);

        if (pressBtn != HT_NONE) {
            InvalidateRect(hwnd, nullptr, FALSE);
            if (!InRect(pressBtn == HT_IMPORT ? g_ui.rImport :
                        pressBtn == HT_MIN ? g_ui.rMin : g_ui.rClose, p))
                return 0;
            if (pressBtn == HT_IMPORT) DoImport();
            else if (pressBtn == HT_MIN) ShowWindow(hwnd, SW_MINIMIZE);
            else if (pressBtn == HT_CLOSE) DestroyWindow(hwnd);
            return 0;
        }
        if (pressCard >= 0 && pressCard == HitCard(p)) {
            InvalidateRect(hwnd, nullptr, FALSE);
            LaunchEntry(pressCard);
        }
        return 0;
    }

    case WM_RBUTTONUP: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int card = HitCard(p);
        POINT sp = p;
        ClientToScreen(hwnd, &sp);
        if (card >= 0) ShowItemMenu(card, sp);
        else ShowBackMenu(sp);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (g_ui.maxScroll <= 0) return 0;
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int step = Sc(52);
        g_ui.scrollY -= (delta / WHEEL_DELTA) * step;
        if (g_ui.scrollY < 0) g_ui.scrollY = 0;
        if (g_ui.scrollY > g_ui.maxScroll) g_ui.scrollY = g_ui.maxScroll;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN: {
        if (wp == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
        if (wp == VK_F5) { RefreshIcons(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (wp == VK_DOWN || wp == VK_UP) {
            if (g_ui.maxScroll <= 0) return 0;
            g_ui.scrollY += (wp == VK_DOWN ? Sc(30) : -Sc(30));
            if (g_ui.scrollY < 0) g_ui.scrollY = 0;
            if (g_ui.scrollY > g_ui.maxScroll) g_ui.scrollY = g_ui.maxScroll;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        return 0;
    }

    case WM_COMMAND:
        if (LOWORD(wp) == 9001) { DoImport(); return 0; }
        return 0;

    case WM_DROPFILES: {
        HDROP hd = (HDROP)wp;
        UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
        vector<wstring> paths;
        for (UINT i = 0; i < n; ++i) {
            wchar_t path[MAX_PATH * 2];
            if (DragQueryFileW(hd, i, path, MAX_PATH * 2)) {
                wstring ext = ExtOf(path);
                if (_wcsicmp(ext.c_str(), L".lnk") == 0 || _wcsicmp(ext.c_str(), L".url") == 0 ||
                    _wcsicmp(ext.c_str(), L".exe") == 0)
                    paths.push_back(path);
            }
        }
        DragFinish(hd);
        if (paths.empty())
            MessageBoxW(hwnd, L"请拖入 .lnk 快捷方式（也支持 .exe / .url）。", KTITLE,
                        MB_OK | MB_ICONINFORMATION);
        else
            AddPaths(paths, false);
        return 0;
    }

    case WM_TIMER:
        if (wp == 1 && !g_winShotPath.empty()) {
            KillTimer(hwnd, 1);
            CaptureWindowTo(hwnd, g_winShotPath);
            DestroyWindow(hwnd);
        } else if (wp == 9) {
            KillTimer(hwnd, 9);
            g_statusMsg.clear();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        } else if (wp == 4) {
            KillTimer(hwnd, 4);
            if (g_testToDesktop >= 0) RestoreToDesktop(g_testToDesktop);
            DestroyWindow(hwnd);
            return 0;
        } else if (wp == 3) {
            KillTimer(hwnd, 3);
            if (g_testLaunch >= 0) LaunchEntry(g_testLaunch);
            return 0;
        } else if (wp == 2) {
            KillTimer(hwnd, 2);
            g_captureDetail = true;
            if (g_testDetail >= 0 && g_testDetail < (int)g_items.size())
                ShowDetail(hwnd, g_testDetail);
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- 截图自检 --
static bool SaveBmp(const wstring& path, HBITMAP hb) {
    BITMAP bm{};
    GetObject(hb, sizeof(bm), &bm);
    int W = bm.bmWidth, H = std::abs(bm.bmHeight);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    vector<BYTE> px((size_t)W * H * 4);
    HDC hdc = GetDC(nullptr);
    GetDIBits(hdc, hb, 0, H, px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, hdc);
    DWORD imgSize = (DWORD)px.size();
    BITMAPFILEHEADER fh{};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + imgSize;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    WriteFile(f, &fh, sizeof(fh), &wr, nullptr);
    WriteFile(f, &bi.bmiHeader, sizeof(BITMAPINFOHEADER), &wr, nullptr);
    WriteFile(f, px.data(), imgSize, &wr, nullptr);
    CloseHandle(f);
    return true;
}

static void DoShot(const wstring& out, int hover) {
    g_dpi = 96;
    BuildFonts();
    LoadData();
    g_ui.hoverCard = (hover >= 0 && hover < (int)g_items.size()) ? hover : -1;
    Layout(false);

    HDC hdc = GetDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = g_ui.W; bi.bmiHeader.biHeight = -g_ui.H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hb = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC mem = CreateCompatibleDC(hdc);
    HGDIOBJ old = SelectObject(mem, hb);
    {
        Graphics g(mem);
        PaintContent(g, g_ui.W, g_ui.H);
    }
    SelectObject(mem, old);
    SaveBmp(out, hb);
    DeleteObject(hb);
    DeleteDC(mem);
    ReleaseDC(nullptr, hdc);
}

// ---------------------------------------------------------------- 入口 --
// 供自检/脚本使用：为任意程序创建一个 .lnk
// 用法：--mklink=<目标程序>[|<输出 .lnk 路径>]
static bool MakeLink(const wstring& target, const wstring& outLnk) {
    if (!FileExists(target)) return false;
    IShellLinkW* psl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IShellLinkW, (void**)&psl)))
        return false;
    psl->SetPath(target.c_str());
    psl->SetWorkingDirectory(DirOf(target).c_str());
    psl->SetDescription(L"应用启动器 创建");
    wstring icon = target + L",0";
    psl->SetIconLocation(icon.c_str(), 0);
    IPersistFile* ppf = nullptr;
    bool ok = false;
    if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf))) {
        ok = SUCCEEDED(ppf->Save(outLnk.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    g_hInst = hInst;
    {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        typedef BOOL(WINAPI * PFN_SetCtx)(HANDLE);
        PFN_SetCtx pSetCtx = u32 ? (PFN_SetCtx)GetProcAddress(u32, "SetProcessDpiAwarenessContext") : nullptr;
        if (pSetCtx) pSetCtx((HANDLE)-4);   // PER_MONITOR_AWARE_V2
        else SetProcessDPIAware();
    }
    OleInitialize(nullptr);   // STA + OLE 拖放所需

    wchar_t path[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    g_exePath = path;
    g_exeDir = DirOf(g_exePath);
    if (g_exeDir.empty()) g_exeDir = L".";
    g_dataPath = g_exeDir + L"\\" + KDATA;

    // 命令行（自检用）
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wstring shotPath;
    wstring mklinkArg;
    int hoverIdx = -1;
    bool dump = false;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            wstring a = argv[i];
            if (a == L"--dump") dump = true;
            else if (a.rfind(L"--shot=", 0) == 0) shotPath = a.substr(7);
            else if (a.rfind(L"--win=", 0) == 0) g_winShotPath = a.substr(6);
            else if (a.rfind(L"--detail=", 0) == 0) g_testDetail = _wtoi(a.c_str() + 9);
            else if (a.rfind(L"--launch=", 0) == 0) g_testLaunch = _wtoi(a.c_str() + 9);
            else if (a.rfind(L"--hover=", 0) == 0) hoverIdx = _wtoi(a.c_str() + 8);
            else if (a.rfind(L"--mklink=", 0) == 0) mklinkArg = a.substr(9);
            else if (a.rfind(L"--to-desktop=", 0) == 0) g_testToDesktop = _wtoi(a.c_str() + 13);
        }
        LocalFree(argv);
    }
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gsi, nullptr);

    if (dump) {
        BuildFonts();
        LoadData();
        FILE* f = nullptr;
        _wfopen_s(&f, (g_exeDir + L"\\dump.txt").c_str(), L"w, ccs=UTF-8");
        if (f) {
            fwprintf(f, L"exe=%ls\r\ndir=%ls\r\ncount=%d\r\n\r\n", g_exePath.c_str(), g_exeDir.c_str(),
                     (int)g_items.size());
            for (auto& e : g_items) {
                fwprintf(f, L"[%ls]\r\n  file=%ls\r\n  target=%ls\r\n  workdir=%ls\r\n  args=%ls\r\n  icon=%ls\r\n  desc=%ls\r\n  sourceExists=%d  targetExists=%d  canLaunch=%d  runAs=%d\r\n",
                         e.name.c_str(), e.file.c_str(), e.target.c_str(), e.workdir.c_str(),
                         e.args.c_str(), e.iconloc.c_str(), e.desc.c_str(),
                         FileExists(e.file) ? 1 : 0, (!e.target.empty() && FileExists(e.target)) ? 1 : 0,
                         EntryCanLaunch(e) ? 1 : 0, e.runAs ? 1 : 0);
            }
            fclose(f);
        }
        return 0;
    }
    if (!shotPath.empty()) {
        DoShot(shotPath, hoverIdx);
        return 0;
    }
    if (!mklinkArg.empty()) {
        wstring spec = mklinkArg;
        wstring tgt = spec, out = spec;
        size_t bar = spec.find(L'|');
        if (bar != wstring::npos) { tgt = spec.substr(0, bar); out = spec.substr(bar + 1); }
        else out = spec + L".lnk";
        if (!MakeLink(tgt, out)) { fwprintf(stderr, L"mklink failed\n"); return 1; }
        wprintf(L"created: %ls\n", out.c_str());
        return 0;
    }

    // 单实例
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\AppLauncherPortable_1_0");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND old = FindWindowW(KWND, nullptr);
        if (old) {
            ShowWindow(old, SW_RESTORE);
            SetForegroundWindow(old);
        }
        return 0;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DROPSHADOW | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, L"IDI_MAIN");
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = KWND;
    RegisterClassExW(&wc);

    WNDCLASSEXW wd{};
    wd.cbSize = sizeof(wd);
    wd.style = CS_DROPSHADOW;
    wd.lpfnWndProc = DetailProc;
    wd.hInstance = hInst;
    wd.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wd.lpszClassName = KWND_DETAIL;
    RegisterClassExW(&wd);

    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, KWND, KTITLE, WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX,
                                0, 0, 520, 400, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 0;

    int pref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33, &pref, sizeof(pref));
    DragAcceptFiles(hwnd, TRUE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);

    EnsureSelfShortcut();
    if (!g_winShotPath.empty()) SetTimer(hwnd, g_testDetail >= 0 ? 2 : 1, 450, nullptr);
    else if (g_testLaunch >= 0) SetTimer(hwnd, 3, 350, nullptr);
    else if (g_testToDesktop >= 0) SetTimer(hwnd, 4, 350, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    GdiplusShutdown(token);
    OleUninitialize();
    return 0;
}
