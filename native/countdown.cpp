// Signal countdown live wallpaper - native GDI, no dependencies.
// Attaches a window behind the desktop icons and redraws once per second.
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

// ---- configuration ---------------------------------------------------------
static const int T_Y = 2026, T_M = 12, T_D = 15, T_H = 15, T_MIN = 0;   // target (local time)
static const int S_Y = 2026, S_M = 1,  S_D = 1;                          // progress bar start
static const wchar_t* TARGET_LABEL = L"15 DEC 2026 · 15:00";
static const wchar_t* START_LABEL  = L"01 JAN 2026";
static const wchar_t* END_LABEL    = L"15 DEC 2026";

// ---- Signal palette --------------------------------------------------------
#define C_BLACK  RGB(0,0,0)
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
 {"01110","10001","10001","01111","00001","00010","01100"},
 {"01110","10001","10001","01110","10001","10001","01110"},
 {"01110","10001","10001","01111","00001","00010","01100"}};

// ---- globals ---------------------------------------------------------------
static HWND   g_hwnd;
static HBRUSH g_dotBrush;
static UINT   g_taskbarMsg;
static POINT  g_origin;                 // virtual screen origin
static int    g_vw, g_vh;
static HBITMAP g_buf; static HDC g_bufDC; static int g_bw, g_bh;
static HFONT  g_font; static int g_fontH, g_cw;
static const wchar_t* CLS = L"SignalCountdownWallpaper";

struct Mon { RECT r; };
static Mon g_mons[8]; static int g_nmon;

static BOOL CALLBACK MonProc(HMONITOR, HDC, LPRECT r, LPARAM) {
    if (g_nmon < 8) g_mons[g_nmon++].r = *r; return TRUE;
}

// ---- time ------------------------------------------------------------------
static ULONGLONG ft(int y,int mo,int d,int h,int mi,int s){
    SYSTEMTIME st = {}; st.wYear=y; st.wMonth=mo; st.wDay=d; st.wHour=h; st.wMinute=mi; st.wSecond=s;
    FILETIME f; SystemTimeToFileTime(&st,&f); return ((ULONGLONG)f.dwHighDateTime<<32)|f.dwLowDateTime;
}
static ULONGLONG nowLocal(){
    SYSTEMTIME st; GetLocalTime(&st); FILETIME f; SystemTimeToFileTime(&st,&f);
    return ((ULONGLONG)f.dwHighDateTime<<32)|f.dwLowDateTime;
}

// ---- drawing ---------------------------------------------------------------
static int S(double v, double s){ return (int)(v*s + 0.5); }
static void rect(HDC dc,int x,int y,int w,int h,COLORREF c){ RECT r={x,y,x+w,y+h}; HBRUSH b=CreateSolidBrush(c); FillRect(dc,&r,b); DeleteObject(b); }

static void makeFont(double s){
    if (g_font) DeleteObject(g_font);
    g_fontH = S(12.5,s);
    g_font = CreateFontW(-g_fontH,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,FIXED_PITCH,L"Consolas");
    HDC d = GetDC(0); HGDIOBJ o = SelectObject(d,g_font); SIZE sz; GetTextExtentPoint32W(d,L"0",1,&sz); g_cw = sz.cx; SelectObject(d,o); ReleaseDC(0,d);
}
// tracked uppercase label. align: 0 left, 1 center, 2 right
static int txtW(const wchar_t* t,int track){ return (int)wcslen(t)*(g_cw+track); }
static void txt(HDC dc,int x,int y,const wchar_t* t,COLORREF c,int align,double s){
    int track = S(1.4,s), w = txtW(t,track);
    if (align==1) x -= w/2; else if (align==2) x -= w;
    HGDIOBJ o = SelectObject(dc,g_font); SetTextColor(dc,c); SetBkMode(dc,TRANSPARENT);
    for (int i=0; t[i]; i++){ TextOutW(dc,x+i*(g_cw+track),y,&t[i],1); }
    SelectObject(dc,o);
}
static int digitW(double p){ return (int)(5*p); }

static void drawGroup(HDC dc,int x,int y,int val,int ndig,double p,double c){
    // returns nothing; caller computes width
    wchar_t buf[8]; swprintf(buf,8,L"%0*d",ndig,val);
    for (int k=0;k<ndig;k++){
        int dgt = buf[k]-L'0';
        int gx = x + (int)(k*(5*p + 1.6*p));
        for (int r=0;r<7;r++) for (int col=0;col<5;col++)
            if (GLYPH[dgt][r][col]=='1')
                rect(dc, gx+(int)(col*p), y+(int)(r*p), (int)c, (int)c, C_WHITE);
    }
}
static int groupW(int ndig,double p){ return (int)(ndig*5*p + (ndig-1)*1.6*p - (p-p)); }

static void drawWidget(HDC dc,int W,int H,double s,ULONGLONG now){
    // fill rounded widget
    HBRUSH b = CreateSolidBrush(C_CARB1); HPEN np = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc,b), op = SelectObject(dc,np);
    RoundRect(dc,0,0,W+1,H+1,S(56,s),S(56,s));
    SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(b);

    ULONGLONG tgt = ft(T_Y,T_M,T_D,T_H,T_MIN,0), st0 = ft(S_Y,S_M,S_D,0,0,0);
    long long remS = tgt>now ? (long long)((tgt-now)/10000000ULL) : 0;
    long long total = (long long)((tgt-st0)/10000000ULL);
    long long da = remS/86400, h = remS%86400/3600, m = remS%3600/60, sec = remS%60;
    int dd = da>99 ? 3 : 2;

    int pad = S(64,s);
    // header
    int hy = S(64,s);
    HBRUSH rb = CreateSolidBrush(C_RED); HPEN np2=(HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ o1=SelectObject(dc,rb), o2=SelectObject(dc,np2); int ld=S(13,s);
    Ellipse(dc,pad,hy+(g_fontH-ld)/2+S(1,s),pad+ld+1,hy+(g_fontH-ld)/2+ld+S(1,s)+1);
    SelectObject(dc,o1); SelectObject(dc,o2); DeleteObject(rb);
    int tx = pad+ld+S(14,s);
    txt(dc,tx,hy,L"SIGNAL",C_WHITE,0,s);
    txt(dc,tx+txtW(L"SIGNAL ",S(1.4,s)),hy,L"/ COUNTDOWN",C_GREY6,0,s);
    txt(dc,W-pad,hy,TARGET_LABEL,C_GREY6,2,s);

    // clock
    double p = 21.0*s, c = 18.0*s;
    int gw[4] = { groupW(dd,p), groupW(2,p), groupW(2,p), groupW(2,p) };
    int sepW = (int)(4.0*p);
    int tot = gw[0]+gw[1]+gw[2]+gw[3]+3*sepW;
    int x = (W-tot)/2, cy = S(178,s);
    int vals[4] = {(int)da,(int)h,(int)m,(int)sec}, nd[4]={dd,2,2,2};
    const wchar_t* lab[4] = {L"DAYS",L"HOURS",L"MINUTES",L"SECONDS"};
    for (int i=0;i<4;i++){
        drawGroup(dc,x,cy,vals[i],nd[i],p,c);
        txt(dc,x+gw[i]/2,cy+(int)(7*p)+S(34,s),lab[i],C_GREY6,1,s);
        x += gw[i];
        if (i<3){
            int sx = x + sepW/2 - (int)(c/2);
            rect(dc,sx,cy+(int)(2*p),(int)c,(int)c,C_CARB4);
            rect(dc,sx,cy+(int)(4*p),(int)c,(int)c,C_CARB4);
            x += sepW;
        }
    }

    // rule
    int ry = S(452,s);
    rect(dc,pad,ry,W-2*pad,1>S(1,s)?1:S(1,s),C_CARB3);

    // progress
    double frac = total>0 ? (double)(( (long long)((now-st0)/10000000ULL))) / (double)total : 1.0;
    if (frac<0) frac=0; if (frac>1) frac=1;
    wchar_t t[64];
    int fy = S(486,s);
    wcscpy_s(t,L"ELAPSED "); txt(dc,pad,fy,t,C_GREY5,0,s);
    swprintf(t,64,L"%02d%%",(int)(frac*100)); txt(dc,pad+txtW(L"ELAPSED ",S(1.4,s)),fy,t,C_GREY7,0,s);
    long long rm = remS/60;
    wchar_t num[32]; swprintf(num,32,L"%lld",rm);
    // thousands separators
    wchar_t nf[40]; int L=(int)wcslen(num),j=0; for(int i=0;i<L;i++){ if(i&&(L-i)%3==0) nf[j++]=L','; nf[j++]=num[i]; } nf[j]=0;
    swprintf(t,64,L"REMAINING %s MIN",nf);
    int rw = txtW(t,S(1.4,s));
    swprintf(t,64,L" %s MIN",nf); int tw=txtW(t,S(1.4,s));
    txt(dc,W-pad-tw,fy,t,C_GREY7,0,s);
    txt(dc,W-pad-rw,fy,L"REMAINING",C_GREY5,0,s);

    int N=60, sy=S(526,s), sh=S(27,s), gap=S(4.5,s);
    int sw = ((W-2*pad) - gap*(N-1))/N, on=(int)(frac*N);
    for (int i=0;i<N;i++){
        COLORREF col = i<on ? (i==on-1 ? C_RED : C_WHITE) : C_CARB3;
        rect(dc,pad+i*(sw+gap),sy,sw,sh,col);
    }
    txt(dc,pad,S(584,s),START_LABEL,C_GREY5,0,s);
    txt(dc,W-pad,S(584,s),END_LABEL,C_GREY5,2,s);
}

// monitor-relative geometry
static void widgetRect(const RECT& m,RECT* out,double* s){
    double sc = (m.right-m.left)/1920.0;
    int w = (int)(1472*sc), h = (int)(656*sc);
    int cx=(m.left+m.right)/2-g_origin.x, cy=(m.top+m.bottom)/2-g_origin.y;
    out->left=cx-w/2; out->top=cy-h/2; out->right=out->left+w; out->bottom=out->top+h; *s=sc;
}

static void ensureBuf(HDC ref,int w,int h){
    if (g_buf && g_bw>=w && g_bh>=h) return;
    if (g_buf){ DeleteObject(g_buf); DeleteDC(g_bufDC); }
    g_bufDC = CreateCompatibleDC(ref); g_buf = CreateCompatibleBitmap(ref,w,h); SelectObject(g_bufDC,g_buf); g_bw=w; g_bh=h;
}

static void paintWidgets(HDC wdc){
    ULONGLONG now = nowLocal();
    for (int i=0;i<g_nmon;i++){
        RECT wr; double s; widgetRect(g_mons[i].r,&wr,&s);
        int w=wr.right-wr.left, h=wr.bottom-wr.top;
        ensureBuf(wdc,w+2,h+2);
        // buffer background = dot pattern aligned to window origin so corners match
        SetBrushOrgEx(g_bufDC,-wr.left,-wr.top,NULL);
        RECT all={0,0,w+2,h+2}; FillRect(g_bufDC,&all,g_dotBrush);
        SetBrushOrgEx(g_bufDC,0,0,NULL);
        static double lastS=0; if (lastS!=s){ makeFont(s); lastS=s; }
        drawWidget(g_bufDC,w,h,s,now);
        BitBlt(wdc,wr.left,wr.top,w,h,g_bufDC,0,0,SRCCOPY);
    }
}

static void paintAll(HDC dc){
    // background (everything except widgets)
    HRGN rg = CreateRectRgn(0,0,g_vw,g_vh);
    for (int i=0;i<g_nmon;i++){ RECT wr; double s; widgetRect(g_mons[i].r,&wr,&s);
        HRGN h = CreateRectRgn(wr.left,wr.top,wr.right,wr.bottom); CombineRgn(rg,rg,h,RGN_DIFF); DeleteObject(h); }
    SelectClipRgn(dc,rg); DeleteObject(rg);
    SetBrushOrgEx(dc,0,0,NULL);
    RECT all={0,0,g_vw,g_vh}; FillRect(dc,&all,g_dotBrush);
    SelectClipRgn(dc,NULL);
    paintWidgets(dc);
}

// ---- attach behind desktop icons --------------------------------------------
static HWND g_defView, g_workerW;
static BOOL CALLBACK FindDV(HWND h, LPARAM){
    HWND dv = FindWindowExW(h,NULL,L"SHELLDLL_DefView",NULL);
    if (dv){ g_defView=dv; g_workerW = FindWindowExW(NULL,h,L"WorkerW",NULL); return FALSE; }
    return TRUE;
}
static void attach(){
    HWND prog = FindWindowW(L"Progman",NULL);
    DWORD_PTR r; SendMessageTimeoutW(prog,0x052C,0xD,0x1,SMTO_NORMAL,1000,&r);
    SendMessageTimeoutW(prog,0x052C,0,0,SMTO_NORMAL,1000,&r);
    g_defView=g_workerW=NULL; EnumWindows(FindDV,0);

    g_origin.x = GetSystemMetrics(SM_XVIRTUALSCREEN); g_origin.y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    g_vw = GetSystemMetrics(SM_CXVIRTUALSCREEN); g_vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    g_nmon=0; EnumDisplayMonitors(NULL,NULL,MonProc,0);

    HWND parent; POINT pt = g_origin;
    LONG st = GetWindowLongW(g_hwnd,GWL_STYLE);
    st = (st & ~WS_POPUP) | WS_CHILD | WS_VISIBLE; SetWindowLongW(g_hwnd,GWL_STYLE,st);
    HWND innerW = FindWindowExW(prog,NULL,L"WorkerW",NULL);
    if (innerW)       parent = innerW;      // Win11 24H2+ "raised desktop": WorkerW lives inside Progman
    else if (g_workerW) parent = g_workerW; // classic layout
    else              parent = prog;
    SetParent(g_hwnd,parent);
    MapWindowPoints(NULL,parent,&pt,1);
    // Win11 24H2: Progman children are DefView (icons, top) > WorkerW (wallpaper layer). Sit just below the icons.
    SetWindowPos(g_hwnd,HWND_TOP,pt.x,pt.y,g_vw,g_vh,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_FRAMECHANGED);
    InvalidateRect(g_hwnd,NULL,FALSE);
}

static void arm(){ SetTimer(g_hwnd,1,1000-(GetTickCount()%1000)+15,NULL); }

static LRESULT CALLBACK Wnd(HWND h,UINT m,WPARAM w,LPARAM l){
    if (m==g_taskbarMsg && g_taskbarMsg){ attach(); return 0; }
    switch(m){
    case WM_TIMER: { HDC dc=GetDC(h); paintWidgets(dc); ReleaseDC(h,dc); arm(); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); paintAll(dc); EndPaint(h,&ps); return 0; }
    case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE: if (m==WM_DISPLAYCHANGE || w==SPI_SETWORKAREA) attach(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,m,w,l);
}

int WINAPI wWinMain(HINSTANCE hi,HINSTANCE,LPWSTR,int){
    HANDLE mx = CreateMutexW(NULL,TRUE,L"Local\\SignalCountdownWallpaper");
    if (GetLastError()==ERROR_ALREADY_EXISTS) return 0;
    SetProcessDPIAware();
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");

    // 12px dot-grid tile (Signal: faint dots on OLED black)
    BITMAPINFO bi = {}; bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth=12; bi.bmiHeader.biHeight=-12; bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32;
    DWORD* px; HBITMAP tile = CreateDIBSection(NULL,&bi,DIB_RGB_COLORS,(void**)&px,NULL,0);
    for (int i=0;i<144;i++) px[i]=0;
    px[5*12+5]=px[5*12+6]=px[6*12+5]=px[6*12+6]=0x00242424;
    g_dotBrush = CreatePatternBrush(tile);

    WNDCLASSW wc = {}; wc.lpfnWndProc=Wnd; wc.hInstance=hi; wc.lpszClassName=CLS; wc.hbrBackground=NULL; wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    RegisterClassW(&wc);
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED,CLS,L"Signal Countdown",WS_POPUP,0,0,100,100,NULL,NULL,hi,NULL);
    SetLayeredWindowAttributes(g_hwnd,0,255,LWA_ALPHA);
    attach(); arm();
    MSG msg; while(GetMessageW(&msg,NULL,0,0)){ TranslateMessage(&msg); DispatchMessageW(&msg); }
    ReleaseMutex(mx); return 0;
}
