// Signal Countdown - live wallpaper countdown for Windows 10/11.
//
// One self-contained exe, native GDI, no runtime dependencies:
//   * first run copies itself to %LOCALAPPDATA%\SignalCountdown and relaunches from there
//   * lives in the notification area (tray); settings window to pick the target date/time
//   * draws behind the desktop icons, redraws once per second
//   * "Uninstall" stops it, removes the startup entry and deletes the AppData folder
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

static const wchar_t* APP_NAME = L"Signal Countdown";
static const wchar_t* APP_DIR  = L"SignalCountdown";
static const wchar_t* RUN_KEY  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* WALL_CLS = L"SignalCountdownWallpaper";
static const wchar_t* CTL_CLS  = L"SignalCountdownControl";
static const wchar_t* SET_CLS  = L"SignalCountdownSettings";

#define WM_TRAY         (WM_APP + 1)
#define WM_SHOWSETTINGS (WM_APP + 2)
#define IDM_SETTINGS    101
#define IDM_AUTOSTART   102
#define IDM_OPENDIR     103
#define IDM_UNINSTALL   104
#define IDM_EXIT        105

// ---- error reporting --------------------------------------------------------
static void msg(HWND owner, const wchar_t* text, UINT icon) {
    MessageBoxW(owner, text, APP_NAME, MB_OK | icon | MB_SETFOREGROUND);
}
// Shows "what went wrong" plus the Windows error text (if any).
static void problem(HWND owner, const wchar_t* what, DWORD err = 0) {
    wchar_t buf[1400];
    if (err) {
        wchar_t sys[400] = L"";
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err, 0, sys, 400, NULL);
        for (int n = (int)wcslen(sys); n > 0 && (sys[n - 1] == L'\r' || sys[n - 1] == L'\n' || sys[n - 1] == L' '); ) sys[--n] = 0;
        swprintf(buf, 1400, L"%s\n\nWindows says: %s (error %lu)", what, sys, err);
    } else swprintf(buf, 1400, L"%s", what);
    msg(owner, buf, MB_ICONERROR);
}

// ---- configuration ----------------------------------------------------------
struct Cfg { SYSTEMTIME target, start; wchar_t title[24]; BOOL autostart; };
static Cfg     g_cfg;
static wchar_t g_dir[MAX_PATH], g_exe[MAX_PATH], g_ini[MAX_PATH];

static ULONGLONG toFt(const SYSTEMTIME& s) {
    SYSTEMTIME t = s; t.wSecond = 0; t.wMilliseconds = 0;
    FILETIME f; if (!SystemTimeToFileTime(&t, &f)) return 0;
    return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime;
}
static SYSTEMTIME fromFt(ULONGLONG v) {
    FILETIME f = { (DWORD)v, (DWORD)(v >> 32) }; SYSTEMTIME s; FileTimeToSystemTime(&f, &s); return s;
}
static ULONGLONG nowFt() {
    SYSTEMTIME st; GetLocalTime(&st); FILETIME f; SystemTimeToFileTime(&st, &f);
    return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime;
}
static const ULONGLONG SEC = 10000000ULL, DAY = 86400ULL * SEC;

static void setDefaults() {
    SYSTEMTIME n = fromFt(nowFt());
    SYSTEMTIME s = n; s.wHour = s.wMinute = 0; g_cfg.start = fromFt(toFt(s));
    SYSTEMTIME t = fromFt(toFt(s) + 30 * DAY); t.wHour = 12; t.wMinute = 0; g_cfg.target = fromFt(toFt(t));
    wcscpy_s(g_cfg.title, L"COUNTDOWN");
    g_cfg.autostart = TRUE;
}
static bool parseTime(const wchar_t* str, SYSTEMTIME* out) {
    unsigned y, mo, d, h = 0, mi = 0;
    int n = swscanf(str, L"%u-%u-%u %u:%u", &y, &mo, &d, &h, &mi);
    if (n < 3) return false;
    SYSTEMTIME s = {}; s.wYear = (WORD)y; s.wMonth = (WORD)mo; s.wDay = (WORD)d; s.wHour = (WORD)h; s.wMinute = (WORD)mi;
    FILETIME f; if (!SystemTimeToFileTime(&s, &f)) return false;
    *out = s; return true;
}
static bool loadCfg() {            // returns false if there was no usable config (first run)
    setDefaults();
    if (GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES) return false;
    wchar_t b[64]; bool ok = true;
    GetPrivateProfileStringW(L"countdown", L"Target", L"", b, 64, g_ini); ok &= parseTime(b, &g_cfg.target);
    GetPrivateProfileStringW(L"countdown", L"Start",  L"", b, 64, g_ini); ok &= parseTime(b, &g_cfg.start);
    GetPrivateProfileStringW(L"countdown", L"Title", L"COUNTDOWN", g_cfg.title, 24, g_ini);
    CharUpperBuffW(g_cfg.title, (DWORD)wcslen(g_cfg.title));
    g_cfg.autostart = GetPrivateProfileIntW(L"countdown", L"AutoStart", 1, g_ini) != 0;
    if (!ok) { Cfg keep = g_cfg; setDefaults(); wcscpy_s(g_cfg.title, keep.title); g_cfg.autostart = keep.autostart; return false; }
    return true;
}
static DWORD saveCfg() {           // returns 0 or a Win32 error
    if (GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES) {   // create as UTF-16 so titles keep non-ASCII chars
        HANDLE h = CreateFileW(g_ini, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return GetLastError();
        DWORD w; WORD bom = 0xFEFF; WriteFile(h, &bom, 2, &w, NULL); CloseHandle(h);
    }
    wchar_t b[64]; BOOL ok = TRUE;
    swprintf(b, 64, L"%04u-%02u-%02u %02u:%02u", g_cfg.target.wYear, g_cfg.target.wMonth, g_cfg.target.wDay, g_cfg.target.wHour, g_cfg.target.wMinute);
    ok &= WritePrivateProfileStringW(L"countdown", L"Target", b, g_ini);
    swprintf(b, 64, L"%04u-%02u-%02u", g_cfg.start.wYear, g_cfg.start.wMonth, g_cfg.start.wDay);
    ok &= WritePrivateProfileStringW(L"countdown", L"Start", b, g_ini);
    ok &= WritePrivateProfileStringW(L"countdown", L"Title", g_cfg.title, g_ini);
    ok &= WritePrivateProfileStringW(L"countdown", L"AutoStart", g_cfg.autostart ? L"1" : L"0", g_ini);
    return ok ? 0 : GetLastError();
}
static DWORD setAutostart(bool on) {
    HKEY k; LONG r = RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (r != ERROR_SUCCESS) return (DWORD)r;
    if (on) { wchar_t v[MAX_PATH + 4]; swprintf(v, MAX_PATH + 4, L"\"%s\"", g_exe);
              r = RegSetValueExW(k, APP_DIR, 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v) + 1) * 2)); }
    else { r = RegDeleteValueW(k, APP_DIR); if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS; }
    RegCloseKey(k); return (DWORD)r;
}

static const wchar_t* MONTHS[12] = { L"JAN",L"FEB",L"MAR",L"APR",L"MAY",L"JUN",L"JUL",L"AUG",L"SEP",L"OCT",L"NOV",L"DEC" };
static void fmtDate(wchar_t* o, size_t n, const SYSTEMTIME& s) { swprintf(o, n, L"%02d %s %d", s.wDay, MONTHS[(s.wMonth - 1) % 12], s.wYear); }
static void fmtTarget(wchar_t* o, size_t n, const SYSTEMTIME& s) { wchar_t d[32]; fmtDate(d, 32, s); swprintf(o, n, L"%s · %02d:%02d", d, s.wHour, s.wMinute); }

// ---- Signal palette ---------------------------------------------------------
#define C_CARB1  RGB(0x11,0x11,0x11)
#define C_CARB3  RGB(0x26,0x26,0x26)
#define C_CARB4  RGB(0x33,0x33,0x33)
#define C_GREY5  RGB(0x5c,0x5c,0x5c)
#define C_GREY6  RGB(0x8c,0x8c,0x8c)
#define C_GREY7  RGB(0xb8,0xb8,0xb8)
#define C_WHITE  RGB(255,255,255)
#define C_RED    RGB(0xd7,0x19,0x21)

static const char* GLYPH[10][7] = {
 {"01110","10001","10011","10101","11001","10001","01110"},
 {"00100","01100","00100","00100","00100","00100","01110"},
 {"01110","10001","00001","00010","00100","01000","11111"},
 {"11110","00001","00001","01110","00001","00001","11110"},
 {"00010","00110","01010","10010","11111","00010","00010"},
 {"11111","10000","11110","00001","00001","10001","01110"},
 {"00110","01000","10000","11110","10001","10001","01110"},
 {"11111","00001","00010","00100","01000","01000","01000"},
 {"01110","10001","10001","01110","10001","10001","01110"},
 {"01110","10001","10001","01111","00001","00010","01100"}};

// ---- globals ----------------------------------------------------------------
static HINSTANCE g_hi;
static HWND   g_hwnd, g_ctl, g_dlg;     // wallpaper (child of desktop), hidden control window, settings window
static HBRUSH g_dotBrush;
static UINT   g_taskbarMsg;
static POINT  g_origin;
static int    g_vw, g_vh;
static HBITMAP g_buf; static HDC g_bufDC; static int g_bw, g_bh;
static HFONT  g_font; static int g_fontH, g_cw;
static HICON  g_icon, g_iconBig;
static bool   g_trayOk;

struct Mon { RECT r; };
static Mon g_mons[8]; static int g_nmon;
static BOOL CALLBACK MonProc(HMONITOR, HDC, LPRECT r, LPARAM) { if (g_nmon < 8) g_mons[g_nmon++].r = *r; return TRUE; }

// ---- drawing ----------------------------------------------------------------
static int S(double v, double s) { return (int)(v * s + 0.5); }
static void rect(HDC dc, int x, int y, int w, int h, COLORREF c) { RECT r = { x, y, x + w, y + h }; HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }

static void makeFont(double s) {
    if (g_font) DeleteObject(g_font);
    g_fontH = S(12.5, s);
    g_font = CreateFontW(-g_fontH, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    HDC d = GetDC(0); HGDIOBJ o = SelectObject(d, g_font); SIZE sz; GetTextExtentPoint32W(d, L"0", 1, &sz); g_cw = sz.cx; SelectObject(d, o); ReleaseDC(0, d);
}
static int txtW(const wchar_t* t, int track) { return (int)wcslen(t) * (g_cw + track); }
static void txt(HDC dc, int x, int y, const wchar_t* t, COLORREF c, int align, double s) {   // align: 0 left, 1 center, 2 right
    int track = S(1.4, s), w = txtW(t, track);
    if (align == 1) x -= w / 2; else if (align == 2) x -= w;
    HGDIOBJ o = SelectObject(dc, g_font); SetTextColor(dc, c); SetBkMode(dc, TRANSPARENT);
    for (int i = 0; t[i]; i++) TextOutW(dc, x + i * (g_cw + track), y, &t[i], 1);
    SelectObject(dc, o);
}
static void drawGroup(HDC dc, int x, int y, int val, int ndig, double p, double c) {
    wchar_t buf[12]; swprintf(buf, 12, L"%0*d", ndig, val);
    for (int k = 0; k < ndig; k++) {
        int dgt = buf[k] - L'0'; int gx = x + (int)(k * (5 * p + 1.6 * p));
        for (int r = 0; r < 7; r++) for (int col = 0; col < 5; col++)
            if (GLYPH[dgt][r][col] == '1') rect(dc, gx + (int)(col * p), y + (int)(r * p), (int)c, (int)c, C_WHITE);
    }
}
static int groupW(int ndig, double p) { return (int)(ndig * 5 * p + (ndig - 1) * 1.6 * p); }

static void drawWidget(HDC dc, int W, int H, double s, ULONGLONG now) {
    HBRUSH b = CreateSolidBrush(C_CARB1); HPEN np = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, np);
    RoundRect(dc, 0, 0, W + 1, H + 1, S(56, s), S(56, s));
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b);

    ULONGLONG tgt = toFt(g_cfg.target), st0 = toFt(g_cfg.start);
    long long remS = tgt > now ? (long long)((tgt - now) / SEC) : 0;
    long long total = tgt > st0 ? (long long)((tgt - st0) / SEC) : 0;
    long long da = remS / 86400, h = remS % 86400 / 3600, m = remS % 3600 / 60, sec = remS % 60;
    int dd = da > 999 ? 4 : da > 99 ? 3 : 2;

    int pad = S(64, s), hy = S(64, s);
    HBRUSH rb = CreateSolidBrush(C_RED); HPEN np2 = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ o1 = SelectObject(dc, rb), o2 = SelectObject(dc, np2); int ld = S(13, s);
    Ellipse(dc, pad, hy + (g_fontH - ld) / 2 + S(1, s), pad + ld + 1, hy + (g_fontH - ld) / 2 + ld + S(1, s) + 1);
    SelectObject(dc, o1); SelectObject(dc, o2); DeleteObject(rb);
    int tx = pad + ld + S(14, s);
    txt(dc, tx, hy, L"SIGNAL", C_WHITE, 0, s);
    if (g_cfg.title[0]) { wchar_t t[40]; swprintf(t, 40, L"/ %s", g_cfg.title); txt(dc, tx + txtW(L"SIGNAL ", S(1.4, s)), hy, t, C_GREY6, 0, s); }
    wchar_t lbl[64]; fmtTarget(lbl, 64, g_cfg.target);
    txt(dc, W - pad, hy, lbl, C_GREY6, 2, s);

    double p = 21.0 * s, c = 18.0 * s;
    int gw[4] = { groupW(dd, p), groupW(2, p), groupW(2, p), groupW(2, p) };
    int sepW = (int)(4.0 * p), tot = gw[0] + gw[1] + gw[2] + gw[3] + 3 * sepW;
    int x = (W - tot) / 2, cy = S(178, s);
    int vals[4] = { (int)da, (int)h, (int)m, (int)sec }, nd[4] = { dd, 2, 2, 2 };
    const wchar_t* lab[4] = { L"DAYS", L"HOURS", L"MINUTES", L"SECONDS" };
    for (int i = 0; i < 4; i++) {
        drawGroup(dc, x, cy, vals[i], nd[i], p, c);
        txt(dc, x + gw[i] / 2, cy + (int)(7 * p) + S(34, s), lab[i], C_GREY6, 1, s);
        x += gw[i];
        if (i < 3) {
            int sx = x + sepW / 2 - (int)(c / 2);
            rect(dc, sx, cy + (int)(2 * p), (int)c, (int)c, C_CARB4);
            rect(dc, sx, cy + (int)(4 * p), (int)c, (int)c, C_CARB4);
            x += sepW;
        }
    }

    rect(dc, pad, S(452, s), W - 2 * pad, S(1, s) > 1 ? S(1, s) : 1, C_CARB3);

    double frac = total > 0 ? (now > st0 ? (double)((long long)((now - st0) / SEC)) / (double)total : 0.0) : 1.0;
    if (frac < 0) frac = 0; if (frac > 1) frac = 1;
    wchar_t t[64]; int fy = S(486, s);
    txt(dc, pad, fy, L"ELAPSED ", C_GREY5, 0, s);
    swprintf(t, 64, L"%02d%%", (int)(frac * 100)); txt(dc, pad + txtW(L"ELAPSED ", S(1.4, s)), fy, t, C_GREY7, 0, s);
    wchar_t num[32]; swprintf(num, 32, L"%lld", remS / 60);
    wchar_t nf[48]; int L = (int)wcslen(num), j = 0; for (int i = 0; i < L; i++) { if (i && (L - i) % 3 == 0) nf[j++] = L','; nf[j++] = num[i]; } nf[j] = 0;
    swprintf(t, 64, L"REMAINING %s MIN", nf); int rw = txtW(t, S(1.4, s));
    swprintf(t, 64, L" %s MIN", nf);           int tw = txtW(t, S(1.4, s));
    txt(dc, W - pad - tw, fy, t, C_GREY7, 0, s);
    txt(dc, W - pad - rw, fy, L"REMAINING", C_GREY5, 0, s);

    int N = 60, sy = S(526, s), sh = S(27, s), gap = S(4.5, s);
    int sw = ((W - 2 * pad) - gap * (N - 1)) / N, on = (int)(frac * N);
    for (int i = 0; i < N; i++) rect(dc, pad + i * (sw + gap), sy, sw, sh, i < on ? (i == on - 1 ? C_RED : C_WHITE) : C_CARB3);
    fmtDate(lbl, 64, g_cfg.start); txt(dc, pad, S(584, s), lbl, C_GREY5, 0, s);
    fmtDate(lbl, 64, g_cfg.target); txt(dc, W - pad, S(584, s), lbl, C_GREY5, 2, s);
}

static void widgetRect(const RECT& m, RECT* out, double* s) {
    double sc = (m.right - m.left) / 1920.0;
    int w = (int)(1472 * sc), h = (int)(656 * sc);
    int cx = (m.left + m.right) / 2 - g_origin.x, cy = (m.top + m.bottom) / 2 - g_origin.y;
    out->left = cx - w / 2; out->top = cy - h / 2; out->right = out->left + w; out->bottom = out->top + h; *s = sc;
}
static void ensureBuf(HDC ref, int w, int h) {
    if (g_buf && g_bw >= w && g_bh >= h) return;
    if (g_buf) { DeleteObject(g_buf); DeleteDC(g_bufDC); }
    g_bufDC = CreateCompatibleDC(ref); g_buf = CreateCompatibleBitmap(ref, w, h); SelectObject(g_bufDC, g_buf); g_bw = w; g_bh = h;
}
static void paintWidgets(HDC wdc) {
    ULONGLONG now = nowFt();
    for (int i = 0; i < g_nmon; i++) {
        RECT wr; double s; widgetRect(g_mons[i].r, &wr, &s);
        int w = wr.right - wr.left, h = wr.bottom - wr.top;
        ensureBuf(wdc, w + 2, h + 2);
        SetBrushOrgEx(g_bufDC, -wr.left, -wr.top, NULL);   // dot pattern aligned to the window so the corners match
        RECT all = { 0, 0, w + 2, h + 2 }; FillRect(g_bufDC, &all, g_dotBrush);
        SetBrushOrgEx(g_bufDC, 0, 0, NULL);
        static double lastS = 0; if (lastS != s) { makeFont(s); lastS = s; }
        drawWidget(g_bufDC, w, h, s, now);
        BitBlt(wdc, wr.left, wr.top, w, h, g_bufDC, 0, 0, SRCCOPY);
    }
}
static void paintAll(HDC dc) {
    HRGN rg = CreateRectRgn(0, 0, g_vw, g_vh);
    for (int i = 0; i < g_nmon; i++) { RECT wr; double s; widgetRect(g_mons[i].r, &wr, &s);
        HRGN h = CreateRectRgn(wr.left, wr.top, wr.right, wr.bottom); CombineRgn(rg, rg, h, RGN_DIFF); DeleteObject(h); }
    SelectClipRgn(dc, rg); DeleteObject(rg);
    SetBrushOrgEx(dc, 0, 0, NULL);
    RECT all = { 0, 0, g_vw, g_vh }; FillRect(dc, &all, g_dotBrush);
    SelectClipRgn(dc, NULL);
    paintWidgets(dc);
}
static void repaintWallpaper() { if (g_hwnd) InvalidateRect(g_hwnd, NULL, FALSE); }

// ---- attach behind the desktop icons -----------------------------------------
static HWND g_defView, g_workerW;
static BOOL CALLBACK FindDV(HWND h, LPARAM) {
    HWND dv = FindWindowExW(h, NULL, L"SHELLDLL_DefView", NULL);
    if (dv) { g_defView = dv; g_workerW = FindWindowExW(NULL, h, L"WorkerW", NULL); return FALSE; }
    return TRUE;
}
// Returns NULL on success, otherwise a message describing why the wallpaper couldn't be attached.
static const wchar_t* attach() {
    HWND prog = FindWindowW(L"Progman", NULL);
    if (!prog) return L"Couldn't find the Windows desktop window (Progman).\n\nIs Explorer running? Start it (Task Manager > Run new task > explorer.exe) and launch Signal Countdown again.";
    DWORD_PTR r; SendMessageTimeoutW(prog, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &r);
    SendMessageTimeoutW(prog, 0x052C, 0, 0, SMTO_NORMAL, 1000, &r);
    g_defView = g_workerW = NULL; EnumWindows(FindDV, 0);

    g_origin.x = GetSystemMetrics(SM_XVIRTUALSCREEN); g_origin.y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    g_vw = GetSystemMetrics(SM_CXVIRTUALSCREEN); g_vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    g_nmon = 0; EnumDisplayMonitors(NULL, NULL, MonProc, 0);
    if (!g_nmon) return L"Windows reported no display monitors, so there is nowhere to draw the countdown.";

    LONG st = GetWindowLongW(g_hwnd, GWL_STYLE);
    st = (st & ~WS_POPUP) | WS_CHILD | WS_VISIBLE; SetWindowLongW(g_hwnd, GWL_STYLE, st);
    HWND parent, innerW = FindWindowExW(prog, NULL, L"WorkerW", NULL);
    if (innerW) parent = innerW;            // Win11 24H2+: WorkerW lives inside Progman
    else if (g_workerW) parent = g_workerW; // classic Win10 / older Win11 layout
    else parent = prog;
    SetParent(g_hwnd, parent);
    if (GetParent(g_hwnd) != parent) return L"Windows refused to attach the countdown to the desktop.\n\nThis can happen if the desktop is running with different privileges (e.g. Explorer as admin). Restart Explorer and try again.";
    POINT pt = g_origin; MapWindowPoints(NULL, parent, &pt, 1);
    SetWindowPos(g_hwnd, HWND_TOP, pt.x, pt.y, g_vw, g_vh, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    repaintWallpaper();
    return NULL;
}
static void arm() { SetTimer(g_hwnd, 1, 1000 - (GetTickCount() % 1000) + 15, NULL); }

static LRESULT CALLBACK WallProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_TIMER: { HDC dc = GetDC(h); paintWidgets(dc); ReleaseDC(h, dc); arm(); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paintAll(dc); EndPaint(h, &ps); return 0; }
    case WM_DISPLAYCHANGE: attach(); return 0;
    case WM_SETTINGCHANGE: if (w == SPI_SETWORKAREA) attach(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- tray icon ----------------------------------------------------------------
static void timeLeft(wchar_t* o, size_t n, ULONGLONG tgt, bool shortForm) {
    ULONGLONG now = nowFt();
    if (tgt <= now) { swprintf(o, n, L"The target time has passed"); return; }
    long long s = (long long)((tgt - now) / SEC), d = s / 86400, h = s % 86400 / 3600, mi = s % 3600 / 60;
    if (shortForm) swprintf(o, n, L"%lldd %02lldh %02lldm left", d, h, mi);
    else           swprintf(o, n, L"Time left: %lld day%s, %lld hour%s, %lld minute%s", d, d == 1 ? L"" : L"s", h, h == 1 ? L"" : L"s", mi, mi == 1 ? L"" : L"s");
}
static void trayFill(NOTIFYICONDATAW* n) {
    ZeroMemory(n, sizeof *n); n->cbSize = sizeof *n; n->hWnd = g_ctl; n->uID = 1;
    n->uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; n->uCallbackMessage = WM_TRAY; n->hIcon = g_icon;
    wchar_t t[80]; timeLeft(t, 80, toFt(g_cfg.target), true);
    swprintf(n->szTip, 128, L"%s\n%s", APP_NAME, t);
}
static void trayAdd()    { NOTIFYICONDATAW n; trayFill(&n); g_trayOk = Shell_NotifyIconW(NIM_ADD, &n) != FALSE; }
static void trayUpdate() { if (!g_trayOk) { trayAdd(); return; } NOTIFYICONDATAW n; trayFill(&n); Shell_NotifyIconW(NIM_MODIFY, &n); }
static void trayRemove() { NOTIFYICONDATAW n; trayFill(&n); Shell_NotifyIconW(NIM_DELETE, &n); g_trayOk = false; }

// ---- settings window ------------------------------------------------------------
enum { ID_TITLE = 201, ID_TDATE, ID_TTIME, ID_SDATE, ID_AUTO, ID_UNINST };
static HWND g_eTitle, g_eTDate, g_eTTime, g_eSDate, g_cAuto, g_lInfo;
static HFONT g_uiFont, g_monoFont; static int g_dpi = 96;
static HBRUSH g_bgBr, g_fieldBr;
static bool g_ready, g_autoChk, g_infoErr, g_bad[4];
#define C_FIELD RGB(0x1c,0x1c,0x1c)
static int K(int v) { return MulDiv(v, g_dpi, 96); }
static const int FX[4] = { 28, 28, 240, 28 }, FY[4] = { 100, 164, 164, 228 }, FW[4] = { 364, 200, 152, 200 }, FH = 30;

static HWND mk(HWND par, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT f = NULL) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, K(x), K(y), K(w), K(h), par, (HMENU)(INT_PTR)id, g_hi, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)(f ? f : g_uiFont), TRUE); return c;
}
static HWND mkField(HWND par, int i, const wchar_t* text, int id) {
    HWND e = mk(par, L"EDIT", text, WS_TABSTOP | ES_AUTOHSCROLL, FX[i] + 10, FY[i] + 6, FW[i] - 20, 18, id);
    SendMessageW(e, EM_LIMITTEXT, 24, 0); return e;
}
static bool parseNums(const wchar_t* s, int n, unsigned* v) {      // n integers separated by anything non-numeric
    wchar_t b[64]; wcsncpy_s(b, s, 63); for (wchar_t* p = b; *p; p++) if (*p < L'0' || *p > L'9') *p = L' ';
    wchar_t* p = b;
    for (int c = 0; c < n; c++) { while (*p == L' ') p++; if (!*p) return false; v[c] = wcstoul(p, &p, 10); }
    while (*p == L' ') p++; return *p == 0;
}
static bool parseDateStr(const wchar_t* s, SYSTEMTIME* o) {
    unsigned v[3]; if (!parseNums(s, 3, v) || v[0] < 2000 || v[0] > 2099) return false;
    SYSTEMTIME t = {}; t.wYear = (WORD)v[0]; t.wMonth = (WORD)v[1]; t.wDay = (WORD)v[2];
    FILETIME f; if (!SystemTimeToFileTime(&t, &f)) return false;
    *o = t; return true;
}
static bool readForm(SYSTEMTIME* t, SYSTEMTIME* s) {
    wchar_t b[64]; SYSTEMTIME d, sd; unsigned hm[2] = { 0, 0 };
    GetWindowTextW(g_eTDate, b, 64); g_bad[1] = !parseDateStr(b, &d);
    GetWindowTextW(g_eTTime, b, 64); g_bad[2] = !parseNums(b, 2, hm) || hm[0] > 23 || hm[1] > 59;
    GetWindowTextW(g_eSDate, b, 64); g_bad[3] = !parseDateStr(b, &sd);
    g_bad[0] = false;
    if (g_bad[1] || g_bad[2] || g_bad[3]) return false;
    *t = d; t->wHour = (WORD)hm[0]; t->wMinute = (WORD)hm[1]; *s = sd; return true;
}
static void updateInfo() {
    if (!g_ready) return;
    SYSTEMTIME t, s; wchar_t b[128]; g_infoErr = false;
    if (!readForm(&t, &s)) { g_infoErr = true; SetWindowTextW(g_lInfo, L"Use dates as YYYY-MM-DD and time as HH:MM."); }
    else if (toFt(s) >= toFt(t)) { g_infoErr = g_bad[3] = true; SetWindowTextW(g_lInfo, L"The start date must be before the target."); }
    else { timeLeft(b, 128, toFt(t), false); SetWindowTextW(g_lInfo, b); }
    InvalidateRect(g_dlg, NULL, FALSE); InvalidateRect(g_lInfo, NULL, TRUE);
}

static void quitApp();
static void doUninstall(HWND owner) {
    wchar_t q[900];
    swprintf(q, 900, L"This will:\n\n  • stop the countdown (your normal wallpaper comes back)\n  • remove it from Windows startup\n  • delete the folder %s\n\nContinue?", g_dir);
    if (MessageBoxW(owner, q, L"Uninstall Signal Countdown", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    DWORD e = setAutostart(false);
    if (e) { problem(owner, L"Couldn't remove the startup entry, so nothing was uninstalled.", e); return; }
    // The exe is locked while we run, so a detached helper deletes the folder once we've exited.
    wchar_t cmd[2 * MAX_PATH + 160];
    swprintf(cmd, 2 * MAX_PATH + 160, L"cmd.exe /c for /l %%i in (1,1,15) do (rd /s /q \"%s\" 2>nul & if not exist \"%s\" exit & ping -n 2 127.0.0.1 >nul)", g_dir, g_dir);
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, NULL, NULL, &si, &pi)) {
        DWORD ce = GetLastError(); setAutostart(g_cfg.autostart != 0);
        problem(owner, L"Couldn't start the cleanup helper (cmd.exe), so nothing was uninstalled.", ce); return;
    }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    quitApp();
}

static bool saveFromForm(HWND dlg) {
    SYSTEMTIME t, s; updateInfo();
    if (!readForm(&t, &s) || toFt(s) >= toFt(t)) { msg(dlg, L"Please fix the highlighted fields first.", MB_ICONWARNING); return false; }
    Cfg old = g_cfg;
    g_cfg.target = t; g_cfg.start = s;
    GetWindowTextW(g_eTitle, g_cfg.title, 24); CharUpperBuffW(g_cfg.title, (DWORD)wcslen(g_cfg.title));
    g_cfg.autostart = g_autoChk;
    DWORD e = saveCfg();
    if (e) { g_cfg = old; problem(dlg, L"Couldn't save your settings.", e); return false; }
    e = setAutostart(g_cfg.autostart != 0);
    if (e) problem(dlg, L"Settings saved, but Windows wouldn't let me change the startup entry.", e);
    repaintWallpaper(); trayUpdate();
    return true;
}

static void drawButton(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC; RECT r = d->rcItem; wchar_t t[64]; GetWindowTextW(d->hwndItem, t, 64);
    bool sel = (d->itemState & ODS_SELECTED) != 0, foc = (d->itemState & ODS_FOCUS) != 0;
    HBRUSH bg = CreateSolidBrush(C_CARB1); FillRect(dc, &r, bg); DeleteObject(bg);
    SelectObject(dc, g_uiFont); SetBkMode(dc, TRANSPARENT);
    if (d->CtlID == ID_AUTO) {
        int bs = K(16); RECT b = { r.left, (r.top + r.bottom - bs) / 2, r.left + bs, (r.top + r.bottom - bs) / 2 + bs };
        HBRUSH fr = CreateSolidBrush(foc ? C_GREY7 : C_GREY5); FrameRect(dc, &b, fr); DeleteObject(fr);
        if (g_autoChk) { RECT in = { b.left + K(4), b.top + K(4), b.right - K(4), b.bottom - K(4) }; HBRUSH w = CreateSolidBrush(C_WHITE); FillRect(dc, &in, w); DeleteObject(w); }
        RECT tr = { r.left + bs + K(10), r.top, r.right, r.bottom };
        SetTextColor(dc, C_GREY7); DrawTextW(dc, t, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
        return;
    }
    bool primary = d->CtlID == IDOK;
    COLORREF fill = primary ? (sel ? C_GREY7 : C_WHITE) : (sel ? C_CARB3 : C_CARB1);
    HBRUSH fb = CreateSolidBrush(fill); FillRect(dc, &r, fb); DeleteObject(fb);
    if (!primary) { HBRUSH fr = CreateSolidBrush(foc ? C_GREY5 : C_CARB4); FrameRect(dc, &r, fr); DeleteObject(fr); }
    else if (foc) { RECT in = { r.left + 2, r.top + 2, r.right - 2, r.bottom - 2 }; HBRUSH fr = CreateSolidBrush(C_RED); FrameRect(dc, &in, fr); DeleteObject(fr); }
    SetTextColor(dc, primary ? RGB(0, 0, 0) : (d->CtlID == ID_UNINST ? C_RED : C_GREY7));
    DrawTextW(dc, t, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

static void paintSettings(HWND h) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
    RECT cr; GetClientRect(h, &cr);
    HBRUSH bg = CreateSolidBrush(C_CARB1); FillRect(dc, &cr, bg); DeleteObject(bg);
    // header: red dot, SIGNAL / SETTINGS, rule
    HBRUSH rb = CreateSolidBrush(C_RED); HGDIOBJ ob = SelectObject(dc, rb), op = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, K(28), K(30), K(28) + K(11), K(30) + K(11)); SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(rb);
    SelectObject(dc, g_monoFont); SetBkMode(dc, TRANSPARENT); SetTextCharacterExtra(dc, K(1));
    SetTextColor(dc, C_WHITE); TextOutW(dc, K(48), K(27), L"SIGNAL", 6);
    SIZE sz; GetTextExtentPoint32W(dc, L"SIGNAL ", 7, &sz);
    SetTextColor(dc, C_GREY6); TextOutW(dc, K(48) + sz.cx, K(27), L"/ SETTINGS", 10);
    SetTextCharacterExtra(dc, 0);
    RECT rule = { K(28), K(62), K(392), K(62) + 1 }; HBRUSH rl = CreateSolidBrush(C_CARB3); FillRect(dc, &rule, rl); DeleteObject(rl);
    // field frames
    HBRUSH fill = CreateSolidBrush(C_FIELD), norm = CreateSolidBrush(C_CARB4), bad = CreateSolidBrush(C_RED);
    for (int i = 0; i < 4; i++) {
        RECT f = { K(FX[i]), K(FY[i]), K(FX[i] + FW[i]), K(FY[i] + FH) };
        FillRect(dc, &f, fill); FrameRect(dc, &f, g_bad[i] ? bad : norm);
    }
    DeleteObject(fill); DeleteObject(norm); DeleteObject(bad);
    EndPaint(h, &ps);
}

static void darkTitleBar(HWND h) {
    HMODULE dm = LoadLibraryW(L"dwmapi.dll"); if (!dm) return;
    typedef HRESULT (WINAPI *Fn)(HWND, DWORD, LPCVOID, DWORD);
    Fn f = (Fn)GetProcAddress(dm, "DwmSetWindowAttribute");
    if (f) { BOOL on = TRUE; COLORREF cap = C_CARB1, txt = C_GREY7;
             f(h, 20, &on, sizeof on); f(h, 19, &on, sizeof on);      // dark mode (Win10 20H1+ / Win11)
             f(h, 35, &cap, sizeof cap); f(h, 36, &txt, sizeof txt); } // caption colours (Win11)
    FreeLibrary(dm);
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: {
        wchar_t b[32];
        mk(h, L"STATIC", L"TITLE", SS_LEFT, 28, 80, 300, 16, 0, g_monoFont);
        g_eTitle = mkField(h, 0, g_cfg.title, ID_TITLE); SendMessageW(g_eTitle, EM_LIMITTEXT, 20, 0);
        mk(h, L"STATIC", L"TARGET DATE  (YYYY-MM-DD)", SS_LEFT, 28, 144, 200, 16, 0, g_monoFont);
        mk(h, L"STATIC", L"TIME  (24 H)", SS_LEFT, 240, 144, 152, 16, 0, g_monoFont);
        swprintf(b, 32, L"%04d-%02d-%02d", g_cfg.target.wYear, g_cfg.target.wMonth, g_cfg.target.wDay); g_eTDate = mkField(h, 1, b, ID_TDATE);
        swprintf(b, 32, L"%02d:%02d", g_cfg.target.wHour, g_cfg.target.wMinute);                         g_eTTime = mkField(h, 2, b, ID_TTIME);
        mk(h, L"STATIC", L"PROGRESS BAR STARTS", SS_LEFT, 28, 208, 200, 16, 0, g_monoFont);
        swprintf(b, 32, L"%04d-%02d-%02d", g_cfg.start.wYear, g_cfg.start.wMonth, g_cfg.start.wDay);     g_eSDate = mkField(h, 3, b, ID_SDATE);
        mk(h, L"STATIC", L"BAR FILLS FROM\nHERE TO TARGET", SS_LEFT, 240, 228, 152, 32, 0, g_monoFont);
        g_lInfo = mk(h, L"STATIC", L"", SS_LEFT, 28, 276, 364, 18, 0);
        g_autoChk = g_cfg.autostart != 0;
        g_cAuto = mk(h, L"BUTTON", L"Start with Windows", WS_TABSTOP | BS_OWNERDRAW, 28, 304, 364, 22, ID_AUTO);
        mk(h, L"BUTTON", L"Uninstall…", WS_TABSTOP | BS_OWNERDRAW, 28, 348, 104, 34, ID_UNINST);
        mk(h, L"BUTTON", L"Cancel", WS_TABSTOP | BS_OWNERDRAW, 216, 348, 84, 34, IDCANCEL);
        mk(h, L"BUTTON", L"Save", WS_TABSTOP | BS_OWNERDRAW, 308, 348, 84, 34, IDOK);
        g_ready = true; updateInfo();
        SetTimer(h, 1, 30000, NULL);
        return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintSettings(h); return 0;
    case WM_DRAWITEM: drawButton((const DRAWITEMSTRUCT*)l); return TRUE;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)w, C_WHITE); SetBkColor((HDC)w, C_FIELD); return (LRESULT)g_fieldBr;
    case WM_CTLCOLORSTATIC: {
        bool info = (HWND)l == g_lInfo;
        SetTextColor((HDC)w, info ? (g_infoErr ? C_RED : C_GREY7) : C_GREY6); SetBkColor((HDC)w, C_CARB1); return (LRESULT)g_bgBr; }
    case DM_GETDEFID: return MAKELONG(IDOK, DC_HASDEFID);
    case WM_TIMER: updateInfo(); return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case ID_TITLE: case ID_TDATE: case ID_TTIME: case ID_SDATE: if (HIWORD(w) == EN_CHANGE) updateInfo(); return 0;
        case ID_AUTO: g_autoChk = !g_autoChk; InvalidateRect(g_cAuto, NULL, TRUE); return 0;
        case IDOK: if (saveFromForm(h)) DestroyWindow(h); return 0;
        case IDCANCEL: DestroyWindow(h); return 0;
        case ID_UNINST: doUninstall(h); return 0;
        }
        break;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: g_dlg = NULL; g_ready = false; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void showSettings() {
    if (g_dlg) { ShowWindow(g_dlg, SW_RESTORE); SetForegroundWindow(g_dlg); return; }
    HDC sd = GetDC(NULL); g_dpi = GetDeviceCaps(sd, LOGPIXELSX); ReleaseDC(NULL, sd);
    if (g_uiFont) { DeleteObject(g_uiFont); DeleteObject(g_monoFont); }
    g_uiFont   = CreateFontW(-MulDiv(10, g_dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_monoFont = CreateFontW(-MulDiv(8, g_dpi, 72) - 1, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    if (!g_bgBr) { g_bgBr = CreateSolidBrush(C_CARB1); g_fieldBr = CreateSolidBrush(C_FIELD); }
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, ex = WS_EX_CONTROLPARENT;
    RECT rc = { 0, 0, K(420), K(400) }; AdjustWindowRectEx(&rc, style, FALSE, ex);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_dlg = CreateWindowExW(ex, SET_CLS, L"Signal Countdown – Settings", style, wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h, NULL, NULL, g_hi, NULL);
    if (!g_dlg) { problem(NULL, L"Couldn't open the settings window.", GetLastError()); return; }
    darkTitleBar(g_dlg);
    ShowWindow(g_dlg, SW_SHOW); SetForegroundWindow(g_dlg);
}

// ---- control window (tray + lifetime) ----------------------------------------------
static void quitApp() {
    trayRemove();
    if (g_dlg) DestroyWindow(g_dlg);
    if (g_hwnd) DestroyWindow(g_hwnd);
    DestroyWindow(g_ctl);
}
static void trayMenu() {
    HMENU mn = CreatePopupMenu();
    AppendMenuW(mn, MF_STRING, IDM_SETTINGS, L"Settings…");
    SetMenuDefaultItem(mn, IDM_SETTINGS, FALSE);
    AppendMenuW(mn, MF_STRING | (g_cfg.autostart ? MF_CHECKED : 0), IDM_AUTOSTART, L"Start with Windows");
    AppendMenuW(mn, MF_STRING, IDM_OPENDIR, L"Open data folder");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mn, MF_STRING, IDM_UNINSTALL, L"Uninstall…");
    AppendMenuW(mn, MF_STRING, IDM_EXIT, L"Exit");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_ctl);
    TrackPopupMenu(mn, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_ctl, NULL);
    PostMessageW(g_ctl, WM_NULL, 0, 0);
    DestroyMenu(mn);
}
static LRESULT CALLBACK CtlProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_taskbarMsg && g_taskbarMsg) { attach(); trayAdd(); return 0; }   // Explorer restarted
    switch (m) {
    case WM_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP) showSettings();
        else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) trayMenu();
        return 0;
    case WM_SHOWSETTINGS: showSettings(); return 0;
    case WM_TIMER: trayUpdate(); return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDM_SETTINGS: showSettings(); break;
        case IDM_AUTOSTART: {
            bool on = !g_cfg.autostart; DWORD e = setAutostart(on);
            if (e) { problem(NULL, L"Windows wouldn't let me change the startup entry.", e); break; }
            g_cfg.autostart = on; saveCfg(); break; }
        case IDM_OPENDIR: ShellExecuteW(NULL, L"open", g_dir, NULL, NULL, SW_SHOWNORMAL); break;
        case IDM_UNINSTALL: doUninstall(NULL); break;
        case IDM_EXIT: quitApp(); break;
        }
        return 0;
    case WM_CLOSE: quitApp(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- install / startup checks ----------------------------------------------------------
struct FindCtx { const wchar_t* cls; HWND h; };
static BOOL CALLBACK FindCls(HWND h, LPARAM l) {
    FindCtx* c = (FindCtx*)l; wchar_t n[128];
    if (GetClassNameW(h, n, 128) && !wcscmp(n, c->cls)) { c->h = h; return FALSE; }
    return TRUE;
}
static HWND findByClass(const wchar_t* cls) { FindCtx c = { cls, NULL }; EnumChildWindows(GetDesktopWindow(), FindCls, (LPARAM)&c); return c.h; }

// Stops a running copy (this version via its control window, or an older build by killing it).
static void stopRunning() {
    for (int pass = 0; pass < 2; pass++) {
        HWND w = findByClass(pass == 0 ? CTL_CLS : WALL_CLS); if (!w) continue;
        DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
        if (!pid || pid == GetCurrentProcessId()) continue;
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid); if (!p) continue;
        if (pass == 0) PostMessageW(w, WM_CLOSE, 0, 0); else TerminateProcess(p, 0);
        if (WaitForSingleObject(p, 4000) == WAIT_TIMEOUT) { TerminateProcess(p, 0); WaitForSingleObject(p, 2000); }
        CloseHandle(p);
    }
}
static bool checkWindowsVersion() {
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW*);
    RtlGetVersionFn fn = (RtlGetVersionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW vi = { sizeof vi };
    if (fn && fn(&vi) == 0 && vi.dwMajorVersion < 10) {
        wchar_t b[300];
        swprintf(b, 300, L"Signal Countdown needs Windows 10 or Windows 11.\n\nThis PC is running Windows %lu.%lu (build %lu).", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber);
        problem(NULL, b); return false;
    }
    return true;
}
static int installAndLaunch(const wchar_t* self) {
    if (!CreateDirectoryW(g_dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
        problem(NULL, L"Couldn't create the install folder in your AppData:\n\n" , GetLastError()); return 1;
    }
    stopRunning();
    BOOL ok = FALSE; DWORD e = 0;
    for (int i = 0; i < 20 && !ok; i++) {            // the old exe can stay locked for a moment after exit
        ok = CopyFileW(self, g_exe, FALSE);
        if (!ok) { e = GetLastError(); Sleep(250); }
    }
    if (!ok) {
        wchar_t b[700]; swprintf(b, 700, L"Couldn't copy Signal Countdown to:\n%s\n\nIf it is already running, quit it from its tray icon and try again. Security software can also block writes to AppData.", g_exe);
        problem(NULL, b, e); return 1;
    }
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi; wchar_t cmd[MAX_PATH + 4]; swprintf(cmd, MAX_PATH + 4, L"\"%s\"", g_exe);
    if (!CreateProcessW(g_exe, cmd, NULL, NULL, FALSE, 0, NULL, g_dir, &si, &pi)) {
        problem(NULL, L"Installed, but Windows wouldn't start the program. Security software may have blocked it.", GetLastError()); return 1;
    }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return 0;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    g_hi = hi;
    if (!checkWindowsVersion()) return 1;

    wchar_t la[MAX_PATH], self[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
    if (!n || n >= MAX_PATH) { problem(NULL, L"The LOCALAPPDATA folder isn't available for this user account, so there is nowhere to install to."); return 1; }
    if (!GetModuleFileNameW(NULL, self, MAX_PATH)) { problem(NULL, L"Couldn't work out where this program is running from.", GetLastError()); return 1; }
    swprintf(g_dir, MAX_PATH, L"%s\\%s", la, APP_DIR);
    swprintf(g_exe, MAX_PATH, L"%s\\SignalCountdown.exe", g_dir);
    swprintf(g_ini, MAX_PATH, L"%s\\config.ini", g_dir);

    if (_wcsicmp(self, g_exe) != 0) return installAndLaunch(self);    // first run / update: copy to AppData and relaunch from there

    HANDLE mx = CreateMutexW(NULL, TRUE, L"Local\\SignalCountdownWallpaper");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {                       // already running: just open its settings
        HWND c = findByClass(CTL_CLS); if (c) PostMessageW(c, WM_SHOWSETTINGS, 0, 0);
        return 0;
    }
    SetProcessDPIAware();
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_STANDARD_CLASSES };
    if (!InitCommonControlsEx(&ic)) { problem(NULL, L"Windows' common controls library (comctl32.dll) couldn't be loaded. A Windows repair (sfc /scannow) may be needed."); return 1; }

    bool haveCfg = loadCfg();
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    g_icon    = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    g_iconBig = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    if (!g_icon) g_icon = LoadIconW(NULL, IDI_APPLICATION);

    // 12px dot-grid tile (faint dots on OLED black)
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = 12; bi.bmiHeader.biHeight = -12; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    DWORD* px; HBITMAP tile = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void**)&px, NULL, 0);
    if (!tile) { problem(NULL, L"Couldn't create the background bitmap (out of GDI resources?).", GetLastError()); return 1; }
    for (int i = 0; i < 144; i++) px[i] = 0;
    px[5 * 12 + 5] = px[5 * 12 + 6] = px[6 * 12 + 5] = px[6 * 12 + 6] = 0x00242424;
    g_dotBrush = CreatePatternBrush(tile);

    WNDCLASSW wc = {}; wc.lpfnWndProc = WallProc; wc.hInstance = hi; wc.lpszClassName = WALL_CLS; wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    WNDCLASSW cc = {}; cc.lpfnWndProc = CtlProc;  cc.hInstance = hi; cc.lpszClassName = CTL_CLS;
    WNDCLASSW sc = {}; sc.lpfnWndProc = SettingsProc; sc.hInstance = hi; sc.lpszClassName = SET_CLS; sc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    sc.hbrBackground = CreateSolidBrush(C_CARB1); sc.hIcon = g_iconBig;
    if (!RegisterClassW(&wc) || !RegisterClassW(&cc) || !RegisterClassW(&sc)) { problem(NULL, L"Couldn't register the program's windows.", GetLastError()); return 1; }

    g_ctl  = CreateWindowExW(0, CTL_CLS, APP_NAME, WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED, WALL_CLS, APP_NAME, WS_POPUP, 0, 0, 100, 100, NULL, NULL, hi, NULL);
    if (!g_ctl || !g_hwnd) { problem(NULL, L"Couldn't create the program's windows.", GetLastError()); return 1; }
    SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
    if (const wchar_t* err = attach()) { problem(NULL, err); return 1; }
    arm();
    SetTimer(g_ctl, 1, 60000, NULL);
    trayAdd();

    if (haveCfg && g_cfg.autostart) setAutostart(true);   // keep the startup entry pointing at this exe
    if (!haveCfg) {                                   // first run: write defaults, enable autostart, ask for a date
        DWORD e = saveCfg(); if (e) problem(NULL, L"Couldn't write the settings file to the install folder.", e);
        e = setAutostart(true); if (e) problem(NULL, L"Installed, but couldn't add the startup entry, so it won't start with Windows.", e);
        showSettings();
    }

    MSG ms;
    while (GetMessageW(&ms, NULL, 0, 0)) {
        if (g_dlg && IsDialogMessageW(g_dlg, &ms)) continue;
        TranslateMessage(&ms); DispatchMessageW(&ms);
    }
    ReleaseMutex(mx);
    return 0;
}
